#ifndef HUBINTEGRATION_HPP
#define HUBINTEGRATION_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QMap>
#include <QSettings>
#include <bb/pim/unified/unified_data_source.h>

class HubIntegration : public QObject
{
    Q_OBJECT
public:
    explicit HubIntegration(QObject *parent = 0);
    virtual ~HubIntegration();

    bool initialize();
    bool isInitialized() const { return m_initialized; }

    // Create/update dedicated Hub accounts for all active BerryBeep tabs
    void syncAccounts();

    // Add or update a chat item in its dedicated Hub account
    bool postOrUpdateMessage(const QString &accountID,
                             const QString &chatID,
                             const QString &title,
                             const QString &body,
                             qint64 timestampMs,
                             int unreadCount,
                             bool notify);

    // Mark a chat item as read in the Hub (clears bold/splat)
    void markChatRead(const QString &accountID, const QString &chatID);

    // Resolve tab icon filename in assets/images for a given account/network
    static QString iconFileForAccount(const QString &accountID, const QString &networkName);
    static QString iconFileForItem(const QString &accountID, const QString &networkName, bool isUnread);

private:
    uds_account_key_t ensureAccount(const QString &accountID);
    uds_account_key_t getOrAssignUdsAccountId(const QString &accountID);

    uds_context_t m_udsHandle;
    bool m_initialized;
    QString m_assetPath;
    QMap<QString, uds_account_key_t> m_registeredAccounts;
    QMap<QString, QString> m_lastTitleByChat;
    QMap<QString, QString> m_lastBodyByChat;
    QMap<QString, qint64> m_lastTsByChat;
};

#endif // HUBINTEGRATION_HPP
