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
            return { primary: "#24A1DE", bg: isDark ? "#000000" : "#E4ECEF", bubble: isDark ? "#163D54" : "#D6F2FF" };
        }
        if (net.indexOf("instagram") !== -1) {
            return { primary: "#E1306C", bg: isDark ? "#000000" : "#EFE9EC", bubble: isDark ? "#4A1D31" : "#FAD6E3" };
        }
        if (net.indexOf("signal") !== -1) {
            return { primary: "#3A76F0", bg: isDark ? "#000000" : "#E8ECF4", bubble: isDark ? "#1A3263" : "#D4E3FC" };
        }
        if (net.indexOf("facebook") !== -1 || net.indexOf("meta") !== -1 || net.indexOf("messenger") !== -1) {
            return { primary: "#0084FF", bg: isDark ? "#000000" : "#E8EEF5", bubble: isDark ? "#153A63" : "#CCE5FF" };
        }
        if (net.indexOf("twitter") !== -1 || net === "x" || net.indexOf("x_") !== -1) {
            return { primary: "#546E7A", bg: isDark ? "#000000" : "#EAECEF", bubble: isDark ? "#263238" : "#D6E0E5" };
        }
        if (net.indexOf("gmessages") !== -1 || net.indexOf("googlemessages") !== -1 || net.indexOf("rcs") !== -1 || net.indexOf("sms") !== -1) {
            return { primary: "#1A73E8", bg: isDark ? "#000000" : "#E8EEF5", bubble: isDark ? "#173761" : "#D1E3FA" };
        }
        if (net.indexOf("googlechat") !== -1 || net.indexOf("gchat") !== -1) {
            return { primary: "#00897B", bg: isDark ? "#000000" : "#E6EFEF", bubble: isDark ? "#12423D" : "#CBECE8" };
        }
        if (net.indexOf("linkedin") !== -1) {
            return { primary: "#0A66C2", bg: isDark ? "#000000" : "#EAE6E0", bubble: isDark ? "#143457" : "#CEE0F3" };
        }
        if (net.indexOf("discord") !== -1) {
            return { primary: "#5865F2", bg: isDark ? "#000000" : "#E8EAF4", bubble: isDark ? "#232859" : "#DCDFFC" };
        }
        if (net.indexOf("slack") !== -1) {
            return { primary: "#7C3085", bg: isDark ? "#000000" : "#EFEAF0", bubble: isDark ? "#3D1B42" : "#E9D6EC" };
        }
        if (net.indexOf("bluesky") !== -1 || net.indexOf("bsky") !== -1) {
            return { primary: "#1185FE", bg: isDark ? "#000000" : "#E8EFF7", bubble: isDark ? "#14375E" : "#D2E8FF" };
        }
        if (net.indexOf("reddit") !== -1) {
            return { primary: "#FF4500", bg: isDark ? "#000000" : "#F2EAE6", bubble: isDark ? "#4D2014" : "#FFE0D4" };
        }
        if (net.indexOf("irc") !== -1 || net.indexOf("libera") !== -1) {
            return { primary: "#5E35B1", bg: isDark ? "#000000" : "#ECE9F3", bubble: isDark ? "#2E1C54" : "#E2D9F5" };
        }
        if (net.indexOf("matrix") !== -1) {
            return { primary: "#0DBD8B", bg: isDark ? "#000000" : "#E6F0EC", bubble: isDark ? "#114233" : "#CCF2E6" };
        }
        if (net.indexOf("imessage") !== -1) {
            return { primary: "#34C759", bg: isDark ? "#000000" : "#E8F0EA", bubble: isDark ? "#154726" : "#D4F4DC" };
        }
        if (net.indexOf("line") !== -1) {
            return { primary: "#06C755", bg: isDark ? "#000000" : "#E5EDF5", bubble: isDark ? "#114526" : "#CCF4DC" };
        }
        if (net.indexOf("tumblr") !== -1) {
            return { primary: "#4A76A8", bg: isDark ? "#000000" : "#E6ECF2", bubble: isDark ? "#1D324A" : "#D3E2F2" };
        }
        if (net.indexOf("beeper") !== -1) {
            return { primary: "#6B5CE7", bg: isDark ? "#000000" : "#ECEAF5", bubble: isDark ? "#2A2359" : "#E0DBFC" };
        }
        return { primary: "#546E7A", bg: isDark ? "#000000" : "#EAECEF", bubble: isDark ? "#263238" : "#D8E2E8" };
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
            dat.markChatAsRead(accID, cID);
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
