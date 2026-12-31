import bb.cascades 1.4

Page {
    id: chatInfoPage
    property string chatID: ""
    property string accountID: ""
    
    function onAvatarDownloaded(id, localUrl) {
        console.log("ID: " + id);
        console.log("localUrl: " + localUrl);
        
        var count = participantsModel.size();
        
        for (var i = 0; i < count; i++) {
            var currentData = participantsModel.data([i]);
            
            var targetId = currentData.id ? currentData.id.toString() : "";
            var phoneNum = currentData.phoneNumber ? currentData.phoneNumber.toString() : "";
            
            // '+' işaretini güvenli bir şekilde substring ile temizleyelim
            var cleanPhone = phoneNum;
            if (cleanPhone.charAt(0) === "+") {
                cleanPhone = cleanPhone.substring(1);
            }
            
            // ID eşleşme kontrolü (Tam eşleşme veya ID'nin içinde geçme durumu)
            var isMatch = false;
            
            if (targetId === id || cleanPhone === id) {
                isMatch = true;
            } else if (targetId.indexOf(id) !== -1 || id.indexOf(targetId) !== -1) {
                isMatch = true;
            }
            
            if (isMatch) {
                // Verideki imgURL alanını güncelliyoruz
                currentData.imgURL = localUrl;
                
                // ArrayDataModel replace fonksiyonu index olarak tamsayı veya indexPath alabilir. 
                // Cascades'te replace(index, value) şeklinde kullanılır:
                participantsModel.replace(i, currentData);
                
                console.log("ArrayDataModel içinde avatar başarıyla güncellendi, satır Index:", i, "ID:", id);
                return;
            }
        }
        console.log("Avatar indirildi ancak modelde eşleşen ID bulunamadı:", id);
    }
    
    titleBar: TitleBar {
        title: "Chat info"
        scrollBehavior: TitleBarScrollBehavior.Sticky
    }
    
    onChatIDChanged: {
        console.log("[QML DEBUG] chatID değişti, güncel ID:", chatID);
        if (chatID !== "") {
            var resultList = dat.getChatParticipants(chatID, accountID);
            console.log("[QML DEBUG] C++'tan dönen liste eleman sayısı:", resultList.length);
            
            // Modeli güncelliyoruz
            participantsModel.clear();
            if (resultList.length > 0) {
                members.text=resultList.length+" Members";
                participantsModel.append(resultList);
            }
        }
    }
    
    onCreationCompleted: {
        dat.avatarDownloaded.connect(onAvatarDownloaded);
    }
    
    function cleanup() {
        console.log("Contacts page cleaning up connections...");
        try {
            dat.avatarDownloaded.disconnect(onAvatarDownloaded);
        } catch (e) {}
    }
    
    Container {
        layout: StackLayout {}
        topPadding: ui.sdu(2.0); leftPadding: ui.sdu(2.0); rightPadding: ui.sdu(2.0)
        
        Label {
            id: members
            text: "Members"
        }
        Divider {
            
        }
        
        ListView {
            id: participantsListView
            //topMargin: ui.sdu(2.0)
            bottomPadding: ui.sdu(2.0)
            dataModel: ArrayDataModel {
                id: participantsModel
            }
            
            listItemComponents: [
                ListItemComponent {
                    type: ""
                    StandardListItem {
                        id: participantItem
                        title: ListItemData.fullName ? ListItemData.fullName : "Bilinmeyen"
                        description: ListItemData.phoneNumber ? ListItemData.phoneNumber : ""
                        
                        // Eğer isAdmin true ise sağ tarafta "Admin" yazdırıyoruz
                        status: ListItemData.isAdmin === true ? "Admin" : ""
                        
                        imageSource: {
                            if (ListItemData.imgURL && ListItemData.imgURL !== "") {
                                return ListItemData.imgURL;
                            }
                            return "asset:///images/ic_contact.png";
                        }
                    }
                }
            ]
        }
    }
}