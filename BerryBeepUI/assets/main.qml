import bb.cascades 1.4
import bb.system 1.2

TabbedPane {
    property variant activeUploads: ({})
    property variant navPane
    property variant settingsPageV
    property variant pendingSharePayload: null
    property bool externalShareInFlight: false
    property variant sharePageInstance: null
    id: tabbedPane
    showTabsOnActionBar: false
    
    onActiveTabChanged: {
        if (activeTab) {
            navPane = activeTab.content;
            activeTab.newContentAvailable = false;
            app.clearNewContent(activeTab.accountID);
            
            // Renk doğrudan GenericTab içerisinden dinamik olarak gelir
            if (activeTab.primaryColor) {
                app.setActionBarColor(activeTab.primaryColor);
            } else {
                app.setActionBarColor("#444444"); // Fallback
            }
            
            // SON AÇILAN SEKKEYİ QSETTINGS'E KAYDET
            if (activeTab.accountID && dat && typeof dat.updateSetting === "function") {
                app.updateSetting("last_active_tab", activeTab.accountID);
                console.log("[MAIN-QML] Saved last active tab: " + activeTab.accountID);
            }
        }
    }
    
    function getTabIcon(networkName) {
        var net = networkName ? networkName.toLowerCase() : "";
        if (net.indexOf("whatsapp") !== -1) return "asset:///images/whatsapp.png";
        if (net.indexOf("telegram") !== -1) return "asset:///images/telegram.png";
        if (net.indexOf("instagram") !== -1) return "asset:///images/instagram.png";
        if (net.indexOf("signal") !== -1) return "asset:///images/signal.png";
        if (net.indexOf("facebook") !== -1 || net.indexOf("meta") !== -1 || net.indexOf("messenger") !== -1) return "asset:///images/facebook.png";
        if (net.indexOf("twitter") !== -1 || net === "x" || net.indexOf("x_") !== -1) return "asset:///images/x.png";
        if (net.indexOf("gmessages") !== -1 || net.indexOf("googlemessages") !== -1 || net.indexOf("rcs") !== -1 || net.indexOf("sms") !== -1) return "asset:///images/googlemessages.png";
        if (net.indexOf("googlechat") !== -1 || net.indexOf("gchat") !== -1) return "asset:///images/googlechat.png";
        if (net.indexOf("linkedin") !== -1) return "asset:///images/linkedin.png";
        if (net.indexOf("discord") !== -1) return "asset:///images/discord.png";
        if (net.indexOf("slack") !== -1) return "asset:///images/slack.png";
        if (net.indexOf("matrix") !== -1) return "asset:///images/matrix.png";
        if (net.indexOf("line") !== -1) return "asset:///images/line.png";
        if (net.indexOf("tumblr") !== -1) return "asset:///images/tumblr.png";
        if (net.indexOf("bluesky") !== -1 || net.indexOf("bsky") !== -1) return "asset:///images/bluesky.png";
        if (net.indexOf("imessage") !== -1) return "asset:///images/imessage.png";
        if (net.indexOf("reddit") !== -1) return "asset:///images/reddit.png";
        if (net.indexOf("irc") !== -1 || net.indexOf("libera") !== -1) return "asset:///images/irc.png";
        return "asset:///images/beeper.png";
    }
    
    function addActiveUpload(msgId, msgObj) {
        var temp = activeUploads;
        temp[msgId] = msgObj;
        activeUploads = temp;
    }
    
    function removeActiveUpload(msgId) {
        var temp = activeUploads;
        delete temp[msgId];
        activeUploads = temp;
    }
    
    function getActiveUploadsForChat(accId, cId) {
        var list = [];
        if (!activeUploads) {
            return list;
        }
        
        for (var key in activeUploads) {
            var item = activeUploads[key];
            if (item && item.accountID === accId && item.chatID === cId) {
                list.push(item);
            }
        }
        return list;
    }
    
    Menu.definition: MenuDefinition {
        // Specify the actions that should be included in the menu
        actions: [
            
            ActionItem {
                id: menuSettings
                title: "Settings"
                imageSource: "asset:///images/ic_settings.png"
                
                onTriggered: {
                    settingsPageV = settingsPage.createObject(navPane);
                    settingsPageV.mainRef = tabbedPane;
                    navPane.push(settingsPageV);
                }
            }
            ,ActionItem {
                id: menuLogin
                title: "Accounts"
                imageSource: "asset:///images/ic_bbm.png"
                
                onTriggered: {
                    var s = loginPageDefinition.createObject();               
                    setupSheet.setContent(s);
                    setupSheet.open();
                }
            }
            ,ActionItem {
                id: menuAbout
                title: "About"
                imageSource: "asset:///images/ic_info.png"
                
                onTriggered: {
                    navPane.push(aboutPage.createObject());
                }
            }
        ]       
    }
    
    
    sidebarState: SidebarState.VisibleFull
    
    onCreationCompleted: {
        app.dbUpdateTriggerChanged.connect(function() {
                refreshTabModels();
        });
    
        app.openChatRequested.connect(function(accountId, chatId) {
                //setToast.body = "Invoke!";
                //setToast.show();                
                updateAccountTabs(accountId, chatId);               
        });

        app.shareRequested.connect(function(shareData) {
                handleIncomingShare(shareData);
        });

        dat.forwardCompleted.connect(function(sentCount, failedCount, targets) {
                if (!tabbedPane.externalShareInFlight) return;
                tabbedPane.externalShareInFlight = false;
                if (!targets || targets.length === 0) return;
                if (targets.length === 1) {
                    var singleTarget = targets[0];
                    setToast.body = failedCount > 0
                        ? ("Shared " + sentCount + " (" + failedCount + " failed) to " + singleTarget.title)
                        : ("Shared to " + singleTarget.title);
                    setToast.show();
                } else {
                    setToast.body = failedCount > 0
                        ? ("Shared " + sentCount + " (" + failedCount + " failed) across " + targets.length + " chats")
                        : ("Shared to " + targets.length + " chats");
                    setToast.show();
                }
        });

        dat.forwardFailed.connect(function(error) {
                if (!tabbedPane.externalShareInFlight) return;
                tabbedPane.externalShareInFlight = false;
                setToast.body = "Share failed: " + error;
                setToast.show();
        });

        dat.dataRefreshRequested.connect(function() {
                console.log("refresh request received from Database.cpp");
                refreshTabModels();
        });
        
        app.activeFrameRefreshRequested.connect(syncActiveFrame);
        app.backgroundServiceStatusChanged.connect(function() {
                if (app.isThumbnail) {
                    syncActiveFrame();
                }
        });
        dat.chatMarkedReadSuccessfully.connect(function() {
                if (app.isThumbnail) {
                    syncActiveFrame();
                }
        });
        dat.chatMarkedUnreadSuccessfully.connect(function() {
                if (app.isThumbnail) {
                    syncActiveFrame();
                }
        });
        dat.beeperLoggedOut.connect(syncActiveFrame);
        
        dat.messageSentSuccessfully.connect(tabbedPane.removeActiveUpload);
        dat.pendingMessageCreated.connect(tabbedPane.addActiveUpload);
        app.updateCheckCompleted.connect(tabbedPane.checkUpdate);
        app.checkForUpdates();
        
        if (!dat.initRun) {
            var s = setupWizardDefinition.createObject();
            setupSheet.setContent(s);
            setupSheet.open();
        } else {
            // --- KRİTİK DÜZELTME: Cold Start kontrolü ---
            var pendingAcc = app.pendingAccountId();
            var pendingChat = app.pendingChatId();
            
            if (pendingAcc !== "") {
                console.log("[MAIN-QML] Cold start via notification detected for account: " + pendingAcc);
                updateAccountTabs(pendingAcc);
                
                if (pendingChat !== "") {
                    openChatPage(pendingAcc, pendingChat);
                }
                
                // İşlenen isteği temizle ki normal açılışlarda tekrar tetiklenmesin
                app.clearPendingInvoke();
            } else {
                // Normal açılış (Son kapatılan tab açılır)
                updateAccountTabs();
            }

            // Cold start via system Share menu
            var pendingShare = app.pendingShareData();
            if (pendingShare && ((pendingShare.files && pendingShare.files.length > 0) || (pendingShare.text && pendingShare.text !== ""))) {
                handleIncomingShare(pendingShare);
                app.clearPendingShare();
            }
        }
    }

    function handleIncomingShare(shareData) {
        if (!shareData) return;
        var files = shareData.files ? shareData.files : [];
        var txt = shareData.text ? shareData.text : "";
        if (files.length === 0 && txt === "") return;

        if (!dat.initRun) {
            setToast.body = "Please sign in to Berry Beep first.";
            setToast.show();
            return;
        }

        tabbedPane.pendingSharePayload = shareData;
        var preview = "";
        var allowCaption = false;
        if (files.length === 1) {
            var parts = files[0].split("/");
            preview = "File: " + parts[parts.length - 1];
            allowCaption = true;
        } else if (files.length > 1) {
            preview = "Sharing " + files.length + " files";
            allowCaption = true;
        } else {
            preview = txt.length > 140 ? (txt.substring(0, 140) + "...") : txt;
            allowCaption = false;
        }

        if (!tabbedPane.sharePageInstance) {
            var sp = sharePageDefinition.createObject(shareSheet);
            sp.datObject = dat;
            sp.mainRef = tabbedPane;
            sp.targetsConfirmed.connect(tabbedPane.handleShareTargetsConfirmed);
            sp.cancelled.connect(tabbedPane.handleShareCancelled);
            tabbedPane.sharePageInstance = sp;
            shareSheet.content = sp;
        }
        tabbedPane.sharePageInstance.resetForShare(preview, allowCaption);
        shareSheet.open();
    }

    function handleShareTargetsConfirmed(targets) {
        shareSheet.close();
        if (!targets || targets.length === 0 || !tabbedPane.pendingSharePayload) return;
        var cap = tabbedPane.sharePageInstance ? tabbedPane.sharePageInstance.captionText : "";
        var payloadToSend = tabbedPane.pendingSharePayload;
        tabbedPane.pendingSharePayload = null;
        tabbedPane.externalShareInFlight = true;
        if (targets.length === 1) {
            navigateToChat(targets[0].accountID, targets[0].chatID);
        } else {
            setToast.body = "Sharing to " + targets.length + " chats...";
            setToast.show();
        }
        dat.shareExternalContent(payloadToSend, targets, cap);
    }

    function handleShareCancelled() {
        shareSheet.close();
        tabbedPane.pendingSharePayload = null;
    }
    
    function checkUpdate(updateRequired, latestVersion, releaseNotes){
        console.log("latestVersion:" + latestVersion);
        if (updateRequired && !app.selfUpdating){
            var notes = formatToPlainText(releaseNotes);
            updateDialog.body = "A newer version (" + latestVersion + ") is available!"
                + (notes !== "" ? ("\n\n" + notes) : "")
                + "\n\nThe app will close automatically during installation. Please reopen BerryBeep manually once finished.";
            updateDialog.show();
        }
    }
    
    function updateAccountTabs(invokedAccountId, targetChatId) {
        console.log("[MAIN-QML] updateAccountTabs called with target account: " + invokedAccountId + ", chat: " + targetChatId);
        var accountsRaw = dat.getSelectedAccountsForMain();
        if (!accountsRaw) {
            console.log("[MAIN-QML] No accounts returned from database.");
            return;
        }
        
        var accounts = accountsRaw;
        var count = tabbedPane.count();
        for (var k = count - 1; k >= 0; k--) {
            var t = tabbedPane.at(k);
            tabbedPane.remove(t);
            t.destroy();
        }
        
        var targetTabToSelect = null;
        var targetAccountID = "";
        
        if (invokedAccountId !== undefined && invokedAccountId !== null && invokedAccountId !== "") {
            targetAccountID = invokedAccountId;
        } else {
            targetAccountID = (dat && typeof dat.getSetting === "function") ? app.getSetting("last_active_tab", "") : "";
        }
        
        for (var i = 0; i < accounts.length; i++) {
            var account = accounts[i];
            var newTab = genericTabDelegate.createObject();
            
            if (newTab) {
                newTab.tabTitle = account.network;
                newTab.titleBarTitle = account.network;
                newTab.imgSource = getTabIcon(account.accountID);
                newTab.accountID = account.accountID;
                newTab.mainRef = tabbedPane;
                newTab.newContentAvailable = app.hasNewContent(account.accountID);
                
                if (typeof newTab.getModel === "function") {
                    var model = newTab.getModel();
                    if (model) {
                        model.clear();
                        var limit = ("pageLimit" in newTab) ? newTab.pageLimit : 25;
                        var chats = dat.getChatListForAccount(account.accountID, limit, 0);
                        if (Array.isArray(chats)) {
                            for (var j = 0; j < chats.length; ++j) {
                                model.append(chats[j]);
                            }
                            if (typeof newTab.ensureLoadMoreButton === "function" && chats.length >= limit) {
                                newTab.ensureLoadMoreButton();
                            }
                        }
                    }
                }
                
                tabbedPane.add(newTab);
                
                if (targetAccountID !== "" && account.accountID === targetAccountID) {
                    targetTabToSelect = newTab;
                }
            }
        }
        
        if (tabbedPane.count() > 0) {
            if (targetTabToSelect) {
                tabbedPane.activeTab = targetTabToSelect;
            } else {
                tabbedPane.activeTab = tabbedPane.at(0);
            }
        }
        
        // --- YENİ: Sekmeler tamamen oluşturulup aktif edildikten sonra işi sekme delegesine devrediyoruz ---
        if (targetChatId !== undefined && targetChatId !== null && targetChatId !== "") {
            var activeTab = tabbedPane.activeTab;
            if (activeTab && typeof activeTab.openChatByChatId === "function") {
                activeTab.openChatByChatId(targetChatId);
            }
        }
        
        syncActiveFrame();
        if (dat && typeof dat.processAutoDownloadsForRecentMessages === "function") {
            dat.processAutoDownloadsForRecentMessages();
        }
    }
    
    // BlackBerry 10 Qt 4.8 / ES5 Uyumlu Plain Text Formatlayıcı
    function formatToPlainText(input) {
        if (!input) return "";
        
        var text = input;
        
        // 1. Satır sonlarını standardize et (\r\n veya \r -> \n)
        text = text.replace(/\r\n/g, "\n").replace(/\r/g, "\n");
        
        // 2. HTML etiketlerini ve yapılarını temizle (Eğer önceden HTML/C++ dönüşümü geldiyse)
        text = text.replace(/<br\s*\/?>/gi, "\n");
        text = text.replace(/<a\s+[^>]*href=["']([^"']+)["'][^>]*>(.*?)<\/a>/gi, "$2 ($1)");
        text = text.replace(/<[^>]+>/g, ""); // Diğer tüm HTML etiketlerini kaldır (<b>, <i> vs)
        
        // 3. HTML Entity'lerini çöz
        text = text.replace(/&bull;/g, "•")
        .replace(/&amp;/g, "&")
        .replace(/&lt;/g, "<")
        .replace(/&gt;/g, ">")
        .replace(/&quot;/g, '"')
        .replace(/&#39;/g, "'")
        .replace(/&nbsp;/g, " ");
        
        // 4. Markdown Link Yapısı: [Başlık](URL) -> Başlık (URL)
        text = text.replace(/\[([^\]]+)\]\(([^)]+)\)/g, "$1 ($2)");
        
        // 5. Markdown Kalın / İtalik temizleme: **metin** veya *metin* -> metin
        text = text.replace(/\*\*(.*?)\*\*/g, "$1");
        text = text.replace(/\*(.*?)\*/g, "$1");
        text = text.replace(/__(.*?)__/g, "$1");
        
        // 6. Başlıklar: # Başlık -> --- BAŞLIK ---
        text = text.replace(/^#{1,6}\s*(.*)$/gm, function(match, p1) {
                return "\n--- " + p1.toUpperCase() + " ---";
        });
    
        // 7. Liste Maddelerini Okunaklı Yap: "- " veya "* " -> "  • "
        text = text.replace(/^[\s]*[\-\*]\s+/gm, "  • ");
        
        // 8. Ardışık gereksiz boş satırları temizle (En fazla 2 satır kalabilir)
        text = text.replace(/\n{3,}/g, "\n\n");
        
        // 9. Başındaki ve sonundaki boşlukları temizle
        return text.trim();
    }
    
    function navigateToChat(targetAccountId, targetChatId) {
        if (!targetAccountId || !targetChatId) return;

        // Pop any open chat page on current tab so it cleans up properly
        var curTab = tabbedPane.activeTab;
        if (curTab && typeof curTab.popToRoot === "function") {
            curTab.popToRoot();
        }

        // Find target tab matching targetAccountId
        var targetTab = null;
        for (var i = 0; i < tabbedPane.count(); i++) {
            var t = tabbedPane.at(i);
            if (t && t.accountID === targetAccountId) {
                targetTab = t;
                break;
            }
        }

        if (targetTab) {
            if (tabbedPane.activeTab !== targetTab) {
                tabbedPane.activeTab = targetTab;
            }
            if (typeof targetTab.openChatByChatId === "function") {
                targetTab.openChatByChatId(targetChatId);
            }
        } else {
            updateAccountTabs(targetAccountId, targetChatId);
        }
    }

    function refreshTabModels() {
        // [Bu fonksiyon orijinalindekiyle aynı kalıyor...]
        console.log("[MAIN-QML] Refreshing models for existing tabs...");
        var count = tabbedPane.count();
        for (var i = 0; i < count; i++) {
            var tab = tabbedPane.at(i);
            if(tabbedPane.activeTab === tab){
                app.clearNewContent(tab.accountID);
            }else{
                tab.newContentAvailable = app.hasNewContent(tab.accountID);    
            }
                        
            if (tab && typeof tab.getModel === "function" && tab.accountID) {
                var model = tab.getModel();
                if (model) {
                    var currentOffset = ("chatOffset" in tab) ? tab.chatOffset : 0;
                    var limit = ("pageLimit" in tab) ? tab.pageLimit : 25;
                    var totalToFetch = currentOffset + limit;
                    
                    var chats = dat.getChatListForAccount(tab.accountID, totalToFetch, 0);
                    if (Array.isArray(chats)) {
                        var existingSize = model.size();
                        var hasButton = false;
                        if (existingSize > 0) {
                            var lastItem = model.value(existingSize - 1);
                            if (lastItem && (lastItem.isLoadMore === true || lastItem.isLoadMore === "true")) {
                                hasButton = true;
                            }
                        }
                        
                        var realChatCount = hasButton ? (existingSize - 1) : existingSize;
                        var newSize = chats.length;
                        
                        for (var j = 0; j < newSize; ++j) {
                            if (j < realChatCount) {
                                model.replace(j, chats[j]);
                            } else {
                                if (hasButton) {
                                    model.insert(j, chats[j]);
                                } else {
                                    model.append(chats[j]);
                                }
                            }
                        }
                        
                        while (realChatCount > newSize) {
                            model.removeAt(newSize - 1);
                            realChatCount--;
                        }
                        
                        if (typeof tab.ensureLoadMoreButton === "function") {
                            if (newSize >= totalToFetch) {
                                tab.ensureLoadMoreButton();
                            } else if (typeof tab.removeLoadMoreButton === "function") {
                                tab.removeLoadMoreButton();
                            }
                        }
                    }
                }
            }
        }
        
        syncActiveFrame();
        if (dat && typeof dat.processAutoDownloadsForRecentMessages === "function") {
            dat.processAutoDownloadsForRecentMessages();
        }
    }

    function syncActiveFrame() {
        var loggedIn = (dat && dat.initRun && typeof dat.isBeeperLoggedIn === "function") ? dat.isBeeperLoggedIn() : false;
        var cryptoUnlocked = (dat && typeof dat.isCryptoUnlocked === "function") ? dat.isCryptoUnlocked() : true;
        var serviceRunning = (app && typeof app.isBackgroundServiceRunning === "function") ? app.isBackgroundServiceRunning() : true;

        var accountsSummary = [];
        var unreadChats = [];
        var latestPerNetwork = [];
        var totalUnread = 0;

        var tabCount = tabbedPane.count();
        for (var i = 0; i < tabCount; i++) {
            var tab = tabbedPane.at(i);
            if (!tab || typeof tab.getModel !== "function") continue;

            var model = tab.getModel();
            var accUnread = 0;
            var tabIcon = tab.imgSource ? tab.imgSource : getTabIcon(tab.accountID);
            var tabColor = tab.primaryColor ? tab.primaryColor : "#21BD5C";
            var tabNet = tab.tabTitle ? tab.tabTitle : "";
            var bestRecentForTab = null;

            if (model) {
                var mSize = model.size();
                for (var j = 0; j < mSize; j++) {
                    var item = model.value(j);
                    if (!item || item.isLoadMore === true || item.isLoadMore === "true") continue;

                    var u = item.unreadCount ? parseInt(item.unreadCount, 10) : 0;
                    if (isNaN(u) || u < 0) u = 0;
                    accUnread += u;

                    var itemTs = item.timestamp ? item.timestamp : "";
                    var isBetterRecent = (!bestRecentForTab || (itemTs && (!bestRecentForTab.timestamp || itemTs > bestRecentForTab.timestamp)));

                    if (u > 0 || isBetterRecent) {
                        var entry = {
                            "title": item.displayUpper ? item.displayUpper : "",
                            "preview": item.displayLower ? item.displayLower : "",
                            "time": item.lastMessageTime ? item.lastMessageTime : "",
                            "timestamp": itemTs,
                            "unreadCount": u,
                            "network": tabNet,
                            "icon": tabIcon,
                            "accentColor": tabColor,
                            "avatarUrl": item.avatarUrl ? item.avatarUrl : "",
                            "avatarInitial": item.avatarInitial ? item.avatarInitial : (item.displayUpper ? item.displayUpper.charAt(0).toUpperCase() : "?")
                        };
                        if (u > 0) {
                            unreadChats.push(entry);
                        }
                        if (isBetterRecent) {
                            bestRecentForTab = entry;
                        }
                    }
                }
            }

            if (bestRecentForTab) {
                latestPerNetwork.push(bestRecentForTab);
            }

            totalUnread += accUnread;
            accountsSummary.push({
                "accountID": tab.accountID ? tab.accountID : "",
                "network": tabNet,
                "icon": tabIcon,
                "primaryColor": tabColor,
                "unreadCount": accUnread
            });
        }

        // Networks with unread messages first
        accountsSummary.sort(function(a, b) {
            return b.unreadCount - a.unreadCount;
        });

        var sortByTimestampDesc = function(a, b) {
            var ta = a.timestamp ? a.timestamp : "";
            var tb = b.timestamp ? b.timestamp : "";
            if (tb > ta) return 1;
            if (tb < ta) return -1;
            return 0;
        };

        var selectedChats = [];
        if (totalUnread > 0 && unreadChats.length > 0) {
            unreadChats.sort(sortByTimestampDesc);
            selectedChats = unreadChats.slice(0, 10);
        } else if (latestPerNetwork.length > 0) {
            latestPerNetwork.sort(sortByTimestampDesc);
            selectedChats = latestPerNetwork;
        }

        var accent = "#21BD5C";
        if (totalUnread > 0 && selectedChats.length > 0 && selectedChats[0].accentColor) {
            accent = selectedChats[0].accentColor;
        } else if (tabbedPane.activeTab && tabbedPane.activeTab.primaryColor) {
            accent = tabbedPane.activeTab.primaryColor;
        } else if (accountsSummary.length > 0 && accountsSummary[0].primaryColor) {
            accent = accountsSummary[0].primaryColor;
        }

        app.updateActiveFrameData({
            "loggedIn": loggedIn,
            "cryptoUnlocked": cryptoUnlocked,
            "serviceRunning": serviceRunning,
            "totalUnread": totalUnread,
            "accentColor": accent,
            "accounts": accountsSummary,
            "chats": selectedChats
        });
    }
    
    attachedObjects: [
        ComponentDefinition {
            id: loginPageDefinition
            source: "login.qml"
        },
        ComponentDefinition {
            id: setupWizardDefinition
            source: "setupWizard.qml"
        },
        ComponentDefinition {
            id: settingsPage
            source: "settings.qml"
        },
        ComponentDefinition {
            id: aboutPage
            source: "about.qml"
        },
        ComponentDefinition {
            id: genericTabDelegate
            source: "GenericTab.qml"
        },
        ComponentDefinition {
            id: sharePageDefinition
            source: "ForwardSheet.qml"
        },
        Sheet {
            id: shareSheet
        },
        Sheet { 
            id: setupSheet 
            peekEnabled: false
            onClosed: {
                console.log("[MAIN-QML] Settings sheet closed. Refreshing UI...");
                updateAccountTabs();
            }
        },
        SystemDialog {
            id: updateDialog
            title: "Update Available"
            body: "A newer version is available!"
            confirmButton.label: "Update"
            cancelButton.label: "Later"
            onFinished: {
                if (result == SystemUiResult.ConfirmButtonSelection) {
                    if (navPane) {
                        navPane.push(aboutPage.createObject());
                    }
                    app.startSelfUpdate();
                }
            }
        },SystemToast {
            id: setToast
            body: ""
        }
    ]
}