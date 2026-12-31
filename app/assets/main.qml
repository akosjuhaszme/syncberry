// SPDX-License-Identifier: MIT
import bb.cascades 1.4
import bb.system 1.2

NavigationPane {
    id: nav

    attachedObjects: [
        ComponentDefinition {
            id: aboutPageDefinition
            source: "asset:///AboutPage.qml"
        },
        ComponentDefinition {
            id: choicePageDefinition
            source: "asset:///ChoicePage.qml"
        },
        SystemListDialog {
            id: parentDialog
            title: qsTr("New notes go under this Notion page")
            selectionMode: ListSelectionMode.Single
            // Titles of the pages shared with the connection, as of the last sync.
            function choose() {
                clearList();
                for (var i = 0; i < sync.notionPages.length; i++)
                    appendItem(sync.notionPages[i], true, sync.notionPages[i] == sync.notionParent);
                show();
            }
            onFinished: {
                if (value == SystemUiResult.ConfirmButtonSelection && selectedIndices.length > 0)
                    sync.setNotionParent(selectedIndices[0]);
            }
        }
    ]
    onPopTransitionEnded: page.destroy()

    // Right after connecting a service, before anything of it is brought to the phone.
    property bool ready: false
    property bool mustChoose: sync.mustChoose
    onMustChooseChanged: if (ready && mustChoose) openChoice()
    onCreationCompleted: ready = true
    function openChoice() {
        var page = choicePageDefinition.createObject();
        page.saved.connect(nav.choiceSaved);
        nav.push(page);
    }
    function choiceSaved() {
        nav.pop();
        sync.syncNow();
    }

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
            Shortcut { key: "r"; onTriggered: if (sync.connected && !sync.busy) sync.syncNow() },
            Shortcut { key: "t"; onTriggered: scroller.scrollToPoint(0, 0, ScrollAnimation.Smooth) },
            Shortcut { key: "b"; onTriggered: scroller.scrollToPoint(0, 100000, ScrollAnimation.Smooth) }
        ]
        actions: [
            ActionItem {
                // While Apple waits for the code, the one button on the bar sends it.
                title: sync.icloud == "code" ? qsTr("Finish sign-in") : qsTr("Sync")
                ActionBar.placement: ActionBarPlacement.OnBar
                enabled: (sync.connected || sync.icloud == "code") && !sync.busy
                onTriggered: { if (sync.icloud == "code") codeBox.submit(); else sync.syncNow(); }
            },
            ActionItem {
                title: qsTr("Choose what to sync")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.connected && !sync.busy
                onTriggered: nav.openChoice()
            },
            ActionItem {
                title: qsTr("Bring back entries deleted here")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: !sync.busy
                onTriggered: sync.restoreDeleted()
            },
            ActionItem {
                title: qsTr("Save a copy of Remember")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: !sync.busy
                onTriggered: sync.saveRemember()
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
                title: qsTr("Notion page for new notes")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.hasNotion && !sync.busy && sync.notionPages.length > 0
                onTriggered: parentDialog.choose()
            },
            ActionItem {
                title: qsTr("Remove Notion token")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.hasNotion && !sync.busy
                onTriggered: sync.clearNotionToken()
            },
            ActionItem {
                title: sync.icloudNotes ? qsTr("iCloud: leave out notes") : qsTr("iCloud: sync notes too")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.hasIcloud && !sync.busy
                onTriggered: sync.setIcloudNotes(!sync.icloudNotes)
            },
            ActionItem {
                title: qsTr("Sign out of iCloud")
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: sync.icloud != "" && !sync.busy
                onTriggered: sync.icloudSignOut()
            }
        ]
        ScrollView {
            id: scroller
            Container {
                topPadding: 20; leftPadding: 20; rightPadding: 20; bottomPadding: 20
                Label {
                    text: "TickTick ↔ Remember" + (sync.hasNotion ? " ↔ Notion" : "") + (sync.hasIcloud ? "\niCloud → Remember (new notes ↔)" : "")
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
                Container {
                    id: codeBox
                    function submit() { sync.icloudSubmitCode(appleCodeField.text); appleCodeField.text = "" }
                    visible: sync.icloud == "code"
                    onVisibleChanged: if (visible) appleCodeField.requestFocus()
                    Label {
                        text: qsTr("One more step: allow the sign-in on your iPhone, iPad or Mac, type the six-digit code it shows here, then tap Finish sign-in. Do not close SyncBerry until then:")
                        multiline: true
                    }
                    TextField {
                        id: appleCodeField
                        hintText: qsTr("Six-digit code")
                        inputMode: TextFieldInputMode.NumbersAndPunctuation
                        input.submitKey: SubmitKey.Submit
                        input.onSubmitted: codeBox.submit()
                    }
                    Button {
                        text: qsTr("Finish sign-in")
                        enabled: !sync.busy
                        onClicked: codeBox.submit()
                    }
                    Button {
                        text: qsTr("No code? Get a text message")
                        enabled: !sync.busy
                        onClicked: sync.icloudSendSms()
                    }
                    Button {
                        text: qsTr("Cancel")
                        enabled: !sync.busy
                        onClicked: sync.icloudSignOut()
                    }
                }
                Label {
                    visible: sync.icloudMessage != ""
                    text: "iCloud: " + sync.icloudMessage
                    multiline: true
                }
                Button {
                    visible: sync.mustChoose
                    text: qsTr("Choose what to sync")
                    enabled: !sync.busy
                    onClicked: nav.openChoice()
                }
                Label {
                    visible: sync.notionShared
                    text: qsTr("Is a Notion page missing? This token sees only pages shared with its connection (in Notion: ••• > Connections). A personal access token sees all your pages: remove this token in the menu and enter that one.")
                    multiline: true
                }
                Button {
                    visible: sync.notionNeedsParent && sync.notionPages.length > 0
                    text: qsTr("Choose the Notion page for new notes")
                    enabled: !sync.busy
                    onClicked: parentDialog.choose()
                }
                Label {
                    visible: sync.hasNotion || sync.hasIcloud
                    text: qsTr("To write a new note, add an entry in Remember to the folder \"New note → Notion\" or \"New note → iCloud\".")
                    multiline: true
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
