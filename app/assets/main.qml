import bb.cascades 1.2

Page {
    titleBar: TitleBar { title: "SyncBerry" }
    actions: [
        ActionItem {
            title: "Szinkron"
            ActionBar.placement: ActionBarPlacement.OnBar
            enabled: sync.hasToken && !sync.busy
            onTriggered: sync.syncNow()
        },
        ActionItem {
            title: "Címkepróba (csak olvas)"
            ActionBar.placement: ActionBarPlacement.InOverflow
            enabled: !sync.busy
            onTriggered: sync.tagProbe()
        },
        ActionItem {
            title: "Telefonon töröltek visszahozása"
            ActionBar.placement: ActionBarPlacement.InOverflow
            enabled: !sync.busy
            onTriggered: sync.restoreDeleted()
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
                text: "TickTick ↔ Remember"
                multiline: true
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
                text: sync.writeBack ? "Visszaírás a TickTickbe: bekapcsolva" : "Visszaírás a TickTickbe: kikapcsolva"
            }
            Button {
                text: sync.writeBack ? "Visszaírás kikapcsolása" : "Visszaírás bekapcsolása"
                enabled: sync.hasToken && !sync.busy
                onClicked: { if (sync.writeBack) sync.disableWriteBack(); else sync.enableWriteBack(); }
            }
            Label {
                text: background.minutes > 0 ? "Háttérszinkron: " + background.minutes + " percenként" : "Háttérszinkron: kikapcsolva"
            }
            Button {
                text: "Gyakoriság váltása (15 / 30 / 60 perc / ki)"
                onClicked: background.next()
            }
            Button {
                text: "Háttérprogram próbája most"
                onClicked: background.tryNow()
            }
            Button {
                visible: sync.pending > 0
                text: "Változások elküldése: " + sync.pending
                enabled: !sync.busy
                onClicked: sync.sendPending()
            }
            Label {
                text: sync.busy ? "Szinkronizálás folyamatban..."
                                : (sync.lastSync ? "Utolsó szinkron: " + sync.lastSync : "Még nem volt szinkron.")
            }
            Label {
                text: sync.lastWake ? "A háttérprogram utoljára elindult: " + sync.lastWake
                                    : "A háttérprogram még nem indult el."
                multiline: true
            }
            Label {
                text: sync.lastBackground ? "Utolsó háttérszinkron: " + sync.lastBackground
                                          : "Háttérszinkron még nem futott."
                multiline: true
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
