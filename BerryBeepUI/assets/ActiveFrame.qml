import bb.cascades 1.4

Container {
    id: coverRoot
    horizontalAlignment: HorizontalAlignment.Fill
    verticalAlignment: VerticalAlignment.Fill
    layout: DockLayout {}

    property real coverWidth: 334
    property real coverHeight: 242
    property string layoutMode: computeLayoutMode(coverWidth, coverHeight)

    property bool isDark: app ? app.darkMode : false
    property bool privacyMode: app ? app.activeFramePrivacy : false
    property variant frameData: (app && app.activeFrameData) ? app.activeFrameData : ({})
    property int currentIndex: app ? app.activeFrameIndex : 0

    property bool loggedIn: frameData.loggedIn !== undefined ? frameData.loggedIn : true
    property bool cryptoUnlocked: frameData.cryptoUnlocked !== undefined ? frameData.cryptoUnlocked : true
    property bool serviceRunning: frameData.serviceRunning !== undefined ? frameData.serviceRunning : true
    property int totalUnread: frameData.totalUnread ? frameData.totalUnread : 0
    property variant accountsList: frameData.accounts ? frameData.accounts : []
    property variant chatsList: frameData.chats ? frameData.chats : []

    property variant currentChat: getCurrentChat(chatsList, currentIndex)
    property bool isRotating: chatsList && chatsList.length > 1
    property string pagerText: isRotating ? ((safeIndex(chatsList, currentIndex) + 1) + " / " + chatsList.length) : ""

    property variant bgColor: isDark ? Color.create("#141517") : Color.create("#F6F7F9")
    property variant pillBgColor: isDark ? Color.create("#25272C") : Color.create("#E5E8ED")
    property variant textPrimary: isDark ? Color.create("#F2F3F5") : Color.create("#1A1C1F")
    property variant textSecondary: isDark ? Color.create("#9CA2AE") : Color.create("#5E6470")
    property variant activeAccent: (currentChat && currentChat.accentColor)
                                   ? safeColor(currentChat.accentColor, "#21BD5C")
                                   : safeColor(frameData.accentColor, "#21BD5C")
    property variant warningColor: Color.create("#E67E22")
    property variant errorColor: Color.create("#E53935")

    background: bgColor

    function computeLayoutMode(w, h) {
        if (w <= 0 || h <= 0) return "medium";
        var du = ui.du(1);
        if (!du || du <= 0) du = 10;
        var wDu = w / du;
        var hDu = h / du;
        var ratio = wDu / hDu;
        if (wDu < 24) return "narrowStrip";
        if (hDu < 22 || ratio >= 1.5) return "wideStrip";
        if (hDu >= 32) return "large";
        return "medium";
    }

    function safeIndex(list, idx) {
        if (!list || list.length === 0) return 0;
        if (idx < 0 || idx >= list.length) return 0;
        return idx;
    }

    function getCurrentChat(list, idx) {
        if (!list || list.length === 0) return null;
        return list[safeIndex(list, idx)];
    }

    function safeColor(hexStr, fallback) {
        if (hexStr && typeof hexStr === "string" && hexStr.indexOf("#") === 0 && (hexStr.length === 7 || hexStr.length === 9)) {
            return Color.create(hexStr);
        }
        return Color.create(fallback);
    }

    function getAccount(idx) {
        if (accountsList && idx < accountsList.length) {
            return accountsList[idx];
        }
        return null;
    }

    function connectionText() {
        if (!loggedIn) return "Signed out";
        if (!cryptoUnlocked) return "Locked";
        if (!serviceRunning) return "Sync paused";
        return "Connected";
    }

    function connectionColor() {
        if (!loggedIn) return errorColor;
        if (!cryptoUnlocked || !serviceRunning) return warningColor;
        return Color.create("#21BD5C");
    }

    function hasAvatar(chat) {
        return chat && chat.avatarUrl && chat.avatarUrl !== "";
    }

    function metaLine(chat) {
        if (!chat) return "";
        var t = chat.time ? chat.time : "";
        var u = chat.unreadCount ? chat.unreadCount : 0;
        if (u > 0) {
            var countStr = (u === 1) ? "1 new" : (u + " new");
            return t !== "" ? (t + " · " + countStr) : countStr;
        }
        return t;
    }

    attachedObjects: [
        LayoutUpdateHandler {
            onLayoutFrameChanged: {
                coverRoot.coverWidth = layoutFrame.width;
                coverRoot.coverHeight = layoutFrame.height;
            }
        }
    ]

    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        layout: StackLayout {
            orientation: LayoutOrientation.TopToBottom
        }

        // Subtle top accent bar matching current chat's network
        Container {
            horizontalAlignment: HorizontalAlignment.Fill
            preferredHeight: ui.du(0.4)
            background: (!loggedIn) ? errorColor
                      : (!cryptoUnlocked || !serviceRunning) ? warningColor
                      : activeAccent
        }

        // ============================================================
        // 1. NARROW STRIP (8-up on Classic / Q10 / Q5 / Passport)
        // ============================================================
        Container {
            visible: layoutMode === "narrowStrip"
            horizontalAlignment: HorizontalAlignment.Fill
            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
            leftPadding: ui.du(1.0)
            rightPadding: ui.du(1.0)
            topPadding: ui.du(1.0)
            bottomPadding: ui.du(1.0)
            layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

            // Privacy or offline narrow
            Container {
                visible: privacyMode || !loggedIn || !cryptoUnlocked || currentChat === null
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: DockLayout {}

                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                    Label {
                        text: !loggedIn ? "!" : (totalUnread > 99 ? "99+" : ("" + totalUnread))
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.Large
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: !loggedIn ? errorColor : (totalUnread > 0 ? activeAccent : textPrimary)
                    }
                    Label {
                        text: connectionText()
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.XXSmall
                        textStyle.color: textSecondary
                    }
                }
            }

            // Single chat narrow view (no preview)
            Container {
                visible: !privacyMode && loggedIn && cryptoUnlocked && currentChat !== null
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                Label {
                    visible: isRotating
                    text: pagerText
                    horizontalAlignment: HorizontalAlignment.Center
                    textStyle.fontSize: FontSize.XXSmall
                    textStyle.fontWeight: FontWeight.W600
                    textStyle.color: activeAccent
                    bottomMargin: ui.du(0.6)
                }

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    layout: DockLayout {}

                    Container {
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                        // Avatar + network badge
                        Container {
                            horizontalAlignment: HorizontalAlignment.Center
                            preferredWidth: ui.du(5.6)
                            preferredHeight: ui.du(5.6)
                            bottomMargin: ui.du(0.8)
                            layout: DockLayout {}

                            Container {
                                visible: !hasAvatar(currentChat)
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                background: activeAccent
                                layout: DockLayout {}
                                Label {
                                    text: currentChat ? currentChat.avatarInitial : "?"
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    textStyle.fontSize: FontSize.Medium
                                    textStyle.fontWeight: FontWeight.W600
                                    textStyle.color: Color.White
                                }
                            }

                            ImageView {
                                visible: hasAvatar(currentChat)
                                imageSource: hasAvatar(currentChat) ? currentChat.avatarUrl : ""
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                scalingMethod: ScalingMethod.AspectFill
                            }

                            Container {
                                horizontalAlignment: HorizontalAlignment.Right
                                verticalAlignment: VerticalAlignment.Bottom
                                background: bgColor
                                leftPadding: ui.du(0.2)
                                topPadding: ui.du(0.2)
                                ImageView {
                                    imageSource: (currentChat && currentChat.icon) ? currentChat.icon : ""
                                    preferredWidth: ui.du(2.0)
                                    preferredHeight: ui.du(2.0)
                                    scalingMethod: ScalingMethod.AspectFit
                                    filterColor: activeAccent
                                }
                            }
                        }

                        Label {
                            text: currentChat ? currentChat.title : ""
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.color: textPrimary
                        }

                        Label {
                            text: metaLine(currentChat)
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.color: textSecondary
                            topMargin: ui.du(0.2)
                        }
                    }
                }
            }
        }

        // ============================================================
        // 2. WIDE STRIP (8-up on Z10 / Z30 / Leap)
        // ============================================================
        Container {
            visible: layoutMode === "wideStrip"
            horizontalAlignment: HorizontalAlignment.Fill
            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
            leftPadding: ui.du(1.8)
            rightPadding: ui.du(1.8)
            topPadding: ui.du(1.2)
            bottomPadding: ui.du(1.2)
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

            // Privacy / Offline Wide
            Container {
                visible: privacyMode || !loggedIn || !cryptoUnlocked
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                Label {
                    text: !loggedIn ? "!" : (totalUnread > 99 ? "99+" : ("" + totalUnread))
                    verticalAlignment: VerticalAlignment.Center
                    rightMargin: ui.du(1.8)
                    textStyle.fontSize: FontSize.Large
                    textStyle.fontWeight: FontWeight.W600
                    textStyle.color: !loggedIn ? errorColor : (totalUnread > 0 ? activeAccent : textPrimary)
                }

                Container {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                    Label {
                        text: connectionText()
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: connectionColor()
                    }

                    Container {
                        visible: loggedIn && cryptoUnlocked
                        topMargin: ui.du(0.5)
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                        Container {
                            visible: getAccount(0) !== null
                            rightMargin: ui.du(1.4)
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            ImageView {
                                imageSource: getAccount(0) ? getAccount(0).icon : ""
                                preferredWidth: ui.du(2.4)
                                preferredHeight: ui.du(2.4)
                                scalingMethod: ScalingMethod.AspectFit
                                verticalAlignment: VerticalAlignment.Center
                                filterColor: getAccount(0) ? safeColor(getAccount(0).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                            }
                            Label {
                                text: getAccount(0) ? ("" + getAccount(0).unreadCount) : "0"
                                leftMargin: ui.du(0.4)
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.fontWeight: FontWeight.W600
                                textStyle.color: textPrimary
                                verticalAlignment: VerticalAlignment.Center
                            }
                        }

                        Container {
                            visible: getAccount(1) !== null
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            ImageView {
                                imageSource: getAccount(1) ? getAccount(1).icon : ""
                                preferredWidth: ui.du(2.4)
                                preferredHeight: ui.du(2.4)
                                scalingMethod: ScalingMethod.AspectFit
                                verticalAlignment: VerticalAlignment.Center
                                filterColor: getAccount(1) ? safeColor(getAccount(1).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                            }
                            Label {
                                text: getAccount(1) ? ("" + getAccount(1).unreadCount) : "0"
                                leftMargin: ui.du(0.4)
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.fontWeight: FontWeight.W600
                                textStyle.color: textPrimary
                                verticalAlignment: VerticalAlignment.Center
                            }
                        }
                    }
                }
            }

            // Single chat wide view (no preview)
            Container {
                visible: !privacyMode && loggedIn && cryptoUnlocked
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                Container {
                    verticalAlignment: VerticalAlignment.Center
                    preferredWidth: ui.du(6.0)
                    preferredHeight: ui.du(6.0)
                    rightMargin: ui.du(1.6)
                    layout: DockLayout {}

                    Container {
                        visible: !hasAvatar(currentChat)
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        background: activeAccent
                        layout: DockLayout {}
                        Label {
                            text: currentChat ? currentChat.avatarInitial : "B"
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                            textStyle.fontSize: FontSize.Medium
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: Color.White
                        }
                    }

                    ImageView {
                        visible: hasAvatar(currentChat)
                        imageSource: hasAvatar(currentChat) ? currentChat.avatarUrl : ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scalingMethod: ScalingMethod.AspectFill
                    }

                    Container {
                        horizontalAlignment: HorizontalAlignment.Right
                        verticalAlignment: VerticalAlignment.Bottom
                        background: bgColor
                        leftPadding: ui.du(0.2)
                        topPadding: ui.du(0.2)
                        ImageView {
                            imageSource: (currentChat && currentChat.icon) ? currentChat.icon : "asset:///images/beeper.png"
                            preferredWidth: ui.du(2.2)
                            preferredHeight: ui.du(2.2)
                            scalingMethod: ScalingMethod.AspectFit
                            filterColor: activeAccent
                        }
                    }
                }

                Container {
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        Label {
                            text: currentChat && currentChat.network ? currentChat.network : "Berry Beep"
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: activeAccent
                            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                        }
                        Label {
                            visible: isRotating
                            text: pagerText
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: textSecondary
                        }
                    }

                    Label {
                        text: currentChat ? currentChat.title : "No recent messages"
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.color: textPrimary
                        topMargin: ui.du(0.2)
                    }

                    Label {
                        text: metaLine(currentChat)
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: textSecondary
                        topMargin: ui.du(0.2)
                    }
                }
            }
        }

        // ============================================================
        // 3. MEDIUM & LARGE 4-UP (Centered Single-Chat Hero Card)
        // ============================================================
        Container {
            visible: layoutMode === "medium" || layoutMode === "large"
            horizontalAlignment: HorizontalAlignment.Fill
            layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
            leftPadding: ui.du(1.8)
            rightPadding: ui.du(1.8)
            topPadding: ui.du(1.3)
            bottomPadding: ui.du(1.4)
            layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

            // --- STATE A: SIGNED OUT / LOCKED ---
            Container {
                visible: !loggedIn || !cryptoUnlocked
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: DockLayout {}

                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                    ImageView {
                        imageSource: "asset:///images/beeper.png"
                        preferredWidth: ui.du(5.5)
                        preferredHeight: ui.du(5.5)
                        scalingMethod: ScalingMethod.AspectFit
                        horizontalAlignment: HorizontalAlignment.Center
                        bottomMargin: ui.du(1.0)
                        filterColor: textPrimary
                    }
                    Label {
                        text: !loggedIn ? "Sign in required" : "Messages locked"
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.color: textPrimary
                    }
                }
            }

            // --- STATE B: PRIVACY MODE (Network Unread Counts + Connection Status) ---
            Container {
                visible: loggedIn && cryptoUnlocked && privacyMode
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                Label {
                    text: connectionText()
                    textStyle.fontSize: FontSize.XSmall
                    textStyle.fontWeight: FontWeight.W600
                    textStyle.color: connectionColor()
                    bottomMargin: ui.du(1.2)
                }

                // Net 0
                Container {
                    visible: getAccount(0) !== null
                    horizontalAlignment: HorizontalAlignment.Fill
                    bottomMargin: ui.du(1.0)
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        imageSource: getAccount(0) ? getAccount(0).icon : ""
                        preferredWidth: ui.du(2.8)
                        preferredHeight: ui.du(2.8)
                        scalingMethod: ScalingMethod.AspectFit
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(1.2)
                        filterColor: getAccount(0) ? safeColor(getAccount(0).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                    }
                    Label {
                        text: getAccount(0) ? getAccount(0).network : ""
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: textPrimary
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Label {
                        text: getAccount(0) ? ("" + getAccount(0).unreadCount) : "0"
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: (getAccount(0) && getAccount(0).unreadCount > 0) ? safeColor(getAccount(0).primaryColor, "#21BD5C") : textSecondary
                        verticalAlignment: VerticalAlignment.Center
                    }
                }

                // Net 1
                Container {
                    visible: getAccount(1) !== null
                    horizontalAlignment: HorizontalAlignment.Fill
                    bottomMargin: ui.du(1.0)
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        imageSource: getAccount(1) ? getAccount(1).icon : ""
                        preferredWidth: ui.du(2.8)
                        preferredHeight: ui.du(2.8)
                        scalingMethod: ScalingMethod.AspectFit
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(1.2)
                        filterColor: getAccount(1) ? safeColor(getAccount(1).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                    }
                    Label {
                        text: getAccount(1) ? getAccount(1).network : ""
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: textPrimary
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Label {
                        text: getAccount(1) ? ("" + getAccount(1).unreadCount) : "0"
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: (getAccount(1) && getAccount(1).unreadCount > 0) ? safeColor(getAccount(1).primaryColor, "#21BD5C") : textSecondary
                        verticalAlignment: VerticalAlignment.Center
                    }
                }

                // Net 2
                Container {
                    visible: getAccount(2) !== null
                    horizontalAlignment: HorizontalAlignment.Fill
                    bottomMargin: ui.du(1.0)
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        imageSource: getAccount(2) ? getAccount(2).icon : ""
                        preferredWidth: ui.du(2.8)
                        preferredHeight: ui.du(2.8)
                        scalingMethod: ScalingMethod.AspectFit
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(1.2)
                        filterColor: getAccount(2) ? safeColor(getAccount(2).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                    }
                    Label {
                        text: getAccount(2) ? getAccount(2).network : ""
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: textPrimary
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Label {
                        text: getAccount(2) ? ("" + getAccount(2).unreadCount) : "0"
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: (getAccount(2) && getAccount(2).unreadCount > 0) ? safeColor(getAccount(2).primaryColor, "#21BD5C") : textSecondary
                        verticalAlignment: VerticalAlignment.Center
                    }
                }

                // Net 3 (large only)
                Container {
                    visible: layoutMode === "large" && getAccount(3) !== null
                    horizontalAlignment: HorizontalAlignment.Fill
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        imageSource: getAccount(3) ? getAccount(3).icon : ""
                        preferredWidth: ui.du(2.8)
                        preferredHeight: ui.du(2.8)
                        scalingMethod: ScalingMethod.AspectFit
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(1.2)
                        filterColor: getAccount(3) ? safeColor(getAccount(3).primaryColor, isDark ? "#FFFFFF" : "#22252A") : textPrimary
                    }
                    Label {
                        text: getAccount(3) ? getAccount(3).network : ""
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: textPrimary
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Label {
                        text: getAccount(3) ? ("" + getAccount(3).unreadCount) : "0"
                        textStyle.fontSize: FontSize.Small
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: (getAccount(3) && getAccount(3).unreadCount > 0) ? safeColor(getAccount(3).primaryColor, "#21BD5C") : textSecondary
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
            }

            // --- STATE C: SINGLE CHAT HERO CARD (No Preview, Balanced Proportions) ---
            Container {
                visible: loggedIn && cryptoUnlocked && !privacyMode && currentChat !== null
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                // Top Row: Network Name (left) + Pager Indicator "1 / 3" (right)
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                    Label {
                        text: !serviceRunning ? "Sync paused"
                            : (currentChat && currentChat.network ? currentChat.network : "Berry Beep")
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: !serviceRunning ? warningColor : activeAccent
                        verticalAlignment: VerticalAlignment.Center
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }

                    // Rotation pager indicator (e.g. "1 / 4")
                    Container {
                        visible: isRotating
                        leftPadding: ui.du(0.8)
                        rightPadding: ui.du(0.8)
                        topPadding: ui.du(0.15)
                        bottomPadding: ui.du(0.15)
                        background: pillBgColor
                        verticalAlignment: VerticalAlignment.Center
                        Label {
                            text: pagerText
                            textStyle.fontSize: FontSize.XXSmall
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: textPrimary
                        }
                    }
                }

                // Centered Hero Content: Avatar (+ Network Badge) + Sender + Time/Count
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    layout: DockLayout {}

                    Container {
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                        // Avatar with network icon badge in bottom-right corner
                        Container {
                            horizontalAlignment: HorizontalAlignment.Center
                            preferredWidth: layoutMode === "large" ? ui.du(9.0) : ui.du(7.2)
                            preferredHeight: layoutMode === "large" ? ui.du(9.0) : ui.du(7.2)
                            bottomMargin: ui.du(1.2)
                            layout: DockLayout {}

                            Container {
                                visible: !hasAvatar(currentChat)
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                background: activeAccent
                                layout: DockLayout {}
                                Label {
                                    text: currentChat ? currentChat.avatarInitial : "?"
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    textStyle.fontSize: FontSize.Large
                                    textStyle.fontWeight: FontWeight.W600
                                    textStyle.color: Color.White
                                }
                            }

                            ImageView {
                                visible: hasAvatar(currentChat)
                                imageSource: hasAvatar(currentChat) ? currentChat.avatarUrl : ""
                                horizontalAlignment: HorizontalAlignment.Fill
                                verticalAlignment: VerticalAlignment.Fill
                                scalingMethod: ScalingMethod.AspectFill
                            }

                            Container {
                                horizontalAlignment: HorizontalAlignment.Right
                                verticalAlignment: VerticalAlignment.Bottom
                                background: bgColor
                                leftPadding: ui.du(0.25)
                                topPadding: ui.du(0.25)
                                ImageView {
                                    imageSource: (currentChat && currentChat.icon) ? currentChat.icon : ""
                                    preferredWidth: ui.du(2.5)
                                    preferredHeight: ui.du(2.5)
                                    scalingMethod: ScalingMethod.AspectFit
                                    filterColor: activeAccent
                                }
                            }
                        }

                        // Sender Name (clean, balanced size — not oversized)
                        Label {
                            text: currentChat ? currentChat.title : ""
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.Small
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.color: textPrimary
                        }

                        // Time + unread count for this chat
                        Label {
                            text: metaLine(currentChat)
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: textSecondary
                            topMargin: ui.du(0.3)
                        }
                    }
                }
            }

            // Empty fallback
            Container {
                visible: loggedIn && cryptoUnlocked && !privacyMode && currentChat === null
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                layout: DockLayout {}
                Label {
                    text: "No recent messages"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Small
                    textStyle.color: textSecondary
                }
            }
        }
    }
}
