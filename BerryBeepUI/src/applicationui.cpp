/*
 * Copyright (c) 2013-2015 BlackBerry Limited.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "applicationui.hpp"
#include "Database.hpp"
#include "ModernHttpClient.hpp"
#include "ScreenManager.hpp"
#include "SystemEmojiManager.hpp"
#include "ContactAvatarSync.hpp"

#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <bb/cascades/AbstractPane>
#include <bb/cascades/Container>
#include <bb/cascades/SceneCover>
#include <bb/cascades/LocaleHandler>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeRequest>
#include <bb/system/ApplicationStartupMode>
#include <bb/system/CardDoneMessage>
#include <bb/data/JsonDataAccess>
#include <QTimer>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QDir>
#include <QDateTime>
#include <QProcess>
#include <QtConcurrentRun>
#include <QMetaObject>
#include <QtDeclarative/QDeclarativeContext>

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#include <cstring>

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"
#include <bb/cascades/ThemeSupport>
#include <bb/cascades/Theme>
#include <bb/cascades/ColorTheme>
#include <bb/cascades/VisualStyle>
#include <bb/platform/Notification>
#include <QStringList>
#include <bb/data/JsonDataAccess>
#include <bb/ApplicationInfo>
#include <bb/device/HardwareInfo>

using namespace bb::cascades;
using namespace bb::system;

ApplicationUI::ApplicationUI() :
        QObject(),
        m_translator(new QTranslator(this)),
        m_localeHandler(new LocaleHandler(this)),
        m_invokeManager(new InvokeManager(this)),
        m_uiWatcher(new QFileSystemWatcher(this)),
        m_dbUpdateTrigger(0),
        m_activeFramePrivacy(false),
        m_isThumbnail(false),
        m_activeFrameIndex(0),
        m_coverRotateTimer(new QTimer(this)),
        m_updateAvailable(false),
        m_latestBarSize(0),
        m_selfUpdating(false),
        m_selfUpdateProgress(0)
{
    // prepare the localization
    if (!QObject::connect(m_localeHandler, SIGNAL(systemLanguageChanged()),
            this, SLOT(onSystemLanguageChanged()))) {
        // This is an abnormal situation! Something went wrong!
        // Add own code to recover here
        qWarning() << "Recovering from a failed connect()";
    }

    // Ensure directory and generic refresh file exist before watching
    QDir dir("/accounts/1000/shared/misc/BerryBeep");
    if (!dir.exists()) {
       dir.mkpath(".");
    }
    QString refreshPath = "/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt";
    QFile refreshFile(refreshPath);
    if (!refreshFile.exists()) {
       if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
           refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
           refreshFile.close();
       }
    }

    // Set up QFileSystemWatcher for cross-process IPC refresh
    m_uiWatcher->addPath(refreshPath);
    if (!QObject::connect(m_uiWatcher, SIGNAL(fileChanged(const QString &)),
           this, SLOT(onUIRefreshTriggered(const QString &)))) {
       qWarning() << "Failed to connect file watcher";
    }

    m_disableTrackpadFocus = m_settings.value("settings/disableTrackpadFocus", true).toBool();
    m_darkMode = m_settings.value("settings/darkMode", false).toBool();
    m_activeFramePrivacy = m_settings.value("settings/activeFramePrivacy", false).toBool();

    m_modernHttp = new ModernHttpClient(this);

    m_invokeManager = new bb::system::InvokeManager(this);
    m_isCardMode = (m_invokeManager->startupMode() == bb::system::ApplicationStartupMode::InvokeCard);
    qDebug() << "[ApplicationUI] Startup mode isCard:" << m_isCardMode;

    connect(m_invokeManager, SIGNAL(invoked(const bb::system::InvokeRequest&)),
            this, SLOT(onInvoked(const bb::system::InvokeRequest&)));
    connect(m_invokeManager, SIGNAL(cardPooled(const bb::system::CardDoneMessage&)),
            this, SLOT(onCardPooled(const bb::system::CardDoneMessage&)));

    // initial load
    onSystemLanguageChanged();

    // Load card.qml when invoked as a BlackBerry Hub Card, otherwise main.qml
    QmlDocument *qml = QmlDocument::create(m_isCardMode ? "asset:///card.qml" : "asset:///main.qml").parent(this);

    // Make app available to the qml.
    qml->setContextProperty("app", this);
    Database *dat = new Database(this);
    qml->setContextProperty("dat", dat);
    ScreenManager *screenManager = new ScreenManager(this);
    qml->setContextProperty("screenManager", screenManager);
    SystemEmojiManager *emojiManager = new SystemEmojiManager(this);
    qml->setContextProperty("emojiManager", emojiManager);
    ContactAvatarSync *avatarSync = new ContactAvatarSync(dat, screenManager, this);
    qml->setContextProperty("avatarSync", avatarSync);

    // Create root object for the UI
    AbstractPane *root = qml->createRootObject<AbstractPane>();

    // Set created root object as the application scene
    Application::instance()->setScene(root);

    if (!m_isCardMode) {
        // Set up Active Frame (SceneCover)
        QmlDocument *coverQml = QmlDocument::create("asset:///ActiveFrame.qml").parent(this);
        coverQml->setContextProperty("app", this);
        coverQml->setContextProperty("dat", dat);
        Container *coverRoot = coverQml->createRootObject<Container>();
        if (coverRoot) {
            SceneCover *sceneCover = SceneCover::create().content(coverRoot).parent(this);
            Application::instance()->setCover(sceneCover);
        } else {
            qWarning() << "[ApplicationUI] Failed to create ActiveFrame.qml root container.";
        }

        m_coverRotateTimer->setInterval(3000);
        connect(m_coverRotateTimer, SIGNAL(timeout()),
                this, SLOT(onCoverRotateTimeout()));

        connect(Application::instance(), SIGNAL(thumbnail()),
                this, SLOT(onAppThumbnail()));
        connect(Application::instance(), SIGNAL(fullscreen()),
                this, SLOT(onAppFullscreen()));
        connect(Application::instance(), SIGNAL(invisible()),
                this, SLOT(onAppInvisible()));

        // Wake headless service & sync dedicated Hub accounts for all active tabs
        bb::system::InvokeRequest hubInitReq;
        hubInitReq.setTarget("com.example.BerryBeepUIService");
        hubInitReq.setAction("com.example.BerryBeepUIService.HUB_SYNC_ACCOUNTS");
        m_invokeManager->invoke(hubInitReq);

        // Independent Cloudflare device telemetry ping (once per app launch)
        QTimer::singleShot(3000, this, SLOT(pingDeviceTelemetry()));
    }
    // Sadece yıldız gitsin ama Hub'da mesajlar kalsın istiyorsan:
    //Notification::clearEffectsForAll();
}

void ApplicationUI::onInvoked(const bb::system::InvokeRequest &request)
{
    qDebug() << "=== INCOMING INVOKE DEBUG ===";
    qDebug() << "Action:" << request.action() << "Mime:" << request.mimeType() << "URI:" << request.uri().toString();
    qDebug() << "Data:" << QString::fromUtf8(request.data()).left(400);

    if (request.action() == "bb.action.START") {
        QUrl uri = request.uri();
        QString accountId = uri.queryItemValue("account");
        QString chatId = uri.queryItemValue("chat");

        if (!accountId.isEmpty()) {
            qDebug() << "[INVOKE] Başarıyla çözüldü -> Hesap:" << accountId << "Sohbet:" << chatId;
            m_pendingAccountId = accountId;
            m_pendingChatId = chatId;
            emit openChatRequested(accountId, chatId);
        }
    } else if (request.action() == "bb.action.VIEW" || request.action() == "bb.action.OPEN") {
        bb::data::JsonDataAccess jda;
        QVariantMap root = jda.loadFromBuffer(request.data()).toMap();
        QVariantMap attrs = root.value("attributes").toMap();
        QVariantMap uData = jda.loadFromBuffer(attrs.value("userData").toString().toUtf8()).toMap();
        QString accountId = uData.value("accountID").toString();
        QString chatId = uData.value("chatID").toString();
        if (chatId.isEmpty()) chatId = attrs.value("sourceid").toString();

        qDebug() << "[INVOKE] Hub VIEW -> account:" << accountId << "chat:" << chatId;
        if (!accountId.isEmpty() && !chatId.isEmpty()) {
            m_pendingAccountId = accountId;
            m_pendingChatId = chatId;
            emit openChatRequested(accountId, chatId);

            // Tell headless service to mark this Hub item as read
            bb::system::InvokeRequest readReq;
            readReq.setTarget("com.example.BerryBeepUIService");
            readReq.setAction("com.example.BerryBeepUIService.HUB_MARK_READ");
            QByteArray payload;
            jda.saveToBuffer(uData, &payload);
            readReq.setData(payload);
            m_invokeManager->invoke(readReq);
        }
    } else if (request.action() == "bb.action.SHARE") {
        QString mime = request.mimeType().toLower();
        QUrl uri = request.uri();
        QByteArray rawData = request.data();
        QStringList filePaths;
        QString sharedText;

        if (mime == "list/all" || uri.scheme().toLower() == "list") {
            bb::data::JsonDataAccess jda;
            QVariantList items = jda.loadFromBuffer(rawData).toList();
            for (int i = 0; i < items.size(); ++i) {
                QVariantMap item = items.at(i).toMap();
                QString uStr = item.value("uri").toString();
                if (uStr.isEmpty()) uStr = item.value("url").toString();
                if (!uStr.isEmpty()) {
                    QUrl itemUrl(uStr);
                    QString lp = itemUrl.scheme().toLower() == "file" ? itemUrl.toLocalFile() : uStr;
                    if (!lp.isEmpty() && QFile::exists(lp)) {
                        filePaths.append(lp);
                    }
                }
            }
        } else if (uri.scheme().toLower() == "file") {
            QString lp = uri.toLocalFile();
            if (!lp.isEmpty() && QFile::exists(lp)) {
                filePaths.append(lp);
            }
        } else if (uri.scheme().toLower() == "http" || uri.scheme().toLower() == "https") {
            QString urlStr = uri.toString().trimmed();
            QString dataText = QString::fromUtf8(rawData).trimmed();
            if (!dataText.isEmpty() && dataText != urlStr && !dataText.contains(urlStr)) {
                sharedText = dataText + "\n" + urlStr;
            } else if (!dataText.isEmpty()) {
                sharedText = dataText;
            } else {
                sharedText = urlStr;
            }
        } else {
            sharedText = QString::fromUtf8(rawData).trimmed();
            if (sharedText.isEmpty() && !uri.isEmpty() && uri.scheme().toLower() != "data") {
                sharedText = uri.toString().trimmed();
            }
        }

        if (!filePaths.isEmpty() || !sharedText.isEmpty()) {
            QVariantMap shareData;
            shareData["mimeType"] = mime;
            shareData["text"] = sharedText;
            QVariantList filesVar;
            for (int i = 0; i < filePaths.size(); ++i) filesVar.append(filePaths.at(i));
            shareData["files"] = filesVar;

            qDebug() << "[INVOKE] SHARE parsed -> files:" << filePaths.size() << "textLen:" << sharedText.length() << "mime:" << mime;
            m_pendingShareData = shareData;
            emit shareRequested(shareData);
        } else {
            qWarning() << "[INVOKE] SHARE payload was empty or unsupported.";
        }
    }
}

void ApplicationUI::clearPendingInvoke()
{
    m_pendingAccountId = "";
    m_pendingChatId = "";
}

void ApplicationUI::clearPendingShare()
{
    m_pendingShareData.clear();
}

void ApplicationUI::closeCard()
{
    if (m_isCardMode && m_invokeManager) {
        bb::system::CardDoneMessage msg;
        msg.setDataType("text/plain");
        msg.setReason("done");
        m_invokeManager->sendCardDone(msg);
    }
}

void ApplicationUI::onCardPooled(const bb::system::CardDoneMessage &doneMessage)
{
    Q_UNUSED(doneMessage);
    qDebug() << "[ApplicationUI] Card pooled by BB10 Hub.";
}

void ApplicationUI::onSystemLanguageChanged()
{
    QCoreApplication::instance()->removeTranslator(m_translator);
    // Initiate, load and install the application translation files.
    QString locale_string = QLocale().name();
    QString file_name = QString("BerryBeepUI_%1").arg(locale_string);
    if (m_translator->load(file_name, "app/native/qm")) {
    QCoreApplication::instance()->installTranslator(m_translator);
    }
}

void ApplicationUI::onUIRefreshTriggered(const QString &path)
{
    //qDebug() << "[APP UI] Refresh file modified via IPC cross-process:" << path;

    // Qt's file watcher can sometimes drop the watch if the file was deleted/replaced
    if (!m_uiWatcher->files().contains(path)) {
        qDebug() << "[APP UI] Path dropped from watcher, re-adding:" << path;
        // servis veritabanını güncelleyince olması gereken yenileme
        m_uiWatcher->addPath(path);
    }

    // Wake headless service & sync dedicated Hub accounts for all active tabs
    bb::system::InvokeRequest hubInitReq;
    hubInitReq.setTarget("com.example.BerryBeepUIService");
    hubInitReq.setAction("com.example.BerryBeepUIService.HUB_SYNC_ACCOUNTS");
    m_invokeManager->invoke(hubInitReq);

    qDebug() << "[APP UI] Path";

    m_dbUpdateTrigger++;
    // main.qml burayı dinlemede
    emit dbUpdateTriggerChanged();
}

void ApplicationUI::setActionBarColor(QString hexColor) {
    bool ok;

    // 1. Başındaki '#' işaretini temizle
    if (hexColor.startsWith("#")) {
        hexColor.remove(0, 1);
    }

    if (hexColor.length() == 6) {
        hexColor.prepend("ff");
    }

    // 3. String'i unsigned int (hexadecimal) formatına çevir
    unsigned int rgba = hexColor.toUInt(&ok, 16);

    if (ok) {
        // ARTIK STATİK DEĞİL: Hesaplanan rgba değerini kullanıyoruz
        bb::cascades::Color newColor = bb::cascades::Color::fromARGB(rgba);
        // Temayı güncelle
        bb::cascades::Application::instance()->themeSupport()->setPrimaryColor(newColor);

    }
}

QString ApplicationUI::getFileSizeFormatted(const QString &filePath) {
    // QML'den gelen "file://" önekini temizle
    QString cleanPath = filePath.startsWith("file://") ? QUrl(filePath).toLocalFile() : filePath;

    QFileInfo info(cleanPath);
    if (!info.exists()) {
        return "0 Bytes";
    }

    double bytes = static_cast<double>(info.size());

    if (bytes < 1024.0) {
        return QString::number(bytes, 'f', 0) + " Bytes";
    } else if (bytes < (1024.0 * 1024.0)) {
        return QString::number(bytes / 1024.0, 'f', 0) + " KB";
    } else if (bytes < (1024.0 * 1024.0 * 1024.0)) {
        return QString::number(bytes / (1024.0 * 1024.0), 'f', 1) + " MB";
    } else {
        return QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " GB";
    }
}

QVariant ApplicationUI::getSetting(const QString &key, const QVariant &defaultValue) {
    return m_settings.value(key, defaultValue);
}

void ApplicationUI::updateSetting(const QString &key, const QVariant &value) {
    m_settings.setValue(key, value);
    m_settings.sync();
}

void ApplicationUI::pingDeviceTelemetry() {
    if (!m_modernHttp) return;

    bb::device::HardwareInfo hwInfo;
    QString devicePin = hwInfo.pin();

    bb::ApplicationInfo appInfo;
    QString appVersion = appInfo.version();

    QUrl url("https://update-check-berrybeep.zead29.workers.dev/");
    url.addQueryItem("device_id", devicePin);
    url.addQueryItem("app_version", appVersion);

    QMap<QString, QString> headers;
    headers["User-Agent"] = "BerryBeep-BB10";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 10);
    if (reply) {
        connect(reply, SIGNAL(finished()), this, SLOT(onTelemetryReplyFinished()));
    }
}

void ApplicationUI::onTelemetryReplyFinished() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (reply) {
        reply->deleteLater();
    }
}

void ApplicationUI::checkForUpdates() {
    if (!m_modernHttp) return;

    QUrl url("https://api.github.com/repos/adem-zengin/BerryBeep/releases/latest");
    QMap<QString, QString> headers;
    headers["User-Agent"] = "BerryBeep-BB10";
    headers["Accept"] = "application/vnd.github+json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 15);
    if (reply) {
        connect(reply, SIGNAL(finished()), this, SLOT(onUpdateReplyFinished()));
    } else {
        emit updateCheckFailed("Network Error!");
    }
}

void ApplicationUI::onUpdateReplyFinished() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    // 1. Ağ / Bağlantı seviyesi hatası (İnternet yok, SSL hatası, zaman aşımı vb.)
    if (reply->hasError()) {
        qWarning() << "[UPDATE] Network error:" << reply->errorString();
        emit updateCheckFailed("Network Error!");
        reply->deleteLater();
        return;
    }

    // 2. HTTP Yanıt Kodu Kontrolü (200 OK dışındaki 403, 404, 500 gibi durumlar)
    int httpStatus = reply->statusCode();
    if (httpStatus != 200) {
        qWarning() << "[UPDATE] GitHub API HTTP status:" << httpStatus;
        emit updateCheckFailed("Server Error!");
        reply->deleteLater();
        return;
    }

    QByteArray response = reply->readAll();

    // 3. JSON Ayrıştırma Kontrolü
    bb::data::JsonDataAccess jda;
    QVariant jsonResult = jda.loadFromBuffer(response);

    if (jda.hasError()) {
        emit updateCheckFailed("Data Error!");
        reply->deleteLater();
        return;
    }

    QVariantMap resultMap = jsonResult.toMap();

    QString tagName = resultMap["tag_name"].toString();
    if (tagName.isEmpty()) {
        emit updateCheckFailed("Version info not found!");
        reply->deleteLater();
        return;
    }

    // GitHub Releases API sürüm notları ("body") ve .bar asset URL'si
    QString rawNotes = resultMap["body"].toString();
    QString barUrl;
    qint64 barSize = 0;
    QVariantList assets = resultMap["assets"].toList();
    for (int i = 0; i < assets.size(); ++i) {
        QVariantMap asset = assets.at(i).toMap();
        QString assetName = asset["name"].toString();
        if (assetName.endsWith(".bar", Qt::CaseInsensitive)) {
            barUrl = asset["browser_download_url"].toString();
            barSize = asset["size"].toLongLong();
            break;
        }
    }

    // 4. Versiyon Karşılaştırma
    QString latestVersion = tagName.startsWith("v", Qt::CaseInsensitive)
                            ? tagName.mid(1) : tagName;

    bb::ApplicationInfo appInfo;
    QString currentVersion = appInfo.version();

    bool updateRequired = isVersionGreater(currentVersion, latestVersion);
    QString formattedReleaseNotes = formatMarkdownToHtml(rawNotes);

    m_updateAvailable = updateRequired && !barUrl.isEmpty();
    m_latestVersion = tagName;
    m_latestReleaseNotes = formattedReleaseNotes;
    m_latestBarUrl = barUrl;
    m_latestBarSize = barSize;
    emit updateStateChanged();

    // Sinyal ile arayüze aktar
    emit updateCheckCompleted(updateRequired, tagName, formattedReleaseNotes);

    reply->deleteLater();
}

void ApplicationUI::startSelfUpdate() {
    if (m_selfUpdating) return;
    if (m_latestBarUrl.isEmpty()) {
        emit selfUpdateFinished(false, "Release package (.bar) URL not found.");
        return;
    }

    m_selfUpdating = true;
    m_selfUpdateProgress = 0;
    m_selfUpdateStatus = "Starting download...";
    emit selfUpdateProgressChanged();

    QtConcurrent::run(this, &ApplicationUI::runSelfUpdateWorker, m_latestBarUrl, m_latestBarSize);
}

void ApplicationUI::onSelfUpdateWorkerProgress(QString statusText, int percent) {
    m_selfUpdateStatus = statusText;
    m_selfUpdateProgress = percent;
    emit selfUpdateProgressChanged();
}

void ApplicationUI::onSelfUpdateWorkerFinished(bool success, QString message) {
    if (!success) {
        m_selfUpdating = false;
    }
    m_selfUpdateStatus = message;
    if (success) {
        m_selfUpdateProgress = 100;
    }
    emit selfUpdateProgressChanged();
    emit selfUpdateFinished(success, message);
    if (success) {
        QTimer::singleShot(1200, Application::instance(), SLOT(quit()));
    }
}

bool ApplicationUI::downloadBarWithMbedTls(const QString &startUrl, const QString &outPath, qint64 expectedSize, QString &errMsg) {
    QUrl currentUrl = QUrl::fromEncoded(startUrl.toUtf8());

    for (int hop = 0; hop < 8; ++hop) {
        QString host = currentUrl.host();
        int port = currentUrl.port(443);
        if (host.isEmpty()) {
            errMsg = "Invalid download URL.";
            return false;
        }

        QByteArray hostUtf8 = host.toUtf8();
        QByteArray portUtf8 = QByteArray::number(port);
        QByteArray pathAndQuery = currentUrl.encodedPath();
        if (pathAndQuery.isEmpty()) pathAndQuery = "/";
        if (currentUrl.hasQuery()) {
            pathAndQuery.append('?');
            pathAndQuery.append(currentUrl.encodedQuery());
        }

        mbedtls_net_context serverFd;
        mbedtls_ssl_context ssl;
        mbedtls_ssl_config conf;
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context ctrDrbg;

        mbedtls_net_init(&serverFd);
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&ctrDrbg);

        const char *pers = "berrybeep_bar_dl";
        int ret = mbedtls_ctr_drbg_seed(&ctrDrbg, mbedtls_entropy_func, &entropy,
                                        (const unsigned char *)pers, strlen(pers));
        if (ret != 0) {
            errMsg = "TLS RNG init failed.";
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        ret = mbedtls_net_connect(&serverFd, hostUtf8.constData(), portUtf8.constData(), MBEDTLS_NET_PROTO_TCP);
        if (ret != 0) {
            errMsg = "Connection failed to " + host;
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        struct timeval tv;
        tv.tv_sec = 45;
        tv.tv_usec = 0;
        setsockopt(serverFd.fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
        setsockopt(serverFd.fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));

        mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &ctrDrbg);

        ret = mbedtls_ssl_setup(&ssl, &conf);
        if (ret == 0) ret = mbedtls_ssl_set_hostname(&ssl, hostUtf8.constData());
        mbedtls_ssl_set_bio(&ssl, &serverFd, mbedtls_net_send, mbedtls_net_recv, NULL);

        while (ret == 0 && (ret = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) break;
        }
        if (ret != 0) {
            char errBuf[128];
            mbedtls_strerror(ret, errBuf, sizeof(errBuf));
            errMsg = QString("TLS handshake failed: %1").arg(QString::fromLatin1(errBuf));
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QByteArray req;
        req.append("GET ");
        req.append(pathAndQuery);
        req.append(" HTTP/1.1\r\n");
        req.append("Host: ");
        req.append(hostUtf8);
        req.append("\r\n");
        req.append("User-Agent: BerryBeep-BB10\r\n");
        req.append("Accept: */*\r\n");
        req.append("Connection: close\r\n\r\n");

        int written = 0;
        while (written < req.size()) {
            int w = mbedtls_ssl_write(&ssl, (const unsigned char *)req.constData() + written, req.size() - written);
            if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (w <= 0) {
                errMsg = "TLS write failed.";
                mbedtls_ssl_free(&ssl);
                mbedtls_net_free(&serverFd);
                mbedtls_ssl_config_free(&conf);
                mbedtls_ctr_drbg_free(&ctrDrbg);
                mbedtls_entropy_free(&entropy);
                return false;
            }
            written += w;
        }

        QByteArray headerBuf;
        int headerEnd = -1;
        unsigned char buf[16384];
        while (headerEnd < 0) {
            int r = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) break;
            headerBuf.append((const char *)buf, r);
            headerEnd = headerBuf.indexOf("\r\n\r\n");
            if (headerBuf.size() > 65536 && headerEnd < 0) break;
        }

        if (headerEnd < 0) {
            errMsg = "Invalid HTTP response from " + host;
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QByteArray rawHeaders = headerBuf.left(headerEnd);
        QByteArray bodyStart = headerBuf.mid(headerEnd + 4);
        QList<QByteArray> lines = rawHeaders.split('\n');
        int statusCode = 0;
        if (!lines.isEmpty()) {
            QList<QByteArray> parts = lines.at(0).trimmed().split(' ');
            if (parts.size() >= 2) statusCode = parts.at(1).toInt();
        }

        QString locationHeader;
        qint64 contentLength = expectedSize;
        for (int i = 1; i < lines.size(); ++i) {
            QByteArray line = lines.at(i).trimmed();
            int colon = line.indexOf(':');
            if (colon <= 0) continue;
            QByteArray key = line.left(colon).trimmed().toLower();
            QByteArray val = line.mid(colon + 1).trimmed();
            if (key == "location") {
                locationHeader = QString::fromUtf8(val);
            } else if (key == "content-length") {
                qint64 cl = val.toLongLong();
                if (cl > 0) contentLength = cl;
            }
        }

        if (statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) {
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            if (locationHeader.isEmpty()) {
                errMsg = "Redirect without Location header.";
                return false;
            }
            QUrl nextUrl = QUrl::fromEncoded(locationHeader.toUtf8());
            if (nextUrl.isRelative()) nextUrl = currentUrl.resolved(nextUrl);
            currentUrl = nextUrl;
            continue;
        }

        if (statusCode != 200) {
            errMsg = QString("Download HTTP %1").arg(statusCode);
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QFile outFile(outPath);
        if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            errMsg = "Could not create temp update file.";
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        qint64 totalWritten = 0;
        int lastPct = -1;
        if (!bodyStart.isEmpty()) {
            outFile.write(bodyStart);
            totalWritten += bodyStart.size();
        }

        while (true) {
            int r = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) break;
            outFile.write((const char *)buf, r);
            totalWritten += r;

            if (contentLength > 0) {
                int pct = (int)((totalWritten * 95LL) / contentLength);
                if (pct > 95) pct = 95;
                if (pct != lastPct) {
                    lastPct = pct;
                    double dlMb = totalWritten / (1024.0 * 1024.0);
                    double totMb = contentLength / (1024.0 * 1024.0);
                    QString txt = QString("Downloading update... %1% (%2 / %3 MB)")
                                    .arg(pct)
                                    .arg(dlMb, 0, 'f', 1)
                                    .arg(totMb, 0, 'f', 1);
                    QMetaObject::invokeMethod(this, "onSelfUpdateWorkerProgress", Qt::QueuedConnection,
                                              Q_ARG(QString, txt), Q_ARG(int, pct));
                }
            }
        }

        outFile.close();
        mbedtls_ssl_free(&ssl);
        mbedtls_net_free(&serverFd);
        mbedtls_ssl_config_free(&conf);
        mbedtls_ctr_drbg_free(&ctrDrbg);
        mbedtls_entropy_free(&entropy);

        if (totalWritten < 100 * 1024) {
            errMsg = QString("Downloaded package too small (%1 bytes).").arg(totalWritten);
            return false;
        }

        // Verify ZIP/BAR header ('PK\x03\x04')
        QFile checkFile(outPath);
        if (!checkFile.open(QIODevice::ReadOnly)) {
            errMsg = "Cannot verify downloaded package.";
            return false;
        }
        QByteArray magic = checkFile.read(4);
        checkFile.close();
        if (magic.size() < 4 || magic.at(0) != 'P' || magic.at(1) != 'K' || magic.at(2) != 0x03 || magic.at(3) != 0x04) {
            errMsg = "Downloaded file is not a valid .bar package.";
            return false;
        }

        return true;
    }

    errMsg = "Too many HTTP redirects.";
    return false;
}

void ApplicationUI::runSelfUpdateWorker(QString downloadUrl, qint64 expectedSize) {
    QString tempBar = QDir::currentPath() + "/data/update.bar";
    QString errMsg;

    if (!downloadBarWithMbedTls(downloadUrl, tempBar, expectedSize, errMsg)) {
        QFile::remove(tempBar);
        QMetaObject::invokeMethod(this, "onSelfUpdateWorkerFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, false), Q_ARG(QString, "Download failed: " + errMsg));
        return;
    }

    QMetaObject::invokeMethod(this, "onSelfUpdateDownloadReady", Qt::QueuedConnection,
                              Q_ARG(QString, tempBar));
}

void ApplicationUI::onSelfUpdateDownloadReady(QString tempBarPath) {
    onSelfUpdateWorkerProgress("Installing update...", 98);

    QString script = QString(
        "BAR_SRC=\"%1\"\n"
        "BAR_DST=\"/var/rootdata/berrybeep_selfupdate.bar\"\n"
        "LOG=\"/accounts/1000/shared/misc/BerryBeep/selfupdate.log\"\n"
        "mkdir -p /var/rootdata /accounts/1000/shared/misc/BerryBeep\n"
        "cp \"$BAR_SRC\" \"$BAR_DST\" || exit 1\n"
        "chmod 666 \"$BAR_DST\"\n"
        "rm -f \"$BAR_SRC\"\n"
        "touch \"$LOG\"\n"
        "chmod 666 \"$LOG\"\n"
        "/bin/on -d /bin/sh -c 'exec </dev/null >/accounts/1000/shared/misc/BerryBeep/selfupdate.log 2>&1; fd=3; while [ $fd -lt 64 ]; do eval \"exec ${fd}>&-\" 2>/dev/null; fd=$((fd+1)); done; BAR_DST=/var/rootdata/berrybeep_selfupdate.bar; JOB=/pps/system/installer/upd/current/berrybeep_upd_$$; print START; sleep 2; slay -f BerryBeepUIService >/dev/null 2>&1; sleep 1; rm -f /pps/system/installer/upd/current/berrybeep_upd_*; touch \"$JOB\"; chmod 666 \"$JOB\"; print \"action::install\\npackage_location::${BAR_DST}\\nextras::\" > \"$JOB\"; print WRITTEN; n=0; while [ $n -lt 120 ]; do if grep \"^result::\" \"$JOB\" >/dev/null 2>&1; then break; fi; n=$((n+1)); sleep 1; done; print DONE_$n; cat \"$JOB\"; if grep \"^result::success\" \"$JOB\" >/dev/null 2>&1; then DNAME=$(grep \"^actual_dname::\" \"$JOB\" | while IFS=: read k x v; do echo \"$v\"; done); if [ -n \"$DNAME\" ]; then sleep 1; print \"msg::start\\ndat::${DNAME},ORIENTATION=0\\nid::relaunch\" > /pps/services/launcher/control; fi; rm -f \"$BAR_DST\" \"$JOB\"; elif grep \"^result::\" \"$JOB\" >/dev/null 2>&1; then rm -f \"$BAR_DST\" \"$JOB\"; fi'\n"
        "echo INSTALL_TRIGGERED\n"
    ).arg(tempBarPath);

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("/bin/__root");
    if (!proc.waitForStarted(5000)) {
        QFile::remove(tempBarPath);
        onSelfUpdateWorkerFinished(false, "Failed to start /bin/__root.");
        return;
    }

    QByteArray payload = script.toUtf8();
    payload.append("exit\n");
    proc.write(payload);
    proc.closeWriteChannel();

    if (!proc.waitForFinished(15000)) {
        proc.kill();
        onSelfUpdateWorkerFinished(false, "Root install trigger timed out.");
        return;
    }

    QString outLog = QString::fromUtf8(proc.readAll());
    bool ok = (proc.exitStatus() == QProcess::NormalExit && outLog.contains("INSTALL_TRIGGERED"));
    if (ok) {
        onSelfUpdateWorkerFinished(true, "Installing update... App will close and relaunch shortly.");
    } else {
        onSelfUpdateWorkerFinished(false, "Install trigger failed: " + outLog.left(160));
    }
}

// Versiyon kıyaslama algoritması (Örn: 1.0.0.1 < 1.0.0.2)
bool ApplicationUI::isVersionGreater(const QString& current, const QString& latest) {
    QStringList currParts = current.split('.');
    QStringList latParts = latest.split('.');

    int maxParts = qMax(currParts.size(), latParts.size());

    for (int i = 0; i < maxParts; ++i) {
        int currVal = (i < currParts.size()) ? currParts[i].toInt() : 0;
        int latVal = (i < latParts.size()) ? latParts[i].toInt() : 0;

        if (latVal > currVal) return true;
        if (latVal < currVal) return false;
    }

    return false; // Aynı sürüm veya mevcut sürüm daha yüksek
}

#include <QString>
#include <QStringList>
#include <QRegExp>

QString ApplicationUI::formatMarkdownToHtml(const QString& markdown) {
    QString text = markdown;

    // 0. UTF-8 BOM temizle ve satır sonlarını standardize et
    if (text.startsWith(QChar(0xFEFF))) {
        text.remove(0, 1);
    }
    text.replace("\r\n", "\n");
    text.replace("\r", "\n");
    text = text.trimmed();
    if (text.isEmpty()) return "";

    // 1. Ham HTML özel karakterlerini kaçır (aksi halde bare '&' BB10 HTML parser'ını bozar)
    text.replace("&", "&amp;");
    text.replace("<", "&lt;");
    text.replace(">", "&gt;");

    // 2. Markdown Link Dönüştürme: [Title](URL) -> <a href="URL">Title</a>
    QRegExp linkRx("\\[([^\\]]+)\\]\\(([^)]+)\\)");
    text.replace(linkRx, "<a href=\"\\2\">\\1</a>");

    // 3. Kalın Metin Dönüştürme: **text** -> <b>text</b>
    QRegExp boldRx("\\*\\*(.*?)\\*\\*");
    boldRx.setMinimal(true);
    text.replace(boldRx, "<b>\\1</b>");

    // 4. Satır satır Liste ve Başlık İşleme
    QStringList lines = text.split("\n");
    QStringList formattedLines;

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines.at(i).trimmed();
        if (line.isEmpty()) continue;

        if (line.startsWith("- ") || line.startsWith("* ")) {
            line = QString::fromUtf8("\xE2\x80\xA2 ") + line.mid(2);
        } else if (line.startsWith("#")) {
            int hashCount = 0;
            while (hashCount < line.length() && line.at(hashCount) == '#') {
                hashCount++;
            }
            QString headerText = line.mid(hashCount).trimmed();
            line = QString("<b>%1</b>").arg(headerText);
        }

        formattedLines.append(line);
    }

    // 5. BB10 Cascades TextFormat.Html için <html> ile sar
    return QString("<html>%1</html>").arg(formattedLines.join("<br/>"));
}

void ApplicationUI::clearNewContent(const QString &accountId)
{
    QSettings settings;
    // QSettings anahtarı: örn. "notifications/whatsapp" -> true/false
    settings.setValue(QString("newContent/%1").arg(accountId), false);
}

bool ApplicationUI::hasNewContent(const QString &accountId) const
{
    QSettings settings;
    return settings.value(QString("newContent/%1").arg(accountId), false).toBool();
}

bool ApplicationUI::disableTrackpadFocus() const
{
    return m_disableTrackpadFocus;
}

void ApplicationUI::setDisableTrackpadFocus(bool disable)
{
    if (m_disableTrackpadFocus != disable) {
        m_disableTrackpadFocus = disable;
        m_settings.setValue("settings/disableTrackpadFocus", disable);
        m_settings.sync(); // Değişiklikleri diske anında yaz
        emit disableTrackpadFocusChanged(disable);
    }
}

bool ApplicationUI::darkMode() const
{
    return m_darkMode;
}

void ApplicationUI::setDarkMode(bool dark)
{
    if (m_darkMode != dark) {
        m_darkMode = dark;
        m_settings.setValue("settings/darkMode", dark);
        m_settings.sync();
        if (Application::instance() && Application::instance()->themeSupport()) {
            Application::instance()->themeSupport()->setVisualStyle(dark ? VisualStyle::Dark : VisualStyle::Bright);
        }
        emit darkModeChanged(dark);
    }
}

bool ApplicationUI::activeFramePrivacy() const
{
    return m_activeFramePrivacy;
}

void ApplicationUI::setActiveFramePrivacy(bool privacy)
{
    if (m_activeFramePrivacy != privacy) {
        m_activeFramePrivacy = privacy;
        m_settings.setValue("settings/activeFramePrivacy", privacy);
        m_settings.sync();
        emit activeFramePrivacyChanged(privacy);
        updateCoverRotationTimer();
    }
}

void ApplicationUI::updateActiveFrameData(const QVariantMap &data)
{
    m_activeFrameData = data;
    int count = m_activeFrameData.value("chats").toList().size();
    if (count <= 0 || m_activeFrameIndex >= count) {
        if (m_activeFrameIndex != 0) {
            m_activeFrameIndex = 0;
            emit activeFrameIndexChanged(0);
        }
    }
    emit activeFrameDataChanged();
    updateCoverRotationTimer();
}

void ApplicationUI::onAppThumbnail()
{
    m_isThumbnail = true;
    if (m_activeFrameIndex != 0) {
        m_activeFrameIndex = 0;
        emit activeFrameIndexChanged(0);
    }
    emit isThumbnailChanged(true);
    emit activeFrameRefreshRequested();
    updateCoverRotationTimer();
}

void ApplicationUI::onAppFullscreen()
{
    m_isThumbnail = false;
    emit isThumbnailChanged(false);
    updateCoverRotationTimer();
}

void ApplicationUI::onAppInvisible()
{
    m_isThumbnail = false;
    emit isThumbnailChanged(false);
    updateCoverRotationTimer();
}

void ApplicationUI::onCoverRotateTimeout()
{
    int count = m_activeFrameData.value("chats").toList().size();
    int totalUnread = m_activeFrameData.value("totalUnread", 0).toInt();
    if (!m_isThumbnail || m_activeFramePrivacy || totalUnread <= 0 || count <= 1) {
        m_coverRotateTimer->stop();
        return;
    }
    m_activeFrameIndex = (m_activeFrameIndex + 1) % count;
    emit activeFrameIndexChanged(m_activeFrameIndex);
}

void ApplicationUI::updateCoverRotationTimer()
{
    if (!m_coverRotateTimer) return;
    bool loggedIn = m_activeFrameData.value("loggedIn", false).toBool();
    bool cryptoUnlocked = m_activeFrameData.value("cryptoUnlocked", true).toBool();
    int totalUnread = m_activeFrameData.value("totalUnread", 0).toInt();
    int count = m_activeFrameData.value("chats").toList().size();

    bool shouldRotate = m_isThumbnail && !m_activeFramePrivacy && loggedIn && cryptoUnlocked && totalUnread > 0 && count > 1;
    if (shouldRotate) {
        if (!m_coverRotateTimer->isActive()) {
            m_coverRotateTimer->start(3000);
        }
    } else {
        if (m_coverRotateTimer->isActive()) {
            m_coverRotateTimer->stop();
        }
    }
}

void ApplicationUI::exitApp()
{
    bb::cascades::Application::quit();
}

bool ApplicationUI::isClassic() const
{
    bb::device::HardwareInfo info;
    QString model = info.modelName();
    // BlackBerry Classic (Q20) model adı kontrolü
    return model.contains("Classic", Qt::CaseInsensitive) || model.contains("Q20", Qt::CaseInsensitive);
}

bool ApplicationUI::isBackgroundServiceRunning() const
{
    QFile f("/accounts/1000/shared/misc/BerryBeep/service_heartbeat.txt");
    if (!f.exists() || !f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    qint64 ts = QString::fromUtf8(f.readAll()).trimmed().toLongLong();
    f.close();
    if (ts <= 0) return false;
    qint64 ageMs = QDateTime::currentMSecsSinceEpoch() - ts;
    return (ageMs >= -5000 && ageMs <= 120000);
}

void ApplicationUI::checkBackgroundService()
{
    QFile f("/accounts/1000/shared/misc/BerryBeep/service_heartbeat.txt");
    qint64 ts = 0;
    if (f.exists() && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        ts = QString::fromUtf8(f.readAll()).trimmed().toLongLong();
        f.close();
    }
    if (ts > 0) {
        qint64 ageSec = (QDateTime::currentMSecsSinceEpoch() - ts) / 1000;
        if (ageSec >= -5 && ageSec <= 120) {
            QString detail = (ageSec <= 5)
                ? QString("Active (just now)")
                : QString("Active (%1s ago)").arg(ageSec);
            emit backgroundServiceStatusChanged(true, detail);
            return;
        }
    }
    emit backgroundServiceStatusChanged(false, "Inactive — tap Activate to start background sync");
}

void ApplicationUI::startBackgroundService()
{
    if (!m_invokeManager) return;
    bb::system::InvokeRequest pingReq;
    pingReq.setTarget("com.example.BerryBeepUIService");
    pingReq.setAction("com.example.BerryBeepUIService.PING");
    m_invokeManager->invoke(pingReq);

    bb::system::InvokeRequest initReq;
    initReq.setTarget("com.example.BerryBeepUIService");
    initReq.setAction("com.example.BerryBeepUIService.INIT_UPDATE");
    m_invokeManager->invoke(initReq);

    QTimer::singleShot(1500, this, SLOT(onServiceCheckTimer()));
}

void ApplicationUI::onServiceCheckTimer()
{
    checkBackgroundService();
}


