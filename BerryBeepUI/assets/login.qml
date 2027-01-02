import bb.cascades 1.4
import bb.system 1.2

NavigationPane {
    id: settingsNavigation
    property variant datSet: dat
    property variant accs: []
    property bool isDark: app.darkMode
    property bool isLoggedIn: false
    property bool isUnlocked: false
    property bool showRecoveryEditor: false
    property bool showRecoveryPlain: false
    property bool hasAccounts: false
    property bool isSyncing: false
    property bool serviceRunning: false
    property string serviceStatusDetail: "Checking..."
    property string userIdText: ""
    property string userEmailText: ""

    function iconForNetwork(netName, accId) {
        var s = ((netName || "") + " " + (accId || "")).toLowerCase();
        if (s.indexOf("whatsapp") !== -1) return "asset:///images/whatsapp.png";
        if (s.indexOf("telegram") !== -1) return "asset:///images/telegram.png";
        if (s.indexOf("instagram") !== -1) return "asset:///images/instagram.png";
        if (s.indexOf("signal") !== -1) return "asset:///images/signal.png";
        if (s.indexOf("facebook") !== -1 || s.indexOf("messenger") !== -1 || s.indexOf("meta") !== -1) return "asset:///images/facebook.png";
        if (s.indexOf("twitter") !== -1 || s.indexOf("x_") !== -1 || s === "x") return "asset:///images/x.png";
        if (s.indexOf("googlemessages") !== -1 || s.indexOf("gmessages") !== -1 || s.indexOf("rcs") !== -1) return "asset:///images/googlemessages.png";
        if (s.indexOf("googlechat") !== -1 || s.indexOf("gchat") !== -1) return "asset:///images/googlechat.png";
        if (s.indexOf("linkedin") !== -1) return "asset:///images/linkedin.png";
        if (s.indexOf("discord") !== -1) return "asset:///images/discord.png";
        if (s.indexOf("slack") !== -1) return "asset:///images/slack.png";
        if (s.indexOf("matrix") !== -1) return "asset:///images/matrix.png";
        if (s.indexOf("line") !== -1) return "asset:///images/line.png";
        if (s.indexOf("tumblr") !== -1) return "asset:///images/tumblr.png";
        if (s.indexOf("bluesky") !== -1 || s.indexOf("bsky") !== -1) return "asset:///images/bluesky.png";
        if (s.indexOf("imessage") !== -1) return "asset:///images/imessage.png";
        if (s.indexOf("reddit") !== -1) return "asset:///images/reddit.png";
        if (s.indexOf("irc") !== -1 || s.indexOf("libera") !== -1) return "asset:///images/irc.png";
        return "asset:///images/beeper.png";
    }

    function cleanup() {
        screenManager.setKeepAwake(false);
        datSet.settingsReady.disconnect(onSettingsReadyHandler);
        datSet.syncProgress.disconnect(onSyncProgressHandler);
        datSet.syncComplete.disconnect(onSyncCompleteHandler);
        datSet.connectionStatus.disconnect(onConnectionStatusHandler);
        datSet.emailCodeSent.disconnect(onEmailCodeSentHandler);
        datSet.beeperLoginSucceeded.disconnect(onBeeperLoginSucceededHandler);
        datSet.beeperLoginFailed.disconnect(onBeeperLoginFailedHandler);
        datSet.beeperLoggedOut.disconnect(onBeeperLoggedOutHandler);
        datSet.cryptoBackupRestored.disconnect(onCryptoBackupRestoredHandler);
        datSet.cryptoBackupFailed.disconnect(onCryptoBackupFailedHandler);
        app.backgroundServiceStatusChanged.disconnect(onBackgroundServiceStatusHandler);
    }

    function onBackgroundServiceStatusHandler(running, detail) {
        serviceRunning = running;
        serviceStatusDetail = detail;
    }

    function onSettingsReadyHandler(list) {
        populateSettingsList(list);
        busyIndicator.running = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = list && list.length > 0
            ? (list.length + " network(s) loaded. Toggle the ones you want and tap Sync Now.")
            : "No connected networks found.";
    }

    function onSyncProgressHandler(message, progress) {
        isSyncing = true;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = message;
        syncProgressIndicator.visible = true;
        if (progress > syncProgressIndicator.value) {
            syncProgressIndicator.value = progress;
        }
        busyIndicator.running = false;
    }

    function onSyncCompleteHandler() {
        isSyncing = false;
        busyIndicator.running = false;
        syncProgressIndicator.visible = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Sync completed successfully.";
        datSet.setInitRun(true);
        screenManager.setKeepAwake(false);
    }

    function onConnectionStatusHandler(response) {
        syncStatusLabel.visible = true;
        syncStatusLabel.text = response;
    }

    function onEmailCodeSentHandler(email) {
        busyIndicator.running = false;
        codeContainer.visible = true;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Verification code sent to " + email + ".";
    }

    function onBeeperLoginSucceededHandler(userId, deviceId) {
        busyIndicator.running = false;
        isLoggedIn = true;
        userIdText = userId;
        userEmailText = datSet.getBeeperEmail();
        isUnlocked = datSet.isCryptoUnlocked();
        showRecoveryEditor = !isUnlocked;
        codeContainer.visible = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Signed in (" + deviceId + "). Enter your Recovery Code to unlock encrypted chats.";
        datSet.fetchAccounts();
    }

    function onBeeperLoginFailedHandler(errMsg) {
        busyIndicator.running = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Error: " + errMsg;
    }

    function onBeeperLoggedOutHandler() {
        busyIndicator.running = false;
        isLoggedIn = false;
        isUnlocked = false;
        showRecoveryEditor = false;
        hasAccounts = false;
        userIdText = "";
        codeContainer.visible = false;
        codeField.text = "";
        populateSettingsList([]);
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Signed out.";
    }

    function onCryptoBackupRestoredHandler(sessionCount) {
        busyIndicator.running = false;
        isUnlocked = true;
        showRecoveryEditor = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Encryption unlocked (" + sessionCount + " keys). Refreshing networks...";
        datSet.fetchAccounts();
    }

    function onCryptoBackupFailedHandler(errMsg) {
        busyIndicator.running = false;
        syncStatusLabel.visible = true;
        syncStatusLabel.text = "Recovery error: " + errMsg;
    }

    function populateSettingsList(list) {
        var rows = [row0, row1, row2, row3, row4, row5, row6, row7, row8, row9];
        var icons = [ico0, ico1, ico2, ico3, ico4, ico5, ico6, ico7, ico8, ico9];
        var labs = [lab0, lab1, lab2, lab3, lab4, lab5, lab6, lab7, lab8, lab9];
        var togs = [tog0, tog1, tog2, tog3, tog4, tog5, tog6, tog7, tog8, tog9];
        var tempAccs = [];

        for (var j = 0; j < 10; j++) {
            if (rows[j]) rows[j].visible = false;
        }

        if (!list || list.length === 0) {
            accs = [];
            hasAccounts = false;
            return;
        }

        for (var i = 0; i < list.length && i < 10; i++) {
            if (icons[i]) icons[i].imageSource = iconForNetwork(list[i].network, list[i].account);
            if (labs[i]) labs[i].text = list[i].network;
            if (togs[i]) togs[i].checked = list[i].active;
            if (rows[i]) rows[i].visible = true;
            tempAccs[i] = list[i].account;
        }
        accs = tempAccs;
        hasAccounts = (tempAccs.length > 0);
    }

    onCreationCompleted: {
        screenManager.setKeepAwake(true);

        datSet.settingsReady.connect(onSettingsReadyHandler);
        datSet.syncProgress.connect(onSyncProgressHandler);
        datSet.syncComplete.connect(onSyncCompleteHandler);
        datSet.connectionStatus.connect(onConnectionStatusHandler);
        datSet.emailCodeSent.connect(onEmailCodeSentHandler);
        datSet.beeperLoginSucceeded.connect(onBeeperLoginSucceededHandler);
        datSet.beeperLoginFailed.connect(onBeeperLoginFailedHandler);
        datSet.beeperLoggedOut.connect(onBeeperLoggedOutHandler);
        datSet.cryptoBackupRestored.connect(onCryptoBackupRestoredHandler);
        datSet.cryptoBackupFailed.connect(onCryptoBackupFailedHandler);
        app.backgroundServiceStatusChanged.connect(onBackgroundServiceStatusHandler);

        var savedEmail = datSet.getBeeperEmail();
        if (savedEmail) {
            emailField.text = savedEmail;
            userEmailText = savedEmail;
        }
        var savedRecovery = datSet.getCredentials("recoveryKey");
        if (savedRecovery) {
            recoveryCodeField.text = savedRecovery;
        }
        if (datSet.isBeeperLoggedIn()) {
            isLoggedIn = true;
            userIdText = datSet.getBeeperUserId();
            isUnlocked = datSet.isCryptoUnlocked();
            showRecoveryEditor = !isUnlocked;
        }

        var list = datSet.getSettingsList();
        if (list && list.length > 0) {
            populateSettingsList(list);
        }

        app.checkBackgroundService();
    }

    Page {
        id: settingsPage

        titleBar: TitleBar {
            title: "Accounts"
            scrollBehavior: TitleBarScrollBehavior.Sticky
            dismissAction: ActionItem {
                title: "Done"
                onTriggered: {
                    settingsNavigation.cleanup();
                    setupSheet.close();
                }
            }
            acceptAction: ActionItem {
                title: "Help"
                onTriggered: {
                    settingsNavigation.push(helpPage.createObject());
                }
            }
        }

        Container {
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            background: settingsNavigation.isDark ? Color.Black : Color.create("#f2f2f2")

            ScrollView {
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    topPadding: ui.sdu(2.5)
                    bottomPadding: ui.sdu(5.0)
                    leftPadding: ui.sdu(2.2)
                    rightPadding: ui.sdu(2.2)
                    layout: StackLayout {
                        orientation: LayoutOrientation.TopToBottom
                    }

                    // =================================================================
                    // SECTION 1: BEEPER ACCOUNT (SIGN IN OR ACCOUNT & ENCRYPTION CARD)
                    // =================================================================
                    Label {
                        text: "BEEPER ACCOUNT"
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                        leftMargin: ui.sdu(1.0)
                        bottomMargin: ui.sdu(0.8)
                    }

                    // --- Signed-out Login Card ---
                    Container {
                        id: emailLoginContainer
                        visible: !settingsNavigation.isLoggedIn
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: settingsNavigation.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.5)
                        bottomPadding: ui.sdu(2.5)
                        bottomMargin: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Label {
                            text: "Sign in with your Beeper email"
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.fontSize: FontSize.Medium
                            textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111")
                            bottomMargin: ui.sdu(1.2)
                        }

                        TextField {
                            id: emailField
                            hintText: "you@example.com"
                            inputMode: TextFieldInputMode.EmailAddress
                        }

                        Button {
                            id: sendCodeButton
                            text: "Send Login Code"
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.0)
                            onClicked: {
                                syncStatusLabel.visible = true;
                                syncStatusLabel.text = "Sending verification code...";
                                busyIndicator.running = true;
                                datSet.startEmailLogin(emailField.text);
                            }
                        }

                        Container {
                            id: codeContainer
                            visible: false
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(3.0)
                            layout: StackLayout {
                                orientation: LayoutOrientation.TopToBottom
                            }

                            Label {
                                text: "6-Digit Verification Code"
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111")
                                bottomMargin: ui.sdu(0.8)
                            }
                            TextField {
                                id: codeField
                                hintText: "123456"
                                inputMode: TextFieldInputMode.NumbersAndPunctuation
                            }
                            Button {
                                id: verifyCodeButton
                                text: "Verify & Sign In"
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: ui.sdu(2.0)
                                onClicked: {
                                    syncStatusLabel.visible = true;
                                    syncStatusLabel.text = "Verifying code...";
                                    busyIndicator.running = true;
                                    datSet.verifyEmailCode(codeField.text);
                                }
                            }
                        }
                    }

                    // --- Signed-in Account & Encryption Card ---
                    Container {
                        id: loggedInContainer
                        visible: settingsNavigation.isLoggedIn
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: settingsNavigation.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.2)
                        bottomPadding: ui.sdu(2.2)
                        bottomMargin: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        // User ID + Encryption Badge Row
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }

                            Container {
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1.0
                                }
                                verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout {
                                    orientation: LayoutOrientation.TopToBottom
                                }

                                Label {
                                    text: settingsNavigation.userIdText !== "" ? settingsNavigation.userIdText : "Signed in"
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.fontSize: FontSize.Medium
                                    textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111")
                                    bottomMargin: 0
                                    multiline: false
                                }

                                Label {
                                    visible: settingsNavigation.userEmailText !== ""
                                    text: settingsNavigation.userEmailText
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                                    topMargin: ui.sdu(0.3)
                                    multiline: false
                                }
                            }

                            // Encryption status badge
                            Container {
                                verticalAlignment: VerticalAlignment.Center
                                leftPadding: ui.sdu(1.8)
                                rightPadding: ui.sdu(1.8)
                                topPadding: ui.sdu(0.6)
                                bottomPadding: ui.sdu(0.6)
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: -1
                                }
                                background: settingsNavigation.isUnlocked
                                            ? (settingsNavigation.isDark ? Color.create("#144d37") : Color.create("#e8f5e9"))
                                            : (settingsNavigation.isDark ? Color.create("#5c3a00") : Color.create("#fff3e0"))

                                Label {
                                    text: settingsNavigation.isUnlocked ? "Unlocked" : "Locked"
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.color: settingsNavigation.isUnlocked
                                                     ? (settingsNavigation.isDark ? Color.create("#69f0ae") : Color.create("#1b5e20"))
                                                     : (settingsNavigation.isDark ? Color.create("#ffcc80") : Color.create("#e65100"))
                                }
                            }
                        }

                        // Collapsed toggle link when already unlocked
                        Container {
                            visible: settingsNavigation.isUnlocked
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(1.6)
                            topPadding: ui.sdu(1.2)
                            layout: DockLayout {}

                            Divider {
                                verticalAlignment: VerticalAlignment.Top
                            }

                            Label {
                                text: settingsNavigation.showRecoveryEditor ? "Hide Recovery Key" : "Update Recovery Key..."
                                textStyle.fontSize: FontSize.Small
                                textStyle.color: settingsNavigation.isDark ? Color.create("#64b5f6") : Color.create("#0078d4")
                                horizontalAlignment: HorizontalAlignment.Left
                                verticalAlignment: VerticalAlignment.Center
                                topMargin: ui.sdu(0.6)
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            settingsNavigation.showRecoveryEditor = !settingsNavigation.showRecoveryEditor;
                                        }
                                    }
                                ]
                            }
                        }

                        // Recovery Code Editor (masked by default)
                        Container {
                            visible: settingsNavigation.showRecoveryEditor
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.0)
                            layout: StackLayout {
                                orientation: LayoutOrientation.TopToBottom
                            }

                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill
                                bottomMargin: ui.sdu(0.8)
                                layout: StackLayout {
                                    orientation: LayoutOrientation.LeftToRight
                                }

                                Label {
                                    text: "Recovery Code"
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.color: settingsNavigation.isDark ? Color.create("#cccccc") : Color.create("#333333")
                                    verticalAlignment: VerticalAlignment.Center
                                    layoutProperties: StackLayoutProperties {
                                        spaceQuota: 1.0
                                    }
                                }

                                Label {
                                    text: settingsNavigation.showRecoveryPlain ? "Hide" : "Show"
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.color: settingsNavigation.isDark ? Color.create("#64b5f6") : Color.create("#0078d4")
                                    verticalAlignment: VerticalAlignment.Center
                                    layoutProperties: StackLayoutProperties {
                                        spaceQuota: -1
                                    }
                                    gestureHandlers: [
                                        TapHandler {
                                            onTapped: {
                                                settingsNavigation.showRecoveryPlain = !settingsNavigation.showRecoveryPlain;
                                            }
                                        }
                                    ]
                                }
                            }

                            TextField {
                                id: recoveryCodeField
                                hintText: "XXXX-XXXX-XXXX-XXXX-XXXX-XXXX"
                                inputMode: settingsNavigation.showRecoveryPlain ? TextFieldInputMode.Default : TextFieldInputMode.Password
                                onTextChanging: {
                                    datSet.saveCredentials("recoveryKey", text);
                                }
                            }

                            Button {
                                id: unlockButton
                                text: settingsNavigation.isUnlocked ? "Re-Unlock Encryption" : "Unlock Encryption"
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: ui.sdu(2.0)
                                onClicked: {
                                    syncStatusLabel.visible = true;
                                    busyIndicator.running = true;
                                    if (recoveryCodeField.text.trim().length > 0) {
                                        syncStatusLabel.text = "Unlocking encryption keys...";
                                        datSet.unlockRecoveryKey(recoveryCodeField.text);
                                    } else {
                                        syncStatusLabel.text = "Fetching accounts...";
                                        datSet.fetchAccounts();
                                    }
                                }
                            }
                        }
                    }

                    // =================================================================
                    // SECTION 2: BACKGROUND SERVICE (HEADLESS STATUS & ACTIVATE)
                    // =================================================================
                    Label {
                        text: "BACKGROUND SERVICE"
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                        leftMargin: ui.sdu(1.0)
                        bottomMargin: ui.sdu(0.8)
                    }

                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: settingsNavigation.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.0)
                        bottomPadding: ui.sdu(2.0)
                        bottomMargin: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.LeftToRight
                        }

                        // Status dot
                        Container {
                            preferredWidth: ui.sdu(2.2)
                            minWidth: ui.sdu(2.2)
                            maxWidth: ui.sdu(2.2)
                            preferredHeight: ui.sdu(2.2)
                            minHeight: ui.sdu(2.2)
                            maxHeight: ui.sdu(2.2)
                            rightMargin: ui.sdu(1.8)
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: -1
                            }
                            background: settingsNavigation.serviceRunning ? Color.create("#25D366") : Color.create("#e53935")
                        }

                        // Service title & status detail
                        Container {
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                            verticalAlignment: VerticalAlignment.Center
                            rightMargin: ui.sdu(1.5)
                            layout: StackLayout {
                                orientation: LayoutOrientation.TopToBottom
                            }

                            Label {
                                text: "Headless Sync Service"
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.fontSize: FontSize.Medium
                                textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111")
                                bottomMargin: 0
                            }

                            Label {
                                text: settingsNavigation.serviceStatusDetail
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: settingsNavigation.serviceRunning
                                                 ? (settingsNavigation.isDark ? Color.create("#81c784") : Color.create("#2e7d32"))
                                                 : (settingsNavigation.isDark ? Color.create("#ef9a9a") : Color.create("#c62828"))
                                multiline: true
                                topMargin: ui.sdu(0.3)
                            }
                        }

                        // Compact Activate / Refresh button
                        Container {
                            verticalAlignment: VerticalAlignment.Center
                            leftPadding: ui.sdu(2.0)
                            rightPadding: ui.sdu(2.0)
                            topPadding: ui.sdu(1.1)
                            bottomPadding: ui.sdu(1.1)
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: -1
                            }
                            background: settingsNavigation.serviceRunning
                                        ? (settingsNavigation.isDark ? Color.create("#2c2c2c") : Color.create("#e8e8e8"))
                                        : Color.create("#25D366")
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: {
                                        if (settingsNavigation.serviceRunning) {
                                            settingsNavigation.serviceStatusDetail = "Checking...";
                                            app.checkBackgroundService();
                                        } else {
                                            settingsNavigation.serviceStatusDetail = "Starting service...";
                                            app.startBackgroundService();
                                        }
                                    }
                                }
                            ]

                            Label {
                                text: settingsNavigation.serviceRunning ? "Check" : "Activate"
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: settingsNavigation.serviceRunning
                                                 ? (settingsNavigation.isDark ? Color.White : Color.create("#222222"))
                                                 : Color.White
                            }
                        }
                    }

                    // =================================================================
                    // SECTION 3: CONNECTED NETWORKS
                    // =================================================================
                    Container {
                        visible: settingsNavigation.isLoggedIn
                        horizontalAlignment: HorizontalAlignment.Fill
                        leftPadding: ui.sdu(1.0)
                        rightPadding: ui.sdu(1.0)
                        bottomMargin: ui.sdu(0.8)
                        layout: StackLayout {
                            orientation: LayoutOrientation.LeftToRight
                        }

                        Label {
                            text: "CONNECTED NETWORKS"
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                        }

                        Label {
                            text: "Refresh"
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.color: settingsNavigation.isDark ? Color.create("#64b5f6") : Color.create("#0078d4")
                            verticalAlignment: VerticalAlignment.Center
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: -1
                            }
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: {
                                        syncStatusLabel.visible = true;
                                        syncStatusLabel.text = "Refreshing networks...";
                                        busyIndicator.running = true;
                                        datSet.fetchAccounts();
                                    }
                                }
                            ]
                        }
                    }

                    Container {
                        visible: settingsNavigation.isLoggedIn
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: settingsNavigation.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(0.8)
                        bottomPadding: ui.sdu(0.8)
                        bottomMargin: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Label {
                            visible: !settingsNavigation.hasAccounts
                            text: "No networks loaded yet. Tap Refresh above."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                            topMargin: ui.sdu(1.5)
                            bottomMargin: ui.sdu(1.5)
                            multiline: true
                        }

                        // ROW 0
                        Container {
                            id: row0; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico0; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab0; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog0; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[0], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 1
                        Container {
                            id: row1; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico1; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab1; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog1; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[1], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 2
                        Container {
                            id: row2; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico2; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab2; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog2; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[2], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 3
                        Container {
                            id: row3; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico3; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab3; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog3; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[3], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 4
                        Container {
                            id: row4; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico4; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab4; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog4; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[4], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 5
                        Container {
                            id: row5; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico5; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab5; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog5; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[5], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 6
                        Container {
                            id: row6; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico6; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab6; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog6; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[6], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 7
                        Container {
                            id: row7; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico7; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab7; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog7; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[7], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 8
                        Container {
                            id: row8; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico8; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab8; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog8; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[8], checked); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }

                        // ROW 9
                        Container {
                            id: row9; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.5)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico9; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: settingsNavigation.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab9; verticalAlignment: VerticalAlignment.Center; textStyle.color: settingsNavigation.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog9; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[9], checked); } }
                            }
                        }
                    }

                    // =================================================================
                    // SECTION 4: SYNCHRONIZATION (ALWAYS ACCESSIBLE WHEN LOGGED IN)
                    // =================================================================
                    Label {
                        visible: settingsNavigation.isLoggedIn && settingsNavigation.hasAccounts
                        text: "SYNCHRONIZATION"
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W500
                        textStyle.color: settingsNavigation.isDark ? Color.create("#999999") : Color.create("#666666")
                        leftMargin: ui.sdu(1.0)
                        bottomMargin: ui.sdu(0.8)
                    }

                    Container {
                        visible: settingsNavigation.isLoggedIn && settingsNavigation.hasAccounts
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: settingsNavigation.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.2)
                        bottomPadding: ui.sdu(2.2)
                        bottomMargin: ui.sdu(2.0)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Button {
                            id: manualSyncButton
                            text: settingsNavigation.isSyncing ? "Syncing..." : "Sync Messages Now"
                            enabled: !settingsNavigation.isSyncing
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: {
                                settingsNavigation.isSyncing = true;
                                syncStatusLabel.visible = true;
                                syncStatusLabel.text = "Starting synchronization...";
                                syncProgressIndicator.visible = true;
                                syncProgressIndicator.value = 0;
                                datSet.initializeDatabaseSync();
                                screenManager.setKeepAwake(true);
                            }
                        }

                        ProgressIndicator {
                            id: syncProgressIndicator
                            visible: false
                            fromValue: 0
                            toValue: 100.0
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.0)
                        }
                    }

                    // Activity & Status feedback (zero height when idle)
                    ActivityIndicator {
                        id: busyIndicator
                        visible: running
                        running: false
                        minHeight: ui.sdu(6.0)
                        horizontalAlignment: HorizontalAlignment.Center
                        topMargin: ui.sdu(1.0)
                    }

                    Label {
                        id: syncStatusLabel
                        visible: false
                        text: ""
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: settingsNavigation.isDark ? Color.create("#aaaaaa") : Color.create("#555555")
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.textAlign: TextAlign.Center
                        multiline: true
                        topMargin: ui.sdu(1.0)
                        bottomMargin: ui.sdu(1.5)
                    }

                    // =================================================================
                    // SECTION 5: DANGER ZONE — SIGN OUT (BOTTOM, WITH CONFIRMATION)
                    // =================================================================
                    Container {
                        visible: settingsNavigation.isLoggedIn
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.sdu(3.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Button {
                            id: logoutButton
                            text: "Sign Out"
                            color: Color.create("#c62828")
                            horizontalAlignment: HorizontalAlignment.Fill
                            onClicked: {
                                signOutConfirmDialog.show();
                            }
                        }
                    }
                }
            }
        }
    }

    attachedObjects: [
        ComponentDefinition {
            id: helpPage
            source: "help.qml"
        },
        SystemDialog {
            id: signOutConfirmDialog
            title: "Sign Out"
            body: "Are you sure you want to sign out of Beeper?"
            confirmButton.label: "Sign Out"
            cancelButton.label: "Cancel"
            onFinished: {
                if (result == SystemUiResult.ConfirmButtonSelection) {
                    datSet.logoutBeeper();
                }
            }
        }
    ]
}
