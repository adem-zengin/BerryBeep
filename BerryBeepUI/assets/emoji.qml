import bb.cascades 1.4

Page {
    id: emojiPage
    property string chatID
    property string msgID
    property variant nPane
    property string reactionKey: ""
    property bool isDark: app.darkMode
    property string primaryColor: "#0092CC"
    property string bubbleColor: "#d8fdd2"
    property variant primaryColorObj: Color.create(primaryColor)
    property variant bubbleColorObj: Color.create(bubbleColor)
    property string activeCategory: "Recent"
    actionBarVisibility: ChromeVisibility.Hidden

    function loadCategory(catName) {
        activeCategory = catName;
        emojiPickerModel.clear();
        var list = emojiManager.getEmojisForCategory(catName);
        if (list) {
            for (var i = 0; i < list.length; i++) {
                emojiPickerModel.append(list[i]);
            }
        }
    }

    titleBar: TitleBar {
        title: "Reactions"
        scrollBehavior: TitleBarScrollBehavior.Sticky

        dismissAction: ActionItem {
            title: "Cancel"
            onTriggered: {
                nPane.pop();
            }
        }

        acceptAction: ActionItem {
            title: "Send"
            enabled: emojiPage.reactionKey !== ""
            onTriggered: {
                emojiManager.recordRecentEmoji(reactionKey);
                dat.sendReaction(chatID, msgID, reactionKey);
            }
        }
    }

    Container {
        id: emojiPickerContainer
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        background: emojiPage.isDark ? Color.create("#121212") : Color.White

        layout: StackLayout {
            orientation: LayoutOrientation.TopToBottom
        }

        ListView {
            id: emojiListView
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            property bool isDarkMode: emojiPage.isDark
            property variant selectedBgColor: emojiPage.bubbleColorObj

            layout: GridListLayout {
                columnCount: 7
                cellAspectRatio: 1.0
            }

            dataModel: ArrayDataModel {
                id: emojiPickerModel
            }

            listItemComponents: [
                ListItemComponent {
                    type: ""

                    Container {
                        id: emojiCellRoot
                        layout: DockLayout {}
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill

                        background: ListItem.selected || ListItem.active
                                    ? emojiCellRoot.ListItem.view.selectedBgColor
                                    : Color.Transparent

                        Label {
                            text: ListItemData
                            textStyle.fontSize: FontSize.XLarge
                            horizontalAlignment: HorizontalAlignment.Center
                            verticalAlignment: VerticalAlignment.Center
                        }
                    }
                }
            ]

            onTriggered: {
                clearSelection();
                select(indexPath);
                reactionKey = dataModel.data(indexPath);
            }
        }

        // Category Bar
        Container {
            id: reactionCategoryBar
            horizontalAlignment: HorizontalAlignment.Fill
            layout: StackLayout {
                orientation: LayoutOrientation.LeftToRight
            }
            background: emojiPage.isDark ? Color.create("#282828") : Color.create("#f0f0f0")
            topPadding: ui.sdu(1.0)
            bottomPadding: ui.sdu(1.0)
            leftPadding: ui.sdu(1.0)
            rightPadding: ui.sdu(1.0)

            // 0. Recent
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/recent.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Recent" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Recent"); }
                }
            }

            // 1. Smileys & People
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/smile.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Smileys & People" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Smileys & People"); }
                }
            }

            // 2. Animals & Nature
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/nature.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Animals & Nature" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Animals & Nature"); }
                }
            }

            // 3. Food & Drink
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/food.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Food & Drink" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Food & Drink"); }
                }
            }

            // 4. Activity
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/activity.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Activity" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Activity"); }
                }
            }

            // 5. Travel & Places
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/travel.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Travel & Places" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Travel & Places"); }
                }
            }

            // 6. Objects
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/objects.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Objects" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Objects"); }
                }
            }

            // 7. Symbols
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/symbols.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Symbols" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Symbols"); }
                }
            }

            // 8. Flags
            Container {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                layout: DockLayout {}
                preferredHeight: ui.sdu(7.0)
                ImageView {
                    imageSource: "asset:///images/flag.png"
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    filterColor: emojiPage.activeCategory === "Flags" ? emojiPage.primaryColorObj : (emojiPage.isDark ? undefined : Color.create("#282828"))
                    scalingMethod: ScalingMethod.AspectFit
                    onTouch: { if (event.touchType == TouchType.Up) emojiPage.loadCategory("Flags"); }
                }
            }
        }
    }

    function handleReactionSent(sentMsgId, reactionKey) {
        if (sentMsgId === msgID) {
            dat.reactionSentSuccessfully.disconnect(emojiPage.handleReactionSent);
            if (nPane) nPane.pop();
        }
    }

    onCreationCompleted: {
        dat.reactionSentSuccessfully.connect(emojiPage.handleReactionSent);
        loadCategory("Recent");
    }

    onDestruction: {
        dat.reactionSentSuccessfully.disconnect(emojiPage.handleReactionSent);
    }
}
