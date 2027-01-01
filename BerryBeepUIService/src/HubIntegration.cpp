#include "HubIntegration.hpp"
#include <errno.h>
#include <string.h>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QDateTime>
#include <QVariantMap>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <bb/data/JsonDataAccess>

using namespace bb::data;

static const uds_category_key_t HUB_DEFAULT_CATEGORY_ID = 1;
static const char* HUB_MIME_TYPE = "hub/vnd.berrybeep.chat";
static const char* HUB_UI_TARGET = "com.example.BerryBeepUI.card";
static const char* HUB_SERVICE_TARGET = "com.example.BerryBeepUIService";

enum HubItemState {
    HubStateUnread = 1 << 0,
    HubStateRead   = 1 << 1
};

HubIntegration::HubIntegration(QObject *parent)
    : QObject(parent)
    , m_udsHandle(0)
    , m_initialized(false)
{
}

HubIntegration::~HubIntegration()
{
    if (m_udsHandle) {
        uds_close(&m_udsHandle);
        m_udsHandle = 0;
    }
}

QString HubIntegration::iconFileForAccount(const QString &accountID, const QString &networkName)
{
    QString net = (networkName + " " + accountID).toLower();
    if (net.contains("whatsapp")) return "whatsapp.png";
    if (net.contains("telegram")) return "telegram.png";
    if (net.contains("instagram")) return "instagram.png";
    if (net.contains("signal")) return "signal.png";
    if (net.contains("facebook") || net.contains("meta") || net.contains("messenger")) return "facebook.png";
    if (net.contains("twitter") || net.contains("x ") || net.startsWith("x_") || net == "x") return "x.png";
    if (net.contains("gmessages") || net.contains("googlemessages") || net.contains("rcs") || net.contains("sms")) return "googlemessages.png";
    if (net.contains("googlechat") || net.contains("gchat")) return "googlechat.png";
    if (net.contains("linkedin")) return "linkedin.png";
    if (net.contains("discord")) return "discord.png";
    if (net.contains("slack")) return "slack.png";
    if (net.contains("line")) return "line.png";
    if (net.contains("tumblr")) return "tumblr.png";
    if (net.contains("bluesky") || net.contains("bsky")) return "bluesky.png";
    if (net.contains("imessage")) return "imessage.png";
    if (net.contains("reddit")) return "reddit.png";
    if (net.contains("irc") || net.contains("libera")) return "irc.png";
    if (net.contains("beeper")) return "beeper.png";
    if (net.contains("matrix")) return "matrix.png";
    return "beeper.png";
}

QString HubIntegration::iconFileForItem(const QString &accountID, const QString &networkName, bool isUnread)
{
    QString base = iconFileForAccount(accountID, networkName);
    if (base.endsWith(".png")) {
        QString stem = base.left(base.length() - 4);
        return isUnread ? (stem + "_u.png") : (stem + "_r.png");
    }
    return base;
}

bool HubIntegration::initialize()
{
    if (m_initialized) return true;

    errno = 0;
    int ret = uds_init(&m_udsHandle, false);
    if (ret != UDS_SUCCESS) {
        qWarning() << "[HUB] uds_init failed with error:" << ret << "errno:" << errno << strerror(errno);
        m_udsHandle = 0;
        return false;
    }

    QFileInfo imgDirInfo("app/public/hub_icons");
    m_assetPath = imgDirInfo.canonicalFilePath();
    if (m_assetPath.isEmpty()) {
        m_assetPath = QDir::currentPath() + "/app/public/hub_icons";
    }
    if (!m_assetPath.endsWith("/")) {
        m_assetPath += "/";
    }
    qDebug() << "[HUB] Using public 81x81 assetPath:" << m_assetPath
             << "whatsapp exists:" << QFile::exists(m_assetPath + "whatsapp.png");

    QByteArray assetPathUtf8 = m_assetPath.toUtf8();
    ret = uds_register_client(m_udsHandle,
                              "com.AdemZengin.BerryBeep.uds",
                              "",
                              assetPathUtf8.constData());
    if (ret != UDS_SUCCESS) {
        qWarning() << "[HUB] uds_register_client failed with error:" << ret << "assetPath:" << m_assetPath;
        uds_close(&m_udsHandle);
        m_udsHandle = 0;
        return false;
    }

    int serviceId = uds_get_service_id(m_udsHandle);
    int status = uds_get_service_status(m_udsHandle);

    // If assetPath or registration version changed since initial registration, unregister and re-register
    // so BB10 Hub flushes cached account icons (both Hub sidebar tabs and Lock Screen) from pim_unified.db
    QSettings settings;
    settings.sync();
    QString savedAssetPath = settings.value("hub_uds_asset_path", "").toString();
    QString savedRegVer = settings.value("hub_uds_reg_ver", "").toString();
    if (status == UDS_REGISTRATION_EXISTS && (savedAssetPath != m_assetPath || savedRegVer != "v3")) {
        qDebug() << "[HUB] Re-registering UDS client (assetPath:" << savedAssetPath << "->" << m_assetPath << "regVer:" << savedRegVer << "-> v3)";
        uds_unregister_client(m_udsHandle);
        uds_close(&m_udsHandle);
        m_udsHandle = 0;
        if (uds_init(&m_udsHandle, false) != UDS_SUCCESS) {
            qWarning() << "[HUB] uds_init failed after unregister";
            return false;
        }
        ret = uds_register_client(m_udsHandle,
                                  "com.AdemZengin.BerryBeep.uds",
                                  "",
                                  assetPathUtf8.constData());
        if (ret != UDS_SUCCESS) {
            qWarning() << "[HUB] uds_register_client failed after unregister:" << ret;
            uds_close(&m_udsHandle);
            m_udsHandle = 0;
            return false;
        }
        serviceId = uds_get_service_id(m_udsHandle);
        status = uds_get_service_status(m_udsHandle);
    }
    settings.setValue("hub_uds_asset_path", m_assetPath);
    settings.setValue("hub_uds_reg_ver", "v3");
    settings.sync();

    qDebug() << "[HUB] UDS registered! serviceId:" << serviceId << "status:" << status << "assetPath:" << m_assetPath;

    m_initialized = true;
    return true;
}

uds_account_key_t HubIntegration::getOrAssignUdsAccountId(const QString &accountID)
{
    QSettings settings;
    settings.sync();
    QString key = "hub_uds_account_id/" + accountID;
    qint64 existing = settings.value(key, 0).toLongLong();
    if (existing >= 600000) {
        return (uds_account_key_t)existing;
    }

    qint64 nextId = settings.value("hub_uds_next_account_id", 600001).toLongLong();
    if (nextId < 600001) nextId = 600001;
    settings.setValue(key, nextId);
    settings.setValue("hub_uds_next_account_id", nextId + 1);
    settings.sync();
    return (uds_account_key_t)nextId;
}

uds_account_key_t HubIntegration::ensureAccount(const QString &accountID)
{
    if (!m_initialized && !initialize()) return 0;
    if (accountID.isEmpty()) return 0;

    QSettings settings;
    settings.sync();
    QString displayName = settings.value("network_mapping/" + accountID, accountID).toString();
    if (displayName.isEmpty()) displayName = accountID;
    QString desc = settings.value("network_mapping/" + accountID + "_loginID", "").toString();
    if (desc.isEmpty()) desc = "BerryBeep";
    QString iconFile = iconFileForAccount(accountID, displayName);
    QString accIconFile = iconFile.endsWith(".png")
                          ? (iconFile.left(iconFile.length() - 4) + "_a.png")
                          : iconFile;
    uds_account_key_t udsAccId = getOrAssignUdsAccountId(accountID);

    QByteArray nameUtf8 = displayName.toUtf8();
    QByteArray descUtf8 = desc.toUtf8();
    QByteArray accIconUtf8 = accIconFile.toUtf8();

    uds_account_data_t *accData = uds_account_data_create();
    uds_account_data_set_id(accData, udsAccId);
    uds_account_data_set_name(accData, nameUtf8.constData());
    uds_account_data_set_description(accData, descUtf8.constData());
    uds_account_data_set_icon(accData, accIconUtf8.constData());
    uds_account_data_set_locked_icon(accData, accIconUtf8.constData());
    uds_account_data_set_compose_icon(accData, accIconUtf8.constData());
    uds_account_data_set_supports_compose(accData, false);
    uds_account_data_set_target_name(accData, HUB_UI_TARGET);
    uds_account_data_set_type(accData, UDS_ACCOUNT_TYPE_IM);

    // Always try uds_account_updated FIRST so existing accounts in pim_unified.db get their new icon/name/desc!
    int ret = uds_account_updated(m_udsHandle, accData);
    if (ret != UDS_SUCCESS) {
        ret = uds_account_added(m_udsHandle, accData);
    }
    uds_account_data_destroy(accData);

    if (ret != UDS_SUCCESS) {
        qWarning() << "[HUB] Failed to add/update account" << accountID << "udsId:" << udsAccId << "err:" << ret;
        return 0;
    }

    // Add default category ("Messages")
    uds_category_data_t *catData = uds_category_data_create();
    uds_category_data_set_id(catData, HUB_DEFAULT_CATEGORY_ID);
    uds_category_data_set_parent_id(catData, 0);
    uds_category_data_set_account_id(catData, udsAccId);
    uds_category_data_set_name(catData, "Messages");
    int catRet = uds_category_added(m_udsHandle, catData);
    if (catRet != UDS_SUCCESS) {
        uds_category_updated(m_udsHandle, catData);
    }
    uds_category_data_destroy(catData);

    // Register "VIEW" item action targeting the BB10 Card previewer
    uds_item_action_data_t *viewAction = uds_item_action_data_create();
    uds_item_action_data_set_action(viewAction, "bb.action.VIEW");
    uds_item_action_data_set_target(viewAction, HUB_UI_TARGET);
    uds_item_action_data_set_type(viewAction, "card.previewer");
    uds_item_action_data_set_title(viewAction, "View");
    uds_item_action_data_set_image_source(viewAction, accIconUtf8.constData());
    uds_item_action_data_set_mime_type(viewAction, HUB_MIME_TYPE);
    uds_item_action_data_set_placement(viewAction, UDS_PLACEMENT_DEFAULT);
    uds_item_action_data_set_context_mask(viewAction, HubStateUnread | HubStateRead);
    int viewRet = uds_register_item_context_action(m_udsHandle, udsAccId, viewAction);
    if (viewRet != UDS_SUCCESS) {
        uds_update_item_context_action(m_udsHandle, udsAccId, viewAction);
    }
    uds_item_action_data_destroy(viewAction);

    // Register "Mark Read" context action on unread Hub items
    uds_item_action_data_t *markReadAction = uds_item_action_data_create();
    uds_item_action_data_set_action(markReadAction, "bb.action.MARKREAD");
    uds_item_action_data_set_target(markReadAction, HUB_SERVICE_TARGET);
    uds_item_action_data_set_type(markReadAction, "application.headless");
    uds_item_action_data_set_title(markReadAction, "Mark Read");
    uds_item_action_data_set_image_source(markReadAction, "read.png");
    uds_item_action_data_set_mime_type(markReadAction, HUB_MIME_TYPE);
    uds_item_action_data_set_placement(markReadAction, UDS_PLACEMENT_BAR);
    uds_item_action_data_set_context_mask(markReadAction, HubStateUnread);
    uds_register_item_context_action(m_udsHandle, udsAccId, markReadAction);
    uds_item_action_data_destroy(markReadAction);

    m_registeredAccounts[accountID] = udsAccId;
    qDebug() << "[HUB] Registered/updated Hub account:" << displayName << "(" << accountID << ") desc:" << desc << "udsId:" << udsAccId << "icon:" << accIconFile;
    return udsAccId;
}

void HubIntegration::syncAccounts()
{
    if (!m_initialized && !initialize()) return;

    QSettings settings;
    settings.sync();
    QStringList allIDs = settings.value("account_ids").toStringList();

    foreach (const QString &accID, allIDs) {
        if (accID.isEmpty()) continue;
        bool isActive = settings.value("state_" + accID, true).toBool();
        if (isActive) {
            ensureAccount(accID);
        } else {
            uds_account_key_t udsAccId = 0;
            if (m_registeredAccounts.contains(accID)) {
                udsAccId = m_registeredAccounts.take(accID);
            } else {
                qint64 savedId = settings.value("hub_uds_account_id/" + accID, 0).toLongLong();
                if (savedId >= 600000) {
                    udsAccId = (uds_account_key_t)savedId;
                }
            }
            if (udsAccId >= 600000) {
                int remRet = uds_account_removed(m_udsHandle, udsAccId);
                qDebug() << "[HUB] Removed disabled Hub account:" << accID << "udsId:" << udsAccId << "ret:" << remRet;
            }
        }
    }

    // One-time refresh of existing Hub list item icons so Hub picks up *_r.png immediately (no new items added, no notifications)
    if (!settings.value("hub_read_icons_v3", false).toBool()) {
        bool openedTemp = false;
        QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
        if (!chatDb.isOpen()) {
            chatDb = QSqlDatabase::addDatabase("QSQLITE", "hub_refresh_chats_conn");
            chatDb.setDatabaseName("/accounts/1000/shared/misc/BerryBeep/chats.db");
            openedTemp = chatDb.open();
        }
        if (chatDb.isOpen()) {
            int updatedCount = 0;
            QSqlQuery cq(chatDb);
            if (cq.exec("SELECT id, accountID, title, type, preview_json, lastActivity, unreadCount FROM chats ORDER BY lastActivity DESC LIMIT 50")) {
                JsonDataAccess jda;
                while (cq.next()) {
                    QString cid = cq.value(0).toString();
                    QString aid = cq.value(1).toString();
                    if (!m_registeredAccounts.contains(aid)) continue;
                    uds_account_key_t udsAccId = m_registeredAccounts.value(aid);
                    QString title = cq.value(2).toString();
                    QString cType = cq.value(3).toString();
                    QString prevJson = cq.value(4).toString();
                    QString lastAct = cq.value(5).toString();
                    int unread = cq.value(6).toInt();

                    QString body = "";
                    if (!prevJson.isEmpty()) {
                        QVariantMap pm = jda.loadFromBuffer(prevJson.toUtf8()).toMap();
                        QString pText = pm.value("text").toString();
                        QString pSender = pm.value("senderName").toString();
                        if (cType == "group" && !pSender.isEmpty()) body = pSender + ": " + pText;
                        else body = pText;
                    }
                    qint64 tsMs = 0;
                    if (!lastAct.isEmpty()) {
                        QDateTime dt = QDateTime::fromString(lastAct, Qt::ISODate);
                        if (dt.isValid()) tsMs = dt.toMSecsSinceEpoch();
                    }
                    if (tsMs <= 0) tsMs = QDateTime::currentMSecsSinceEpoch();

                    QString displayName = settings.value("network_mapping/" + aid, aid).toString();
                    QString iconFile = iconFileForItem(aid, displayName, unread > 0);
                    QVariantMap uData;
                    uData["accountID"] = aid;
                    uData["chatID"] = cid;
                    QByteArray userDataBuf;
                    jda.saveToBuffer(uData, &userDataBuf);

                    QByteArray srcUtf8 = cid.toUtf8();
                    QByteArray nameUtf8 = title.toUtf8();
                    QByteArray descUtf8 = body.toUtf8();
                    QByteArray iconUtf8 = iconFile.toUtf8();

                    uds_inbox_item_data_t *item = uds_inbox_item_data_create();
                    uds_inbox_item_data_set_account_id(item, udsAccId);
                    uds_inbox_item_data_set_source_id(item, srcUtf8.data());
                    uds_inbox_item_data_set_sync_id(item, srcUtf8.data());
                    uds_inbox_item_data_set_category_id(item, HUB_DEFAULT_CATEGORY_ID);
                    uds_inbox_item_data_set_name(item, nameUtf8.constData());
                    uds_inbox_item_data_set_description(item, descUtf8.constData());
                    uds_inbox_item_data_set_icon(item, iconUtf8.constData());
                    uds_inbox_item_data_set_mime_type(item, HUB_MIME_TYPE);
                    uds_inbox_item_data_set_user_data(item, userDataBuf.constData());
                    uds_inbox_item_data_set_timestamp(item, tsMs);
                    uds_inbox_item_data_set_unread_count(item, unread);
                    uds_inbox_item_data_set_total_count(item, 1);
                    uds_inbox_item_data_set_perimeter(item, UDS_PERIMETER_PERSONAL);
                    uds_inbox_item_data_set_context_state(item, unread > 0 ? HubStateUnread : HubStateRead);
                    uds_inbox_item_data_set_notification_state(item, false);
                    if (uds_item_updated(m_udsHandle, item) == UDS_SUCCESS) {
                        updatedCount++;
                    }
                    uds_inbox_item_data_destroy(item);
                }
            }
            if (openedTemp) {
                chatDb.close();
                chatDb = QSqlDatabase();
                QSqlDatabase::removeDatabase("hub_refresh_chats_conn");
            }
            qDebug() << "[HUB] Refreshed existing Hub list item icons:" << updatedCount;
            settings.setValue("hub_read_icons_v3", true);
            settings.sync();
        }
    }
}

bool HubIntegration::postOrUpdateMessage(const QString &accountID,
                                         const QString &chatID,
                                         const QString &title,
                                         const QString &body,
                                         qint64 timestampMs,
                                         int unreadCount,
                                         bool notify)
{
    uds_account_key_t udsAccId = ensureAccount(accountID);
    if (udsAccId == 0) return false;

    QSettings settings;
    QString displayName = settings.value("network_mapping/" + accountID, accountID).toString();
    QString iconFile = iconFileForItem(accountID, displayName, unreadCount > 0);

    QVariantMap uData;
    uData["accountID"] = accountID;
    uData["chatID"] = chatID;
    JsonDataAccess jda;
    QByteArray userDataBuf;
    jda.saveToBuffer(uData, &userDataBuf);

    QByteArray sourceIdUtf8 = chatID.toUtf8();
    QByteArray nameUtf8 = title.toUtf8();
    QByteArray descUtf8 = body.toUtf8();
    QByteArray iconUtf8 = iconFile.toUtf8();

    if (timestampMs <= 0) {
        timestampMs = QDateTime::currentMSecsSinceEpoch();
    }

    uds_inbox_item_data_t *item = uds_inbox_item_data_create();
    uds_inbox_item_data_set_account_id(item, udsAccId);
    uds_inbox_item_data_set_source_id(item, sourceIdUtf8.data());
    uds_inbox_item_data_set_sync_id(item, sourceIdUtf8.data());
    uds_inbox_item_data_set_category_id(item, HUB_DEFAULT_CATEGORY_ID);
    uds_inbox_item_data_set_name(item, nameUtf8.constData());
    uds_inbox_item_data_set_description(item, descUtf8.constData());
    uds_inbox_item_data_set_icon(item, iconUtf8.constData());
    uds_inbox_item_data_set_mime_type(item, HUB_MIME_TYPE);
    uds_inbox_item_data_set_user_data(item, userDataBuf.constData());
    uds_inbox_item_data_set_timestamp(item, timestampMs);
    uds_inbox_item_data_set_unread_count(item, unreadCount);
    uds_inbox_item_data_set_total_count(item, 1);
    uds_inbox_item_data_set_perimeter(item, UDS_PERIMETER_PERSONAL);
    uds_inbox_item_data_set_context_state(item, unreadCount > 0 ? HubStateUnread : HubStateRead);
    uds_inbox_item_data_set_notification_state(item, notify);

    int ret = uds_item_added(m_udsHandle, item);
    if (ret != UDS_SUCCESS) {
        ret = uds_item_updated(m_udsHandle, item);
    }
    uds_inbox_item_data_destroy(item);

    if (ret == UDS_SUCCESS) {
        m_lastTitleByChat[chatID] = title;
        m_lastBodyByChat[chatID] = body;
        m_lastTsByChat[chatID] = timestampMs;
        qDebug() << "[HUB] Posted/updated Hub item for" << accountID << chatID << "title:" << title;
        return true;
    } else {
        qWarning() << "[HUB] Failed to post/update Hub item for" << accountID << chatID << "err:" << ret;
        return false;
    }
}

void HubIntegration::markChatRead(const QString &accountID, const QString &chatID)
{
    if (chatID.isEmpty()) return;
    QString title = m_lastTitleByChat.value(chatID);
    QString body = m_lastBodyByChat.value(chatID);
    qint64 ts = m_lastTsByChat.value(chatID, 0);

    // If service restarted and in-memory cache is empty, read real title/preview/timestamp from chats.db
    if (title.isEmpty() || body.isEmpty() || ts <= 0) {
        QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
        if (chatDb.isOpen()) {
            QSqlQuery q(chatDb);
            q.prepare("SELECT title, type, preview_json, lastActivity FROM chats WHERE id = ?");
            q.addBindValue(chatID);
            if (q.exec() && q.next()) {
                QString dbTitle = q.value(0).toString();
                QString dbType = q.value(1).toString();
                QString prevStr = q.value(2).toString();
                QString lastAct = q.value(3).toString();

                if (title.isEmpty() && !dbTitle.isEmpty()) {
                    title = dbTitle;
                }
                if (body.isEmpty() && !prevStr.isEmpty()) {
                    JsonDataAccess jda;
                    QVariantMap prev = jda.loadFromBuffer(prevStr.toUtf8()).toMap();
                    QString prevText = prev.value("text").toString();
                    QString prevSender = prev.value("senderName").toString();
                    if ((dbType == "group" || dbType == "channel") && !prevSender.isEmpty()) {
                        body = prevSender + ": " + prevText;
                    } else {
                        body = prevText;
                    }
                }
                if (ts <= 0 && !lastAct.isEmpty()) {
                    QDateTime dt = QDateTime::fromString(lastAct, Qt::ISODate);
                    if (dt.isValid()) {
                        ts = dt.toMSecsSinceEpoch();
                    }
                }
            }
        }
    }

    if (title.isEmpty()) return; // Never overwrite a Hub item with a placeholder "Chat"
    if (ts <= 0) ts = QDateTime::currentMSecsSinceEpoch();
    postOrUpdateMessage(accountID, chatID, title, body, ts, 0, false);
}
