import bb.cascades 1.4

NavigationPane {
    id: navigationPane
    property variant currentChatPage: null
    property string currentChatId: ""

    function getDefaultColors(accID, isDark) {
        var net = accID ? accID.toLowerCase() : "";
        if (net.indexOf("whatsapp") !== -1) {
            return { primary: "#21BD5C", bg: isDark ? "#000000" : "#E5DDD5", bubble: isDark ? "#134D37" : "#D8FDD2" };
        }
        if (net.indexOf("telegram") !== -1) {
            return { primary: "#24A1DE", bg: isDark ? "#000000" : "#E4ECEF", bubble: isDark ? "#14374B" : "#E1FFC7" };
        }
        if (net.indexOf("instagram") !== -1) {
            return { primary: "#E1306C", bg: isDark ? "#000000" : "#CCCCCC", bubble: isDark ? "#382029" : "#f9d6e2" };
        }
        if (net.indexOf("signal") !== -1) {
            return { primary: "#3A76F0", bg: isDark ? "#000000" : "#CCCCCC", bubble: isDark ? "#122649" : "#d8e4fc" };
        }
        if (net.indexOf("facebook") !== -1 || net.indexOf("meta") !== -1) {
            return { primary: "#0084FF", bg: isDark ? "#000000" : "#CCCCCC", bubble: isDark ? "#123356" : "#cce6ff" };
        }
        if (net.indexOf("twitter") !== -1) {
            return { primary: "#000000", bg: isDark ? "#000000" : "#CCCCCC", bubble: isDark ? "#262626" : "#d9d9d9" };
        }
        if (net.indexOf("discord") !== -1) {
            return { primary: "#5865F2", bg: isDark ? "#000000" : "#E3E5E8", bubble: isDark ? "#2B2D42" : "#E0E3FF" };
        }
        return { primary: "#444444", bg: isDark ? "#000000" : "#F0F0F0", bubble: isDark ? "#262626" : "#D8FDD2" };
    }

    function darkenColor(hex, percent) {
        if (!hex || hex.length < 7) return "#333333";
        var r = parseInt(hex.substr(1, 2), 16);
        var g = parseInt(hex.substr(3, 2), 16);
        var b = parseInt(hex.substr(5, 2), 16);
        r = Math.max(0, Math.floor(r * (percent / 100.0)));
        g = Math.max(0, Math.floor(g * (percent / 100.0)));
        b = Math.max(0, Math.floor(b * (percent / 100.0)));
        var rh = (r < 16 ? "0" : "") + r.toString(16);
        var gh = (g < 16 ? "0" : "") + g.toString(16);
        var bh = (b < 16 ? "0" : "") + b.toString(16);
        return "#" + rh + gh + bh;
    }

    function openChatInCard(accID, cID) {
        if (!accID || !cID) return;
        app.clearPendingInvoke();

        // Pop any secondary pages (e.g. chatInfo / attachment) if card was pooled
        while (navigationPane.count() > 1) {
            var sub = navigationPane.pop();
            if (sub) sub.destroy();
        }

        if (currentChatPage && currentChatId === cID) {
            currentChatPage.loadMessages();
            return;
        }

        var info = dat.getChatInfoForCard(accID, cID);
        var isDark = app.darkMode;
        var colors = getDefaultColors(accID, isDark);
        var modeSuffix = isDark ? "dark_" : "light_";
        var savedPrimary = app.getSetting("theme_primary_" + modeSuffix + accID, "");
        var savedBg = app.getSetting("theme_bg_" + modeSuffix + accID, "");
        var savedBubble = app.getSetting("theme_bubble_" + modeSuffix + accID, "");
        var pColor = (savedPrimary && savedPrimary !== "") ? savedPrimary : colors.primary;
        var bgColor = (savedBg && savedBg !== "") ? savedBg : colors.bg;
        var bColor = (savedBubble && savedBubble !== "") ? savedBubble : colors.bubble;

        // Apply network primary color to Cascades theme / ActionBar & TitleBar
        app.setActionBarColor(pColor);

        dat.markChatAsRead(accID, cID);

        var isNewRoot = false;
        var chatPage = currentChatPage;
        if (!chatPage) {
            chatPage = chatUIDelegate.createObject(navigationPane);
            currentChatPage = chatPage;
            isNewRoot = true;
        }

        currentChatId = cID;
        chatPage.accountID = accID;
        chatPage.chatID = cID;
        chatPage.chatTitle = (info && info.chatTitle) ? info.chatTitle : cID;
        chatPage.chatType = (info && info.chatType) ? info.chatType : "single";
        chatPage.readOnly = (info && info.isReadOnly) ? true : false;
        chatPage.unreadCount = 0;
        chatPage.avatarUrl = (info && info.avatarUrl) ? info.avatarUrl : "";
        chatPage.avatarInitial = (info && info.avatarInitial) ? info.avatarInitial : "?";
        chatPage.avatarColor = darkenColor(pColor, 90);
        chatPage.primaryColor = pColor;
        chatPage.chatBgColor = bgColor;
        chatPage.bubbleColor = bColor;

        chatPage.loadMessages();
        if (isNewRoot) {
            navigationPane.push(chatPage);
        }
    }

    onPopTransitionEnded: {
        if (page && page !== currentChatPage) {
            page.destroy();
        }
    }

    onCreationCompleted: {
        app.openChatRequested.connect(navigationPane.openChatInCard);
        var pAcc = app.pendingAccountId();
        var pChat = app.pendingChatId();
        if (pAcc && pChat) {
            openChatInCard(pAcc, pChat);
        }
    }

    attachedObjects: [
        ComponentDefinition {
            id: chatUIDelegate
            source: "chatUI.qml"
        }
    ]
}
