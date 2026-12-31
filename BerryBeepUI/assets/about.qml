import bb.cascades 1.4
import bb.system 1.2
import bb 1.0

Page {
    id: aboutP
    actionBarVisibility: ChromeVisibility.Visible
    titleBar: TitleBar {
        title: "About"
        scrollBehavior: TitleBarScrollBehavior.Sticky
    }

    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill

        ScrollView {
            horizontalAlignment: HorizontalAlignment.Center
            Container {
                topPadding: ui.sdu(4.0)
                bottomPadding: ui.sdu(4.0)
                leftPadding: ui.sdu(3.0)
                rightPadding: ui.sdu(3.0)
                horizontalAlignment: HorizontalAlignment.Fill

                Container {
                    horizontalAlignment: HorizontalAlignment.Fill

                    ImageView {
                        imageSource: "asset:///images/icon.png"
                        horizontalAlignment: HorizontalAlignment.Center
                        preferredHeight: ui.sdu(15.0)
                        preferredWidth: ui.sdu(15.0)
                    }
                    Label {
                        text: "BerryBeep v" + appInfo.version
                        horizontalAlignment: HorizontalAlignment.Center
                    }

                    Label {
                        id: latestLabel
                        text: "Checking for updates..."
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.color: undefined
                        multiline: true
                        textStyle.fontWeight: FontWeight.W500
                    }
                    Label {
                        id: whatIsNew
                        visible: false
                        text: ""
                        horizontalAlignment: HorizontalAlignment.Center
                        textStyle.color: undefined
                        multiline: true
                        textFormat: TextFormat.Html
                    }

                    ActivityIndicator {
                        id: versionAct
                        running: true
                        visible: running
                        minHeight: ui.du(8.0)
                        horizontalAlignment: HorizontalAlignment.Center
                        topMargin: ui.sdu(3.0)
                    }
                    ImageView {
                        id: updateImg
                        visible: false
                        imageSource: "asset:///images/ic_done.png"
                        horizontalAlignment: HorizontalAlignment.Center
                        filterColor: Color.DarkGreen
                        topMargin: ui.sdu(3.0)
                    }

                    // Self-Update Button
                    Button {
                        id: updateButton
                        visible: app.updateAvailable && !app.selfUpdating
                        text: "Update to " + app.latestVersion
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.sdu(3.0)
                        onClicked: {
                            confirmUpdateDialog.body = "BerryBeep " + app.latestVersion + " will be downloaded and installed.\n\nThe app will close automatically during installation. Please reopen BerryBeep manually once installation finishes.";
                            confirmUpdateDialog.show();
                        }
                    }

                    // Live Download & Install Progress
                    Container {
                        visible: app.selfUpdating
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.sdu(3.0)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        ProgressIndicator {
                            fromValue: 0
                            toValue: 100
                            value: app.selfUpdateProgress
                            horizontalAlignment: HorizontalAlignment.Fill
                        }

                        Label {
                            text: app.selfUpdateStatus
                            multiline: true
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.textAlign: TextAlign.Center
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.DarkGray
                            topMargin: ui.sdu(1.5)
                        }
                    }

                    Divider {
                        topMargin: ui.sdu(3.0)
                    }
                    Label {
                        text: "Project Page"
                        textStyle.fontWeight: FontWeight.W500
                        bottomMargin: 0
                    }

                    Label {
                        text: "<a href='https://github.com/adem-zengin/BerryBeep'>https://github.com/adem-zengin/BerryBeep</a>"
                        textFormat: TextFormat.Html
                        multiline: true
                        topMargin: 0
                    }
                }
            }
        }
    }

    actions: [
        InvokeActionItem {
            ActionBar.placement: ActionBarPlacement.Signature
            title: qsTr("Report Bugs") + Retranslate.onLanguageChanged
            query {
                invokeTargetId: "sys.pim.uib.email.hybridcomposer"
                invokeActionId: "bb.action.SENDEMAIL"
                uri: "mailto:zead29@gmail.com?"
            }
        }
    ]

    attachedObjects: [
        ApplicationInfo {
            id: appInfo
        },
        SystemDialog {
            id: confirmUpdateDialog
            title: "Install Update"
            body: ""
            confirmButton.label: "Update"
            cancelButton.label: "Cancel"
            onFinished: {
                if (result == SystemUiResult.ConfirmButtonSelection) {
                    app.startSelfUpdate();
                }
            }
        },
        SystemToast {
            id: updateToast
            body: ""
        }
    ]

    function checkUpdate(updateRequired, latestVersion, releaseNotes) {
        console.log("latestVersion:" + latestVersion);
        versionAct.running = false;
        if (updateRequired) {
            updateImg.visible = false;
            latestLabel.text = "A newer version (" + latestVersion + ") is available.";
            latestLabel.textStyle.color = Color.Red;
            whatIsNew.visible = (releaseNotes && releaseNotes !== "");
            whatIsNew.text = releaseNotes;
        } else {
            updateImg.visible = true;
            whatIsNew.visible = false;
            latestLabel.text = "You have the latest version.";
            latestLabel.textStyle.color = undefined;
        }
    }

    function updateFailed(errorMessage) {
        versionAct.running = false;
        updateImg.visible = false;
        latestLabel.text = "Checking for update: " + errorMessage;
        latestLabel.textStyle.color = Color.Red;
    }

    function onSelfUpdateFinished(success, message) {
        if (!success) {
            updateToast.body = message;
            updateToast.show();
        }
    }

    function cleanup() {
        app.updateCheckCompleted.disconnect(aboutP.checkUpdate);
        app.updateCheckFailed.disconnect(aboutP.updateFailed);
        app.selfUpdateFinished.disconnect(aboutP.onSelfUpdateFinished);
    }

    onCreationCompleted: {
        app.updateCheckCompleted.connect(aboutP.checkUpdate);
        app.updateCheckFailed.connect(aboutP.updateFailed);
        app.selfUpdateFinished.connect(aboutP.onSelfUpdateFinished);
        if (app.selfUpdating || app.updateAvailable) {
            checkUpdate(app.updateAvailable, app.latestVersion, app.latestReleaseNotes);
        } else {
            app.checkForUpdates();
        }
    }
}
