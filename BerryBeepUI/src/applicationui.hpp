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

#ifndef ApplicationUI_HPP_
#define ApplicationUI_HPP_

#include <QObject>
#include <QFileSystemWatcher>
#include <QSettings>

namespace bb {
    namespace cascades {
        class LocaleHandler;
    }
    namespace system {
        class InvokeManager;
        class InvokeRequest;
        class CardDoneMessage;
    }
}

class QTranslator;
class QTimer;
class ModernHttpClient;
class Database;

/*!
 * @brief Application UI object
 *
 * Use this object to create and init app UI, to create context objects, to register the new meta types etc.
 */
class ApplicationUI: public QObject
{
    Q_OBJECT
    Q_PROPERTY(int dbUpdateTrigger READ dbUpdateTrigger NOTIFY dbUpdateTriggerChanged)
    Q_PROPERTY(bool disableTrackpadFocus READ disableTrackpadFocus WRITE setDisableTrackpadFocus NOTIFY disableTrackpadFocusChanged)
    Q_PROPERTY(bool darkMode READ darkMode WRITE setDarkMode NOTIFY darkModeChanged)
    Q_PROPERTY(bool activeFramePrivacy READ activeFramePrivacy WRITE setActiveFramePrivacy NOTIFY activeFramePrivacyChanged)
    Q_PROPERTY(bool isThumbnail READ isThumbnail NOTIFY isThumbnailChanged)
    Q_PROPERTY(QVariantMap activeFrameData READ activeFrameData NOTIFY activeFrameDataChanged)
    Q_PROPERTY(int activeFrameIndex READ activeFrameIndex NOTIFY activeFrameIndexChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updateStateChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateStateChanged)
    Q_PROPERTY(QString latestReleaseNotes READ latestReleaseNotes NOTIFY updateStateChanged)
    Q_PROPERTY(bool selfUpdating READ selfUpdating NOTIFY selfUpdateProgressChanged)
    Q_PROPERTY(int selfUpdateProgress READ selfUpdateProgress NOTIFY selfUpdateProgressChanged)
    Q_PROPERTY(QString selfUpdateStatus READ selfUpdateStatus NOTIFY selfUpdateProgressChanged)
    Q_PROPERTY(bool isClassic READ isClassic CONSTANT)

public:
    ApplicationUI();
    virtual ~ApplicationUI() { }

    // servis veritabanını güncelleyince olması gereken yenileme
    int dbUpdateTrigger() const { return m_dbUpdateTrigger; }
    Q_INVOKABLE void setActionBarColor(QString hexColor);
    Q_INVOKABLE QString getFileSizeFormatted(const QString &filePath);
    Q_INVOKABLE QVariant getSetting(const QString &key, const QVariant &defaultValue);
    Q_INVOKABLE void updateSetting(const QString &key, const QVariant &value);
    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void startSelfUpdate();
    bool updateAvailable() const { return m_updateAvailable; }
    QString latestVersion() const { return m_latestVersion; }
    QString latestReleaseNotes() const { return m_latestReleaseNotes; }
    bool selfUpdating() const { return m_selfUpdating; }
    int selfUpdateProgress() const { return m_selfUpdateProgress; }
    QString selfUpdateStatus() const { return m_selfUpdateStatus; }
    Q_INVOKABLE void clearNewContent(const QString &accountId);
    Q_INVOKABLE bool hasNewContent(const QString &accountId) const;
    // Getter ve Setter metotları
    bool disableTrackpadFocus() const;
    Q_INVOKABLE void setDisableTrackpadFocus(bool disable);

    bool darkMode() const;
    Q_INVOKABLE void setDarkMode(bool dark);
    bool activeFramePrivacy() const;
    Q_INVOKABLE void setActiveFramePrivacy(bool privacy);
    bool isThumbnail() const { return m_isThumbnail; }
    QVariantMap activeFrameData() const { return m_activeFrameData; }
    int activeFrameIndex() const { return m_activeFrameIndex; }
    Q_INVOKABLE void updateActiveFrameData(const QVariantMap &data);
    Q_INVOKABLE void exitApp();
    bool isClassic() const;
    Q_INVOKABLE QString pendingAccountId() const { return m_pendingAccountId; }
    Q_INVOKABLE QString pendingChatId() const { return m_pendingChatId; }
    Q_INVOKABLE void clearPendingInvoke();
    Q_INVOKABLE QVariantMap pendingShareData() const { return m_pendingShareData; }
    Q_INVOKABLE void clearPendingShare();
    Q_INVOKABLE void closeCard();
    Q_INVOKABLE bool isCardMode() const { return m_isCardMode; }
    Q_INVOKABLE bool isBackgroundServiceRunning() const;
    Q_INVOKABLE void checkBackgroundService();
    Q_INVOKABLE void startBackgroundService();



signals:
    // servis veritabanını güncelleyince olması gereken yenileme
    // main.qml burayı dinlemede
    void dbUpdateTriggerChanged();
    void updateCheckCompleted(bool updateRequired, QString latestVersion, QString releaseNotes);
    void updateCheckFailed(QString errorMessage);
    void updateStateChanged();
    void selfUpdateProgressChanged();
    void selfUpdateFinished(bool success, QString message);
    void disableTrackpadFocusChanged(bool disable);
    void darkModeChanged(bool dark);
    void activeFramePrivacyChanged(bool privacy);
    void isThumbnailChanged(bool thumbnail);
    void activeFrameDataChanged();
    void activeFrameIndexChanged(int index);
    void activeFrameRefreshRequested();
    void openChatRequested(QString accountId, QString chatId);
    void shareRequested(QVariantMap shareData);
    void backgroundServiceStatusChanged(bool running, QString detail);

private slots:
    void onSystemLanguageChanged();
    void onUIRefreshTriggered(const QString &path);
    void onUpdateReplyFinished();
    void pingDeviceTelemetry();
    void onTelemetryReplyFinished();
    void onSelfUpdateWorkerProgress(QString statusText, int percent);
    void onSelfUpdateDownloadReady(QString tempBarPath);
    void onSelfUpdateWorkerFinished(bool success, QString message);
    void forceExitForUpdate();
    void onInvoked(const bb::system::InvokeRequest &request);
    void onCardPooled(const bb::system::CardDoneMessage &doneMessage);
    void onServiceCheckTimer();
    void onAppThumbnail();
    void onAppFullscreen();
    void onAppInvisible();
    void onCoverRotateTimeout();
private:
    QTranslator* m_translator;
    bb::cascades::LocaleHandler* m_localeHandler;
    bb::system::InvokeManager* m_invokeManager;
    QFileSystemWatcher* m_uiWatcher;
    int m_dbUpdateTrigger;
    bool m_isCardMode;
    QSettings m_settings;
    ModernHttpClient* m_modernHttp;
    Database* m_database;
    bool isVersionGreater(const QString& current, const QString& latest);
    QString formatMarkdownToHtml(const QString& markdown);
    void runSelfUpdateWorker(QString downloadUrl, qint64 expectedSize);
    bool downloadBarWithMbedTls(const QString &startUrl, const QString &outPath, qint64 expectedSize, QString &errMsg);
    bool m_updateAvailable;
    QString m_latestVersion;
    QString m_latestReleaseNotes;
    QString m_latestBarUrl;
    qint64 m_latestBarSize;
    bool m_selfUpdating;
    int m_selfUpdateProgress;
    QString m_selfUpdateStatus;
    bool m_disableTrackpadFocus;
    bool m_darkMode;
    bool m_activeFramePrivacy;
    bool m_isThumbnail;
    QVariantMap m_activeFrameData;
    int m_activeFrameIndex;
    QTimer* m_coverRotateTimer;
    void updateCoverRotationTimer();
    QString m_pendingAccountId;
    QString m_pendingChatId;
    QVariantMap m_pendingShareData;
};

#endif /* ApplicationUI_HPP_ */
