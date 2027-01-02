import bb.cascades 1.4
import bb.system 1.2

Tab {
    id: genericTab
    
    // accountID değiştiğinde (veya ilk atandığında) otomatik yükle
    property string accountID: ""
    onAccountIDChanged: {
        if (accountID !== "") {
            loadThemeSettings();
        }
    }
    
    property alias tabTitle: genericTab.title
    property alias titleBarTitle: titleBarLabel.text
    property alias avatarLarge: avatarLarge
    property alias avatarLargeLabel: avatarLargeLabel
    property alias avatarLargeInitial: avatarLargeInitial
    property alias chatInfo: chatInfo
    property alias overlayCont: overlayCont
    property TabbedPane mainRef
    property variant database: dat
    property variant appObject: app
    
    // --- TEMA DEĞİŞKENLERİ ---
    property string primaryColor: "#444444"
    property string chatBgColor: "#FFFA00"
    property string bubbleColor: "#E0E0E0"
    property string unreadBadgeColor: "#FF0000"
    property bool isDark: app.darkMode
    onIsDarkChanged: {
        if (accountID !== "") {
            loadThemeSettings();
            if (mainRef && mainRef.activeTab === genericTab) {
                app.setActionBarColor(primaryColor);
            }
        }
    }
    
    // --- SAYFALAMA DEĞİŞKENLERİ ---
    property int chatOffset: 0
    property int pageLimit: 25
    property bool hasMoreChats: true
    property string imgSource
    
    property bool disableTrackpadFocus
    
    // Uygulama ikonu (Gerekirse bu da dinamik yapılabilir)
    imageSource: imgSource
    
    property bool pendingMetaAiCreate: false
    property bool metaAiFallbackTried: false

    onCreationCompleted: {
        disableTrackpadFocus = app.disableTrackpadFocus;
        dat.avatarDownloaded.connect(genericTab.updateChatAvatar);
        dat.chatCreatedSuccess.connect(genericTab.onMetaAiChatCreated);
        dat.chatCreatedError.connect(genericTab.onMetaAiChatError);
    }
    
    function cleanup() {
        dat.avatarDownloaded.disconnect(genericTab.updateChatAvatar);
        dat.chatCreatedSuccess.disconnect(genericTab.onMetaAiChatCreated);
        dat.chatCreatedError.disconnect(genericTab.onMetaAiChatError);
    }

    function openMetaAiChat() {
        if (!database) return;
        var existingId = database.findMetaAiChatId(accountID);
        if (existingId && existingId !== "") {
            openChatByChatId(existingId);
            return;
        }
        if (pendingMetaAiCreate) return;
        pendingMetaAiCreate = true;
        metaAiFallbackTried = false;
        database.createChat(accountID, "@whatsapp_bot-867051314767696:beeper.local", "single", "");
    }

    function onMetaAiChatCreated(responseJson, avatar) {
        if (!pendingMetaAiCreate) return;
        pendingMetaAiCreate = false;
        metaAiFallbackTried = false;
        try {
            var data = JSON.parse(responseJson);
            if (data && data.chatID && data.chatID !== "") {
                openChatByChatId(data.chatID);
            }
        } catch (e) {}
    }

    function onMetaAiChatError(statusCode, errorString) {
        if (!pendingMetaAiCreate) return;
        if (!metaAiFallbackTried) {
            metaAiFallbackTried = true;
            database.createChat(accountID, "+13135550002", "single", "");
            return;
        }
        pendingMetaAiCreate = false;
        metaAiFallbackTried = false;
    }
    
    attachedObjects: [
        ArrayDataModel {
            id: internalModel
        }
    ]
    
    // Sinyal geldiğinde çağrılacak ve modeli güncelleyecek fonksiyon
    function updateChatAvatar(targetChatId, newLocalUrl) {
        for (var i = 0; i < internalModel.size(); i++) {
            var item = internalModel.data([i]);
            if (item && item.chatID === targetChatId) {
                item.avatarUrl = newLocalUrl;
                internalModel.replace(i, item); // Modeli güncelliyoruz
                break;
            }
        }
    }
    
    function popToRoot() {
        while (navigationPane.count() > 1) {
            var topP = navigationPane.top;
            if (topP && typeof topP.cleanup === "function") {
                topP.cleanup();
            }
            navigationPane.pop();
        }
    }

    function openChatByChatId(targetChatId) {
        popToRoot();
        var foundItem = null;
        var foundIndex = -1;
        for (var i = 0; i < internalModel.size(); i++) {
            // BlackBerry 10 DataModel eleman çekerken dizi formatında IndexPath ([i]) bekler
            var item = internalModel.data([i]);             
            if (item) {
                if (item.chatID === targetChatId) {
                    foundItem = item;
                    foundIndex = i;
                    break;
                }
            }
        }
        
        // Eğer modelin ilk 25 kaydında yoksa doğrudan veritabanından çek
        if (!foundItem && database && typeof database.getChatInfoForCard === "function") {
            var dbInfo = database.getChatInfoForCard(accountID, targetChatId);
            if (dbInfo && dbInfo.title && dbInfo.title !== "") {
                foundItem = {
                    "chatID": targetChatId,
                    "displayUpper": dbInfo.title,
                    "chatType": dbInfo.type ? dbInfo.type : "single",
                    "isReadOnly": dbInfo.isReadOnly ? true : false,
                    "unreadCount": dbInfo.unreadCount ? dbInfo.unreadCount : 0,
                    "avatarUrl": dbInfo.avatarUrl ? dbInfo.avatarUrl : "",
                    "avatarInitial": dbInfo.title.charAt(0).toUpperCase()
                };
            }
        }
        
        if (foundItem) {
            // Okunmamış mesaj sayısını sıfırlama mantığı (ListView'deki onTriggered ile aynı)
            if (foundItem.unreadCount > 0 && foundIndex !== -1) {
                foundItem.unreadCount = 0;
                internalModel.replace(foundIndex, foundItem);
                
                if (database) {
                    database.markChatAsRead(accountID, targetChatId);
                }
            }
            
            // Şimdi chatUI.qml sayfasını oluşturup push ediyoruz
            var chatPage = chatUIDelegate.createObject(navigationPane);
            chatPage.accountID = accountID;
            chatPage.chatID = foundItem.chatID;
            chatPage.chatTitle = foundItem.displayUpper;
            chatPage.chatType = foundItem.chatType; 
            chatPage.readOnly = foundItem.isReadOnly;
            chatPage.unreadCount = foundItem.unreadCount;
            chatPage.avatarUrl = foundItem.avatarUrl;
            chatPage.avatarInitial = foundItem.avatarInitial;
            chatPage.avatarColor = darkenColor(primaryColor, 90);
            chatPage.mainRef = mainRef;
            
            // Renkleri aktarıyoruz
            chatPage.primaryColor = primaryColor;
            chatPage.chatBgColor = chatBgColor;
            chatPage.bubbleColor = bubbleColor;
            
            chatPage.loadMessages();
            navigationPane.push(chatPage);
            console.log("[TAB] Chat sayfası başarıyla açıldı ve push edildi.");
        } else {
            console.log("[TAB] HATA: Verilen chatID modelde veya DB'de bulunamadı: " + targetChatId);
        }
    }
    
    function getModel() {
        return internalModel;
    }
    
    // Platform bazlı varsayılan renkleri döndüren fonksiyon
    function getDefaultColors(accID, isDark) {
        var net = accID ? accID.toLowerCase() : "";
        
        if (net.indexOf("whatsapp") !== -1) {
            return { 
                primary: "#21BD5C", 
                bg: isDark ? "#000000" : "#E5DDD5", 
                bubble: isDark ? "#134D37" : "#D8FDD2", 
                badge: "#21BD5C" 
            };
        }
        if (net.indexOf("telegram") !== -1) {
            return { 
                primary: "#24A1DE", 
                bg: isDark ? "#000000" : "#E4ECEF", 
                bubble: isDark ? "#163D54" : "#D6F2FF", 
                badge: "#24A1DE" 
            };
        }
        if (net.indexOf("instagram") !== -1) {
            return { 
                primary: "#E1306C", 
                bg: isDark ? "#000000" : "#EFE9EC", 
                bubble: isDark ? "#4A1D31" : "#FAD6E3", 
                badge: "#E1306C" 
            };
        }
        if (net.indexOf("signal") !== -1) {
            return { 
                primary: "#3A76F0", 
                bg: isDark ? "#000000" : "#E8ECF4", 
                bubble: isDark ? "#1A3263" : "#D4E3FC", 
                badge: "#3A76F0" 
            };
        }
        if (net.indexOf("facebook") !== -1 || net.indexOf("meta") !== -1 || net.indexOf("messenger") !== -1) {
            return { 
                primary: "#0084FF", 
                bg: isDark ? "#000000" : "#E8EEF5", 
                bubble: isDark ? "#153A63" : "#CCE5FF", 
                badge: "#0084FF" 
            };
        }
        if (net.indexOf("twitter") !== -1 || net === "x" || net.indexOf("x_") !== -1) {
            return { 
                primary: "#546E7A", 
                bg: isDark ? "#000000" : "#EAECEF", 
                bubble: isDark ? "#263238" : "#D6E0E5", 
                badge: "#546E7A" 
            };
        }
        if (net.indexOf("gmessages") !== -1 || net.indexOf("googlemessages") !== -1 || net.indexOf("rcs") !== -1 || net.indexOf("sms") !== -1) {
            return { 
                primary: "#1A73E8", 
                bg: isDark ? "#000000" : "#E8EEF5", 
                bubble: isDark ? "#173761" : "#D1E3FA", 
                badge: "#1A73E8" 
            };
        }
        if (net.indexOf("googlechat") !== -1 || net.indexOf("gchat") !== -1) {
            return { 
                primary: "#00897B", 
                bg: isDark ? "#000000" : "#E6EFEF", 
                bubble: isDark ? "#12423D" : "#CBECE8", 
                badge: "#00897B" 
            };
        }
        if (net.indexOf("googlevoice") !== -1 || net.indexOf("gvoice") !== -1) {
            return { 
                primary: "#009688", 
                bg: isDark ? "#000000" : "#E6EFEF", 
                bubble: isDark ? "#12403C" : "#CCEAE7", 
                badge: "#009688" 
            };
        }
        if (net.indexOf("linkedin") !== -1) {
            return { 
                primary: "#0A66C2", 
                bg: isDark ? "#000000" : "#EAE6E0", 
                bubble: isDark ? "#143457" : "#CEE0F3", 
                badge: "#0A66C2" 
            };
        }
        if (net.indexOf("discord") !== -1) {
            return { 
                primary: "#5865F2", 
                bg: isDark ? "#000000" : "#E8EAF4", 
                bubble: isDark ? "#232859" : "#DCDFFC", 
                badge: "#5865F2" 
            };
        }
        if (net.indexOf("slack") !== -1) {
            return { 
                primary: "#7C3085", 
                bg: isDark ? "#000000" : "#EFEAF0", 
                bubble: isDark ? "#3D1B42" : "#E9D6EC", 
                badge: "#7C3085" 
            };
        }
        if (net.indexOf("bluesky") !== -1 || net.indexOf("bsky") !== -1) {
            return { 
                primary: "#1185FE", 
                bg: isDark ? "#000000" : "#E8EFF7", 
                bubble: isDark ? "#14375E" : "#D2E8FF", 
                badge: "#1185FE" 
            };
        }
        if (net.indexOf("reddit") !== -1) {
            return { 
                primary: "#FF4500", 
                bg: isDark ? "#000000" : "#F2EAE6", 
                bubble: isDark ? "#4D2014" : "#FFE0D4", 
                badge: "#FF4500" 
            };
        }
        if (net.indexOf("irc") !== -1 || net.indexOf("libera") !== -1) {
            return { 
                primary: "#5E35B1", 
                bg: isDark ? "#000000" : "#ECE9F3", 
                bubble: isDark ? "#2E1C54" : "#E2D9F5", 
                badge: "#5E35B1" 
            };
        }
        if (net.indexOf("matrix") !== -1) {
            return { 
                primary: "#0DBD8B", 
                bg: isDark ? "#000000" : "#E6F0EC", 
                bubble: isDark ? "#114233" : "#CCF2E6", 
                badge: "#0DBD8B" 
            };
        }
        if (net.indexOf("imessage") !== -1) {
            return { 
                primary: "#34C759", 
                bg: isDark ? "#000000" : "#E8F0EA", 
                bubble: isDark ? "#154726" : "#D4F4DC", 
                badge: "#34C759" 
            };
        }
        if (net.indexOf("line") !== -1) {
            return { 
                primary: "#06C755", 
                bg: isDark ? "#000000" : "#E5EDF5", 
                bubble: isDark ? "#114526" : "#CCF4DC", 
                badge: "#06C755" 
            };
        }
        if (net.indexOf("tumblr") !== -1) {
            return { 
                primary: "#4A76A8", 
                bg: isDark ? "#000000" : "#E6ECF2", 
                bubble: isDark ? "#1D324A" : "#D3E2F2", 
                badge: "#4A76A8" 
            };
        }
        if (net.indexOf("beeper") !== -1) {
            return { 
                primary: "#6B5CE7", 
                bg: isDark ? "#000000" : "#ECEAF5", 
                bubble: isDark ? "#2A2359" : "#E0DBFC", 
                badge: "#6B5CE7" 
            };
        }
        
        return { 
            primary: "#546E7A", 
            bg: isDark ? "#000000" : "#EAECEF", 
            bubble: isDark ? "#263238" : "#D8E2E8", 
            badge: "#546E7A" 
        };
    }
    
    // QSettings üzerinden temayı yükleme (main.qml içinden çağrılacak)
    function loadThemeSettings() {
        // getDefaultColors fonksiyonu artık isDark durumuna göre doğru setleri döndürüyor
        var defLight = getDefaultColors(accountID, false); // Aydınlık mod varsayılanları
        var defDark = getDefaultColors(accountID, true);   // Karanlık mod varsayılanları
        
        // Veritabanı ve metodların varlığını güvenli şekilde kontrol et
        if (app && typeof app.getSetting === "function") {
            // --- LIGHT MODE DEĞERLERİNİ ÇEK ---
            var p_light = app.getSetting("theme_primary_light_" + accountID, "");
            var bg_light = app.getSetting("theme_bg_light_" + accountID, "");
            var bubble_light = app.getSetting("theme_bubble_light_" + accountID, "");
            var badge_light = app.getSetting("theme_badge_light_" + accountID, "");
            
            // --- DARK MODE DEĞERLERİNİ ÇEK ---
            var p_dark = app.getSetting("theme_primary_dark_" + accountID, "");
            var bg_dark = app.getSetting("theme_bg_dark_" + accountID, "");
            var bubble_dark = app.getSetting("theme_bubble_dark_" + accountID, "");
            var badge_dark = app.getSetting("theme_badge_dark_" + accountID, "");
            
            // Kayıtlı değilse varsayılanları ata
            var final_p_light = (p_light && p_light.length > 3) ? p_light : defLight.primary;
            var final_bg_light = (bg_light && bg_light.length > 3) ? bg_light : defLight.bg;
            var final_bubble_light = (bubble_light && bubble_light.length > 3) ? bubble_light : defLight.bubble;
            var final_badge_light = (badge_light && badge_light.length > 3) ? badge_light : defLight.badge;
            
            var final_p_dark = (p_dark && p_dark.length > 3) ? p_dark : defDark.primary;
            var final_bg_dark = (bg_dark && bg_dark.length > 3) ? bg_dark : defDark.bg;
            var final_bubble_dark = (bubble_dark && bubble_dark.length > 3) ? bubble_dark : defDark.bubble;
            var final_badge_dark = (badge_dark && badge_dark.length > 3) ? badge_dark : defDark.badge;
            
            // Her iki modun renklerini de kalıcı hafızaya kaydet / güncelle
            app.updateSetting("theme_primary_light_" + accountID, final_p_light);
            app.updateSetting("theme_bg_light_" + accountID, final_bg_light);
            app.updateSetting("theme_bubble_light_" + accountID, final_bubble_light);
            app.updateSetting("theme_badge_light_" + accountID, final_badge_light);
            
            app.updateSetting("theme_primary_dark_" + accountID, final_p_dark);
            app.updateSetting("theme_bg_dark_" + accountID, final_bg_dark);
            app.updateSetting("theme_bubble_dark_" + accountID, final_bubble_dark);
            app.updateSetting("theme_badge_dark_" + accountID, final_badge_dark);
            
            // Anlık aktif olan moda göre sayfa değişkenlerini set et
            primaryColor = isDark ? final_p_dark : final_p_light;
            chatBgColor = isDark ? final_bg_dark : final_bg_light;
            bubbleColor = isDark ? final_bubble_dark : final_bubble_light;
            unreadBadgeColor = isDark ? final_badge_dark : final_badge_light;
        
        } else {
            // C++ tarafında getsetting yoksa o anki moda göre varsayılanları kullan
            var def = getDefaultColors(accountID, isDark);
            primaryColor = def.primary;
            chatBgColor = def.bg;
            bubbleColor = def.bubble;
            unreadBadgeColor = def.badge;
            console.log("[GENERIC-TAB] Database getSetting method not found, using defaults for: " + accountID);
        }
    }
    
    // HEX rengi belirtilen miktar kadar koyulaştıran fonksiyon
    function darkenColor(hexStr, amount) {
        if (!hexStr || hexStr.indexOf("#") !== 0) return "#333333"; // Güvenlifallback
        var num = parseInt(hexStr.replace("#", ""), 16);
        var r = Math.max(0, (num >> 16) - amount);
        var g = Math.max(0, ((num >> 8) & 0x00FF) - amount);
        var b = Math.max(0, (num & 0x0000FF) - amount);
        return "#" + ((1 << 24) + (r << 16) + (g << 8) + b).toString(16).slice(1);
    }
    
    // --- SAYFALAMA FONKSİYONLARI ---
    function ensureLoadMoreButton() {
        var size = internalModel.size();
        if (size > 0) {
            var last = internalModel.value(size - 1);
            if (last && (last.isLoadMore === true || last.isLoadMore === "true")) {
                return;
            }
        }
        internalModel.append({
                "isLoadMore": true,
                "isHeader": false
        });
    }
    
    function removeLoadMoreButton() {
        var size = internalModel.size();
        if (size > 0) {
            var last = internalModel.value(size - 1);
            if (last && (last.isLoadMore === true || last.isLoadMore === "true")) {
                internalModel.removeAt(size - 1);
            }
        }
    }
    
    function loadMoreChats() {
        if (!hasMoreChats || !database || !accountID) return;
        
        var nextOffset = chatOffset + pageLimit;
        var olderChats = database.getChatListForAccount(accountID, pageLimit, nextOffset);
        
        removeLoadMoreButton();
        
        if (!olderChats || olderChats.length === 0) {
            hasMoreChats = false;
            return;
        }
        
        chatOffset = nextOffset;
        for (var i = 0; i < olderChats.length; i++) {
            internalModel.append(olderChats[i]);
        }
        
        if (olderChats.length >= pageLimit) {
            ensureLoadMoreButton();
        } else {
            hasMoreChats = false;
        }
    }
    
    NavigationPane {
        id: navigationPane
        onPopTransitionEnded: { 
            if (typeof page.cleanup === 'function') {
                page.cleanup();
            }
            page.destroy();
            if (page === mainRef.settingsPageV) {
                mainRef.updateAccountTabs();
            } 
        }
        
        onTopChanged: {
            if (page && page.targetMessageID && page.targetMessageID !== "") {
                page.scrollToTargetMessage();
            }
        }
        
        Page {
            
            titleBar: TitleBar {
                id: titleBar
                kind: TitleBarKind.FreeForm
                scrollBehavior: TitleBarScrollBehavior.Sticky
                kindProperties: FreeFormTitleBarKindProperties {
                    Container {
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        leftPadding: ui.sdu(2.0)
                        rightPadding: ui.sdu(2.0)
                        topPadding: ui.sdu(0.8)
                        bottomPadding: ui.sdu(0.8)
                        
                        ImageView {
                            imageSource: imgSource
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill                   
                            scalingMethod:ScalingMethod.AspectFit
                            filterColor: Color.create(primaryColor)
                        }
                        
                        Label {
                            id: titleBarLabel                            
                            verticalAlignment: VerticalAlignment.Center
                            horizontalAlignment: HorizontalAlignment.Left
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.fontSize: FontSize.Large
                            textStyle.color: Color.create(primaryColor)
                        }

                        Container {
                            visible: genericTab.accountID.toLowerCase().indexOf("whatsapp") !== -1
                            verticalAlignment: VerticalAlignment.Center
                            horizontalAlignment: HorizontalAlignment.Right
                            preferredWidth: ui.du(8.5)
                            preferredHeight: ui.du(8.5)
                            leftPadding: ui.du(1.0)
                            rightPadding: ui.du(1.0)
                            topPadding: ui.du(1.0)
                            bottomPadding: ui.du(1.0)
                            layout: DockLayout {}
                            ImageView {
                                imageSource: "asset:///images/ic_meta_ai.png"
                                scalingMethod: ScalingMethod.AspectFit
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                            }
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: {
                                        genericTab.openMetaAiChat();
                                    }
                                }
                            ]
                        }
                    
                    }
                }
            }
            
            actions: [
                ActionItem {
                    title: "Mark All Read"
                    imageSource: "asset:///images/ic_done.png"
                    ActionBar.placement: ActionBarPlacement.OnBar
                    onTriggered: {
                        if (genericTab.database) {
                            genericTab.database.markAllChatsAsRead(genericTab.accountID);
                        }
                        var modelSize = internalModel.size();
                        for (var i = 0; i < modelSize; ++i) {
                            var item = internalModel.value(i);
                            if (item && item.unreadCount > 0) {
                                item.unreadCount = 0;
                                internalModel.replace(i, item);
                            }
                        }
                    }
                },
                ActionItem {
                    title: "Compose"
                    imageSource: "asset:///images/ic_compose.png"
                    ActionBar.placement: ActionBarPlacement.Signature
                    onTriggered: {
                        console.log("[GENERIC-TAB] Compose triggered for " + accountID);
                        var contactsPage = contactsPageDelegate.createObject();
                        contactsPage.accountID = accountID;
                        contactsPage.mainRef = mainRef;
                        
                        // Renkleri chatUI'a geçiriyoruz
                        contactsPage.primaryColor = genericTab.primaryColor;
                        contactsPage.chatBgColor = genericTab.chatBgColor;
                        contactsPage.bubbleColor = genericTab.bubbleColor;
                        navigationPane.push(contactsPage);
                    }
                },
                ActionItem {
                    title: "Search"
                    imageSource: "asset:///images/ic_search.png"
                    ActionBar.placement: ActionBarPlacement.OnBar
                    onTriggered: {
                        console.log("[GENERIC-TAB] Search triggered for " + genericTab.accountID);
                        var searchPage = searchPageDelegate.createObject();
                        searchPage.accountID = accountID;
                        searchPage.genericTabRef = genericTab;
                        navigationPane.push(searchPage);
                    }
                },
                ActionItem {
                    title: tabTitle+" Settings"
                    imageSource: "asset:///images/ic_settings.png"
                    ActionBar.placement: ActionBarPlacement.InOverflow
                    onTriggered: {
                        console.log("[GENERIC-TAB] Account Settings triggered");
                        var s = genericSettingsDelegate.createObject();
                        s.accountID = accountID;
                        s.accountName = tabTitle;
                        s.mainRef = mainRef;
                        // Renkleri ayarlara aktar
                        s.tPrimaryColor = primaryColor;
                        s.tChatBgColor = chatBgColor;
                        s.tBubbleColor = bubbleColor;
                        s.tUnreadBadgeColor = unreadBadgeColor;
                        navigationPane.push(s);
                    }
                }
            ]
            Container {
                id: mainC
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                
            ListView {
                id: listView
                dataModel: internalModel
                property variant rootTab: genericTab   
                property variant navPane: navigationPane
                property variant infoPage: infoPage   
                
                function itemType(data, indexPath) {
                    if (data && (data.isLoadMore === true || data.isLoadMore === "true")) {
                        return "loadMore";
                    }
                    return "";
                }
                
                onTriggered: {
                    var selectedItem = dataModel.data(indexPath);
                    
                    if (selectedItem && (selectedItem.isLoadMore === true || selectedItem.isLoadMore === "true")) {
                        return;
                    }
                    
                    if (selectedItem.unreadCount > 0) {
                        selectedItem.unreadCount = 0;
                        dataModel.replace(indexPath[0], selectedItem);
                        
                        if (genericTab.database) {
                            genericTab.database.markChatAsRead(selectedItem.accountID, selectedItem.chatID);
                        }
                    }
                    
                    var chatPage = chatUIDelegate.createObject(navigationPane);
                    chatPage.accountID = selectedItem.accountID;
                    chatPage.chatID = selectedItem.chatID;
                    chatPage.chatTitle = selectedItem.displayUpper;
                    chatPage.chatType = selectedItem.chatType; 
                    chatPage.readOnly = selectedItem.isReadOnly;
                    chatPage.unreadCount = selectedItem.unreadCount;
                    chatPage.avatarUrl = selectedItem.avatarUrl;
                    chatPage.avatarInitial = selectedItem.avatarInitial;
                    chatPage.avatarColor = darkenColor(primaryColor, 90);
                    chatPage.mainRef = mainRef;
                    
                    // Renkleri chatUI'a geçiriyoruz
                    chatPage.primaryColor = genericTab.primaryColor;
                    chatPage.chatBgColor = genericTab.chatBgColor;
                    chatPage.bubbleColor = genericTab.bubbleColor;
                    
                    chatPage.loadMessages();
                    navigationPane.push(chatPage);
                }
                
                listItemComponents: [
                    // --- 1. LOAD MORE BUTTON BİLEŞENİ ---
                    ListItemComponent {
                        type: "loadMore"
                        CustomListItem {
                            id: loadMoreItemRoot
                            dividerVisible: false
                            
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                topPadding: ui.sdu(2.0)
                                bottomPadding: ui.sdu(6.0)
                                layout: DockLayout {}
                                
                                Button {
                                    text: "Load More Chats"
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    
                                    onClicked: {
                                        var currentListView = loadMoreItemRoot.ListItem.view;
                                        if (currentListView && currentListView.rootTab) {
                                            currentListView.rootTab.loadMoreChats();
                                        }
                                    }
                                }
                            }
                        }
                    },
                    
                    // --- 2. NORMAL CHAT BİLEŞENİ ---
                    ListItemComponent {
                        type: ""
                        CustomListItem {
                            dividerVisible: false
                            //highlightAppearance: HighlightAppearance.None
                            navigation.focusPolicy: itemRoot.ListItem.view.rootTab.disableTrackpadFocus ? NavigationFocusPolicy.NotFocusable : undefined                        
                            id: itemRoot
                            
                            onFocusedChanged: {
                                if (focused) {
                                    circle.visible = false;
                                    lastMessageTime.textStyle.color=Color.White;
                                    chatName.textStyle.color=Color.White;
                                    chatPreview.textStyle.color=Color.White;
                                    mute.filterColor=Color.White;
                                    pin.filterColor=Color.White;
                                } else {
                                    circle.visible = true;
                                    lastMessageTime.textStyle.color=(ListItemData.unreadCount > 0) ? Color.create(itemRoot.ListItem.view.rootTab.unreadBadgeColor) : Color.Gray
                                    chatName.textStyle.color=undefined;
                                    chatPreview.textStyle.color=undefined;
                                    mute.filterColor=Color.Gray;
                                    pin.filterColor=Color.Gray;

                                }
                            }
                            
                            contextActions: [
                                ActionSet {
                                    title: ListItemData.displayUpper
                                    subtitle: "Chat Options"
                                    
                                    ActionItem {
                                        title: "Info"
                                        imageSource: "asset:///images/ic_info.png"
                                        
                                        onTriggered: {
                                            var cLV = itemRoot.ListItem.view;
                                            var infoPage = cLV.infoPage.createObject();
                                            infoPage.accountID = ListItemData.accountID; 
                                            infoPage.chatID = ListItemData.chatID;                                                    
                                            cLV.navPane.push(infoPage);                                                                                                                                                                 
                                        }
                                    }
                                    
                                    ActionItem {
                                        title: (ListItemData.isPinned) ? "Unpin" : "Pin"
                                        imageSource: (ListItemData.isPinned) ? "asset:///images/unpin.png" : "asset:///images/pin.png"
                                        
                                        onTriggered: {
                                            var currentListView = itemRoot.ListItem.view;
                                            if(ListItemData.isPinned){
                                                currentListView.rootTab.database.setPin(ListItemData.chatID,false);
                                            }else{
                                                currentListView.rootTab.database.setPin(ListItemData.chatID,true);
                                            }                                                                                                                     
                                        }
                                    }
                                    
                                    ActionItem {
                                        title: (ListItemData.isMuted) ? "Unmute" : "Mute"
                                        imageSource: (ListItemData.isMuted) ? "asset:///images/unmute.png" : "asset:///images/mute.png"
                                        
                                        onTriggered: {
                                            var currentListView = itemRoot.ListItem.view; 
                                            if (currentListView && currentListView.rootTab && currentListView.rootTab.database) {
                                                currentListView.rootTab.database.setMute(ListItemData.chatID, ! ListItemData.isMuted);
                                                console.log("Chat:"+ListItemData.chatID+" için setMute "+ ! ListItemData.isMuted+" ayarı gönderildi!");
                                            }
                                        }
                                    }
                                    
                                    ActionItem {
                                        title: (ListItemData.unreadCount === 0) ? "Mark Unread" : "Mark Read"
                                        imageSource: (ListItemData.unreadCount === 0) ? "asset:///images/unread.png" : "asset:///images/read.png"
                                        
                                        onTriggered: {
                                            var currentListView = itemRoot.ListItem.view;
                                            if(ListItemData.unreadCount === 0){
                                                currentListView.rootTab.database.markChatAsUnread(ListItemData.accountID,ListItemData.chatID);
                                            }else{
                                                currentListView.rootTab.database.markChatAsRead(ListItemData.accountID,ListItemData.chatID);
                                            }                                                                                                                     
                                        }
                                    }
                                    
                                    attachedObjects: [
                                        SystemDialog {
                                            id: deleteConfirmDialog
                                            title: "Delete Chat"
                                            body: ListItemData.chatName
                                            
                                            confirmButton.label: "Delete"
                                            cancelButton.label: "Cancel"
                                            
                                            onFinished: {
                                                var currentListView = itemRoot.ListItem.view;  
                                                if (value == SystemUiResult.ConfirmButtonSelection) {
                                                    currentListView.rootTab.database.deleteChat(ListItemData.chatID);
                                                }
                                            }
                                        }
                                    ]
                                    
                                    DeleteActionItem {
                                        title: "Delete Chat"
                                        onTriggered: {
                                            deleteConfirmDialog.show();
                                        }
                                    }
                                }
                            ]
                            ListItem.onSelectionChanged: {
                                if (selected) {
                                    circle.visible=false;
                                }else{
                                    circle.visible=true;
                                }
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: ui.sdu(2.0); rightPadding: ui.sdu(2.0); topPadding: ui.sdu(2.5); bottomPadding: ui.sdu(2.5)
                                navigation.focusPolicy: itemRoot.ListItem.view.rootTab.disableTrackpadFocus ? NavigationFocusPolicy.NotFocusable : undefined

                                
                                Container {
                                    preferredWidth: ui.sdu(12.0)
                                    preferredHeight: ui.sdu(12.0)
                                    // Profil resmi yoksa arka plan primary color olsun (transparent PNG avatarlarda temiz görünsün)
                                    background: (!ListItemData.avatarUrl || ListItemData.avatarUrl === "") ? Color.create(itemRoot.ListItem.view.rootTab.darkenColor(itemRoot.ListItem.view.rootTab.primaryColor, 90)) : Color.Transparent
                                    verticalAlignment: VerticalAlignment.Center
                                    layout: DockLayout {}
                                    
                                    // Sadece avatar yoksa harf gösterilsin
                                    Label {
                                        visible: ListItemData.chatType == "single" && (!ListItemData.avatarUrl || ListItemData.avatarUrl === "")
                                        text: ListItemData.avatarInitial
                                        textStyle.color: Color.White
                                        textStyle.fontSize: FontSize.Large
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                    }
                                    
                                    // Sadece avatar yoksa kanal ikonu gösterilsin
                                    ImageView {
                                        visible: ListItemData.chatType == "channel" && (!ListItemData.avatarUrl || ListItemData.avatarUrl === "")
                                        imageSource: "asset:///images/channel.png"
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                        preferredWidth: ui.sdu(8.0)
                                        preferredHeight: ui.sdu(8.0)
                                    }
                                    
                                    // Sadece avatar yoksa grup ikonu gösterilsin
                                    ImageView {
                                        visible: ListItemData.chatType == "group" && (!ListItemData.avatarUrl || ListItemData.avatarUrl === "")
                                        imageSource: "asset:///images/ic_group_white.png"
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                        preferredWidth: ui.sdu(8.0)
                                        preferredHeight: ui.sdu(8.0)
                                    }
                                    
                                    // İndirilen gerçek avatar resmi (Varsa en üstte bu görünür)
                                    ImageView {
                                        visible: ListItemData.avatarUrl !== "" && ListItemData.avatarUrl !== undefined
                                        imageSource: ListItemData.avatarUrl
                                        horizontalAlignment: HorizontalAlignment.Center
                                        verticalAlignment: VerticalAlignment.Center
                                        preferredWidth: ui.sdu(12.0)
                                        preferredHeight: ui.sdu(12.0)
                                        
                                    }
                                    
                                    // Çerçeve / maske katmanı
                                    ImageButton {
                                        id: circle
                                        defaultImageSource: itemRoot.ListItem.view.rootTab.isDark ? "asset:///images/bPro.png":"asset:///images/wPro.png"
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        verticalAlignment: VerticalAlignment.Fill
                                        navigation.defaultHighlightEnabled: false
                                        onClicked: {
                                            itemRoot.ListItem.view.rootTab.avatarLarge.imageSource = ListItemData.avatarUrl;
                                            itemRoot.ListItem.view.rootTab.avatarLargeInitial.text = ListItemData.avatarInitial;
                                            itemRoot.ListItem.view.rootTab.avatarLargeLabel.text = ListItemData.displayUpper;
                                            itemRoot.ListItem.view.rootTab.chatInfo.visible = true
                                            itemRoot.ListItem.view.rootTab.overlayCont.visible = true
                                        }
                                    }
                                }
                                
                                Container {
                                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                                    leftPadding: ui.sdu(2.5)
                                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                                    
                                    Container {
                                        
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        
                                        Label {
                                            id: chatName
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                                            text: ListItemData.displayUpper
                                            textStyle.fontWeight: (ListItemData.unreadCount > 0) ? FontWeight.W500 : FontWeight.Normal
                                            textStyle.fontSize: FontSize.Medium
                                            topMargin: 0; bottomMargin: 0
                                        }
                                        Label {
                                            id: lastMessageTime
                                            text: ListItemData.lastMessageTime
                                            textStyle.fontSize: FontSize.XSmall
                                            textStyle.color: (ListItemData.unreadCount > 0) ? Color.create(itemRoot.ListItem.view.rootTab.unreadBadgeColor) : Color.Gray
                                            verticalAlignment: VerticalAlignment.Center                                           
                                        }
                                    }
                                    
                                    Container {
                                        topMargin: ui.sdu(1.0)
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        
                                        Label {
                                            id: chatPreview
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                                            text: ListItemData.displayLower
                                            textStyle.fontSize: FontSize.Small
                                            textStyle.fontWeight: FontWeight.W200
                                            topMargin: 0; bottomMargin: 0
                                            multiline: false
                                        }
                                        
                                        ImageView {
                                            id: mute
                                            visible: (ListItemData.isMuted) 
                                            imageSource: "asset:///images/mute.png" 
                                            preferredWidth: ui.sdu(4.5)
                                            preferredHeight: ui.sdu(4.5)
                                            verticalAlignment: VerticalAlignment.Center
                                            leftMargin: ui.sdu(1.0)
                                            filterColor: Color.Gray 
                                        }
                                        
                                        ImageView {
                                            id: pin
                                            visible: (ListItemData.isPinned) 
                                            imageSource: "asset:///images/pin.png" 
                                            preferredWidth: ui.sdu(4.5)
                                            preferredHeight: ui.sdu(4.5)
                                            verticalAlignment: VerticalAlignment.Center
                                            leftMargin: ui.sdu(1.0)
                                            filterColor: Color.Gray 
                                        }
                                        
                                        Container {
                                            visible: (ListItemData.unreadCount > 0)
                                            // Unread Badge Rengi
                                            background: Color.create(itemRoot.ListItem.view.rootTab.unreadBadgeColor)
                                            preferredWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5)
                                            verticalAlignment: VerticalAlignment.Center
                                            leftMargin: ui.sdu(1.0)
                                            layout: DockLayout {}
                                            Label {
                                                text: ListItemData.unreadCount
                                                textStyle.color: Color.White
                                                textStyle.fontSize: FontSize.XSmall
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                ]
            }
            
            Container {
                id: overlayCont
                visible: false
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                background: Color.create("#cc000000")               
            }
            

            
            Container {
                id: chatInfo
                visible: false
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                Container {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                }
                Container {
                    preferredWidth: ui.sdu(50.0)
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    background: (!avatarLarge.imageSource || avatarLarge.imageSource.toString() === "") ? Color.create(darkenColor(primaryColor, 90)) : Color.Transparent
                    
                    Container {
                        preferredWidth: ui.sdu(50.0)
                        verticalAlignment: VerticalAlignment.Center
                        layout: DockLayout {}
                        
                        // Sadece avatar yoksa harf gösterilsin
                        Label {
                            id: avatarLargeInitial
                            textStyle.color: Color.White
                            textFit.minFontSizeValue: ui.sdu(5.0)
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                        }
                        
                        // Sadece avatar yoksa kanal ikonu gösterilsin
                        ImageView {
                            id: avatarLarge
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            preferredWidth: ui.sdu(50.0)
                            preferredHeight: ui.sdu(50.0)
                            onTouch: {
                                dat.openImage(avatarLarge.imageSource);
                                avatarLarge.imageSource = "";
                                avatarLargeLabel.text = "";
                                avatarLargeInitial.text = "";
                                chatInfo.visible = false;
                                overlayCont.visible = false;
                            }
                        }
                        
                        Container {
                            background: Color.create("#77282828")
                            bottomMargin: 0
                            leftPadding: ui.sdu(2.0)
                            topPadding: ui.sdu(1.0)
                            bottomPadding:ui.sdu(1.0)
                            verticalAlignment: VerticalAlignment.Top
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight}
                            Label {
                                id: avatarLargeLabel
                                verticalAlignment: VerticalAlignment.Center
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: Color.White
                                textStyle.textAlign: TextAlign.Left 
                                leftMargin: 0
                                rightMargin: 0                              
                            }
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }

                            }
                            Container {
                                minWidth: ui.sdu(5.0)
                                preferredHeight: ui.sdu(4.0)
                                maxHeight: ui.sdu(4.0)
                                verticalAlignment: VerticalAlignment.Center
                                layout: DockLayout {}
                                Label {
                                    text: "×"
                                    horizontalAlignment: HorizontalAlignment.Right
                                    verticalAlignment: VerticalAlignment.Center
                                    textStyle.fontSize: FontSize.Large
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.color: Color.White
                                    topMargin: 0
                                    bottomMargin: 0
                                    leftMargin: 0
                                    rightMargin: 0
                                    translationY: -ui.du(0.3)
                                }
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            avatarLarge.imageSource = "";
                                            avatarLargeLabel.text = "";
                                            avatarLargeInitial.text = "";
                                            chatInfo.visible = false;
                                            overlayCont.visible = false;
                                        }
                                    }
                                ]
                            }
                                                        
                            Container {                            
                                preferredWidth:ui.sdu(1.2)
                                minWidth:ui.sdu(1.2)
                            }
                        
                        
                        }              
                    }
                    
                }
                
                Container {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                }
                animations: [
                    ScaleTransition {
                        id: scaleAnim
                        fromX: 0.0
                        toX: 1.0
                        fromY: 0.0
                        toY: 1.0
                        duration: 250
                        // İsteğe bağlı: easingCurve: FractionalCurve.Bezier veya benzeri eğriler eklenebilir
                    }
                ]
                
                onVisibleChanged: {
                    if (visible) {
                        scaleAnim.play();
                    }
                }
            }
            
            }
        }
        
        attachedObjects: [
            ComponentDefinition {
                id: chatUIDelegate
                source: "chatUI.qml"
            },
            ComponentDefinition {
                id: genericSettingsDelegate
                source: "genericSettings.qml"
            },
            ComponentDefinition {
                id: contactsPageDelegate
                source: "contacts.qml"
            },
            ComponentDefinition {
                id: searchPageDelegate
                source: "search.qml"
            },       
            ComponentDefinition {
                id: aboutPage
                source: "about.qml"
            
            },       
            ComponentDefinition {
                id: infoPage
                source: "chatInfo.qml"
            
            }
        ]
    }
}