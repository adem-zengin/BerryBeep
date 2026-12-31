import bb.cascades 1.4

Page {
    id: genericSettingsPage
    property string accountID
    property string accountName
    property TabbedPane mainRef
    
    // Sekmeden gelen mevcut renkler
    property string tPrimaryColor: ""
    property string tChatBgColor: ""
    property string tBubbleColor: ""
    property string tUnreadBadgeColor: ""
    property bool isDark: app.darkMode
    
    onCreationCompleted: {
    }
    
    function savePreference(key, value) {
        dat.updateSetting("state_pref_" + key + "_" + accountID, value);
    }
    
    function saveThemePref(key, value) {
        if (isDark){
            app.updateSetting("theme_" + key + "_dark_" + accountID, value);
        }else {
            app.updateSetting("theme_" + key + "_light_" + accountID, value);
        }    
    }
    
    titleBar: TitleBar {
        title: accountName + " Settings"
        scrollBehavior: TitleBarScrollBehavior.Sticky
    }
    
    ScrollView {
        Container {
            layout: StackLayout {}
            topPadding: 40.0; leftPadding: 40.0; rightPadding: 40.0; bottomPadding: 60.0;
            
            // --- TEMA AYARLARI ---
            Label {
                text: "Theme Customization"
                textStyle.fontWeight: FontWeight.Bold
                textStyle.fontSize: FontSize.Medium
            }
            Divider {}
            
            Container {
                bottomPadding: 20.0
                layout: StackLayout {}
                
                // Primary Color
                Label { text: "Primary Color (HEX)" }
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    TextField {
                        id: primaryInput
                        text: tPrimaryColor
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Container {
                        preferredWidth: 80; preferredHeight: 80
                        background: Color.create(primaryInput.text.length > 3 ? primaryInput.text : "#000000")
                        leftMargin: 20.0
                    }
                }
                
                // Chat Background Color
                Label { text: "Chat Background Color (HEX)"; topMargin: 20.0 }
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    TextField {
                        id: bgInput
                        text: tChatBgColor
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Container {
                        preferredWidth: 80; preferredHeight: 80
                        background: Color.create(bgInput.text.length > 3 ? bgInput.text : "#000000")
                        leftMargin: 20.0
                    }
                }
                
                // Bubble Color
                Label { text: "Sender Bubble Color (HEX)"; topMargin: 20.0 }
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    TextField {
                        id: bubbleInput
                        text: tBubbleColor
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Container {
                        preferredWidth: 80; preferredHeight: 80
                        background: Color.create(bubbleInput.text.length > 3 ? bubbleInput.text : "#000000")
                        leftMargin: 20.0
                    }
                }
                
                // Badge Color
                Label { text: "Unread Badge Color (HEX)"; topMargin: 20.0 }
                Container {
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    TextField {
                        id: badgeInput
                        text: tUnreadBadgeColor
                        layoutProperties: StackLayoutProperties { spaceQuota: 1.0 }
                    }
                    Container {
                        preferredWidth: 80; preferredHeight: 80
                        background: Color.create(badgeInput.text.length > 3 ? badgeInput.text : "#000000")
                        leftMargin: 20.0
                    }
                }
                
                Button {
                    text: "Apply Theme"
                    horizontalAlignment: HorizontalAlignment.Center
                    topMargin: 30.0
                    onClicked: {
                        saveThemePref("primary", primaryInput.text);
                        saveThemePref("bg", bgInput.text);
                        saveThemePref("bubble", bubbleInput.text);
                        saveThemePref("badge", badgeInput.text);
                        mainRef.updateAccountTabs();
                        console.log("[AccountSettings] Theme saved for " + accountID);
                    }
                }
            }
            
            // --- BİLDİRİM AYARLARI ---
            Label {
                text: "Notifications"
                textStyle.fontWeight: FontWeight.Bold
                textStyle.fontSize: FontSize.Medium
                topMargin: 40.0
            }
            
            Divider {}
            
            // ROW: Personal Chats
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Personal Chats"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.getSetting("state_pref_personal_" + accountID, true)
                    onCheckedChanged: { 
                        savePreference("personal", checked);
                    }
                }
            }
            
            Divider {}
            
            // ROW: Group Chats
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Groups & Communities"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.getSetting("state_pref_groups_" + accountID, true)
                    onCheckedChanged: { 
                        savePreference("groups", checked);
                        console.log("[WhatsAppSettings] Groups notified: " + checked); 
                    }
                }
            }
            Divider {}
            
            // ROW: Status Updates
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Status Updates"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.getSetting("state_pref_status_" + accountID, false)
                    onCheckedChanged: {
                        savePreference("status", checked);
                        console.log("[WhatsAppSettings] Status notified: " + checked); 
                    }
                }
            }
            Divider {}
            
            // ROW: Channels
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Channels"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.getSetting("state_pref_channels_" + accountID, false)
                    onCheckedChanged: { 
                        savePreference("channels", checked);
                        console.log("[WhatsAppSettings] Channels notified: " + checked); 
                    }
                }
            }
            
            Divider { bottomMargin: 24.0 }
            
            // --- OTOMATİK İNDİRME AYARLARI ---
            Label {
                text: "Auto-Download Media"
                textStyle.fontWeight: FontWeight.Bold
                textStyle.fontSize: FontSize.Medium
            }
            Label {
                text: "Downloads run in a queue only while the app is open."
                textStyle.fontSize: FontSize.XSmall
                textStyle.color: Color.DarkGray
                multiline: true
                bottomMargin: 8.0
            }
            Divider {}
            
            // ROW: Photos
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Photos"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.isAutoDownloadEnabled(accountID, "IMAGE")
                    onCheckedChanged: {
                        dat.setAutoDownloadEnabled(accountID, "IMAGE", checked);
                        if (checked) dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Divider {}
            
            // ROW: Videos
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Videos"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.isAutoDownloadEnabled(accountID, "VIDEO")
                    onCheckedChanged: {
                        dat.setAutoDownloadEnabled(accountID, "VIDEO", checked);
                        if (checked) dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Divider {}
            
            // ROW: Audio & Voice Notes
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Audio & Voice Notes"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.isAutoDownloadEnabled(accountID, "AUDIO")
                    onCheckedChanged: {
                        dat.setAutoDownloadEnabled(accountID, "AUDIO", checked);
                        if (checked) dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Divider {}
            
            // ROW: Documents & Files
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Documents & Files"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.isAutoDownloadEnabled(accountID, "FILE")
                    onCheckedChanged: {
                        dat.setAutoDownloadEnabled(accountID, "FILE", checked);
                        if (checked) dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Divider {}
            
            // ROW: Stickers
            Container {
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                minHeight: 76.0
                Label {
                    text: "Stickers"
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Medium
                }
                ToggleButton {
                    horizontalAlignment: HorizontalAlignment.Right
                    verticalAlignment: VerticalAlignment.Center
                    checked: dat.isAutoDownloadEnabled(accountID, "STICKER")
                    onCheckedChanged: {
                        dat.setAutoDownloadEnabled(accountID, "STICKER", checked);
                        if (checked) dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Divider {}
            
            // ROW: Maximum File Size (MB)
            DropDown {
                id: maxSizeDropDown
                title: "Maximum File Size"
                topMargin: 16.0
                Option { text: "2 MB"; value: 2; selected: dat.getAutoDownloadMaxMB(accountID) === 2 }
                Option { text: "5 MB"; value: 5; selected: dat.getAutoDownloadMaxMB(accountID) === 5 }
                Option { text: "10 MB"; value: 10; selected: dat.getAutoDownloadMaxMB(accountID) === 10 }
                Option { text: "25 MB"; value: 25; selected: dat.getAutoDownloadMaxMB(accountID) === 25 }
                Option { text: "50 MB"; value: 50; selected: dat.getAutoDownloadMaxMB(accountID) === 50 }
                Option { text: "Unlimited"; value: 0; selected: dat.getAutoDownloadMaxMB(accountID) === 0 }
                onSelectedValueChanged: {
                    if (accountID && accountID !== "" && selectedValue !== undefined) {
                        dat.setAutoDownloadMaxMB(accountID, selectedValue);
                        dat.processAutoDownloadsForRecentMessages();
                    }
                }
            }
            Label {
                text: "Files larger than this size will not auto-download and can be downloaded manually."
                textStyle.fontSize: FontSize.XSmall
                textStyle.color: Color.DarkGray
                multiline: true
                topMargin: 4.0
                bottomMargin: 30.0
            }
        
        }
    }
}