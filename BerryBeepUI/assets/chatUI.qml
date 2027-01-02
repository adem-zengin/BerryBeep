import bb.cascades 1.4
import bb.system 1.2
import bb.device 1.4



Page {
    id: chatPage
    property TabbedPane mainRef
    property string accountID
    property string chatID
    property string chatTitle
    property string chatType
    property string replyToMessageID:""
    property string replyMessage:""
    property string replyAttachImgUrl:""
    property bool replyAttachVisible:false
    property real replyAttachWidth
    property real replyAttachHeight
    property real replyAttachRatio:1.0
    property string replySender
    property bool readOnly
    property bool isReplying:false
    property int unreadCount
    property real startX: 0
    property real startY: 0
    property bool isEmojiPickerVisible: false
    property string targetMessageID: ""
    property bool isSearchMode: false // Arama modunu tutan bayrak
    property bool isSelectionMode: false
    property variant selectedMsgMap: ({})
    property int selectedMsgCount: 0
    property variant pendingForwardIds: []
    property bool localForwardInFlight: false
    property variant forwardPageInstance: null
    property bool isReactionsDrawerVisible: false
    property string activeReactionsMsgId: ""
    property int reactionsTotalCount: 0
    property string activeReactionFilter: ""
    property variant allReactionDetailItems: []
    property string attachUrl:""
    property bool attachSending:false
    property string attachFileSizeStr
    property string attachExtension
    property string attachFileName
    property string sendButtonUrl:"asset:///images/ic_microphone.png"
    property bool hasInputText: false
    property bool isRecordingVoice: false
    property string voiceRecordTime: "0:00"
    property variant attachImageSize
    property string attachFileType
    
    //Load more button
    property int messageOffset: 0
    property int pageLimit: 25
    property bool hasMoreMessages: true
    
    // --- TEMA DEĞİŞKENLERİ ---
    property string primaryColor: "#444444"
    property string chatBgColor: "#f0f0f0"
    property string bubbleColor: "#d8fdd2"
    property variant cBubble: Color.create("#d8fdd2")
    property variant cBubbleDark15: Color.create("#c9eec3")
    property variant cBubbleDark12: Color.create("#ccf1c6")
    property variant cIncomingBubble: Color.White
    property variant cIncomingInnerBg: Color.create("#f6f5f3")
    property variant cIncomingLinkBg: Color.create("#f0efed")
    property variant cPrimaryDark90: Color.create("#333333")
    property variant cPrimaryDark50: Color.create("#333333")
    property variant cHeaderBg: Color.create("#f5f5f5")
    property variant cHeaderText: Color.create("#444444")
    property variant senderPalette: [
        Color.create("#D32F2F"), // Red
        Color.create("#1565C0"), // Blue
        Color.create("#2E7D32"), // Green
        Color.create("#7B1FA2"), // Purple
        Color.create("#F57F17"), // Gold
        Color.create("#00838F"), // Cyan
        Color.create("#C2185B"), // Magenta
        Color.create("#5D4037")  // Brown
    ]
    property string pendingDeleteChatId: ""
    property string pendingDeleteMsgId: ""

    function getSenderColor(name) {
        if (!name || name === "") return cPrimaryDark90;
        var s = ("" + name).toLowerCase().trim();
        var hash = 5381;
        for (var i = 0; i < s.length; i++) {
            hash = ((hash << 5) + hash + s.charCodeAt(i)) & 0x7fffffff;
        }
        return senderPalette[hash % senderPalette.length];
    }

    function updateCachedColors() {
        cBubble = Color.create(bubbleColor);
        cBubbleDark15 = Color.create(darkenColor(bubbleColor, 15));
        cBubbleDark12 = Color.create(darkenColor(bubbleColor, 12));
        cIncomingBubble = isDark ? Color.create("#282828") : Color.White;
        cIncomingInnerBg = isDark ? Color.create("#202020") : Color.create("#f6f5f3");
        cIncomingLinkBg = isDark ? Color.create("#202020") : Color.create("#f0efed");
        cPrimaryDark90 = isDark ? Color.create(primaryColor) : Color.create(darkenColor(primaryColor, 50));
        cPrimaryDark50 = isDark ? Color.create(primaryColor) : Color.create(darkenColor(primaryColor, 30));
        cHeaderBg = isDark ? Color.create("#282828") : Color.create("#f5f5f5");
        cHeaderText = isDark ? Color.White : Color.create("#444444");
        senderPalette = isDark ? [
            Color.create("#FF6E6E"), // Red
            Color.create("#5CAEFF"), // Blue
            Color.create("#4EE08A"), // Green
            Color.create("#C880FF"), // Purple
            Color.create("#FFD54F"), // Gold
            Color.create("#26E6D6"), // Cyan
            Color.create("#FF70B8"), // Pink
            Color.create("#D7A86E")  // Sand
        ] : [
            Color.create("#D32F2F"), // Red
            Color.create("#1565C0"), // Blue
            Color.create("#2E7D32"), // Green
            Color.create("#7B1FA2"), // Purple
            Color.create("#F57F17"), // Gold
            Color.create("#00838F"), // Cyan
            Color.create("#C2185B"), // Magenta
            Color.create("#5D4037")  // Brown
        ];
    }

    onBubbleColorChanged: updateCachedColors()
    onPrimaryColorChanged: updateCachedColors()
    onIsDarkChanged: updateCachedColors()

    function openMessageInfoPage() {
        var infoPage = infoPageDefinition.createObject();
        navigationPane.push(infoPage);
    }

    function openEmojiPickerForMessage(cID, mID) {
        var emPage = emPageDefinition.createObject();
        emPage.chatID = cID;
        emPage.msgID = mID;
        emPage.nPane = navigationPane;
        emPage.primaryColor = chatPage.primaryColor;
        emPage.bubbleColor = chatPage.bubbleColor;
        navigationPane.push(emPage);
    }

    function confirmDeleteMessage(cID, mID, isSenderFlag) {
        pendingDeleteChatId = cID;
        pendingDeleteMsgId = mID;
        deleteConfirmDialog.confirmButton.enabled = isSenderFlag;
        deleteConfirmDialog.show();
    }
    property variant datObject :dat
    property variant requestedStickers: ({})

    function autoDownloadSticker(msg) {
        if (!msg || !msg.id) return;
        if (msg.hasLinkPreview && msg.linkUrl) {
            var lowUrl = msg.linkUrl.toLowerCase();
            var isRichSite = (lowUrl.indexOf("youtube.com") !== -1 || lowUrl.indexOf("youtu.be") !== -1 || lowUrl.indexOf("x.com/") !== -1 || lowUrl.indexOf("twitter.com/") !== -1 || lowUrl.indexOf("facebook.com") !== -1 || lowUrl.indexOf("fb.watch") !== -1 || lowUrl.indexOf("instagram.com") !== -1);
            var noLocalImg = (!msg.linkPreviewImage || msg.linkPreviewImage === "");
            var needsLp = (msg.linkNeedsUpgrade === true) || (!msg.linkTitle || msg.linkTitle === "") || (noLocalImg && ((msg.linkImageUrl && msg.linkImageUrl !== "") || isRichSite));
            if (needsLp && !requestedStickers["lp_" + msg.id]) {
                requestedStickers["lp_" + msg.id] = true;
                dat.fetchLinkPreview(msg.id, msg.linkUrl);
            }
        }
        if (msg.localImagePath && msg.localImagePath !== "") return;
        if (requestedStickers[msg.id]) return;
        if (msg.type === "LOCATION" && (msg.locLat || msg.locLon)) {
            requestedStickers[msg.id] = true;
            dat.downloadLocationMap(msg.id, msg.locLat, msg.locLon);
            return;
        }
        if (msg.mxcUrl && msg.type && msg.type !== "TEXT") {
            var fSize = msg.fileSize ? msg.fileSize : 0;
            if (dat.shouldAutoDownload(chatPage.accountID, msg.type, fSize)) {
                requestedStickers[msg.id] = true;
                msg.isDownloading = true;
                msg.downloadProgress = msg.downloadProgress ? msg.downloadProgress : 0;
                // Update model item if already inserted
                for (var mi = 0; mi < messageModel.size(); mi++) {
                    var mItem = messageModel.value(mi);
                    if (mItem && mItem.id === msg.id) {
                        mItem.isDownloading = true;
                        messageModel.replace(mi, mItem);
                        break;
                    }
                }
                dat.enqueueAutoDownload(msg.mxcUrl, msg.id, msg.fileName || "", msg.type, chatPage.accountID, msg.extension || "", fSize);
            }
        }
    }
    property variant appObject :app
    property alias chatPage:chatPage
    property alias eCont: editCont
    property alias eLabel: editLabel
    property alias iField: inputField
    property bool isEditing: false
    property string editMsgID:""
    property alias atButton: attachButton
    
    property bool isDark: app.darkMode
    property bool disableTrackpadFocus
    property string avatarUrl
    property string avatarInitial
    property string avatarColor
    property bool emojiPickerLoaded: false

    resizeBehavior: PageResizeBehavior.Resize
    
    onIsEmojiPickerVisibleChanged: {
        if (isEmojiPickerVisible) {
            if (!emojiPickerLoaded) {
                emojiPickerLoaded = true;
                categoryBar.activeCategory = "Recent";
                filterByCategory("Recent");
            }
            if (messageModel.size() > 0) {
                // Çekmece açıldıysa ve mesaj varsa listeyi en alta kaydır
                listView.scrollToItem([messageModel.size() - 1], ScrollAnimation.Default);
            }
        }
    }
    
    
    actionBarVisibility: ChromeVisibility.Hidden
    
    // HEX rengi belirtilen miktar kadar koyulaştıran fonksiyon
    function darkenColor(hexStr, amount) {
        if (!hexStr || hexStr.indexOf("#") !== 0) return "#333333"; // Güvenlifallback
        var num = parseInt(hexStr.replace("#", ""), 16);
        var r = Math.max(0, (num >> 16) - amount);
        var g = Math.max(0, ((num >> 8) & 0x00FF) - amount);
        var b = Math.max(0, (num & 0x0000FF) - amount);
        return "#" + ((1 << 24) + (r << 16) + (g << 8) + b).toString(16).slice(1);
    }
    
    function loadMoreMessages() {
        if (!hasMoreMessages) return;
        
        // 1. Yeni ofset değerini hesapla
        var nextOffset = messageOffset + pageLimit;
        
        // 2. C++ katmanından offset ile mesajları iste 
        var olderMessages = dat.getMessagesForChat(accountID, chatID, "", pageLimit, nextOffset);
        
        if (!olderMessages || olderMessages.length === 0) {
            if (dat.hasMoreServerMessages(chatID)) {
                console.log("[CHAT-UI] Local DB exhausted, fetching older messages from Matrix server...");
                dat.fetchOlderMessages(accountID, chatID);
                return;
            }
            hasMoreMessages = false;
            removeLoadMoreButton();
            return;
        }
        
        messageOffset = nextOffset;
        
        // 3. Geçici olarak Load More butonunu kaldır
        removeLoadMoreButton();
        
        // 4. Gelen eski mesajları listenin BAŞINA (kronolojik sırayla) ekle
        for (var i = 0; i < olderMessages.length; i++) {
            messageModel.insert(0, olderMessages[i]);
            autoDownloadSticker(olderMessages[i]);
        }
        
        // 5. Hala çekilecek mesaj varsa (yerelde veya sunucuda) Load More butonunu tekrar başa koy
        if (olderMessages.length >= pageLimit || dat.hasMoreServerMessages(chatID)) {
            ensureLoadMoreButton();
        } else {
            hasMoreMessages = false;
        }
    }

    function handleOlderMessagesReady(roomId, count, hasMore) {
        if (roomId !== chatID) return;
        console.log("[CHAT-UI] Older server messages ready for", roomId, "count:", count, "hasMore:", hasMore);
        if (count > 0) {
            // Re-query local DB starting after currently loaded messages
            var existingCount = 0;
            for (var m = 0; m < messageModel.size(); m++) {
                var it = messageModel.value(m);
                if (it && !it.isHeader && !it.isLoadMore && it.id && it.id.toString().indexOf("pending_") !== 0) {
                    existingCount++;
                }
            }
            var olderMessages = dat.getMessagesForChat(accountID, chatID, "", pageLimit, existingCount);
            if (olderMessages && olderMessages.length > 0) {
                removeLoadMoreButton();
                for (var i = 0; i < olderMessages.length; i++) {
                    messageModel.insert(0, olderMessages[i]);
                    autoDownloadSticker(olderMessages[i]);
                }
                messageOffset = existingCount;
                if (olderMessages.length >= pageLimit || hasMore) {
                    ensureLoadMoreButton();
                } else {
                    hasMoreMessages = false;
                }
                return;
            }
        }
        if (!hasMore) {
            hasMoreMessages = false;
            removeLoadMoreButton();
        }
    }
    
    // Load More butonunu modele ekleyen yardımcı fonksiyon
    function ensureLoadMoreButton() {
        // Çift eklemeyi önlemek için kontrol et
        if (messageModel.size() > 0 && messageModel.data([0]).isLoadMore) {
            return;
        }
        
        // Eski mesajlar üste geleceği için 0. indekse ekliyoruz
        // (Eğer listenin en altına eklemek isterseniz append kullanabilirsiniz)
        messageModel.insert(0, {
                "isLoadMore": true,
                "isHeader": false
        });
    }
    
    function removeLoadMoreButton() {
        if (messageModel.size() > 0 && messageModel.data([0]).isLoadMore) {
            messageModel.removeAt(0);
        }
    }
    
    // Beeper / Matrix sunucusuna gidecek Markdown dönüşümü
    function formatToOutgoingMarkdown(text) {
        if (!text) return "";
        
        var raw = text;
        var protectedBlocks = [];
        
        // 1. Çoklu satır kod bloklarını koru ve yeni satır birikmelerini temizle
        raw = raw.replace(/```([\s\S]*?)```/g, function(match, innerContent) {
                // Baştaki ve sondaki tüm \r ve \n karakterlerini tamamen temizle (ES5 Regex)
                var cleanCode = innerContent.replace(/^[\r\n]+|[\r\n]+$/g, "");
                
                // Tam olarak 1 adet açılış ve 1 adet kapanış satırı ile paketle
                var formattedCodeBlock = "```\n" + cleanCode + "\n```";
                
                protectedBlocks.push(formattedCodeBlock);
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });
        
        // 2. Tekli satır (inline) kod bloklarını koru (`kod`)
        raw = raw.replace(/`([^`\n]+)`/g, function(match) {
                protectedBlocks.push(match);
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });

        // 3. URL / Link yapısını koru
        var urlRegex = /(https?:\/\/[^\s]+|www\.[^\s]+)/gi;
        raw = raw.replace(urlRegex, function(match) {
                protectedBlocks.push(match);
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });
        
        // 4. Kalın dönüşümü: *metin* -> **metin**
        raw = raw.replace(/\*([^\*\n]+)\*/g, '**$1**');
        
        // 5. İtalik dönüşümü: _metin_ -> *metin*
        raw = raw.replace(/_([^\_\n]+)_/g, '*$1*');
        
        // 6. Korumaya alınan yapıları geri yükle
        raw = raw.replace(/@@PROTECTED_(\d+)@@/g, function(match, index) {
                return protectedBlocks[parseInt(index)];
        });
        
        return raw;
    }
    
    // Ekranda Optimistic UI baloncuğunda görünecek HTML dönüşümü
    function formatToHtml(text) {
        if (!text) return "";
        
        var protectedBlocks = [];
        var raw = text;
        
        // 1. Çoklu satır kod bloklarını koru (```kod```)
        raw = raw.replace(/```([\s\S]*?)```/g, function(match, codeContent) {
                protectedBlocks.push({ type: "code_multi", content: codeContent });
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });
        
        // 2. Tekli satır (inline) kod bloklarını koru (`kod`)
        raw = raw.replace(/`([^`\n]+)`/g, function(match, codeContent) {
                protectedBlocks.push({ type: "code_single", content: codeContent });
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });

        // 3. URL/Link yapılarını koru (İçindeki _ veya * karakterlerinin bozulmaması için)
        var urlRegex = /(https?:\/\/[^\s]+|www\.[^\s]+)/gi;
        raw = raw.replace(urlRegex, function(match) {
                protectedBlocks.push({ type: "url", content: match });
                return "@@PROTECTED_" + (protectedBlocks.length - 1) + "@@";
        });
        
        // 4. Genel HTML Karakterlerini Escape Et
        var formatted = raw.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        
        // 5. Üstü Çizili (Markdown ~metin~ ve escaped <del>/<s> etiketleri)
        formatted = formatted.replace(/~([^~\n]+)~/g, '<span style="text-decoration: line-through;">$1</span>');
        formatted = formatted.replace(/&lt;del[^&]*&gt;(.*?)&lt;\/del&gt;/gi, '<span style="text-decoration: line-through;">$1</span>');
        formatted = formatted.replace(/&lt;s[^&]*&gt;(.*?)&lt;\/s&gt;/gi, '<span style="text-decoration: line-through;">$1</span>');
        
        // 6. Kalın ve İtalik
        formatted = formatted.replace(/\*([^\*\n]+)\*/g, '<b>$1</b>');
        formatted = formatted.replace(/_([^\_\n]+)_/g, '<i>$1</i>');
        
        // 7. Satır atlamaları
        formatted = formatted.replace(/\n/g, "<br/>");
        
        // 8. Korumaya alınan yapıları güvenli HTML olarak geri yükle
        formatted = formatted.replace(/@@PROTECTED_(\d+)@@/g, function(match, index) {
                var item = protectedBlocks[parseInt(index)];
                var safeContent = item.content.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
                
                if (item.type === "code_multi") {
                    return '<span style="font-family:monospace;">' + safeContent.replace(/\n/g, "<br/>") + '</span>';
                } else if (item.type === "code_single") {
                    return '<span style="font-family:monospace; background-color:rgba(0,0,0,0.12);">' + safeContent + '</span>';
                }
                return safeContent; // URL
        });
        
        return formatted;
    }
    
    function normalizeForMatching(str) {
        if (!str) return "";
        var cleaned = str;
        
        // 1. Satır sonları ve <br/> etiketlerini boşluğa çevir (Eşleşme kopmalarını önler)
        cleaned = cleaned.replace(/<br\s*\/?>/gi, " ").replace(/\r?\n/g, " ");
        
        // 2. Tüm HTML etiketlerini temizle
        cleaned = cleaned.replace(/<[^>]+>/g, "");
        
        // 3. HTML Entity'lerini çöz
        cleaned = cleaned.replace(/&amp;/g, "&")
        .replace(/&lt;/g, "<")
        .replace(/&gt;/g, ">")
        .replace(/&quot;/g, "\"")
        .replace(/&#39;/g, "'");
        
        // 4. Biçimlendirme karakterlerini temizle (*, _, ~, `)
        cleaned = cleaned.replace(/[\*\_\~\`]/g, "");
        
        // 5. Arda arda gelen boşlukları teke indir ve küçük harfe çevir
        return cleaned.replace(/\s+/g, " ").trim().toLowerCase();
    }
    
    function handleDbUpdate() {
        console.log("[CHAT-UI] Dynamic variable dbUpdateTrigger changed! Checking for relevance...");
        if (!accountID || !chatID) return;
        
        var newMessages = dat.getMessagesForChat(accountID, chatID, "", pageLimit, messageOffset);
        if (!newMessages || newMessages.length === 0) {
            if (messageModel.size() > 0) loadMessages();
            return;
        }
        
        var hasChanges = false; // Değişim takip bayrağı
        var fetchedMap = {};
        for (var i = 0; i < newMessages.length; i++) {
            var nm = newMessages[i];
            if (nm && nm.id) {
                fetchedMap[nm.id] = nm;
            }
        }
        
        var hasDeletedMessage = false;
        var pendingIndexes = [];
        var existingIdSet = {};
        var existingRealCount = 0;
        
        // =========================================================
        // AŞAMA 1: MEVCUT VE GEÇİCİ MESAJLARI KONTROL ET
        // =========================================================
        for (var m = 0; m < messageModel.size(); m++) {
            var modelItem = messageModel.value(m);
            if (!modelItem || modelItem.isHeader || !modelItem.id) continue;
            
            if (modelItem.id.toString().indexOf("pending_") === 0) {
                pendingIndexes.push(m);
                continue; 
            }
            existingIdSet[modelItem.id] = true;
            existingRealCount++;
            
            var dbItem = fetchedMap[modelItem.id];
            
            if (!dbItem) {
                if (m > messageModel.size() - 20) {
                    console.log("[CHAT-UI] Message deletion detected for Msg ID:", modelItem.id);
                    hasDeletedMessage = true;
                    //hasChanges = true; // 1. Değişim: Silinme tespit edildi
                }
            } else {
                var dbReactions = dbItem.reactionsText ? dbItem.reactionsText : "";
                var modelReactions = modelItem.reactionsText ? modelItem.reactionsText : "";
                var dbMyReaction = dbItem.myReaction ? dbItem.myReaction : "";
                var modelMyReaction = modelItem.myReaction ? modelItem.myReaction : "";
                var dbText = dbItem.text ? dbItem.text : "";
                var modelText = modelItem.text ? modelItem.text : "";
                var dbSeen = dbItem.isSeen === true;
                var modelSeen = modelItem.isSeen === true;
                var dbDelivered = dbItem.isDelivered === true;
                var modelDelivered = modelItem.isDelivered === true;
                var dbType = dbItem.type ? dbItem.type : "";
                var modelType = modelItem.type ? modelItem.type : "";
                var dbEdited = dbItem.isEdited === true;
                var modelEdited = modelItem.isEdited === true;
                
                if (dbReactions !== modelReactions || dbMyReaction !== modelMyReaction || dbText !== modelText || dbSeen !== modelSeen || dbDelivered !== modelDelivered || dbType !== modelType || dbEdited !== modelEdited) {
                    dbItem.isDownloading = modelItem.isDownloading;
                    dbItem.downloadProgress = modelItem.downloadProgress;
                    dbItem.localImagePath = modelItem.localImagePath;
                    dbItem.thumbImagePath = modelItem.thumbImagePath;
                    messageModel.replace(m, dbItem);
                    //hasChanges = true; // 2. Değişim: Mesaj içeriği/reaksiyon güncellendi
                }
            }
        }
        
        // =========================================================
        // AŞAMA 2: YENİ MESAJLARI EKLE & GEÇİCİLERİ GERÇEĞE ÇEVİR
        // =========================================================
        var lastMsgIdInModel = null;
        var lastDateHeader = "";
        
        for (var k = messageModel.size() - 1; k >= 0; k--) {
            var item = messageModel.value(k);
            if (item.isHeader && lastDateHeader === "") {
                lastDateHeader = item.headerText;
            } else if (!item.isHeader && item.id && item.id.toString().indexOf("pending_") !== 0 && !lastMsgIdInModel) {
                lastMsgIdInModel = item.id;
            }
            if (lastMsgIdInModel && lastDateHeader !== "") break;
        }
        
        var lastIndexInDb = -1;
        for (var j = 0; j < newMessages.length; j++) {
            if (newMessages[j].id === lastMsgIdInModel) {
                lastIndexInDb = j;
                break;
            }
        }
        
        if (hasDeletedMessage || (lastMsgIdInModel !== null && lastIndexInDb === -1)) {
            console.log("[CHAT-UI] Deletion or structural change. Doing full reload. db:", newMessages.length, "model:", existingRealCount);
            loadMessages();
            return;
        }
        // If DB gained older history for this chat:
        // - When the initial page wasn't full yet (e.g. only 1-3 messages from initial /sync before fetchRoomMessages arrived),
        //   reload immediately so the full 25 messages appear without needing to exit and re-enter the chat!
        // - When a full page is already displayed, avoid jumping the scroll position and just ensure Load More is shown.
        if (newMessages.length > existingRealCount && lastIndexInDb === 0) {
            if (existingRealCount < pageLimit) {
                console.log("[CHAT-UI] Initial room history arrived (" + existingRealCount + " -> " + newMessages.length + "), reloading view.");
                loadMessages();
            } else {
                ensureLoadMoreButton();
            }
            return;
        }
        
        if (lastIndexInDb > 0) {
            var batchedNewMessages = [];
            
            for (var index = lastIndexInDb - 1; index >= 0; index--) {
                var newMsg = newMessages[index];
                if (newMsg && newMsg.id && existingIdSet[newMsg.id]) {
                    continue; // Already in model (e.g. replaced in-place by handleMessageDelivered)
                }
                var matchedPendingIndex = -1;
                
                if (newMsg.isSender) {
                    // Veritabanından gelen metnin HTML etiketlerini soyup ham halini alıyoruz
                    var newNormText = normalizeForMatching(newMsg.text);
                    
                    for (var p = 0; p < pendingIndexes.length; p++) {
                        var pIdx = pendingIndexes[p];
                        var pItem = messageModel.value(pIdx);
                        
                        // Bekleyen mesajın da HTML etiketlerini soyuyoruz
                        var pNormText = normalizeForMatching(pItem.text);
                        
                        // === YENİ EŞLEŞME KONTROLÜ ===
                        var sameLink = (pItem.linkUrl && newMsg.linkUrl && pItem.linkUrl === newMsg.linkUrl);
                        if (sameLink || pNormText === newNormText) {
                            // 1. Durum: Link URL eşleşti
                            // 2. Durum: Metin var ve aynı (Örn: "Merhaba")
                            // 3. Durum: Metin boş (Sadece attachment) ama mesaj Tipleri (IMAGE, VIDEO, AUDIO) aynı!
                            if (sameLink || pNormText.length > 0 || pItem.type === newMsg.type) {
                                matchedPendingIndex = pIdx;
                                pendingIndexes.splice(p, 1); // Eşleşeni listeden çıkar
                                break;
                            }
                        }
                    }
                }
                
                if (matchedPendingIndex !== -1) {
                    var oldPending = messageModel.value(matchedPendingIndex);
                    if (oldPending && oldPending.id && mainRef && typeof mainRef.removeActiveUpload === "function") {
                        mainRef.removeActiveUpload(oldPending.id);
                    }
                    if ((!newMsg.localImagePath || newMsg.localImagePath === "") && oldPending && oldPending.localImagePath) {
                        newMsg.localImagePath = oldPending.localImagePath;
                        newMsg.thumbImagePath = oldPending.thumbImagePath ? oldPending.thumbImagePath : oldPending.localImagePath;
                    }
                    messageModel.replace(matchedPendingIndex, newMsg);
                    hasChanges = true; // Bekleyen mesaj gerçek veritabanı mesajına dönüştü
                } else {
                    if (newMsg.dateHeader && newMsg.dateHeader !== lastDateHeader) {
                        batchedNewMessages.push({
                                "isHeader": true, 
                                "headerText": newMsg.dateHeader
                        });
                    lastDateHeader = newMsg.dateHeader;
                    }
                    batchedNewMessages.push(newMsg);
                }
            }
            
            if (batchedNewMessages.length > 0) {
                messageModel.append(batchedNewMessages);
                for (var bi = 0; bi < batchedNewMessages.length; bi++) {
                    autoDownloadSticker(batchedNewMessages[bi]);
                }
                listView.scrollToItem([messageModel.size() - 1], ScrollAnimation.Default);
                hasChanges = true; // Yeni mesaj eklendi
            }
        }
        
        // --- SONUÇ: Yalnızca değişiklik varsa Okundu İşaretle ---
        if (hasChanges) {
            console.log("[CHAT-UI] Message changes detected. Marking chat as read.");
            dat.markChatAsRead(accountID, chatID);
        }
    }
    function handleMessageDelivered(pendingMsgId, realEventId) {
        if (!pendingMsgId || !realEventId) return;
        if (mainRef && typeof mainRef.removeActiveUpload === "function") {
            mainRef.removeActiveUpload(pendingMsgId);
        }
        var alreadyHasReal = false;
        for (var j = messageModel.size() - 1; j >= 0; j--) {
            var it = messageModel.value(j);
            if (it && it.id === realEventId) {
                alreadyHasReal = true;
                break;
            }
        }
        for (var i = messageModel.size() - 1; i >= 0; i--) {
            var item = messageModel.value(i);
            if (item && item.id === pendingMsgId) {
                if (alreadyHasReal) {
                    messageModel.removeAt(i);
                    console.log("[CHAT-UI] Removed duplicate pending message (real already present):", pendingMsgId);
                } else {
                    item.id = realEventId;
                    item.isPending = false;
                    item.isDownloading = false;
                    item.downloadProgress = 0;
                    messageModel.replace(i, item);
                    console.log("[CHAT-UI] Replaced pending message in-place:", pendingMsgId, "->", realEventId);
                }
                break;
            }
        }
    }
    function handleDownloadFailed(messageId, errorMsg) {
        console.log("[CHAT-UI] Download failed for " + messageId + ": " + errorMsg);
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item && item.id === messageId) {
                item.isDownloading = false;
                item.downloadProgress = 0;
                messageModel.replace(i, item);
                break;
            }
        }
        downloadErrorToast.body = errorMsg ? errorMsg : "Download failed";
        downloadErrorToast.show();
    }
    function handleImageDownloaded(messageId, localPath) {
        console.log("[CHAT-UI] Image downloaded signal received for " + messageId);
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item.id === messageId) {
                // Update item with localImagePath and cached thumbnail
                item.localImagePath = localPath;
                item.thumbImagePath = (item.type === "IMAGE") ? dat.getThumbPathForImage(localPath, messageId) : "";
                item.isDownloading = false;
                item.downloadProgress = 0;
                messageModel.replace(i, item);
                break;
            }
        }
        
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item.linkedMessageID === messageId) {
                // Update item with cached thumbnail for reply preview
                item.mentionImgLocalUrl = dat.getThumbPathForImage(localPath, messageId);
                messageModel.replace(i, item);
            }
        }
    }
    
    function handleDownloadProgress(messageId, progress) {
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item.id === messageId) {
                item.downloadProgress = progress;
                item.isDownloading = true;
                messageModel.replace(i, item);
                break;
            }
        }
    }
    
    function handleVoiceRecordTick(durText) {
        chatPage.voiceRecordTime = durText;
    }

    function handleLinkPreviewReady(messageId, preview) {
        if (!messageId || !preview) return;
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (!item) continue;
            if (item.id === messageId) {
                item.hasLinkPreview = true;
                if (preview.url) item.linkUrl = preview.url;
                if (preview.title) item.linkTitle = preview.title;
                if (preview.description !== undefined) item.linkDescription = preview.description;
                if (preview.siteName) item.linkSiteName = preview.siteName;
                if (preview.domain) item.linkDomain = preview.domain;
                if (preview.localImage) item.linkPreviewImage = preview.localImage;
                messageModel.replace(i, item);
            } else if (item.linkedMessageID === messageId) {
                var t = preview.title ? preview.title : (preview.domain ? preview.domain : "");
                if (t !== "") item.mentionText = "🔗 " + t;
                if (preview.localImage) {
                    item.isMentionImg = true;
                    item.mentionImgRatio = 1.0;
                    item.mentionImgLocalUrl = preview.localImage;
                }
                messageModel.replace(i, item);
            }
        }
    }

    function cleanup() {
        console.log("[CHAT-UI] Cleaning up chatUI...");
        if (isRecordingVoice) {
            isRecordingVoice = false;
            dat.cancelVoiceRecording();
        }
        app.dbUpdateTriggerChanged.disconnect(chatPage.handleDbUpdate);
        dat.imageDownloaded.disconnect(chatPage.handleImageDownloaded);
        dat.downloadFailed.disconnect(chatPage.handleDownloadFailed);
        dat.downloadProgress.disconnect(chatPage.handleDownloadProgress);
        dat.messageDelivered.disconnect(chatPage.handleMessageDelivered);
        dat.olderMessagesReady.disconnect(chatPage.handleOlderMessagesReady);
        dat.voiceRecordTick.disconnect(chatPage.handleVoiceRecordTick);
        dat.linkPreviewReady.disconnect(chatPage.handleLinkPreviewReady);
        dat.chatReadOnlyChanged.disconnect(chatPage.handleChatReadOnlyChanged);
        dat.pendingMessageCreated.disconnect(chatPage.handlePendingMessageCreated);
        dat.avatarDownloaded.disconnect(chatPage.handleAvatarDownloaded);
        dat.forwardCompleted.disconnect(chatPage.handleForwardCompleted);
        dat.forwardFailed.disconnect(chatPage.handleForwardFailed);
    }

    function handlePendingMessageCreated(pendingMsgId, pendingMsg) {
        if (!pendingMsg || pendingMsg.chatID !== chatPage.chatID || pendingMsg.accountID !== chatPage.accountID) return;
        for (var i = messageModel.size() - 1; i >= 0; i--) {
            var it = messageModel.value(i);
            if (it && it.id === pendingMsgId) return;
        }
        messageModel.append(pendingMsg);
        listView.scrollToItem([ messageModel.size() - 1 ], ScrollAnimation.Default);
    }

    function enterSelectionMode(initialMsgId) {
        chatPage.isSelectionMode = true;
        chatPage.isEmojiPickerVisible = false;
        chatPage.isReplying = false;
        chatPage.isEditing = false;
        chatPage.selectedMsgMap = {};
        chatPage.selectedMsgCount = 0;
        if (initialMsgId && initialMsgId !== "") {
            toggleMessageSelection(initialMsgId);
        }
    }

    function exitSelectionMode() {
        chatPage.isSelectionMode = false;
        chatPage.selectedMsgMap = {};
        chatPage.selectedMsgCount = 0;
        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item && item.isSelected === true) {
                item.isSelected = false;
                messageModel.replace(i, item);
            }
        }
    }

    function toggleMessageSelection(msgId) {
        if (!msgId || msgId === "") return;
        var map = chatPage.selectedMsgMap;
        var nowSelected = !map[msgId];
        if (nowSelected) {
            map[msgId] = true;
        } else {
            delete map[msgId];
        }
        chatPage.selectedMsgMap = map;

        var cnt = 0;
        for (var k in map) {
            if (map.hasOwnProperty(k) && map[k]) cnt++;
        }
        chatPage.selectedMsgCount = cnt;

        for (var i = 0; i < messageModel.size(); i++) {
            var item = messageModel.value(i);
            if (item && item.id === msgId) {
                item.isSelected = nowSelected;
                messageModel.replace(i, item);
                break;
            }
        }
    }

    function openForwardPicker(msgIds) {
        if (!msgIds || msgIds.length === 0) return;
        chatPage.pendingForwardIds = msgIds;
        if (!chatPage.forwardPageInstance) {
            var fp = forwardSheetDefinition.createObject(forwardSheet);
            fp.datObject = dat;
            fp.mainRef = chatPage.mainRef;
            fp.targetsConfirmed.connect(chatPage.handleForwardTargetsConfirmed);
            fp.cancelled.connect(chatPage.handleForwardCancelled);
            chatPage.forwardPageInstance = fp;
            forwardSheet.content = fp;
        }
        chatPage.forwardPageInstance.resetAndOpen(msgIds.length);
        forwardSheet.open();
    }

    function openForwardForSelected() {
        var ids = [];
        var map = chatPage.selectedMsgMap;
        for (var k in map) {
            if (map.hasOwnProperty(k) && map[k]) {
                ids.push(k);
            }
        }
        if (ids.length > 0) {
            openForwardPicker(ids);
        }
    }

    function handleForwardTargetsConfirmed(targets) {
        forwardSheet.close();
        if (!targets || targets.length === 0 || !chatPage.pendingForwardIds || chatPage.pendingForwardIds.length === 0) {
            return;
        }
        var idsToForward = chatPage.pendingForwardIds;
        if (chatPage.isSelectionMode) {
            exitSelectionMode();
        }
        if (targets.length === 1) {
            var singleTarget = targets[0];
            var sameChat = (singleTarget.chatID === chatPage.chatID && singleTarget.accountID === chatPage.accountID);
            if (!sameChat && chatPage.mainRef && typeof chatPage.mainRef.navigateToChat === "function") {
                chatPage.mainRef.navigateToChat(singleTarget.accountID, singleTarget.chatID);
            }
            dat.forwardMessages(idsToForward, targets);
        } else {
            chatPage.localForwardInFlight = true;
            downloadErrorToast.body = "Forwarding to " + targets.length + " chats...";
            downloadErrorToast.show();
            dat.forwardMessages(idsToForward, targets);
        }
    }

    function handleForwardCancelled() {
        forwardSheet.close();
    }

    function handleForwardCompleted(sentCount, failedCount, targets) {
        if (!chatPage.localForwardInFlight) return;
        chatPage.localForwardInFlight = false;
        if (chatPage.isSelectionMode) {
            exitSelectionMode();
        }
        if (!targets || targets.length === 0) return;

        if (targets.length === 1) {
            var singleTarget = targets[0];
            downloadErrorToast.body = failedCount > 0
                ? ("Forwarded " + sentCount + " (" + failedCount + " failed) to " + singleTarget.title)
                : ("Forwarded to " + singleTarget.title);
            downloadErrorToast.show();
            if (chatPage.mainRef && typeof chatPage.mainRef.navigateToChat === "function") {
                chatPage.mainRef.navigateToChat(singleTarget.accountID, singleTarget.chatID);
            }
        } else {
            downloadErrorToast.body = failedCount > 0
                ? ("Forwarded " + sentCount + " (" + failedCount + " failed) across " + targets.length + " chats")
                : ("Forwarded to " + targets.length + " chats");
            downloadErrorToast.show();
        }
    }

    function handleForwardFailed(error) {
        if (!chatPage.localForwardInFlight) return;
        chatPage.localForwardInFlight = false;
        downloadErrorToast.body = "Forward failed: " + error;
        downloadErrorToast.show();
    }

    function handleAvatarDownloaded(targetId, localUrl) {
        if (!targetId || !localUrl) return;
        if (!chatPage.isReactionsDrawerVisible) return;

        var items = chatPage.allReactionDetailItems || [];
        for (var i = 0; i < items.length; i++) {
            if (items[i] && items[i].participantID === targetId) {
                items[i].avatarUrl = localUrl;
            }
        }
        chatPage.allReactionDetailItems = items;

        for (var j = 0; j < reactionDetailsModel.size(); j++) {
            var row = reactionDetailsModel.value(j);
            if (row && row.participantID === targetId) {
                row.avatarUrl = localUrl;
                reactionDetailsModel.replace(j, row);
            }
        }
    }

    function openReactionsDrawer(msgId) {
        if (!msgId || msgId === "") return;
        var data = dat.getMessageReactionsDetails(chatPage.chatID, msgId);
        if (!data || !data.totalCount || data.totalCount <= 0) return;

        chatPage.isEmojiPickerVisible = false;
        inputField.loseFocus();

        chatPage.activeReactionsMsgId = msgId;
        chatPage.reactionsTotalCount = data.totalCount;
        chatPage.activeReactionFilter = "";
        chatPage.allReactionDetailItems = data.items ? data.items : [];
        var alreadyReacted = data.hasSelfReaction ? true : false;

        reactionChipsModel.clear();
        if (!chatPage.readOnly) {
            reactionChipsModel.append({
                "chipType": "add",
                "cleanKey": "",
                "label": "+",
                "count": 0,
                "selected": false,
                "disabled": alreadyReacted
            });
        }
        reactionChipsModel.append({
            "chipType": "all",
            "cleanKey": "",
            "label": "All " + data.totalCount,
            "count": data.totalCount,
            "selected": true,
            "disabled": false
        });
        var chips = data.chips ? data.chips : [];
        for (var i = 0; i < chips.length; i++) {
            reactionChipsModel.append({
                "chipType": "emoji",
                "cleanKey": chips[i].cleanKey,
                "label": chips[i].cleanKey + "  " + chips[i].count,
                "count": chips[i].count,
                "selected": false,
                "disabled": false
            });
        }

        applyReactionFilter("");
        chatPage.isReactionsDrawerVisible = true;
        reactionsSlideIn.play();
    }

    function applyReactionFilter(filterKey) {
        chatPage.activeReactionFilter = filterKey;
        for (var i = 0; i < reactionChipsModel.size(); i++) {
            var ch = reactionChipsModel.value(i);
            if (!ch || ch.chipType === "add") continue;
            var shouldSelect = (filterKey === "" && ch.chipType === "all") ||
                               (filterKey !== "" && ch.chipType === "emoji" && ch.cleanKey === filterKey);
            if (ch.selected !== shouldSelect) {
                ch.selected = shouldSelect;
                reactionChipsModel.replace(i, ch);
            }
        }

        reactionDetailsModel.clear();
        var items = chatPage.allReactionDetailItems || [];
        for (var j = 0; j < items.length; j++) {
            var it = items[j];
            if (filterKey === "" || it.cleanKey === filterKey) {
                reactionDetailsModel.append(it);
            }
        }
    }

    function closeReactionsDrawer() {
        chatPage.isReactionsDrawerVisible = false;
        chatPage.activeReactionsMsgId = "";
    }

    function handleChatReadOnlyChanged(targetChatID, isReadOnly) {
        if (targetChatID === chatPage.chatID) {
            chatPage.readOnly = isReadOnly;
            if (isReadOnly) {
                chatPage.isEmojiPickerVisible = false;
                chatPage.isReplying = false;
                chatPage.isEditing = false;
            }
        }
    }
    
    function filterByCategory(categoryName) {
        emojiPickerModel.clear();
        var emojiList = emojiManager.getEmojisForCategory(categoryName);
        if (emojiList) {
            for (var i = 0; i < emojiList.length; i++) {
                emojiPickerModel.append({ "category": categoryName, "emoji": emojiList[i] });
            }
        }
    }

    function refreshActiveEmojiCategory() {
        if (emojiPickerLoaded && categoryBar.activeCategory !== "") {
            filterByCategory(categoryBar.activeCategory);
        }
    }
  
    titleBar: TitleBar {
        kind: TitleBarKind.FreeForm
        scrollBehavior: TitleBarScrollBehavior.Sticky
        kindProperties: FreeFormTitleBarKindProperties {
            Container {
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                leftPadding: ui.sdu(2.0)
                rightPadding: ui.sdu(2.0)
                topMargin: ui.sdu(0.8)
                bottomMargin: ui.sdu(0.8)
                verticalAlignment: VerticalAlignment.Fill
                onTouch: {
                    // Sadece parmak ekrandan kalktığı an (Up) ve tek sefer tetiklenmesi için kontrol
                    if (event.isUp()) {
                        var chatInfoPage = chatInfoDefinition.createObject();
                        chatInfoPage.accountID = accountID; 
                        chatInfoPage.chatID = chatID;    
                        navigationPane.push(chatInfoPage);
                    }
                }
                Container {
                    visible: !isSearchMode
                    // Profil resmi yoksa arka plan primary color olsun
                    background: (!avatarUrl || avatarUrl === "") ? Color.create(avatarColor) : Color.Transparent
                    minWidth: ui.sdu(8.0)
                    preferredWidth: ui.sdu(8.0)
                    layout: DockLayout {}
                    verticalAlignment: VerticalAlignment.Center
                    // Sadece avatar yoksa harf gösterilsin
                    Label {
                        visible: chatType == "single" && (!avatarUrl || avatarUrl === "")
                        text: avatarInitial
                        textStyle.color: Color.White
                        textStyle.fontSize: FontSize.Large
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }
                    
                    // Sadece avatar yoksa kanal ikonu gösterilsin
                    ImageView {
                        visible: chatType == "channel" && (!avatarUrl || avatarUrl === "")
                        imageSource: "asset:///images/channel.png"
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        preferredHeight:ui.sdu(6.0)                 
                        scalingMethod:ScalingMethod.AspectFit
                    }
                    
                    // Sadece avatar yoksa grup ikonu gösterilsin
                    ImageView {
                        visible: chatType == "group" && (!avatarUrl || avatarUrl === "")
                        imageSource: "asset:///images/ic_group_white.png"                  
                        scalingMethod:ScalingMethod.AspectFit
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        preferredHeight:ui.sdu(6.0)
                    }
                    
                    // İndirilen gerçek avatar resmi (Varsa en üstte bu görünür)
                    ImageView {
                        visible: avatarUrl !== "" && avatarUrl !== undefined
                        imageSource: avatarUrl
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center                   
                        scalingMethod:ScalingMethod.AspectFit
                        minWidth: ui.sdu(8.0)
                        preferredWidth: ui.sdu(8.0)
                    }
                    
                    // Çerçeve / maske katmanı
                    ImageView {
                        id: circle
                        imageSource: "asset:///images/wPro.png"
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        filterColor: isDark ? Color.create("#282828"):Color.create("#f0f0f0")
                        scalingMethod:ScalingMethod.AspectFit
                        minWidth: ui.sdu(8.0)
                        preferredWidth: ui.sdu(8.0)
                    }
                }
                
                Label {
                text: chatPage.chatTitle
                verticalAlignment: VerticalAlignment.Center
                horizontalAlignment: HorizontalAlignment.Left
                textStyle.fontWeight: FontWeight.W500
                textStyle.fontSize: FontSize.Large
                }
        
            }
        }
        
        }
    
    onCreationCompleted: {
        updateCachedColors();
        disableTrackpadFocus = app.disableTrackpadFocus
        app.dbUpdateTriggerChanged.connect(chatPage.handleDbUpdate);
        dat.imageDownloaded.connect(chatPage.handleImageDownloaded);
        dat.downloadFailed.connect(chatPage.handleDownloadFailed);
        dat.downloadProgress.connect(chatPage.handleDownloadProgress);
        dat.messageDelivered.connect(chatPage.handleMessageDelivered);
        dat.olderMessagesReady.connect(chatPage.handleOlderMessagesReady);
        dat.voiceRecordTick.connect(chatPage.handleVoiceRecordTick);
        dat.linkPreviewReady.connect(chatPage.handleLinkPreviewReady);
        dat.chatReadOnlyChanged.connect(chatPage.handleChatReadOnlyChanged);
        dat.pendingMessageCreated.connect(chatPage.handlePendingMessageCreated);
        dat.avatarDownloaded.connect(chatPage.handleAvatarDownloaded);
        dat.forwardCompleted.connect(chatPage.handleForwardCompleted);
        dat.forwardFailed.connect(chatPage.handleForwardFailed);
        dat.scrollToTargetRequested.connect(chatPage.executeScroll);
        //loadMessages();
        listView.requestFocus();
        emojiManager.stateChanged.connect(chatPage.refreshActiveEmojiCategory);
    }
    
    Container {
        id: mainC
        layout: DockLayout {}
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        background: isDark ? undefined: Color.create(chatPage.chatBgColor)
        
        /*ImageView {
         imageSource: "asset:///images/ChatBack.jpg"
         
         // Resmi container boyutlarına yaymak için
         horizontalAlignment: HorizontalAlignment.Fill
         verticalAlignment: VerticalAlignment.Fill
         }*/
        
        
        // Wrapper to handle vertical stacking of list and input bar
        Container {
            layout: StackLayout {}
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            
            ListView {
                id: listView
                dataModel: messageModel
                property variant rootPage: chatPage
                property variant navPane: navigationPane
                opacity: 1.0
                
                // Use spaceQuota so the list shrinks when the keyboard opens
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                horizontalAlignment: HorizontalAlignment.Fill
                
                attachedObjects: [
                    LayoutUpdateHandler {
                        id: listLayoutHandler
                        property real lastHeight: 0 
                        
                        onLayoutFrameChanged: {
                            // 1. Kalkan: lastHeight 0'dan büyük olmalı. 
                            // Bu, sayfanın ilk 0 boyutundan gerçek boyutuna geçişindeki sıçramayı yoksayar.
                            if (lastHeight > 0 && layoutFrame.height < lastHeight) {
                                
                                // 2. Kalkan: Sadece inputField'a dokunulduysa (klavye açılıyorsa) 
                                // VEYA emoji menüsü açılıyorsa kaydır.
                                // Böylece sayfa ilk açılışındaki layout güncellemeleri tamamen es geçilir.
                                if (inputField.focused || chatPage.isEmojiPickerVisible) {
                                    if (messageModel && messageModel.size() > 0) {
                                        listView.scrollToPosition(ScrollPosition.End, ScrollAnimation.None);
                                    }
                                }
                            }
                            
                            // Sonraki kıyaslama için mevcut yüksekliği kaydet
                            lastHeight = layoutFrame.height;
                        }
                    }
                ]
                
                // Property to store page variables so the delegates can reach them
                property string chatType: chatPage.chatType
                property int displayWidth: displayInfo.pixelSize.width

                onTriggered: {
                    if (chatPage.isSelectionMode) {
                        var selItem = messageModel.data(indexPath);
                        if (selItem && selItem.type !== "HEADER" && selItem.type !== "LOAD_MORE" && selItem.id && !selItem.isDeleted) {
                            chatPage.toggleMessageSelection(selItem.id);
                        }
                    }
                }
                
                // Add a hook to call functions from delegate
                function requestAttachmentDownload(mxcUrl, msgId, fileName, type, ext, fSize) {
                    console.log("[CHAT-UI] Delegate requested attachment download: " + mxcUrl + " type: " + type + " ext: " + ext);
                    for (var i = 0; i < messageModel.size(); i++) {
                        var item = messageModel.value(i);
                        if (item.id === msgId) {
                            item.isDownloading = true;
                            item.downloadProgress = 0;
                            messageModel.replace(i, item);
                            break;
                        }
                    }
                    dat.downloadAttachment(mxcUrl, msgId, fileName, type, chatPage.accountID, ext || "", fSize);
                }
                
                function playMedia(path) {
                    console.log("[CHAT-UI] playVideo tapped: " + path);
                    dat.openMedia(path);
                }
                
                function openDocument(path) {
                    console.log("[CHAT-UI] openDocument tapped: " + path);
                    dat.openDocument(path);
                }
                
                function openPhoto(path) {
                    console.log("[CHAT-UI] openImage tapped: " + path);
                    dat.openImage(path);
                }

                function openLocationMap(lat, lon, label) {
                    console.log("[CHAT-UI] openLocationMap tapped (native geo invoke):", lat, lon, label);
                    dat.openLocation(lat, lon, label || "");
                }

                function openExternalUrl(url) {
                    if (url && url !== "") {
                        dat.openUrl(url);
                    }
                }

                function jumpToMessage(msgId) {
                    if (!msgId || msgId === "") return;
                    for (var i = 0; i < messageModel.size(); i++) {
                        var item = messageModel.value(i);
                        if (item && item.id === msgId) {
                            if (i === messageModel.size() - 1) {
                                listView.scrollToPosition(ScrollPosition.End, ScrollAnimation.Default);
                            } else {
                                listView.scrollToItem([ i ], ScrollAnimation.Default);
                            }
                            return;
                        }
                    }
                    chatPage.targetMessageID = msgId;
                    loadMessages();
                    dat.requestDelayedScroll();
                }
        
                // Reduced padding since we are now using a StackLayout
                bottomPadding: ui.du(2.0)
                
                listItemComponents: [
                    // --- YENİ EKLENEN: GÜN AYRACI TASARIMI ---
                    ListItemComponent {
                        type: "header"
                        // Ana konteyner ekranın tamamına yayılır
                        Container {
                            id: headerCont
                            property variant listView: ListItem.view
                            navigation.focusPolicy: NavigationFocusPolicy.NotFocusable
                            horizontalAlignment: HorizontalAlignment.Fill
                            topPadding: ui.du(2.5)
                            bottomPadding: ui.du(2.5)
                            
                            // StackLayout kullanarak elemanları yan yana (LeftToRight) diziyoruz
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }
                            
                            // 1. SOL BOŞLUK: Esnek yapısıyla içeriği sağa iter
                            Container {
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1.0 // Ekranın boş kalan kısmını kaplar
                                }
                            }
                            
                            // 2. ORTA İÇERİK: Asıl tarih balonumuz
                            Container {
                                background: headerCont.listView.rootPage.cHeaderBg
                                leftPadding: ui.du(2.5)
                                rightPadding: ui.du(2.5)
                                topPadding: ui.du(0.8)
                                bottomPadding: ui.du(0.8)
                                
                                Label {
                                    text: ListItemData.headerText
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.color: headerCont.listView.rootPage.cHeaderText
                                    // Metin çok uzunsa kendi içinde de ortalansın
                                    horizontalAlignment: HorizontalAlignment.Center
                                }
                            }
                            
                            // 3. SAĞ BOŞLUK: Esnek yapısıyla içeriği sola iter
                            Container {
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1.0 // Ekranın boş kalan kısmını kaplar
                                }
                            }
                        }
                    },
                    
                    ListItemComponent {
                        type: "loadMore"
                        Container {
                            id: loadMoreRoot
                            property variant listView: ListItem.view
                            horizontalAlignment: HorizontalAlignment.Fill
                            topPadding: ui.du(2.5)
                            bottomPadding: ui.du(1.0)
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            Button {
                                text: "Load More Messages"
                                onClicked: {
                                    loadMoreRoot.listView.rootPage.loadMoreMessages();
                                }
                                color: Color.create("#282828")
                            }
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                        }
                    },

                    ListItemComponent {
                        type: "message"                        
                        Container {
                            id: rootMessageItem
                            navigation.focusPolicy: rootMessageItem.listView.rootPage.disableTrackpadFocus ? NavigationFocusPolicy.NotFocusable : NavigationFocusPolicy.Default
                            // En dış seviyede ListView referansını sabitliyoruz
                            property variant listView: ListItem.view
                            property string chatType: listView ? listView.chatType : ""
                            horizontalAlignment: HorizontalAlignment.Fill
                            
                            // Normal Mesaj Görünümü
                            Container {
                                navigation.focusPolicy: rootMessageItem.listView.rootPage.disableTrackpadFocus ? NavigationFocusPolicy.NotFocusable : NavigationFocusPolicy.Default
                                Container {
                                    id: msgContainer
                                    navigation.focusPolicy: rootMessageItem.listView.rootPage.disableTrackpadFocus ? NavigationFocusPolicy.NotFocusable : NavigationFocusPolicy.Default
                                    property string chatType: rootMessageItem.listView.chatType
                                    property real startX: 0
                                    
                                    animations: [
                                        TranslateTransition {
                                            id: resetAnim
                                            target: msgContainer
                                            toX: 0.0
                                            duration: 250
                                        }
                                    ]
                                    
                                    onTouch: {
                                        if (rootMessageItem.listView.rootPage.isSelectionMode) {
                                            return;
                                        }
                                        if (event.touchType == TouchType.Down) {
                                            resetAnim.stop();
                                            // screenX yerine Cascades'in desteklediği localX kullanıyoruz
                                            startX = event.localX;
                                        } 
                                        else if (event.touchType == TouchType.Move) {
                                            var deltaX = event.localX - startX;
                                            
                                            // Sadece sola doğru çekmeye izin verelim (negatif değerler)
                                            if (deltaX < 0) {
                                                msgContainer.translationX = deltaX;
                                            } else {
                                                msgContainer.translationX = 0;
                                            }
                                        } 
                                        else if (event.touchType == TouchType.Up || event.touchType == TouchType.Cancel) {
                                            if (msgContainer.translationX < -ui.sdu(10.0) && !rootMessageItem.listView.rootPage.readOnly) {
                                                var cLV = rootMessageItem.listView;                                            
                                                cLV.rootPage.replyToMessageID=ListItemData.id;
                                                var rText = ListItemData.text;
                                                
                                                cLV.rootPage.replySender=ListItemData.isSender ? "You":ListItemData.senderName
                                                cLV.rootPage.isReplying=true;
                                                cLV.rootPage.replyAttachVisible = false;
                                                if(ListItemData.type==="IMAGE"){
                                                    var ratio=ListItemData.size ? ListItemData.size.height/ListItemData.size.width:1
                                                    cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                    cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth*ratio
                                                    cLV.rootPage.replyAttachVisible=true
                                                    cLV.rootPage.replyAttachRatio=ratio
                                                    if(ListItemData.localImagePath){
                                                        cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath
                                                    }else{
                                                        cLV.rootPage.replyAttachImgUrl="asset:///images/ic_view_image.png"
                                                    }
                                                }else if(ListItemData.type==="STICKER"){
                                                    cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                    cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth;
                                                    cLV.rootPage.replyAttachVisible=true;
                                                    cLV.rootPage.replyAttachRatio=1;
                                                    cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath ? ListItemData.localImagePath : "asset:///images/ic_view_image.png";
                                                    rText = "Sticker";
                                                }else if(ListItemData.type==="LOCATION"){
                                                    cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                    cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth;
                                                    cLV.rootPage.replyAttachVisible=true;
                                                    cLV.rootPage.replyAttachRatio=1;
                                                    cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath ? ListItemData.localImagePath : "asset:///images/ic_location.png";
                                                    rText = "📍 " + (ListItemData.locationLabel ? ListItemData.locationLabel : "Location");
                                                }else if(ListItemData.type==="VIDEO"){                                               
                                                    rText = "🎥 Video "+rText;
                                                } else if (ListItemData.type==="AUDIO" || ListItemData.type==="VOICE") {
                                                    rText = "🔉 Audio "+rText;
                                                } else if (ListItemData.type==="FILE") {
                                                    if(rText===""){
                                                        rText = "📄  "+ListItemData.fileName;
                                                    }else{
                                                        rText = "📄  "+ListItemData.fileName+" : "+rText;
                                                    }
                                                } else if (ListItemData.hasLinkPreview === true) {
                                                    rText = "🔗 " + (ListItemData.linkTitle ? ListItemData.linkTitle : (ListItemData.linkDomain ? ListItemData.linkDomain : rText));
                                                    if (ListItemData.linkPreviewImage && ListItemData.linkPreviewImage !== "") {
                                                        cLV.rootPage.replyAttachWidth = rootMessageItem.listView.displayWidth * 0.1;
                                                        cLV.rootPage.replyAttachHeight = cLV.rootPage.replyAttachWidth;
                                                        cLV.rootPage.replyAttachVisible = true;
                                                        cLV.rootPage.replyAttachRatio = 1;
                                                        cLV.rootPage.replyAttachImgUrl = ListItemData.linkPreviewImage;
                                                    }
                                                }
                                                cLV.rootPage.replyMessage=rText;
                                                cLV.rootPage.iField.requestFocus();
                                            }
                                            
                                            // Bırakınca orijinal yerine akıcı şekilde dön
                                            resetAnim.fromX = msgContainer.translationX;
                                            resetAnim.toX = 0.0;
                                            resetAnim.play();
                                        }
                                    }
                                    
                                    contextActions: [
                                        ActionSet {
                                            title: "Message Options"
                                            //subtitle: "Message Options"
                                            
                                            ActionItem {
                                                title: "Info"
                                                imageSource:"asset:///images/ic_info.png"
                                                //enabled:
                                                
                                                onTriggered: {
                                                    rootMessageItem.listView.rootPage.openMessageInfoPage();
                                                }
                                            }
                                            
                                            ActionItem {
                                                title: "Copy"
                                                imageSource:"asset:///images/ic_copy.png"
                                                enabled:ListItemData.text!=""
                                                
                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    cLV.rootPage.datObject.copyToClipboard(ListItemData.text)
                                                }
                                            }
                                            
                                            ActionItem {
                                                property string upperType: ListItemData.type ? ListItemData.type.toString().toUpperCase() : ""
                                                property bool isSearch: rootMessageItem.listView.rootPage.isSearchMode
                                                title: "Edit"
                                                imageSource:"asset:///images/ic_edit.png"
                                                enabled:!isSearch && ListItemData.isSender && ListItemData.type.toString().toUpperCase()=="TEXT"
                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    cLV.opacity=0.1;
                                                    cLV.rootPage.eCont.visible=true;
                                                    cLV.rootPage.atButton.visible=false;
                                                    cLV.rootPage.eLabel.text=ListItemData.text;
                                                    cLV.rootPage.iField.text=cLV.rootPage.datObject.toPlainText(ListItemData.text);
                                                    cLV.rootPage.iField.requestFocus();
                                                    cLV.rootPage.sendButtonUrl="asset:///images/ic_done.png"
                                                    cLV.rootPage.isEditing=true;
                                                    cLV.rootPage.editMsgID=ListItemData.id;
                                                    
                                                }
                                            }
                                            
                                            ActionItem {
                                                title: "Reply"
                                                imageSource:"asset:///images/ic_reply.png"
                                                property bool canReply: rootMessageItem.listView.rootPage.readOnly
                                                property bool isSearch: rootMessageItem.listView.rootPage.isSearchMode
                                                enabled: !isSearch && !canReply
                                                
                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;                                            
                                                    cLV.rootPage.replyToMessageID=ListItemData.id;
                                                    var rText = ListItemData.text;
                                                    
                                                    cLV.rootPage.replySender=ListItemData.isSender ? "You":ListItemData.senderName
                                                    cLV.rootPage.isReplying=true;
                                                    cLV.rootPage.replyAttachVisible = false;
                                                    if(ListItemData.type==="IMAGE"){
                                                        var ratio=ListItemData.size ? ListItemData.size.height/ListItemData.size.width:1
                                                        cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                        cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth*ratio
                                                        cLV.rootPage.replyAttachVisible=true
                                                        cLV.rootPage.replyAttachRatio=ratio
                                                        if(ListItemData.localImagePath){
                                                            cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath
                                                        }else{
                                                            cLV.rootPage.replyAttachImgUrl="asset:///images/ic_view_image.png"
                                                        }
                                                    }else if(ListItemData.type==="STICKER"){
                                                        cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                        cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth;
                                                        cLV.rootPage.replyAttachVisible=true;
                                                        cLV.rootPage.replyAttachRatio=1;
                                                        cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath ? ListItemData.localImagePath : "asset:///images/ic_view_image.png";
                                                        rText = "Sticker";
                                                    }else if(ListItemData.type==="LOCATION"){
                                                        cLV.rootPage.replyAttachWidth=rootMessageItem.listView.displayWidth * 0.1;
                                                        cLV.rootPage.replyAttachHeight=cLV.rootPage.replyAttachWidth;
                                                        cLV.rootPage.replyAttachVisible=true;
                                                        cLV.rootPage.replyAttachRatio=1;
                                                        cLV.rootPage.replyAttachImgUrl=ListItemData.localImagePath ? ListItemData.localImagePath : "asset:///images/ic_location.png";
                                                        rText = "📍 " + (ListItemData.locationLabel ? ListItemData.locationLabel : "Location");
                                                    }else if(ListItemData.type==="VIDEO"){                                               
                                                        rText = "🎥 Video "+rText;
                                                    } else if (ListItemData.type==="AUDIO" || ListItemData.type==="VOICE") {
                                                        rText = "🔉 Audio "+rText;
                                                    } else if (ListItemData.type==="FILE") {
                                                        if(rText===""){
                                                            rText = "📄  "+ListItemData.fileName;
                                                        }else{
                                                            rText = "📄  "+ListItemData.fileName+" : "+rText;
                                                        }
                                                    } else if (ListItemData.hasLinkPreview === true) {
                                                        rText = "🔗 " + (ListItemData.linkTitle ? ListItemData.linkTitle : (ListItemData.linkDomain ? ListItemData.linkDomain : rText));
                                                        if (ListItemData.linkPreviewImage && ListItemData.linkPreviewImage !== "") {
                                                            cLV.rootPage.replyAttachWidth = rootMessageItem.listView.displayWidth * 0.1;
                                                            cLV.rootPage.replyAttachHeight = cLV.rootPage.replyAttachWidth;
                                                            cLV.rootPage.replyAttachVisible = true;
                                                            cLV.rootPage.replyAttachRatio = 1;
                                                            cLV.rootPage.replyAttachImgUrl = ListItemData.linkPreviewImage;
                                                        }
                                                    }
                                                    cLV.rootPage.replyMessage=rText;
                                                    cLV.rootPage.iField.requestFocus();
                                                
                                                }
                                            }
                                            
                                            ActionItem {
                                                // 1. KULLANICI REAKSİYONU KONTROLÜ
                                                // (ListItemData.myReaction veritabanından gelen kendi emojinizdir, örn: "👍")
                                                property string userReaction: (ListItemData && ListItemData.myReaction) ? ListItemData.myReaction : ""
                                                property bool canReact: rootMessageItem.listView.rootPage.readOnly
                                                property bool isSearch: rootMessageItem.listView.rootPage.isSearchMode
                                                
                                                // 2. DİNAMİK BAŞLIK VE İKON
                                                title: userReaction !== "" ? "Remove " + userReaction : "React"
                                                imageSource: userReaction !== "" ? "asset:///images/ic_cancel.png" : "asset:///images/smile.png"
                                                enabled: !isSearch && !canReact
                                                
                                                // 3. DİNAMİK TETİKLENME (Tıklandığında Ne Yapılacak?)
                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    var chatID = cLV.rootPage.chatID;
                                                    var msgID = ListItemData.id;
                                                    
                                                    if (userReaction !== "") {
                                                        // Reaksiyon ZATEN VAR -> Reaksiyonu Sil
                                                        console.log("[QML ACTION] Removing reaction:", userReaction, "for Msg:", msgID);
                                                        cLV.rootPage.datObject.removeReaction(chatID, msgID, userReaction);
                                                    } else {
                                                        // Reaksiyon YOK -> Emoji Seçim Sayfasını Aç
                                                        cLV.rootPage.openEmojiPickerForMessage(chatID, msgID);
                                                    }
                                                }
                                            }
                                            
                                            ActionItem {
                                                title: "Forward"
                                                imageSource: "asset:///images/ic_forward.png"
                                                property bool isSearch: rootMessageItem.listView.rootPage.isSearchMode
                                                enabled: !isSearch && !ListItemData.isDeleted

                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    cLV.rootPage.openForwardPicker([ListItemData.id]);
                                                }
                                            }

                                            ActionItem {
                                                title: "Select"
                                                imageSource: "asset:///images/ic_done.png"
                                                property bool isSearch: rootMessageItem.listView.rootPage.isSearchMode
                                                enabled: !isSearch && !ListItemData.isDeleted

                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    cLV.rootPage.enterSelectionMode(ListItemData.id);
                                                }
                                            }

                                            DeleteActionItem {
                                                title: "Delete Message"
                                                onTriggered: {
                                                    var cLV = rootMessageItem.listView;
                                                    cLV.rootPage.confirmDeleteMessage(cLV.rootPage.chatID, ListItemData.id, ListItemData.isSender);
                                                }
                                            } 
                                        
                                        
                                        }
                                    ]
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    background: (ListItemData && ListItemData.isSelected === true) ? Color.create("#3325D366") : Color.Transparent
                                    layout: StackLayout {
                                        orientation: LayoutOrientation.LeftToRight
                                    }
                                    leftPadding: ui.du(2.0); rightPadding: ui.du(2.0); topPadding: ui.du(1.0); bottomPadding: ui.du(1.0)
                                    
                                    // Multi-select checkbox indicator
                                    Container {
                                        visible: rootMessageItem.listView.rootPage.isSelectionMode
                                        preferredWidth: ui.du(5.5)
                                        minWidth: ui.du(5.5)
                                        maxWidth: ui.du(5.5)
                                        preferredHeight: ui.du(5.5)
                                        minHeight: ui.du(5.5)
                                        maxHeight: ui.du(5.5)
                                        rightMargin: ui.du(1.5)
                                        verticalAlignment: VerticalAlignment.Center
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: -1
                                        }
                                        layout: DockLayout {}
                                        background: (ListItemData && ListItemData.isSelected === true)
                                                    ? Color.create("#25D366")
                                                    : Color.create("#44888888")

                                        ImageView {
                                            visible: ListItemData && ListItemData.isSelected === true
                                            imageSource: "asset:///images/ic_done.png"
                                            preferredWidth: ui.du(4.0)
                                            preferredHeight: ui.du(4.0)
                                            horizontalAlignment: HorizontalAlignment.Center
                                            verticalAlignment: VerticalAlignment.Center
                                            scalingMethod: ScalingMethod.AspectFit
                                        }
                                    }

                                    // Reference the ListView property via the reserved ListItem.view pointer
                                    //property string chatType: rootMessageItem.listView.chatType
                                    
                                    // Spacer pushes our replies to the right
                                    Container {
                                        visible: ListItemData.isSender
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: 1.0
                                        }
                                        minWidth: rootMessageItem.listView.rootPage.isSelectionMode ? ui.du(4.0) : ui.du(10.0)
                                    }
                                    
                                    Container {
                                        layout: DockLayout {}
                                        ImageView {
                                            imageSource: ListItemData.isSender ? "asset:///images/bubble_out.amd" : "asset:///images/bubble_in.amd"
                                            filterColor: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubble : rootMessageItem.listView.rootPage.cIncomingBubble
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            verticalAlignment: VerticalAlignment.Fill
                                        }
                                        Container {
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            leftPadding: ListItemData.isSender ? ui.du(1.8) : ui.du(3.2)
                                            rightPadding: ListItemData.isSender ? ui.du(3.2) : ui.du(1.8)
                                            topPadding: ui.du(1.1)
                                            bottomPadding: ui.du(1.0)
                                            layout: StackLayout {
                                            }
                                        
                                        // Show sender name if it's a group and not from us
                                        Label {
                                            id: senderNameLabel                                                   
                                            visible: (rootMessageItem.chatType !== "single" && rootMessageItem.chatType !== "channel" && ! ListItemData.isSender && ListItemData.senderName.indexOf("bot") === -1);
                                            text: ListItemData.senderName
                                            textStyle.fontWeight: FontWeight.Bold
                                            textStyle.color: rootMessageItem.listView.rootPage.getSenderColor(ListItemData.senderName)
                                            textStyle.fontSize: FontSize.XSmall
                                        }
                                        
                                        // Show mention container
                                        Container {
                                            id: mentionCont
                                            visible: ListItemData.hasMention                                   
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg
                                            bottomMargin: ui.du(1.0)
                                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight}
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (!rootMessageItem.listView.rootPage.isSelectionMode && ListItemData.linkedMessageID && ListItemData.linkedMessageID !== "") {
                                                            rootMessageItem.listView.jumpToMessage(ListItemData.linkedMessageID);
                                                        }
                                                    }
                                                }
                                            ]
                                            Container {
                                                preferredWidth:ui.du(1.0)
                                                minWidth: ui.du(1.0)
                                                verticalAlignment: VerticalAlignment.Fill
                                                background: ListItemData.mentionSenderName === "You"
                                                            ? rootMessageItem.listView.rootPage.cPrimaryDark50
                                                            : rootMessageItem.listView.rootPage.getSenderColor(ListItemData.mentionSenderName)
                                            }
                                            Container {
                                                bottomMargin: ui.du(1.0)
                                                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                                                
                                                // İç boşluklar (Padding)
                                                leftPadding: ui.du(1.0)
                                                rightPadding: ui.du(1.0)
                                                topPadding: ui.du(0.5)
                                                bottomPadding: ui.du(1.0)
                                                rightMargin: 0
                                                
                                                Label {
                                                    id: mentionSender
                                                    // C++'tan gelen veriyi doğrudan okuyoruz
                                                    text: ListItemData.mentionSenderName !== undefined ? ListItemData.mentionSenderName : "Bilinmeyen"
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.fontWeight: FontWeight.Bold
                                                    textStyle.color: ListItemData.mentionSenderName === "You"
                                                                     ? rootMessageItem.listView.rootPage.cPrimaryDark90
                                                                     : rootMessageItem.listView.rootPage.getSenderColor(ListItemData.mentionSenderName)
                                                    bottomMargin: 0
                                                    //visible: rootMessageItem.chatType !== "single"; 
                                                }
                                                
                                                Label {
                                                    id: mentionMessage
                                                    // C++'tan gelen attachment türü veya mesaj içeriği
                                                    text: ListItemData.mentionText !== undefined ? ListItemData.mentionText : ""
                                                    textStyle.fontSize: FontSize.XSmall
                                                    topMargin: 0
                                                    multiline: true
                                                    autoSize.maxLineCount: 2
                                                    textFormat: TextFormat.Html
                                                    visible: ListItemData.mentionText != ""
                                                }
                                            }
                                            
                                            ImageView {
                                                property real menRatio: ListItemData.mentionImgRatio ? ListItemData.mentionImgRatio:1
                                                property real menContWidth: rootMessageItem.listView.displayWidth * 0.1
                                                property real menContHeight: menContWidth*menRatio
                                                property bool isMentUrl: ListItemData.mentionImgLocalUrl!==undefined
                                                property bool isAsset: isMentUrl ? ListItemData.mentionImgLocalUrl.indexOf("asset") !== -1:false
                                                
                                                visible: ListItemData.isMentionImg
                                                //preferredWidth: menContWidth
                                                //preferredHeight: menContHeight
                                                preferredWidth: {if (isAsset) return ui.du(8.0)
                                                else return menContWidth}
                                                minWidth: {if(isAsset) {return ui.du(8.0)}
                                                else{return menContWidth}}
                                                preferredHeight: {if(isAsset) {return undefined}
                                                else{return menContHeight}}
                                                imageSource: isMentUrl ? ListItemData.mentionImgLocalUrl:""
                                                horizontalAlignment: HorizontalAlignment.Left
                                                verticalAlignment: VerticalAlignment.Fill
                                                scalingMethod:ScalingMethod.AspectFit
                                                leftMargin: 0
                                            }
                                        }
                                        
                                        
                                        // Show image or placeholder icon in a gray clickable container
                                        Container {
                                            id: imgCont
                                            property real localX: 0
                                            property real localY: 0
                                            property real ratio:ListItemData.size ? ListItemData.size.height/ListItemData.size.width:1
                                            property real contWidth: ListItemData.text===""?rootMessageItem.listView.displayWidth*0.5:rootMessageItem.listView.displayWidth*0.7
                                            property real contHeight: contWidth*ratio
                                            visible: (ListItemData.type && ListItemData.type === "IMAGE")
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg
                                            preferredWidth: ListItemData.size ? contWidth : rootMessageItem.listView.displayWidth * 0.5
                                            preferredHeight: (ratio > 1.25) ? (contWidth * 1.25) : contHeight
                                            //preferredHeight:contHeight                                       
                                            horizontalAlignment: HorizontalAlignment.Center
                                            bottomMargin: ui.du(1.0)
                                            layout: DockLayout {
                                            }
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (! ListItemData.localImagePath && ListItemData.mxcUrl) {
                                                            rootMessageItem.listView.requestAttachmentDownload(ListItemData.mxcUrl, ListItemData.id, ListItemData.fileName, ListItemData.type, ListItemData.extension, ListItemData.fileSize);
                                                        } else if (ListItemData.localImagePath && ListItemData.localImagePath !== "") {
                                                                rootMessageItem.listView.openPhoto(ListItemData.localImagePath);
                                                        }
                                                    }
                                                }
                                            ]
                                            
                                            Container {
                                                visible:(ListItemData.localImagePath === undefined || ListItemData.localImagePath === "")
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                                layout: DockLayout {
                                                }
                                                ImageView {
                                                    imageSource: "asset:///images/ic_gallery.png"
                                                    minWidth: ui.du(10.0)
                                                    minHeight: ui.du(10.0)
                                                    preferredWidth: ui.du(10.0)
                                                    preferredHeight: ui.du(10.0)                                   
                                                    filterColor: Color.DarkGray
                                                    horizontalAlignment: HorizontalAlignment.Right
                                                    verticalAlignment: VerticalAlignment.Top
                                                }
                                                
                                                Container {
                                                    visible: !ListItemData.isDownloading
                                                    horizontalAlignment: HorizontalAlignment.Center
                                                    verticalAlignment: VerticalAlignment.Center
                                                    layout: StackLayout {
                                                        orientation: LayoutOrientation.TopToBottom
                                                    }
                                                    ImageView {
                                                        imageSource: "asset:///images/download.png"
                                                        minWidth: ui.du(10.0)
                                                        minHeight: ui.du(10.0)
                                                        preferredWidth: ui.du(10.0)
                                                        preferredHeight: ui.du(10.0)
                                                        horizontalAlignment: HorizontalAlignment.Center
                                                    }
                                                    Label {
                                                        text:ListItemData.fileSizeStr
                                                        textStyle.fontSize: FontSize.Medium
                                                        horizontalAlignment: HorizontalAlignment.Center
                                                        textStyle.color: Color.DarkGray
                                                        topMargin: 0
                                                    }
                                                }                
                                            }
                                            
                                            ImageView {
                                                id:imView
                                                property bool noDownload:ListItemData.localImagePath === undefined || ListItemData.localImagePath === ""
                                                property bool tooLong:ListItemData.size!==undefined && ListItemData.size.height/ListItemData.size.width>1.25
                                                
                                                visible: !noDownload
                                                imageSource: ListItemData.thumbImagePath ? ListItemData.thumbImagePath : (ListItemData.localImagePath ? ListItemData.localImagePath : "")
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                                scalingMethod: noDownload ? undefined : tooLong ? 1:0                                   
                                            }
                                            // Circular Progress Overlay
                                            Container {
                                                visible: !!ListItemData.isDownloading
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                                preferredWidth: ui.du(10.0); preferredHeight: ui.du(10.0)
                                                background: Color.DarkGray
                                                layout: DockLayout {}
                                                Label {
                                                    text: (ListItemData.downloadProgress || 0) + "%"
                                                    textStyle.color: Color.White
                                                    textStyle.fontSize: FontSize.Small
                                                    horizontalAlignment: HorizontalAlignment.Center
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                            }
                                        }

                                        // Sticker Container (auto-downloads & renders WebP->PNG with alpha)
                                        Container {
                                            id: stickerCont
                                            property bool hasStickerFile: (ListItemData.localImagePath !== undefined && ListItemData.localImagePath !== "")
                                            visible: (ListItemData.type && ListItemData.type === "STICKER")
                                            background: hasStickerFile ? Color.Transparent : (ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg)
                                            preferredWidth: ui.du(34.0)
                                            preferredHeight: ui.du(34.0)
                                            horizontalAlignment: HorizontalAlignment.Center
                                            bottomMargin: ui.du(0.5)
                                            layout: DockLayout {}
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (!ListItemData.localImagePath && ListItemData.mxcUrl) {
                                                            rootMessageItem.listView.requestAttachmentDownload(ListItemData.mxcUrl, ListItemData.id, ListItemData.fileName, "STICKER", ListItemData.extension || ".png", ListItemData.fileSize || 0);
                                                        } else if (ListItemData.localImagePath && ListItemData.localImagePath !== "") {
                                                            rootMessageItem.listView.openPhoto(ListItemData.localImagePath);
                                                        }
                                                    }
                                                }
                                            ]
                                            ActivityIndicator {
                                                visible: !stickerCont.hasStickerFile
                                                running: visible
                                                preferredWidth: ui.du(8.0)
                                                preferredHeight: ui.du(8.0)
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                            ImageView {
                                                visible: stickerCont.hasStickerFile
                                                imageSource: stickerCont.hasStickerFile ? ListItemData.localImagePath : ""
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                                scalingMethod: ScalingMethod.AspectFit
                                            }
                                        }

                                        // OpenStreetMap Location Preview Card (tap opens interactive MapPage.qml)
                                        Container {
                                            id: locationCont
                                            property bool hasMapFile: (ListItemData.localImagePath !== undefined && ListItemData.localImagePath !== "")
                                            visible: (ListItemData.type && ListItemData.type === "LOCATION")
                                            preferredWidth: rootMessageItem.listView.displayWidth * 0.62
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg
                                            horizontalAlignment: HorizontalAlignment.Center
                                            bottomMargin: ui.du(0.8)
                                            layout: StackLayout {
                                                orientation: LayoutOrientation.TopToBottom
                                            }
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (ListItemData.locLat || ListItemData.locLon) {
                                                            rootMessageItem.listView.openLocationMap(ListItemData.locLat, ListItemData.locLon, ListItemData.locationLabel || "Location");
                                                        }
                                                    }
                                                }
                                            ]
                                            Container {
                                                preferredWidth: rootMessageItem.listView.displayWidth * 0.62
                                                preferredHeight: ui.du(28.0)
                                                layout: DockLayout {}
                                                ActivityIndicator {
                                                    visible: !locationCont.hasMapFile
                                                    running: visible
                                                    preferredWidth: ui.du(8.0)
                                                    preferredHeight: ui.du(8.0)
                                                    horizontalAlignment: HorizontalAlignment.Center
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                                ImageView {
                                                    visible: locationCont.hasMapFile
                                                    imageSource: locationCont.hasMapFile ? ListItemData.localImagePath : ""
                                                    horizontalAlignment: HorizontalAlignment.Fill
                                                    verticalAlignment: VerticalAlignment.Fill
                                                    scalingMethod: ScalingMethod.AspectFill
                                                }
                                            }
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                leftPadding: ui.du(1.2)
                                                rightPadding: ui.du(1.2)
                                                topPadding: ui.du(0.6)
                                                bottomPadding: ui.du(0.6)
                                                layout: StackLayout {
                                                    orientation: LayoutOrientation.LeftToRight
                                                }
                                                Label {
                                                    text: "📍 " + (ListItemData.locationLabel ? ListItemData.locationLabel : "Location")
                                                    textStyle.fontSize: FontSize.XSmall
                                                    multiline: false
                                                    verticalAlignment: VerticalAlignment.Center
                                                }
                                            }
                                        }                               
                                        
                                        Container {
                                            id:audioVideoCont
                                            property string upperType: ListItemData.type ? ListItemData.type.toString().toUpperCase() : ""
                                            visible: (upperType === "AUDIO" || upperType ==="VOICE" || upperType ==="VIDEO")
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg
                                            preferredWidth:ListItemData.text===""?undefined:rootMessageItem.listView.displayWidth*0.7
                                            
                                            
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            leftPadding: ui.du(1.0)
                                            rightPadding: ui.du(2.0)
                                            topPadding: ui.du(1.0)
                                            bottomPadding: ui.du(1.0)
                                            
                                            layout: DockLayout {
                                            }
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (! ListItemData.localImagePath && ListItemData.mxcUrl && ! ListItemData.isDownloading) {
                                                            rootMessageItem.listView.requestAttachmentDownload(ListItemData.mxcUrl, ListItemData.id, ListItemData.fileName, ListItemData.type, ListItemData.extension, ListItemData.fileSize);
                                                        } else if (ListItemData.localImagePath && ListItemData.localImagePath !== "") {
                                                                rootMessageItem.listView.playMedia(ListItemData.localImagePath);   
                                                        }
                                                    }
                                                }
                                            ]
                                            
                                            Container {
                                                //visible:(ListItemData.localImagePath === undefined || ListItemData.localImagePath === "")
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                                layout: StackLayout {
                                                    orientation: LayoutOrientation.LeftToRight
                                                }
                                                ImageView {
                                                    property string upperType: ListItemData.type ? ListItemData.type.toString().toUpperCase() : ""
                                                    imageSource: upperType === "AUDIO" || upperType ==="VOICE" ? "asset:///images/ic_doctype_music.png":"asset:///images/ic_doctype_video.png"
                                                    minWidth: ui.du(9.0)
                                                    minHeight: ui.du(9.0)
                                                    preferredWidth: ui.du(9.0)
                                                    preferredHeight: ui.du(9.0)                                   
                                                    horizontalAlignment: HorizontalAlignment.Left
                                                    verticalAlignment: VerticalAlignment.Center
                                                    filterColor: upperType === "AUDIO" || upperType ==="VOICE" ? Color.DarkBlue:Color.Red
                                                    rightMargin: ui.du(1.5)
                                                }
                                                
                                                Container {
                                                    layoutProperties: StackLayoutProperties {
                                                        spaceQuota: ListItemData.text===""?undefined:1.0
                                                    }
                                                    Container {
                                                        //visible: !ListItemData.isDownloading                                     
                                                        layout: StackLayout {
                                                            orientation: LayoutOrientation.TopToBottom
                                                        }
                                                        
                                                        Label {
                                                            text:ListItemData.type
                                                            textStyle.fontSize: FontSize.Small                                            
                                                            horizontalAlignment: HorizontalAlignment.Left
                                                            multiline: true
                                                            autoSize.maxLineCount: 2
                                                            
                                                        }
                                                        Label {
                                                            text:ListItemData.extension ? ListItemData.fileSizeStr+" • "+ListItemData.extension.substring(1).toUpperCase():""
                                                            textStyle.fontSize: FontSize.XSmall
                                                            textStyle.color: Color.DarkGray                                        
                                                            topMargin: 0
                                                        }
                                                    }
                                                } 
                                                
                                                
                                                Container {
                                                    preferredWidth: ui.du(2.0)
                                                    minWidth:ui.du(2.0) 
                                                }                                   
                                                ImageView {
                                                    visible: !ListItemData.isDownloading
                                                    imageSource: ListItemData.localImagePath === undefined || ListItemData.localImagePath === "" && !ListItemData.isDownloading ? "asset:///images/download.png":"asset:///images/ic_play.png"
                                                    preferredWidth: ui.du(8.0)
                                                    minWidth:ui.du(8.0)
                                                    preferredHeight: ui.du(8.0)
                                                    verticalAlignment: VerticalAlignment.Center
                                                    filterColor: ListItemData.localImagePath === undefined || ListItemData.localImagePath === "" && !ListItemData.isDownloading ? undefined:Color.DarkGray                           
                                                }
                                                // Circular Progress Overlay
                                                Container {
                                                    visible: !!ListItemData.isDownloading
                                                    horizontalAlignment: HorizontalAlignment.Center
                                                    verticalAlignment: VerticalAlignment.Center
                                                    preferredWidth: ui.du(8.0); preferredHeight: ui.du(8.0)
                                                    minWidth:ui.du(10.0)
                                                    background: Color.DarkGray
                                                    layout: DockLayout {}
                                                    Label {
                                                        text: (ListItemData.downloadProgress || 0) + "%"
                                                        textStyle.color: Color.White
                                                        textStyle.fontSize: FontSize.XSmall
                                                        horizontalAlignment: HorizontalAlignment.Center
                                                        verticalAlignment: VerticalAlignment.Center
                                                    }
                                                }                
                                            }
                                        }
                                        
                                        // Unified File Container (Documents and Others)
                                        Container {
                                            id:fileCont
                                            property string upperType: ListItemData.type ? ListItemData.type.toString().toUpperCase() : ""
                                            visible: (upperType === "FILE")
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark15 : rootMessageItem.listView.rootPage.cIncomingInnerBg
                                            preferredWidth:ListItemData.text===""?undefined:rootMessageItem.listView.displayWidth*0.7
                                            
                                            
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            leftPadding: ui.du(1.0)
                                            rightPadding: ui.du(2.0)
                                            topPadding: ui.du(1.0)
                                            bottomPadding: ui.du(1.0)
                                            
                                            layout: DockLayout {
                                            }
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (! ListItemData.localImagePath && ListItemData.mxcUrl && ! ListItemData.isDownloading) {
                                                            rootMessageItem.listView.requestAttachmentDownload(ListItemData.mxcUrl, ListItemData.id, ListItemData.fileName, ListItemData.type, ListItemData.extension, ListItemData.fileSize);
                                                        } else if (ListItemData.localImagePath && ListItemData.localImagePath !== "") {
                                                            rootMessageItem.listView.openDocument(ListItemData.localImagePath);
                                                        }
                                                    }
                                                }
                                            ]
                                            
                                            Container {
                                                //visible:(ListItemData.localImagePath === undefined || ListItemData.localImagePath === "")
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                verticalAlignment: VerticalAlignment.Fill
                                                layout: StackLayout {
                                                    orientation: LayoutOrientation.LeftToRight
                                                }
                                                ImageView {
                                                    imageSource: "asset:///images/ic_doctype_generic.png"
                                                    minWidth: ui.du(10.0)
                                                    minHeight: ui.du(10.0)
                                                    preferredWidth: ui.du(10.0)
                                                    preferredHeight: ui.du(10.0)                                   
                                                    horizontalAlignment: HorizontalAlignment.Left
                                                    verticalAlignment: VerticalAlignment.Center
                                                    filterColor: {
                                                        var ext = ListItemData.extension ? ListItemData.extension.toLowerCase() : "";
                                                        
                                                        if (ext === ".pdf") {
                                                            return Color.create("#D32F2F")
                                                        } else if (ext === ".xls" || ext === ".xlsx") {
                                                            return Color.create("#388E3C")
                                                        } else if (ext === ".doc" || ext === ".docx") {
                                                            return Color.create("#1976D2")
                                                        } else if (ext === ".ppt" || ext === ".pptx") {
                                                            return Color.create("#E64A19");
                                                        } else if (ext === ".zip" || ext === ".rar" || ext === ".7z") {
                                                            return Color.create("#FBC02D");
                                                        } else {
                                                            return Color.DarkGray; // Tanımsız türler için varsayılan
                                                        }
                                                    }
                                                }
                                                
                                                Container {
                                                    layoutProperties: StackLayoutProperties {
                                                        spaceQuota: ListItemData.text===""?undefined:1.0
                                                    }
                                                    Container {
                                                        //visible: !ListItemData.isDownloading                                     
                                                        layout: StackLayout {
                                                            orientation: LayoutOrientation.TopToBottom
                                                        }
                                                        
                                                        Label {
                                                            text:ListItemData.fileName
                                                            textStyle.fontSize: FontSize.Small                                            
                                                            horizontalAlignment: HorizontalAlignment.Left
                                                            multiline: true
                                                            autoSize.maxLineCount: 2
                                                            
                                                        }
                                                        Label {
                                                            text:ListItemData.extension ? ListItemData.fileSizeStr+" • "+ListItemData.extension.substring(1).toUpperCase():""
                                                            textStyle.fontSize: FontSize.XSmall
                                                            textStyle.color: Color.DarkGray                                        
                                                            topMargin: 0
                                                        }
                                                    }
                                                } 
                                                
                                                
                                                Container {
                                                    preferredWidth: ui.du(2.0)
                                                    minWidth:ui.du(2.0)
                                                }
                                                                                   
                                                ImageView {
                                                    visible: (!ListItemData.localImagePath || ListItemData.localImagePath === "") && !ListItemData.isDownloading
                                                    imageSource: "asset:///images/download.png"
                                                    preferredWidth: ui.du(8.0)
                                                    minWidth:ui.du(8.0)
                                                    preferredHeight: ui.du(8.0)
                                                    verticalAlignment: VerticalAlignment.Center                            
                                                }
                                                // Circular Progress Overlay
                                                Container {
                                                    visible: !!ListItemData.isDownloading
                                                    horizontalAlignment: HorizontalAlignment.Center
                                                    verticalAlignment: VerticalAlignment.Center
                                                    preferredWidth: ui.du(8.0); preferredHeight: ui.du(8.0)
                                                    minWidth:ui.du(10.0)
                                                    background: Color.DarkGray
                                                    layout: DockLayout {}
                                                    Label {
                                                        text: (ListItemData.downloadProgress || 0) + "%"
                                                        textStyle.color: Color.White
                                                        textStyle.fontSize: FontSize.XSmall
                                                        horizontalAlignment: HorizontalAlignment.Center
                                                        verticalAlignment: VerticalAlignment.Center
                                                    }
                                                }                
                                            }
                                        }
                                        
                                        // WhatsApp-style Link Preview Card (Big banner on top -> Title -> Description -> Domain)
                                        Container {
                                            id: linkPreviewCont
                                            visible: ListItemData.hasLinkPreview === true
                                            preferredWidth: rootMessageItem.listView.displayWidth * 0.66
                                            background: ListItemData.isSender ? rootMessageItem.listView.rootPage.cBubbleDark12 : rootMessageItem.listView.rootPage.cIncomingLinkBg
                                            bottomMargin: ui.du(0.8)
                                            layout: StackLayout {
                                                orientation: LayoutOrientation.TopToBottom
                                            }
                                            gestureHandlers: [
                                                TapHandler {
                                                    onTapped: {
                                                        if (ListItemData.linkUrl) {
                                                            rootMessageItem.listView.openExternalUrl(ListItemData.linkUrl);
                                                        }
                                                    }
                                                }
                                            ]
                                            // 1. Large Banner Image on Top
                                            ImageView {
                                                visible: ListItemData.linkPreviewImage !== undefined && ListItemData.linkPreviewImage !== ""
                                                imageSource: ListItemData.linkPreviewImage ? ListItemData.linkPreviewImage : ""
                                                preferredWidth: rootMessageItem.listView.displayWidth * 0.66
                                                preferredHeight: ui.du(28.0)
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                scalingMethod: ScalingMethod.AspectFill
                                            }
                                            // 2. Title + Description + Domain below
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                leftPadding: ui.du(1.4)
                                                rightPadding: ui.du(1.4)
                                                topPadding: ui.du(1.0)
                                                bottomPadding: ui.du(1.0)
                                                layout: StackLayout {
                                                    orientation: LayoutOrientation.TopToBottom
                                                }
                                                Label {
                                                    text: (ListItemData.linkTitle && ListItemData.linkTitle !== "") ? ListItemData.linkTitle : (ListItemData.linkDomain ? ListItemData.linkDomain : ListItemData.linkUrl)
                                                    textStyle.fontSize: FontSize.Small
                                                    textStyle.fontWeight: FontWeight.W500
                                                    multiline: true
                                                    autoSize.maxLineCount: 2
                                                    topMargin: 0
                                                    bottomMargin: ui.du(0.3)
                                                }
                                                Label {
                                                    visible: ListItemData.linkDescription !== undefined && ListItemData.linkDescription !== ""
                                                    text: ListItemData.linkDescription ? ListItemData.linkDescription : ""
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: Color.Gray
                                                    multiline: true
                                                    autoSize.maxLineCount: 3
                                                    topMargin: 0
                                                    bottomMargin: ui.du(0.5)
                                                }
                                                Label {
                                                    text: "🔗 " + (ListItemData.linkDomain ? ListItemData.linkDomain : (ListItemData.linkSiteName ? ListItemData.linkSiteName : ""))
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: Color.Gray
                                                    topMargin: ui.du(0.2)
                                                    bottomMargin: 0
                                                }
                                            }
                                        }

                                        Container {
                                            visible:(ListItemData.text !== undefined && ListItemData.text.length > 0)
                                            preferredWidth:{if(ListItemData.type!=="TEXT" && ListItemData.text!==""){
                                                    return rootMessageItem.listView.displayWidth * 0.7}else{return undefined}}  
                                            Label {
                                                text: ListItemData.text
                                                multiline: true
                                                textStyle.fontSize: ListItemData.text.replace(/<[^>]*>/g, '').length < 3 ? FontSize.XLarge : FontSize.Medium;                                                textFormat: TextFormat.Html
                                                topMargin: 0;
                                                bottomMargin: 0;
                                            }
                                        }
                                        // Using a Container to force the time to the bottom right
                                        Container {
                                            horizontalAlignment: HorizontalAlignment.Fill
                                            topMargin: ui.du(0.5)
                                            
                                            layout: DockLayout {}
                                            // 1. GENİŞLİK HESAPLAYICI (Görünmez Yapı)
                                            Container {
                                                opacity: 0.0
                                                preferredHeight: 0.0
                                                
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                
                                                Label { 
                                                    text: ListItemData.reactionsText ? ListItemData.reactionsText : ""
                                                    textStyle.fontSize: FontSize.XSmall 
                                                }
                                                Container { 
                                                    preferredWidth: ui.du(1.5)
                                                }
                                                Label { 
                                                    text: ListItemData.timestamp ? ListItemData.timestamp : ""
                                                    textStyle.fontSize: FontSize.XSmall 
                                                }
                                            }
                                            
                                            // 2. GÖRÜNÜR EMOJİLER (Sol Köşe - Tıklanınca detay çekmecesini açar)
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Left
                                                visible: ListItemData.reactionsText && ListItemData.reactionsText !== ""
                                                rightPadding: ui.du(1.5)
                                                topPadding: ui.du(0.2)
                                                bottomPadding: ui.du(0.2)
                                                gestureHandlers: [
                                                    TapHandler {
                                                        onTapped: {
                                                            var rp = rootMessageItem.listView.rootPage;
                                                            if (!rp.isSelectionMode && ListItemData && ListItemData.id) {
                                                                rp.openReactionsDrawer(ListItemData.id);
                                                            }
                                                        }
                                                    }
                                                ]
                                                Label {
                                                    text: ListItemData.reactionsText ? ListItemData.reactionsText : ""
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: Color.Gray
                                                }
                                            }
                                            
                                            // 3. GÖRÜNÜR SAAT VE TİKLER (Sağ Köşe)
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Right
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                Label {
                                                    text: ListItemData.timestamp ? ListItemData.timestamp : ""
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: Color.Gray
                                                    verticalAlignment: VerticalAlignment.Center
                                                    rightMargin: 0
                                                }
                                                Label {
                                                    visible: ListItemData.isSender === true && ListItemData.isPending === true
                                                    text: "⦿"
                                                    textStyle.fontSize: FontSize.XSmall
                                                    textStyle.color: Color.Gray
                                                    verticalAlignment: VerticalAlignment.Center
                                                    leftMargin: ui.du(0.4)
                                                }
                                                Container {
                                                    visible: ListItemData.isSender === true && ListItemData.isPending !== true
                                                    leftMargin: ui.du(0.3)
                                                    rightMargin: 0
                                                    verticalAlignment: VerticalAlignment.Center
                                                    layout: DockLayout {}
                                                    Label {
                                                        text: "✓"
                                                        textStyle.fontSize: FontSize.XSmall
                                                        textStyle.color: ListItemData.isSeen === true ? Color.create("#34B7F1") : Color.Gray
                                                        horizontalAlignment: HorizontalAlignment.Left
                                                        verticalAlignment: VerticalAlignment.Center
                                                        leftMargin: 0
                                                        rightMargin: 0
                                                    }
                                                    Label {
                                                        visible: ListItemData.isSeen === true
                                                        text: "✓"
                                                        textStyle.fontSize: FontSize.XSmall
                                                        textStyle.color: Color.create("#34B7F1")
                                                        horizontalAlignment: HorizontalAlignment.Left
                                                        verticalAlignment: VerticalAlignment.Center
                                                        leftMargin: 0
                                                        rightMargin: 0
                                                        translationX: ui.du(0.85)
                                                    }
                                                }
                                                Container {
                                                    visible: ListItemData.isSender === true && ListItemData.isPending !== true && ListItemData.isSeen === true
                                                    leftMargin: 0
                                                    preferredWidth: ui.du(0.85)
                                                }
                                            }
                                     }
                                        }
                               }
                                    
                                    // Spacer pushes their messages to the left
                                    Container {
                                        id:marginCont
                                        visible: !ListItemData.isSender
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: 1.0
                                        }
                                        minWidth: ui.du(10.0)
                                    }
                                }
                            }
                        }
                        
                    
                    }
                
                ]
                                
                function itemType(data, indexPath) {
                    if (data.isLoadMore) {
                        return "loadMore";
                    }
                    if (data.isHeader) {
                        return "header"; // Başlık objesi geldiğini belirtir
                    }
                    return "message";    // Normal mesaj
                }
            }
            
            Container{
                id:editCont
                visible: false
                horizontalAlignment: HorizontalAlignment.Fill
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                leftPadding: ui.du(2.0); rightPadding: ui.du(2.0); topPadding: ui.du(1.0); bottomPadding: ui.du(2.0)

                Container {
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }
                    minWidth: ui.du(10.0)
                }
                
                Container {
                    background:Color.create(bubbleColor)
                    leftPadding: ui.du(1.5); rightPadding: ui.du(1.5); topPadding: ui.du(1.0); bottomPadding: ui.du(1.0)
                    layout: StackLayout {
                    }   
                     Label {
                         id: editLabel
                         text: "Edit"
                         multiline: true
                         textStyle.fontSize: FontSize.Medium
                         textFormat: TextFormat.Html
                         topMargin: 0;
                         bottomMargin: 0;
                     
                     }
                }
         }
            
            
            
            // Custom Bottom Bar (Back Button + Emoji + Input + Send/Voice)
            Container {
                id: bottomBar
                visible: (!chatPage.isSearchMode && !readOnly && !chatPage.isSelectionMode)
                background: isDark? Color.create("#282828"):Color.create("#f0f0f0")
                
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                leftPadding: ui.du(1.0); rightPadding: ui.du(1.5); topPadding: ui.du(1.0); bottomPadding: ui.du(1.0)
                
                // 1. Back Button
                /*ImageButton {
                 defaultImageSource: "asset:///images/ic_previous.png"
                 verticalAlignment: VerticalAlignment.Center
                 preferredWidth: ui.du(8.0)
                 preferredHeight: ui.du(8.0)
                 onClicked: {
                 navigationPane.pop(); 
                 }
                 }*/
                
                // 1. Emoji Button
                ImageButton {
                    // Çekmece açıksa klavye ikonuna, kapalıysa emoji ikonuna dönüştür
                    defaultImageSource: chatPage.isEmojiPickerVisible ? isDark?"asset:///images/ic_keyboard.png":"asset:///images/ic_keyboard_dark.png" : isDark?"asset:///images/emoji.png":"asset:///images/emoji_dark.png"
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(8.0)
                    preferredHeight: ui.du(8.0)
                    
                    onClicked: {
                        chatPage.isEmojiPickerVisible = !chatPage.isEmojiPickerVisible;
                        if (chatPage.isEmojiPickerVisible) {
                            // Çekmece açılırken native klavyeyi gizle
                            inputField.loseFocus();
                        } else {
                            // Çekmece kapanırken klavyeyi geri çağır
                            inputField.requestFocus();
                        }
                    }
                    navigation.defaultHighlightEnabled: !disableTrackpadFocus
                }
                
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom}
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    Container {
                        preferredHeight:ui.du(1.0)
                        minHeight:ui.du(1.0)
                        horizontalAlignment: HorizontalAlignment.Fill                        
                        background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                        bottomMargin: 0
                        visible: isReplying
                    }
                    
                    Container {
                        id: replyCont
                        visible: isReplying                                  
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                        bottomMargin: ui.du(0)
                        
                        //topPadding: ui.du(0.5)
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight}
                        Container {
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight}
                            rightPadding: ui.du(0.6)
                            background: isDark?Color.create("#282828"):Color.create("#f0f0f0")
                            Container {                            
                                preferredWidth:ui.du(1.0)
                                minWidth:ui.du(1.0)
                                verticalAlignment: VerticalAlignment.Fill
                                background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                            }
                            Container {
                                preferredWidth:ui.du(1.0)
                                minWidth:ui.du(1.0)
                                verticalAlignment: VerticalAlignment.Fill
                                background: replySender==="You" ? Color.create(darkenColor(primaryColor,50)):Color.Gray
                            }
                            Container {
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1
                                }
                                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                                // İç boşluklar (Padding)
                                leftPadding: ui.du(1.0)
                                rightPadding: ui.du(1.0)
                                topPadding: ui.du(0.5)
                                bottomPadding: ui.du(1.0)
                                
                                Label {
                                    text:replySender
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.Bold
                                    bottomMargin: 0
                                }
                                
                                Label {
                                    text:replyMessage
                                    //text:"doo"
                                    textStyle.fontSize: FontSize.XSmall
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    topMargin: 0
                                    multiline: true
                                    autoSize.maxLineCount: 2
                                    visible: replyMessage != ""
                                    textFormat: TextFormat.Html
                                }
                            }
                            
                            ImageView {
                                visible: replyAttachVisible
                                //preferredWidth: replyAttachWidth
                                //preferredHeight: replyAttachHeight
                                preferredWidth: {if(replyAttachImgUrl.indexOf("asset") !== -1) {return ui.du(8.0)}
                                else{return replyAttachWidth}}
                                preferredHeight: {if(replyAttachImgUrl.indexOf("asset") !== -1) {return ui.du(8.0)}
                                else{return replyAttachHeight}}
                                minWidth: {if(replyAttachImgUrl.indexOf("asset") !== -1) {return ui.du(8.0)}
                                else{return replyAttachWidth}}
                                imageSource: replyAttachImgUrl
                                //imageSource: "asset:///images/ic_view_image.png"
                                horizontalAlignment: HorizontalAlignment.Left
                                verticalAlignment: VerticalAlignment.Fill
                                scalingMethod: ScalingMethod.AspectFit
                                rightMargin: 0
                            
                            
                            }
                            Container {
                                verticalAlignment: VerticalAlignment.Top
                                horizontalAlignment: HorizontalAlignment.Right
                                topPadding: 0
                                bottomPadding: 0
                                leftPadding: ui.du(0.6)
                                rightPadding: ui.du(0.2)
                                layout: DockLayout {}
                                Label {
                                    text: "×"
                                    horizontalAlignment: HorizontalAlignment.Right
                                    verticalAlignment: VerticalAlignment.Top
                                    textStyle.fontSize: FontSize.Large
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.textAlign: TextAlign.Right
                                    textStyle.color: isDark ? Color.create("#cccccc") : Color.create("#555555")
                                    topMargin: 0
                                    bottomMargin: 0
                                    leftMargin: 0
                                    rightMargin: 0
                                    translationY: -ui.du(1.0)
                                }
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            isReplying = false;
                                            replyToMessageID = "";
                                            replyAttachVisible = false;
                                        }
                                    }
                                ]
                            }
                        }
                        
                        Container {
                            preferredWidth: ui.du(1.0)
                            minWidth: ui.du(1.0)
                            verticalAlignment: VerticalAlignment.Fill
                            background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                        }
                    }
                    
                    Container {
                        id:attachCont
                        //property string upperType: ListItemData.type ? ListItemData.type.toString().toUpperCase() : ""
                        visible: attachSending
                        
                        horizontalAlignment: HorizontalAlignment.Fill
                        
                        layout: StackLayout {
                            orientation: LayoutOrientation.LeftToRight
                        }
                        
                        Container {                            
                            preferredWidth:ui.du(1.0)
                            minWidth:ui.du(1.0)
                            verticalAlignment: VerticalAlignment.Fill
                            background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                        }
                        
                        Container {
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout {
                                orientation: LayoutOrientation.TopToBottom
                            }
                            
                            Container {                            
                                preferredHeight:ui.du(1.0)
                                minHeight:ui.du(1.0)
                                horizontalAlignment: HorizontalAlignment.Fill
                                background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                            }
                            
                            Container {
                                //visible:(ListItemData.localImagePath === undefined || ListItemData.localImagePath === "")
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                background: isDark?Color.create("#282828"):Color.create("#f0f0f0")
                                leftPadding: ui.du(1.0)
                                rightPadding: ui.du(1.0)
                                topPadding: ui.du(0.5)
                                bottomPadding: ui.du(1.0)                           
                                layout: StackLayout {
                                    orientation: LayoutOrientation.LeftToRight
                                }
                                ImageView {
                                    imageSource: {
                                    if(attachFileType=="IMAGE") return attachUrl
                                    else if(attachFileType=="VIDEO") return "asset:///images/ic_doctype_video.png"
                                    else if(attachFileType=="AUDIO") return "asset:///images/ic_doctype_music.png"
                                        else "asset:///images/ic_doctype_generic.png"
                                    }
                                    minWidth: ui.du(10.0)
                                    //minHeight: ui.du(10.0)
                                    preferredWidth: ui.du(10.0)
                                    //preferredHeight: ui.du(10.0)                                   
                                    horizontalAlignment: HorizontalAlignment.Left
                                    verticalAlignment: VerticalAlignment.Center
                                    scalingMethod: ScalingMethod.AspectFit
                                    filterColor: {
                                        var ext = attachExtension;
                                        if (ext === "JPG" || ext === "JPEG" || ext === "PNG"){
                                            return undefined
                                        }
                                        else if (ext === "PDF") {
                                            return Color.create("#D32F2F")
                                        } else if (ext === "XLS" || ext === "XLSX") {
                                            return Color.create("#388E3C")
                                        } else if (ext === "DOC" || ext === "DOCX") {
                                            return Color.create("#1976D2")
                                        } else if (ext === "PPT" || ext === "PPTX") {
                                            return Color.create("#E64A19");
                                        } else if (ext === "ZIP" || ext === "RAR" || ext === "7Z") {
                                            return Color.create("#FBC02D");
                                        } else {
                                            return Color.DarkGray; // Tanımsız türler için varsayılan
                                        }
                                    }
                                }
                                
                                Container {
                                    layoutProperties: StackLayoutProperties {
                                        spaceQuota:1.0
                                    }
                                    leftPadding: ui.du(1.0)
                                    Container {
                                        //visible: !ListItemData.isDownloading                                     
                                        layout: StackLayout {
                                            orientation: LayoutOrientation.TopToBottom
                                        }
                                        
                                        Label {
                                            text:attachFileName
                                            textStyle.fontSize: FontSize.Small                                            
                                            horizontalAlignment: HorizontalAlignment.Left
                                            multiline: true
                                            autoSize.maxLineCount: 2
                                        }
                                        Label {
                                            text:attachFileSizeStr+" • "+attachExtension
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: Color.DarkGray                                        
                                            topMargin: 0
                                        }
                                    }
                                }
                                
                                Container {
                                    verticalAlignment: VerticalAlignment.Top
                                    horizontalAlignment: HorizontalAlignment.Right
                                    topPadding: 0
                                    bottomPadding: 0
                                    leftPadding: ui.du(0.6)
                                    rightPadding: ui.du(0.2)
                                    layout: DockLayout {}
                                    Label {
                                        text: "×"
                                        horizontalAlignment: HorizontalAlignment.Right
                                        verticalAlignment: VerticalAlignment.Top
                                        textStyle.fontSize: FontSize.Large
                                        textStyle.fontWeight: FontWeight.W500
                                        textStyle.textAlign: TextAlign.Right
                                        textStyle.color: isDark ? Color.create("#cccccc") : Color.create("#555555")
                                        topMargin: 0
                                        bottomMargin: 0
                                        leftMargin: 0
                                        rightMargin: 0
                                        translationY: -ui.du(1.0)
                                    }
                                    gestureHandlers: [
                                        TapHandler {
                                            onTapped: {
                                                attachSending = false;
                                                attachUrl = "";
                                                var inText= inputField.text;
                                                inputField.text =""
                                                sendButtonUrl = "asset:///images/ic_microphone.png";
                                                inputField.text = inText;
                                            }
                                        }
                                    ]
                                }
                            
                            }
                            
                            Container {                            
                                preferredHeight:ui.du(1.0)
                                minHeight:ui.du(1.0)
                                horizontalAlignment: HorizontalAlignment.Fill
                                background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                            }
                            
                        }
                        
                        Container {                            
                            preferredWidth:ui.du(1.0)
                            minWidth:ui.du(1.0)
                            verticalAlignment: VerticalAlignment.Fill
                            background: isDark?Color.create("#202020"):Color.create("#f5f5f5")
                        }
                        
                        
                    }                    
                    
                    // 2. Text Input (hidden while recording voice note)
                    TextArea {
                        id: inputField
                        visible: !chatPage.isRecordingVoice
                        hintText: "Enter text"
                        verticalAlignment: VerticalAlignment.Center
                        
                        // Plain Text modunda kalması satır atlamalarının yapıştırırken korunmasını sağlar
                        textFormat: TextFormat.Plain
                        
                        onTextChanging: {
                            chatPage.hasInputText = (text && text.trim().length > 0);
                            if (chatPage.hasInputText) {
                                sendButtonUrl = isDark ? "asset:///images/ic_send.png" : "asset:///images/ic_send_dark.png";
                            } else {
                                sendButtonUrl = "asset:///images/ic_microphone.png";
                            }
                        }
                        onTextChanged: {
                            chatPage.hasInputText = (text && text.trim().length > 0);
                        }
                        
                        onFocusedChanged: {
                            if (focused) {
                                chatPage.isEmojiPickerVisible = false;
                                if (messageModel.size() > 0) {
                                    listView.scrollToItem([ messageModel.size() - 1 ], ScrollAnimation.Default);
                                }
                            }
                            
                        }
                        
                        autoSize.maxLineCount: 8
                        input.submitKey: SubmitKey.None
                        topMargin: ui.du(0)
                        topPadding: isReplying ? ui.du(3) : undefined
                   
                    }

                    // 2b. Voice Recording Bar (shown while recording)
                    Container {
                        visible: chatPage.isRecordingVoice
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Center
                        leftPadding: ui.du(1.5)
                        rightPadding: ui.du(1.0)
                        topPadding: ui.du(1.2)
                        bottomPadding: ui.du(1.2)
                        layout: StackLayout {
                            orientation: LayoutOrientation.LeftToRight
                        }
                        ImageButton {
                            defaultImageSource: "asset:///images/ic_cancel.png"
                            preferredWidth: ui.du(6.5)
                            preferredHeight: ui.du(6.5)
                            verticalAlignment: VerticalAlignment.Center
                            onClicked: {
                                chatPage.isRecordingVoice = false;
                                dat.cancelVoiceRecording();
                            }
                        }
                        Label {
                            text: "🔴 " + chatPage.voiceRecordTime
                            textStyle.color: Color.Red
                            textStyle.fontWeight: FontWeight.Bold
                            textStyle.fontSize: FontSize.Medium
                            verticalAlignment: VerticalAlignment.Center
                            leftMargin: ui.du(1.5)
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                        }
                    }
                }
                
                // 3. Attach Button
                ImageButton {
                    id:attachButton
                    visible: !chatPage.isRecordingVoice
                    defaultImageSource: isDark? "asset:///images/ic_attach.png":"asset:///images/ic_attach_dark.png"
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(7.0)
                    preferredHeight: ui.du(7.0)
                    onClicked: {
                        // navigationPane nesnesinin ana NavigationPane id'niz olduğundan emin olun
                        var attachmentPage = attachmentPageDefinition.createObject();
                        attachmentPage.chatPageRef = chatPage;
                        attachmentPage.accountID = chatPage.accountID;
                        attachmentPage.chatID = chatPage.chatID;
                        navigationPane.push(attachmentPage);
                    }
                    navigation.defaultHighlightEnabled: !disableTrackpadFocus
                }
                
                // 3b. Cancel Edit Button (next to confirm edit button)
                ImageButton {
                    id: cancelEditButton
                    visible: isEditing
                    defaultImageSource: "asset:///images/ic_cancel.png"
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(8.0)
                    preferredHeight: ui.du(8.0)
                    onClicked: {
                        isEditing = false;
                        editCont.visible = false;
                        attachButton.visible = true;
                        inputField.text = "";
                        inputField.requestFocus();
                        listView.opacity = 1.0;
                        sendButtonUrl = "asset:///images/ic_microphone.png";
                    }
                    navigation.defaultHighlightEnabled: !disableTrackpadFocus
                }

                // 4. Send/Voice Button
                ImageButton {
                    id: sendButton
                    defaultImageSource: {
                        if (chatPage.isRecordingVoice) {
                            return isDark ? "asset:///images/ic_send.png" : "asset:///images/ic_send_dark.png";
                        } else if (isEditing) {
                            return "asset:///images/ic_done.png";
                        } else if (attachSending || chatPage.hasInputText) {
                            return isDark ? "asset:///images/ic_send.png" : "asset:///images/ic_send_dark.png";
                        } else {
                            return isDark ? "asset:///images/ic_microphone.png" : "asset:///images/ic_microphone_dark.png";
                        }
                    }
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(8.0)
                    preferredHeight: ui.du(8.0)
                    leftPadding: 0
                    leftMargin: 0
                    
                    onClicked: {
                        var displayMsg = inputField.text.trim();
                        if (chatPage.isRecordingVoice) {
                            chatPage.isRecordingVoice = false;
                            var vPendingID = "pending_" + new Date().getTime();
                            var vTimeS = Qt.formatDateTime(new Date(), "hh:mm");
                            var vLocalPath = dat.stopAndSendVoiceRecording(chatPage.accountID, chatPage.chatID, vPendingID, chatPage.replyToMessageID);
                            if (vLocalPath && vLocalPath !== "") {
                                var vPendingMsg = {
                                    "id": vPendingID,
                                    "chatID": chatID,
                                    "accountID": accountID,
                                    "text": "",
                                    "isSender": true,
                                    "isSeen": false,
                                    "isDelivered": false,
                                    "isPending": true,
                                    "type": "AUDIO",
                                    "timestamp": vTimeS,
                                    "hasMention": chatPage.isReplying ? true : false,
                                    "mentionSenderName": chatPage.isReplying ? (chatPage.replySender ? chatPage.replySender : "Unknown") : "",
                                    "mentionText": chatPage.isReplying ? (chatPage.replyMessage ? chatPage.replyMessage : "") : "",
                                    "isMentionImg": chatPage.replyAttachVisible,
                                    "mentionImgRatio": chatPage.replyAttachRatio,
                                    "mentionImgLocalUrl": chatPage.replyAttachImgUrl,
                                    "extension": ".wav",
                                    "isDownloading": true,
                                    "fileName": "voice_message.wav",
                                    "fileSizeStr": chatPage.voiceRecordTime,
                                    "localImagePath": vLocalPath
                                };
                                if (mainRef && typeof mainRef.addActiveUpload === "function") {
                                    mainRef.addActiveUpload(vPendingID, vPendingMsg);
                                }
                                messageModel.append(vPendingMsg);
                                listView.scrollToItem([ messageModel.size() - 1 ], ScrollAnimation.Default);
                            }
                            chatPage.replyToMessageID = "";
                            chatPage.isReplying = false;
                            replyAttachVisible = false;
                            sendButtonUrl = "asset:///images/ic_microphone.png";
                        } else if (!isEditing && !attachSending && displayMsg.length === 0) {
                            if (dat.startVoiceRecording()) {
                                chatPage.voiceRecordTime = "0:00";
                                chatPage.isRecordingVoice = true;
                            }
                        } else if (!isEditing && (attachSending || displayMsg.length > 0)) {
                            var outgoingMsg = "";
                            if (displayMsg.length > 0) {
                                outgoingMsg = formatToOutgoingMarkdown(displayMsg);
                                displayMsg = formatToHtml(displayMsg);
                                displayMsg = "<font face=\"Slate Pro\">" + displayMsg + "</font>";
                            }
                            
                            var type;
                            if (!attachSending) type = "TEXT";
                            else type = attachFileType;
                            
                            inputField.text = "";
                            inputField.requestFocus();
                            var pendingMsgID = "pending_" + new Date().getTime();
                            var timeS = Qt.formatDateTime(new Date(), "hh:mm");
                            
                            var rawOutgoingTrim = outgoingMsg.trim();
                            var pHasLink = false;
                            var pLinkUrl = "";
                            var pLinkDomain = "";
                            if (type === "TEXT" && rawOutgoingTrim.length > 0) {
                                var urlMatch = rawOutgoingTrim.match(/(https?:\/\/[^\s<>"'\)\]]+)/i);
                                if (urlMatch && urlMatch[1]) {
                                    pLinkUrl = urlMatch[1].replace(/[.,;!?)]+$/, "");
                                    var isMapLink = /maps\.google\.|google\.com\/maps|maps\.apple\.com|openstreetmap\.org/i.test(pLinkUrl);
                                    if (!isMapLink) {
                                        pHasLink = true;
                                        var hostMatch = pLinkUrl.match(/^https?:\/\/(?:www\.)?([^\/:?#]+)/i);
                                        pLinkDomain = hostMatch ? hostMatch[1] : pLinkUrl;
                                        if (rawOutgoingTrim.toLowerCase() === pLinkUrl.toLowerCase() || rawOutgoingTrim.toLowerCase() === (pLinkUrl + "/").toLowerCase()) {
                                            displayMsg = "";
                                        }
                                    }
                                }
                            }

                            // === OPTIMISTIC UI ===
                            var pendingMsg = {
                                "id": pendingMsgID,
                                "chatID": chatID,
                                "accountID": accountID,
                                "text": displayMsg,
                                "isSender": true,
                                "isSeen": false,
                                "isDelivered": false,
                                "isPending": true,
                                "type": type,
                                "timestamp": timeS,
                                "hasLinkPreview": pHasLink,
                                "linkUrl": pLinkUrl,
                                "linkDomain": pLinkDomain,
                                "linkTitle": pHasLink ? pLinkDomain : "",
                                "linkDescription": "",
                                "linkSiteName": pLinkDomain,
                                "linkPreviewImage": "",
                                
                                "hasMention": chatPage.isReplying ? true : false,
                                "mentionSenderName": chatPage.isReplying ? (chatPage.replySender ? chatPage.replySender : "Unknown") : "",
                                "mentionText": chatPage.isReplying ? (chatPage.replyMessage ? chatPage.replyMessage : "") : "",
                                "isMentionImg": chatPage.replyAttachVisible,
                                "mentionImgRatio": chatPage.replyAttachRatio,
                                "mentionImgLocalUrl": chatPage.replyAttachImgUrl,
                                
                                "extension": "." + attachExtension.toLowerCase(),
                                "isDownloading": true,
                                "fileName": attachFileName,
                                "fileSizeStr": attachFileSizeStr,
                                "localImagePath": attachUrl,
                                "size": type == "IMAGE" ? attachImageSize : {}
                            };
                          
                            if (type == "TEXT") {
                                dat.sendMessage(chatPage.accountID, chatPage.chatID, pendingMsgID, outgoingMsg, {}, chatPage.replyToMessageID);
                            } else {
                                // 1. Ekli dosya ise main.qml üzerindeki activeUploads'a kaydet
                                if (mainRef && typeof mainRef.addActiveUpload === "function") {
                                    mainRef.addActiveUpload(pendingMsgID, pendingMsg);
                                }
                                dat.uploadAssetAndSend(attachUrl, accountID, chatID, outgoingMsg, pendingMsgID, chatPage.replyToMessageID);
                            }
                            
                            // 2. Anlık açık olan chat ekranına ekle
                            messageModel.append(pendingMsg);
                            listView.scrollToItem([ messageModel.size() - 1 ], ScrollAnimation.Default);
                            
                            chatPage.replyToMessageID = "";
                            chatPage.isReplying = false;
                            replyAttachVisible = false;
                            attachSending = false;
                            sendButtonUrl = "asset:///images/ic_microphone.png";
                        }else if (isEditing && displayMsg.length > 0){
                            var outgoingMsg = formatToOutgoingMarkdown(displayMsg);
                            isEditing=false;
                            editCont.visible=false;
                            attachButton.visible=true;
                            inputField.text = "";
                            inputField.requestFocus();
                            listView.opacity=1.0;
                            sendButtonUrl="asset:///images/ic_microphone.png";
                            dat.editMessage(chatID, editMsgID, outgoingMsg);
                        }
                    }
                    navigation.defaultHighlightEnabled: !disableTrackpadFocus
                }
            }
            
            // Multi-Select Forward Action Bar
            Container {
                id: selectionBar
                visible: chatPage.isSelectionMode
                horizontalAlignment: HorizontalAlignment.Fill
                background: isDark ? Color.create("#1f2c34") : Color.create("#e8f5e9")
                leftPadding: ui.du(2.0)
                rightPadding: ui.du(2.0)
                topPadding: ui.du(1.4)
                bottomPadding: ui.du(1.4)
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }

                Container {
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(7.5)
                    minWidth: ui.du(7.5)
                    maxWidth: ui.du(7.5)
                    preferredHeight: ui.du(7.5)
                    minHeight: ui.du(7.5)
                    maxHeight: ui.du(7.5)
                    layout: DockLayout {}
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: -1
                    }
                    gestureHandlers: [
                        TapHandler {
                            onTapped: {
                                chatPage.exitSelectionMode();
                            }
                        }
                    ]

                    ImageView {
                        imageSource: "asset:///images/ic_cancel.png"
                        filterColor: isDark ? Color.White : Color.create("#1b5e20")
                        preferredWidth: ui.du(5.5)
                        minWidth: ui.du(5.5)
                        maxWidth: ui.du(5.5)
                        preferredHeight: ui.du(5.5)
                        minHeight: ui.du(5.5)
                        maxHeight: ui.du(5.5)
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        scalingMethod: ScalingMethod.AspectFit
                    }
                }

                Label {
                    text: chatPage.selectedMsgCount + " selected"
                    verticalAlignment: VerticalAlignment.Center
                    leftMargin: ui.du(2.0)
                    textStyle.fontWeight: FontWeight.W500
                    textStyle.fontSize: FontSize.Medium
                    textStyle.color: isDark ? Color.White : Color.create("#1b5e20")
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }
                }

                Container {
                    verticalAlignment: VerticalAlignment.Center
                    background: chatPage.selectedMsgCount > 0 ? Color.create("#25D366") : Color.create("#66888888")
                    opacity: chatPage.selectedMsgCount > 0 ? 1.0 : 0.5
                    leftPadding: ui.du(2.0)
                    rightPadding: ui.du(2.4)
                    topPadding: ui.du(1.2)
                    bottomPadding: ui.du(1.2)
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: -1
                    }
                    gestureHandlers: [
                        TapHandler {
                            onTapped: {
                                if (chatPage.selectedMsgCount > 0) {
                                    chatPage.openForwardForSelected();
                                }
                            }
                        }
                    ]

                    ImageView {
                        imageSource: "asset:///images/ic_forward.png"
                        preferredWidth: ui.du(4.2)
                        preferredHeight: ui.du(4.2)
                        verticalAlignment: VerticalAlignment.Center
                        scalingMethod: ScalingMethod.AspectFit
                    }

                    Label {
                        text: "Forward"
                        leftMargin: ui.du(1.2)
                        verticalAlignment: VerticalAlignment.Center
                        textStyle.color: Color.White
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.fontSize: FontSize.Small
                    }
                }
            }

            // Alt çubuğu (Bottom Bar) kapatan '}' ayracının hemen altına ekleyin:
            
            Container {
                id: emojiPickerContainer
                visible: chatPage.isEmojiPickerVisible
                horizontalAlignment: HorizontalAlignment.Fill
                // Native klavyenin yaklaşık kapladığı alan boyutunda sabit bir yükseklik
                preferredHeight: ui.sdu(43.0)
                
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }
                
                ListView {
                    id: emojiListView
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    
                    layout: GridListLayout {
                        columnCount: 7
                        cellAspectRatio: 1.0
                    }
                    
                    dataModel: ArrayDataModel {
                        id: emojiPickerModel
                    }
                    
                    listItemComponents: [
                        ListItemComponent {
                            type: "" 
                            
                            Container {
                                layout: DockLayout {}
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                
                                // YENİ EKLENEN KISIM: Seçili olma veya basılma durumuna göre arka plan rengi
                                background: ListItem.selected || ListItem.active ? Color.create("#C0C0C0") : Color.Transparent
                                
                                Label {
                                    text: ListItemData.emoji
                                    textStyle.fontSize: FontSize.XLarge
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                }
                            }
                        }
                    ]
                    
                    onTriggered: {
                        var selectedEmoji = dataModel.data(indexPath);
                        // Seçilen emojiyi inputField içerisindeki mevcut metnin sonuna ekle
                        inputField.text = inputField.text + selectedEmoji.emoji;
                        emojiManager.recordRecentEmoji(selectedEmoji.emoji);
                    }
                }
                
                Container {
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    id: categoryBar
                    property string activeCategory: "Recent"
                    background: isDark ? Color.create("#282828"):Color.create("#f0f0f0")
                    bottomPadding: ui.sdu(1.0)
                    topPadding: ui.sdu(1.0)
                    leftPadding: ui.sdu(1.0)
                    rightPadding: ui.sdu(1.0)
                    // 0. Recent
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)

                        ImageView {
                            imageSource: "asset:///images/recent.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Recent" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Recent";
                                    filterByCategory("Recent");
                                }
                            }
                        }
                    }

                    // 1. Smileys & People
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        // Eğer aktif kategori buysa farklı, değilse şeffaf arka plan
                        //background: categoryBar.activeCategory === "Smileys & People" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/smile.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Smileys & People" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Smileys & People";
                                    filterByCategory("Smileys & People");
                                }
                            }
                        }
                        
                        
                    }
                    
                    // 2. Animals & Nature
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Animals & Nature" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/nature.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Animals & Nature" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Animals & Nature";
                                    filterByCategory("Animals & Nature");
                                }
                            }
                        }
                    }
                    
                    // 3. Food & Drink
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Food & Drink" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/food.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Food & Drink" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Food & Drink";
                                    filterByCategory("Food & Drink");
                                }
                            }
                        }
                    }
                    
                    // 4. Activity
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Activity" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/activity.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Activity" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Activity";
                                    filterByCategory("Activity");
                                }
                            }
                        }
                    }
                    
                    // 5. Travel & Places
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Travel & Places" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/travel.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Travel & Places" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Travel & Places";
                                    filterByCategory("Travel & Places");
                                }
                            }
                        }
                    }
                    
                    // 6. Objects
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Objects" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/objects.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Objects" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Objects";
                                    filterByCategory("Objects");
                                }
                            }
                        }
                    }
                    
                    // 7. Symbols
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Symbols" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/symbols.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Symbols" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Symbols";
                                    filterByCategory("Symbols");
                                }
                            }
                        }
                    }
                    
                    // 8. Flags
                    Container {
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        layout: DockLayout {}
                        preferredHeight: ui.sdu(7.0)
                        
                        //background: categoryBar.activeCategory === "Flags" ? Color.create("#454545") : Color.Transparent
                        
                        ImageView {
                            imageSource: "asset:///images/flag.png"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            filterColor: categoryBar.activeCategory === "Flags" ? Color.create(primaryColor) : isDark ? undefined : Color.create("#282828")
                            scalingMethod: ScalingMethod.AspectFit
                            onTouch: {
                                if (event.touchType == TouchType.Up) {
                                    categoryBar.activeCategory = "Flags";
                                    filterByCategory("Flags");
                                }
                            }
                        }
                    }
                }
            }
        }
        
        Container {
            id: chatInfo
        }

        // WhatsApp-style scrollable Reactions Details Bottom Drawer
        Container {
            id: reactionsDrawerOverlay
            visible: chatPage.isReactionsDrawerVisible
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            layout: DockLayout {}

            // Dimmed backdrop (tap outside to dismiss)
            Container {
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                background: Color.create("#88000000")
                gestureHandlers: [
                    TapHandler {
                        onTapped: {
                            chatPage.closeReactionsDrawer();
                        }
                    }
                ]
            }

            // Sliding Bottom Sheet Panel
            Container {
                id: reactionsDrawerPanel
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Bottom
                preferredHeight: displayInfo.pixelSize.height * 0.52
                maxHeight: displayInfo.pixelSize.height * 0.62
                background: isDark ? Color.create("#182229") : Color.White
                leftPadding: ui.sdu(2.5)
                rightPadding: ui.sdu(2.5)
                topPadding: ui.sdu(1.4)
                bottomPadding: ui.sdu(1.4)
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }

                animations: [
                    TranslateTransition {
                        id: reactionsSlideIn
                        target: reactionsDrawerPanel
                        fromY: ui.sdu(45.0)
                        toY: 0.0
                        duration: 200
                        easingCurve: StockCurve.CubicOut
                    }
                ]

                // Drag handle pill (tap to dismiss)
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    preferredWidth: ui.sdu(9.0)
                    minWidth: ui.sdu(9.0)
                    maxWidth: ui.sdu(9.0)
                    preferredHeight: ui.sdu(0.7)
                    minHeight: ui.sdu(0.7)
                    maxHeight: ui.sdu(0.7)
                    bottomMargin: ui.sdu(1.5)
                    background: Color.create("#66888888")
                    gestureHandlers: [
                        TapHandler {
                            onTapped: {
                                chatPage.closeReactionsDrawer();
                            }
                        }
                    ]
                }

                // Header: "3 reactions"
                Label {
                    text: chatPage.reactionsTotalCount === 1
                          ? "1 reaction"
                          : (chatPage.reactionsTotalCount + " reactions")
                    textStyle.fontSize: FontSize.Large
                    textStyle.fontWeight: FontWeight.W500
                    textStyle.color: isDark ? Color.White : Color.create("#111111")
                    bottomMargin: ui.sdu(1.2)
                }

                // Horizontal scrollable filter chips (+ / All / emoji counts)
                ListView {
                    id: reactionChipsListView
                    dataModel: reactionChipsModel
                    horizontalAlignment: HorizontalAlignment.Fill
                    preferredHeight: ui.sdu(7.8)
                    minHeight: ui.sdu(7.8)
                    maxHeight: ui.sdu(7.8)
                    bottomMargin: ui.sdu(1.2)
                    layout: StackListLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }

                    property bool isDarkMode: chatPage.isDark
                    property variant primaryColorObj: Color.create(chatPage.primaryColor)

                    onTriggered: {
                        var ch = reactionChipsModel.data(indexPath);
                        if (!ch) return;
                        if (ch.chipType === "add") {
                            if (ch.disabled === true) return;
                            var targetMsgId = chatPage.activeReactionsMsgId;
                            chatPage.closeReactionsDrawer();
                            chatPage.openEmojiPickerForMessage(chatPage.chatID, targetMsgId);
                        } else if (ch.chipType === "all") {
                            chatPage.applyReactionFilter("");
                        } else {
                            chatPage.applyReactionFilter(ch.cleanKey);
                        }
                    }

                    listItemComponents: [
                        ListItemComponent {
                            type: ""
                            Container {
                                id: chipItemRoot
                                rightPadding: ui.sdu(1.4)
                                verticalAlignment: VerticalAlignment.Center

                                Container {
                                    verticalAlignment: VerticalAlignment.Center
                                    preferredHeight: ui.sdu(6.0)
                                    minHeight: ui.sdu(6.0)
                                    maxHeight: ui.sdu(6.0)
                                    minWidth: ListItemData.chipType === "add" ? ui.sdu(9.0) : ui.sdu(8.0)
                                    leftPadding: ui.sdu(2.2)
                                    rightPadding: ui.sdu(2.2)
                                    opacity: ListItemData.disabled === true ? 0.35 : 1.0
                                    background: ListItemData.selected
                                                ? chipItemRoot.ListItem.view.primaryColorObj
                                                : (chipItemRoot.ListItem.view.isDarkMode ? Color.create("#253239") : Color.create("#eeeeee"))
                                    layout: DockLayout {}

                                    ImageView {
                                        visible: ListItemData.chipType === "add"
                                        imageSource: chipItemRoot.ListItem.view.isDarkMode ? "asset:///images/emoji.png" : "asset:///images/emoji_dark.png"
                                        preferredWidth: ui.sdu(4.0)
                                        minWidth: ui.sdu(4.0)
                                        maxWidth: ui.sdu(4.0)
                                        preferredHeight: ui.sdu(4.0)
                                        minHeight: ui.sdu(4.0)
                                        maxHeight: ui.sdu(4.0)
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                        scalingMethod: ScalingMethod.AspectFit
                                    }

                                    Label {
                                        visible: ListItemData.chipType !== "add"
                                        text: ListItemData.label
                                        textStyle.fontSize: FontSize.Small
                                        textStyle.fontWeight: ListItemData.selected ? FontWeight.W500 : FontWeight.Normal
                                        textStyle.color: ListItemData.selected
                                                         ? Color.White
                                                         : (chipItemRoot.ListItem.view.isDarkMode ? Color.create("#e0e0e0") : Color.create("#222222"))
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                    }
                                }
                            }
                        }
                    ]
                }

                // "Details" section header
                Label {
                    text: "Details"
                    textStyle.fontSize: FontSize.Medium
                    textStyle.fontWeight: FontWeight.W500
                    textStyle.color: isDark ? Color.White : Color.create("#111111")
                    bottomMargin: ui.sdu(0.8)
                }

                // Scrollable list of reactors
                ListView {
                    id: reactionDetailsListView
                    dataModel: reactionDetailsModel
                    horizontalAlignment: HorizontalAlignment.Fill
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }

                    property bool isDarkMode: chatPage.isDark
                    property variant primaryColorObj: Color.create(chatPage.primaryColor)
                    property bool isRoomReadOnly: chatPage.readOnly

                    onTriggered: {
                        var item = reactionDetailsModel.data(indexPath);
                        if (!item) return;
                        if (item.isSelf && !chatPage.readOnly) {
                            var targetMsgId = chatPage.activeReactionsMsgId;
                            chatPage.closeReactionsDrawer();
                            dat.removeReaction(chatPage.chatID, targetMsgId, item.rawKey);
                        }
                    }

                    listItemComponents: [
                        ListItemComponent {
                            type: ""
                            CustomListItem {
                                id: reactorRow
                                dividerVisible: false
                                highlightAppearance: HighlightAppearance.Frame

                                Container {
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    verticalAlignment: VerticalAlignment.Center
                                    topPadding: ui.sdu(1.3)
                                    bottomPadding: ui.sdu(1.3)
                                    layout: StackLayout {
                                        orientation: LayoutOrientation.LeftToRight
                                    }

                                    // Bounded circular avatar
                                    Container {
                                        preferredWidth: ui.sdu(9.2)
                                        minWidth: ui.sdu(9.2)
                                        maxWidth: ui.sdu(9.2)
                                        preferredHeight: ui.sdu(9.2)
                                        minHeight: ui.sdu(9.2)
                                        maxHeight: ui.sdu(9.2)
                                        verticalAlignment: VerticalAlignment.Center
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: -1
                                        }
                                        layout: DockLayout {}
                                        background: (!ListItemData.avatarUrl || ListItemData.avatarUrl === "") ? Color.create("#2b6cb0") : Color.Transparent

                                        Label {
                                            visible: !ListItemData.avatarUrl || ListItemData.avatarUrl === ""
                                            text: ListItemData.avatarInitial
                                            horizontalAlignment: HorizontalAlignment.Center
                                            verticalAlignment: VerticalAlignment.Center
                                            textStyle.color: Color.White
                                            textStyle.fontWeight: FontWeight.Bold
                                            textStyle.fontSize: FontSize.Medium
                                        }

                                        ImageView {
                                            visible: ListItemData.avatarUrl !== "" && ListItemData.avatarUrl !== undefined
                                            imageSource: ListItemData.avatarUrl
                                            preferredWidth: ui.sdu(9.2)
                                            minWidth: ui.sdu(9.2)
                                            maxWidth: ui.sdu(9.2)
                                            preferredHeight: ui.sdu(9.2)
                                            minHeight: ui.sdu(9.2)
                                            maxHeight: ui.sdu(9.2)
                                            scalingMethod: ScalingMethod.AspectFill
                                            horizontalAlignment: HorizontalAlignment.Center
                                            verticalAlignment: VerticalAlignment.Center
                                        }

                                        ImageView {
                                            imageSource: "asset:///images/wPro.png"
                                            filterColor: reactorRow.ListItem.view.isDarkMode ? Color.create("#182229") : Color.White
                                            preferredWidth: ui.sdu(9.2)
                                            minWidth: ui.sdu(9.2)
                                            maxWidth: ui.sdu(9.2)
                                            preferredHeight: ui.sdu(9.2)
                                            minHeight: ui.sdu(9.2)
                                            maxHeight: ui.sdu(9.2)
                                            horizontalAlignment: HorizontalAlignment.Center
                                            verticalAlignment: VerticalAlignment.Center
                                        }
                                    }

                                    // Name + "Tap to remove" subtitle
                                    Container {
                                        leftMargin: ui.sdu(2.0)
                                        rightMargin: ui.sdu(1.5)
                                        verticalAlignment: VerticalAlignment.Center
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: 1.0
                                        }
                                        layout: StackLayout {
                                            orientation: LayoutOrientation.TopToBottom
                                        }

                                        Label {
                                            text: ListItemData.displayName
                                            textStyle.fontSize: FontSize.Medium
                                            textStyle.fontWeight: FontWeight.W500
                                            textStyle.color: reactorRow.ListItem.view.isDarkMode ? Color.White : Color.create("#111111")
                                            bottomMargin: 0
                                            multiline: false
                                        }

                                        Label {
                                            visible: ListItemData.isSelf === true && !reactorRow.ListItem.view.isRoomReadOnly
                                            text: "Tap to remove"
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: Color.create("#888888")
                                            topMargin: ui.sdu(0.2)
                                        }
                                    }

                                    // Right-side reaction emoji
                                    Label {
                                        text: ListItemData.cleanKey
                                        textStyle.fontSize: FontSize.Large
                                        verticalAlignment: VerticalAlignment.Center
                                        layoutProperties: StackLayoutProperties {
                                            spaceQuota: -1
                                        }
                                    }
                                }
                            }
                        }
                    ]
                }
            }
        }
                
    }
    
    attachedObjects: [
        SystemToast {
            id: downloadErrorToast
            body: ""
        },
        TitleBar {
            id: titleBar
            title: chatPage.chatTitle
        },
        DisplayInfo {
            id: displayInfo
        },
        ArrayDataModel {
            id: messageModel
        },
        ArrayDataModel {
            id: reactionChipsModel
        },
        ArrayDataModel {
            id: reactionDetailsModel
        },
        ComponentDefinition {
            id: attachmentPageDefinition
            source: "attach.qml"
        },
        ComponentDefinition {
            id: chatInfoDefinition
            source: "chatInfo.qml"
        },
        ComponentDefinition {
            id: mapViewerDefinition
            source: "MapPage.qml"
        },
        ComponentDefinition {
            id: emPageDefinition
            source: "emoji.qml"
        },
        ComponentDefinition {
            id: infoPageDefinition
            source: "messageInfo.qml"
        },
        ComponentDefinition {
            id: forwardSheetDefinition
            source: "ForwardSheet.qml"
        },
        Sheet {
            id: forwardSheet
        },
        SystemDialog {
            id: deleteConfirmDialog
            title: "Delete Message"
            confirmButton.label: "For everyone"
            customButton.label: "For me"
            cancelButton.label: "Cancel"
            onFinished: {
                if (value == SystemUiResult.ConfirmButtonSelection) {
                    dat.deleteMessage(chatPage.pendingDeleteChatId, chatPage.pendingDeleteMsgId, true);
                } else if (value == SystemUiResult.CustomButtonSelection) {
                    dat.deleteMessage(chatPage.pendingDeleteChatId, chatPage.pendingDeleteMsgId, false);
                }
                chatPage.pendingDeleteChatId = "";
                chatPage.pendingDeleteMsgId = "";
            }
        }
    
    ]
    
    function scrollToTargetMessage() {
        if (! chatPage.targetMessageID || chatPage.targetMessageID === "" || messageModel.size() === 0) return;
        
        var foundIndex = -1;
        for (var i = 0; i < messageModel.size(); i ++) {
            var item = messageModel.value(i);
            if (item && item.id === chatPage.targetMessageID) {
                foundIndex = i;
                break;
            }
        }
        
        if (foundIndex !== -1) {
            // Eğer hedef mesaj listenin en sonundaki mesaj ise doğrudan listenin tabanına kaydır
            if (foundIndex === messageModel.size() - 1) {
                listView.scrollToPosition(ScrollPosition.End, ScrollAnimation.Default);
            } else {
                listView.scrollToItem([ foundIndex ], ScrollAnimation.Default);
            }
        }
    }
    
    function executeScroll() {
        if (! chatPage.targetMessageID || messageModel.size() === 0) return;
        
        var foundIndex = -1;
        for (var i = 0; i < messageModel.size(); i ++) {
            var item = messageModel.value(i);
            if (item && item.id === chatPage.targetMessageID) {
                foundIndex = i;
                break;
            }
        }
        
        if (foundIndex !== -1) {
            if (foundIndex === messageModel.size() - 1) {
                listView.scrollToPosition(ScrollPosition.End, ScrollAnimation.Default);
            } else {
                listView.scrollToItem([ foundIndex ], ScrollAnimation.Default);
            }
        }
        if (!chatPage.isSearchMode) {
            chatPage.targetMessageID = "";
        }
    }
    
    function loadMessages() {
        messageOffset = 0;
        hasMoreMessages = true;
        console.log("[CHAT-UI] Loading messages for account: " + chatPage.accountID + " chat: " + chatPage.chatID);
        if (! accountID || ! chatID) {
            console.log("[CHAT-UI] Error: Missing IDs. Account: " + accountID + " Chat: " + chatID);
            return;
        }
        
        // Mark as read when loading the chat view or refreshing
        if (unreadCount > 0) dat.markChatAsRead(accountID, chatID);
        
        // chatPage.targetMessageID veya local targetMessageID kontrolü
        var targetId = (typeof targetMessageID !== "undefined" && targetMessageID !== null) ? targetMessageID : "";
        
        // Debug ile QML'deki değerini kontrol edin
        console.log("[QML DEBUG] Calling getMessagesForChat with targetId:", targetId);
        
        var messages = dat.getMessagesForChat(accountID, chatID, targetMessageID, pageLimit, messageOffset);
        
        var previousCount = messageModel.size();
        
        if (messages) {
            messageModel.clear();
            console.log("[CHAT-UI] Found " + messages.length + " messages");
            var newCount = messages.length;
            var currentDateHeader = "";
            var batch = [];
            var addedIds = {};
            
            if (messages.length >= pageLimit || dat.hasMoreServerMessages(chatID)) {
                batch.push({
                    "isLoadMore": true,
                    "isHeader": false
                });
            }
            
            // 1. Veritabanından gelen mesajları kronolojik sırayla tek batch'te topla
            for (var i = newCount - 1; i >= 0; i --) {
                var msg = messages[i];
                
                // Tarih başlığı değiştiyse araya ayraç ekle
                if (msg.dateHeader && msg.dateHeader !== currentDateHeader) {
                    batch.push({
                            "isHeader": true,
                            "headerText": msg.dateHeader
                    });
                    currentDateHeader = msg.dateHeader;
                }
                
                batch.push(msg);
                if (msg && msg.id) addedIds[msg.id] = true;
                autoDownloadSticker(msg);
            }
            
            // === OPTIMISTIC UI: Devam Eden Aktif Yüklemeleri Sona Ekle ===
            var pendingList = [];
            
            if (mainRef && typeof mainRef.getActiveUploadsForChat === "function") {
                pendingList = mainRef.getActiveUploadsForChat(chatPage.accountID, chatPage.chatID) || [];
            }
            
            if (pendingList.length > 0) {
                for (var p = 0; p < pendingList.length; p++) {
                    var pendingMsg = pendingList[p];
                    if (pendingMsg && (!pendingMsg.id || !addedIds[pendingMsg.id])) {
                        batch.push(pendingMsg);
                    }
                }
            }
            
            if (batch.length > 0) {
                messageModel.append(batch);
            }
            
            // 2. Mesajlar ve aktif yüklemeler eklendikten sonra en alta kaydır
            if (messageModel.size() > 0) {
                listView.scrollToItem([ messageModel.size() - 1 ], ScrollAnimation.None);
            }
        }
        
        if (chatPage.isSearchMode) {
            // Model dolduktan sonra C++ timer'ı tetikle
            dat.requestDelayedScroll();
        }
    }
}