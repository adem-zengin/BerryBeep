import bb.cascades 1.4
import bb.system 1.2
import my.location 1.0
import bb.device 1.4

Page {
    id: mapPage
    property string accountID
    property string chatID
    property double currentLat: 0.0
    property double currentLng: 0.0
    property bool hasLocation: false
    property bool isWebLoaded: false
    property bool viewOnly: false
    property bool isLocationOff: false
    property bool isDark: app ? app.darkMode : false
    property string locationTitle: "Location"
    property string statusText: "Fetching location (GPS / Wi-Fi / Cell)..."
    property variant nPane: null
    actionBarVisibility: ChromeVisibility.Hidden

    function showLocation(lat, lng, title) {
        locationSession.stopUpdates();
        viewOnly = true;
        isLocationOff = false;
        currentLat = lat;
        currentLng = lng;
        locationTitle = (title && title !== "") ? title : "Location";
        hasLocation = true;
        updateMapIfReady();
    }
    
    function startLocationSearch() {
        isLocationOff = false;
        statusText = "Fetching location (GPS / Wi-Fi / Cell)...";
        loadingIndicator.start();
        loadingContainer.visible = true;
        locationSession.startUpdates();
    }

    function cleanup() {
        locationSession.stopUpdates();
        try {
            Application.fullscreen.disconnect(mapPage.onAppFullscreen);
        } catch (e) {}
    }

    function onAppFullscreen() {
        if (!viewOnly && isLocationOff) {
            startLocationSearch();
        }
    }
    
    function updateMapIfReady() {
        if (isWebLoaded) {
            webView.evaluateJavaScript("setDarkMode(" + (isDark ? "true" : "false") + ");");
        }
        if (hasLocation && isWebLoaded) {
            var jsCode = "setLocation(" + currentLat + ", " + currentLng + ");";
            webView.evaluateJavaScript(jsCode);
            
            loadingIndicator.stop();
            loadingContainer.visible = false;
        }
    }
    
    titleBar: TitleBar {
        title: mapPage.locationTitle
        scrollBehavior: TitleBarScrollBehavior.Sticky
        
        // 1. Sol taraftaki Eylem (Cancel / Close)
        dismissAction: ActionItem {
            title: mapPage.viewOnly ? "Close" : "Cancel"
            onTriggered: {
                locationSession.stopUpdates();
                if (mapPage.nPane) mapPage.nPane.pop();
                else navigationPane.pop();
            }
        }
        
        // 2. Sağ taraftaki Eylem (Send — only when picking location and fix is ready)
        acceptAction: ActionItem {
            title: "Send"
            enabled: !mapPage.viewOnly && mapPage.hasLocation
            onTriggered: {
                if (mapPage.viewOnly || !mapPage.hasLocation) return;
                console.log("Send tıklandı, Koordinatlar: " + currentLat + ", " + currentLng);
                locationSession.stopUpdates();
                loadingIndicator.start();
                loadingContainer.visible = true;
                dat.sendLocation(mapPage.accountID, mapPage.chatID, "loc_" + new Date().getTime(), currentLat, currentLng, "");
                navigationPane.pop();
                navigationPane.pop(attachmentPage);
            }
        }
    }
    
    attachedObjects: [
        LocationSession {
            id: locationSession
            
            onLocationFound: {
                console.log("Konum Alındı: " + lat.toFixed(5) + ", " + lng.toFixed(5))
                mapPage.isLocationOff = false;
                mapPage.currentLat = lat;
                mapPage.currentLng = lng;
                mapPage.hasLocation = true;
                mapPage.updateMapIfReady();
            }

            onLocationDisabled: {
                console.log("Konum servisleri kapalı!");
                mapPage.isLocationOff = true;
                loadingIndicator.stop();
                mapPage.statusText = "Location Services are turned off.";
                loadingContainer.visible = true;
                locationDisabledDialog.show();
            }

            onLocationError: {
                console.log("Konum hatası: " + message);
                mapPage.isLocationOff = true;
                loadingIndicator.stop();
                mapPage.statusText = message;
                loadingContainer.visible = true;
            }
        },
        SystemDialog {
            id: locationDisabledDialog
            title: "Location Services Off"
            body: "Location services are currently turned off. Would you like to open Location Settings to enable them?"
            confirmButton.label: "Open Settings"
            cancelButton.label: "Cancel"
            onFinished: {
                if (value == SystemUiResult.ConfirmButtonSelection) {
                    locationSession.openLocationSettings();
                } else {
                    locationSession.stopUpdates();
                    if (mapPage.nPane) mapPage.nPane.pop();
                    else navigationPane.pop();
                }
            }
        },
        DisplayInfo {
            id: displayInfo
        }
    ]
    
    onCreationCompleted: {
        isDark = app ? app.darkMode : false;
        Application.fullscreen.connect(mapPage.onAppFullscreen);
        loadingIndicator.start();
        if (viewOnly) {
            hasLocation = true;
            updateMapIfReady();
        } else {
            startLocationSearch();
        }
    }
    
    Container {
        layout: DockLayout {}
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        background: mapPage.isDark ? Color.create("#121212") : Color.create("#E5E3DF")
        
        WebView {
            id: webView
            url: "local:///assets/html/map.html"
            preferredWidth: displayInfo.pixelSize.width
            preferredHeight: displayInfo.pixelSize.height
            
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            
            onLoadingChanged: {
                if (loadRequest.status == WebLoadStatus.Started) {
                    console.log("HTML Yükleniyor...")
                } else if (loadRequest.status == WebLoadStatus.Succeeded) {
                    console.log("HTML Yüklendi, konum bekleniyor...")
                    mapPage.isWebLoaded = true;
                    mapPage.updateMapIfReady();
                } else if (loadRequest.status == WebLoadStatus.Failed) {
                    console.log("HATA: HTML dosyası bulunamadı!")
                }
            }
        }
        
        // Yükleme / Konum Kapalı Ekranı (Açık ve Koyu Tema Uyumlu)
        Container {
            id: loadingContainer
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            background: mapPage.isDark ? Color.create("#121212") : Color.White
            
            layout: DockLayout {}
            
            Container {
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                leftPadding: ui.du(4.0)
                rightPadding: ui.du(4.0)
                
                layout: StackLayout {
                    orientation: LayoutOrientation.TopToBottom
                }
                
                ActivityIndicator {
                    id: loadingIndicator
                    visible: !mapPage.isLocationOff
                    preferredWidth: ui.du(15.0)
                    preferredHeight: ui.du(15.0)
                    horizontalAlignment: HorizontalAlignment.Center
                }
                
                Label {
                    text: mapPage.statusText
                    topMargin: ui.du(2.0)
                    multiline: true
                    horizontalAlignment: HorizontalAlignment.Center
                    textStyle.textAlign: TextAlign.Center
                    textStyle.color: mapPage.isDark ? Color.White : Color.Black
                }

                Button {
                    visible: mapPage.isLocationOff
                    text: "Open Location Settings"
                    topMargin: ui.du(3.0)
                    horizontalAlignment: HorizontalAlignment.Center
                    onClicked: {
                        locationSession.openLocationSettings();
                    }
                }

                Button {
                    visible: mapPage.isLocationOff
                    text: "Retry"
                    topMargin: ui.du(1.5)
                    horizontalAlignment: HorizontalAlignment.Center
                    onClicked: {
                        mapPage.startLocationSearch();
                    }
                }
            }
        }
    }
}