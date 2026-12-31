import bb.cascades 1.4
import bb.system 1.2

Page {
    id: settingsPage
    property TabbedPane mainRef
    
    titleBar: TitleBar {
        title: "Settings"
        scrollBehavior: TitleBarScrollBehavior.Sticky
    }
    
    ScrollView {
        content: Container {
            layout: StackLayout {
                orientation: LayoutOrientation.TopToBottom
            }
            leftPadding: ui.du(3.0)
            rightPadding: ui.du(3.0)
            topPadding: ui.du(3.0)
            bottomPadding: ui.du(3.0)
            
            
            
            // --- 2. DARK MODE SETTING ---
            Container {
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                horizontalAlignment: HorizontalAlignment.Fill
                
                Container {
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }
                    verticalAlignment: VerticalAlignment.Center
                    
                    Label {
                        text: "Dark Mode"
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.fontSize: FontSize.Medium
                    }
                    Label {
                        text: "Enables dark theme across the application."
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.DarkGray
                        multiline: true
                    }
                }
                
                ToggleButton {
                    id: darkModeToggle
                    verticalAlignment: VerticalAlignment.Center
                    checked: app.darkMode
                    onCheckedChanged: {
                        if (app.darkMode !== checked) {
                            app.darkMode = checked;
                        }
                    }
                }      
                
            }
            
            Divider {
                
            }
            
            // --- ACTIVE FRAME PRIVACY SETTING ---
            Container {
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                horizontalAlignment: HorizontalAlignment.Fill
                topMargin: ui.du(2.0)
                bottomMargin: ui.du(2.0)
                
                Container {
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }
                    verticalAlignment: VerticalAlignment.Center
                    rightMargin: ui.du(2.0)
                    
                    Label {
                        text: "Active Frame Privacy"
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.fontSize: FontSize.Medium
                        multiline: true
                    }
                    Label {
                        text: "Hide message previews on the Active Frame. Shows only unread counts per network and connection status."
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.DarkGray
                        multiline: true
                    }
                }
                
                ToggleButton {
                    id: activeFramePrivacyToggle
                    verticalAlignment: VerticalAlignment.Center
                    checked: app.activeFramePrivacy
                    onCheckedChanged: {
                        if (app.activeFramePrivacy !== checked) {
                            app.activeFramePrivacy = checked;
                        }
                    }
                }
            }
            
            Divider {
                
            }
            
            // --- 1. TRACKPAD FOCUS OVERLAY SETTING ---
            Container {
                visible: app.isClassic
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                horizontalAlignment: HorizontalAlignment.Fill
                bottomMargin: ui.du(4.0)
                
                Container {
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1.0
                    }
                    verticalAlignment: VerticalAlignment.Center
                    
                    Label {
                        text: "Disable Trackpad Focus Overlay"
                        textStyle.fontWeight: FontWeight.W600
                        textStyle.fontSize: FontSize.Medium
                        multiline: true
                    }
                    Label {
                        text: "Disables the system highlight overlay when navigating messages on BlackBerry Classic devices."
                        textStyle.fontSize: FontSize.XSmall
                        textStyle.color: Color.DarkGray
                        multiline: true
                    }
                }
                
                ToggleButton {
                    verticalAlignment: VerticalAlignment.Center
                    checked: app.disableTrackpadFocus
                    onCheckedChanged: {
                        app.disableTrackpadFocus = checked;
                    }
                }
            }

            Divider {
                visible: app.isClassic
            }

            // --- 2. SYSTEM EMOJI UPDATE SETTING ---
            Container {
                horizontalAlignment: HorizontalAlignment.Fill
                topMargin: ui.du(2.0)
                bottomMargin: ui.du(2.0)
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }

                Container {
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    horizontalAlignment: HorizontalAlignment.Fill

                    Container {
                        layoutProperties: StackLayoutProperties {
                            spaceQuota: 1.0
                        }
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(2.0)

                        Label {
                            text: "System Emoji Update"
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.fontSize: FontSize.Medium
                            multiline: true
                        }
                        Label {
                            text: emojiManager.statusText
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: emojiManager.externalDetected
                                             ? Color.create("#e65100")
                                             : Color.DarkGray
                            multiline: true
                        }
                    }

                    ToggleButton {
                        id: emojiUpdateToggle
                        verticalAlignment: VerticalAlignment.Center
                        checked: emojiManager.enabled
                        enabled: emojiManager.rootAvailable && !emojiManager.busy
                        onCheckedChanged: {
                            if (emojiManager.busy) return;
                            if (checked === emojiManager.enabled) return;
                            if (checked && emojiManager.externalDetected) {
                                externalEmojiConfirmDialog.show();
                            } else {
                                emojiManager.setEnabled(checked);
                            }
                        }
                    }
                }

                // Live download & install progress area
                Container {
                    visible: emojiManager.busy
                    horizontalAlignment: HorizontalAlignment.Fill
                    topMargin: ui.du(2.0)
                    layout: StackLayout {
                        orientation: LayoutOrientation.TopToBottom
                    }

                    Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout {
                            orientation: LayoutOrientation.LeftToRight
                        }

                        ActivityIndicator {
                            running: emojiManager.busy
                            preferredWidth: ui.du(5.0)
                            preferredHeight: ui.du(5.0)
                            verticalAlignment: VerticalAlignment.Center
                            rightMargin: ui.du(1.5)
                        }

                        Label {
                            text: emojiManager.busyText
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.DarkGray
                            verticalAlignment: VerticalAlignment.Center
                            multiline: true
                            layoutProperties: StackLayoutProperties {
                                spaceQuota: 1.0
                            }
                        }
                    }

                    ProgressIndicator {
                        visible: emojiManager.progress > 0
                        fromValue: 0
                        toValue: 100
                        value: emojiManager.progress
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.du(1.0)
                    }
                }
            }

            Divider {}

            // --- 3. CONTACT AVATAR SYNC SETTING ---
            Container {
                horizontalAlignment: HorizontalAlignment.Fill
                topMargin: ui.du(2.0)
                bottomMargin: ui.du(2.0)
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }

                Container {
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    horizontalAlignment: HorizontalAlignment.Fill

                    Container {
                        layoutProperties: StackLayoutProperties {
                            spaceQuota: 1.0
                        }
                        verticalAlignment: VerticalAlignment.Center
                        rightMargin: ui.du(2.0)

                        Label {
                            text: "Contact Avatar Sync"
                            textStyle.fontWeight: FontWeight.W600
                            textStyle.fontSize: FontSize.Medium
                            multiline: true
                        }
                        Label {
                            text: avatarSync.statusText
                            textStyle.fontSize: FontSize.XSmall
                            textStyle.color: Color.DarkGray
                            multiline: true
                        }
                    }

                    ToggleButton {
                        id: avatarSyncToggle
                        verticalAlignment: VerticalAlignment.Center
                        checked: avatarSync.enabled
                        onCheckedChanged: {
                            if (avatarSync.enabled !== checked) {
                                avatarSync.enabled = checked;
                                if (checked) {
                                    populateAvatarNetworks();
                                }
                            }
                        }
                    }
                }

                // Configuration controls when enabled
                Container {
                    visible: avatarSync.enabled
                    horizontalAlignment: HorizontalAlignment.Fill
                    topMargin: ui.du(2.5)
                    layout: StackLayout {
                        orientation: LayoutOrientation.TopToBottom
                    }

                    DropDown {
                        id: avatarNetworkDropDown
                        title: "Source Network"
                        enabled: !avatarSync.busy
                        onSelectedValueChanged: {
                            if (settingsPage.networksPopulated && selectedValue && selectedValue !== avatarSync.selectedAccountId) {
                                avatarSync.selectedAccountId = selectedValue;
                            }
                        }
                    }

                    // Live progress bar during sync
                    Container {
                        visible: avatarSync.busy
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.du(1.5)
                        layout: StackLayout {
                            orientation: LayoutOrientation.TopToBottom
                        }

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }

                            ActivityIndicator {
                                running: avatarSync.busy
                                preferredWidth: ui.du(5.0)
                                preferredHeight: ui.du(5.0)
                                verticalAlignment: VerticalAlignment.Center
                                rightMargin: ui.du(1.5)
                            }

                            Label {
                                text: avatarSync.statusText + (avatarSync.progress > 0 ? (" (" + avatarSync.progress + "%)") : "")
                                textStyle.fontSize: FontSize.XSmall
                                textStyle.color: Color.DarkGray
                                verticalAlignment: VerticalAlignment.Center
                                multiline: true
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1.0
                                }
                            }
                        }

                        ProgressIndicator {
                            fromValue: 0
                            toValue: 100
                            value: avatarSync.progress
                            horizontalAlignment: HorizontalAlignment.Fill
                            topMargin: ui.du(1.0)
                        }
                    }

                    Button {
                        text: avatarSync.busy ? "Syncing..." : "Sync Now"
                        enabled: !avatarSync.busy && avatarSync.selectedAccountId !== ""
                        horizontalAlignment: HorizontalAlignment.Fill
                        topMargin: ui.du(2.0)
                        onClicked: {
                            avatarSync.syncNow();
                        }
                    }
                }
            }
            
        }
    }

    property bool networksPopulated: false

    function populateAvatarNetworks() {
        networksPopulated = false;
        avatarNetworkDropDown.removeAll();
        var nets = avatarSync.getAvailableNetworks();
        var currentAcc = avatarSync.selectedAccountId;
        var matchedIdx = -1;
        for (var i = 0; i < nets.length; i++) {
            var opt = networkOptionDef.createObject();
            opt.text = nets[i].label;
            opt.value = nets[i].accountID;
            if (nets[i].accountID === currentAcc) {
                opt.selected = true;
                matchedIdx = i;
            }
            avatarNetworkDropDown.add(opt);
        }
        if (matchedIdx < 0 && nets.length > 0) {
            avatarNetworkDropDown.setSelectedIndex(0);
            avatarSync.selectedAccountId = nets[0].accountID;
        }
        networksPopulated = true;
    }

    onCreationCompleted: {
        emojiManager.refreshStatus();
        emojiManager.operationFinished.connect(onEmojiOpFinished);
        avatarSync.syncFinished.connect(onAvatarSyncFinished);
        populateAvatarNetworks();
    }

    function onEmojiOpFinished(success, message) {
        emojiUpdateToggle.checked = emojiManager.enabled;
        setToast.body = message;
        setToast.show();
    }

    function onAvatarSyncFinished(success, message) {
        setToast.body = message;
        setToast.show();
    }
    
    attachedObjects: [
        ComponentDefinition {
            id: networkOptionDef
            Option {}
        },
        SystemToast {
            id: setToast
            body: ""
        },
        SystemDialog {
            id: externalEmojiConfirmDialog
            title: "Existing Emoji Update"
            body: "Another system emoji update is already installed on this device. Replace and manage it from Berry Beep?"
            confirmButton.label: "Replace"
            cancelButton.label: "Cancel"
            onFinished: {
                if (result == SystemUiResult.ConfirmButtonSelection) {
                    emojiManager.setEnabled(true);
                } else {
                    emojiUpdateToggle.checked = emojiManager.enabled;
                }
            }
        }
    ]
    
    
}