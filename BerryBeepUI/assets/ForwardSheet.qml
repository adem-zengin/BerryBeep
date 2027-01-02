import bb.cascades 1.4

Page {
    id: forwardPage

    property variant datObject
    property variant mainRef
    property int messageCount: 1
    property string activeAccountFilter: ""
    property string searchQuery: ""
    property variant selectedTargetsMap: ({})
    property int selectedCount: 0
    property string selectedSummaryText: ""
    property bool isDark: app.darkMode
    property variant filterChips: []
    property bool filtersInitialized: false
    property string sheetMode: "forward"
    property string sharePreviewText: ""
    property bool showCaptionField: false
    property string captionText: ""

    signal targetsConfirmed(variant targets)
    signal cancelled()

    function iconForAccount(accId) {
        if (!accId || accId === "") return "";
        if (mainRef && typeof mainRef.getTabIcon === "function") {
            return mainRef.getTabIcon(accId);
        }
        var lower = accId.toLowerCase();
        if (lower.indexOf("whatsapp") !== -1) return "asset:///images/whatsapp.png";
        if (lower.indexOf("telegram") !== -1) return "asset:///images/telegram.png";
        if (lower.indexOf("instagram") !== -1) return "asset:///images/instagram.png";
        if (lower.indexOf("signal") !== -1) return "asset:///images/signal.png";
        if (lower.indexOf("discord") !== -1) return "asset:///images/discord.png";
        if (lower.indexOf("facebook") !== -1) return "asset:///images/facebook.png";
        if (lower.indexOf("matrix") !== -1) return "asset:///images/matrix.png";
        return "asset:///images/beeper.png";
    }

    function updateSelectedSummary() {
        var names = [];
        var cnt = 0;
        for (var key in selectedTargetsMap) {
            if (selectedTargetsMap.hasOwnProperty(key) && selectedTargetsMap[key]) {
                cnt++;
                if (names.length < 3) {
                    names.push(selectedTargetsMap[key].title);
                }
            }
        }
        selectedCount = cnt;
        if (cnt === 0) {
            selectedSummaryText = "";
        } else if (cnt <= 3) {
            selectedSummaryText = "To: " + names.join(", ");
        } else {
            selectedSummaryText = "To: " + names.join(", ") + " (+" + (cnt - 3) + ")";
        }
    }

    function selectFilter(accId) {
        activeAccountFilter = accId;
        for (var i = 0; i < filterChips.length; i++) {
            var chip = filterChips[i];
            if (chip) {
                chip.isActive = (chip.accountID === accId);
            }
        }
        loadChats();
    }

    function loadChats() {
        if (!datObject) return;
        var list = datObject.getForwardableChats(activeAccountFilter, searchQuery);
        chatListModel.clear();
        for (var i = 0; i < list.length; i++) {
            var item = list[i];
            item.networkIcon = iconForAccount(item.accountID);
            item.selected = selectedTargetsMap[item.chatID] ? true : false;
            chatListModel.append(item);
        }
    }

    function initFilters() {
        if (!datObject) return;
        if (filtersInitialized) {
            for (var j = 0; j < filterChips.length; j++) {
                var existingChip = filterChips[j];
                if (existingChip) {
                    existingChip.isActive = (existingChip.accountID === activeAccountFilter);
                    existingChip.isDarkMode = forwardPage.isDark;
                }
            }
            return;
        }
        var chips = [];
        var filters = datObject.getForwardAccountFilters();
        for (var i = 0; i < filters.length; i++) {
            var chip = filterChipDefinition.createObject(filterChipsRow);
            chip.accountID = filters[i].accountID;
            chip.labelText = filters[i].label;
            chip.iconPath = iconForAccount(filters[i].accountID);
            chip.isActive = (filters[i].accountID === activeAccountFilter);
            chip.isDarkMode = forwardPage.isDark;
            chip.chipTapped.connect(forwardPage.selectFilter);
            filterChipsRow.add(chip);
            chips.push(chip);
        }
        filterChips = chips;
        filterScrollContainer.visible = (filters.length > 2);
        filtersInitialized = true;
    }

    function resetAndOpen(msgCount) {
        isDark = app.darkMode;
        sheetMode = "forward";
        sharePreviewText = "";
        showCaptionField = false;
        captionText = "";
        captionField.text = "";
        messageCount = msgCount;
        selectedTargetsMap = {};
        selectedCount = 0;
        selectedSummaryText = "";
        activeAccountFilter = "";
        searchQuery = "";
        searchField.text = "";
        initFilters();
        loadChats();
    }

    function resetForShare(previewText, allowCaption) {
        isDark = app.darkMode;
        sheetMode = "share";
        sharePreviewText = previewText || "";
        showCaptionField = allowCaption ? true : false;
        captionText = "";
        captionField.text = "";
        messageCount = 1;
        selectedTargetsMap = {};
        selectedCount = 0;
        selectedSummaryText = "";
        activeAccountFilter = "";
        searchQuery = "";
        searchField.text = "";
        initFilters();
        loadChats();
    }

    function confirmForward() {
        var targets = [];
        for (var key in selectedTargetsMap) {
            if (selectedTargetsMap.hasOwnProperty(key) && selectedTargetsMap[key]) {
                targets.push(selectedTargetsMap[key]);
            }
        }
        if (targets.length > 0) {
            targetsConfirmed(targets);
        }
    }

    attachedObjects: [
        ArrayDataModel {
            id: chatListModel
        },
        ComponentDefinition {
            id: filterChipDefinition
            Container {
                id: chipRoot
                property string accountID: ""
                property string labelText: ""
                property string iconPath: ""
                property bool isActive: false
                property bool isDarkMode: false

                signal chipTapped(string accId)

                rightMargin: ui.sdu(1.5)
                verticalAlignment: VerticalAlignment.Center
                leftPadding: ui.sdu(2.2)
                rightPadding: ui.sdu(2.4)
                topPadding: ui.sdu(1.1)
                bottomPadding: ui.sdu(1.1)
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                layoutProperties: StackLayoutProperties {
                    spaceQuota: -1
                }
                background: isActive
                            ? Color.create("#25D366")
                            : (isDarkMode ? Color.create("#2a2a2a") : Color.create("#e0e0e0"))

                gestureHandlers: [
                    TapHandler {
                        onTapped: {
                            chipRoot.chipTapped(chipRoot.accountID);
                        }
                    }
                ]

                ImageView {
                    visible: chipRoot.iconPath !== ""
                    imageSource: chipRoot.iconPath
                    filterColor: chipRoot.isActive
                                 ? Color.White
                                 : (chipRoot.isDarkMode ? Color.create("#e0e0e0") : Color.create("#333333"))
                    preferredWidth: ui.sdu(3.4)
                    minWidth: ui.sdu(3.4)
                    maxWidth: ui.sdu(3.4)
                    preferredHeight: ui.sdu(3.4)
                    minHeight: ui.sdu(3.4)
                    maxHeight: ui.sdu(3.4)
                    rightMargin: ui.sdu(1.0)
                    verticalAlignment: VerticalAlignment.Center
                    scalingMethod: ScalingMethod.AspectFit
                }

                Label {
                    text: chipRoot.labelText
                    verticalAlignment: VerticalAlignment.Center
                    textStyle.fontSize: FontSize.Small
                    textStyle.fontWeight: chipRoot.isActive ? FontWeight.W500 : FontWeight.Normal
                    textStyle.color: chipRoot.isActive
                                     ? Color.White
                                     : (chipRoot.isDarkMode ? Color.create("#e0e0e0") : Color.create("#222222"))
                }
            }
        }
    ]

    titleBar: TitleBar {
        title: sheetMode === "share"
               ? "Share to Berry Beep"
               : (messageCount > 1 ? ("Forward " + messageCount + " Messages") : "Forward Message")
        dismissAction: ActionItem {
            title: "Cancel"
            onTriggered: {
                forwardPage.cancelled();
            }
        }
        acceptAction: ActionItem {
            title: forwardPage.selectedCount > 0 ? ("Send (" + forwardPage.selectedCount + ")") : "Send"
            enabled: forwardPage.selectedCount > 0
            onTriggered: {
                forwardPage.confirmForward();
            }
        }
    }

    Container {
        layout: StackLayout {
            orientation: LayoutOrientation.TopToBottom
        }
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        background: isDark ? Color.Black : Color.White

        // Share content preview + optional caption (visible in Share mode)
        Container {
            visible: forwardPage.sheetMode === "share" && forwardPage.sharePreviewText !== ""
            horizontalAlignment: HorizontalAlignment.Fill
            background: isDark ? Color.create("#1c1c1c") : Color.create("#f0f0f0")
            leftPadding: ui.sdu(2.2)
            rightPadding: ui.sdu(2.2)
            topPadding: ui.sdu(1.2)
            bottomPadding: ui.sdu(1.2)
            layout: StackLayout {
                orientation: LayoutOrientation.TopToBottom
            }

            Label {
                text: forwardPage.sharePreviewText
                textStyle.fontSize: FontSize.Small
                textStyle.color: isDark ? Color.create("#cccccc") : Color.create("#333333")
                multiline: true
                bottomMargin: forwardPage.showCaptionField ? ui.sdu(1.0) : 0
            }

            TextField {
                id: captionField
                visible: forwardPage.showCaptionField
                hintText: "Add a caption (optional)..."
                onTextChanging: {
                    forwardPage.captionText = text;
                }
            }
        }

        // Horizontally scrollable active-tab network chips
        Container {
            id: filterScrollContainer
            horizontalAlignment: HorizontalAlignment.Fill
            leftPadding: ui.sdu(2.0)
            rightPadding: ui.sdu(2.0)
            topPadding: ui.sdu(1.5)
            bottomPadding: ui.sdu(0.8)

            ScrollView {
                scrollRole: ScrollRole.None
                horizontalAlignment: HorizontalAlignment.Fill
                scrollViewProperties {
                    scrollMode: ScrollMode.Horizontal
                    pinchToZoomEnabled: false
                    overScrollEffectMode: OverScrollEffectMode.None
                }

                Container {
                    id: filterChipsRow
                    layout: StackLayout {
                        orientation: LayoutOrientation.LeftToRight
                    }
                    topPadding: ui.sdu(0.4)
                    bottomPadding: ui.sdu(0.4)
                }
            }
        }

        // Search input
        Container {
            horizontalAlignment: HorizontalAlignment.Fill
            leftPadding: ui.sdu(2.0)
            rightPadding: ui.sdu(2.0)
            topPadding: ui.sdu(1.0)
            bottomPadding: ui.sdu(1.2)

            TextField {
                id: searchField
                hintText: "Search chats..."
                input.submitKey: SubmitKey.Search
                onTextChanging: {
                    forwardPage.searchQuery = text;
                    forwardPage.loadChats();
                }
            }
        }

        // Selected targets summary strip
        Container {
            visible: forwardPage.selectedCount > 0
            horizontalAlignment: HorizontalAlignment.Fill
            background: isDark ? Color.create("#1f2c34") : Color.create("#e3f2fd")
            leftPadding: ui.sdu(2.5)
            rightPadding: ui.sdu(2.5)
            topPadding: ui.sdu(1.0)
            bottomPadding: ui.sdu(1.0)

            Label {
                text: forwardPage.selectedSummaryText
                textStyle.fontSize: FontSize.Small
                textStyle.fontWeight: FontWeight.W500
                textStyle.color: isDark ? Color.create("#80d8ff") : Color.create("#0d47a1")
                multiline: false
            }
        }

        // Forwardable chats list
        ListView {
            id: forwardListView
            dataModel: chatListModel
            horizontalAlignment: HorizontalAlignment.Fill
            layoutProperties: StackLayoutProperties {
                spaceQuota: 1.0
            }

            property bool isDarkMode: forwardPage.isDark

            onTriggered: {
                var item = chatListModel.data(indexPath);
                if (!item) return;

                var cId = item.chatID;
                var map = forwardPage.selectedTargetsMap;
                if (map[cId]) {
                    delete map[cId];
                    item.selected = false;
                } else {
                    map[cId] = {
                        "accountID": item.accountID,
                        "chatID": item.chatID,
                        "title": item.title
                    };
                    item.selected = true;
                }
                forwardPage.selectedTargetsMap = map;
                chatListModel.replace(indexPath[0], item);
                forwardPage.updateSelectedSummary();
            }

            listItemComponents: [
                ListItemComponent {
                    type: ""
                    CustomListItem {
                        id: fwdRow
                        dividerVisible: true
                        highlightAppearance: HighlightAppearance.Frame

                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Center
                            background: ListItemData.selected
                                        ? (fwdRow.ListItem.view.isDarkMode ? Color.create("#1b3a2b") : Color.create("#e8f5e9"))
                                        : Color.Transparent
                            leftPadding: ui.sdu(2.0)
                            rightPadding: ui.sdu(2.0)
                            topPadding: ui.sdu(1.6)
                            bottomPadding: ui.sdu(1.6)

                            layout: StackLayout {
                                orientation: LayoutOrientation.LeftToRight
                            }

                            // Strictly bounded Avatar / Initial / Group Icon
                            Container {
                                preferredWidth: ui.sdu(10.0)
                                minWidth: ui.sdu(10.0)
                                maxWidth: ui.sdu(10.0)
                                preferredHeight: ui.sdu(10.0)
                                minHeight: ui.sdu(10.0)
                                maxHeight: ui.sdu(10.0)
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: -1
                                }
                                layout: DockLayout {}
                                background: (!ListItemData.avatarUrl || ListItemData.avatarUrl === "") ? Color.create("#37474f") : Color.Transparent

                                Label {
                                    visible: (!ListItemData.avatarUrl || ListItemData.avatarUrl === "") && ListItemData.chatType !== "group"
                                    text: ListItemData.avatarInitial
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    textStyle.color: Color.White
                                    textStyle.fontWeight: FontWeight.Bold
                                    textStyle.fontSize: FontSize.Medium
                                }

                                ImageView {
                                    visible: (!ListItemData.avatarUrl || ListItemData.avatarUrl === "") && ListItemData.chatType === "group"
                                    imageSource: "asset:///images/ic_group_white.png"
                                    preferredWidth: ui.sdu(6.5)
                                    minWidth: ui.sdu(6.5)
                                    maxWidth: ui.sdu(6.5)
                                    preferredHeight: ui.sdu(6.5)
                                    minHeight: ui.sdu(6.5)
                                    maxHeight: ui.sdu(6.5)
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    scalingMethod: ScalingMethod.AspectFit
                                }

                                ImageView {
                                    visible: ListItemData.avatarUrl !== "" && ListItemData.avatarUrl !== undefined
                                    imageSource: ListItemData.avatarUrl
                                    preferredWidth: ui.sdu(10.0)
                                    minWidth: ui.sdu(10.0)
                                    maxWidth: ui.sdu(10.0)
                                    preferredHeight: ui.sdu(10.0)
                                    minHeight: ui.sdu(10.0)
                                    maxHeight: ui.sdu(10.0)
                                    scalingMethod: ScalingMethod.AspectFill
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                }

                                // Circular mask seamlessly matching row background in both Light and Dark themes
                                ImageView {
                                    imageSource: "asset:///images/wPro.png"
                                    filterColor: ListItemData.selected
                                                 ? (fwdRow.ListItem.view.isDarkMode ? Color.create("#1b3a2b") : Color.create("#e8f5e9"))
                                                 : (fwdRow.ListItem.view.isDarkMode ? Color.Black : Color.White)
                                    preferredWidth: ui.sdu(10.0)
                                    minWidth: ui.sdu(10.0)
                                    maxWidth: ui.sdu(10.0)
                                    preferredHeight: ui.sdu(10.0)
                                    minHeight: ui.sdu(10.0)
                                    maxHeight: ui.sdu(10.0)
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                }
                            }

                            // Title + Network badge
                            Container {
                                leftMargin: ui.sdu(2.0)
                                rightMargin: ui.sdu(1.5)
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: 1.0
                                }
                                layout: StackLayout {
                                    orientation: LayoutOrientation.TopToBottom
                                }

                                Label {
                                    text: ListItemData.title
                                    textStyle.fontWeight: FontWeight.W500
                                    textStyle.fontSize: FontSize.Medium
                                    textStyle.color: fwdRow.ListItem.view.isDarkMode ? Color.White : Color.create("#111111")
                                    bottomMargin: 0
                                    multiline: false
                                }

                                Container {
                                    topMargin: ui.sdu(0.4)
                                    layout: StackLayout {
                                        orientation: LayoutOrientation.LeftToRight
                                    }

                                    ImageView {
                                        visible: ListItemData.networkIcon !== ""
                                        imageSource: ListItemData.networkIcon
                                        filterColor: fwdRow.ListItem.view.isDarkMode ? Color.create("#aaaaaa") : Color.create("#555555")
                                        preferredWidth: ui.sdu(3.0)
                                        minWidth: ui.sdu(3.0)
                                        maxWidth: ui.sdu(3.0)
                                        preferredHeight: ui.sdu(3.0)
                                        minHeight: ui.sdu(3.0)
                                        maxHeight: ui.sdu(3.0)
                                        verticalAlignment: VerticalAlignment.Center
                                        scalingMethod: ScalingMethod.AspectFit
                                    }

                                    Label {
                                        leftMargin: ui.sdu(0.8)
                                        text: ListItemData.network
                                        textStyle.fontSize: FontSize.XSmall
                                        textStyle.color: fwdRow.ListItem.view.isDarkMode ? Color.create("#aaaaaa") : Color.create("#666666")
                                        verticalAlignment: VerticalAlignment.Center
                                    }
                                }
                            }

                            // Fixed-size Selection checkmark
                            Container {
                                preferredWidth: ui.sdu(5.5)
                                minWidth: ui.sdu(5.5)
                                maxWidth: ui.sdu(5.5)
                                preferredHeight: ui.sdu(5.5)
                                minHeight: ui.sdu(5.5)
                                maxHeight: ui.sdu(5.5)
                                verticalAlignment: VerticalAlignment.Center
                                layoutProperties: StackLayoutProperties {
                                    spaceQuota: -1
                                }
                                layout: DockLayout {}
                                background: ListItemData.selected
                                            ? Color.create("#25D366")
                                            : Color.create("#33888888")

                                ImageView {
                                    visible: ListItemData.selected
                                    imageSource: "asset:///images/ic_done.png"
                                    preferredWidth: ui.sdu(3.8)
                                    minWidth: ui.sdu(3.8)
                                    maxWidth: ui.sdu(3.8)
                                    preferredHeight: ui.sdu(3.8)
                                    minHeight: ui.sdu(3.8)
                                    maxHeight: ui.sdu(3.8)
                                    horizontalAlignment: HorizontalAlignment.Center
                                    verticalAlignment: VerticalAlignment.Center
                                    scalingMethod: ScalingMethod.AspectFit
                                }
                            }
                        }
                    }
                }
            ]
        }
    }
}
