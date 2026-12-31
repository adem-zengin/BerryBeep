#ifndef CONTACTAVATARSYNC_HPP
#define CONTACTAVATARSYNC_HPP

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class Database;
class ScreenManager;

class ContactAvatarSync : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString selectedAccountId READ selectedAccountId WRITE setSelectedAccountId NOTIFY settingsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)

public:
    explicit ContactAvatarSync(Database *db, ScreenManager *screenManager = 0, QObject *parent = 0);
    virtual ~ContactAvatarSync();

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enable);

    QString selectedAccountId() const { return m_selectedAccountId; }
    void setSelectedAccountId(const QString &accountId);

    bool busy() const { return m_busy; }
    int progress() const { return m_progress; }
    QString statusText() const { return m_statusText; }

    Q_INVOKABLE QVariantList getAvailableNetworks();
    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void checkWeeklySync();

    static QString normalizePhoneKey(const QString &raw);
    static QString extractPhoneFromId(const QString &userId);
    static bool isSupportedImageFile(const QString &path);

signals:
    void settingsChanged();
    void busyChanged();
    void progressChanged();
    void statusChanged();
    void syncFinished(bool success, const QString &message);

private slots:
    void onProgressUpdate(const QString &text, int pct);
    void onScanFinished(const QVariantList &matchedEntries, int totalMatched);
    void onAvatarDownloaded(const QString &chatID, const QString &localUrl);
    void onAvatarDownloadFailed(const QString &chatID);
    void onApplyFinished(int updated, int skipped, const QVariantMap &newAppliedMap);

private:
    void loadSettings();
    void updateIdleStatusText();
    void setProgressState(const QString &text, int pct);
    void startApplyPhase();

    Database *m_db;
    ScreenManager *m_screenManager;
    bool m_enabled;
    QString m_selectedAccountId;
    qint64 m_lastSyncEpoch;
    int m_lastUpdatedCount;
    int m_lastMatchedCount;
    bool m_busy;
    int m_progress;
    QString m_statusText;

    // Active pipeline state
    QVariantList m_matchedEntries;
    int m_totalMatched;
    QSet<QString> m_pendingDownloadKeys;
    QHash<QString, QString> m_downloadedLocalPaths;
    int m_dlTotal;
    int m_dlDone;
    QVariantMap m_appliedMap;
};

#endif // CONTACTAVATARSYNC_HPP
