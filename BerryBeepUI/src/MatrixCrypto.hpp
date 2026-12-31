#ifndef MATRIXCRYPTO_HPP
#define MATRIXCRYPTO_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QVariantMap>
#include <QMap>
#include "ModernHttpClient.hpp"

struct OlmAccount;
struct OlmSession;
struct OlmInboundGroupSession;
struct OlmOutboundGroupSession;

class MatrixCrypto : public QObject
{
    Q_OBJECT
public:
    explicit MatrixCrypto(ModernHttpClient *httpClient, QObject *parent = 0);
    virtual ~MatrixCrypto();

    void setCredentials(const QString &homeserver, const QString &accessToken, const QString &userId, const QString &deviceId = QString());

    // Upload this device's Curve25519/Ed25519 identity keys and one-time keys to Matrix
    void ensureDeviceKeysUploaded();

    // Full async flow: SSSS -> m.megolm_backup.v1 -> /room_keys/keys -> import all Megolm sessions
    void unlockAndRestoreBackup(const QString &recoveryCode);

    // Load previously saved Megolm session keys from local SQLite database
    void loadCachedKeysFromDb();

    // Decrypt a single m.room.encrypted event content map
    QVariantMap decryptMegolmEvent(const QString &roomId, const QVariantMap &encryptedContent);

    // Decrypt / encrypt a Matrix media attachment (v2 AES-256-CTR or Beeper com.beeper.floe.v1)
    static QByteArray decryptEncryptedFile(const QByteArray &ciphertext, const QString &keyB64Url, const QString &ivB64);
    static QByteArray decryptFloeFile(const QByteArray &ciphertext, const QString &floeKeyB64, const QString &floeHeaderB64);
    static QByteArray encryptEncryptedFile(const QByteArray &plaintext, QVariantMap &outFileObj);

    // Process incoming to_device events from /sync (Olm-decrypt m.room_key & m.forwarded_room_key)
    int processToDeviceEvents(const QVariantList &events);

    // Upload signed_curve25519 one-time keys if count is low
    void uploadOneTimeKeys(int count = 25);

    // Prepare outbound Megolm session for room (sharing m.room_key via sendToDevice if needed)
    // and emit encryptedEventReady(pendingId, roomId, encryptedContent)
    void encryptRoomEventAsync(const QString &pendingId, const QString &roomId,
                               const QString &innerType, const QVariantMap &innerContent);

    bool isUnlocked() const { return m_unlocked; }
    int loadedSessionCount() const { return m_sessions.size(); }

signals:
    void cryptoStatus(const QString &message);
    void backupRestored(int sessionCount);
    void backupFailed(const QString &error);
    void encryptedEventReady(const QString &pendingId, const QString &roomId, const QVariantMap &encryptedContent);
    void encryptEventFailed(const QString &pendingId, const QString &error);

private slots:
    void onDefaultKeyFetched();
    void onKeyMetadataFetched();
    void onBackupSecretFetched();
    void onBackupVersionFetched();
    void onRoomKeysFetched();

    // Outgoing E2EE pipeline slots
    void onKeysUploadFinished();
    void onOtkUploadFinished();
    void onSelfSigningSecretFetched();
    void onSignaturesUploadFinished();
    void onJoinedMembersFetched();
    void onDeviceKeysQueried();
    void onOneTimeKeysClaimed();
    void onSendToDeviceFinished();

private:
    struct PendingEncryptJob {
        QString pendingId;
        QString roomId;
        QString innerType;
        QVariantMap innerContent;
        QString sessionId;
        QString sessionKey;
        QStringList memberIds;
        // userId -> (deviceId -> {curve25519, ed25519})
        QVariantMap targetDevices;
    };

    QMap<QString, QString> authHeaders() const;
    QUrl matrixUrl(const QString &path) const;

    static void fillRandomBytes(unsigned char *buf, size_t len);
    static QByteArray toCanonicalJson(const QVariant &val);
    static bool decodeBase58RecoveryKey(const QString &input, QByteArray &outKey32);
    static bool derivePbkdf2Key(const QString &passphrase, const QByteArray &salt, int iterations, int bits, QByteArray &outKey);
    static bool hkdfSha256(const QByteArray &ikm, const QByteArray &salt, const QByteArray &info, int outLen, QByteArray &out);
    static bool decryptSsssSecret(const QByteArray &masterKey32, const QString &secretName,
                                  const QString &ivB64, const QString &ciphertextB64, const QString &macB64,
                                  QByteArray &outPlaintext);
    static QByteArray base64DecodeFlexible(const QString &b64);

    void initOlmAccount();
    void saveOlmAccount();
    void saveOlmSessionToDb(const QString &senderKey, OlmSession *sess);
    QStringList loadOlmSessionPickles(const QString &senderKey);
    QString signCanonicalJson(const QVariantMap &obj);
    void crossSignOwnDevice(const QByteArray &selfSigningSeed32);
    void finishEncryptWithOutbound(const QString &pendingId, const QString &roomId,
                                   const QString &innerType, const QVariantMap &innerContent);

    void initKeyDb();
    void saveSessionKeyToDb(const QString &roomId, const QString &sessionId, const QString &sessionKey);
    bool importMegolmSession(const QString &roomId, const QString &sessionId, const QString &sessionKey, bool persistToDb);
    void clearSessions();

    ModernHttpClient *m_http;
    QString m_homeserver;
    QString m_accessToken;
    QString m_userId;
    QString m_deviceId;

    OlmAccount *m_account;
    QString m_curve25519Key;
    QString m_ed25519Key;
    bool m_deviceKeysUploaded;

    QString m_pendingRecoveryCode;
    QString m_defaultKeyId;
    QByteArray m_ssssMasterKey;
    QByteArray m_backupPrivateKey;
    QString m_backupVersion;
    bool m_unlocked;

    // Inbound Megolm sessions: roomId + "|" + sessionId -> OlmInboundGroupSession*
    QMap<QString, OlmInboundGroupSession*> m_sessions;

    // Outbound Megolm sessions: roomId -> OlmOutboundGroupSession*
    QMap<QString, OlmOutboundGroupSession*> m_outboundSessions;

    // In-flight key sharing jobs: jobId -> PendingEncryptJob
    QMap<QString, PendingEncryptJob> m_pendingJobs;
};

#endif // MATRIXCRYPTO_HPP
