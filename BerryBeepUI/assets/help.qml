import bb.cascades 1.4

Page {
    titleBar: TitleBar {
        title: "Help"
        scrollBehavior: TitleBarScrollBehavior.Sticky
    }
    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill

        ScrollView {
            Container {
                topPadding: ui.du(3.0)
                bottomPadding: ui.du(3.0)
                leftPadding: ui.du(3.0)
                rightPadding: ui.du(3.0)

                Label {
                    text: "<b>BerryBeep</b> is a native, unofficial Beeper client for BlackBerry 10. It connects directly to your Beeper account with end-to-end encryption — no PC or self-hosted server is required."
                    multiline: true
                    textFormat: TextFormat.Html
                    bottomMargin: ui.du(2.5)
                }

                Label {
                    text: "<b>Quick Setup</b>"
                    textFormat: TextFormat.Html
                    bottomMargin: ui.du(1.0)
                }

                Label {
                    text: "1. Connect your messaging networks in the official Beeper app and copy your <b>Recovery Code</b> (Settings → Security → Recovery Code).<br/><br/>" +
                          "2. Open <b>Accounts</b> from the top swipe-down menu, enter your Beeper email address, and verify with the code sent to your inbox.<br/><br/>" +
                          "3. Enter your <b>Recovery Code</b> to unlock encrypted chats.<br/><br/>" +
                          "4. Enable the networks you want to use and tap <b>Sync Now</b>."
                    multiline: true
                    textFormat: TextFormat.Html
                    bottomMargin: ui.du(2.5)
                }

                Label {
                    text: "For detailed guides, updates, and source code, visit:<br/><a href=\"https://github.com/adem-zengin/BerryBeep\">https://github.com/adem-zengin/BerryBeep</a>"
                    multiline: true
                    textFormat: TextFormat.Html
                }
            }
        }
    }
}
