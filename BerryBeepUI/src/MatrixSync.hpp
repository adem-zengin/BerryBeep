#ifndef MATRIXSYNC_HPP
#define MATRIXSYNC_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVariantList>
#include <QSet>
#include "ModernHttpClient.hpp"
#include "MatrixCrypto.hpp"

class MatrixSync : public QObject
{
    Q_OBJECT
public:
    explicit MatrixSync(ModernHttpClient *httpClient, MatrixCrypto *crypto, QObject *parent = 0);
    virtual ~MatrixSync();

    void setCredentials(const QString &homeserver, const QString &accessToken, const QString &userId);

    // Full initial sync (populates chats & messages SQLite DBs)
    void startInitialSync(const QStringList &activeAccountIDs);

    // Incremental sync using saved next_batch token
    void startIncrementalSync(const QStringList &activeAccountIDs, int timeoutMs = 0);
    bool isSyncInFlight() const { return m_syncInFlight; }

    // Fetch recent messages for a specific room on demand
    void fetchRoomMessages(const QString &roomId, const QString &accountId, int limit = 50);
    void clearFetchedRoom(const QString &roomId) { m_fetchedRooms.remove(roomId); }
    // Fetch older messages backwards using saved Matrix pagination end token
    void fetchOlderMessages(const QString &roomId, const QString &accountId, int limit = 40);
    bool hasMoreRoomMessages(const QString &roomId) const;

    // Outgoing Matrix actions
    void sendMessage(const QString &roomId, const QString &pendingMsgId, const QString &text,
                     const QString &replyToEventId = QString(),
                     const QVariantList &linkPreviews = QVariantList());
    void sendLocationMessage(const QString &roomId, const QString &pendingMsgId,
                             double lat, double lon,
                             const QString &label = QString(),
                             const QString &replyToEventId = QString());
    void sendMediaMessage(const QString &roomId, const QString &pendingMsgId,
                          const QString &mxcUrl, const QVariantMap &encryptedFileObj,
                          const QString &fileName, const QString &mimeType,
                          qint64 fileSize, int width, int height,
                          const QString &caption, const QString &replyToEventId = QString(),
                          bool isVoiceNote = false, int durationMs = 0,
                          const QVariantList &waveform = QVariantList());
    void markRoomRead(const QString &roomId, const QString &eventId);
    void sendReaction(const QString &roomId, const QString &eventId, const QString &reactionKey);
    void redactMessage(const QString &roomId, const QString &eventId);
    void editMessage(const QString &roomId, const QString &eventId, const QString &newText);

    // Convert mxc://server/id -> https://matrix.beeper.com/_matrix/client/v1/media/download/server/id
    QUrl mxcToDownloadUrl(const QString &mxcUrl) const;
    QMap<QString, QString> authHeaders() const;

signals:
    void syncProgress(const QString &message, int percent);
    void initialSyncFinished(int totalChats, int totalMessages);
    void incrementalSyncFinished(int newMessagesCount);
    void incomingMessageNotification(const QString &accountId, const QString &roomId,
                                     const QString &senderName, const QString &msgType, const QString &text);
    void roomMessagesFetched(const QString &roomId, int count);
    void olderMessagesFetched(const QString &roomId, int count, bool hasMore);
    void syncError(const QString &error);
    void messageSent(const QString &pendingMsgId, const QString &matrixEventId);
    void messageSendFailed(const QString &pendingMsgId, const QString &error);
    void reactionSent(const QString &msgId, const QString &reactionKey);
    void messageDeleted(const QString &msgId);
    void messageEdited(const QString &msgId);
    void roomReadOnlyChanged(const QString &roomId, bool isReadOnly);

private slots:
    void onSyncReplyFinished();
    void onRoomMessagesReplyFinished();
    void onRoomPowerLevelsReplyFinished();
    void onSendReplyFinished();
    void onEncryptedEventReady(const QString &pendingId, const QString &roomId, const QVariantMap &encryptedContent);
    void onEncryptEventFailed(const QString &pendingId, const QString &error);
    void onReactionReplyFinished();
    void onRedactReplyFinished();
    void onEditReplyFinished();

private:
    QUrl matrixUrl(const QString &path) const;
    QString detectAccountForRoom(const QVariantList &stateEvents, const QVariantList &timelineEvents, const QStringList &knownAccounts) const;
    QString isoTimestampFromMs(qint64 tsMs) const;
    QString sortKeyFromMs(qint64 tsMs) const;
    bool isReadOnlyFromPowerLevels(const QVariantMap &content) const;
    void fetchRoomPowerLevels(const QString &roomId);
    int processSyncPayload(const QByteArray &body, bool isInitial, int &outChatsProcessed);

    ModernHttpClient *m_http;
    MatrixCrypto *m_crypto;
    QString m_homeserver;
    QString m_accessToken;
    QString m_userId;
    QStringList m_activeAccountIDs;
    bool m_syncInFlight;
    QSet<QString> m_fetchedRooms;
    QSet<QString> m_olderFetchInFlight;
    QMap<QString, QString> m_roomEndTokens;
    QMap<QString, QString> m_pendingSendTexts;
    QMap<QString, QVariantMap> m_pendingSendMeta;
    struct GapBackfillJob {
        QString roomId;
        QString accountId;
        QString fromToken;
        qint64 stopAtTsMs;
        int pagesRemaining;
    };

    QList<QPair<QString, QString> > m_previewBackfillQueue;
    int m_previewBackfillInFlight;
    int m_previewBackfillDoneSinceRefresh;
    bool m_initialSyncWaitingBackfill;
    int m_initialBackfillTotal;
    int m_initialBackfillCompleted;
    int m_initialSyncChatsCount;
    int m_initialSyncMsgsCount;
    void pumpPreviewBackfill();
    void advanceInitialBackfillProgress(int savedInThisRoom);

    QList<GapBackfillJob> m_gapBackfillQueue;
    QSet<QString> m_gapBackfillActiveRooms;
    int m_gapBackfillInFlight;
    void pumpGapBackfill();
};

#endif // MATRIXSYNC_HPP
