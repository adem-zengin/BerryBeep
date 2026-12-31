#include "MatrixCrypto.hpp"
#include <QDebug>
#include <QSettings>
#include <QDir>
#include <QUuid>
#include <QDateTime>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlError>
#include <bb/data/JsonDataAccess>

#include <cstring>
#include <cstdlib>
#include <vector>

#include "olm/olm.h"
#include "olm/inbound_group_session.h"
#include "olm/outbound_group_session.h"
#include "olm/pk.h"

#include "mbedtls/md.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/aes.h"
#include "mbedtls/gcm.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"

using namespace bb::data;

static const char *OLM_PICKLE_KEY = "berrybeep_olm_v1";

MatrixCrypto::MatrixCrypto(ModernHttpClient *httpClient, QObject *parent)
    : QObject(parent)
    , m_http(httpClient)
    , m_account(0)
    , m_deviceKeysUploaded(false)
    , m_unlocked(false)
{
    initOlmAccount();
    initKeyDb();
    loadCachedKeysFromDb();
}

MatrixCrypto::~MatrixCrypto()
{
    clearSessions();
    if (m_account) {
        olm_clear_account(m_account);
        std::free(m_account);
        m_account = 0;
    }
}

void MatrixCrypto::clearSessions()
{
    for (QMap<QString, OlmInboundGroupSession*>::iterator it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value()) {
            olm_clear_inbound_group_session(it.value());
            std::free(it.value());
        }
    }
    m_sessions.clear();

    for (QMap<QString, OlmOutboundGroupSession*>::iterator it = m_outboundSessions.begin(); it != m_outboundSessions.end(); ++it) {
        if (it.value()) {
            olm_clear_outbound_group_session(it.value());
            std::free(it.value());
        }
    }
    m_outboundSessions.clear();
}

void MatrixCrypto::fillRandomBytes(unsigned char *buf, size_t len)
{
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);
    const char *pers = "berrybeep_olm_rng";
    mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                          reinterpret_cast<const unsigned char*>(pers), std::strlen(pers));
    mbedtls_ctr_drbg_random(&ctr_drbg, buf, len);
    mbedtls_ctr_drbg_free(&ctr_drbg);
    mbedtls_entropy_free(&entropy);
}

static QByteArray escapeJsonString(const QString &s)
{
    QByteArray utf8 = s.toUtf8();
    QByteArray out;
    out.append('"');
    for (int i = 0; i < utf8.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(utf8.at(i));
        if (c == '"') out.append("\\\"");
        else if (c == '\\') out.append("\\\\");
        else if (c == '\b') out.append("\\b");
        else if (c == '\f') out.append("\\f");
        else if (c == '\n') out.append("\\n");
        else if (c == '\r') out.append("\\r");
        else if (c == '\t') out.append("\\t");
        else if (c < 0x20) {
            out.append(QString("\\u%1").arg(c, 4, 16, QChar('0')).toLatin1());
        } else {
            out.append(static_cast<char>(c));
        }
    }
    out.append('"');
    return out;
}

QByteArray MatrixCrypto::toCanonicalJson(const QVariant &val)
{
    switch (val.type()) {
    case QVariant::Map: {
        QVariantMap map = val.toMap();
        QByteArray out("{");
        bool first = true;
        // QMap iterates in strictly sorted key order!
        for (QVariantMap::const_iterator it = map.begin(); it != map.end(); ++it) {
            if (!first) out.append(',');
            first = false;
            out.append(escapeJsonString(it.key()));
            out.append(':');
            out.append(toCanonicalJson(it.value()));
        }
        out.append('}');
        return out;
    }
    case QVariant::List: {
        QVariantList list = val.toList();
        QByteArray out("[");
        for (int i = 0; i < list.size(); ++i) {
            if (i > 0) out.append(',');
            out.append(toCanonicalJson(list.at(i)));
        }
        out.append(']');
        return out;
    }
    case QVariant::StringList: {
        QStringList list = val.toStringList();
        QByteArray out("[");
        for (int i = 0; i < list.size(); ++i) {
            if (i > 0) out.append(',');
            out.append(escapeJsonString(list.at(i)));
        }
        out.append(']');
        return out;
    }
    case QVariant::String:
        return escapeJsonString(val.toString());
    case QVariant::Bool:
        return val.toBool() ? "true" : "false";
    case QVariant::Int:
    case QVariant::LongLong:
        return QByteArray::number(val.toLongLong());
    case QVariant::UInt:
    case QVariant::ULongLong:
        return QByteArray::number(val.toULongLong());
    case QVariant::Double:
        return QByteArray::number(val.toDouble(), 'g', 15);
    default:
        return "null";
    }
}

void MatrixCrypto::initOlmAccount()
{
    void *mem = std::malloc(olm_account_size());
    m_account = olm_account(mem);

    QSettings settings;
    QString pickle = settings.value("olmAccountPickle", "").toString();
    bool loaded = false;
    if (!pickle.isEmpty()) {
        QByteArray pBytes = pickle.toLatin1();
        size_t res = olm_unpickle_account(m_account,
                                          OLM_PICKLE_KEY, std::strlen(OLM_PICKLE_KEY),
                                          pBytes.data(), pBytes.size());
        if (res != olm_error()) {
            loaded = true;
        }
    }

    if (!loaded) {
        size_t randLen = olm_create_account_random_length(m_account);
        QByteArray rnd(static_cast<int>(randLen), '\0');
        fillRandomBytes(reinterpret_cast<unsigned char*>(rnd.data()), randLen);
        olm_create_account(m_account, rnd.data(), randLen);
        saveOlmAccount();
    }

    size_t idLen = olm_account_identity_keys_length(m_account);
    QByteArray idBuf(static_cast<int>(idLen), '\0');
    if (olm_account_identity_keys(m_account, idBuf.data(), idBuf.size()) != olm_error()) {
        JsonDataAccess jda;
        QVariantMap keys = jda.loadFromBuffer(idBuf).toMap();
        m_curve25519Key = keys.value("curve25519").toString();
        m_ed25519Key = keys.value("ed25519").toString();
        qDebug() << "[MatrixCrypto] OlmAccount ready. curve25519:" << m_curve25519Key.left(12) << "ed25519:" << m_ed25519Key.left(12);
    }
}

void MatrixCrypto::saveOlmAccount()
{
    if (!m_account) return;
    size_t len = olm_pickle_account_length(m_account);
    QByteArray buf(static_cast<int>(len), '\0');
    size_t res = olm_pickle_account(m_account,
                                    OLM_PICKLE_KEY, std::strlen(OLM_PICKLE_KEY),
                                    buf.data(), buf.size());
    if (res != olm_error()) {
        QSettings settings;
        settings.setValue("olmAccountPickle", QString::fromLatin1(buf.constData(), static_cast<int>(res)));
        settings.sync();
    }
}

QString MatrixCrypto::signCanonicalJson(const QVariantMap &obj)
{
    if (!m_account) return QString();
    QByteArray canon = toCanonicalJson(obj);
    size_t sigLen = olm_account_signature_length(m_account);
    QByteArray sigBuf(static_cast<int>(sigLen), '\0');
    size_t res = olm_account_sign(m_account,
                                  canon.constData(), canon.size(),
                                  sigBuf.data(), sigBuf.size());
    if (res == olm_error()) return QString();
    return QString::fromLatin1(sigBuf.constData(), static_cast<int>(res));
}

void MatrixCrypto::setCredentials(const QString &homeserver, const QString &accessToken, const QString &userId, const QString &deviceId)
{
    m_homeserver = homeserver;
    m_accessToken = accessToken;
    m_userId = userId;
    if (!deviceId.isEmpty()) {
        m_deviceId = deviceId;
    } else if (m_deviceId.isEmpty()) {
        QSettings settings;
        m_deviceId = settings.value("matrixDeviceId", "").toString();
    }
    if (!m_accessToken.isEmpty() && !m_userId.isEmpty() && !m_deviceId.isEmpty() && !m_deviceKeysUploaded) {
        ensureDeviceKeysUploaded();
    }
}

void MatrixCrypto::ensureDeviceKeysUploaded()
{
    if (!m_account || m_accessToken.isEmpty() || m_userId.isEmpty() || m_deviceId.isEmpty()) return;
    if (m_deviceKeysUploaded) return;

    QVariantMap deviceKeys;
    deviceKeys["user_id"] = m_userId;
    deviceKeys["device_id"] = m_deviceId;
    QStringList algos;
    algos << "m.olm.v1.curve25519-aes-sha2" << "m.megolm.v1.aes-sha2";
    deviceKeys["algorithms"] = algos;

    QVariantMap keysMap;
    keysMap["curve25519:" + m_deviceId] = m_curve25519Key;
    keysMap["ed25519:" + m_deviceId] = m_ed25519Key;
    deviceKeys["keys"] = keysMap;

    QString sig = signCanonicalJson(deviceKeys);
    QVariantMap userSigs;
    userSigs["ed25519:" + m_deviceId] = sig;
    QVariantMap sigs;
    sigs[m_userId] = userSigs;
    deviceKeys["signatures"] = sigs;

    QVariantMap payload;
    payload["device_keys"] = deviceKeys;

    QByteArray body = toCanonicalJson(payload);
    qDebug() << "[MatrixCrypto] Uploading device keys for" << m_userId << m_deviceId;
    ModernHttpReply *reply = m_http->post(matrixUrl("/_matrix/client/v3/keys/upload"), body, authHeaders(), 30);
    connect(reply, SIGNAL(finished()), this, SLOT(onKeysUploadFinished()));
}

void MatrixCrypto::onKeysUploadFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();
    qDebug() << "[MatrixCrypto] /keys/upload HTTP" << status << "body:" << body.left(200);
    if (status >= 200 && status < 300) {
        m_deviceKeysUploaded = true;
        JsonDataAccess jda;
        QVariantMap resp = jda.loadFromBuffer(body).toMap();
        int otkCount = resp.value("one_time_key_counts").toMap().value("signed_curve25519", 0).toInt();
        if (otkCount < 10) {
            uploadOneTimeKeys(25);
        }

        QSettings settings;
        QString seedB64 = settings.value("selfSigningSeedB64", "").toString();
        if (!seedB64.isEmpty()) {
            QByteArray seed = QByteArray::fromBase64(seedB64.toLatin1());
            if (seed.size() == 32) {
                crossSignOwnDevice(seed);
            }
        }
    }
}

void MatrixCrypto::uploadOneTimeKeys(int count)
{
    if (!m_account || m_accessToken.isEmpty() || m_userId.isEmpty() || m_deviceId.isEmpty()) return;

    size_t randLen = olm_account_generate_one_time_keys_random_length(m_account, static_cast<size_t>(count));
    QByteArray rnd(static_cast<int>(randLen), '\0');
    fillRandomBytes(reinterpret_cast<unsigned char*>(rnd.data()), randLen);
    if (olm_account_generate_one_time_keys(m_account, static_cast<size_t>(count), rnd.data(), randLen) == olm_error()) {
        qWarning() << "[MatrixCrypto] Failed to generate OTKs";
        return;
    }

    size_t otkLen = olm_account_one_time_keys_length(m_account);
    QByteArray otkBuf(static_cast<int>(otkLen), '\0');
    if (olm_account_one_time_keys(m_account, otkBuf.data(), otkBuf.size()) == olm_error()) {
        return;
    }

    JsonDataAccess jda;
    QVariantMap rawOtks = jda.loadFromBuffer(otkBuf).toMap().value("curve25519").toMap();
    QVariantMap signedOtks;

    for (QVariantMap::const_iterator it = rawOtks.begin(); it != rawOtks.end(); ++it) {
        QString keyId = it.key();
        QString pubKey = it.value().toString();
        QVariantMap keyObj;
        keyObj["key"] = pubKey;
        QString sig = signCanonicalJson(keyObj);

        QVariantMap userSigs;
        userSigs["ed25519:" + m_deviceId] = sig;
        QVariantMap sigs;
        sigs[m_userId] = userSigs;
        keyObj["signatures"] = sigs;

        signedOtks["signed_curve25519:" + keyId] = keyObj;
    }

    if (signedOtks.isEmpty()) return;

    QVariantMap payload;
    payload["one_time_keys"] = signedOtks;
    qDebug() << "[MatrixCrypto] Uploading" << signedOtks.size() << "signed one-time keys...";
    ModernHttpReply *reply = m_http->post(matrixUrl("/_matrix/client/v3/keys/upload"),
                                          toCanonicalJson(payload), authHeaders(), 20);
    connect(reply, SIGNAL(finished()), this, SLOT(onOtkUploadFinished()));
}

void MatrixCrypto::onOtkUploadFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();
    qDebug() << "[MatrixCrypto] OTK /keys/upload HTTP" << status << "body:" << body.left(200);
    if (status >= 200 && status < 300 && m_account) {
        olm_account_mark_keys_as_published(m_account);
        saveOlmAccount();
    }
}

void MatrixCrypto::saveOlmSessionToDb(const QString &senderKey, OlmSession *sess)
{
    if (!sess || senderKey.isEmpty()) return;
    QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
    if (!db.isOpen()) return;

    size_t idLen = olm_session_id_length(sess);
    QByteArray idBuf(static_cast<int>(idLen), '\0');
    size_t idRes = olm_session_id(sess, idBuf.data(), idBuf.size());
    if (idRes == olm_error()) return;
    QString sessId = QString::fromLatin1(idBuf.constData(), static_cast<int>(idRes));

    size_t pLen = olm_pickle_session_length(sess);
    QByteArray pBuf(static_cast<int>(pLen), '\0');
    size_t pRes = olm_pickle_session(sess, OLM_PICKLE_KEY, std::strlen(OLM_PICKLE_KEY), pBuf.data(), pBuf.size());
    if (pRes == olm_error()) return;
    QString pickleStr = QString::fromLatin1(pBuf.constData(), static_cast<int>(pRes));

    QSqlQuery q(db);
    q.prepare("INSERT OR REPLACE INTO olm_sessions (session_id, sender_key, pickle, last_used) VALUES (?, ?, ?, ?)");
    q.addBindValue(sessId);
    q.addBindValue(senderKey);
    q.addBindValue(pickleStr);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
}

QStringList MatrixCrypto::loadOlmSessionPickles(const QString &senderKey)
{
    QStringList result;
    QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
    if (!db.isOpen()) return result;
    QSqlQuery q(db);
    q.prepare("SELECT pickle FROM olm_sessions WHERE sender_key = ? ORDER BY last_used DESC");
    q.addBindValue(senderKey);
    if (q.exec()) {
        while (q.next()) {
            result << q.value(0).toString();
        }
    }
    return result;
}

int MatrixCrypto::processToDeviceEvents(const QVariantList &events)
{
    if (!m_account || events.isEmpty()) return 0;
    int imported = 0;
    JsonDataAccess jda;
    bool accountModified = false;

    for (int i = 0; i < events.size(); ++i) {
        QVariantMap ev = events.at(i).toMap();
        if (ev.value("type").toString() != "m.room.encrypted") continue;
        QVariantMap content = ev.value("content").toMap();
        if (content.value("algorithm").toString() != "m.olm.v1.curve25519-aes-sha2") continue;

        QString senderKey = content.value("sender_key").toString();
        QVariantMap ctMap = content.value("ciphertext").toMap();
        if (!ctMap.contains(m_curve25519Key)) continue;

        QVariantMap myCt = ctMap.value(m_curve25519Key).toMap();
        int msgType = myCt.value("type", -1).toInt();
        QByteArray ctBody = myCt.value("body").toString().toLatin1();
        if ((msgType != 0 && msgType != 1) || ctBody.isEmpty()) continue;

        QByteArray skBytes = senderKey.toLatin1();
        QByteArray plain;
        bool decryptedOk = false;

        // 1. Try existing persisted Olm sessions for this senderKey (handles both msgType 1 and duplicate msgType 0)
        QStringList savedPickles = loadOlmSessionPickles(senderKey);
        for (int p = 0; p < savedPickles.size() && !decryptedOk; ++p) {
            void *sMem = std::malloc(olm_session_size());
            OlmSession *sess = olm_session(sMem);
            QByteArray pBytes = savedPickles.at(p).toLatin1();
            if (olm_unpickle_session(sess, OLM_PICKLE_KEY, std::strlen(OLM_PICKLE_KEY), pBytes.data(), pBytes.size()) != olm_error()) {
                bool canTry = true;
                if (msgType == 0) {
                    QByteArray ctMatch = ctBody;
                    canTry = (olm_matches_inbound_session_from(sess, skBytes.constData(), skBytes.size(),
                                                               ctMatch.data(), ctMatch.size()) == 1);
                }
                if (canTry) {
                    QByteArray ctForLen = ctBody;
                    size_t maxPlain = olm_decrypt_max_plaintext_length(sess, static_cast<size_t>(msgType),
                                                                       ctForLen.data(), ctForLen.size());
                    if (maxPlain != olm_error()) {
                        QByteArray ctForDec = ctBody;
                        QByteArray tmpPlain(static_cast<int>(maxPlain), '\0');
                        size_t decLen = olm_decrypt(sess, static_cast<size_t>(msgType),
                                                    ctForDec.data(), ctForDec.size(),
                                                    tmpPlain.data(), tmpPlain.size());
                        if (decLen != olm_error()) {
                            tmpPlain.truncate(static_cast<int>(decLen));
                            plain = tmpPlain;
                            decryptedOk = true;
                            saveOlmSessionToDb(senderKey, sess);
                        }
                    }
                }
            }
            olm_clear_session(sess);
            std::free(sess);
        }

        // 2. If not decrypted yet and this is a PreKey message (msgType == 0), create & persist a new inbound Olm session
        if (!decryptedOk && msgType == 0) {
            void *sMem = std::malloc(olm_session_size());
            OlmSession *sess = olm_session(sMem);
            QByteArray ctForCreate = ctBody;
            size_t cRes = olm_create_inbound_session_from(sess, m_account,
                                                          skBytes.constData(), skBytes.size(),
                                                          ctForCreate.data(), ctForCreate.size());
            if (cRes != olm_error()) {
                QByteArray ctForLen = ctBody;
                size_t maxPlain = olm_decrypt_max_plaintext_length(sess, 0, ctForLen.data(), ctForLen.size());
                if (maxPlain != olm_error()) {
                    QByteArray ctForDec = ctBody;
                    QByteArray tmpPlain(static_cast<int>(maxPlain), '\0');
                    size_t decLen = olm_decrypt(sess, 0, ctForDec.data(), ctForDec.size(),
                                                tmpPlain.data(), tmpPlain.size());
                    if (decLen != olm_error()) {
                        olm_remove_one_time_keys(m_account, sess);
                        accountModified = true;
                        saveOlmSessionToDb(senderKey, sess);
                        tmpPlain.truncate(static_cast<int>(decLen));
                        plain = tmpPlain;
                        decryptedOk = true;
                    }
                }
            }
            olm_clear_session(sess);
            std::free(sess);
        }

        if (!decryptedOk) {
            qWarning() << "[MatrixCrypto] to_device Olm decrypt failed for senderKey:" << senderKey.left(12)
                       << "msgType:" << msgType << "savedSessions:" << savedPickles.size();
            continue;
        }

        QVariantMap inner = jda.loadFromBuffer(plain).toMap();
        QString innerType = inner.value("type").toString();
        if (innerType == "m.room_key" || innerType == "m.forwarded_room_key") {
            QVariantMap rk = inner.value("content").toMap();
            QString rId = rk.value("room_id").toString();
            QString sId = rk.value("session_id").toString();
            QString sKey = rk.value("session_key").toString();
            if (!rId.isEmpty() && !sId.isEmpty() && !sKey.isEmpty()) {
                if (importMegolmSession(rId, sId, sKey, true)) {
                    imported++;
                }
            }
        }
    }

    if (accountModified) {
        saveOlmAccount();
    }
    if (imported > 0) {
        qDebug() << "[MatrixCrypto] Imported" << imported << "new Megolm room keys from to_device!";
    }
    return imported;
}

void MatrixCrypto::crossSignOwnDevice(const QByteArray &selfSigningSeed32)
{
    if (!m_account || m_userId.isEmpty() || m_deviceId.isEmpty() || selfSigningSeed32.size() != 32) return;

    void *sMem = std::malloc(olm_pk_signing_size());
    OlmPkSigning *signer = olm_pk_signing(sMem);
    QByteArray sskPubBuf(static_cast<int>(olm_pk_signing_public_key_length()), '\0');
    size_t res = olm_pk_signing_key_from_seed(signer,
                                              sskPubBuf.data(), sskPubBuf.size(),
                                              selfSigningSeed32.constData(), selfSigningSeed32.size());
    if (res == olm_error()) {
        olm_clear_pk_signing(signer);
        std::free(signer);
        qWarning() << "[MatrixCrypto] Failed to init self-signing key from seed";
        return;
    }
    QString sskPubKey = QString::fromLatin1(sskPubBuf.constData(), sskPubBuf.size());

    QVariantMap deviceKeys;
    deviceKeys["user_id"] = m_userId;
    deviceKeys["device_id"] = m_deviceId;
    QStringList algos;
    algos << "m.olm.v1.curve25519-aes-sha2" << "m.megolm.v1.aes-sha2";
    deviceKeys["algorithms"] = algos;
    QVariantMap keysMap;
    keysMap["curve25519:" + m_deviceId] = m_curve25519Key;
    keysMap["ed25519:" + m_deviceId] = m_ed25519Key;
    deviceKeys["keys"] = keysMap;

    QByteArray canon = toCanonicalJson(deviceKeys);
    QByteArray sigBuf(static_cast<int>(olm_pk_signature_length()), '\0');
    size_t sigLen = olm_pk_sign(signer,
                                reinterpret_cast<const uint8_t*>(canon.constData()), canon.size(),
                                reinterpret_cast<uint8_t*>(sigBuf.data()), sigBuf.size());
    olm_clear_pk_signing(signer);
    std::free(signer);

    if (sigLen == olm_error()) {
        qWarning() << "[MatrixCrypto] olm_pk_sign failed";
        return;
    }
    QString crossSig = QString::fromLatin1(sigBuf.constData(), static_cast<int>(sigLen));

    QVariantMap userSigs;
    userSigs["ed25519:" + sskPubKey] = crossSig;
    QVariantMap sigs;
    sigs[m_userId] = userSigs;
    deviceKeys["signatures"] = sigs;

    QVariantMap devMap;
    devMap[m_deviceId] = deviceKeys;
    QVariantMap payload;
    payload[m_userId] = devMap;

    qDebug() << "[MatrixCrypto] Uploading self-signing cross-signature for device" << m_deviceId << "ssk:" << sskPubKey.left(12);
    ModernHttpReply *reply = m_http->post(matrixUrl("/_matrix/client/v3/keys/signatures/upload"),
                                          toCanonicalJson(payload), authHeaders(), 20);
    connect(reply, SIGNAL(finished()), this, SLOT(onSignaturesUploadFinished()));
}

void MatrixCrypto::onSignaturesUploadFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();
    qDebug() << "[MatrixCrypto] /keys/signatures/upload HTTP" << status << "body:" << body.left(300);
}

void MatrixCrypto::onSelfSigningSecretFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();
    qDebug() << "[MatrixCrypto] m.cross_signing.self_signing HTTP" << status;
    if (status < 200 || status >= 300) return;

    JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(body).toMap();
    QVariantMap encMap = root.value("encrypted").toMap();
    QVariantMap entry = encMap.value(m_defaultKeyId).toMap();
    if (entry.isEmpty() && !encMap.isEmpty()) entry = encMap.begin().value().toMap();

    QByteArray plainB64;
    if (!decryptSsssSecret(m_ssssMasterKey, "m.cross_signing.self_signing",
                           entry.value("iv").toString(),
                           entry.value("ciphertext").toString(),
                           entry.value("mac").toString(),
                           plainB64)) {
        qWarning() << "[MatrixCrypto] Failed to decrypt m.cross_signing.self_signing";
        return;
    }

    QByteArray seed = base64DecodeFlexible(QString::fromLatin1(plainB64));
    if (seed.size() == 32) {
        QSettings settings;
        settings.setValue("selfSigningSeedB64", QString::fromLatin1(seed.toBase64()));
        settings.sync();
        crossSignOwnDevice(seed);
    }
}

QMap<QString, QString> MatrixCrypto::authHeaders() const
{
    QMap<QString, QString> h;
    h["Authorization"] = "Bearer " + m_accessToken;
    h["Accept"] = "application/json";
    h["Content-Type"] = "application/json";
    return h;
}

QUrl MatrixCrypto::matrixUrl(const QString &path) const
{
    QString base = m_homeserver.isEmpty() ? QString("https://matrix.beeper.com") : m_homeserver;
    while (base.endsWith('/')) base.chop(1);
    return QUrl::fromEncoded((base + path).toUtf8());
}

QByteArray MatrixCrypto::base64DecodeFlexible(const QString &b64)
{
    QString s = b64.trimmed();
    s.replace('-', '+');
    s.replace('_', '/');
    while (s.length() % 4 != 0) s.append('=');
    return QByteArray::fromBase64(s.toLatin1());
}

bool MatrixCrypto::decodeBase58RecoveryKey(const QString &input, QByteArray &outKey32)
{
    static const char *ALPHABET = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    QString clean;
    for (int i = 0; i < input.length(); ++i) {
        QChar c = input.at(i);
        if (!c.isSpace() && c != '-') clean.append(c);
    }
    if (clean.isEmpty()) return false;

    std::vector<unsigned char> bytes(64, 0);
    for (int i = 0; i < clean.length(); ++i) {
        const char *p = std::strchr(ALPHABET, clean.at(i).toLatin1());
        if (!p) return false;
        int carry = static_cast<int>(p - ALPHABET);
        for (int j = static_cast<int>(bytes.size()) - 1; j >= 0; --j) {
            carry += 58 * bytes[j];
            bytes[j] = static_cast<unsigned char>(carry & 0xFF);
            carry >>= 8;
        }
        if (carry != 0) return false;
    }

    int leadingZeros = 0;
    while (leadingZeros < clean.length() && clean.at(leadingZeros) == '1') leadingZeros++;

    size_t firstNonZero = 0;
    while (firstNonZero < bytes.size() && bytes[firstNonZero] == 0) firstNonZero++;

    QByteArray decoded;
    for (int i = 0; i < leadingZeros; ++i) decoded.append('\0');
    for (size_t i = firstNonZero; i < bytes.size(); ++i) decoded.append(static_cast<char>(bytes[i]));

    if (decoded.size() != 35) return false;
    if (static_cast<unsigned char>(decoded[0]) != 0x8B || static_cast<unsigned char>(decoded[1]) != 0x01) {
        return false;
    }
    unsigned char parity = 0;
    for (int i = 0; i < 34; ++i) {
        parity ^= static_cast<unsigned char>(decoded[i]);
    }
    if (parity != static_cast<unsigned char>(decoded[34])) {
        qWarning() << "[MatrixCrypto] Base58 parity mismatch";
        return false;
    }

    outKey32 = decoded.mid(2, 32);
    return true;
}

bool MatrixCrypto::derivePbkdf2Key(const QString &passphrase, const QByteArray &salt, int iterations, int bits, QByteArray &outKey)
{
    int keyLen = bits / 8;
    if (keyLen <= 0) keyLen = 32;
    outKey.resize(keyLen);

    mbedtls_md_context_t mdCtx;
    mbedtls_md_init(&mdCtx);
    const mbedtls_md_info_t *mdInfo = mbedtls_md_info_from_type(MBEDTLS_MD_SHA512);
    if (!mdInfo || mbedtls_md_setup(&mdCtx, mdInfo, 1) != 0) {
        mbedtls_md_free(&mdCtx);
        return false;
    }

    QByteArray passBytes = passphrase.toUtf8();
    int ret = mbedtls_pkcs5_pbkdf2_hmac(&mdCtx,
                                        reinterpret_cast<const unsigned char*>(passBytes.constData()),
                                        passBytes.size(),
                                        reinterpret_cast<const unsigned char*>(salt.constData()),
                                        salt.size(),
                                        iterations,
                                        keyLen,
                                        reinterpret_cast<unsigned char*>(outKey.data()));
    mbedtls_md_free(&mdCtx);
    return (ret == 0);
}

bool MatrixCrypto::hkdfSha256(const QByteArray &ikm, const QByteArray &salt, const QByteArray &info, int outLen, QByteArray &out)
{
    const mbedtls_md_info_t *mdInfo = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!mdInfo) return false;

    unsigned char prk[32];
    if (mbedtls_md_hmac(mdInfo,
                        reinterpret_cast<const unsigned char*>(salt.constData()), salt.size(),
                        reinterpret_cast<const unsigned char*>(ikm.constData()), ikm.size(),
                        prk) != 0) {
        return false;
    }

    out.clear();
    QByteArray prevT;
    unsigned char counter = 1;
    while (out.size() < outLen) {
        QByteArray data;
        data.append(prevT);
        data.append(info);
        data.append(static_cast<char>(counter));

        unsigned char t[32];
        if (mbedtls_md_hmac(mdInfo, prk, 32,
                            reinterpret_cast<const unsigned char*>(data.constData()), data.size(),
                            t) != 0) {
            return false;
        }
        prevT = QByteArray(reinterpret_cast<const char*>(t), 32);
        out.append(prevT);
        counter++;
    }
    out.truncate(outLen);
    return true;
}

bool MatrixCrypto::decryptSsssSecret(const QByteArray &masterKey32, const QString &secretName,
                                     const QString &ivB64, const QString &ciphertextB64, const QString &macB64,
                                     QByteArray &outPlaintext)
{
    QByteArray salt(32, '\0');
    QByteArray derived;
    if (!hkdfSha256(masterKey32, salt, secretName.toUtf8(), 64, derived)) {
        return false;
    }
    QByteArray aesKey = derived.left(32);
    QByteArray macKey = derived.mid(32, 32);

    QByteArray iv = base64DecodeFlexible(ivB64);
    QByteArray ciphertext = base64DecodeFlexible(ciphertextB64);
    QByteArray expectedMac = base64DecodeFlexible(macB64);

    if (iv.size() != 16 || ciphertext.isEmpty() || expectedMac.size() != 32) {
        return false;
    }

    const mbedtls_md_info_t *mdInfo = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    unsigned char calcMac[32];
    if (mbedtls_md_hmac(mdInfo,
                        reinterpret_cast<const unsigned char*>(macKey.constData()), 32,
                        reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size(),
                        calcMac) != 0) {
        return false;
    }
    if (std::memcmp(calcMac, expectedMac.constData(), 32) != 0) {
        return false;
    }

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    if (mbedtls_aes_setkey_enc(&aes, reinterpret_cast<const unsigned char*>(aesKey.constData()), 256) != 0) {
        mbedtls_aes_free(&aes);
        return false;
    }

    unsigned char nonceCounter[16];
    std::memcpy(nonceCounter, iv.constData(), 16);
    unsigned char streamBlock[16];
    std::memset(streamBlock, 0, sizeof(streamBlock));
    size_t ncOff = 0;

    outPlaintext.resize(ciphertext.size());
    int ret = mbedtls_aes_crypt_ctr(&aes,
                                    ciphertext.size(),
                                    &ncOff,
                                    nonceCounter,
                                    streamBlock,
                                    reinterpret_cast<const unsigned char*>(ciphertext.constData()),
                                    reinterpret_cast<unsigned char*>(outPlaintext.data()));
    mbedtls_aes_free(&aes);
    return (ret == 0);
}

void MatrixCrypto::initKeyDb()
{
    QString dbPath = QDir::homePath() + "/megolm_keys.db";
    QSqlDatabase db;
    if (QSqlDatabase::contains("megolm_db_conn")) {
        db = QSqlDatabase::database("megolm_db_conn");
    } else {
        db = QSqlDatabase::addDatabase("QSQLITE", "megolm_db_conn");
        db.setDatabaseName(dbPath);
    }
    if (!db.isOpen() && !db.open()) {
        qWarning() << "[MatrixCrypto] Failed to open megolm_keys.db:" << db.lastError().text();
        return;
    }
    QSqlQuery q(db);
    q.exec("CREATE TABLE IF NOT EXISTS megolm_keys ("
           "room_id TEXT NOT NULL, "
           "session_id TEXT NOT NULL, "
           "session_key TEXT NOT NULL, "
           "PRIMARY KEY (room_id, session_id))");
    q.exec("CREATE TABLE IF NOT EXISTS olm_sessions ("
           "session_id TEXT PRIMARY KEY, "
           "sender_key TEXT NOT NULL, "
           "pickle TEXT NOT NULL, "
           "last_used INTEGER NOT NULL)");
}

void MatrixCrypto::saveSessionKeyToDb(const QString &roomId, const QString &sessionId, const QString &sessionKey)
{
    QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    q.prepare("INSERT OR REPLACE INTO megolm_keys (room_id, session_id, session_key) VALUES (?, ?, ?)");
    q.addBindValue(roomId);
    q.addBindValue(sessionId);
    q.addBindValue(sessionKey);
    q.exec();
}

void MatrixCrypto::loadCachedKeysFromDb()
{
    QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    if (!q.exec("SELECT room_id, session_id, session_key FROM megolm_keys")) return;
    int loaded = 0;
    while (q.next()) {
        if (importMegolmSession(q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), false)) {
            loaded++;
        }
    }
    if (loaded > 0) {
        m_unlocked = true;
        qDebug() << "[MatrixCrypto] Loaded" << loaded << "cached Megolm sessions from DB.";
    }
}

bool MatrixCrypto::importMegolmSession(const QString &roomId, const QString &sessionId, const QString &sessionKey, bool persistToDb)
{
    QString mapKey = roomId + "|" + sessionId;
    if (m_sessions.contains(mapKey)) return true;

    size_t sz = olm_inbound_group_session_size();
    void *mem = std::malloc(sz);
    if (!mem) return false;
    OlmInboundGroupSession *sess = olm_inbound_group_session(mem);

    QByteArray keyBytes = sessionKey.toLatin1();
    size_t res = olm_import_inbound_group_session(sess,
                                                  reinterpret_cast<const uint8_t*>(keyBytes.constData()),
                                                  keyBytes.size());
    if (res == olm_error()) {
        res = olm_init_inbound_group_session(sess,
                                             reinterpret_cast<const uint8_t*>(keyBytes.constData()),
                                             keyBytes.size());
    }
    if (res == olm_error()) {
        olm_clear_inbound_group_session(sess);
        std::free(sess);
        return false;
    }

    m_sessions[mapKey] = sess;
    if (persistToDb) {
        saveSessionKeyToDb(roomId, sessionId, sessionKey);
    }
    return true;
}

QVariantMap MatrixCrypto::decryptMegolmEvent(const QString &roomId, const QVariantMap &encryptedContent)
{
    QString sessionId = encryptedContent.value("session_id").toString();
    QString ciphertext = encryptedContent.value("ciphertext").toString();
    if (sessionId.isEmpty() || ciphertext.isEmpty()) return QVariantMap();

    QString mapKey = roomId + "|" + sessionId;
    OlmInboundGroupSession *sess = m_sessions.value(mapKey, 0);
    if (!sess) {
        // Cross-process cache miss: check megolm_keys.db in case the other process (UI vs Service) imported this key
        QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
        if (db.isOpen()) {
            QSqlQuery q(db);
            q.prepare("SELECT session_key FROM megolm_keys WHERE room_id = ? AND session_id = ?");
            q.addBindValue(roomId);
            q.addBindValue(sessionId);
            if (q.exec() && q.next()) {
                if (importMegolmSession(roomId, sessionId, q.value(0).toString(), false)) {
                    sess = m_sessions.value(mapKey, 0);
                }
            }
        }
    }
    if (!sess) return QVariantMap();

    QByteArray ctCopy = ciphertext.toLatin1();
    size_t maxPlain = olm_group_decrypt_max_plaintext_length(sess,
                                                             reinterpret_cast<uint8_t*>(ctCopy.data()),
                                                             ctCopy.size());
    if (maxPlain == olm_error()) return QVariantMap();

    QByteArray ctWork = ciphertext.toLatin1();
    QByteArray plain(static_cast<int>(maxPlain), '\0');
    uint32_t msgIndex = 0;

    size_t plainLen = olm_group_decrypt(sess,
                                        reinterpret_cast<uint8_t*>(ctWork.data()),
                                        ctWork.size(),
                                        reinterpret_cast<uint8_t*>(plain.data()),
                                        plain.size(),
                                        &msgIndex);
    if (plainLen == olm_error()) {
        return QVariantMap();
    }
    plain.truncate(static_cast<int>(plainLen));

    JsonDataAccess jda;
    QVariant v = jda.loadFromBuffer(plain);
    if (jda.hasError()) return QVariantMap();
    return v.toMap();
}

QByteArray MatrixCrypto::decryptEncryptedFile(const QByteArray &ciphertext, const QString &keyB64Url, const QString &ivB64)
{
    if (ciphertext.isEmpty() || keyB64Url.isEmpty() || ivB64.isEmpty()) return ciphertext;

    QByteArray key = base64DecodeFlexible(keyB64Url);
    QByteArray iv = base64DecodeFlexible(ivB64);
    if (key.size() != 32 || iv.size() != 16) {
        qWarning() << "[MatrixCrypto] decryptEncryptedFile invalid key/iv len:" << key.size() << iv.size();
        return ciphertext;
    }

    unsigned char nonceCounter[16];
    unsigned char streamBlock[16];
    std::memcpy(nonceCounter, iv.constData(), 16);
    std::memset(streamBlock, 0, 16);
    size_t ncOff = 0;

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    if (mbedtls_aes_setkey_enc(&aes, reinterpret_cast<const unsigned char*>(key.constData()), 256) != 0) {
        mbedtls_aes_free(&aes);
        return ciphertext;
    }

    QByteArray plain(ciphertext.size(), '\0');
    int res = mbedtls_aes_crypt_ctr(&aes,
                                    static_cast<size_t>(ciphertext.size()),
                                    &ncOff,
                                    nonceCounter,
                                    streamBlock,
                                    reinterpret_cast<const unsigned char*>(ciphertext.constData()),
                                    reinterpret_cast<unsigned char*>(plain.data()));
    mbedtls_aes_free(&aes);
    if (res != 0) {
        qWarning() << "[MatrixCrypto] AES-256-CTR media decrypt failed:" << res;
        return ciphertext;
    }
    return plain;
}

QByteArray MatrixCrypto::encryptEncryptedFile(const QByteArray &plaintext, QVariantMap &outFileObj)
{
    outFileObj.clear();
    if (plaintext.isEmpty()) return QByteArray();

    // Generate 32-byte AES-256 key and 8-byte random IV prefix (+ 8 zero counter bytes per Matrix spec)
    unsigned char keyBytes[32];
    unsigned char ivBytes[16];
    std::memset(ivBytes, 0, sizeof(ivBytes));

    QFile urandom("/dev/urandom");
    if (urandom.open(QIODevice::ReadOnly)) {
        urandom.read(reinterpret_cast<char*>(keyBytes), 32);
        urandom.read(reinterpret_cast<char*>(ivBytes), 8);
        urandom.close();
    } else {
        for (int i = 0; i < 32; ++i) keyBytes[i] = static_cast<unsigned char>(qrand() & 0xFF);
        for (int i = 0; i < 8; ++i) ivBytes[i] = static_cast<unsigned char>(qrand() & 0xFF);
    }

    unsigned char nonceCounter[16];
    unsigned char streamBlock[16];
    std::memcpy(nonceCounter, ivBytes, 16);
    std::memset(streamBlock, 0, 16);
    size_t ncOff = 0;

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    if (mbedtls_aes_setkey_enc(&aes, keyBytes, 256) != 0) {
        mbedtls_aes_free(&aes);
        return QByteArray();
    }

    QByteArray ciphertext(plaintext.size(), '\0');
    int res = mbedtls_aes_crypt_ctr(&aes,
                                    static_cast<size_t>(plaintext.size()),
                                    &ncOff,
                                    nonceCounter,
                                    streamBlock,
                                    reinterpret_cast<const unsigned char*>(plaintext.constData()),
                                    reinterpret_cast<unsigned char*>(ciphertext.data()));
    mbedtls_aes_free(&aes);
    if (res != 0) {
        qWarning() << "[MatrixCrypto] AES-256-CTR media encrypt failed:" << res;
        return QByteArray();
    }

    // SHA-256 of ciphertext
    unsigned char hash[32];
    const mbedtls_md_info_t *sha256Info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!sha256Info || mbedtls_md(sha256Info,
                                  reinterpret_cast<const unsigned char*>(ciphertext.constData()),
                                  static_cast<size_t>(ciphertext.size()),
                                  hash) != 0) {
        qWarning() << "[MatrixCrypto] SHA-256 media hash failed";
        return QByteArray();
    }

    // Encode JWK key (base64url unpadded), IV (base64 unpadded), SHA-256 (base64 unpadded)
    QByteArray keyB64Url = QByteArray(reinterpret_cast<const char*>(keyBytes), 32).toBase64();
    keyB64Url.replace('+', '-');
    keyB64Url.replace('/', '_');
    while (keyB64Url.endsWith('=')) keyB64Url.chop(1);

    QByteArray ivB64 = QByteArray(reinterpret_cast<const char*>(ivBytes), 16).toBase64();
    while (ivB64.endsWith('=')) ivB64.chop(1);

    QByteArray hashB64 = QByteArray(reinterpret_cast<const char*>(hash), 32).toBase64();
    while (hashB64.endsWith('=')) hashB64.chop(1);

    QVariantList keyOps;
    keyOps << QString("encrypt") << QString("decrypt");

    QVariantMap jwk;
    jwk["kty"] = "oct";
    jwk["key_ops"] = keyOps;
    jwk["alg"] = "A256CTR";
    jwk["k"] = QString::fromLatin1(keyB64Url);
    jwk["ext"] = true;

    QVariantMap hashes;
    hashes["sha256"] = QString::fromLatin1(hashB64);

    outFileObj["v"] = "v2";
    outFileObj["key"] = jwk;
    outFileObj["iv"] = QString::fromLatin1(ivB64);
    outFileObj["hashes"] = hashes;

    return ciphertext;
}

static QByteArray hkdfExpandSha384(const QByteArray &prk, const QByteArray &info, int outLen)
{
    const mbedtls_md_info_t *mdInfo = mbedtls_md_info_from_type(MBEDTLS_MD_SHA384);
    if (!mdInfo || outLen <= 0) return QByteArray();

    QByteArray okm;
    QByteArray prev;
    unsigned char counter = 1;
    while (okm.size() < outLen) {
        QByteArray input = prev + info;
        input.append(static_cast<char>(counter));
        unsigned char digest[48];
        if (mbedtls_md_hmac(mdInfo,
                            reinterpret_cast<const unsigned char*>(prk.constData()), prk.size(),
                            reinterpret_cast<const unsigned char*>(input.constData()), input.size(),
                            digest) != 0) {
            return QByteArray();
        }
        prev = QByteArray(reinterpret_cast<const char*>(digest), 48);
        okm.append(prev);
        counter++;
    }
    return okm.left(outLen);
}

static QByteArray be64(quint64 v)
{
    QByteArray b(8, '\0');
    for (int i = 7; i >= 0; --i) {
        b[i] = static_cast<char>(v & 0xFF);
        v >>= 8;
    }
    return b;
}

QByteArray MatrixCrypto::decryptFloeFile(const QByteArray &ciphertext, const QString &floeKeyB64, const QString &floeHeaderB64)
{
    if (ciphertext.isEmpty() || floeKeyB64.isEmpty() || floeHeaderB64.isEmpty()) return ciphertext;

    QByteArray key = base64DecodeFlexible(floeKeyB64);
    QByteArray header = base64DecodeFlexible(floeHeaderB64);
    if (key.size() != 32 || header.size() < 42) {
        qWarning() << "[MatrixCrypto] FLOE invalid key/header len:" << key.size() << header.size();
        return ciphertext;
    }

    QByteArray params = header.left(10);
    const unsigned char *p = reinterpret_cast<const unsigned char*>(params.constData());
    quint32 encSegLen = (quint32(p[2]) << 24) | (quint32(p[3]) << 16) | (quint32(p[4]) << 8) | quint32(p[5]);
    quint32 floeIvLen = (quint32(p[6]) << 24) | (quint32(p[7]) << 16) | (quint32(p[8]) << 8) | quint32(p[9]);
    if (header.size() != static_cast<int>(10 + floeIvLen + 32) || encSegLen <= 32) {
        qWarning() << "[MatrixCrypto] FLOE header/segLen mismatch:" << header.size() << floeIvLen << encSegLen;
        return ciphertext;
    }

    QByteArray iv = header.mid(10, static_cast<int>(floeIvLen));
    QByteArray headerTag = header.mid(10 + static_cast<int>(floeIvLen), 32);

    QByteArray expectedTag = hkdfExpandSha384(key, params + iv + QByteArray("HEADER_TAG:"), 32);
    if (expectedTag != headerTag) {
        qWarning() << "[MatrixCrypto] FLOE header tag mismatch!";
        return ciphertext;
    }

    QByteArray messageKey = hkdfExpandSha384(key, params + iv + QByteArray("MESSAGE_KEY:"), 48);
    if (messageKey.size() != 48) return ciphertext;

    QByteArray output;
    output.reserve(ciphertext.size());

    const unsigned char *ctData = reinterpret_cast<const unsigned char*>(ciphertext.constData());
    int totalLen = ciphertext.size();
    int offset = 0;
    quint64 segPos = 0;
    quint64 cachedMaskedPos = ~0ULL;
    QByteArray cachedAeadKey;

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);

    while (offset + 4 <= totalLen) {
        quint32 segHdr = (quint32(ctData[offset]) << 24) |
                         (quint32(ctData[offset + 1]) << 16) |
                         (quint32(ctData[offset + 2]) << 8) |
                         quint32(ctData[offset + 3]);
        bool isFinal = (segHdr != 0xFFFFFFFFU);
        quint32 segLen = isFinal ? segHdr : encSegLen;
        if (segLen < 32 || offset + static_cast<int>(segLen) > totalLen) {
            qWarning() << "[MatrixCrypto] FLOE invalid segment at offset" << offset << "segLen" << segLen << "total" << totalLen;
            mbedtls_gcm_free(&gcm);
            return ciphertext;
        }

        quint64 maskedPos = segPos & ~((1ULL << 20) - 1ULL);
        if (maskedPos != cachedMaskedPos) {
            cachedAeadKey = hkdfExpandSha384(messageKey, params + iv + QByteArray("DEK:") + be64(maskedPos), 32);
            cachedMaskedPos = maskedPos;
            if (mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES,
                                   reinterpret_cast<const unsigned char*>(cachedAeadKey.constData()), 256) != 0) {
                mbedtls_gcm_free(&gcm);
                return ciphertext;
            }
        }

        const unsigned char *aeadIv = ctData + offset + 4;
        int aeadCtLen = static_cast<int>(segLen) - 4 - 12 - 16;
        const unsigned char *aeadCt = ctData + offset + 16;
        const unsigned char *aeadTag = ctData + offset + 16 + aeadCtLen;

        QByteArray aeadAad = be64(segPos);
        aeadAad.append(isFinal ? '\x01' : '\x00');

        QByteArray plainSeg(aeadCtLen, '\0');
        int res = mbedtls_gcm_auth_decrypt(&gcm,
                                           static_cast<size_t>(aeadCtLen),
                                           aeadIv, 12,
                                           reinterpret_cast<const unsigned char*>(aeadAad.constData()), 9,
                                           aeadTag, 16,
                                           aeadCt,
                                           reinterpret_cast<unsigned char*>(plainSeg.data()));
        if (res != 0) {
            qWarning() << "[MatrixCrypto] FLOE GCM decrypt failed at segment" << segPos << "err:" << res;
            mbedtls_gcm_free(&gcm);
            return ciphertext;
        }

        output.append(plainSeg);
        offset += static_cast<int>(segLen);
        segPos++;
        if (isFinal) break;
    }

    mbedtls_gcm_free(&gcm);
    qDebug() << "[MatrixCrypto] FLOE decrypted" << segPos << "segments ->" << output.size() << "bytes";
    return output;
}

// =========================================================================
// OUTGOING MEGOLM ENCRYPTION + TO-DEVICE KEY SHARING
// =========================================================================

void MatrixCrypto::encryptRoomEventAsync(const QString &pendingId, const QString &roomId,
                                         const QString &innerType, const QVariantMap &innerContent)
{
    if (!m_account || m_accessToken.isEmpty() || m_userId.isEmpty() || m_deviceId.isEmpty()) {
        emit encryptEventFailed(pendingId, "MatrixCrypto not initialized.");
        return;
    }

    ensureDeviceKeysUploaded();

    // If we already have an outbound session shared for this room, encrypt immediately!
    if (m_outboundSessions.contains(roomId)) {
        finishEncryptWithOutbound(pendingId, roomId, innerType, innerContent);
        return;
    }

    // Create a new outbound Megolm session for this room
    void *mem = std::malloc(olm_outbound_group_session_size());
    OlmOutboundGroupSession *outSess = olm_outbound_group_session(mem);
    size_t randLen = olm_init_outbound_group_session_random_length(outSess);
    QByteArray rnd(static_cast<int>(randLen), '\0');
    fillRandomBytes(reinterpret_cast<unsigned char*>(rnd.data()), randLen);

    if (olm_init_outbound_group_session(outSess, reinterpret_cast<uint8_t*>(rnd.data()), randLen) == olm_error()) {
        olm_clear_outbound_group_session(outSess);
        std::free(outSess);
        emit encryptEventFailed(pendingId, "Failed to init outbound Megolm session.");
        return;
    }

    size_t idLen = olm_outbound_group_session_id_length(outSess);
    QByteArray idBuf(static_cast<int>(idLen), '\0');
    olm_outbound_group_session_id(outSess, reinterpret_cast<uint8_t*>(idBuf.data()), idBuf.size());
    QString sessionId = QString::fromLatin1(idBuf);

    size_t keyLen = olm_outbound_group_session_key_length(outSess);
    QByteArray keyBuf(static_cast<int>(keyLen), '\0');
    olm_outbound_group_session_key(outSess, reinterpret_cast<uint8_t*>(keyBuf.data()), keyBuf.size());
    QString sessionKey = QString::fromLatin1(keyBuf);

    m_outboundSessions[roomId] = outSess;
    // Also import into inbound sessions so we can decrypt our own message
    importMegolmSession(roomId, sessionId, sessionKey, true);

    PendingEncryptJob job;
    job.pendingId = pendingId;
    job.roomId = roomId;
    job.innerType = innerType;
    job.innerContent = innerContent;
    job.sessionId = sessionId;
    job.sessionKey = sessionKey;

    QString jobId = QUuid::createUuid().toString().remove('{').remove('}');
    m_pendingJobs[jobId] = job;

    // Step 1: Fetch joined members of the room
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(roomId));
    QUrl url = matrixUrl("/_matrix/client/v3/rooms/" + encRoom + "/joined_members");
    qDebug() << "[MatrixCrypto] E2EE Step 1: GET joined_members for" << roomId;
    ModernHttpReply *reply = m_http->get(url, authHeaders(), 20);
    reply->setProperty("jobId", jobId);
    connect(reply, SIGNAL(finished()), this, SLOT(onJoinedMembersFetched()));
}

void MatrixCrypto::onJoinedMembersFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString jobId = reply->property("jobId").toString();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();

    if (!m_pendingJobs.contains(jobId)) return;
    PendingEncryptJob &job = m_pendingJobs[jobId];

    QStringList members;
    if (status >= 200 && status < 300) {
        JsonDataAccess jda;
        QVariantMap joined = jda.loadFromBuffer(body).toMap().value("joined").toMap();
        for (QVariantMap::const_iterator it = joined.begin(); it != joined.end(); ++it) {
            members << it.key();
        }
    }
    if (!members.contains(m_userId)) members << m_userId;
    job.memberIds = members;

    // Step 2: Query device keys for all joined members
    QVariantMap deviceKeysReq;
    foreach (const QString &uid, members) {
        deviceKeysReq[uid] = QVariantList();
    }
    QVariantMap payload;
    payload["device_keys"] = deviceKeysReq;

    qDebug() << "[MatrixCrypto] E2EE Step 2: POST /keys/query for" << members.size() << "members";
    ModernHttpReply *qReply = m_http->post(matrixUrl("/_matrix/client/v3/keys/query"), toCanonicalJson(payload), authHeaders(), 20);
    qReply->setProperty("jobId", jobId);
    connect(qReply, SIGNAL(finished()), this, SLOT(onDeviceKeysQueried()));
}

void MatrixCrypto::onDeviceKeysQueried()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString jobId = reply->property("jobId").toString();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();

    if (!m_pendingJobs.contains(jobId)) return;
    PendingEncryptJob &job = m_pendingJobs[jobId];

    if (status < 200 || status >= 300) {
        qWarning() << "[MatrixCrypto] /keys/query failed HTTP" << status;
        finishEncryptWithOutbound(job.pendingId, job.roomId, job.innerType, job.innerContent);
        m_pendingJobs.remove(jobId);
        return;
    }

    JsonDataAccess jda;
    QVariantMap devKeysRoot = jda.loadFromBuffer(body).toMap().value("device_keys").toMap();
    QVariantMap claimReq;
    QVariantMap targetDevices;

    for (QVariantMap::const_iterator uit = devKeysRoot.begin(); uit != devKeysRoot.end(); ++uit) {
        QString uid = uit.key();
        QVariantMap devs = uit.value().toMap();
        QVariantMap userClaim;
        QVariantMap userTargets;

        for (QVariantMap::const_iterator dit = devs.begin(); dit != devs.end(); ++dit) {
            QString devId = dit.key();
            if (uid == m_userId && devId == m_deviceId) continue; // skip self device

            QVariantMap devObj = dit.value().toMap();
            QVariantMap keys = devObj.value("keys").toMap();
            QString c25519 = keys.value("curve25519:" + devId).toString();
            QString ed25519 = keys.value("ed25519:" + devId).toString();
            if (c25519.isEmpty() || ed25519.isEmpty()) continue;

            userClaim[devId] = "signed_curve25519";
            QVariantMap info;
            info["curve25519"] = c25519;
            info["ed25519"] = ed25519;
            userTargets[devId] = info;
        }
        if (!userClaim.isEmpty()) {
            claimReq[uid] = userClaim;
            targetDevices[uid] = userTargets;
        }
    }

    job.targetDevices = targetDevices;
    if (claimReq.isEmpty()) {
        qDebug() << "[MatrixCrypto] No remote devices to claim OTKs for; encrypting directly.";
        finishEncryptWithOutbound(job.pendingId, job.roomId, job.innerType, job.innerContent);
        m_pendingJobs.remove(jobId);
        return;
    }

    // Step 3: Claim one-time keys
    QVariantMap payload;
    payload["one_time_keys"] = claimReq;
    qDebug() << "[MatrixCrypto] E2EE Step 3: POST /keys/claim for" << claimReq.size() << "users";
    ModernHttpReply *cReply = m_http->post(matrixUrl("/_matrix/client/v3/keys/claim"), toCanonicalJson(payload), authHeaders(), 20);
    cReply->setProperty("jobId", jobId);
    connect(cReply, SIGNAL(finished()), this, SLOT(onOneTimeKeysClaimed()));
}

void MatrixCrypto::onOneTimeKeysClaimed()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString jobId = reply->property("jobId").toString();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    reply->deleteLater();

    if (!m_pendingJobs.contains(jobId)) return;
    PendingEncryptJob job = m_pendingJobs.value(jobId);

    if (status < 200 || status >= 300) {
        qWarning() << "[MatrixCrypto] /keys/claim failed HTTP" << status;
        finishEncryptWithOutbound(job.pendingId, job.roomId, job.innerType, job.innerContent);
        m_pendingJobs.remove(jobId);
        return;
    }

    JsonDataAccess jda;
    QVariantMap otksRoot = jda.loadFromBuffer(body).toMap().value("one_time_keys").toMap();
    QVariantMap messagesMap; // userId -> (deviceId -> encrypted m.room_key)

    int sharedCount = 0;
    for (QVariantMap::const_iterator uit = otksRoot.begin(); uit != otksRoot.end(); ++uit) {
        QString uid = uit.key();
        QVariantMap devOtks = uit.value().toMap();
        QVariantMap userTargetDevs = job.targetDevices.value(uid).toMap();
        QVariantMap userMessages;

        for (QVariantMap::const_iterator dit = devOtks.begin(); dit != devOtks.end(); ++dit) {
            QString devId = dit.key();
            QVariantMap devInfo = userTargetDevs.value(devId).toMap();
            QString theirIdentityKey = devInfo.value("curve25519").toString();
            QString theirEd25519 = devInfo.value("ed25519").toString();
            if (theirIdentityKey.isEmpty() || theirEd25519.isEmpty()) continue;

            // Extract first signed_curve25519 OTK
            QVariantMap keyEntries = dit.value().toMap();
            QString theirOtk;
            for (QVariantMap::const_iterator kit = keyEntries.begin(); kit != keyEntries.end(); ++kit) {
                theirOtk = kit.value().toMap().value("key").toString();
                if (!theirOtk.isEmpty()) break;
            }
            if (theirOtk.isEmpty()) continue;

            // Create outbound Olm 1:1 session
            void *sMem = std::malloc(olm_session_size());
            OlmSession *olmSess = olm_session(sMem);
            size_t rLen = olm_create_outbound_session_random_length(olmSess);
            QByteArray rnd(static_cast<int>(rLen), '\0');
            fillRandomBytes(reinterpret_cast<unsigned char*>(rnd.data()), rLen);

            QByteArray idKeyBytes = theirIdentityKey.toLatin1();
            QByteArray otkBytes = theirOtk.toLatin1();
            size_t sRes = olm_create_outbound_session(olmSess, m_account,
                                                      idKeyBytes.constData(), idKeyBytes.size(),
                                                      otkBytes.constData(), otkBytes.size(),
                                                      rnd.data(), rLen);
            if (sRes == olm_error()) {
                olm_clear_session(olmSess);
                std::free(olmSess);
                continue;
            }

            // Build m.room_key payload
            QVariantMap rkContent;
            rkContent["algorithm"] = "m.megolm.v1.aes-sha2";
            rkContent["room_id"] = job.roomId;
            rkContent["session_id"] = job.sessionId;
            rkContent["session_key"] = job.sessionKey;

            QVariantMap myKeys;
            myKeys["ed25519"] = m_ed25519Key;
            QVariantMap recipKeys;
            recipKeys["ed25519"] = theirEd25519;

            QVariantMap olmPlain;
            olmPlain["type"] = "m.room_key";
            olmPlain["content"] = rkContent;
            olmPlain["sender"] = m_userId;
            olmPlain["sender_device"] = m_deviceId;
            olmPlain["keys"] = myKeys;
            olmPlain["recipient"] = uid;
            olmPlain["recipient_keys"] = recipKeys;

            QByteArray plainBytes = toCanonicalJson(olmPlain);
            size_t encRandLen = olm_encrypt_random_length(olmSess);
            QByteArray encRnd(static_cast<int>(encRandLen), '\0');
            if (encRandLen > 0) fillRandomBytes(reinterpret_cast<unsigned char*>(encRnd.data()), encRandLen);

            size_t msgType = olm_encrypt_message_type(olmSess);
            size_t ctLen = olm_encrypt_message_length(olmSess, plainBytes.size());
            QByteArray ctBuf(static_cast<int>(ctLen), '\0');

            size_t eRes = olm_encrypt(olmSess,
                                      plainBytes.constData(), plainBytes.size(),
                                      encRnd.data(), encRandLen,
                                      ctBuf.data(), ctBuf.size());
            if (eRes != olm_error()) {
                saveOlmSessionToDb(theirIdentityKey, olmSess);
            }
            olm_clear_session(olmSess);
            std::free(olmSess);

            if (eRes == olm_error()) continue;

            QVariantMap ctObj;
            ctObj["type"] = static_cast<int>(msgType);
            ctObj["body"] = QString::fromLatin1(ctBuf.constData(), static_cast<int>(eRes));

            QVariantMap ciphertexts;
            ciphertexts[theirIdentityKey] = ctObj;

            QVariantMap toDevEvent;
            toDevEvent["algorithm"] = "m.olm.v1.curve25519-aes-sha2";
            toDevEvent["sender_key"] = m_curve25519Key;
            toDevEvent["ciphertext"] = ciphertexts;

            userMessages[devId] = toDevEvent;
            sharedCount++;
        }

        if (!userMessages.isEmpty()) {
            messagesMap[uid] = userMessages;
        }
    }

    if (messagesMap.isEmpty()) {
        qWarning() << "[MatrixCrypto] Could not Olm-encrypt room key for any device!";
        finishEncryptWithOutbound(job.pendingId, job.roomId, job.innerType, job.innerContent);
        m_pendingJobs.remove(jobId);
        return;
    }

    // Step 4: PUT /sendToDevice/m.room.encrypted/{txnId}
    QVariantMap sendPayload;
    sendPayload["messages"] = messagesMap;
    QString txnId = QUuid::createUuid().toString().remove('{').remove('}');
    QUrl url = matrixUrl("/_matrix/client/v3/sendToDevice/m.room.encrypted/" + txnId);
    qDebug() << "[MatrixCrypto] E2EE Step 4: PUT sendToDevice to" << sharedCount << "devices";
    ModernHttpReply *sReply = m_http->put(url, toCanonicalJson(sendPayload), authHeaders(), 20);
    sReply->setProperty("jobId", jobId);
    connect(sReply, SIGNAL(finished()), this, SLOT(onSendToDeviceFinished()));
}

void MatrixCrypto::onSendToDeviceFinished()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    QString jobId = reply->property("jobId").toString();
    int status = reply->statusCode();
    reply->deleteLater();

    qDebug() << "[MatrixCrypto] sendToDevice HTTP" << status;
    if (!m_pendingJobs.contains(jobId)) return;
    PendingEncryptJob job = m_pendingJobs.take(jobId);

    finishEncryptWithOutbound(job.pendingId, job.roomId, job.innerType, job.innerContent);
}

void MatrixCrypto::finishEncryptWithOutbound(const QString &pendingId, const QString &roomId,
                                             const QString &innerType, const QVariantMap &innerContent)
{
    OlmOutboundGroupSession *outSess = m_outboundSessions.value(roomId, 0);
    if (!outSess) {
        emit encryptEventFailed(pendingId, "Missing outbound Megolm session.");
        return;
    }

    QVariantMap inner;
    inner["type"] = innerType;
    inner["room_id"] = roomId;
    inner["content"] = innerContent;

    QByteArray plain = toCanonicalJson(inner);
    size_t maxCt = olm_group_encrypt_message_length(outSess, plain.size());
    QByteArray ctBuf(static_cast<int>(maxCt), '\0');

    size_t ctLen = olm_group_encrypt(outSess,
                                     reinterpret_cast<const uint8_t*>(plain.constData()), plain.size(),
                                     reinterpret_cast<uint8_t*>(ctBuf.data()), ctBuf.size());
    if (ctLen == olm_error()) {
        emit encryptEventFailed(pendingId, "olm_group_encrypt failed.");
        return;
    }

    size_t idLen = olm_outbound_group_session_id_length(outSess);
    QByteArray idBuf(static_cast<int>(idLen), '\0');
    olm_outbound_group_session_id(outSess, reinterpret_cast<uint8_t*>(idBuf.data()), idBuf.size());

    QVariantMap encContent;
    encContent["algorithm"] = "m.megolm.v1.aes-sha2";
    encContent["sender_key"] = m_curve25519Key;
    encContent["ciphertext"] = QString::fromLatin1(ctBuf.constData(), static_cast<int>(ctLen));
    encContent["session_id"] = QString::fromLatin1(idBuf);
    encContent["device_id"] = m_deviceId;

    emit encryptedEventReady(pendingId, roomId, encContent);
}

// =========================================================================
// SSSS / ONLINE KEY BACKUP RESTORE
// =========================================================================

void MatrixCrypto::unlockAndRestoreBackup(const QString &recoveryCode)
{
    QString trimmed = recoveryCode.trimmed();
    if (trimmed.isEmpty()) {
        emit backupFailed("Recovery code is empty.");
        return;
    }
    if (m_accessToken.isEmpty() || m_userId.isEmpty()) {
        emit backupFailed("Not signed in to Matrix.");
        return;
    }

    m_pendingRecoveryCode = trimmed;
    m_defaultKeyId.clear();
    m_ssssMasterKey.clear();
    m_backupPrivateKey.clear();

    emit cryptoStatus("Fetching Secret Storage metadata...");
    QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(m_userId));
    QUrl url = matrixUrl("/_matrix/client/v3/user/" + encUser + "/account_data/m.secret_storage.default_key");
    qDebug() << "[MatrixCrypto] GET default_key url:" << url.toEncoded() << "userId:" << m_userId;
    ModernHttpReply *reply = m_http->get(url, authHeaders());
    connect(reply, SIGNAL(finished()), this, SLOT(onDefaultKeyFetched()));
}

void MatrixCrypto::onDefaultKeyFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixCrypto] onDefaultKeyFetched HTTP" << status << "err:" << err << "body:" << body.left(400);
    if (status < 200 || status >= 300) {
        QString detail = !err.isEmpty() ? err : QString::fromUtf8(body.left(180));
        emit backupFailed(QString("Could not fetch SSSS default key (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    JsonDataAccess jda;
    QVariantMap json = jda.loadFromBuffer(body).toMap();
    m_defaultKeyId = json.value("key").toString();
    if (m_defaultKeyId.isEmpty()) {
        emit backupFailed("No Secret Storage key found on account.");
        return;
    }

    emit cryptoStatus("Checking key derivation parameters...");
    QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(m_userId));
    QString encKeyId = QString::fromLatin1(QUrl::toPercentEncoding(m_defaultKeyId));
    QUrl url = matrixUrl("/_matrix/client/v3/user/" + encUser + "/account_data/m.secret_storage.key." + encKeyId);
    qDebug() << "[MatrixCrypto] GET key meta url:" << url.toEncoded();
    ModernHttpReply *kReply = m_http->get(url, authHeaders());
    connect(kReply, SIGNAL(finished()), this, SLOT(onKeyMetadataFetched()));
}

void MatrixCrypto::onKeyMetadataFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixCrypto] onKeyMetadataFetched HTTP" << status << "err:" << err << "body:" << body.left(400);
    if (status < 200 || status >= 300) {
        QString detail = !err.isEmpty() ? err : QString::fromUtf8(body.left(180));
        emit backupFailed(QString("Could not fetch SSSS key metadata (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    JsonDataAccess jda;
    QVariantMap meta = jda.loadFromBuffer(body).toMap();

    QByteArray key32;
    bool gotKey = decodeBase58RecoveryKey(m_pendingRecoveryCode, key32);

    if (!gotKey && meta.contains("passphrase")) {
        QVariantMap pp = meta.value("passphrase").toMap();
        QByteArray salt = pp.value("salt").toString().toUtf8();
        int iterations = pp.value("iterations", 500000).toInt();
        int bits = pp.value("bits", 256).toInt();
        emit cryptoStatus(QString("Deriving key (PBKDF2 %1 iters)...").arg(iterations));
        gotKey = derivePbkdf2Key(m_pendingRecoveryCode, salt, iterations, bits, key32);
    }

    if (!gotKey || key32.size() != 32) {
        emit backupFailed("Invalid Recovery Code format.");
        return;
    }

    m_ssssMasterKey = key32;
    emit cryptoStatus("Fetching Megolm backup secret...");

    QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(m_userId));
    QUrl url = matrixUrl("/_matrix/client/v3/user/" + encUser + "/account_data/m.megolm_backup.v1");
    ModernHttpReply *bReply = m_http->get(url, authHeaders());
    connect(bReply, SIGNAL(finished()), this, SLOT(onBackupSecretFetched()));
}

void MatrixCrypto::onBackupSecretFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixCrypto] onBackupSecretFetched HTTP" << status << "err:" << err << "body:" << body.left(400);
    if (status < 200 || status >= 300) {
        QString detail = !err.isEmpty() ? err : QString::fromUtf8(body.left(180));
        emit backupFailed(QString("Could not fetch Megolm backup secret (HTTP %1): %2").arg(status).arg(detail));
        return;
    }

    JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(body).toMap();
    QVariantMap encMap = root.value("encrypted").toMap();
    QVariantMap entry = encMap.value(m_defaultKeyId).toMap();
    if (entry.isEmpty() && !encMap.isEmpty()) {
        entry = encMap.begin().value().toMap();
    }

    QByteArray plainB64;
    if (!decryptSsssSecret(m_ssssMasterKey, "m.megolm_backup.v1",
                           entry.value("iv").toString(),
                           entry.value("ciphertext").toString(),
                           entry.value("mac").toString(),
                           plainB64)) {
        emit backupFailed("Wrong Recovery Code (MAC verification failed).");
        return;
    }

    m_backupPrivateKey = base64DecodeFlexible(QString::fromLatin1(plainB64));
    if (m_backupPrivateKey.size() != 32) {
        emit backupFailed("Decrypted backup private key has unexpected length.");
        return;
    }

    emit cryptoStatus("Recovery Code verified! Cross-signing device & fetching backup...");

    // Also fetch m.cross_signing.self_signing in parallel to verify this BB10 device!
    QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(m_userId));
    QUrl sskUrl = matrixUrl("/_matrix/client/v3/user/" + encUser + "/account_data/m.cross_signing.self_signing");
    ModernHttpReply *sskReply = m_http->get(sskUrl, authHeaders());
    connect(sskReply, SIGNAL(finished()), this, SLOT(onSelfSigningSecretFetched()));

    ModernHttpReply *vReply = m_http->get(matrixUrl("/_matrix/client/v3/room_keys/version"), authHeaders());
    connect(vReply, SIGNAL(finished()), this, SLOT(onBackupVersionFetched()));
}

void MatrixCrypto::onBackupVersionFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    qDebug() << "[MatrixCrypto] onBackupVersionFetched HTTP" << status << "err:" << err << "body:" << body.left(400);
    if (status < 200 || status >= 300) {
        emit backupFailed(QString("Could not fetch backup version (HTTP %1): %2").arg(status).arg(err));
        return;
    }

    JsonDataAccess jda;
    QVariantMap json = jda.loadFromBuffer(body).toMap();
    m_backupVersion = json.value("version").toString();
    int keyCount = json.value("count", 0).toInt();

    if (m_backupVersion.isEmpty()) {
        emit backupFailed("No online room key backup version found.");
        return;
    }

    emit cryptoStatus(QString("Downloading %1 room encryption keys...").arg(keyCount));
    QUrl url = matrixUrl("/_matrix/client/v3/room_keys/keys");
    url.addQueryItem("version", m_backupVersion);
    ModernHttpReply *kReply = m_http->get(url, authHeaders(), 90);
    connect(kReply, SIGNAL(finished()), this, SLOT(onRoomKeysFetched()));
}

void MatrixCrypto::onRoomKeysFetched()
{
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString err = reply->errorString();
    reply->deleteLater();

    if (status < 200 || status >= 300) {
        emit backupFailed(QString("Could not download room keys (HTTP %1): %2").arg(status).arg(err));
        return;
    }

    JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(body).toMap();
    QVariantMap rooms = root.value("rooms").toMap();

    void *pkMem = std::malloc(olm_pk_decryption_size());
    OlmPkDecryption *pkDec = olm_pk_decryption(pkMem);
    QByteArray pubBuf(static_cast<int>(olm_pk_key_length()), '\0');
    size_t pkRes = olm_pk_key_from_private(pkDec,
                                           pubBuf.data(), pubBuf.size(),
                                           m_backupPrivateKey.constData(), m_backupPrivateKey.size());
    if (pkRes == olm_error()) {
        olm_clear_pk_decryption(pkDec);
        std::free(pkDec);
        emit backupFailed("Failed to initialize OlmPkDecryption.");
        return;
    }

    QSqlDatabase db = QSqlDatabase::database("megolm_db_conn");
    bool inTx = db.isOpen() && db.transaction();

    int imported = 0;
    for (QVariantMap::const_iterator rit = rooms.begin(); rit != rooms.end(); ++rit) {
        QString roomId = rit.key();
        QVariantMap sessions = rit.value().toMap().value("sessions").toMap();
        for (QVariantMap::const_iterator sit = sessions.begin(); sit != sessions.end(); ++sit) {
            QString sessionId = sit.key();
            QVariantMap sData = sit.value().toMap().value("session_data").toMap();
            QByteArray eph = sData.value("ephemeral").toString().toLatin1();
            QByteArray mac = sData.value("mac").toString().toLatin1();
            QByteArray ct = sData.value("ciphertext").toString().toLatin1();
            if (eph.isEmpty() || mac.isEmpty() || ct.isEmpty()) continue;

            size_t maxLen = olm_pk_max_plaintext_length(pkDec, ct.size());
            QByteArray plain(static_cast<int>(maxLen), '\0');
            QByteArray ctWork = ct;
            size_t decLen = olm_pk_decrypt(pkDec,
                                           eph.constData(), eph.size(),
                                           mac.constData(), mac.size(),
                                           ctWork.data(), ctWork.size(),
                                           plain.data(), plain.size());
            if (decLen == olm_error()) continue;
            plain.truncate(static_cast<int>(decLen));

            QVariantMap inner = jda.loadFromBuffer(plain).toMap();
            QString sessionKey = inner.value("session_key").toString();
            if (!sessionKey.isEmpty() && importMegolmSession(roomId, sessionId, sessionKey, true)) {
                imported++;
            }
        }
    }

    if (inTx) db.commit();

    olm_clear_pk_decryption(pkDec);
    std::free(pkDec);

    m_unlocked = true;
    qDebug() << "[MatrixCrypto] Restored" << imported << "Megolm room keys.";
    emit cryptoStatus(QString("Encryption unlocked! Restored %1 room keys.").arg(imported));
    emit backupRestored(imported);
}
