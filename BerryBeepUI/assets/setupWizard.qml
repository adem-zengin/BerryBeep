import bb.cascades 1.4
import bb.system 1.2

NavigationPane {
    id: wizardNav
    property variant datSet: dat
    property variant accs: []
    property bool isDark: app.darkMode
    // 1: Email & Code, 2: Recovery Code, 3: Choose Networks, 4: Sync & Ready
    property int currentStep: 1
    property bool codeSent: false
    property bool isBusy: false
    property bool showRecoveryPlain: false
    property bool hasAccounts: false
    property int selectedCount: 0
    property bool isSyncing: false
    property bool syncDone: false
    property bool serviceRunning: false
    property string serviceStatusDetail: "Checking..."
    property string statusText: ""
    property bool statusIsError: false
    property string liveEmail: ""
    property string liveCode: ""
    property string liveRecovery: ""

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

    function recalcSelectedCount() {
        var togs = [tog0, tog1, tog2, tog3, tog4, tog5, tog6, tog7, tog8, tog9];
        var cnt = 0;
        for (var i = 0; i < accs.length && i < 10; i++) {
            if (togs[i] && togs[i].checked) cnt++;
        }
        selectedCount = cnt;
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
            selectedCount = 0;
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
        recalcSelectedCount();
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

    function setStatus(msg, isErr) {
        statusText = msg;
        statusIsError = !!isErr;
    }

    function onBackgroundServiceStatusHandler(running, detail) {
        serviceRunning = running;
        serviceStatusDetail = detail;
    }

    function onEmailCodeSentHandler(email) {
        isBusy = false;
        codeSent = true;
        setStatus("6-digit verification code sent to " + email + ".", false);
    }

    function onBeeperLoginSucceededHandler(userId, deviceId) {
        isBusy = false;
        codeSent = false;
        if (datSet.isCryptoUnlocked()) {
            currentStep = 3;
            isBusy = true;
            setStatus("Loading your connected networks...", false);
            datSet.fetchAccounts();
        } else {
            currentStep = 2;
            setStatus("Signed in as " + userId + ". Now enter your Recovery Code.", false);
        }
    }

    function onBeeperLoginFailedHandler(errMsg) {
        isBusy = false;
        setStatus(errMsg, true);
    }

    function onBeeperLoggedOutHandler() {
        isBusy = false;
        codeSent = false;
        codeField.text = "";
        liveCode = "";
        populateSettingsList([]);
        currentStep = 1;
        setStatus("Signed out. Enter your Beeper email to start again.", false);
    }

    function onCryptoBackupRestoredHandler(sessionCount) {
        isBusy = true;
        currentStep = 3;
        setStatus("Encryption unlocked (" + sessionCount + " keys). Loading networks...", false);
        datSet.fetchAccounts();
    }

    function onCryptoBackupFailedHandler(errMsg) {
        isBusy = false;
        setStatus("Recovery error: " + errMsg, true);
    }

    function onSettingsReadyHandler(list) {
        isBusy = false;
        populateSettingsList(list);
        if (list && list.length > 0) {
            setStatus(list.length + " network(s) found. Choose the ones you want and tap Next.", false);
        } else {
            setStatus("No connected networks found. Make sure networks are linked in the official Beeper app, then tap Refresh.", true);
        }
    }

    function onSyncProgressHandler(message, progress) {
        isSyncing = true;
        isBusy = false;
        if (progress > syncProgressIndicator.value) {
            syncProgressIndicator.value = progress;
        }
        setStatus(message, false);
    }

    function onSyncCompleteHandler() {
        isSyncing = false;
        isBusy = false;
        syncDone = true;
        syncProgressIndicator.value = 100;
        datSet.setInitRun(true);
        screenManager.setKeepAwake(false);
        setStatus("Initial sync completed! You are ready to use Berry Beep.", false);
        if (!serviceRunning) {
            app.startBackgroundService();
        }
    }

    function onConnectionStatusHandler(response) {
        if (currentStep === 4) {
            var low = (response || "").toLowerCase();
            if (low.indexOf("error") !== -1 || low.indexOf("failed") !== -1) {
                isSyncing = false;
                isBusy = false;
                setStatus(response, true);
            } else {
                setStatus(response, false);
            }
        }
    }

    function startFinalSync() {
        currentStep = 4;
        isSyncing = true;
        syncDone = false;
        syncProgressIndicator.value = 0;
        setStatus("Starting initial synchronization...", false);
        screenManager.setKeepAwake(true);
        datSet.initializeDatabaseSync();
        app.checkBackgroundService();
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
            liveEmail = savedEmail;
        }

        var savedRecovery = datSet.getCredentials("recoveryKey");
        if (savedRecovery) {
            recoveryCodeField.text = savedRecovery;
            liveRecovery = savedRecovery;
        }

        // Resume at the exact step where the user left off if app was closed mid-setup
        if (!datSet.isBeeperLoggedIn()) {
            currentStep = 1;
            setStatus("", false);
        } else if (!datSet.isCryptoUnlocked()) {
            currentStep = 2;
            setStatus("Welcome back! Enter your Recovery Code to unlock encrypted chats.", false);
        } else {
            currentStep = 3;
            var cached = datSet.getSettingsList();
            if (cached && cached.length > 0) {
                populateSettingsList(cached);
                setStatus("Choose your networks and tap Next to sync.", false);
            } else {
                isBusy = true;
                setStatus("Loading your connected networks...", false);
                datSet.fetchAccounts();
            }
        }

        app.checkBackgroundService();
    }

    Page {
        id: wizardPage

        titleBar: TitleBar {
            title: "Berry Beep Setup"
            scrollBehavior: TitleBarScrollBehavior.Sticky
            acceptAction: ActionItem {
                title: "Help"
                onTriggered: {
                    wizardNav.push(helpPage.createObject());
                }
            }
        }

        Container {
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            background: wizardNav.isDark ? Color.Black : Color.create("#f2f2f2")
            layout: StackLayout {
                orientation: LayoutOrientation.TopToBottom
            }

            // =================================================================
            // STEP INDICATOR BAR (FIXED AT TOP)
            // =================================================================
            Container {
                horizontalAlignment: HorizontalAlignment.Fill
                background: wizardNav.isDark ? Color.create("#181818") : Color.White
                leftPadding: ui.sdu(2.5)
                rightPadding: ui.sdu(2.5)
                topPadding: ui.sdu(1.6)
                bottomPadding: ui.sdu(1.6)
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    bottomMargin: ui.sdu(1.0)
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }

                    Label {
                        text: "Step " + wizardNav.currentStep + " of 4"
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.color: Color.create("#25D366")
                        layoutProperties: StackLayoutProperties { spaceQuota: -1 }
                    }

                    Label {
                        text: wizardNav.currentStep === 1 ? "Sign In"
                            : wizardNav.currentStep === 2 ? "Encryption"
                            : wizardNav.currentStep === 3 ? "Networks"
                            : (wizardNav.syncDone ? "Complete" : "Syncing")
                        horizontalAlignment: HorizontalAlignment.Right
                        textStyle.textAlign: TextAlign.Right
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#666666")
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                }

                // 4-segment step bar
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    Container {
                        preferredHeight: ui.sdu(0.6)
                        rightMargin: ui.sdu(0.8)
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                        background: wizardNav.currentStep >= 1 ? Color.create("#25D366") : (wizardNav.isDark ? Color.create("#333333") : Color.create("#dddddd"))
                    }
                    Container {
                        preferredHeight: ui.sdu(0.6)
                        rightMargin: ui.sdu(0.8)
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                        background: wizardNav.currentStep >= 2 ? Color.create("#25D366") : (wizardNav.isDark ? Color.create("#333333") : Color.create("#dddddd"))
                    }
                    Container {
                        preferredHeight: ui.sdu(0.6)
                        rightMargin: ui.sdu(0.8)
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                        background: wizardNav.currentStep >= 3 ? Color.create("#25D366") : (wizardNav.isDark ? Color.create("#333333") : Color.create("#dddddd"))
                    }
                    Container {
                        preferredHeight: ui.sdu(0.6)
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                        background: wizardNav.currentStep >= 4 ? Color.create("#25D366") : (wizardNav.isDark ? Color.create("#333333") : Color.create("#dddddd"))
                    }
                }
            }

            Divider {
                topMargin: 0
                bottomMargin: 0
            }

            // =================================================================
            // SCROLLABLE STEP CONTENT
            // =================================================================
            ScrollView {
                horizontalAlignment: HorizontalAlignment.Fill
                layoutProperties: StackLayoutProperties {
                    spaceQuota: 1.0
                }

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    topPadding: ui.sdu(2.5)
                    bottomPadding: ui.sdu(4.0)
                    leftPadding: ui.sdu(2.2)
                    rightPadding: ui.sdu(2.2)
                    layout: StackLayout {
                        orientation: LayoutOrientation.TopToBottom
                    }

                    // ---------------------------------------------------------
                    // STEP 1: BEEPER EMAIL SIGN IN
                    // ---------------------------------------------------------
                    Container {
                        visible: wizardNav.currentStep === 1
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: wizardNav.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.5)
                        bottomPadding: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Label {
                            text: "Sign in to Beeper"
                            textStyle.fontSize: FontSize.Large
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111")
                            bottomMargin: ui.sdu(0.8)
                        }

                        Label {
                            text: "Enter the email address associated with your Beeper account. We'll send you a 6-digit login code."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#555555")
                            multiline: true
                            bottomMargin: ui.sdu(2.2)
                        }

                        Label {
                            text: "Beeper Email"
                            textStyle.fontSize: FontSize.Small
                            textStyle.fontWeight: FontWeight.W500
                            textStyle.color: wizardNav.isDark ? Color.create("#cccccc") : Color.create("#333333")
                            bottomMargin: ui.sdu(0.6)
                        }

                        TextField {
                            id: emailField
                            hintText: "you@example.com"
                            inputMode: TextFieldInputMode.EmailAddress
                            enabled: !wizardNav.isBusy
                            onTextChanging: {
                                wizardNav.liveEmail = text;
                            }
                        }

                        Button {
                            text: wizardNav.codeSent ? "Resend Login Code" : "Send Login Code"
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.0)
                            enabled: !wizardNav.isBusy && wizardNav.liveEmail.trim().length > 3
                            onClicked: {
                                wizardNav.isBusy = true;
                                wizardNav.setStatus("Sending verification code...", false);
                                datSet.startEmailLogin(wizardNav.liveEmail !== "" ? wizardNav.liveEmail : emailField.text);
                            }
                        }

                        Container {
                            visible: wizardNav.codeSent
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(3.0)
                            layout: StackLayout {
                                orientation: LayoutOrientation.TopToBottom
                            }

                            Divider {
                                bottomMargin: ui.sdu(2.0)
                            }

                            Label {
                                text: "6-Digit Verification Code"
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111")
                                bottomMargin: ui.sdu(0.6)
                            }

                            TextField {
                                id: codeField
                                hintText: "123456"
                                inputMode: TextFieldInputMode.NumbersAndPunctuation
                                enabled: !wizardNav.isBusy
                                onTextChanging: {
                                    wizardNav.liveCode = text;
                                }
                            }

                            Button {
                                text: "Verify & Next"
                                color: Color.create("#25D366")
                                horizontalAlignment: HorizontalAlignment.Fill
                                topMargin: ui.sdu(2.0)
                                enabled: !wizardNav.isBusy && wizardNav.liveCode.trim().length >= 4
                                onClicked: {
                                    wizardNav.isBusy = true;
                                    wizardNav.setStatus("Verifying code...", false);
                                    datSet.verifyEmailCode(wizardNav.liveCode !== "" ? wizardNav.liveCode : codeField.text);
                                }
                            }
                        }
                    }

                    // ---------------------------------------------------------
                    // STEP 2: RECOVERY CODE (ENCRYPTION UNLOCK)
                    // ---------------------------------------------------------
                    Container {
                        visible: wizardNav.currentStep === 2
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: wizardNav.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.5)
                        bottomPadding: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Label {
                            text: "Unlock Encrypted Chats"
                            textStyle.fontSize: FontSize.Large
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111")
                            bottomMargin: ui.sdu(0.8)
                        }

                        Label {
                            text: "Your messages are end-to-end encrypted. Open Beeper on your PC or phone, go to Settings > Security > Recovery Code, and enter it below."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#555555")
                            multiline: true
                            bottomMargin: ui.sdu(2.2)
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: ui.sdu(0.6)
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }

                            Label {
                                text: "Recovery Code"
                                textStyle.fontSize: FontSize.Small
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: wizardNav.isDark ? Color.create("#cccccc") : Color.create("#333333")
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                            }

                            Label {
                                text: wizardNav.showRecoveryPlain ? "Hide" : "Show"
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: wizardNav.isDark ? Color.create("#64b5f6") : Color.create("#0078d4")
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: -1 }
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            wizardNav.showRecoveryPlain = !wizardNav.showRecoveryPlain;
                                        }
                                    }
                                ]
                            }
                        }

                        TextField {
                            id: recoveryCodeField
                            hintText: "XXXX-XXXX-XXXX-XXXX-XXXX-XXXX"
                            inputMode: wizardNav.showRecoveryPlain ? TextFieldInputMode.Default : TextFieldInputMode.Password
                            enabled: !wizardNav.isBusy
                            onTextChanging: {
                                wizardNav.liveRecovery = text;
                                datSet.saveCredentials("recoveryKey", text);
                            }
                        }

                        Button {
                            text: "Unlock & Next"
                            color: Color.create("#25D366")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.2)
                            enabled: !wizardNav.isBusy && wizardNav.liveRecovery.trim().length > 0
                            onClicked: {
                                wizardNav.isBusy = true;
                                wizardNav.setStatus("Unlocking encryption keys...", false);
                                datSet.unlockRecoveryKey(wizardNav.liveRecovery !== "" ? wizardNav.liveRecovery : recoveryCodeField.text);
                            }
                        }

                        Label {
                            text: "Use a different account"
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: wizardNav.isDark ? Color.create("#ef9a9a") : Color.create("#c62828")
                            topMargin: ui.sdu(2.5)
                            gestureHandlers: [
                                TapHandler {
                                    onTapped: {
                                        if (!wizardNav.isBusy) {
                                            datSet.logoutBeeper();
                                        }
                                    }
                                }
                            ]
                        }
                    }

                    // ---------------------------------------------------------
                    // STEP 3: CHOOSE CONNECTED NETWORKS
                    // ---------------------------------------------------------
                    Container {
                        visible: wizardNav.currentStep === 3
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: wizardNav.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.5)
                        bottomPadding: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: ui.sdu(0.6)
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }

                            Label {
                                text: "Choose Networks"
                                textStyle.fontSize: FontSize.Large
                                textStyle.fontWeight: FontWeight.W600
                                textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111")
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                            }

                            Label {
                                text: "Refresh"
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.fontWeight: FontWeight.W500
                                textStyle.color: wizardNav.isDark ? Color.create("#64b5f6") : Color.create("#0078d4")
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: -1 }
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            wizardNav.isBusy = true;
                                            wizardNav.setStatus("Refreshing networks...", false);
                                            datSet.fetchAccounts();
                                        }
                                    }
                                ]
                            }
                        }

                        Label {
                            text: "Enable the networks you want as tabs in Berry Beep. You can change this anytime from the Accounts menu."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#555555")
                            multiline: true
                            bottomMargin: ui.sdu(1.8)
                        }

                        Label {
                            visible: !wizardNav.hasAccounts && !wizardNav.isBusy
                            text: "No networks loaded yet. Link networks in Beeper first, then tap Refresh."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: wizardNav.isDark ? Color.create("#999999") : Color.create("#666666")
                            topMargin: ui.sdu(1.5)
                            bottomMargin: ui.sdu(1.5)
                            multiline: true
                        }

                        // Network rows 0..9
                        Container {
                            id: row0; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico0; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab0; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog0; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[0], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row1; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico1; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab1; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog1; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[1], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row2; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico2; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab2; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog2; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[2], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row3; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico3; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab3; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog3; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[3], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row4; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico4; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab4; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog4; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[4], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row5; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico5; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab5; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog5; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[5], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row6; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico6; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab6; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog6; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[6], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row7; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico7; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab7; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog7; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[7], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row8; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico8; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab8; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog8; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[8], checked); wizardNav.recalcSelectedCount(); } }
                            }
                            Divider { verticalAlignment: VerticalAlignment.Bottom }
                        }
                        Container {
                            id: row9; visible: false; horizontalAlignment: HorizontalAlignment.Fill; minHeight: ui.sdu(10.0)
                            layout: DockLayout {}
                            Container {
                                horizontalAlignment: HorizontalAlignment.Fill; verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                ImageView { id: ico9; preferredWidth: ui.sdu(4.5); minWidth: ui.sdu(4.5); maxWidth: ui.sdu(4.5); preferredHeight: ui.sdu(4.5); minHeight: ui.sdu(4.5); maxHeight: ui.sdu(4.5); rightMargin: ui.sdu(2.0); verticalAlignment: VerticalAlignment.Center; scalingMethod: ScalingMethod.AspectFit; filterColor: wizardNav.isDark ? Color.White : Color.create("#333333") }
                                Label { id: lab9; verticalAlignment: VerticalAlignment.Center; textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111"); layoutProperties: StackLayoutProperties { spaceQuota: 1.0 } }
                                ToggleButton { id: tog9; verticalAlignment: VerticalAlignment.Center; onCheckedChanged: { datSet.updateSetting(accs[9], checked); wizardNav.recalcSelectedCount(); } }
                            }
                        }

                        Button {
                            text: wizardNav.selectedCount > 0 ? "Next: Sync Chats" : "Select at least 1 network"
                            color: Color.create("#25D366")
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.sdu(2.5)
                            enabled: !wizardNav.isBusy && wizardNav.hasAccounts && wizardNav.selectedCount > 0
                            onClicked: {
                                wizardNav.startFinalSync();
                            }
                        }
                    }

                    // ---------------------------------------------------------
                    // STEP 4: INITIAL SYNC & BACKGROUND SERVICE
                    // ---------------------------------------------------------
                    Container {
                        visible: wizardNav.currentStep === 4
                        horizontalAlignment: HorizontalAlignment.Fill
                        background: wizardNav.isDark ? Color.create("#181818") : Color.White
                        leftPadding: ui.sdu(2.5)
                        rightPadding: ui.sdu(2.5)
                        topPadding: ui.sdu(2.5)
                        bottomPadding: ui.sdu(2.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Label {
                            text: wizardNav.syncDone ? "You're All Set!" : "Syncing Your Chats"
                            textStyle.fontSize: FontSize.Large
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.color: wizardNav.syncDone ? Color.create("#25D366") : (wizardNav.isDark ? Color.White : Color.create("#111111"))
                            bottomMargin: ui.sdu(0.8)
                        }

                        Label {
                            text: wizardNav.syncDone
                                  ? "Your encrypted chats and networks are ready. Tap Finish to open Berry Beep."
                                  : "Please keep the screen on while Berry Beep downloads and decrypts your recent chats."
                            textStyle.fontSize: FontSize.Small
                            textStyle.color: wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#555555")
                            multiline: true
                            bottomMargin: ui.sdu(2.2)
                        }

                        ProgressIndicator {
                            id: syncProgressIndicator
                            fromValue: 0
                            toValue: 100.0
                            value: 0
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: ui.sdu(2.5)
                        }

                        // Compact Background Service status row
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            topPadding: ui.sdu(1.5)
                            bottomPadding: ui.sdu(1.5)
                            leftPadding: ui.sdu(1.5)
                            rightPadding: ui.sdu(1.5)
                            bottomMargin: ui.sdu(2.5)
                            background: wizardNav.isDark ? Color.create("#222222") : Color.create("#f5f5f5")
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }

                            Container {
                                preferredWidth: ui.sdu(2.0); minWidth: ui.sdu(2.0); maxWidth: ui.sdu(2.0)
                                preferredHeight: ui.sdu(2.0); minHeight: ui.sdu(2.0); maxHeight: ui.sdu(2.0)
                                rightMargin: ui.sdu(1.5)
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties { spaceQuota: -1 }
                                background: wizardNav.serviceRunning ? Color.create("#25D366") : Color.create("#e53935")
                            }

                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                                verticalAlignment: VerticalAlignment.Center
                                layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                                Label {
                                    text: "Background Service"
                                    textStyle.fontSize: FontSize.Small
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.color: wizardNav.isDark ? Color.White : Color.create("#111111")
                                    bottomMargin: 0
                                }
                                Label {
                                    text: wizardNav.serviceStatusDetail
                                    textStyle.fontSize: FontSize.XXSmall
                                    textStyle.color: wizardNav.serviceRunning
                                                     ? (wizardNav.isDark ? Color.create("#81c784") : Color.create("#2e7d32"))
                                                     : (wizardNav.isDark ? Color.create("#ef9a9a") : Color.create("#c62828"))
                                    multiline: true
                                    topMargin: ui.sdu(0.2)
                                }
                            }

                            Container {
                                visible: !wizardNav.serviceRunning
                                verticalAlignment: VerticalAlignment.Center
                                leftPadding: ui.sdu(1.6)
                                rightPadding: ui.sdu(1.6)
                                topPadding: ui.sdu(0.8)
                                bottomPadding: ui.sdu(0.8)
                                layoutProperties: StackLayoutProperties { spaceQuota: -1 }
                                background: Color.create("#25D366")
                                gestureHandlers: [
                                    TapHandler {
                                        onTapped: {
                                            wizardNav.serviceStatusDetail = "Starting service...";
                                            app.startBackgroundService();
                                        }
                                    }
                                ]
                                Label {
                                    text: "Activate"
                                    textStyle.fontSize: FontSize.XSmall
                                    textStyle.fontWeight: FontWeight.W600
                                    textStyle.color: Color.White
                                }
                            }
                        }

                        Button {
                            visible: wizardNav.statusIsError && !wizardNav.isSyncing && !wizardNav.syncDone
                            text: "Retry Sync"
                            horizontalAlignment: HorizontalAlignment.Fill
                            bottomMargin: ui.sdu(1.5)
                            onClicked: {
                                wizardNav.startFinalSync();
                            }
                        }

                        Button {
                            text: wizardNav.syncDone ? "Finish & Open Berry Beep" : "Syncing..."
                            color: Color.create("#25D366")
                            horizontalAlignment: HorizontalAlignment.Fill
                            enabled: wizardNav.syncDone
                            onClicked: {
                                wizardNav.cleanup();
                                setupSheet.close();
                            }
                        }
                    }

                    // ---------------------------------------------------------
                    // SHARED BUSY INDICATOR & STATUS FEEDBACK
                    // ---------------------------------------------------------
                    ActivityIndicator {
                        visible: wizardNav.isBusy
                        running: wizardNav.isBusy
                        minHeight: ui.sdu(6.0)
                        horizontalAlignment: HorizontalAlignment.Center
                        topMargin: ui.sdu(2.0)
                    }

                    Label {
                        visible: wizardNav.statusText !== ""
                        text: wizardNav.statusText
                        textStyle.fontSize: FontSize.Small
                        textStyle.color: wizardNav.statusIsError
                                         ? (wizardNav.isDark ? Color.create("#ef9a9a") : Color.create("#c62828"))
                                         : (wizardNav.isDark ? Color.create("#aaaaaa") : Color.create("#555555"))
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.textAlign: TextAlign.Center
                        multiline: true
                        topMargin: ui.sdu(1.5)
                    }
                }
            }
        }
    }

    attachedObjects: [
        ComponentDefinition {
            id: helpPage
            source: "help.qml"
        }
    ]
}
