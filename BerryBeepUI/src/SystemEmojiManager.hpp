#ifndef SYSTEMEMOJIMANAGER_HPP
#define SYSTEMEMOJIMANAGER_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class SystemEmojiManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool rootAvailable READ rootAvailable NOTIFY stateChanged)
    Q_PROPERTY(bool enabled READ enabled NOTIFY stateChanged)
    Q_PROPERTY(bool externalDetected READ externalDetected NOTIFY stateChanged)
    Q_PROPERTY(bool hasExtendedEmojis READ hasExtendedEmojis NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString busyText READ busyText NOTIFY busyChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(int progress READ progress NOTIFY busyChanged)

public:
    explicit SystemEmojiManager(QObject *parent = 0);
    virtual ~SystemEmojiManager();

    bool rootAvailable() const { return m_rootAvailable; }
    bool enabled() const { return m_enabled; }
    bool externalDetected() const { return m_externalDetected; }
    bool hasExtendedEmojis() const { return m_enabled || m_externalDetected; }
    bool busy() const { return m_busy; }
    QString busyText() const { return m_busyText; }
    QString statusText() const { return m_statusText; }
    int progress() const { return m_progress; }

    Q_INVOKABLE void refreshStatus();
    Q_INVOKABLE void setEnabled(bool enable);
    Q_INVOKABLE QVariantList getEmojisForCategory(const QString &category);
    Q_INVOKABLE void recordRecentEmoji(const QString &emoji);

signals:
    void stateChanged();
    void busyChanged();
    void operationFinished(bool success, const QString &message);
    void recentEmojisChanged();

private slots:
    void onWorkerProgress(const QString &text, int pct);
    void onWorkerApplyFinished(bool success, const QString &message);
    void onWorkerRevertFinished(bool success, const QString &message);

private:
    void setBusyState(bool isBusy, const QString &text = QString(), int pct = 0);

    bool downloadFileWithMbedTls(const QString &startUrl, const QString &outPath, QString &errMsg);
    static bool runRootScript(const QString &script, const QString &expectedMarker, QString &outLog, int timeoutMs = 45000);
    static bool patchFontNameToNoto(const QString &inputPath, const QString &outputPath, QString &errMsg);
    static bool patchColorCfr(const QString &cfrPath, QString &errMsg);
    static bool patchEmojisWsd(const QString &srcPath, const QString &dstPath);
    void runDownloadAndApplyWorker();
    void runRevertWorker();
    void ensureCatalogLoaded();
    void loadRecentEmojis();

    bool m_rootAvailable;
    bool m_enabled;
    bool m_externalDetected;
    bool m_busy;
    QString m_busyText;
    QString m_statusText;
    int m_progress;
    bool m_catalogLoaded;
    QVariantMap m_legacyCatalog;
    QVariantMap m_extendedCatalog;
    QStringList m_recentEmojis;
};

#endif // SYSTEMEMOJIMANAGER_HPP
