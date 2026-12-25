// SPDX-License-Identifier: MIT
import bb.cascades 1.4

NavigationPane {
    id: nav

    attachedObjects: [
        ComponentDefinition {
            id: aboutPageDefinition
            source: "asset:///AboutPage.qml"
        }
    ]
    onPopTransitionEnded: page.destroy()

    // BB10 application menu (swipe down from the top).
    Menu.definition: MenuDefinition {
        helpAction: HelpActionItem {
            title: qsTr("About")
            onTriggered: nav.push(aboutPageDefinition.createObject())
        }
    }

    Page {
        titleBar: TitleBar { title: "SyncBerry" }
        // The letters of the phone's own apps. They do not fire while a text field has focus.
        shortcuts: [
            Shortcut { key: "r"; onTriggered: if ((sync.hasToken || sync.hasNotion) && !sync.busy) sync.syncNow() },
            Shortcut { key: "t"; onTriggered: scroller.scrollToPoint(0, 0, ScrollAnimation.Smooth) },
            Shortcut { key: "b"; onTriggered: scroller.scrollToPoint(0, 100000, ScrollAnimation.Smooth) }
        ]
        actions: [
            ActionItem {
                title: qsTr("Sync")
                ActionBar.placement: ActionBarPlacement.OnBar
                enabled: (sync.hasToken || sync.hasNotion) && !sync.busy
                onTriggered: sync.syncNow()
            },
            ActionItem {
                title: qsTr("Bring back entries deleted here")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: !sync.busy
                onTriggered: sync.restoreDeleted()
            },
            ActionItem {
                title: qsTr("Copy log")
                ActionBar.placement: ActionBarPlacement.InOverflow
                onTriggered: sync.copyLog()
            },
            ActionItem {
                title: qsTr("Remove TickTick token")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.hasToken
                onTriggered: sync.clearToken()
            },
            ActionItem {
                title: qsTr("Remove Notion token")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.hasNotion && !sync.busy
                onTriggered: sync.clearNotionToken()
            }
        ]
        ScrollView {
            id: scroller
            Container {
                topPadding: 20; leftPadding: 20; rightPadding: 20; bottomPadding: 20
                Label {
                    text: sync.hasNotion ? "TickTick ↔ Remember ↔ Notion" : "TickTick ↔ Remember"
                    multiline: true
                    textStyle.base: SystemDefaults.TextStyles.SubtitleText
                }
                Container {
                    visible: !sync.hasToken
                    Label {
                        text: qsTr("TickTick API token (web: Settings > Account > API Token):")
                        multiline: true
                    }
                    TextField {
                        id: tokenField
                        hintText: "tp_..."
                        inputMode: TextFieldInputMode.Password
                    }
                    Button {
                        text: qsTr("Save TickTick token")
                        onClicked: { sync.setToken(tokenField.text); tokenField.text = "" }
                    }
                }
                Container {
                    visible: !sync.hasNotion
                    Label {
                        text: qsTr("Notion notes (optional). Create an internal connection at app.notion.com/developers/connections, share your pages with it, and enter its API token. With only \"Read content\" allowed there, notes edited on the phone are not sent to Notion:")
                        multiline: true
                    }
                    TextField {
                        id: notionField
                        hintText: "ntn_..."
                        inputMode: TextFieldInputMode.Password
                    }
                    Button {
                        text: qsTr("Save Notion token")
                        onClicked: { sync.setNotionToken(notionField.text); notionField.text = "" }
                    }
                }
                Label {
                    text: sync.writeBack ? qsTr("Send changes to TickTick: on") : qsTr("Send changes to TickTick: off")
                }
                Button {
                    text: sync.writeBack ? qsTr("Stop sending changes") : qsTr("Send changes to TickTick")
                    enabled: sync.hasToken && !sync.busy
                    onClicked: { if (sync.writeBack) sync.disableWriteBack(); else sync.enableWriteBack(); }
                }
                Label {
                    text: background.minutes > 0 ? qsTr("Background sync: every %1 minutes").arg(background.minutes)
                                                 : qsTr("Background sync: off")
                }
                Button {
                    text: qsTr("Change interval (15 / 30 / 60 min / off)")
                    onClicked: background.next()
                }
                Button {
                    text: qsTr("Test background program")
                    onClicked: background.tryNow()
                }
                Label {
                    visible: sync.pending > 0
                    text: qsTr("Waiting for your approval:") + "\n" + sync.pendingList
                    multiline: true
                }
                Button {
                    visible: sync.pending > 0
                    text: qsTr("Approve changes: %1").arg(sync.pending)
                    enabled: !sync.busy
                    onClicked: sync.sendPending()
                }
                Label {
                    text: sync.busy ? qsTr("Syncing...")
                                    : (sync.lastSync ? qsTr("Last sync: %1").arg(sync.lastSync) : qsTr("Not synced yet."))
                }
                Label {
                    text: sync.lastWake ? qsTr("Background program last started: %1").arg(sync.lastWake)
                                        : qsTr("The background program has not started yet.")
                    multiline: true
                }
                Label {
                    text: sync.lastBackground ? qsTr("Last background sync: %1").arg(sync.lastBackground)
                                              : qsTr("No background sync yet.")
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
}
