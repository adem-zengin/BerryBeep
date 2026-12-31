#ifndef BEEPERAUTH_HPP
#define BEEPERAUTH_HPP

#include <QObject>
#include <QString>
#include <QVariantMap>
#include "ModernHttpClient.hpp"

class BeeperAuth : public QObject
{
    Q_OBJECT

public:
    explicit BeeperAuth(ModernHttpClient *httpClient, QObject *parent = 0);
    virtual ~BeeperAuth();

    void startEmailLogin(const QString &email);
    void verifyEmailCode(const QString &code);
    void logout();

    bool isLoggedIn() const;
    QString homeserver() const { return m_homeserver; }
    QString accessToken() const { return m_matrixAccessToken; }
    QString userId() const { return m_matrixUserId; }
    QString deviceId() const { return m_matrixDeviceId; }
    QString email() const { return m_email; }

signals:
    void statusChanged(const QString &status);
    void emailCodeSent(const QString &email);
    void loginSucceeded(const QString &userId, const QString &deviceId, const QString &homeserver, const QString &accessToken);
    void loginFailed(const QString &errorMessage);
    void loggedOut();

private slots:
    void onInitLoginFinished();
    void onEmailSubmitFinished();
    void onCodeVerifyFinished();
    void onMatrixLoginFinished();

private:
    QMap<QString, QString> beeperApiHeaders() const;
    QMap<QString, QString> matrixHeaders() const;
    QUrl beeperApiUrl(const QString &path) const;
    QUrl matrixUrl(const QString &path) const;
    QByteArray toJsonBytes(const QVariantMap &map) const;
    QVariantMap fromJsonBytes(const QByteArray &data, bool *ok = 0) const;

    ModernHttpClient *m_http;
    QString m_requestId;
    QString m_email;
    QString m_beeperJwt;

    QString m_homeserver;
    QString m_matrixAccessToken;
    QString m_matrixUserId;
    QString m_matrixDeviceId;
};

#endif // BEEPERAUTH_HPP
