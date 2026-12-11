import bb.cascades 1.2

Page {
    titleBar: TitleBar { title: "Remember Sync" }
    actions: [
        ActionItem {
            title: "Szinkron"
            ActionBar.placement: ActionBarPlacement.OnBar
            enabled: sync.hasToken && !sync.busy
            onTriggered: sync.syncNow()
        },
        ActionItem {
            title: "Napló másolása"
            ActionBar.placement: ActionBarPlacement.InOverflow
            onTriggered: sync.copyLog()
        },
        ActionItem {
            title: "Token törlése"
            ActionBar.placement: ActionBarPlacement.InOverflow
            enabled: sync.hasToken
            onTriggered: sync.clearToken()
        }
    ]
    ScrollView {
        Container {
            topPadding: 20; leftPadding: 20; rightPadding: 20; bottomPadding: 20
            Label {
                text: "TickTick → Remember (egyirányú, v0.1)"
                textStyle.base: SystemDefaults.TextStyles.SubtitleText
            }
            Container {
                visible: !sync.hasToken
                Label {
                    text: "TickTick API token (web: Beállítások > Fiók > API Token):"
                    multiline: true
                }
                TextField {
                    id: tokenField
                    hintText: "tp_..."
                    inputMode: TextFieldInputMode.Password
                }
                Button {
                    text: "Token mentése"
                    onClicked: { sync.setToken(tokenField.text); tokenField.text = "" }
                }
            }
            Label {
                text: sync.busy ? "Szinkronizálás folyamatban..."
                                : (sync.lastSync ? "Utolsó szinkron: " + sync.lastSync : "Még nem volt szinkron.")
            }
            ActivityIndicator { running: sync.busy; visible: sync.busy }
            Label {
                text: sync.log
                multiline: true
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
        }
    }
}
