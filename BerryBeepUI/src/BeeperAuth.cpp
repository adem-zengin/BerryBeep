#include "BeeperAuth.hpp"
#include <QDebug>
#include <QSettings>
#include <QUrl>
#include <bb/data/JsonDataAccess>

using namespace bb::data;

static const char *BEEPER_API_BASE = "https://api.beeper.com";
static const char *BEEPER_PRIVATE_AUTH = "Bearer BEEPER-PRIVATE-API-PLEASE-DONT-USE";
static const char *BEEPER_MATRIX_HS = "https://matrix.beeper.com";

BeeperAuth::BeeperAuth(ModernHttpClient *httpClient, QObject *parent)
    : QObject(parent)
    , m_http(httpClient)
{
    QSettings settings;
    m_homeserver = settings.value("matrixHomeserver", QString::fromLatin1(BEEPER_MATRIX_HS)).toString();
    m_matrixAccessToken = settings.value("matrixAccessToken", "").toString();
    m_matrixUserId = settings.value("matrixUserId", "").toString();
    m_matrixDeviceId = settings.value("matrixDeviceId", "").toString();
    m_email = settings.value("beeperEmail", "").toString();
}

BeeperAuth::~BeeperAuth()
{
}

bool BeeperAuth::isLoggedIn() const
{
    return !m_matrixAccessToken.isEmpty() && !m_matrixUserId.isEmpty();
}

QMap<QString, QString> BeeperAuth::beeperApiHeaders() const
{
    QMap<QString, QString> h;
    h["Authorization"] = QString::fromLatin1(BEEPER_PRIVATE_AUTH);
    h["Content-Type"] = "application/json";
    h["Accept"] = "application/json";
    return h;
}

QMap<QString, QString> BeeperAuth::matrixHeaders() const
{
    QMap<QString, QString> h;
    h["Content-Type"] = "application/json";
    h["Accept"] = "application/json";
    return h;
}

QUrl BeeperAuth::beeperApiUrl(const QString &path) const
{
    return QUrl(QString::fromLatin1(BEEPER_API_BASE) + path);
}

QUrl BeeperAuth::matrixUrl(const QString &path) const
{
    QString base = m_homeserver.isEmpty() ? QString::fromLatin1(BEEPER_MATRIX_HS) : m_homeserver;
    while (base.endsWith('/')) base.chop(1);
    return QUrl(base + path);
}

QByteArray BeeperAuth::toJsonBytes(const QVariantMap &map) const
{
    JsonDataAccess jda;
    QByteArray out;
    jda.saveToBuffer(map, &out);
    return out;
}

QVariantMap BeeperAuth::fromJsonBytes(const QByteArray &data, bool *ok) const
{
    JsonDataAccess jda;
    QVariant v = jda.loadFromBuffer(data);
    if (jda.hasError()) {
        qWarning() << "[BeeperAuth] JSON parse error:" << jda.error().errorMessage() << "raw:" << data;
        if (ok) *ok = false;
        return QVariantMap();
    }
    if (ok) *ok = true;
    return v.toMap();
}

void BeeperAuth::startEmailLogin(const QString &email)
{
    QString trimmed = email.trimmed();
    if (trimmed.isEmpty() || !trimmed.contains("@")) {
        emit loginFailed("Please enter a valid Beeper email address.");
        return;
    }

    m_email = trimmed;
    m_requestId.clear();
    m_beeperJwt.clear();

    emit statusChanged("Connecting to Beeper (TLS 1.2)...");
    qDebug() << "[BeeperAuth] Step 1: POST /user/login for" << m_email;

    ModernHttpReply *reply = m_http->post(beeperApiUrl("/user/login"), QByteArray("{}"), beeperApiHeaders());
    connect(reply, SIGNAL(finished()), this, SLOT(onInitLoginFinished()));
}

void BeeperAuth::onInitLoginFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QByteArray body = reply->readAll();
    int status = reply->statusCode();
    bool hasErr = reply->hasError();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[BeeperAuth] Step 1 HTTP" << status << "err:" << errStr << "body:" << body;

    if (hasErr || status < 200 || status >= 300) {
        QString detail = hasErr ? errStr : QString::fromUtf8(body.left(200));
        emit loginFailed(QString("Beeper login init failed (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    bool ok = false;
    QVariantMap json = fromJsonBytes(body, &ok);
    if (!ok || json.value("request").toString().isEmpty()) {
        emit loginFailed("Invalid response from Beeper login init.");
        return;
    }

    m_requestId = json.value("request").toString();
    emit statusChanged("Sending 6-digit code to " + m_email + "...");
    qDebug() << "[BeeperAuth] Step 2: POST /user/login/email request=" << m_requestId;

    QVariantMap payload;
    payload["request"] = m_requestId;
    payload["email"] = m_email;
    payload["appType"] = "bbctl";
    payload["onlyExistingAccounts"] = true;

    ModernHttpReply *emailReply = m_http->post(beeperApiUrl("/user/login/email"), toJsonBytes(payload), beeperApiHeaders());
    connect(emailReply, SIGNAL(finished()), this, SLOT(onEmailSubmitFinished()));
}

void BeeperAuth::onEmailSubmitFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QByteArray body = reply->readAll();
    int status = reply->statusCode();
    bool hasErr = reply->hasError();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[BeeperAuth] Step 2 HTTP" << status << "err:" << errStr << "body:" << body;

    if (hasErr || status < 200 || status >= 300) {
        QString detail = hasErr ? errStr : QString::fromUtf8(body.left(200));
        emit loginFailed(QString("Failed to send login code (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    QSettings settings;
    settings.setValue("beeperEmail", m_email);
    settings.sync();

    emit statusChanged("Verification code sent! Check your email.");
    emit emailCodeSent(m_email);
}

void BeeperAuth::verifyEmailCode(const QString &code)
{
    QString trimmed = code.trimmed();
    if (trimmed.isEmpty()) {
        emit loginFailed("Please enter the 6-digit verification code.");
        return;
    }
    if (m_requestId.isEmpty()) {
        emit loginFailed("Login session expired. Please request a new code.");
        return;
    }

    emit statusChanged("Verifying code...");
    qDebug() << "[BeeperAuth] Step 3: POST /user/login/response";

    QVariantMap payload;
    payload["request"] = m_requestId;
    payload["response"] = trimmed;
    payload["appType"] = "bbctl";
    payload["onlyExistingAccounts"] = true;

    ModernHttpReply *reply = m_http->post(beeperApiUrl("/user/login/response"), toJsonBytes(payload), beeperApiHeaders());
    connect(reply, SIGNAL(finished()), this, SLOT(onCodeVerifyFinished()));
}

void BeeperAuth::onCodeVerifyFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QByteArray body = reply->readAll();
    int status = reply->statusCode();
    bool hasErr = reply->hasError();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[BeeperAuth] Step 3 HTTP" << status << "err:" << errStr;

    if (hasErr || status < 200 || status >= 300) {
        QString detail = hasErr ? errStr : QString::fromUtf8(body.left(200));
        emit loginFailed(QString("Code verification failed (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    bool ok = false;
    QVariantMap json = fromJsonBytes(body, &ok);
    if (!ok) {
        emit loginFailed("Invalid response while verifying code.");
        return;
    }

    m_beeperJwt = json.value("token").toString();
    if (m_beeperJwt.isEmpty()) {
        emit loginFailed("No JWT token returned by Beeper. Check the code and try again.");
        return;
    }

    QString hs = json.value("homeserver").toString();
    if (!hs.isEmpty()) {
        m_homeserver = hs;
    } else if (m_homeserver.isEmpty()) {
        m_homeserver = QString::fromLatin1(BEEPER_MATRIX_HS);
    }

    emit statusChanged("Signing in to Matrix (" + m_homeserver + ")...");
    qDebug() << "[BeeperAuth] Step 4: POST /_matrix/client/v3/login (org.matrix.login.jwt)";

    QVariantMap matrixPayload;
    matrixPayload["type"] = "org.matrix.login.jwt";
    matrixPayload["token"] = m_beeperJwt;
    matrixPayload["initial_device_display_name"] = "BerryBeep (BlackBerry 10)";

    ModernHttpReply *mReply = m_http->post(matrixUrl("/_matrix/client/v3/login"), toJsonBytes(matrixPayload), matrixHeaders());
    connect(mReply, SIGNAL(finished()), this, SLOT(onMatrixLoginFinished()));
}

void BeeperAuth::onMatrixLoginFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QByteArray body = reply->readAll();
    int status = reply->statusCode();
    bool hasErr = reply->hasError();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[BeeperAuth] Step 4 HTTP" << status << "err:" << errStr;

    if (hasErr || status < 200 || status >= 300) {
        QString detail = hasErr ? errStr : QString::fromUtf8(body.left(200));
        emit loginFailed(QString("Matrix login failed (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    bool ok = false;
    QVariantMap json = fromJsonBytes(body, &ok);
    if (!ok) {
        emit loginFailed("Invalid Matrix login response.");
        return;
    }

    m_matrixAccessToken = json.value("access_token").toString();
    m_matrixUserId = json.value("user_id").toString();
    m_matrixDeviceId = json.value("device_id").toString();

    if (m_matrixAccessToken.isEmpty() || m_matrixUserId.isEmpty()) {
        emit loginFailed("Matrix login succeeded but access_token/user_id missing.");
        return;
    }

    QSettings settings;
    settings.setValue("matrixHomeserver", m_homeserver);
    settings.setValue("matrixAccessToken", m_matrixAccessToken);
    settings.setValue("matrixUserId", m_matrixUserId);
    settings.setValue("matrixDeviceId", m_matrixDeviceId);
    settings.setValue("beeperEmail", m_email);
    settings.setValue("serverUrl", m_homeserver);
    settings.setValue("accessToken", m_matrixAccessToken);
    settings.sync();

    qDebug() << "[BeeperAuth] Logged in as" << m_matrixUserId << "device:" << m_matrixDeviceId;
    emit statusChanged("Signed in as " + m_matrixUserId);
    emit loginSucceeded(m_matrixUserId, m_matrixDeviceId, m_homeserver, m_matrixAccessToken);
}

void BeeperAuth::logout()
{
    m_requestId.clear();
    m_beeperJwt.clear();
    m_matrixAccessToken.clear();
    m_matrixUserId.clear();
    m_matrixDeviceId.clear();

    QSettings settings;
    settings.remove("matrixAccessToken");
    settings.remove("matrixUserId");
    settings.remove("matrixDeviceId");
    settings.remove("accessToken");
    settings.remove("recoveryKey");
    settings.sync();

    emit statusChanged("Logged out.");
    emit loggedOut();
}
