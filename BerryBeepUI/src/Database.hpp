#ifndef DATABASE_HPP
#define DATABASE_HPP

#include <QObject>
#include <QSettings>
#include <QVariantList>
#include <QVariantMap>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QStringList>
#include <QDir>
#include <QtGui/QImage>
#include <bb/system/InvokeManager>
#include <bb/multimedia/AudioRecorder>
#include <QTimer>
#include <QtNetwork/QNetworkConfigurationManager>
#include "BeeperAuth.hpp"
#include "MatrixCrypto.hpp"
#include "MatrixSync.hpp"
#include "ModernHttpClient.hpp"

class Database : public QObject
{
    Q_OBJECT
    // Property used in main.qml to check if setup is needed
    Q_PROPERTY(bool initRun READ initRun WRITE setInitRun NOTIFY initRunChanged)


public:
    explicit Database(QObject *parent = 0);
    bool initRun() const;
    Q_INVOKABLE void setInitRun(bool value);
    QStringList getActiveAccountIDs();
    Q_INVOKABLE QVariantList getSettingsList(); // eğer varsa hangi Beeper hesaplarının senk. için seçildiğini getirir.
    Q_INVOKABLE void fetchAccounts(); // settings.qml'den Beeper hesap listesi için istek gönderir.
    Q_INVOKABLE void updateSetting(const QString &accID, bool value); // settings.qml ve whatsAppSettings.qml
    Q_INVOKABLE bool getSetting(const QString &name, bool defaultValue); // whatsAppSettings.qml
    Q_INVOKABLE void initializeDatabaseSync(); // settings.qml initialize button
    Q_INVOKABLE QVariantList getSelectedAccountsForMain(); // main.qml'de tab oluşturma
    Q_INVOKABLE QVariantList getChatListForAccount(const QString &accountID, int limit = 25, int offset = 0); // bir tab için chat listesini veritabanından yükleme
    Q_INVOKABLE QVariantMap getChatInfoForCard(const QString &accountID, const QString &chatID);
    Q_INVOKABLE void syncChats(const QString &cursor, QString callbackAction);
    Q_INVOKABLE void setMute(const QString &chatID, bool value);
    Q_INVOKABLE void markChatAsRead(const QString &accountID, const QString &chatID); // whatsappTab.qml'de bir chat'e giriş için tıklandığında çalışır.
    Q_INVOKABLE void markChatAsUnread(const QString &accountID, const QString &chatID); // whatsappTab.qml'de bir chat'e giriş için tıklandığında çalışır.
    Q_INVOKABLE QVariantList getMessagesForChat(const QString &accountID, const QString &chatID, const QString &targetMsgId = "", int limit = 25, int offset = 0);
    Q_INVOKABLE void fetchOlderMessages(const QString &accountID, const QString &chatID);
    Q_INVOKABLE bool hasMoreServerMessages(const QString &chatID);
    Q_INVOKABLE void sendMessage(const QString &accountID, const QString &chatID, const QString &pendingMsgID, const QString &text = "", const QVariantMap &attachment = QVariantMap(), const QString &replyToMessageID = "");
    Q_INVOKABLE void sendLocation(const QString &accountID, const QString &chatID, const QString &pendingMsgID, double lat, double lon, const QString &label = "", const QString &replyToMessageID = "");
    Q_INVOKABLE void uploadAssetAndSend(const QString &filePath, const QString &accountID, const QString &chatID, const QString &text = "", const QString &msgId = "", const QString &replyToMessageID="");
    Q_INVOKABLE void openMedia(const QString &localPath);
    Q_INVOKABLE void openImage(const QString &localPath);
    Q_INVOKABLE void openDocument(const QString &localPath);
    Q_INVOKABLE void markAllChatsAsRead(const QString &accountID);
    Q_INVOKABLE QVariantList getGroupsFromDb(const QString &searchQuery, const QString &accountID);
    Q_INVOKABLE QString searchChatByPhone(const QString &searchTerm, const QString &accID, const QString &contactName = QString());
    Q_INVOKABLE QString findMetaAiChatId(const QString &accountID);
    Q_INVOKABLE QVariantList getDeviceContacts(const QString &filter = "");
    Q_INVOKABLE QString exportContactToVcf(int contactId);
    Q_INVOKABLE QString getNetworkNameByAccountID(const QString &accountID);
    Q_INVOKABLE void downloadAttachment(
        const QString &mxcUrl,
        const QString &messageId,
        const QString &fileName,
        const QString &type,
        const QString &accountID,
        const QString &preferredExt = "",
        const qint64 fileSize = 0 // Varsayılan değer eklendi
    );
    Q_INVOKABLE bool isAutoDownloadEnabled(const QString &accountID, const QString &type) const;
    Q_INVOKABLE void setAutoDownloadEnabled(const QString &accountID, const QString &type, bool enabled);
    Q_INVOKABLE int getAutoDownloadMaxMB(const QString &accountID) const;
    Q_INVOKABLE void setAutoDownloadMaxMB(const QString &accountID, int maxMB);
    Q_INVOKABLE bool shouldAutoDownload(const QString &accountID, const QString &type, qint64 fileSize) const;
    Q_INVOKABLE bool isAttachmentQueuedOrDownloading(const QString &messageId) const;
    Q_INVOKABLE void enqueueAutoDownload(const QString &mxcUrl, const QString &messageId, const QString &fileName,
                                         const QString &type, const QString &accountID,
                                         const QString &preferredExt = "", qint64 fileSize = 0);
    Q_INVOKABLE void processAutoDownloadsForRecentMessages();
    Q_INVOKABLE void downloadLocationMap(const QString &messageId, double lat, double lon);
    Q_INVOKABLE void fetchLinkPreview(const QString &messageId, const QString &url);
    Q_INVOKABLE void openUrl(const QString &url);
    Q_INVOKABLE void openLocation(double lat, double lon, const QString &label = "");
    Q_INVOKABLE bool startVoiceRecording();
    Q_INVOKABLE void cancelVoiceRecording();
    Q_INVOKABLE QString stopAndSendVoiceRecording(const QString &accountID, const QString &chatID, const QString &pendingMsgID, const QString &replyToMessageID = "");
    Q_INVOKABLE void copyToClipboard(const QString& text);
    Q_INVOKABLE void saveCredentials(const QString &key, const QString &value);
    Q_INVOKABLE QString getCredentials(const QString &key, const QString &defaultValue = "");
    Q_INVOKABLE void startEmailLogin(const QString &email);
    Q_INVOKABLE void verifyEmailCode(const QString &code);
    Q_INVOKABLE void logoutBeeper();
    Q_INVOKABLE bool isBeeperLoggedIn() const;
    Q_INVOKABLE QString getBeeperUserId() const;
    Q_INVOKABLE QString getBeeperEmail() const;
    Q_INVOKABLE void unlockRecoveryKey(const QString &recoveryKey);
    Q_INVOKABLE bool isCryptoUnlocked() const;
    Q_INVOKABLE void createChat(const QString& accountID, const QString& participantID, const QString& chatType, const QString& avatar);
    Q_INVOKABLE QVariantList searchMessages(const QString &accountID, const QString &query);
    Q_INVOKABLE void requestDelayedScroll();
    Q_INVOKABLE void sendReaction(const QString &chatID, const QString &msgID, const QString &reactionKey);
    Q_INVOKABLE void removeReaction(const QString &chatID, const QString &msgID, const QString &reactionKey);
    Q_INVOKABLE void deleteMessage(const QString &chatID, const QString &msgID, bool forEveryone);
    Q_INVOKABLE void editMessage(const QString &chatID, const QString &msgID, const QString &newText);
    Q_INVOKABLE void deleteChat(const QString &chatID);
    Q_INVOKABLE void setPin(const QString &chatID, bool value);
    Q_INVOKABLE QVariantMap getImageDimensions(const QString &filePath);
    Q_INVOKABLE QString getThumbPathForImage(const QString &localPath, const QString &msgId = QString());
    Q_INVOKABLE QString toPlainText(const QString& htmlText);
    Q_INVOKABLE void searchContacts(const QString &accountID, const QString &cursor, const QString &searchQuery);
    Q_INVOKABLE QVariantList getContactsFromDb(const QString &searchQuery, const QString &accountID);
    Q_INVOKABLE QVariantList getChatParticipants (const QString &chatID, const QString &accountID);
    Q_INVOKABLE QVariantMap getMessageReactionsDetails(const QString &chatID, const QString &messageId);
    Q_INVOKABLE QVariantList getForwardAccountFilters();
    Q_INVOKABLE QVariantList getForwardableChats(const QString &accountFilter = "", const QString &searchQuery = "");
    Q_INVOKABLE void forwardMessages(const QStringList &messageIds, const QVariantList &targets);
    Q_INVOKABLE void shareExternalContent(const QVariantMap &shareData, const QVariantList &targets, const QString &caption = "");

    bool initAvatarDatabase();
    void refreshCardConnections(const QString &chatID = QString());
    void downloadAvatar(const QString &chatID, const QString &imgUrl);
    void fetchAndDownloadSelfAvatar(const QString &accountID, const QString &queryId);



signals:
    void dataRefreshRequested(); // main.qml dinliyor.
    void initRunChanged(); // ilk çalıştırma yapıldı sinyali
    void settingsReady(QVariantList list); // Beeper'daki hesap listesi
    void connectionStatus(const QString &response);
    void emailCodeSent(const QString &email);
    void beeperLoginSucceeded(const QString &userId, const QString &deviceId);
    void beeperLoginFailed(const QString &errorMessage);
    void beeperLoggedOut();
    void cryptoBackupRestored(int sessionCount);
    void cryptoBackupFailed(const QString &errorMessage);
    void syncProgress(QString message, int progress); // Yüzde veya mesaj sayısını arayüze gönderir
    void syncComplete(); // settings.qml'de tüm işlem bittiğinde tetiklenir
    void chatsUpdated(QString accountID);
    void downloadProgress(const QString &messageId, int progress);
    void imageDownloaded(const QString &messageId, const QString &localPath);
    void downloadFailed(const QString &messageId, const QString &errorMsg);
    void chatCreatedSuccess(const QString& responseJson, const QString& avatar); // İstek tamamlandığında QML tarafına sonucu bildiren sinyal
    void chatCreatedError(int statusCode, const QString& errorString);
    void messageSentSuccessfully(const QString &pendingMsgId);
    void messageDelivered(const QString &pendingMsgId, const QString &realEventId);
    void scrollToTargetRequested();
    void reactionSentSuccessfully(const QString &msgID, const QString &reactionKey);
    void reactionSendFailed(const QString &msgID, const QString &errorMsg);
    void reactionRemovedSuccessfully(const QString &msgID, const QString &reactionKey);
    void reactionRemoveFailed(const QString &msgID, const QString &errorMsg);
    void messageDeletedSuccessfully(const QString &msgID);
    void messageDeleteFailed(const QString &msgID, const QString &error);
    void messageEditedSuccessfully(const QString &msgID);
    void messageEditFailed(const QString &msgID, const QString &error);
    void chatDeletedSuccessfully(const QString &chatID);
    void chatMarkedReadSuccessfully();
    void chatMarkedUnreadSuccessfully();
    void requestNotification(const QString &msgId, const QString &accountID, const QString &chatID, const QString &senderName, const QString &msgType, const QString &text);
    void messagesUpdated();
    void olderMessagesReady(const QString &chatID, int count, bool hasMore);
    void avatarDownloaded(const QString &chatID, const QString &localUrl);
    void avatarDownloadFailed(const QString &chatID);
    void searchContactsFinished();
    void searchContactsError(QString errorString);
    void voiceRecordTick(const QString &durationText);
    void linkPreviewReady(const QString &messageId, const QVariantMap &preview);
    void chatReadOnlyChanged(const QString &chatID, bool isReadOnly);
    void forwardProgress(int completed, int total);
    void forwardCompleted(int sentCount, int failedCount, const QVariantList &targets);
    void forwardFailed(const QString &error);
    void pendingMessageCreated(const QString &pendingMsgId, const QVariantMap &pendingMsg);


private slots:
    void onAccountsFetched(); // Beeper'dan hesap isimlerini çekip işler
    void onInitialMessagesFetched();
    void onChatsFetched();
    void onChatsDetailsFetched();
    void onMessageSent();
    void onAttachmentDownloaded();
    void onLocationMapDownloaded();
    void onLinkPreviewHtmlFetched();
    void onLinkPreviewImageDownloaded();
    void onOutgoingLinkPreviewFetched();
    void onOutgoingLinkPreviewImgDownloaded();
    void onOutgoingLinkPreviewImgUploaded();
    void onVoiceRecordTimerTick();
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onCreateChatFinished(); // Asenkron ağ yanıtını yakalayan slot
    void onBridgeBotRoomCreated();
    void sendPendingBridgeBotCommand();
    void onBridgeCommandSent();
    void pollBridgeBotReply();
    void onBridgeBotMessagesFetched();
    void onBridgeRoomJoined();
    void onBridgeSearchBotRoomCreated();
    void sendPendingBridgeSearchCommand();
    void pollBridgeSearchReply();
    void onBridgeSearchMessagesFetched();
    void onWaGroupSyncRoomCreated();
    void sendPendingWaGroupSyncCommand();
    void pollWaGroupSyncReply();
    void onWaGroupSyncMessagesFetched();
    void continueInitialSyncAfterWaGroups();
    void onAssetUploadFinished();
    void onSendReactionFinished();
    void onRemoveReactionFinished();
    void onDeleteMessageFinished();
    void onEditMessageFinished();
    void onUploadProgress(qint64 bytesSent, qint64 bytesTotal);
    void onGlobalSslErrors(QNetworkReply *reply, const QList<QSslError> &errors);
    void onBeeperLoginSucceeded(const QString &userId, const QString &deviceId, const QString &homeserver, const QString &accessToken);
    void onWhoamiFetched();
    void onMatrixInitialSyncFinished(int totalChats, int totalMessages);
    void onMatrixIncrementalSyncFinished(int newMessagesCount);
    void onMatrixRoomMessagesFetched(const QString &roomId, int count);
    void onMatrixRoomReadOnlyChanged(const QString &roomId, bool isReadOnly);
    void processNextForwardJob();
    void onForwardMediaDownloaded(const QString &messageId, const QString &localUrl);
    void onForwardMediaDownloadFailed(const QString &messageId, const QString &errorMsg);
    void onMatrixSyncError(const QString &error);
    void onMatrixMessageSent(const QString &pendingMsgId, const QString &matrixEventId);
    void sendNotificationToService(
            const QString &accountID,
            const QString &chatID,
            const QString &senderName,
            const QString &msgType,
            const QString &text
        );
    void onChatMarkedRead();
    void onChatMarkedUnread();
    void startSyncLoop();
    void pauseSyncing();
    void resumeSyncing();
    void performPeriodicSync();
    void onSyncResponseReceived();
    void pruneOldImageThumbnails();
    void onAvatarDownloaded();
    void processNextAutoDownload();
    void onContactsFetched();
    void onContactAvatarUrlFetched();
    void onSelfAvatarFetched();

private:
    struct PendingLocationJob {
        QString messageId;
        QString localPath;
        int cropX;
        int cropY;
        int remaining;
        QImage canvas;
    };
    QMap<QString, PendingLocationJob> m_pendingLocationJobs;
    bb::multimedia::AudioRecorder *m_audioRecorder;
    QTimer *m_voiceTimer;
    qint64 m_voiceStartMs;
    QString m_currentVoiceFile;
    bool m_initRun;
    QSettings m_settings;
    QNetworkAccessManager* m_netManager;
    bb::system::InvokeManager* m_invokeManager;
    QNetworkReply* m_accountsReply;
    QNetworkReply* m_chatsReply;
    QNetworkReply* m_chatsDetailsReply;
    QNetworkReply* m_initialSyncReply; // mesajların çekilmesi
    QNetworkReply* m_contactsReply;
    static const QString BEARER_TOKEN;
    static const QString API_BASE;
    bool initContext();

    // İndirme istatistikleri
    int m_totalMessagesDownloaded;

    // Yardımcı fonksiyon: Mesajları diske yazar
    //void saveMessagesToDb(const QVariantList &messages);

    // Yardımcı fonksiyon: Bir sonraki sayfayı ister
    void fetchInitialMessages(QString chatId, QString cursor);
    void fetchChatsDetails(QString chatId);
    void syncContacts(const QString &accountID, const QString &cursor, QString callbackAction);

    // Yardımcı fonksiyon: İşlemi bitirir
    void finishDatabaseSync();
    int m_testLoopCounter; // Test için döngü sayacı
    int chatPercent; //percentage of chats its messages downloaded
    int totalChat;

    QStringList m_accountQueue;      // Senkronize edilecek hesaplar
    QString m_currentSyncAccountID;  // Şu an işlenen hesap
    QList<QVariant> m_syncChatQueue; // Mesajları indirilecek chat ID listesi
    void processNextChatFromQueue(); // Kuyruktaki sıradaki sohbeti işler
    void prepareMessageSyncQueue();

    bool removeDirectoryRecursively(const QDir &dir);
    QString formatTimeForDisplay(const QString &timestamp);
    QString getInitial(const QString &name);
    QString formatMessageLinks(const QString& rawText);
    QString convertToPlainText(const QString& rawText);

    QString m_url;
    QString m_accessToken;
    ModernHttpClient* m_modernHttp;
    BeeperAuth* m_beeperAuth;
    MatrixCrypto* m_matrixCrypto;
    MatrixSync* m_matrixSync;
    QTimer* m_syncTimer;
    QNetworkReply* m_syncReply;
    QNetworkConfigurationManager* m_netConfManager;
    QString m_lastSyncTimestamp;
    QString m_nextCursor;
    int m_searchRequestId;
    QSet<QString> m_downloadingAvatars;
    QList<QPair<QString, QString> > m_avatarDownloadQueue;
    void processAvatarDownloadQueue();

    struct AutoDownloadJob {
        QString mxcUrl;
        QString messageId;
        QString fileName;
        QString type;
        QString accountID;
        QString preferredExt;
        qint64 fileSize;
    };
    QList<AutoDownloadJob> m_autoDownloadQueue;
    QSet<QString> m_autoDownloadEnqueuedIds;
    QSet<QString> m_autoDownloadFailedIds;
    QString m_activeAutoDownloadMsgId;
    QString normalizeAutoDownloadKey(const QString &type) const;
    void finishAutoDownloadJob(const QString &messageId, bool succeeded);

    struct PendingBridgeChat {
        QString accountID;
        QString botUserId;
        QString botRoomId;
        QString identifier;
        QString avatar;
        QString commandUsed;
        QString pendingMsgId;
        qint64 sentTimestampMs;
        int pollCount;
        bool retriedWithPm;
        bool retriedFreshRoom;
        bool active;
        PendingBridgeChat() : sentTimestampMs(0), pollCount(0), retriedWithPm(false), retriedFreshRoom(false), active(false) {}
    };
    PendingBridgeChat m_pendingBridgeChat;
    QTimer *m_bridgePollTimer;

    struct PendingBridgeSearch {
        int requestId;
        QString accountID;
        QString botUserId;
        QString botRoomId;
        QString query;
        QString commandUsed;
        QString pendingMsgId;
        qint64 sentTimestampMs;
        int pollCount;
        bool retriedResolve;
        bool active;
        PendingBridgeSearch()
            : requestId(0), sentTimestampMs(0), pollCount(0),
              retriedResolve(false), active(false) {}
    };
    PendingBridgeSearch m_pendingBridgeSearch;
    QTimer *m_bridgeSearchTimer;

    struct PendingWaGroupSync {
        QStringList activeAccounts;
        QStringList targetBridges; // e.g. "whatsapp", "signal"
        QString currentBridge;
        QString currentBotUserId;
        QString botRoomId;
        QString pendingMsgId;
        qint64 sentTimestampMs;
        int pollCount;
        bool anyQueued;
        bool active;
        PendingWaGroupSync() : sentTimestampMs(0), pollCount(0), anyQueued(false), active(false) {}
    };
    PendingWaGroupSync m_pendingWaGroupSync;
    QTimer *m_waGroupSyncTimer;
    void startWaGroupSyncBeforeInitialSync(const QStringList &activeAccounts, const QStringList &targetBridges);
    void processNextBridgeGroupSync();

    QHash<QString, QString> m_contactDmRoomCache;
    QString m_lastBridgeSearchQuery;
    QSet<QString> m_lastBridgeSearchIds;
    QSet<QString> m_pendingProfileAvatarFetches;
    void fetchContactAvatarUrl(const QString &userId);

    qint64 m_lastThumbPruneMs;
    QString normalizePhoneE164(const QString &rawPhone) const;
    QString bridgeBotUserIdForAccount(const QString &accountID) const;
    QString bridgeBotRoomKeyForAccount(const QString &accountID) const;
    void sendBridgeBotCommand(const QString &botRoomId, const QString &commandText);
    void createBridgeBotRoom();
    void muteBridgeBotRoom(const QString &botRoomId);
    void markBridgeBotEventRead(const QString &botRoomId, const QString &eventId);
    void startBridgeSearch(const QString &accountID, const QString &query, int requestId);
    void createBridgeSearchBotRoom();
    void sendBridgeSearchCommand(const QString &botRoomId, const QString &commandText);

    QList<QVariantMap> m_forwardQueue;
    bool m_forwardInFlight;
    int m_forwardTotalCount;
    int m_forwardDoneCount;
    int m_forwardFailedCount;
    QString m_forwardWaitingDownloadMsgId;
    QVariantMap m_forwardActiveJob;
    QVariantList m_forwardTargets;
    QString resolveLocalMediaPathForForward(const QString &typeUpper, const QString &fileName,
                                            const QString &msgId, const QString &timestamp,
                                            const QString &mimeType) const;
    QVariantMap buildOptimisticPendingMsg(const QString &pendingId, const QString &accountID,
                                          const QString &chatID, const QString &type,
                                          const QString &text, const QString &localPath = "",
                                          double lat = 0.0, double lon = 0.0,
                                          const QString &locLabel = "");

};

#endif // DATABASE_HPP
