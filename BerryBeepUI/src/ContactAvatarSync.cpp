#include "ContactAvatarSync.hpp"
#include "Database.hpp"
#include "ScreenManager.hpp"

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSettings>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>
#include <QtConcurrentRun>

#include <bb/data/JsonDataAccess>
#include <bb/pim/contacts/Contact>
#include <bb/pim/contacts/ContactAttribute>
#include <bb/pim/contacts/ContactListFilters>
#include <bb/pim/contacts/ContactService>

using namespace bb::pim::contacts;

static const qint64 kWeeklySyncSeconds = 7 * 24 * 3600;

ContactAvatarSync::ContactAvatarSync(Database *db, ScreenManager *screenManager, QObject *parent)
    : QObject(parent)
    , m_db(db)
    , m_screenManager(screenManager)
    , m_enabled(false)
    , m_lastSyncEpoch(0)
    , m_lastUpdatedCount(0)
    , m_lastMatchedCount(0)
    , m_busy(false)
    , m_progress(0)
    , m_totalMatched(0)
    , m_dlTotal(0)
    , m_dlDone(0)
{
    loadSettings();
    updateIdleStatusText();

    if (m_db) {
        connect(m_db, SIGNAL(avatarDownloaded(QString,QString)),
                this, SLOT(onAvatarDownloaded(QString,QString)));
        connect(m_db, SIGNAL(avatarDownloadFailed(QString)),
                this, SLOT(onAvatarDownloadFailed(QString)));
    }

    // Check once on app startup (no repeating QTimer)
    QMetaObject::invokeMethod(this, "checkWeeklySync", Qt::QueuedConnection);
}

ContactAvatarSync::~ContactAvatarSync()
{
    if (m_busy && m_screenManager) {
        m_screenManager->setKeepAwake(false);
    }
}

void ContactAvatarSync::loadSettings()
{
    QSettings s("AdemZengin", "BerryBeep");
    m_enabled = s.value("contactAvatarSync/enabled", false).toBool();
    m_selectedAccountId = s.value("contactAvatarSync/accountId", "").toString();
    m_lastSyncEpoch = s.value("contactAvatarSync/lastSyncEpoch", 0).toLongLong();
    m_lastUpdatedCount = s.value("contactAvatarSync/lastUpdatedCount", 0).toInt();
    m_lastMatchedCount = s.value("contactAvatarSync/lastMatchedCount", 0).toInt();
}

void ContactAvatarSync::setEnabled(bool enable)
{
    if (m_enabled == enable) return;
    m_enabled = enable;
    QSettings s("AdemZengin", "BerryBeep");
    s.setValue("contactAvatarSync/enabled", m_enabled);
    emit settingsChanged();
    updateIdleStatusText();
}

void ContactAvatarSync::setSelectedAccountId(const QString &accountId)
{
    if (m_selectedAccountId == accountId) return;
    m_selectedAccountId = accountId;
    QSettings s("AdemZengin", "BerryBeep");
    s.setValue("contactAvatarSync/accountId", m_selectedAccountId);
    s.remove("contactAvatarSync/applied");
    emit settingsChanged();
    updateIdleStatusText();
}

void ContactAvatarSync::updateIdleStatusText()
{
    if (m_busy) return;
    if (!m_enabled) {
        m_statusText = "Weekly one-way sync of profile photos from a selected network to device contacts.";
    } else if (m_selectedAccountId.isEmpty()) {
        m_statusText = "Select a source network below to begin syncing.";
    } else if (m_lastSyncEpoch <= 0) {
        m_statusText = "Weekly sync enabled. Tap 'Sync Now' to run immediately.";
    } else {
        QDateTime dt = QDateTime::fromTime_t((uint)m_lastSyncEpoch);
        m_statusText = QString("Last sync: %1 (%2 updated / %3 matched)")
                           .arg(dt.toString("MMM d, HH:mm"))
                           .arg(m_lastUpdatedCount)
                           .arg(m_lastMatchedCount);
    }
    emit statusChanged();
}

void ContactAvatarSync::setProgressState(const QString &text, int pct)
{
    m_statusText = text;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    m_progress = pct;
    emit statusChanged();
    emit progressChanged();
}

QVariantList ContactAvatarSync::getAvailableNetworks()
{
    QVariantList out;
    QSet<QString> seen;

    if (m_db) {
        QVariantList active = m_db->getSelectedAccountsForMain();
        for (int i = 0; i < active.size(); ++i) {
            QVariantMap acc = active.at(i).toMap();
            QString accId = acc.value("accountID").toString().trimmed();
            if (accId.isEmpty() || seen.contains(accId)) continue;
            seen.insert(accId);
            QString label = acc.value("network").toString().trimmed();
            if (label.isEmpty()) label = accId;
            QVariantMap item;
            item["accountID"] = accId;
            item["label"] = label;
            out.append(item);
        }
    }

    QSqlDatabase chatsDb = QSqlDatabase::database("chats_db_conn");
    if (chatsDb.isOpen()) {
        QSqlQuery q(chatsDb);
        if (q.exec("SELECT DISTINCT accountID, network FROM chats WHERE accountID IS NOT NULL AND accountID != ''")) {
            while (q.next()) {
                QString accId = q.value(0).toString().trimmed();
                if (accId.isEmpty() || seen.contains(accId)) continue;
                seen.insert(accId);
                QString label = q.value(1).toString().trimmed();
                if (label.isEmpty()) label = accId;
                QVariantMap item;
                item["accountID"] = accId;
                item["label"] = label;
                out.append(item);
            }
        }
    }

    return out;
}

void ContactAvatarSync::checkWeeklySync()
{
    if (!m_enabled || m_busy || m_selectedAccountId.isEmpty()) return;
    qint64 nowSec = QDateTime::currentMSecsSinceEpoch() / 1000;
    if (m_lastSyncEpoch == 0 || (nowSec - m_lastSyncEpoch) >= kWeeklySyncSeconds) {
        qDebug() << "[ContactAvatarSync] Weekly sync due. Starting for account:" << m_selectedAccountId;
        syncNow();
    }
}

QString ContactAvatarSync::normalizePhoneKey(const QString &raw)
{
    QString digits;
    for (int i = 0; i < raw.size(); ++i) {
        QChar c = raw.at(i);
        if (c.isDigit()) digits.append(c);
    }
    if (digits.size() < 7) return QString();
    if (digits.size() > 10) {
        return digits.right(10);
    }
    return digits;
}

QString ContactAvatarSync::extractPhoneFromId(const QString &userId)
{
    int colon = userId.indexOf(':');
    QString localPart = (colon > 0) ? userId.left(colon) : userId;
    int underscore = localPart.lastIndexOf('_');
    if (underscore >= 0 && underscore + 1 < localPart.size()) {
        QString tail = localPart.mid(underscore + 1);
        QString key = normalizePhoneKey(tail);
        if (key.size() >= 9) return key;
    }
    return QString();
}

bool ContactAvatarSync::isSupportedImageFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QByteArray hdr = f.read(12);
    f.close();
    if (hdr.size() < 4) return false;
    if ((quint8)hdr[0] == 0xFF && (quint8)hdr[1] == 0xD8 && (quint8)hdr[2] == 0xFF) return true;
    if ((quint8)hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G') return true;
    if (hdr.startsWith("GIF8")) return true;
    if (hdr[0] == 'B' && hdr[1] == 'M') return true;
    return false;
}

struct ScanWorkInput {
    QHash<QString, QVariantMap> byPhone;
    QHash<QString, QVariantMap> byEmail;
    QHash<QString, QVariantMap> byName;
};

static void registerCandidate(ScanWorkInput &in,
                              const QString &phoneRaw,
                              const QString &userId,
                              const QString &emailRaw,
                              const QString &nameRaw,
                              const QVariantMap &info)
{
    QString pKey = ContactAvatarSync::normalizePhoneKey(phoneRaw);
    if (pKey.isEmpty() && !userId.isEmpty()) {
        pKey = ContactAvatarSync::extractPhoneFromId(userId);
    }
    bool hasLocal = !info.value("localPath").toString().isEmpty();

    if (!pKey.isEmpty()) {
        if (!in.byPhone.contains(pKey) || (hasLocal && in.byPhone.value(pKey).value("localPath").toString().isEmpty())) {
            in.byPhone.insert(pKey, info);
        }
    }

    QString eKey = emailRaw.trimmed().toLower();
    if (!eKey.isEmpty() && eKey.contains('@')) {
        if (!in.byEmail.contains(eKey) || (hasLocal && in.byEmail.value(eKey).value("localPath").toString().isEmpty())) {
            in.byEmail.insert(eKey, info);
        }
    }

    QString nKey = nameRaw.trimmed().toLower();
    if (nKey.size() >= 3) {
        if (!in.byName.contains(nKey) || (hasLocal && in.byName.value(nKey).value("localPath").toString().isEmpty())) {
            in.byName.insert(nKey, info);
        }
    }
}

// Phase 1 worker: scan all device contacts and match against network index (0% -> 40%)
static void runScanWorker(ContactAvatarSync *self, ScanWorkInput input)
{
    ContactService contactService;
    ContactListFilters filter;
    filter.setLimit(0); // 0 = return all contacts across all accounts (Local, Gmail, CardDAV, etc.); default is only 20!
    QList<Contact> contacts = contactService.contacts(filter);

    int total = contacts.size();
    QVariantList matchedEntries;

    QMetaObject::invokeMethod(self, "onProgressUpdate", Qt::QueuedConnection,
                              Q_ARG(QString, QString("Scanning device contacts... (0 / %1)").arg(total)),
                              Q_ARG(int, 2));

    for (int i = 0; i < total; ++i) {
        if (i > 0 && (i % 15 == 0 || i == total - 1)) {
            int pct = (total > 0) ? (2 + (i * 38) / total) : 40;
            QMetaObject::invokeMethod(self, "onProgressUpdate", Qt::QueuedConnection,
                                      Q_ARG(QString, QString("Scanning device contacts... (%1 / %2)").arg(i + 1).arg(total)),
                                      Q_ARG(int, pct));
        }

        const Contact detail = contactService.contactDetails(contacts.at(i).id());
        QVariantMap match;

        // 1. Match by phone number
        QList<ContactAttribute> phones = detail.phoneNumbers();
        for (int p = 0; p < phones.size(); ++p) {
            QString pk = ContactAvatarSync::normalizePhoneKey(phones.at(p).value());
            if (!pk.isEmpty() && input.byPhone.contains(pk)) {
                match = input.byPhone.value(pk);
                break;
            }
        }

        // 2. Match by email
        if (match.isEmpty()) {
            QList<ContactAttribute> emails = detail.emails();
            for (int e = 0; e < emails.size(); ++e) {
                QString ek = emails.at(e).value().trimmed().toLower();
                if (!ek.isEmpty() && input.byEmail.contains(ek)) {
                    match = input.byEmail.value(ek);
                    break;
                }
            }
        }

        // 3. Fallback: exact display name match
        if (match.isEmpty()) {
            QString dName = (detail.firstName() + " " + detail.lastName()).trimmed();
            if (dName.isEmpty()) dName = detail.displayName().trimmed();
            QString nk = dName.toLower();
            if (nk.size() >= 3 && input.byName.contains(nk)) {
                match = input.byName.value(nk);
            }
        }

        if (match.isEmpty()) continue;

        QVariantMap entry;
        entry["contactId"] = detail.id();
        entry["keyId"] = match.value("keyId").toString();
        entry["imgUrl"] = match.value("imgUrl").toString();
        entry["localPath"] = match.value("localPath").toString();
        matchedEntries.append(entry);
    }

    QMetaObject::invokeMethod(self, "onScanFinished", Qt::QueuedConnection,
                              Q_ARG(QVariantList, matchedEntries),
                              Q_ARG(int, matchedEntries.size()));
}

// Phase 3 worker: write changed/new photos to device contacts (80% -> 100%)
static void runApplyWorker(ContactAvatarSync *self, QVariantList tasks)
{
    ContactService contactService;
    int total = tasks.size();
    int updated = 0;
    int skipped = 0;
    QVariantMap newApplied;

    for (int i = 0; i < total; ++i) {
        QVariantMap t = tasks.at(i).toMap();
        int contactId = t.value("contactId").toInt();
        QString localPath = t.value("localPath").toString();
        QString sig = t.value("signature").toString();

        int pct = (total > 0) ? (80 + ((i + 1) * 20) / total) : 100;
        QMetaObject::invokeMethod(self, "onProgressUpdate", Qt::QueuedConnection,
                                  Q_ARG(QString, QString("Updating contact photos... (%1 / %2)").arg(i + 1).arg(total)),
                                  Q_ARG(int, pct));

        if (localPath.isEmpty() || !ContactAvatarSync::isSupportedImageFile(localPath)) {
            skipped++;
            continue;
        }

        contactService.setPrimaryPhoto(contactId, localPath);
        newApplied.insert(QString::number(contactId), sig);
        updated++;
    }

    QMetaObject::invokeMethod(self, "onApplyFinished", Qt::QueuedConnection,
                              Q_ARG(int, updated),
                              Q_ARG(int, skipped),
                              Q_ARG(QVariantMap, newApplied));
}

void ContactAvatarSync::syncNow()
{
    if (m_busy) return;
    if (m_selectedAccountId.isEmpty()) {
        emit syncFinished(false, "Please select a source network first.");
        return;
    }

    m_busy = true;
    if (m_screenManager) {
        m_screenManager->setKeepAwake(true);
    }
    m_matchedEntries.clear();
    m_totalMatched = 0;
    m_pendingDownloadKeys.clear();
    m_downloadedLocalPaths.clear();
    m_dlTotal = 0;
    m_dlDone = 0;
    m_appliedMap.clear();
    emit busyChanged();
    setProgressState("Loading network contacts...", 1);

    // Load previously applied signatures
    QSettings s("AdemZengin", "BerryBeep");
    s.beginGroup("contactAvatarSync/applied");
    QStringList appliedKeys = s.childKeys();
    for (int i = 0; i < appliedKeys.size(); ++i) {
        m_appliedMap.insert(appliedKeys.at(i), s.value(appliedKeys.at(i)).toString());
    }
    s.endGroup();

    // Build local avatar cache map
    QHash<QString, QString> localAvatars;
    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
    if (avatarDb.isOpen()) {
        QSqlQuery aq(avatarDb);
        if (aq.exec("SELECT chatID, localURL FROM chat_avatars WHERE localURL IS NOT NULL AND localURL != ''")) {
            while (aq.next()) {
                QString cid = aq.value(0).toString();
                QString lpath = aq.value(1).toString();
                if (lpath.startsWith("file://")) lpath = lpath.mid(7);
                if (!cid.isEmpty() && !lpath.isEmpty() && QFileInfo(lpath).size() > 100) {
                    localAvatars.insert(cid, lpath);
                }
            }
        }
    }

    ScanWorkInput input;

    // Collect single chats for selectedAccountId
    QSqlDatabase chatsDb = QSqlDatabase::database("chats_db_conn");
    bb::data::JsonDataAccess jda;
    if (chatsDb.isOpen()) {
        QSqlQuery cq(chatsDb);
        cq.prepare("SELECT id, title, imgURL, participants_json FROM chats WHERE accountID = ? AND (type = 'single' OR type = 'dm' OR type IS NULL OR type = '')");
        cq.addBindValue(m_selectedAccountId);
        if (cq.exec()) {
            while (cq.next()) {
                QString chatId = cq.value(0).toString();
                QString title = cq.value(1).toString().trimmed();
                QString imgUrl = cq.value(2).toString().trimmed();
                QString partJson = cq.value(3).toString();

                QString peerId;
                QString peerPhone;
                QString peerEmail;
                QString peerName = title;
                QString peerImg = imgUrl;

                if (!partJson.isEmpty()) {
                    QVariant parsed = jda.loadFromBuffer(partJson.toUtf8());
                    QVariantList parts = parsed.toList();
                    if (parts.isEmpty() && parsed.type() == QVariant::Map) {
                        parts = parsed.toMap().value("items").toList();
                    }
                    for (int p = 0; p < parts.size(); ++p) {
                        QVariantMap pm = parts.at(p).toMap();
                        if (pm.value("isSelf").toBool()) continue;
                        peerId = pm.value("id").toString();
                        peerPhone = pm.value("phoneNumber").toString();
                        peerEmail = pm.value("email").toString();
                        if (peerName.isEmpty()) peerName = pm.value("fullName").toString();
                        if (peerImg.isEmpty()) peerImg = pm.value("imgURL").toString();
                        break;
                    }
                }

                QString localPath = localAvatars.value(chatId);
                if (localPath.isEmpty() && !peerId.isEmpty()) {
                    localPath = localAvatars.value(peerId);
                }
                if (localPath.isEmpty() && peerImg.isEmpty()) continue;

                QVariantMap info;
                info["keyId"] = chatId;
                info["imgUrl"] = peerImg;
                info["localPath"] = localPath;

                registerCandidate(input, peerPhone, peerId, peerEmail, peerName, info);
                if (!title.isEmpty() && title != peerName) {
                    registerCandidate(input, QString(), QString(), QString(), title, info);
                }
            }
        }
    }

    // Collect contacts.db entries for selectedAccountId
    QSqlDatabase contactsDb = QSqlDatabase::database("contacts_db_conn");
    if (contactsDb.isOpen()) {
        QSqlQuery kq(contactsDb);
        kq.prepare("SELECT id, email, fullName, imgURL, phoneNumber FROM contacts WHERE accountID = ? AND (isSelf IS NULL OR isSelf = 0)");
        kq.addBindValue(m_selectedAccountId);
        if (kq.exec()) {
            while (kq.next()) {
                QString uid = kq.value(0).toString();
                QString email = kq.value(1).toString();
                QString fullName = kq.value(2).toString();
                QString imgUrl = kq.value(3).toString().trimmed();
                QString phone = kq.value(4).toString();

                QString localPath = localAvatars.value(uid);
                if (localPath.isEmpty() && imgUrl.isEmpty()) continue;

                QVariantMap info;
                info["keyId"] = uid;
                info["imgUrl"] = imgUrl;
                info["localPath"] = localPath;

                registerCandidate(input, phone, uid, email, fullName, info);
            }
        }
    }

    if (input.byPhone.isEmpty() && input.byEmail.isEmpty() && input.byName.isEmpty()) {
        m_busy = false;
        if (m_screenManager) {
            m_screenManager->setKeepAwake(false);
        }
        m_progress = 0;
        emit busyChanged();
        emit progressChanged();
        updateIdleStatusText();
        emit syncFinished(true, "No contacts with avatars found in selected network.");
        return;
    }

    // Start Phase 1
    QtConcurrent::run(&runScanWorker, this, input);
}

void ContactAvatarSync::onProgressUpdate(const QString &text, int pct)
{
    if (!m_busy) return;
    setProgressState(text, pct);
}

void ContactAvatarSync::onScanFinished(const QVariantList &matchedEntries, int totalMatched)
{
    m_matchedEntries = matchedEntries;
    m_totalMatched = totalMatched;

    if (m_totalMatched == 0) {
        onApplyFinished(0, 0, QVariantMap());
        return;
    }

    // Phase 2: Find all matched entries that need their avatar downloaded
    QList<QPair<QString, QString> > toDownload;
    for (int i = 0; i < m_matchedEntries.size(); ++i) {
        QVariantMap entry = m_matchedEntries.at(i).toMap();
        QString localPath = entry.value("localPath").toString();
        QString keyId = entry.value("keyId").toString();
        QString imgUrl = entry.value("imgUrl").toString();
        if (localPath.isEmpty() && !keyId.isEmpty() && !imgUrl.isEmpty() && !m_pendingDownloadKeys.contains(keyId)) {
            m_pendingDownloadKeys.insert(keyId);
            toDownload.append(qMakePair(keyId, imgUrl));
        }
    }

    if (toDownload.isEmpty() || !m_db) {
        startApplyPhase();
        return;
    }

    m_dlTotal = toDownload.size();
    m_dlDone = 0;
    setProgressState(QString("Downloading avatars... (0 / %1)").arg(m_dlTotal), 40);

    for (int i = 0; i < toDownload.size(); ++i) {
        m_db->downloadAvatar(toDownload.at(i).first, toDownload.at(i).second);
    }
}

void ContactAvatarSync::onAvatarDownloaded(const QString &chatID, const QString &localUrl)
{
    if (!m_busy || !m_pendingDownloadKeys.contains(chatID)) return;

    m_pendingDownloadKeys.remove(chatID);
    QString cleanPath = localUrl;
    if (cleanPath.startsWith("file://")) cleanPath = cleanPath.mid(7);
    if (!cleanPath.isEmpty() && QFileInfo(cleanPath).size() > 100) {
        m_downloadedLocalPaths.insert(chatID, cleanPath);
    }

    m_dlDone++;
    int pct = (m_dlTotal > 0) ? (40 + (m_dlDone * 40) / m_dlTotal) : 80;
    setProgressState(QString("Downloading avatars... (%1 / %2)").arg(m_dlDone).arg(m_dlTotal), pct);

    if (m_pendingDownloadKeys.isEmpty()) {
        startApplyPhase();
    }
}

void ContactAvatarSync::onAvatarDownloadFailed(const QString &chatID)
{
    if (!m_busy || !m_pendingDownloadKeys.contains(chatID)) return;

    m_pendingDownloadKeys.remove(chatID);
    m_dlDone++;
    int pct = (m_dlTotal > 0) ? (40 + (m_dlDone * 40) / m_dlTotal) : 80;
    setProgressState(QString("Downloading avatars... (%1 / %2)").arg(m_dlDone).arg(m_dlTotal), pct);

    if (m_pendingDownloadKeys.isEmpty()) {
        startApplyPhase();
    }
}

void ContactAvatarSync::startApplyPhase()
{
    QVariantList applyTasks;
    int alreadyUpToDate = 0;

    for (int i = 0; i < m_matchedEntries.size(); ++i) {
        QVariantMap entry = m_matchedEntries.at(i).toMap();
        int contactId = entry.value("contactId").toInt();
        QString keyId = entry.value("keyId").toString();
        QString imgUrl = entry.value("imgUrl").toString();
        QString localPath = entry.value("localPath").toString();
        if (localPath.isEmpty() && m_downloadedLocalPaths.contains(keyId)) {
            localPath = m_downloadedLocalPaths.value(keyId);
        }
        if (localPath.isEmpty()) continue;

        QFileInfo fi(localPath);
        if (!fi.exists() || fi.size() <= 100) continue;

        QString sig = QString("%1|%2|%3").arg(imgUrl).arg(fi.size()).arg(fi.lastModified().toTime_t());
        QString cidKey = QString::number(contactId);
        if (m_appliedMap.value(cidKey).toString() == sig) {
            alreadyUpToDate++;
            continue;
        }

        QVariantMap task;
        task["contactId"] = contactId;
        task["localPath"] = localPath;
        task["signature"] = sig;
        applyTasks.append(task);
    }

    if (applyTasks.isEmpty()) {
        onApplyFinished(0, alreadyUpToDate, QVariantMap());
        return;
    }

    setProgressState(QString("Updating contact photos... (0 / %1)").arg(applyTasks.size()), 80);
    QtConcurrent::run(&runApplyWorker, this, applyTasks);
}

void ContactAvatarSync::onApplyFinished(int updated, int skipped, const QVariantMap &newAppliedMap)
{
    Q_UNUSED(skipped);

    qint64 nowSec = QDateTime::currentMSecsSinceEpoch() / 1000;
    m_lastSyncEpoch = nowSec;
    m_lastMatchedCount = m_totalMatched;
    m_lastUpdatedCount = updated;

    QSettings s("AdemZengin", "BerryBeep");
    s.setValue("contactAvatarSync/lastSyncEpoch", m_lastSyncEpoch);
    s.setValue("contactAvatarSync/lastUpdatedCount", m_lastUpdatedCount);
    s.setValue("contactAvatarSync/lastMatchedCount", m_lastMatchedCount);

    if (!newAppliedMap.isEmpty()) {
        s.beginGroup("contactAvatarSync/applied");
        QMapIterator<QString, QVariant> it(newAppliedMap);
        while (it.hasNext()) {
            it.next();
            s.setValue(it.key(), it.value().toString());
        }
        s.endGroup();
    }

    m_matchedEntries.clear();
    m_pendingDownloadKeys.clear();
    m_downloadedLocalPaths.clear();

    m_busy = false;
    if (m_screenManager) {
        m_screenManager->setKeepAwake(false);
    }
    m_progress = 0;
    emit busyChanged();
    emit progressChanged();
    updateIdleStatusText();

    QString msg;
    if (updated > 0) {
        msg = QString("Synced %1 contact avatar(s) (%2 matched).").arg(updated).arg(m_lastMatchedCount);
    } else if (m_lastMatchedCount > 0) {
        msg = QString("All %1 matched contact(s) are already up to date.").arg(m_lastMatchedCount);
    } else {
        msg = "No matching device contacts found for this network.";
    }
    emit syncFinished(true, msg);
}
