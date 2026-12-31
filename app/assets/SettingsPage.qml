// SPDX-License-Identifier: MIT
import bb.cascades 1.4
import bb.system 1.2

// What is set once: the services, what comes from them, and the background sync.
Page {
    id: settingsPage
    signal choiceRequested()
    signal parentRequested()

    titleBar: TitleBar {
        title: qsTr("Settings")
    }
    attachedObjects: [
        SystemDialog {
            id: disconnectDialog
            property string service: ""
            function ask(which) {
                service = which;
                title = which == "ticktick" ? qsTr("Disconnect TickTick?")
                      : which == "notion" ? qsTr("Disconnect Notion?") : qsTr("Sign out of iCloud?");
                body = which == "icloud" ? qsTr("To connect again you need your Apple password and probably a code.")
                                         : qsTr("The token is removed from this phone. To connect again you have to enter one.");
                confirmButton.label = which == "icloud" ? qsTr("Sign out") : qsTr("Disconnect");
                show();
            }
            cancelButton.label: qsTr("Cancel")
            onFinished: {
                if (value != SystemUiResult.ConfirmButtonSelection)
                    return;
                if (service == "ticktick")
                    sync.clearToken();
                else if (service == "notion")
                    sync.clearNotionToken();
                else
                    sync.icloudSignOut();
            }
        }
    ]
    Container {
        // Always in view: the answer to the last thing done here (newest line of the log).
        Container {
            leftPadding: 20; rightPadding: 20; topPadding: 10
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            ActivityIndicator {
                running: sync.busy
                visible: sync.busy
                verticalAlignment: VerticalAlignment.Center
            }
            Label {
                text: sync.log.split("\n")[0]
                verticalAlignment: VerticalAlignment.Center
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
        }
        ScrollView {
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                Container {
                    leftPadding: 20; rightPadding: 20; topPadding: 20; bottomPadding: 20
                    Header {
                        topMargin: 40
                        title: qsTr("What to sync")
                    }
                    Label {
                        text: sync.connected ? qsTr("The lists and notebooks that come to the phone.") : qsTr("Connect a service below first.")
                        multiline: true
                    }
                    Button {
                        text: qsTr("Choose what to sync")
                        enabled: sync.connected && !sync.busy
                        onClicked: settingsPage.choiceRequested()
                    }
                    Header {
                        topMargin: 40
                        title: "TickTick"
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
                    Label {
                        visible: sync.hasToken
                        text: sync.writeBack ? qsTr("Send changes to TickTick: on") : qsTr("Send changes to TickTick: off")
                    }
                    Button {
                        visible: sync.hasToken
                        text: sync.writeBack ? qsTr("Stop sending changes") : qsTr("Send changes to TickTick")
                        enabled: sync.hasToken && !sync.busy
                        onClicked: { if (sync.writeBack) sync.disableWriteBack(); else sync.enableWriteBack(); }
                    }
                    Button {
                        visible: sync.hasToken
                        text: qsTr("Disconnect TickTick")
                        enabled: !sync.busy
                        onClicked: disconnectDialog.ask("ticktick")
                    }
                    Header {
                        topMargin: 40
                        title: "Notion"
                    }
                    Container {
                        visible: !sync.hasNotion
                        Label {
                            text: qsTr("Notion notes (optional), also with a free Notion account:\n1. On a computer, open app.notion.com/developers and choose Personal access tokens.\n2. Tap New token, allow the Notion API to read, update and insert content, then Create token.\n3. Send the token to yourself by e-mail, copy it here, and delete the e-mail.\nNothing has to be shared page by page. You choose next what comes to the phone.")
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
                        visible: sync.hasNotion && sync.notionParent != ""
                        text: qsTr("New notes go under: %1").arg(sync.notionParent)
                        multiline: true
                    }
                    Button {
                        visible: sync.hasNotion
                        text: qsTr("Notion page for new notes")
                        enabled: !sync.busy && sync.notionPages.length > 0
                        onClicked: settingsPage.parentRequested()
                    }
                    Label {
                        visible: sync.notionShared
                        text: qsTr("Is a Notion page missing? This token sees only pages shared with its connection (in Notion: ••• > Connections). A personal access token sees all your pages: disconnect Notion here and enter that one.")
                        multiline: true
                    }
                    Button {
                        visible: sync.hasNotion
                        text: qsTr("Disconnect Notion")
                        enabled: !sync.busy
                        onClicked: disconnectDialog.ask("notion")
                    }
                    Header {
                        topMargin: 40
                        title: "iCloud"
                    }
                    Label {
                        visible: sync.icloudMessage != ""
                        text: sync.icloudMessage
                        multiline: true
                    }
                    Container {
                        visible: !sync.hasIcloud && sync.icloud != "code"
                        Label {
                            text: qsTr("Apple Reminders and Notes (optional). Only new notes are sent to iCloud, nothing there is changed. Uses the same sign-in as icloud.com, not an official Apple interface. The password is not stored, so Apple asks for it again from time to time:")
                            multiline: true
                        }
                        TextField {
                            id: appleField
                            hintText: qsTr("Apple Account (e-mail address)")
                            inputMode: TextFieldInputMode.EmailAddress
                            text: sync.icloudAccount
                        }
                        TextField {
                            id: applePasswordField
                            hintText: qsTr("Password (not an app-specific one)")
                            inputMode: TextFieldInputMode.Password
                        }
                        Button {
                            text: qsTr("Sign in to iCloud")
                            enabled: !sync.busy
                            onClicked: { sync.icloudSignIn(appleField.text, applePasswordField.text); applePasswordField.text = "" }
                        }
                    }
                    Button {
                        visible: sync.hasIcloud
                        text: sync.icloudNotes ? qsTr("Leave out iCloud notes") : qsTr("Sync iCloud notes too")
                        enabled: !sync.busy
                        onClicked: sync.setIcloudNotes(!sync.icloudNotes)
                    }
                    Button {
                        visible: sync.icloud != ""
                        text: qsTr("Sign out of iCloud")
                        enabled: !sync.busy
                        onClicked: disconnectDialog.ask("icloud")
                    }
                    Header {
                        topMargin: 40
                        title: qsTr("Backup")
                    }
                    Label {
                        text: qsTr("Saves all tasks and notes of Remember in one text file, in case something gets lost. To read it, open Documents > SyncBerry backup in the File Manager.")
                        multiline: true
                    }
                    Button {
                        text: qsTr("Back up tasks and notes")
                        enabled: !sync.busy
                        onClicked: sync.saveRemember()
                    }
                    Header {
                        topMargin: 40
                        title: qsTr("Background sync")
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
                        text: sync.lastWake ? qsTr("Background program last started: %1").arg(sync.lastWake)
                                            : qsTr("The background program has not started yet.")
                        multiline: true
                    }
                }
        }
    }
}
