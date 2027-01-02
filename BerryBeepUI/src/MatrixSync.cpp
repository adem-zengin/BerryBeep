#include "MatrixSync.hpp"
#include <QDebug>
#include <QSettings>
#include <QDateTime>
#include <QUuid>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlError>
#include <bb/data/JsonDataAccess>

using namespace bb::data;

MatrixSync::MatrixSync(ModernHttpClient *httpClient, MatrixCrypto *crypto, QObject *parent)
    : QObject(parent)
    , m_http(httpClient)
    , m_crypto(crypto)
    , m_syncInFlight(false)
    , m_previewBackfillInFlight(0)
    , m_previewBackfillDoneSinceRefresh(0)
    , m_initialSyncWaitingBackfill(false)
    , m_initialBackfillTotal(0)
    , m_initialBackfillCompleted(0)
    , m_initialSyncChatsCount(0)
    , m_initialSyncMsgsCount(0)
    , m_gapBackfillInFlight(0)
{
    if (m_crypto) {
        connect(m_crypto, SIGNAL(encryptedEventReady(QString,QString,QVariantMap)),
                this, SLOT(onEncryptedEventReady(QString,QString,QVariantMap)));
        connect(m_crypto, SIGNAL(encryptEventFailed(QString,QString)),
                this, SLOT(onEncryptEventFailed(QString,QString)));
    }
}

MatrixSync::~MatrixSync()
{
}

void MatrixSync::setCredentials(const QString &homeserver, const QString &accessToken, const QString &userId)
{
    m_homeserver = homeserver;
    m_accessToken = accessToken;
    m_userId = userId;
}

QMap<QString, QString> MatrixSync::authHeaders() const
{
    QMap<QString, QString> h;
    h["Authorization"] = "Bearer " + m_accessToken;
    h["Accept"] = "application/json";
    h["Content-Type"] = "application/json";
    return h;
}

QUrl MatrixSync::matrixUrl(const QString &path) const
{
    QString base = m_homeserver.isEmpty() ? QString("https://matrix.beeper.com") : m_homeserver;
    while (base.endsWith('/')) base.chop(1);
    return QUrl::fromEncoded((base + path).toUtf8());
}

QUrl MatrixSync::mxcToDownloadUrl(const QString &mxcUrl) const
{
    if (!mxcUrl.startsWith("mxc://")) return QUrl();
    QString rest = mxcUrl.mid(6);
    int slash = rest.indexOf('/');
    if (slash <= 0) return QUrl();
    QString server = rest.left(slash);
    QString mediaId = rest.mid(slash + 1);
    return matrixUrl("/_matrix/client/v1/media/download/" + server + "/" + mediaId);
}

QString MatrixSync::isoTimestampFromMs(qint64 tsMs) const
{
    if (tsMs <= 0) return QDateTime::currentDateTimeUtc().toString(Qt::ISODate) + "Z";
    QDateTime dt = QDateTime::fromMSecsSinceEpoch(tsMs).toUTC();
    return dt.toString("yyyy-MM-ddTHH:mm:ss.zzzZ");
}

QString MatrixSync::sortKeyFromMs(qint64 tsMs) const
{
    return QString("%1").arg(tsMs, 16, 10, QChar('0'));
}

QString MatrixSync::detectAccountForRoom(const QVariantList &stateEvents,
                                         const QVariantList &timelineEvents,
                                         const QStringList &knownAccounts) const
{
    // 1. Check m.bridge / uk.half-shot.bridge state event
    for (int i = 0; i < stateEvents.size(); ++i) {
        QVariantMap ev = stateEvents.at(i).toMap();
        QString type = ev.value("type").toString();
        if (type == "m.bridge" || type == "uk.half-shot.bridge") {
            QVariantMap content = ev.value("content").toMap();
            QString protoId = content.value("protocol").toMap().value("id").toString().toLower();
            QString bridgeBot = content.value("bridgebot").toString().toLower();
            foreach (const QString &acc, knownAccounts) {
                if (acc == "matrix") continue;
                if (!protoId.isEmpty() && (protoId.contains(acc.toLower()) || acc.toLower().contains(protoId))) {
                    return acc;
                }
                if (!bridgeBot.isEmpty() && bridgeBot.contains(acc.toLower())) {
                    return acc;
                }
            }
            if (!protoId.isEmpty()) return protoId;
        }
    }

    // 2. Check JOINED member user IDs (e.g. @whatsapp_123:beeper.local, @telegrambot:beeper.local)
    //    Skip unanswered "invite" events so unbridged Matrix rooms with a pending invite never show up under WhatsApp.
    QVariantList allEvents = stateEvents;
    allEvents.append(timelineEvents);
    for (int i = 0; i < allEvents.size(); ++i) {
        QVariantMap ev = allEvents.at(i).toMap();
        if (ev.value("type").toString() == "m.room.member") {
            QString membership = ev.value("content").toMap().value("membership").toString();
            if (membership != "join") continue;
        }
        QString candidate = ev.value("state_key").toString().toLower();
        if (candidate.isEmpty()) candidate = ev.value("sender").toString().toLower();
        if (candidate.isEmpty() || candidate == m_userId.toLower()) continue;

        foreach (const QString &acc, knownAccounts) {
            if (acc == "matrix") continue;
            QString low = acc.toLower();
            if (candidate.startsWith("@" + low + "_") ||
                candidate.startsWith("@" + low + "bot:") ||
                candidate.contains("_" + low + "_")) {
                return acc;
            }
            // Common Beeper bridge prefixes
            if (low == "facebook" && (candidate.startsWith("@meta_") || candidate.startsWith("@metabot:"))) return acc;
            if (low == "instagram" && (candidate.startsWith("@meta_") || candidate.startsWith("@instagrambot:"))) return acc;
        }
    }

    return "matrix";
}

void MatrixSync::startInitialSync(const QStringList &activeAccountIDs)
{
    if (m_syncInFlight) return;
    if (m_accessToken.isEmpty()) {
        emit syncError("Not signed in to Matrix.");
        return;
    }
    m_syncInFlight = true;
    m_activeAccountIDs = activeAccountIDs;
    m_fetchedRooms.clear();
    m_previewBackfillQueue.clear();
    m_previewBackfillDoneSinceRefresh = 0;
    m_initialSyncWaitingBackfill = false;
    m_initialBackfillTotal = 0;
    m_initialBackfillCompleted = 0;
    m_initialSyncChatsCount = 0;
    m_initialSyncMsgsCount = 0;
    m_gapBackfillQueue.clear();
    m_gapBackfillActiveRooms.clear();

    emit syncProgress("Fetching chat list...", 12);

    QString filter = "{\"room\":{\"timeline\":{\"limit\":20,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\"]},\"state\":{\"lazy_load_members\":true}},\"presence\":{\"types\":[]}}";
    QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding(filter));
    QUrl url = matrixUrl("/_matrix/client/v3/sync?timeout=0&filter=" + encFilter);

    qDebug() << "[MatrixSync] Starting initial /sync...";
    ModernHttpReply *reply = m_http->get(url, authHeaders(), 90);
    reply->setProperty("isInitial", true);
    connect(reply, SIGNAL(finished()), this, SLOT(onSyncReplyFinished()));
}

void MatrixSync::startIncrementalSync(const QStringList &activeAccountIDs, int timeoutMs)
{
    if (m_syncInFlight || m_accessToken.isEmpty()) return;
    QSettings settings;
    settings.sync();
    QString since = settings.value("matrixNextBatch", "").toString();
    if (since.isEmpty()) return;

    m_syncInFlight = true;
    m_activeAccountIDs = activeAccountIDs;

    QString filter = "{\"room\":{\"timeline\":{\"limit\":20,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\",\"m.reaction\",\"m.room.redaction\",\"m.room.power_levels\"]},\"state\":{\"lazy_load_members\":true}},\"presence\":{\"types\":[]}}";
    QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding(filter));
    QString encSince = QString::fromLatin1(QUrl::toPercentEncoding(since));
    QUrl url = matrixUrl("/_matrix/client/v3/sync?since=" + encSince +
                         "&timeout=" + QString::number(timeoutMs) +
                         "&filter=" + encFilter);
    qDebug() << "[MatrixSync] Incremental /sync since=" << since << "url=" << url.toEncoded();

    ModernHttpReply *reply = m_http->get(url, authHeaders(), (timeoutMs / 1000) + 30);
    reply->setProperty("isInitial", false);
    connect(reply, SIGNAL(finished()), this, SLOT(onSyncReplyFinished()));
}

bool MatrixSync::hasMoreRoomMessages(const QString &roomId) const
{
    if (roomId.isEmpty()) return false;
    if (!m_fetchedRooms.contains(roomId)) return true;
    return !m_roomEndTokens.value(roomId).isEmpty();
}

void MatrixSync::fetchRoomMessages(const QString &roomId, const QString &accountId, int limit)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty()) return;
    if (m_fetchedRooms.contains(roomId)) return;
    m_fetchedRooms.insert(roomId);
    fetchRoomPowerLevels(roomId);

    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding("{\"lazy_load_members\":true,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\",\"m.reaction\"]}"));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom +
                         "/messages?dir=b&limit=" + QString::number(limit) +
                         "&filter=" + encFilter);
    qDebug() << "[MatrixSync] Fetching room history for" << roomId << "limit:" << limit;

    ModernHttpReply *reply = m_http->get(url, authHeaders(), 30);
    reply->setProperty("roomId", roomId);
    reply->setProperty("accountId", accountId);
    reply->setProperty("isOlder", false);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomMessagesReplyFinished()));
}

void MatrixSync::fetchOlderMessages(const QString &roomId, const QString &accountId, int limit)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty()) return;
    if (m_olderFetchInFlight.contains(roomId)) return;

    QString fromToken = m_roomEndTokens.value(roomId);
    if (fromToken.isEmpty()) {
        if (!m_fetchedRooms.contains(roomId)) {
            fetchRoomMessages(roomId, accountId, limit);
        } else {
            emit olderMessagesFetched(roomId, 0, false);
        }
        return;
    }

    m_olderFetchInFlight.insert(roomId);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QString encFrom = QString::fromLatin1(QUrl::toPercentEncoding(fromToken));
    QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding("{\"lazy_load_members\":true,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\",\"m.reaction\"]}"));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom +
                         "/messages?dir=b&from=" + encFrom +
                         "&limit=" + QString::number(limit) +
                         "&filter=" + encFilter);
    qDebug() << "[MatrixSync] Fetching OLDER room history for" << roomId << "limit:" << limit;

    ModernHttpReply *reply = m_http->get(url, authHeaders(), 30);
    reply->setProperty("roomId", roomId);
    reply->setProperty("accountId", accountId);
    reply->setProperty("isOlder", true);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomMessagesReplyFinished()));
}

static bool isBareMediaFilename(const QString &text, const QString &fileName)
{
    QString t = text.trimmed();
    if (t.isEmpty()) return true;
    if (!fileName.isEmpty() && t.compare(fileName.trimmed(), Qt::CaseInsensitive) == 0) return true;
    QString tl = t.toLower();
    if (tl == "voice_message.ogg" || tl == "voice message.ogg" || tl == "audio.ogg" || tl == "audio.m4a"
        || tl == "image.jpg" || tl == "image.jpeg" || tl == "image.png" || tl == "video.mp4"
        || tl == "[sticker]" || tl == "sticker.webp") return true;
    if (!tl.contains(' ') && !tl.contains('\n')) {
        static const char *exts[] = {
            ".jpg", ".jpeg", ".png", ".gif", ".webp", ".heic", ".bmp",
            ".mp4", ".mov", ".webm", ".mkv", ".3gp", ".avi",
            ".ogg", ".oga", ".opus", ".wav", ".m4a", ".mp3", ".aac", ".amr"
        };
        for (int i = 0; i < (int)(sizeof(exts) / sizeof(exts[0])); ++i) {
            if (tl.endsWith(QLatin1String(exts[i]))) return true;
        }
    }
    return false;
}

static bool applyReactionToDb(QSqlDatabase &msgDb, const QString &targetMsgId,
                              const QString &senderId, const QString &reactionKey, const QString &reactionEvId)
{
    if (!msgDb.isOpen() || targetMsgId.isEmpty() || reactionKey.isEmpty()) return false;

    JsonDataAccess jda;
    QSqlQuery sel(msgDb);
    sel.prepare("SELECT reactions FROM messages WHERE id = ?");
    sel.addBindValue(targetMsgId);
    if (!sel.exec() || !sel.next()) return false;

    QVariantList rList;
    QString oldJson = sel.value(0).toString();
    if (!oldJson.isEmpty()) {
        rList = jda.loadFromBuffer(oldJson.toUtf8()).toList();
    }

    for (int i = 0; i < rList.size(); ++i) {
        QVariantMap rm = rList.at(i).toMap();
        if (!reactionEvId.isEmpty() && rm.value("eventId").toString() == reactionEvId) {
            return false; // Already saved
        }
        if (rm.value("participantID").toString() == senderId && rm.value("reactionKey").toString() == reactionKey) {
            return false; // Same user already reacted with same key
        }
    }

    QVariantMap entry;
    entry["participantID"] = senderId;
    entry["reactionKey"] = reactionKey;
    if (!reactionEvId.isEmpty()) entry["eventId"] = reactionEvId;
    rList.append(entry);

    QByteArray outBuf;
    jda.saveToBuffer(rList, &outBuf);
    QSqlQuery upd(msgDb);
    upd.prepare("UPDATE messages SET reactions = ? WHERE id = ?");
    upd.addBindValue(QString::fromUtf8(outBuf));
    upd.addBindValue(targetMsgId);
    return upd.exec();
}

bool MatrixSync::isReadOnlyFromPowerLevels(const QVariantMap &content) const
{
    int usersDefault = content.value("users_default", 0).toInt();
    int eventsDefault = content.value("events_default", 0).toInt();
    QVariantMap usersMap = content.value("users").toMap();
    QVariantMap eventsMap = content.value("events").toMap();

    int userPL = (!m_userId.isEmpty() && usersMap.contains(m_userId))
                 ? usersMap.value(m_userId).toInt()
                 : usersDefault;
    int sendPL = eventsMap.contains("m.room.message")
                 ? eventsMap.value("m.room.message").toInt()
                 : eventsDefault;

    return userPL < sendPL;
}

void MatrixSync::fetchRoomPowerLevels(const QString &roomId)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty()) return;
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/state/m.room.power_levels");
    ModernHttpReply *reply = m_http->get(url, authHeaders(), 15);
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomPowerLevelsReplyFinished()));
}

void MatrixSync::onRoomPowerLevelsReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString roomId = reply->property("roomId").toString();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();

    if (status != 200 || body.isEmpty() || roomId.isEmpty()) return;

    bb::data::JsonDataAccess jda;
    QVariantMap content = jda.loadFromBuffer(body).toMap();
    if (jda.hasError()) return;

    int newReadOnly = isReadOnlyFromPowerLevels(content) ? 1 : 0;

    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
    if (!chatDb.isOpen()) return;

    int existingReadOnly = -1;
    {
        QSqlQuery q(chatDb);
        q.prepare("SELECT isReadOnly FROM chats WHERE id = ?");
        q.addBindValue(roomId);
        if (q.exec() && q.next()) {
            existingReadOnly = q.value(0).toInt();
        }
    }

    if (existingReadOnly != newReadOnly) {
        QSqlQuery u(chatDb);
        u.prepare("UPDATE chats SET isReadOnly = ? WHERE id = ?");
        u.addBindValue(newReadOnly);
        u.addBindValue(roomId);
        if (u.exec()) {
            qDebug() << "[MatrixSync] Updated isReadOnly for room" << roomId << "->" << newReadOnly;
            emit roomReadOnlyChanged(roomId, newReadOnly == 1);
        }
    }
}

void MatrixSync::onRoomMessagesReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString roomId = reply->property("roomId").toString();
    QString accountId = reply->property("accountId").toString();
    bool isOlder = reply->property("isOlder").toBool();
    bool isPreviewBackfill = reply->property("isPreviewBackfill").toBool();
    bool isGapBackfill = reply->property("isGapBackfill").toBool();
    qint64 gapStopAtTs = reply->property("gapStopAtTs").toLongLong();
    int gapPagesRemaining = reply->property("gapPagesRemaining").toInt();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();

    if (isOlder) {
        m_olderFetchInFlight.remove(roomId);
    }
    if (isPreviewBackfill) {
        if (m_previewBackfillInFlight > 0) m_previewBackfillInFlight--;
    }
    if (isGapBackfill) {
        if (m_gapBackfillInFlight > 0) m_gapBackfillInFlight--;
    }

    if (!isPreviewBackfill && !isGapBackfill) {
        qDebug() << "[MatrixSync] Room history HTTP" << status << "for" << roomId << "isOlder:" << isOlder << "bytes:" << body.size();
    }
    if (status < 200 || status >= 300 || body.isEmpty()) {
        if (!isOlder && !isPreviewBackfill && !isGapBackfill) m_fetchedRooms.remove(roomId);
        if (isOlder) emit olderMessagesFetched(roomId, 0, !m_roomEndTokens.value(roomId).isEmpty());
        if (isPreviewBackfill) {
            pumpPreviewBackfill();
            advanceInitialBackfillProgress(0);
        }
        if (isGapBackfill) {
            m_gapBackfillActiveRooms.remove(roomId);
            pumpGapBackfill();
        }
        return;
    }

    JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(body).toMap();
    QVariantList chunk = root.value("chunk").toList();
    QString startToken = root.value("start").toString();
    QString endToken = root.value("end").toString();

    if (!isPreviewBackfill && !isGapBackfill) {
        if (chunk.isEmpty() || endToken.isEmpty() || endToken == startToken) {
            m_roomEndTokens[roomId] = "";
        } else {
            m_roomEndTokens[roomId] = endToken;
        }
    }

    if (chunk.isEmpty()) {
        if (isOlder) emit olderMessagesFetched(roomId, 0, false);
        if (isPreviewBackfill) {
            pumpPreviewBackfill();
            advanceInitialBackfillProgress(0);
        }
        if (isGapBackfill) {
            m_gapBackfillActiveRooms.remove(roomId);
            pumpGapBackfill();
        }
        return;
    }

    QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
    if (!msgDb.isOpen()) {
        if (isPreviewBackfill) {
            pumpPreviewBackfill();
            advanceInitialBackfillProgress(0);
        }
        return;
    }

    // Load member displaynames & avatars from chats.participants_json if available
    QMap<QString, QString> memberNames;
    QMap<QString, QString> memberAvatars;
    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
    if (chatDb.isOpen()) {
        QSqlQuery cq(chatDb);
        cq.prepare("SELECT participants_json FROM chats WHERE id = ?");
        cq.addBindValue(roomId);
        if (cq.exec() && cq.next()) {
            QVariantMap pObj = jda.loadFromBuffer(cq.value(0).toString().toUtf8()).toMap();
            QVariantList pItems = pObj.value("items").toList();
            for (int i = 0; i < pItems.size(); ++i) {
                QVariantMap pm = pItems.at(i).toMap();
                QString uid = pm.value("id").toString();
                QString fn = pm.value("fullName").toString();
                QString av = pm.value("imgURL").toString();
                if (!uid.isEmpty()) {
                    if (!fn.isEmpty()) memberNames[uid] = fn;
                    if (!av.isEmpty()) memberAvatars[uid] = av;
                }
            }
        }
    }

    // Merge lazy-loaded m.room.member state events returned by /messages?filter={"lazy_load_members":true}
    bool learnedNewMembers = false;
    QVariantList stateEvents = root.value("state").toList();
    QVariantList stateAndChunk = stateEvents;
    for (int i = 0; i < chunk.size(); ++i) {
        if (chunk.at(i).toMap().value("type").toString() == "m.room.member") {
            stateAndChunk.append(chunk.at(i));
        }
    }
    for (int i = 0; i < stateAndChunk.size(); ++i) {
        QVariantMap ev = stateAndChunk.at(i).toMap();
        if (ev.value("type").toString() != "m.room.member") continue;
        QString uid = ev.value("state_key").toString();
        QVariantMap content = ev.value("content").toMap();
        QString dname = content.value("displayname").toString();
        QString av = content.value("avatar_url").toString();
        if (!uid.isEmpty() && !dname.isEmpty()) {
            if (memberNames.value(uid) != dname) {
                memberNames[uid] = dname;
                learnedNewMembers = true;
            }
        }
        if (!uid.isEmpty() && !av.isEmpty()) {
            if (memberAvatars.value(uid) != av) {
                memberAvatars[uid] = av;
                learnedNewMembers = true;
            }
        }
    }

    msgDb.transaction();
    QSqlQuery upsertMsg(msgDb);
    upsertMsg.prepare("INSERT OR REPLACE INTO messages ("
                      "id, chatID, accountID, senderID, senderName, "
                      "timestamp, sortKey, type, text, isSender, isUnread, attachments, "
                      "reactions, editedTimestamp, isDeleted, linkedMessageID, mentions, seen) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

    int saved = 0;
    qint64 latestTs = 0;
    qint64 oldestChunkTs = 0;
    QVariantMap latestPreview;

    // chunk is newest-first (dir=b)
    for (int i = chunk.size() - 1; i >= 0; --i) {
        QVariantMap ev = chunk.at(i).toMap();
        QString evId = ev.value("event_id").toString();
        QString evType = ev.value("type").toString();
        QString senderId = ev.value("sender").toString();
        qint64 tsMs = ev.value("origin_server_ts").toLongLong();
        QVariantMap content = ev.value("content").toMap();
        if (evId.isEmpty()) continue;
        if (tsMs > 0 && (oldestChunkTs == 0 || tsMs < oldestChunkTs)) {
            oldestChunkTs = tsMs;
        }

        if (evType == "m.room.encrypted" && m_crypto) {
            QVariantMap decrypted = m_crypto->decryptMegolmEvent(roomId, content);
            if (!decrypted.isEmpty()) {
                evType = decrypted.value("type").toString();
                content = decrypted.value("content").toMap();
            } else {
                evType = "m.room.message";
                content.clear();
                content["msgtype"] = "m.text";
                content["body"] = "[Encrypted message]";
            }
        }

        if (evType == "m.sticker") {
            evType = "m.room.message";
            content["msgtype"] = "m.sticker";
        }

        if (evType != "m.room.message") {
            if (evType == "m.reaction") {
                QVariantMap rel = content.value("m.relates_to").toMap();
                QString targetId = rel.value("event_id").toString();
                QString rKey = rel.value("key").toString();
                if (!targetId.isEmpty() && !rKey.isEmpty()) {
                    if (applyReactionToDb(msgDb, targetId, senderId, rKey, evId)) {
                        saved++;
                    }
                }
            } else if (evType == "com.beeper.message_send_status") {
                QString st = content.value("status").toString();
                if (st == "SUCCESS") {
                    QString targetId = content.value("m.relates_to").toMap().value("event_id").toString();
                    if (!targetId.isEmpty()) {
                        QSqlQuery sel(msgDb);
                        sel.prepare("SELECT seen FROM messages WHERE id = ?");
                        sel.addBindValue(targetId);
                        QVariantMap seenMap;
                        if (sel.exec() && sel.next()) {
                            QString oldSeen = sel.value(0).toString();
                            if (!oldSeen.isEmpty()) seenMap = jda.loadFromBuffer(oldSeen.toUtf8()).toMap();
                        }
                        seenMap["_delivered"] = true;
                        QByteArray seenBuf;
                        jda.saveToBuffer(seenMap, &seenBuf);
                        QSqlQuery upd(msgDb);
                        upd.prepare("UPDATE messages SET seen = ? WHERE id = ?");
                        upd.addBindValue(QString::fromUtf8(seenBuf));
                        upd.addBindValue(targetId);
                        upd.exec();
                    }
                } else {
                    QByteArray dbgBuf;
                    jda.saveToBuffer(content, &dbgBuf);
                    qDebug() << "[MatrixSync] Bridge send error:" << dbgBuf.left(300);
                }
            }
            continue;
        }

        QString msgTypeStr = content.value("msgtype").toString();
        QString plainBody = content.value("body").toString();
        QString textBody = plainBody;
        if (content.value("format").toString() == "org.matrix.custom.html") {
            QString html = content.value("formatted_body").toString();
            int rStart = html.indexOf("<mx-reply>", 0, Qt::CaseInsensitive);
            while (rStart != -1) {
                int rEnd = html.indexOf("</mx-reply>", rStart, Qt::CaseInsensitive);
                if (rEnd != -1) html.remove(rStart, (rEnd + 11) - rStart);
                else break;
                rStart = html.indexOf("<mx-reply>", 0, Qt::CaseInsensitive);
            }
            if (!html.trimmed().isEmpty()) textBody = html.trimmed();
        }
        QString linkedMsgId;
        QVariantMap relatesTo = content.value("m.relates_to").toMap();
        if (relatesTo.contains("m.in_reply_to")) {
            linkedMsgId = relatesTo.value("m.in_reply_to").toMap().value("event_id").toString();
        }
        if (relatesTo.value("rel_type").toString() == "m.replace") {
            QString targetId = relatesTo.value("event_id").toString();
            QVariantMap newContent = content.value("m.new_content").toMap();
            QString newBody = newContent.value("body").toString();
            if (newContent.value("format").toString() == "org.matrix.custom.html") {
                QString nh = newContent.value("formatted_body").toString().trimmed();
                if (!nh.isEmpty()) newBody = nh;
            }
            if (!targetId.isEmpty() && !newBody.isEmpty()) {
                QSqlQuery upd(msgDb);
                upd.prepare("UPDATE messages SET text = ?, editedTimestamp = ? WHERE id = ?");
                upd.addBindValue(newBody);
                upd.addBindValue(isoTimestampFromMs(tsMs));
                upd.addBindValue(targetId);
                upd.exec();
            }
            continue;
        }

        QString bbType = "TEXT";
        QVariantList attachments;
        if (msgTypeStr == "m.image" || msgTypeStr == "m.sticker" || msgTypeStr == "m.video" || msgTypeStr == "m.audio" || msgTypeStr == "m.file") {
            QVariantMap att;
            QString mxcUrl = content.value("url").toString();
            if (content.contains("file")) {
                QVariantMap fileObj = content.value("file").toMap();
                if (mxcUrl.isEmpty()) mxcUrl = fileObj.value("url").toString();
                QString encKey = fileObj.value("key").toMap().value("k").toString();
                QString encIv = fileObj.value("iv").toString();
                if (!encKey.isEmpty() && !encIv.isEmpty()) {
                    att["encKey"] = encKey;
                    att["encIv"] = encIv;
                }
                QString floeKey = fileObj.value("floe_key").toString();
                QString floeHeader = fileObj.value("floe_header").toString();
                if (!floeKey.isEmpty() && !floeHeader.isEmpty()) {
                    att["floeKey"] = floeKey;
                    att["floeHeader"] = floeHeader;
                }
            }
            QVariantMap info = content.value("info").toMap();
            QString fname = content.value("filename").toString();
            if (fname.isEmpty()) fname = textBody;
            att["id"] = mxcUrl;
            att["srcURL"] = mxcUrl;
            att["fileName"] = fname;
            att["mimeType"] = info.value("mimetype").toString();
            att["fileSize"] = info.value("size").toLongLong();
            if (info.contains("w") && info.contains("h")) {
                QVariantMap sz;
                sz["width"] = info.value("w").toInt();
                sz["height"] = info.value("h").toInt();
                att["size"] = sz;
            }
            if (content.contains("org.matrix.msc3245.voice")) {
                att["isVoiceNote"] = true;
            }
            if (msgTypeStr == "m.sticker") { bbType = "STICKER"; att["type"] = "sticker"; textBody = ""; }
            else if (msgTypeStr == "m.image") { bbType = "IMAGE"; att["type"] = "img"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
            else if (msgTypeStr == "m.video") { bbType = "VIDEO"; att["type"] = "video"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
            else if (msgTypeStr == "m.audio") { bbType = "AUDIO"; att["type"] = "audio"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
            else { bbType = "FILE"; att["type"] = "unknown"; if (textBody.trimmed().compare(fname.trimmed(), Qt::CaseInsensitive) == 0) textBody = ""; }
            attachments.append(att);
        } else if (msgTypeStr == "m.location") {
            bbType = "LOCATION";
            QString geoUri = content.value("geo_uri").toString();
            QVariantMap att;
            att["type"] = "location";
            att["geoUri"] = geoUri;
            att["label"] = textBody;
            QRegExp geoRx("geo:(-?[0-9]+\\.?[0-9]*),(-?[0-9]+\\.?[0-9]*)");
            if (geoRx.indexIn(geoUri) != -1) {
                att["lat"] = geoRx.cap(1).toDouble();
                att["lon"] = geoRx.cap(2).toDouble();
            }
            attachments.append(att);
        } else if (content.contains("com.beeper.linkpreviews")) {
            QVariantList lps = content.value("com.beeper.linkpreviews").toList();
            if (!lps.isEmpty()) {
                QVariantMap lp = lps.first().toMap();
                QVariantMap att;
                att["type"] = "link_preview";
                att["url"] = lp.value("matched_url", lp.value("og:url")).toString();
                att["title"] = lp.value("og:title").toString();
                att["description"] = lp.value("og:description").toString();
                att["siteName"] = lp.value("og:site_name").toString();
                QString lpImg = lp.value("og:image").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("og:image:secure_url").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("og:image:url").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("beeper:image").toString();
                if (lpImg.isEmpty() && lp.value("og:image").type() == QVariant::Map) {
                    lpImg = lp.value("og:image").toMap().value("url").toString();
                }
                att["imageUrl"] = lpImg;
                if (!att["url"].toString().isEmpty()) {
                    attachments.append(att);
                }
            }
        }

        QString senderName = memberNames.value(senderId, senderId);
        bool isSender = (senderId == m_userId);
        QString isoTs = isoTimestampFromMs(tsMs);
        QString sortKey = sortKeyFromMs(tsMs);
        QString attJson;
        if (!attachments.isEmpty()) {
            QByteArray buf;
            jda.saveToBuffer(attachments, &buf);
            attJson = QString::fromUtf8(buf);
        }

        upsertMsg.bindValue(0, evId);
        upsertMsg.bindValue(1, roomId);
        upsertMsg.bindValue(2, accountId);
        upsertMsg.bindValue(3, senderId);
        upsertMsg.bindValue(4, senderName);
        upsertMsg.bindValue(5, isoTs);
        upsertMsg.bindValue(6, sortKey);
        upsertMsg.bindValue(7, bbType);
        upsertMsg.bindValue(8, textBody);
        upsertMsg.bindValue(9, isSender ? 1 : 0);
        upsertMsg.bindValue(10, 0);
        upsertMsg.bindValue(11, attJson);
        upsertMsg.bindValue(12, "");
        upsertMsg.bindValue(13, "");
        upsertMsg.bindValue(14, 0);
        upsertMsg.bindValue(15, linkedMsgId);
        upsertMsg.bindValue(16, "");
        upsertMsg.bindValue(17, "");
        upsertMsg.exec();
        saved++;

        if (tsMs >= latestTs) {
            latestTs = tsMs;
            latestPreview["id"] = evId;
            latestPreview["senderID"] = senderId;
            latestPreview["senderName"] = senderName;
            latestPreview["timestamp"] = isoTs;
            latestPreview["type"] = bbType;
            latestPreview["text"] = textBody;
            latestPreview["isSender"] = isSender;
        }
    }
    // Backfill display names for any earlier messages in this room that still have raw Matrix IDs
    if (learnedNewMembers) {
        QSqlQuery fixName(msgDb);
        fixName.prepare("UPDATE messages SET senderName = ? WHERE chatID = ? AND senderID = ? AND (senderName = ? OR senderName LIKE '@%')");
        for (QMap<QString, QString>::const_iterator mit = memberNames.begin(); mit != memberNames.end(); ++mit) {
            if (!mit.value().isEmpty() && !mit.value().startsWith("@")) {
                fixName.addBindValue(mit.value());
                fixName.addBindValue(roomId);
                fixName.addBindValue(mit.key());
                fixName.addBindValue(mit.key());
                fixName.exec();
            }
        }
    }
    msgDb.commit();

    if (chatDb.isOpen()) {
        if (learnedNewMembers && !memberNames.isEmpty()) {
            QVariantList pItems;
            for (QMap<QString, QString>::const_iterator mit = memberNames.begin(); mit != memberNames.end(); ++mit) {
                QVariantMap p;
                p["id"] = mit.key();
                p["fullName"] = mit.value();
                p["isSelf"] = (mit.key() == m_userId);
                if (memberAvatars.contains(mit.key())) p["imgURL"] = memberAvatars.value(mit.key());
                pItems.append(p);
            }
            QVariantMap pObj;
            pObj["items"] = pItems;
            QByteArray pBuf;
            jda.saveToBuffer(pObj, &pBuf);
            QSqlQuery pq(chatDb);
            pq.prepare("UPDATE chats SET participants_json = ? WHERE id = ?");
            pq.addBindValue(QString::fromUtf8(pBuf));
            pq.addBindValue(roomId);
            pq.exec();
        }
        if (!isOlder && !isGapBackfill && saved > 0 && !latestPreview.isEmpty()) {
            QByteArray prevBuf;
            jda.saveToBuffer(latestPreview, &prevBuf);
            QString newLastAct = isoTimestampFromMs(latestTs);
            QSqlQuery uq(chatDb);
            uq.prepare("UPDATE chats SET preview_json = ?, lastActivity = ? WHERE id = ? "
                       "AND (preview_json IS NULL OR preview_json = '' OR lastActivity IS NULL OR lastActivity = '' OR lastActivity <= ?)");
            uq.addBindValue(QString::fromUtf8(prevBuf));
            uq.addBindValue(newLastAct);
            uq.addBindValue(roomId);
            uq.addBindValue(newLastAct);
            uq.exec();
        }
    }

    if (isPreviewBackfill) {
        if (saved > 0) {
            m_previewBackfillDoneSinceRefresh++;
        }
        pumpPreviewBackfill();
        bool finishedAll = m_previewBackfillQueue.isEmpty() && m_previewBackfillInFlight == 0;
        if (!m_initialSyncWaitingBackfill && (m_previewBackfillDoneSinceRefresh >= 6 || (finishedAll && m_previewBackfillDoneSinceRefresh > 0))) {
            m_previewBackfillDoneSinceRefresh = 0;
            emit roomMessagesFetched(roomId, saved > 0 ? saved : 1);
        }
        advanceInitialBackfillProgress(saved);
        return;
    }

    if (isGapBackfill) {
        bool reachedAnchor = (gapStopAtTs > 0 && oldestChunkTs > 0 && oldestChunkTs <= gapStopAtTs);
        bool canContinue = !reachedAnchor && gapPagesRemaining > 0 && !endToken.isEmpty() && endToken != startToken;
        if (canContinue) {
            GapBackfillJob nextJob;
            nextJob.roomId = roomId;
            nextJob.accountId = accountId;
            nextJob.fromToken = endToken;
            nextJob.stopAtTsMs = gapStopAtTs;
            nextJob.pagesRemaining = gapPagesRemaining;
            m_gapBackfillQueue.append(nextJob);
        } else {
            m_gapBackfillActiveRooms.remove(roomId);
            qDebug() << "[MatrixSync] Gap backfill finished for" << roomId
                     << "saved:" << saved << "reachedAnchor:" << reachedAnchor;
        }
        if (saved > 0) {
            emit roomMessagesFetched(roomId, saved);
        }
        pumpGapBackfill();
        return;
    }

    bool hasMore = !m_roomEndTokens.value(roomId).isEmpty();
    qDebug() << "[MatrixSync] Saved" << saved << "history messages for room" << roomId << "isOlder:" << isOlder << "hasMore:" << hasMore;
    if (isOlder) {
        emit olderMessagesFetched(roomId, saved, hasMore);
    } else if (saved > 0) {
        emit roomMessagesFetched(roomId, saved);
    }
}

void MatrixSync::onSyncReplyFinished()
{
    m_syncInFlight = false;
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    bool isInitial = reply->property("isInitial").toBool();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixSync] /sync finished HTTP" << status << "bytes:" << body.size() << "err:" << err;

    if (status < 200 || status >= 300 || body.isEmpty()) {
        QString msg = QString("Matrix sync failed (HTTP %1): %2").arg(status).arg(err.isEmpty() ? QString::fromUtf8(body.left(150)) : err);
        emit syncError(msg);
        return;
    }

    if (isInitial) {
        emit syncProgress("Processing chat list...", 16);
    }

    int chatsProcessed = 0;
    int msgsProcessed = processSyncPayload(body, isInitial, chatsProcessed);

    if (isInitial) {
        if (m_initialSyncWaitingBackfill) {
            m_initialSyncChatsCount = chatsProcessed;
            m_initialSyncMsgsCount = msgsProcessed;
            emit syncProgress(QString("Downloading messages (0 / %1 chats)...").arg(m_initialBackfillTotal), 20);
            pumpPreviewBackfill();
        } else {
            emit syncProgress(QString("Synced %1 chats, %2 messages").arg(chatsProcessed).arg(msgsProcessed), 100);
            emit initialSyncFinished(chatsProcessed, msgsProcessed);
        }
    } else {
        emit incrementalSyncFinished(msgsProcessed);
    }
}

int MatrixSync::processSyncPayload(const QByteArray &body, bool isInitial, int &outChatsProcessed)
{
    outChatsProcessed = 0;
    int totalMsgs = 0;

    JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(body).toMap();
    if (jda.hasError()) {
        qWarning() << "[MatrixSync] JSON parse error:" << jda.error().errorMessage();
        return 0;
    }

    QString nextBatch = root.value("next_batch").toString();
    if (!nextBatch.isEmpty()) {
        QSettings settings;
        settings.setValue("matrixNextBatch", nextBatch);
        settings.sync();
    }

    // Process incoming to_device Olm room keys BEFORE decrypting room timelines
    if (m_crypto) {
        QVariantList toDevEvents = root.value("to_device").toMap().value("events").toList();
        if (!toDevEvents.isEmpty()) {
            m_crypto->processToDeviceEvents(toDevEvents);
        }
        int otkCount = root.value("device_one_time_keys_count").toMap().value("signed_curve25519", -1).toInt();
        if (otkCount >= 0 && otkCount < 10) {
            m_crypto->uploadOneTimeKeys(25);
        }
    }

    // Parse global account_data (m.push_rules for muted rooms)
    bool hasPushRules = false;
    QSet<QString> mutedRooms;
    QVariantList globalAccountData = root.value("account_data").toMap().value("events").toList();
    for (int i = 0; i < globalAccountData.size(); ++i) {
        QVariantMap ev = globalAccountData.at(i).toMap();
        if (ev.value("type").toString() == "m.push_rules") {
            hasPushRules = true;
            QVariantMap globalRules = ev.value("content").toMap().value("global").toMap();

            // 1. Check override rules (Matrix / Beeper mute uses override rules with room_id condition & dont_notify or empty actions)
            QVariantList overrideRules = globalRules.value("override").toList();
            for (int r = 0; r < overrideRules.size(); ++r) {
                QVariantMap rule = overrideRules.at(r).toMap();
                if (!rule.value("enabled", true).toBool()) continue;
                QVariantList actions = rule.value("actions").toList();
                bool hasNotify = false;
                for (int a = 0; a < actions.size(); ++a) {
                    if (actions.at(a).toString() == "notify") {
                        hasNotify = true;
                        break;
                    }
                }
                if (hasNotify) continue;

                QString ruleId = rule.value("rule_id").toString();
                if (ruleId.startsWith("!")) {
                    mutedRooms.insert(ruleId);
                }
                QVariantList conds = rule.value("conditions").toList();
                for (int c = 0; c < conds.size(); ++c) {
                    QVariantMap cond = conds.at(c).toMap();
                    if (cond.value("kind").toString() == "event_match" &&
                        cond.value("key").toString() == "room_id") {
                        QString pat = cond.value("pattern").toString();
                        if (pat.startsWith("!")) {
                            mutedRooms.insert(pat);
                        }
                    }
                }
            }

            // 2. Check room rules (rule_id == roomId, actions without "notify")
            QVariantList roomRules = globalRules.value("room").toList();
            for (int r = 0; r < roomRules.size(); ++r) {
                QVariantMap rule = roomRules.at(r).toMap();
                if (!rule.value("enabled", true).toBool()) continue;
                QString ruleId = rule.value("rule_id").toString();
                if (!ruleId.startsWith("!")) continue;
                QVariantList actions = rule.value("actions").toList();
                bool hasNotify = false;
                for (int a = 0; a < actions.size(); ++a) {
                    if (actions.at(a).toString() == "notify") {
                        hasNotify = true;
                        break;
                    }
                }
                if (!hasNotify) {
                    mutedRooms.insert(ruleId);
                }
            }
            qDebug() << "[MatrixSync] Parsed m.push_rules -> muted rooms:" << mutedRooms.size();
        }
    }

    QVariantMap roomsObj = root.value("rooms").toMap();
    QVariantMap joinRooms = roomsObj.value("join").toMap();
    QVariantMap leaveRooms = roomsObj.value("leave").toMap();
    qDebug() << "[MatrixSync] Joined rooms in sync:" << joinRooms.size() << "left:" << leaveRooms.size();

    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
    QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
    if (!chatDb.isOpen() || !msgDb.isOpen()) {
        qWarning() << "[MatrixSync] Databases not open! chats:" << chatDb.isOpen() << "msgs:" << msgDb.isOpen();
        return 0;
    }

    QSettings settings;
    QStringList allKnownAccounts = settings.value("account_ids").toStringList();

    chatDb.transaction();
    msgDb.transaction();

    QSqlQuery upsertChat(chatDb);
    upsertChat.prepare("INSERT OR REPLACE INTO chats ("
                       "id, localChatID, accountID, network, title, description, imgURL, type, "
                       "isReadOnly, lastActivity, unreadCount, unreadMentionsCount, "
                       "lastReadMessageSortKey, draft, reminder, snooze, "
                       "isArchived, isMarkedUnread, isMuted, isPinned, isLowPriority, "
                       "messageExpirySeconds, participants_json, capabilities_json, preview_json) "
                       "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

    QSqlQuery upsertMsg(msgDb);
    upsertMsg.prepare("INSERT OR REPLACE INTO messages ("
                      "id, chatID, accountID, senderID, senderName, "
                      "timestamp, sortKey, type, text, isSender, isUnread, attachments, "
                      "reactions, editedTimestamp, isDeleted, linkedMessageID, mentions, seen) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

    QMap<QString, int> skippedTypeCounts;
    int roomsWithTimeline = 0;
    int roomsEmptyTimeline = 0;
    int totalTimelineEvents = 0;
    int pinnedRoomsCount = 0;
    bool chatMetadataChanged = false;

    // Remove any rooms the user left/deleted on Beeper or another client
    if (!leaveRooms.isEmpty()) {
        QSqlQuery delLeftChat(chatDb);
        delLeftChat.prepare("DELETE FROM chats WHERE id = ?");
        QSqlQuery delLeftMsgs(msgDb);
        delLeftMsgs.prepare("DELETE FROM messages WHERE chatID = ?");
        for (QVariantMap::const_iterator lit = leaveRooms.begin(); lit != leaveRooms.end(); ++lit) {
            QString leftRoomId = lit.key();
            if (leftRoomId.isEmpty()) continue;
            delLeftChat.bindValue(0, leftRoomId);
            delLeftChat.exec();
            delLeftMsgs.bindValue(0, leftRoomId);
            delLeftMsgs.exec();
            chatMetadataChanged = true;
            qDebug() << "[MatrixSync] Removed left room from local DB:" << leftRoomId;
        }
    }

    // On full/manual sync, prune any local rooms that are no longer in the server's joined rooms list
    if (isInitial) {
        QStringList staleRoomIds;
        QSqlQuery listQ(chatDb);
        if (listQ.exec("SELECT id FROM chats")) {
            while (listQ.next()) {
                QString rid = listQ.value(0).toString();
                if (!rid.isEmpty() && !joinRooms.contains(rid)) {
                    staleRoomIds.append(rid);
                }
            }
        }
        if (!staleRoomIds.isEmpty()) {
            QSqlQuery delStaleChat(chatDb);
            delStaleChat.prepare("DELETE FROM chats WHERE id = ?");
            QSqlQuery delStaleMsgs(msgDb);
            delStaleMsgs.prepare("DELETE FROM messages WHERE chatID = ?");
            for (int si = 0; si < staleRoomIds.size(); ++si) {
                delStaleChat.bindValue(0, staleRoomIds.at(si));
                delStaleChat.exec();
                delStaleMsgs.bindValue(0, staleRoomIds.at(si));
                delStaleMsgs.exec();
                chatMetadataChanged = true;
            }
            qDebug() << "[MatrixSync] Pruned" << staleRoomIds.size() << "stale/left rooms on full sync.";
        }
    }
    QList<QVariantMap> pendingNotifications;
    QList<QPair<QString, bool> > readOnlyChanges;
    QList<QPair<QString, QString> > priorityBackfillRooms;
    QList<QPair<QString, QString> > normalBackfillRooms;
    QList<GapBackfillJob> gapBackfillJobs;

    for (QVariantMap::const_iterator rit = joinRooms.begin(); rit != joinRooms.end(); ++rit) {
        QString roomId = rit.key();
        QVariantMap roomObj = rit.value().toMap();
        QVariantList stateEvents = roomObj.value("state").toMap().value("events").toList();
        QVariantMap timelineObj = roomObj.value("timeline").toMap();
        QVariantList timelineEvents = timelineObj.value("events").toList();
        bool timelineLimited = timelineObj.value("limited", false).toBool();
        QString timelinePrevBatch = timelineObj.value("prev_batch").toString();

        // Check if this room is a Matrix Space (skip spaces)
        bool isSpace = false;
        bool hasPowerLevels = false;
        bool hasBridgeState = false;
        bool isBridgeChannel = false;
        bool isBridgeStatus = false;
        int roomIsReadOnly = 0;
        QString roomName;
        QString roomTopic;
        QString roomAvatar;
        QMap<QString, QString> memberNames;
        QMap<QString, QString> memberAvatars;

        QVariantList combinedForState = stateEvents;
        for (int i = 0; i < timelineEvents.size(); ++i) {
            if (timelineEvents.at(i).toMap().contains("state_key")) {
                combinedForState.append(timelineEvents.at(i));
            }
        }

        for (int i = 0; i < combinedForState.size(); ++i) {
            QVariantMap ev = combinedForState.at(i).toMap();
            QString evType = ev.value("type").toString();
            QVariantMap content = ev.value("content").toMap();

            if (evType == "m.room.create") {
                if (content.value("type").toString() == "m.space") {
                    isSpace = true;
                }
            } else if (evType == "m.bridge" || evType == "uk.half-shot.bridge" || evType == "com.beeper.bridge") {
                hasBridgeState = true;
                QString chanId = content.value("channel").toMap().value("id").toString().toLower();
                if (chanId.contains("status@broadcast")) {
                    isBridgeStatus = true;
                } else if (chanId.contains("@newsletter") || chanId.contains("channel")) {
                    isBridgeChannel = true;
                }
            } else if (evType == "m.room.name") {
                QString n = content.value("name").toString();
                if (!n.isEmpty()) roomName = n;
            } else if (evType == "m.room.topic") {
                roomTopic = content.value("topic").toString();
            } else if (evType == "m.room.avatar") {
                roomAvatar = content.value("url").toString();
            } else if (evType == "m.room.power_levels") {
                hasPowerLevels = true;
                roomIsReadOnly = isReadOnlyFromPowerLevels(content) ? 1 : 0;
            } else if (evType == "m.room.member") {
                QString membership = content.value("membership").toString();
                QString uid = ev.value("state_key").toString();
                if (membership == "join" || membership == "invite") {
                    QString dname = content.value("displayname").toString();
                    if (dname.isEmpty()) dname = uid;
                    memberNames[uid] = dname;
                    QString av = content.value("avatar_url").toString();
                    if (!av.isEmpty()) memberAvatars[uid] = av;
                }
            }
        }

        if (isSpace) continue;
        bool isBridgeBotRoom = false;
        QStringList allSettingKeys = settings.allKeys();
        for (int ki = 0; ki < allSettingKeys.size(); ++ki) {
            if (allSettingKeys.at(ki).startsWith("bridge_bot_room_") &&
                settings.value(allSettingKeys.at(ki)).toString() == roomId) {
                isBridgeBotRoom = true;
                break;
            }
        }
        if (!isBridgeBotRoom && isInitial && !hasBridgeState && !roomName.isEmpty() && roomName.toLower().contains("bridge bot")) {
            isBridgeBotRoom = true;
        }
        // Fallback only on full initial sync for unbridged, unnamed rooms whose ONLY non-self member(s) are bridge bots
        // (never relies on member count; real bridged DMs & 1-2 member groups carry m.bridge / uk.half-shot.bridge or a room name).
        if (!isBridgeBotRoom && isInitial && !hasBridgeState && roomName.isEmpty()) {
            bool hasBotMember = false;
            bool hasNonBotOtherMember = false;
            for (QMap<QString, QString>::const_iterator mit = memberNames.begin(); mit != memberNames.end(); ++mit) {
                QString uid = mit.key();
                if (uid == m_userId) continue;
                QString lowMember = uid.toLower();
                if (lowMember.endsWith("bot:beeper.local") || lowMember.endsWith("bot:beeper.com")) {
                    hasBotMember = true;
                } else {
                    hasNonBotOtherMember = true;
                }
            }
            if (hasBotMember && !hasNonBotOtherMember) {
                isBridgeBotRoom = true;
            }
        }
        if (isBridgeBotRoom) {
            QSqlQuery delBot(chatDb);
            delBot.prepare("DELETE FROM chats WHERE id = ?");
            delBot.addBindValue(roomId);
            delBot.exec();
            continue;
        }

        // Load existing chat metadata so incremental /sync never overwrites title/avatar/accountID/participants
        bool hasExistingChat = false;
        QString existingAccountID, existingNetwork, existingTitle, existingDesc, existingImg, existingType;
        QString existingParticipants, existingPreview, existingLastActivity, existingLastReadKey;
        int existingIsReadOnly = 0, existingMuted = 0, existingPinned = 0, existingArchived = 0, existingUnread = 0;
        {
            QSqlQuery eq(chatDb);
            eq.prepare("SELECT accountID, network, title, description, imgURL, type, isReadOnly, isMuted, isPinned, isArchived, "
                       "participants_json, preview_json, lastActivity, unreadCount, lastReadMessageSortKey FROM chats WHERE id = ?");
            eq.addBindValue(roomId);
            if (eq.exec() && eq.next()) {
                hasExistingChat = true;
                existingAccountID = eq.value(0).toString();
                existingNetwork = eq.value(1).toString();
                existingTitle = eq.value(2).toString();
                existingDesc = eq.value(3).toString();
                existingImg = eq.value(4).toString();
                existingType = eq.value(5).toString();
                existingIsReadOnly = eq.value(6).toInt();
                existingMuted = eq.value(7).toInt();
                existingPinned = eq.value(8).toInt();
                existingArchived = eq.value(9).toInt();
                existingParticipants = eq.value(10).toString();
                existingPreview = eq.value(11).toString();
                existingLastActivity = eq.value(12).toString();
                existingUnread = eq.value(13).toInt();
                existingLastReadKey = eq.value(14).toString();

                // Merge existing participants_json into memberNames & memberAvatars so incremental sync never loses members
                if (!existingParticipants.isEmpty()) {
                    QVariantMap pObj = jda.loadFromBuffer(existingParticipants.toUtf8()).toMap();
                    QVariantList pList = pObj.value("items").toList();
                    for (int pi = 0; pi < pList.size(); ++pi) {
                        QVariantMap pm = pList.at(pi).toMap();
                        QString puid = pm.value("id").toString();
                        QString pname = pm.value("fullName").toString();
                        QString pav = pm.value("imgURL").toString();
                        if (!puid.isEmpty() && !pname.isEmpty() && (!memberNames.contains(puid) || memberNames.value(puid).startsWith("@"))) {
                            memberNames[puid] = pname;
                        }
                        if (!puid.isEmpty() && !pav.isEmpty() && !memberAvatars.contains(puid)) {
                            memberAvatars[puid] = pav;
                        }
                    }
                }
            }
        }

        QString accountID = detectAccountForRoom(stateEvents, timelineEvents, allKnownAccounts);
        if (!isInitial && accountID == "matrix" && hasExistingChat && !existingAccountID.isEmpty()) {
            accountID = existingAccountID;
        }
        if (!m_activeAccountIDs.isEmpty() && !m_activeAccountIDs.contains(accountID)) {
            continue;
        }

        QString networkDisplay = settings.value("network_mapping/" + accountID,
                                                hasExistingChat && !existingNetwork.isEmpty() ? existingNetwork : accountID).toString();

        // Determine DM peer name/avatar if roomName is empty
        int nonBotOthers = 0;
        bool isMetaAiRoom = false;
        QString peerName;
        QString peerAvatar;
        QVariantList participantsItems;
        for (QMap<QString, QString>::const_iterator mit = memberNames.begin(); mit != memberNames.end(); ++mit) {
            QString uid = mit.key();
            QString dname = mit.value();
            bool isSelf = (uid == m_userId);
            QString lowUid = uid.toLower();
            if (lowUid.contains("bot-867051314767696") || lowUid.contains("13135550002")) {
                isMetaAiRoom = true;
                if (dname.isEmpty() || dname.compare("Unknown user", Qt::CaseInsensitive) == 0 || dname.startsWith("@")) {
                    dname = "Meta AI";
                }
            }
            QVariantMap p;
            p["id"] = uid;
            p["fullName"] = dname;
            p["isSelf"] = isSelf;
            if (memberAvatars.contains(uid)) p["imgURL"] = memberAvatars.value(uid);
            participantsItems.append(p);

            if (!isSelf && !uid.contains("bot:", Qt::CaseInsensitive)) {
                nonBotOthers++;
                if (peerName.isEmpty()) {
                    peerName = dname;
                    peerAvatar = memberAvatars.value(uid);
                }
            }
        }

        if (isMetaAiRoom && (roomName.isEmpty() || roomName.compare("Unknown user", Qt::CaseInsensitive) == 0)) {
            roomName = "Meta AI";
        }
        if (roomName.isEmpty()) {
            if (hasExistingChat && !existingTitle.isEmpty() && !existingTitle.startsWith("!")) {
                roomName = existingTitle;
            } else if (!peerName.isEmpty() && !peerName.startsWith("@")) {
                roomName = peerName;
            } else {
                roomName = !peerName.isEmpty() ? peerName : roomId;
            }
        }
        if (roomAvatar.isEmpty()) {
            if (hasExistingChat && !existingImg.isEmpty()) {
                roomAvatar = existingImg;
            } else {
                roomAvatar = peerAvatar;
            }
        }
        if (roomTopic.isEmpty() && hasExistingChat) {
            roomTopic = existingDesc;
        }
        int joinedMemberCount = roomObj.value("summary").toMap().value("m.joined_member_count", 0).toInt();
        int finalIsReadOnly = hasPowerLevels ? roomIsReadOnly : existingIsReadOnly;
        QString chatType;
        if (isBridgeStatus || (hasExistingChat && existingType == "status") ||
            roomName.compare("Status", Qt::CaseInsensitive) == 0 ||
            roomName.compare("Status Broadcast", Qt::CaseInsensitive) == 0) {
            chatType = "status";
        } else if (isBridgeChannel || (hasExistingChat && existingType == "channel") ||
                   (finalIsReadOnly == 1 && nonBotOthers <= 1 && joinedMemberCount <= 3)) {
            chatType = "channel";
        } else if (hasExistingChat && existingType == "group") {
            chatType = "group";
        } else if (nonBotOthers > 1 || joinedMemberCount > 3) {
            chatType = "group";
        } else if (hasExistingChat && !existingType.isEmpty()) {
            chatType = existingType;
        } else {
            chatType = "single";
        }

        // Capture latest saved message timestamp before inserting this sync's events (stop boundary for limited-timeline gap backfill)
        qint64 preSyncLatestMsgTs = 0;
        if (!isInitial && timelineLimited && !timelinePrevBatch.isEmpty()) {
            QSqlQuery maxQ(msgDb);
            maxQ.prepare("SELECT MAX(sortKey) FROM messages WHERE chatID = ?");
            maxQ.addBindValue(roomId);
            if (maxQ.exec() && maxQ.next()) {
                preSyncLatestMsgTs = maxQ.value(0).toString().toLongLong();
            }
        }

        // Process timeline events
        qint64 latestTs = 0;
        qint64 latestTimelineTs = 0;
        QVariantMap latestPreview;
        int incomingFromOthers = 0;
        int savedInRoom = 0;
        bool selfSentInTimeline = false;

        if (timelineEvents.isEmpty()) {
            roomsEmptyTimeline++;
        } else {
            roomsWithTimeline++;
            totalTimelineEvents += timelineEvents.size();
        }

        for (int i = 0; i < timelineEvents.size(); ++i) {
            QVariantMap ev = timelineEvents.at(i).toMap();
            QString evId = ev.value("event_id").toString();
            QString evType = ev.value("type").toString();
            QString senderId = ev.value("sender").toString();
            qint64 tsMs = ev.value("origin_server_ts").toLongLong();
            QVariantMap content = ev.value("content").toMap();

            if (evId.isEmpty()) continue;

            // Decrypt if m.room.encrypted
            if (evType == "m.room.encrypted") {
                if (m_crypto) {
                    QVariantMap decrypted = m_crypto->decryptMegolmEvent(roomId, content);
                    if (!decrypted.isEmpty()) {
                        evType = decrypted.value("type").toString();
                        content = decrypted.value("content").toMap();
                    } else {
                        // Show placeholder so user knows an encrypted message exists
                        evType = "m.room.message";
                        content.clear();
                        content["msgtype"] = "m.text";
                        content["body"] = "[Encrypted message]";
                    }
                }
            }

                if (evType == "m.sticker") {
                evType = "m.room.message";
                content["msgtype"] = "m.sticker";
            }

            // Track activity timestamp for real chat events (excluding bulk bridge metadata like room_features)
            if (tsMs > latestTimelineTs && evType != "com.beeper.room_features" && !ev.contains("state_key")) {
                latestTimelineTs = tsMs;
            }

            if (evType != "m.room.message") {
                skippedTypeCounts[evType] = skippedTypeCounts.value(evType, 0) + 1;
                if (evType == "m.reaction") {
                    QVariantMap rel = content.value("m.relates_to").toMap();
                    QString targetId = rel.value("event_id").toString();
                    QString rKey = rel.value("key").toString();
                    if (!targetId.isEmpty() && !rKey.isEmpty()) {
                        if (applyReactionToDb(msgDb, targetId, senderId, rKey, evId)) {
                            chatMetadataChanged = true;
                        }
                    }
                } else if (evType == "m.room.redaction") {
                    QString redactedId = ev.value("redacts").toString();
                    if (!redactedId.isEmpty()) {
                        // 1. Mark redacted message itself as deleted in messages.db
                        QSqlQuery delMsg(msgDb);
                        delMsg.prepare("UPDATE messages SET isDeleted = 1 WHERE id = ?");
                        delMsg.addBindValue(redactedId);
                        if (delMsg.exec() && delMsg.numRowsAffected() > 0) {
                            chatMetadataChanged = true;
                        }

                        // 2. Remove redacted reaction if it matches an eventId in any message's reactions JSON
                        QSqlQuery fq(msgDb);
                        fq.prepare("SELECT id, reactions FROM messages WHERE chatID = ? AND reactions LIKE ?");
                        fq.addBindValue(roomId);
                        fq.addBindValue("%" + redactedId + "%");
                        if (fq.exec()) {
                            while (fq.next()) {
                                QString mId = fq.value(0).toString();
                                QVariantList rList = jda.loadFromBuffer(fq.value(1).toString().toUtf8()).toList();
                                QVariantList filtered;
                                bool changed = false;
                                for (int ri = 0; ri < rList.size(); ++ri) {
                                    if (rList.at(ri).toMap().value("eventId").toString() == redactedId) {
                                        changed = true;
                                    } else {
                                        filtered.append(rList.at(ri));
                                    }
                                }
                                if (changed) {
                                    QByteArray outBuf;
                                    jda.saveToBuffer(filtered, &outBuf);
                                    QSqlQuery ru(msgDb);
                                    ru.prepare("UPDATE messages SET reactions = ? WHERE id = ?");
                                    ru.addBindValue(QString::fromUtf8(outBuf));
                                    ru.addBindValue(mId);
                                    ru.exec();
                                    chatMetadataChanged = true;
                                }
                            }
                        }
                    }
                } else if (evType == "com.beeper.message_send_status") {
                    QString st = content.value("status").toString();
                    if (st == "SUCCESS") {
                        QString targetId = content.value("m.relates_to").toMap().value("event_id").toString();
                        if (!targetId.isEmpty()) {
                            QSqlQuery sel(msgDb);
                            sel.prepare("SELECT seen FROM messages WHERE id = ?");
                            sel.addBindValue(targetId);
                            QVariantMap seenMap;
                            if (sel.exec() && sel.next()) {
                                QString oldSeen = sel.value(0).toString();
                                if (!oldSeen.isEmpty()) seenMap = jda.loadFromBuffer(oldSeen.toUtf8()).toMap();
                            }
                            seenMap["_delivered"] = true;
                            QByteArray seenBuf;
                            jda.saveToBuffer(seenMap, &seenBuf);
                            QSqlQuery upd(msgDb);
                            upd.prepare("UPDATE messages SET seen = ? WHERE id = ?");
                            upd.addBindValue(QString::fromUtf8(seenBuf));
                            upd.addBindValue(targetId);
                            upd.exec();
                            chatMetadataChanged = true;
                        }
                    } else {
                        QByteArray dbgBuf;
                        jda.saveToBuffer(content, &dbgBuf);
                        qDebug() << "[MatrixSync] Bridge send error:" << dbgBuf.left(300);
                    }
                }
                continue;
            }

            QString msgTypeStr = content.value("msgtype").toString();
            QString plainBody = content.value("body").toString();
            QString textBody = plainBody;
            if (content.value("format").toString() == "org.matrix.custom.html") {
                QString html = content.value("formatted_body").toString();
                int rStart = html.indexOf("<mx-reply>", 0, Qt::CaseInsensitive);
                while (rStart != -1) {
                    int rEnd = html.indexOf("</mx-reply>", rStart, Qt::CaseInsensitive);
                    if (rEnd != -1) html.remove(rStart, (rEnd + 11) - rStart);
                    else break;
                    rStart = html.indexOf("<mx-reply>", 0, Qt::CaseInsensitive);
                }
                if (!html.trimmed().isEmpty()) textBody = html.trimmed();
            }
            QString linkedMsgId;

            // Handle reply
            QVariantMap relatesTo = content.value("m.relates_to").toMap();
            if (relatesTo.contains("m.in_reply_to")) {
                linkedMsgId = relatesTo.value("m.in_reply_to").toMap().value("event_id").toString();
            }
            // Handle edit (m.replace)
            if (relatesTo.value("rel_type").toString() == "m.replace") {
                QString targetId = relatesTo.value("event_id").toString();
                QVariantMap newContent = content.value("m.new_content").toMap();
                QString newBody = newContent.value("body").toString();
                if (newContent.value("format").toString() == "org.matrix.custom.html") {
                    QString nh = newContent.value("formatted_body").toString().trimmed();
                    if (!nh.isEmpty()) newBody = nh;
                }
                if (!targetId.isEmpty() && !newBody.isEmpty()) {
                    QSqlQuery upd(msgDb);
                    upd.prepare("UPDATE messages SET text = ?, editedTimestamp = ? WHERE id = ?");
                    upd.addBindValue(newBody);
                    upd.addBindValue(isoTimestampFromMs(tsMs));
                    upd.addBindValue(targetId);
                    upd.exec();
                }
                continue;
            }

            QString bbType = "TEXT";
            QVariantList attachments;
            if (msgTypeStr == "m.image" || msgTypeStr == "m.sticker" || msgTypeStr == "m.video" || msgTypeStr == "m.audio" || msgTypeStr == "m.file") {
                QVariantMap att;
                QString mxcUrl = content.value("url").toString();
                if (content.contains("file")) {
                    QVariantMap fileObj = content.value("file").toMap();
                    if (mxcUrl.isEmpty()) mxcUrl = fileObj.value("url").toString();
                    QString encKey = fileObj.value("key").toMap().value("k").toString();
                    QString encIv = fileObj.value("iv").toString();
                    if (!encKey.isEmpty() && !encIv.isEmpty()) {
                        att["encKey"] = encKey;
                        att["encIv"] = encIv;
                    }
                    QString floeKey = fileObj.value("floe_key").toString();
                    QString floeHeader = fileObj.value("floe_header").toString();
                    if (!floeKey.isEmpty() && !floeHeader.isEmpty()) {
                        att["floeKey"] = floeKey;
                        att["floeHeader"] = floeHeader;
                    }
                }
                QVariantMap info = content.value("info").toMap();
                QString fname = content.value("filename").toString();
                if (fname.isEmpty()) fname = textBody;
                att["id"] = mxcUrl;
                att["srcURL"] = mxcUrl;
                att["fileName"] = fname;
                att["mimeType"] = info.value("mimetype").toString();
                att["fileSize"] = info.value("size").toLongLong();
                if (info.contains("w") && info.contains("h")) {
                    QVariantMap sz;
                    sz["width"] = info.value("w").toInt();
                    sz["height"] = info.value("h").toInt();
                    att["size"] = sz;
                }
                if (content.contains("org.matrix.msc3245.voice")) {
                    att["isVoiceNote"] = true;
                }

                if (msgTypeStr == "m.sticker") { bbType = "STICKER"; att["type"] = "sticker"; textBody = ""; }
                else if (msgTypeStr == "m.image") { bbType = "IMAGE"; att["type"] = "img"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
                else if (msgTypeStr == "m.video") { bbType = "VIDEO"; att["type"] = "video"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
                else if (msgTypeStr == "m.audio") { bbType = "AUDIO"; att["type"] = "audio"; if (isBareMediaFilename(textBody, fname)) textBody = ""; }
                else { bbType = "FILE"; att["type"] = "unknown"; if (textBody.trimmed().compare(fname.trimmed(), Qt::CaseInsensitive) == 0) textBody = ""; }

                attachments.append(att);
            } else if (msgTypeStr == "m.location") {
                bbType = "LOCATION";
                QString geoUri = content.value("geo_uri").toString();
                QVariantMap att;
                att["type"] = "location";
                att["geoUri"] = geoUri;
                att["label"] = textBody;
                QRegExp geoRx("geo:(-?[0-9]+\\.?[0-9]*),(-?[0-9]+\\.?[0-9]*)");
                if (geoRx.indexIn(geoUri) != -1) {
                    att["lat"] = geoRx.cap(1).toDouble();
                    att["lon"] = geoRx.cap(2).toDouble();
                }
                attachments.append(att);
            } else if (content.contains("com.beeper.linkpreviews")) {
                QVariantList lps = content.value("com.beeper.linkpreviews").toList();
                if (!lps.isEmpty()) {
                    QVariantMap lp = lps.first().toMap();
                    QVariantMap att;
                    att["type"] = "link_preview";
                    att["url"] = lp.value("matched_url", lp.value("og:url")).toString();
                    att["title"] = lp.value("og:title").toString();
                    att["description"] = lp.value("og:description").toString();
                    att["siteName"] = lp.value("og:site_name").toString();
                    QString lpImg = lp.value("og:image").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("og:image:secure_url").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("og:image:url").toString();
                if (lpImg.isEmpty()) lpImg = lp.value("beeper:image").toString();
                if (lpImg.isEmpty() && lp.value("og:image").type() == QVariant::Map) {
                    lpImg = lp.value("og:image").toMap().value("url").toString();
                }
                att["imageUrl"] = lpImg;
                    if (!att["url"].toString().isEmpty()) {
                        attachments.append(att);
                    }
                }
            }

            QString senderName = memberNames.value(senderId, senderId);
            bool isSender = (senderId == m_userId);
            QString isoTs = isoTimestampFromMs(tsMs);
            QString sortKey = sortKeyFromMs(tsMs);

            QString attJson;
            if (!attachments.isEmpty()) {
                QByteArray buf;
                jda.saveToBuffer(attachments, &buf);
                attJson = QString::fromUtf8(buf);
            }

            upsertMsg.bindValue(0, evId);
            upsertMsg.bindValue(1, roomId);
            upsertMsg.bindValue(2, accountID);
            upsertMsg.bindValue(3, senderId);
            upsertMsg.bindValue(4, senderName);
            upsertMsg.bindValue(5, isoTs);
            upsertMsg.bindValue(6, sortKey);
            upsertMsg.bindValue(7, bbType);
            upsertMsg.bindValue(8, textBody);
            upsertMsg.bindValue(9, isSender ? 1 : 0);
            upsertMsg.bindValue(10, 0);
            upsertMsg.bindValue(11, attJson);
            upsertMsg.bindValue(12, "");
            upsertMsg.bindValue(13, "");
            upsertMsg.bindValue(14, 0);
            upsertMsg.bindValue(15, linkedMsgId);
            upsertMsg.bindValue(16, "");
            upsertMsg.bindValue(17, "");
            upsertMsg.exec();
            totalMsgs++;
            savedInRoom++;

            if (tsMs >= latestTs) {
                latestTs = tsMs;
                latestPreview["id"] = evId;
                latestPreview["senderID"] = senderId;
                latestPreview["senderName"] = senderName;
                latestPreview["timestamp"] = isoTs;
                latestPreview["type"] = bbType;
                latestPreview["text"] = plainBody.isEmpty() ? textBody : plainBody;
                latestPreview["isSender"] = isSender;
            }

            if (!isSender) {
                incomingFromOthers++;
            } else {
                selfSentInTimeline = true;
            }

            if (!isInitial && !isSender && (!textBody.isEmpty() || bbType != "TEXT")) {
                QVariantMap n;
                n["accountID"] = accountID;
                n["roomId"] = roomId;
                n["senderName"] = senderName;
                n["bbType"] = bbType;
                n["textBody"] = plainBody.isEmpty() ? textBody : plainBody;
                pendingNotifications.append(n);
            }
        }

        // Parse ephemeral m.receipt read receipts (turns sent ✓✓ blue when recipient reads)
        qint64 roomLatestReadTs = existingLastReadKey.toLongLong();
        bool selfReadInReceipt = false;
        QVariantList ephemeralEvents = roomObj.value("ephemeral").toMap().value("events").toList();
        for (int ei = 0; ei < ephemeralEvents.size(); ++ei) {
            QVariantMap eev = ephemeralEvents.at(ei).toMap();
            if (eev.value("type").toString() != "m.receipt") continue;
            QVariantMap rContent = eev.value("content").toMap();
            for (QVariantMap::const_iterator evit = rContent.begin(); evit != rContent.end(); ++evit) {
                QString targetEventId = evit.key();
                QVariantMap mRead = evit.value().toMap().value("m.read").toMap();
                if (mRead.isEmpty()) continue;
                if (mRead.contains(m_userId)) {
                    selfReadInReceipt = true;
                }

                QVariantMap seenMap;
                QSqlQuery sel(msgDb);
                sel.prepare("SELECT seen, sortKey FROM messages WHERE id = ?");
                sel.addBindValue(targetEventId);
                qint64 targetMsgTs = 0;
                if (sel.exec() && sel.next()) {
                    QString oldSeen = sel.value(0).toString();
                    if (!oldSeen.isEmpty()) seenMap = jda.loadFromBuffer(oldSeen.toUtf8()).toMap();
                    targetMsgTs = sel.value(1).toString().toLongLong();
                }

                bool hasOtherReader = false;
                for (QVariantMap::const_iterator uit = mRead.begin(); uit != mRead.end(); ++uit) {
                    QString readerId = uit.key();
                    QString readerLower = readerId.toLower();
                    if (readerId.isEmpty() || readerId == m_userId) continue;
                    // Ignore bridge bots (@whatsappbot:beeper.com, @telegrambot:beeper.com, etc.)
                    // which send m.read receipts when bridging, NOT when the human recipient reads!
                    if (readerLower.contains("bot:") || readerLower.startsWith("@beeper:") || readerLower.startsWith("@hungrysrv:")) {
                        continue;
                    }
                    qint64 rTs = uit.value().toMap().value("ts", 0).toLongLong();
                    seenMap[readerId] = rTs;
                    seenMap["_delivered"] = true;
                    hasOtherReader = true;
                    // Only advance room-level read watermark using the ACTUAL message timestamp, NEVER rTs (receipt arrival time)!
                    if (targetMsgTs > 0 && targetMsgTs > roomLatestReadTs) {
                        roomLatestReadTs = targetMsgTs;
                    }
                }
                if (hasOtherReader) {
                    QByteArray seenBuf;
                    jda.saveToBuffer(seenMap, &seenBuf);
                    QSqlQuery seenUpd(msgDb);
                    seenUpd.prepare("UPDATE messages SET seen = ? WHERE id = ?");
                    seenUpd.addBindValue(QString::fromUtf8(seenBuf));
                    seenUpd.addBindValue(targetEventId);
                    seenUpd.exec();
                    chatMetadataChanged = true;
                }
            }
        }
        QString finalLastReadKey = roomLatestReadTs > 0 ? QString::number(roomLatestReadTs) : existingLastReadKey;

        // Save chat row (preserving existing metadata on incremental sync)
        QString participantsJsonFinal = existingParticipants;
        if (!participantsItems.isEmpty() && (!hasExistingChat || !stateEvents.isEmpty())) {
            QVariantMap participantsObj;
            participantsObj["items"] = participantsItems;
            QByteArray pBuf;
            jda.saveToBuffer(participantsObj, &pBuf);
            participantsJsonFinal = QString::fromUtf8(pBuf);
        }

        QString previewJsonFinal = existingPreview;
        if (!latestPreview.isEmpty()) {
            QByteArray prevBuf;
            jda.saveToBuffer(latestPreview, &prevBuf);
            previewJsonFinal = QString::fromUtf8(prevBuf);
        }

        // Parse room account_data (m.tag for pinned/archived, m.marked_unread) & mute state BEFORE unreadCount
        int finalPinned = existingPinned;
        int finalArchived = existingArchived;
        int finalMarkedUnread = 0;
        int finalMuted = hasPushRules ? (mutedRooms.contains(roomId) ? 1 : 0) : existingMuted;

        QVariantList roomAccData = roomObj.value("account_data").toMap().value("events").toList();
        for (int ai = 0; ai < roomAccData.size(); ++ai) {
            QVariantMap aev = roomAccData.at(ai).toMap();
            QString aType = aev.value("type").toString();
            QVariantMap aContent = aev.value("content").toMap();
            if (aType == "m.tag") {
                QVariantMap tags = aContent.value("tags").toMap();
                int newPinned = tags.contains("m.favourite") ? 1 : 0;
                int newArchived = tags.contains("m.lowpriority") ? 1 : 0;
                if (newPinned != finalPinned || newArchived != finalArchived) {
                    chatMetadataChanged = true;
                }
                finalPinned = newPinned;
                finalArchived = newArchived;
            } else if (aType == "m.marked_unread" || aType == "com.famedly.marked_unread") {
                finalMarkedUnread = aContent.value("unread", false).toBool() ? 1 : 0;
            }
        }
        if (finalPinned) pinnedRoomsCount++;

        // Compute unreadCount: for muted rooms Matrix sets notification_count=0 (dont_notify),
        // so prefer MSC2654 unread_count or track incoming messages while preserving unread state!
        QVariantMap unreadNotifObj = roomObj.value("unread_notifications").toMap();
        int unreadCount = existingUnread;
        if (roomObj.contains("org.matrix.msc2654.unread_count")) {
            unreadCount = roomObj.value("org.matrix.msc2654.unread_count", 0).toInt();
        } else if (unreadNotifObj.contains("org.matrix.msc2654.unread_count")) {
            unreadCount = unreadNotifObj.value("org.matrix.msc2654.unread_count", 0).toInt();
        } else if (finalMuted == 1) {
            if (selfReadInReceipt || selfSentInTimeline) {
                unreadCount = 0;
            } else if (!isInitial && incomingFromOthers > 0) {
                unreadCount = existingUnread + incomingFromOthers;
            } else {
                unreadCount = existingUnread;
            }
        } else if (unreadNotifObj.contains("notification_count")) {
            unreadCount = unreadNotifObj.value("notification_count", 0).toInt();
        } else if (!isInitial && incomingFromOthers > 0) {
            unreadCount = existingUnread + incomingFromOthers;
        }
        if (selfReadInReceipt && incomingFromOthers == 0) {
            unreadCount = 0;
        }

        qint64 effectiveTs = latestTs > 0 ? latestTs : latestTimelineTs;
        QString lastActivity = effectiveTs > 0
                               ? isoTimestampFromMs(effectiveTs)
                               : (hasExistingChat && !existingLastActivity.isEmpty() ? existingLastActivity : QString(""));
        if (hasExistingChat && !existingLastActivity.isEmpty() && existingLastActivity > lastActivity) {
            lastActivity = existingLastActivity;
        }

        if (hasPowerLevels && hasExistingChat && finalIsReadOnly != existingIsReadOnly) {
            chatMetadataChanged = true;
            readOnlyChanges.append(qMakePair(roomId, finalIsReadOnly == 1));
        }

        upsertChat.bindValue(0, roomId);
        upsertChat.bindValue(1, roomId);
        upsertChat.bindValue(2, accountID);
        upsertChat.bindValue(3, networkDisplay);
        upsertChat.bindValue(4, roomName);
        upsertChat.bindValue(5, roomTopic);
        upsertChat.bindValue(6, roomAvatar);
        upsertChat.bindValue(7, chatType);
        upsertChat.bindValue(8, finalIsReadOnly);
        upsertChat.bindValue(9, lastActivity);
        upsertChat.bindValue(10, unreadCount);
        upsertChat.bindValue(11, 0);
        upsertChat.bindValue(12, finalLastReadKey);
        upsertChat.bindValue(13, "");
        upsertChat.bindValue(14, "");
        upsertChat.bindValue(15, "");
        upsertChat.bindValue(16, finalArchived);
        upsertChat.bindValue(17, finalMarkedUnread);
        upsertChat.bindValue(18, finalMuted);
        upsertChat.bindValue(19, finalPinned);
        upsertChat.bindValue(20, finalArchived);
        upsertChat.bindValue(21, 0);
        upsertChat.bindValue(22, participantsJsonFinal);
        upsertChat.bindValue(23, "");
        upsertChat.bindValue(24, previewJsonFinal);
        upsertChat.exec();
        outChatsProcessed++;

        if (isInitial && (previewJsonFinal.isEmpty() || savedInRoom < 20)) {
            if (finalPinned || unreadCount > 0) {
                priorityBackfillRooms.append(qMakePair(roomId, accountID));
            } else {
                normalBackfillRooms.append(qMakePair(roomId, accountID));
            }
        } else if (!isInitial && timelineLimited && !timelinePrevBatch.isEmpty() && !m_gapBackfillActiveRooms.contains(roomId)) {
            GapBackfillJob job;
            job.roomId = roomId;
            job.accountId = accountID;
            job.fromToken = timelinePrevBatch;
            job.stopAtTsMs = preSyncLatestMsgTs;
            job.pagesRemaining = (preSyncLatestMsgTs > 0) ? 10 : 1;
            gapBackfillJobs.append(job);
        }
    }

    // Apply global m.push_rules mute state to all chats in DB (covers incremental mute/unmute of rooms not in joinRooms)
    if (hasPushRules) {
        QSqlQuery clearMute(chatDb);
        clearMute.exec("UPDATE chats SET isMuted = 0");
        if (!mutedRooms.isEmpty()) {
            QSqlQuery setMute(chatDb);
            setMute.prepare("UPDATE chats SET isMuted = 1 WHERE id = ?");
            foreach (const QString &mrid, mutedRooms) {
                setMute.addBindValue(mrid);
                setMute.exec();
            }
        }
        chatMetadataChanged = true;
    }

    msgDb.commit();
    chatDb.commit();

    for (int ri = 0; ri < readOnlyChanges.size(); ++ri) {
        emit roomReadOnlyChanged(readOnlyChanges.at(ri).first, readOnlyChanges.at(ri).second);
    }

    for (int ni = 0; ni < pendingNotifications.size(); ++ni) {
        const QVariantMap &n = pendingNotifications.at(ni);
        emit incomingMessageNotification(n.value("accountID").toString(),
                                         n.value("roomId").toString(),
                                         n.value("senderName").toString(),
                                         n.value("bbType").toString(),
                                         n.value("textBody").toString());
    }

    qDebug() << "[MatrixSync] Saved" << outChatsProcessed << "chats and" << totalMsgs << "messages."
             << "pinned:" << pinnedRoomsCount
             << "muted:" << mutedRooms.size()
             << "roomsWithTimeline:" << roomsWithTimeline
             << "emptyTimeline:" << roomsEmptyTimeline
             << "totalTimelineEvs:" << totalTimelineEvents;
    if (!skippedTypeCounts.isEmpty()) {
        qDebug() << "[MatrixSync] Skipped timeline event types:" << skippedTypeCounts;
    }

    if (isInitial && (!priorityBackfillRooms.isEmpty() || !normalBackfillRooms.isEmpty())) {
        m_previewBackfillQueue.clear();
        m_previewBackfillQueue.append(priorityBackfillRooms);
        m_previewBackfillQueue.append(normalBackfillRooms);
        m_previewBackfillDoneSinceRefresh = 0;
        m_initialBackfillTotal = m_previewBackfillQueue.size();
        m_initialBackfillCompleted = 0;
        m_initialSyncWaitingBackfill = true;
        qDebug() << "[MatrixSync] Queued" << m_previewBackfillQueue.size() << "selected-network rooms for 20-msg initial backfill";
    }
    if (!isInitial && !gapBackfillJobs.isEmpty()) {
        for (int gi = 0; gi < gapBackfillJobs.size(); ++gi) {
            const GapBackfillJob &job = gapBackfillJobs.at(gi);
            if (!m_gapBackfillActiveRooms.contains(job.roomId)) {
                m_gapBackfillActiveRooms.insert(job.roomId);
                m_gapBackfillQueue.append(job);
            }
        }
        qDebug() << "[MatrixSync] Queued" << gapBackfillJobs.size() << "limited room(s) for gap backfill";
        pumpGapBackfill();
    }
    return (!isInitial && chatMetadataChanged && totalMsgs == 0) ? 1 : totalMsgs;
}

static QString escapeHtmlBasic(const QString &s)
{
    QString out = s;
    out.replace("&", "&amp;");
    out.replace("<", "&lt;");
    out.replace(">", "&gt;");
    return out;
}

static QString outgoingMarkdownToMatrixHtml(const QString &text)
{
    // Only generate formatted_body when outgoing markdown markers are actually present
    if (!text.contains("```") && !text.contains('`') && !text.contains('*') && !text.contains('~')) {
        return QString();
    }

    QString raw = text;
    QStringList protectedHtml;
    bool didFormat = false;

    // 1. Protect multi-line code blocks ```...```
    QRegExp multiRe("```([^`]+)```");
    multiRe.setMinimal(true);
    int pos = 0;
    while ((pos = multiRe.indexIn(raw, pos)) != -1) {
        QString inner = multiRe.cap(1);
        while (inner.startsWith('\r') || inner.startsWith('\n')) inner.remove(0, 1);
        while (inner.endsWith('\r') || inner.endsWith('\n')) inner.chop(1);
        QString html = "<pre><code>" + escapeHtmlBasic(inner) + "</code></pre>";
        QString ph = QString("@@MTXPROT_%1@@").arg(protectedHtml.size());
        protectedHtml.append(html);
        raw.replace(pos, multiRe.matchedLength(), ph);
        pos += ph.length();
        didFormat = true;
    }

    // 2. Protect inline code `...`
    QRegExp singleRe("`([^`\\n]+)`");
    singleRe.setMinimal(true);
    pos = 0;
    while ((pos = singleRe.indexIn(raw, pos)) != -1) {
        QString html = "<code>" + escapeHtmlBasic(singleRe.cap(1)) + "</code>";
        QString ph = QString("@@MTXPROT_%1@@").arg(protectedHtml.size());
        protectedHtml.append(html);
        raw.replace(pos, singleRe.matchedLength(), ph);
        pos += ph.length();
        didFormat = true;
    }

    // 3. Protect URLs so * or ~ inside URLs are untouched
    QRegExp urlRe("((?:https?|ftp)://[^\\s]+|www\\.[^\\s]+)");
    pos = 0;
    while ((pos = urlRe.indexIn(raw, pos)) != -1) {
        QString ph = QString("@@MTXPROT_%1@@").arg(protectedHtml.size());
        protectedHtml.append(escapeHtmlBasic(urlRe.cap(1)));
        raw.replace(pos, urlRe.matchedLength(), ph);
        pos += ph.length();
    }

    QString out = escapeHtmlBasic(raw);

    // 4. Bold (**text**), Italic (*text*), Strikethrough (~text~) matching formatToOutgoingMarkdown
    QRegExp boldRe("\\*\\*([^\\*\\n]+)\\*\\*");
    boldRe.setMinimal(true);
    if (boldRe.indexIn(out) != -1) {
        out.replace(boldRe, "<b>\\1</b>");
        didFormat = true;
    }

    QRegExp italicRe("\\*([^\\*\\n]+)\\*");
    italicRe.setMinimal(true);
    if (italicRe.indexIn(out) != -1) {
        out.replace(italicRe, "<i>\\1</i>");
        didFormat = true;
    }

    QRegExp strikeRe("~([^~\\n]+)~");
    strikeRe.setMinimal(true);
    if (strikeRe.indexIn(out) != -1) {
        out.replace(strikeRe, "<del>\\1</del>");
        didFormat = true;
    }

    if (!didFormat) return QString();

    out.replace("\n", "<br/>");
    for (int i = 0; i < protectedHtml.size(); ++i) {
        out.replace(QString("@@MTXPROT_%1@@").arg(i), protectedHtml.at(i));
    }
    return out;
}

void MatrixSync::sendMessage(const QString &roomId, const QString &pendingMsgId, const QString &text,
                             const QString &replyToEventId, const QVariantList &linkPreviews)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || text.trimmed().isEmpty()) return;

    QString formattedHtml = outgoingMarkdownToMatrixHtml(text);
    QString localStoredText = formattedHtml.isEmpty() ? text : formattedHtml;

    QVariantMap payload;
    payload["msgtype"] = "m.text";
    payload["body"] = text;
    if (!formattedHtml.isEmpty()) {
        payload["format"] = "org.matrix.custom.html";
        payload["formatted_body"] = formattedHtml;
    }
    if (!linkPreviews.isEmpty()) {
        payload["com.beeper.linkpreviews"] = linkPreviews;
        QVariantMap lp = linkPreviews.first().toMap();
        QVariantMap att;
        att["type"] = "link_preview";
        att["url"] = lp.value("matched_url", lp.value("og:url")).toString();
        att["title"] = lp.value("og:title").toString();
        att["description"] = lp.value("og:description").toString();
        att["siteName"] = lp.value("og:site_name").toString();
        att["imageUrl"] = lp.value("og:image").toString();
        QVariantList attList;
        attList.append(att);
        JsonDataAccess jda;
        QByteArray attBuf;
        jda.saveToBuffer(attList, &attBuf);
        QVariantMap meta;
        meta["type"] = "TEXT";
        meta["attachments"] = QString::fromUtf8(attBuf);
        meta["text"] = localStoredText;
        m_pendingSendMeta[pendingMsgId] = meta;
    }
    if (!replyToEventId.isEmpty()) {
        QVariantMap inReply;
        inReply["event_id"] = replyToEventId;
        QVariantMap relates;
        relates["m.in_reply_to"] = inReply;
        payload["m.relates_to"] = relates;
    }

    if (m_crypto) {
        m_pendingSendTexts[pendingMsgId] = localStoredText;
        qDebug() << "[MatrixSync] Encrypting outgoing message for room:" << roomId;
        m_crypto->encryptRoomEventAsync(pendingMsgId, roomId, "m.room.message", payload);
        return;
    }

    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.message/" + txnId);

    JsonDataAccess jda;
    QByteArray body;
    jda.saveToBuffer(payload, &body);

    qDebug() << "[MatrixSync] PUT sendMessage (plain) room:" << roomId;
    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("pendingMsgId", pendingMsgId);
    reply->setProperty("roomId", roomId);
    reply->setProperty("text", localStoredText);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

void MatrixSync::sendLocationMessage(const QString &roomId, const QString &pendingMsgId,
                                     double lat, double lon,
                                     const QString &label,
                                     const QString &replyToEventId)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty()) return;

    QString latStr = QString::number(lat, 'f', 6);
    QString lonStr = QString::number(lon, 'f', 6);
    QString geoUri = QString("geo:%1,%2").arg(latStr).arg(lonStr);
    QString bodyText = label.trimmed().isEmpty()
        ? QString("Location: %1, %2").arg(latStr).arg(lonStr)
        : label.trimmed();

    QVariantMap payload;
    payload["msgtype"] = "m.location";
    payload["body"] = bodyText;
    payload["geo_uri"] = geoUri;

    QVariantMap mscLoc;
    mscLoc["uri"] = geoUri;
    if (!label.trimmed().isEmpty()) {
        mscLoc["description"] = label.trimmed();
    }
    payload["org.matrix.msc3488.location"] = mscLoc;

    QVariantMap mscAsset;
    mscAsset["type"] = "m.pin";
    payload["org.matrix.msc3488.asset"] = mscAsset;
    payload["org.matrix.msc1767.text"] = bodyText;

    if (!replyToEventId.isEmpty()) {
        QVariantMap inReply;
        inReply["event_id"] = replyToEventId;
        QVariantMap relates;
        relates["m.in_reply_to"] = inReply;
        payload["m.relates_to"] = relates;
    }

    QVariantMap att;
    att["type"] = "location";
    att["geoUri"] = geoUri;
    att["lat"] = lat;
    att["lon"] = lon;
    att["label"] = label.trimmed();
    QVariantList attList;
    attList.append(att);
    JsonDataAccess jda;
    QByteArray attBuf;
    jda.saveToBuffer(attList, &attBuf);

    QVariantMap meta;
    meta["type"] = "LOCATION";
    meta["attachments"] = QString::fromUtf8(attBuf);
    meta["text"] = bodyText;
    m_pendingSendMeta[pendingMsgId] = meta;

    if (m_crypto) {
        m_pendingSendTexts[pendingMsgId] = bodyText;
        qDebug() << "[MatrixSync] Encrypting outgoing m.location for room:" << roomId << "geo:" << geoUri;
        m_crypto->encryptRoomEventAsync(pendingMsgId, roomId, "m.room.message", payload);
        return;
    }

    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.message/" + txnId);

    QByteArray body;
    jda.saveToBuffer(payload, &body);

    qDebug() << "[MatrixSync] PUT sendLocationMessage (plain) room:" << roomId << "geo:" << geoUri;
    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("pendingMsgId", pendingMsgId);
    reply->setProperty("roomId", roomId);
    reply->setProperty("text", bodyText);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

void MatrixSync::sendMediaMessage(const QString &roomId, const QString &pendingMsgId,
                                  const QString &mxcUrl, const QVariantMap &encryptedFileObj,
                                  const QString &fileName, const QString &mimeType,
                                  qint64 fileSize, int width, int height,
                                  const QString &caption, const QString &replyToEventId,
                                  bool isVoiceNote, int durationMs,
                                  const QVariantList &waveform)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || mxcUrl.isEmpty()) return;

    QString mimeLower = mimeType.toLower();
    QString msgtype = "m.file";
    QString bbType = "FILE";
    QString attType = "unknown";
    if (isVoiceNote) {
        msgtype = "m.audio"; bbType = "AUDIO"; attType = "audio";
    } else if (mimeLower.startsWith("image/")) {
        msgtype = "m.image"; bbType = "IMAGE"; attType = "img";
    } else if (mimeLower.startsWith("video/")) {
        msgtype = "m.video"; bbType = "VIDEO"; attType = "video";
    } else if (mimeLower.startsWith("audio/")) {
        msgtype = "m.audio"; bbType = "AUDIO"; attType = "audio";
    }

    QVariantMap fileObj = encryptedFileObj;
    fileObj["url"] = mxcUrl;

    QVariantMap info;
    info["mimetype"] = mimeType;
    if (fileSize > 0) info["size"] = fileSize;
    if (durationMs > 0) info["duration"] = durationMs;
    if (width > 0 && height > 0) {
        info["w"] = width;
        info["h"] = height;
    }

    QVariantMap payload;
    payload["msgtype"] = msgtype;
    payload["body"] = caption.trimmed().isEmpty() ? fileName : caption;
    payload["filename"] = fileName;
    payload["info"] = info;
    if (!encryptedFileObj.isEmpty()) {
        payload["file"] = fileObj;
    } else {
        payload["url"] = mxcUrl;
    }
    if (isVoiceNote) {
        payload["org.matrix.msc3245.voice"] = QVariantMap();
        QVariantMap mscAudio;
        if (durationMs > 0) mscAudio["duration"] = durationMs;
        if (!waveform.isEmpty()) mscAudio["waveform"] = waveform;
        payload["org.matrix.msc1767.audio"] = mscAudio;
    }

    if (!replyToEventId.isEmpty()) {
        QVariantMap inReply;
        inReply["event_id"] = replyToEventId;
        QVariantMap relates;
        relates["m.in_reply_to"] = inReply;
        payload["m.relates_to"] = relates;
    }

    // Build local DB attachment metadata so sent media shows immediately in chatUI
    QVariantMap localAtt;
    localAtt["id"] = mxcUrl;
    localAtt["srcURL"] = mxcUrl;
    localAtt["fileName"] = fileName;
    localAtt["mimeType"] = mimeType;
    localAtt["fileSize"] = fileSize;
    localAtt["type"] = attType;
    if (isVoiceNote) localAtt["isVoiceNote"] = true;
    if (width > 0 && height > 0) {
        QVariantMap sz;
        sz["width"] = width;
        sz["height"] = height;
        localAtt["size"] = sz;
    }
    if (!encryptedFileObj.isEmpty()) {
        localAtt["encKey"] = encryptedFileObj.value("key").toMap().value("k").toString();
        localAtt["encIv"] = encryptedFileObj.value("iv").toString();
    }
    QVariantList attList;
    attList.append(localAtt);
    JsonDataAccess jda;
    QByteArray attBuf;
    jda.saveToBuffer(attList, &attBuf);

    QVariantMap meta;
    meta["type"] = bbType;
    meta["attachments"] = QString::fromUtf8(attBuf);
    meta["text"] = caption;
    m_pendingSendMeta[pendingMsgId] = meta;

    if (m_crypto) {
        m_pendingSendTexts[pendingMsgId] = caption;
        qDebug() << "[MatrixSync] Encrypting outgoing" << msgtype << "for room:" << roomId << "mxc:" << mxcUrl;
        m_crypto->encryptRoomEventAsync(pendingMsgId, roomId, "m.room.message", payload);
        return;
    }

    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.message/" + txnId);
    QByteArray body;
    jda.saveToBuffer(payload, &body);

    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("pendingMsgId", pendingMsgId);
    reply->setProperty("roomId", roomId);
    reply->setProperty("text", caption);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

void MatrixSync::onEncryptedEventReady(const QString &pendingId, const QString &roomId, const QVariantMap &encryptedContent)
{
    QString text = m_pendingSendTexts.take(pendingId);
    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.encrypted/" + txnId);

    JsonDataAccess jda;
    QByteArray body;
    jda.saveToBuffer(encryptedContent, &body);

    if (m_pendingSendMeta.contains(pendingId) && m_pendingSendMeta.value(pendingId).value("isEdit").toBool()) {
        QVariantMap editMeta = m_pendingSendMeta.take(pendingId);
        QString targetEvId = editMeta.value("targetEventId").toString();
        QString newText = editMeta.value("newText").toString();
        qDebug() << "[MatrixSync] PUT encrypted m.replace edit room:" << roomId << "target:" << targetEvId;
        ModernHttpReply *reply = m_http->put(url, body, authHeaders());
        reply->setProperty("msgId", targetEvId);
        reply->setProperty("roomId", roomId);
        reply->setProperty("newText", newText);
        connect(reply, SIGNAL(finished()), this, SLOT(onEditReplyFinished()));
        return;
    }

    qDebug() << "[MatrixSync] PUT m.room.encrypted room:" << roomId << "bytes:" << body.size();
    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("pendingMsgId", pendingId);
    reply->setProperty("roomId", roomId);
    reply->setProperty("text", text);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

void MatrixSync::onEncryptEventFailed(const QString &pendingId, const QString &error)
{
    m_pendingSendTexts.remove(pendingId);
    m_pendingSendMeta.remove(pendingId);
    qWarning() << "[MatrixSync] Encryption failed for" << pendingId << ":" << error;
    emit messageSendFailed(pendingId, error);
}

void MatrixSync::onSendReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString pendingId = reply->property("pendingMsgId").toString();
    QString roomId = reply->property("roomId").toString();
    QString text = reply->property("text").toString();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixSync] onSendReplyFinished HTTP" << status << "err:" << err << "body:" << body.left(300);

    if (status >= 200 && status < 300) {
        JsonDataAccess jda;
        QString evId = jda.loadFromBuffer(body).toMap().value("event_id").toString();
        if (!evId.isEmpty()) {
            QString accId;
            QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
            if (chatDb.isOpen()) {
                QSqlQuery aq(chatDb);
                aq.prepare("SELECT accountID FROM chats WHERE id = ?");
                aq.addBindValue(roomId);
                if (aq.exec() && aq.next()) {
                    accId = aq.value(0).toString();
                }
            }
            QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
            if (msgDb.isOpen()) {
                qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                // Ensure sent message sorts after latest message in room even with slight device clock skew
                QSqlQuery maxQ(msgDb);
                maxQ.prepare("SELECT sortKey FROM messages WHERE chatID = ? ORDER BY sortKey DESC LIMIT 1");
                maxQ.addBindValue(roomId);
                if (maxQ.exec() && maxQ.next()) {
                    qint64 lastMs = maxQ.value(0).toString().toLongLong();
                    if (lastMs >= nowMs) nowMs = lastMs + 1;
                }
                QVariantMap sentMeta = m_pendingSendMeta.take(pendingId);
                QString msgTypeToSave = sentMeta.value("type", "TEXT").toString();
                QString attJsonToSave = sentMeta.value("attachments", "").toString();

                QSqlQuery ins(msgDb);
                ins.prepare("INSERT OR REPLACE INTO messages ("
                            "id, chatID, accountID, senderID, senderName, "
                            "timestamp, sortKey, type, text, isSender, isUnread, attachments, "
                            "reactions, editedTimestamp, isDeleted, linkedMessageID, mentions, seen) "
                            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
                ins.bindValue(0, evId);
                ins.bindValue(1, roomId);
                ins.bindValue(2, accId);
                ins.bindValue(3, m_userId);
                ins.bindValue(4, "You");
                ins.bindValue(5, isoTimestampFromMs(nowMs));
                ins.bindValue(6, sortKeyFromMs(nowMs));
                ins.bindValue(7, msgTypeToSave);
                ins.bindValue(8, text);
                ins.bindValue(9, 1);
                ins.bindValue(10, 0);
                ins.bindValue(11, attJsonToSave);
                ins.bindValue(12, "");
                ins.bindValue(13, "");
                ins.bindValue(14, 0);
                ins.bindValue(15, "");
                ins.bindValue(16, "");
                ins.bindValue(17, "");
                ins.exec();

                // Update chat list preview & lastActivity immediately so sent text/audio/media shows right away
                if (chatDb.isOpen()) {
                    QVariantMap prev;
                    prev["id"] = evId;
                    prev["senderID"] = m_userId;
                    prev["senderName"] = "You";
                    prev["timestamp"] = isoTimestampFromMs(nowMs);
                    prev["type"] = msgTypeToSave;
                    prev["text"] = text;
                    prev["isSender"] = true;
                    QByteArray prevBuf;
                    jda.saveToBuffer(prev, &prevBuf);
                    QSqlQuery updChat(chatDb);
                    updChat.prepare("UPDATE chats SET preview_json = ?, lastActivity = ? WHERE id = ?");
                    updChat.addBindValue(QString::fromUtf8(prevBuf));
                    updChat.addBindValue(isoTimestampFromMs(nowMs));
                    updChat.addBindValue(roomId);
                    updChat.exec();
                }
            }
        }
        emit messageSent(pendingId, evId);
    } else {
        emit messageSendFailed(pendingId, QString("HTTP %1: %2").arg(status).arg(err.isEmpty() ? QString::fromUtf8(body.left(120)) : err));
    }
}

void MatrixSync::markRoomRead(const QString &roomId, const QString &eventId)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || eventId.isEmpty()) return;
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QString encEv = QString::fromLatin1(QUrl::toPercentEncoding(eventId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/receipt/m.read/" + encEv);
    ModernHttpReply *reply = m_http->post(url, QByteArray("{}"), authHeaders());
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

void MatrixSync::sendReaction(const QString &roomId, const QString &eventId, const QString &reactionKey)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || eventId.isEmpty()) return;
    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.reaction/" + txnId);

    QVariantMap rel;
    rel["rel_type"] = "m.annotation";
    rel["event_id"] = eventId;
    rel["key"] = reactionKey;
    QVariantMap payload;
    payload["m.relates_to"] = rel;

    JsonDataAccess jda;
    QByteArray body;
    jda.saveToBuffer(payload, &body);

    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("roomId", roomId);
    reply->setProperty("msgId", eventId);
    reply->setProperty("reactionKey", reactionKey);
    connect(reply, SIGNAL(finished()), this, SLOT(onReactionReplyFinished()));
}

void MatrixSync::onReactionReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QString roomId = reply->property("roomId").toString();
    QString msgId = reply->property("msgId").toString();
    QString key = reply->property("reactionKey").toString();
    QByteArray body = reply->readAll();
    reply->deleteLater();
    if (status >= 200 && status < 300) {
        JsonDataAccess jda;
        QString reactEvId = jda.loadFromBuffer(body).toMap().value("event_id").toString();
        QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
        if (msgDb.isOpen()) {
            applyReactionToDb(msgDb, msgId, m_userId, key, reactEvId);
        }
        emit reactionSent(msgId, key);
        emit roomMessagesFetched(roomId, 1);
    }
}

void MatrixSync::redactMessage(const QString &roomId, const QString &eventId)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || eventId.isEmpty()) return;
    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QString encEv = QString::fromLatin1(QUrl::toPercentEncoding(eventId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/redact/" + encEv + "/" + txnId);

    qDebug() << "[MatrixSync] PUT redact room:" << roomId << "event:" << eventId;
    ModernHttpReply *reply = m_http->put(url, QByteArray("{}"), authHeaders());
    reply->setProperty("msgId", eventId);
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRedactReplyFinished()));
}

void MatrixSync::onRedactReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QString msgId = reply->property("msgId").toString();
    QString roomId = reply->property("roomId").toString();
    QByteArray respBody = reply->readAll();
    reply->deleteLater();

    qDebug() << "[MatrixSync] onRedactReplyFinished HTTP:" << status << "msgId:" << msgId << "body:" << respBody.left(200);
    if (status >= 200 && status < 300) {
        QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
        if (msgDb.isOpen()) {
            QSqlQuery upd(msgDb);
            upd.prepare("UPDATE messages SET isDeleted = 1 WHERE id = ?");
            upd.addBindValue(msgId);
            upd.exec();
        }
        emit messageDeleted(msgId);
        emit roomMessagesFetched(roomId, 1);
    }
}

void MatrixSync::editMessage(const QString &roomId, const QString &eventId, const QString &newText)
{
    if (m_accessToken.isEmpty() || roomId.isEmpty() || eventId.isEmpty()) return;

    QVariantMap newContent;
    newContent["msgtype"] = "m.text";
    newContent["body"] = newText;

    QVariantMap rel;
    rel["rel_type"] = "m.replace";
    rel["event_id"] = eventId;

    QVariantMap payload;
    payload["msgtype"] = "m.text";
    payload["body"] = "* " + newText;
    payload["m.new_content"] = newContent;
    payload["m.relates_to"] = rel;

    if (m_crypto) {
        QString editKey = "edit_" + QUuid::createUuid().toString().remove('{').remove('}');
        QVariantMap editMeta;
        editMeta["isEdit"] = true;
        editMeta["targetEventId"] = eventId;
        editMeta["newText"] = newText;
        m_pendingSendMeta[editKey] = editMeta;
        qDebug() << "[MatrixSync] Encrypting outgoing m.replace edit for room:" << roomId << "event:" << eventId;
        m_crypto->encryptRoomEventAsync(editKey, roomId, "m.room.message", payload);
        return;
    }

    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.message/" + txnId);

    JsonDataAccess jda;
    QByteArray body;
    jda.saveToBuffer(payload, &body);

    qDebug() << "[MatrixSync] PUT plain m.replace edit room:" << roomId << "event:" << eventId;
    ModernHttpReply *reply = m_http->put(url, body, authHeaders());
    reply->setProperty("msgId", eventId);
    reply->setProperty("roomId", roomId);
    reply->setProperty("newText", newText);
    connect(reply, SIGNAL(finished()), this, SLOT(onEditReplyFinished()));
}

void MatrixSync::pumpPreviewBackfill()
{
    if (m_accessToken.isEmpty() || !m_http) return;

    while (m_previewBackfillInFlight < 6 && !m_previewBackfillQueue.isEmpty()) {
        QPair<QString, QString> item = m_previewBackfillQueue.takeFirst();
        QString roomId = item.first;
        QString accountId = item.second;

        QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
        QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding("{\"lazy_load_members\":true,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\",\"m.reaction\"]}"));
        QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom +
                             "/messages?dir=b&limit=20&filter=" + encFilter);

        m_previewBackfillInFlight++;
        ModernHttpReply *reply = m_http->get(url, authHeaders(), 20);
        reply->setProperty("roomId", roomId);
        reply->setProperty("accountId", accountId);
        reply->setProperty("isOlder", false);
        reply->setProperty("isPreviewBackfill", true);
        connect(reply, SIGNAL(finished()), this, SLOT(onRoomMessagesReplyFinished()));
    }
}

void MatrixSync::advanceInitialBackfillProgress(int savedInThisRoom)
{
    if (!m_initialSyncWaitingBackfill) return;
    m_initialBackfillCompleted++;
    m_initialSyncMsgsCount += savedInThisRoom;

    bool finishedAll = m_previewBackfillQueue.isEmpty() && m_previewBackfillInFlight == 0;
    if (finishedAll) {
        m_initialSyncWaitingBackfill = false;
        emit syncProgress(QString("Synced %1 chats, %2 messages").arg(m_initialSyncChatsCount).arg(m_initialSyncMsgsCount), 100);
        emit initialSyncFinished(m_initialSyncChatsCount, m_initialSyncMsgsCount);
    } else {
        int pct = 20;
        if (m_initialBackfillTotal > 0) {
            pct = 20 + (m_initialBackfillCompleted * 80) / m_initialBackfillTotal;
            if (pct > 99) pct = 99;
        }
        emit syncProgress(QString("Downloading messages (%1 / %2 chats)...").arg(m_initialBackfillCompleted).arg(m_initialBackfillTotal), pct);
    }
}

void MatrixSync::pumpGapBackfill()
{
    if (m_accessToken.isEmpty() || !m_http) return;

    while (m_gapBackfillInFlight < 2 && !m_gapBackfillQueue.isEmpty()) {
        GapBackfillJob job = m_gapBackfillQueue.takeFirst();
        QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(job.roomId));
        QString encFrom = QString::fromLatin1(QUrl::toPercentEncoding(job.fromToken));
        QString encFilter = QString::fromLatin1(QUrl::toPercentEncoding("{\"lazy_load_members\":true,\"types\":[\"m.room.message\",\"m.room.encrypted\",\"m.sticker\",\"m.reaction\"]}"));
        QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom +
                             "/messages?dir=b&from=" + encFrom +
                             "&limit=50&filter=" + encFilter);

        m_gapBackfillInFlight++;
        qDebug() << "[MatrixSync] Gap backfill fetching room" << job.roomId
                 << "pagesLeft:" << job.pagesRemaining << "stopAtTs:" << job.stopAtTsMs;
        ModernHttpReply *reply = m_http->get(url, authHeaders(), 30);
        reply->setProperty("roomId", job.roomId);
        reply->setProperty("accountId", job.accountId);
        reply->setProperty("isOlder", false);
        reply->setProperty("isPreviewBackfill", false);
        reply->setProperty("isGapBackfill", true);
        reply->setProperty("gapStopAtTs", job.stopAtTsMs);
        reply->setProperty("gapPagesRemaining", job.pagesRemaining - 1);
        connect(reply, SIGNAL(finished()), this, SLOT(onRoomMessagesReplyFinished()));
    }
}

void MatrixSync::onEditReplyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QString msgId = reply->property("msgId").toString();
    QString roomId = reply->property("roomId").toString();
    QString newText = reply->property("newText").toString();
    QByteArray respBody = reply->readAll();
    reply->deleteLater();

    qDebug() << "[MatrixSync] onEditReplyFinished HTTP:" << status << "msgId:" << msgId << "body:" << respBody.left(200);
    if (status >= 200 && status < 300) {
        QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
        if (msgDb.isOpen()) {
            QSqlQuery upd(msgDb);
            upd.prepare("UPDATE messages SET text = ?, editedTimestamp = ? WHERE id = ?");
            upd.addBindValue(newText);
            upd.addBindValue(isoTimestampFromMs(QDateTime::currentMSecsSinceEpoch()));
            upd.addBindValue(msgId);
            upd.exec();
        }
        emit messageEdited(msgId);
        emit roomMessagesFetched(roomId, 1);
    }
}
