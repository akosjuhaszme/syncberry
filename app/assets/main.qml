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
        ComponentDefinition {
            id: settingsPageDefinition
            source: "asset:///SettingsPage.qml"
        },
        SystemListDialog {
            id: parentDialog
            title: qsTr("New Notion notes go to")
            selectionMode: ListSelectionMode.Single
            // Databases and pages, as of the last sync.
            function choose() {
                clearList();
                for (var i = 0; i < sync.notionPages.length; i++)
                    appendItem(sync.notionPages[i], true, i == sync.notionPlaceIndex);
                show();
            }
            onFinished: {
                if (value == SystemUiResult.ConfirmButtonSelection && selectedIndices.length > 0)
                    sync.setNotionParent(selectedIndices[0]);
            }
        }
    ]
    onPopTransitionEnded: {
        page.destroy();
        if (sync.icloud == "code" && nav.top == mainPage)
            codeBox.focusField();
    }

    // The code field is on the first page: go there from Settings when Apple asks for the code.
    property string icloudState: sync.icloud
    onIcloudStateChanged: if (ready && icloudState == "code") backToStart()
    function backToStart() {
        if (nav.top != mainPage)
            nav.navigateTo(mainPage);
    }
    function openSettings() {
        var page = settingsPageDefinition.createObject();
        page.choiceRequested.connect(nav.openChoice);
        page.parentRequested.connect(parentDialog.choose);
        nav.push(page);
    }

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
    function mainAction() {
        if (sync.icloud == "code")
            codeBox.submit();
        else if (sync.mustChoose)
            openChoice();
        else
            sync.syncNow();
    }
    function choiceSaved() {
        backToStart(); // the first page shows how the sync goes
        sync.syncNow();
    }

    // BB10 application menu (swipe down from the top).
    Menu.definition: MenuDefinition {
        helpAction: HelpActionItem {
            title: qsTr("About")
            onTriggered: {
                var about = aboutPageDefinition.createObject();
                about.navPane = nav;
                nav.push(about);
            }
        }
        settingsAction: SettingsActionItem {
            title: qsTr("Settings")
            onTriggered: nav.openSettings()
        }
    }

    // Status and what waits for an answer. Everything that is set once is in Settings.
    Page {
        id: mainPage
        titleBar: TitleBar { title: "SyncBerry" }
        // The letters of the phone's own apps. They do not fire while a text field has focus.
        shortcuts: [
            Shortcut { key: "r"; onTriggered: if ((sync.connected || sync.icloud == "code") && !sync.busy) nav.mainAction() },
            Shortcut { key: "t"; onTriggered: scroller.scrollToPoint(0, 0, ScrollAnimation.Smooth) },
            Shortcut { key: "b"; onTriggered: scroller.scrollToPoint(0, 100000, ScrollAnimation.Smooth) }
        ]
        actions: [
            ActionItem {
                // While Apple waits for the code, the one button on the bar sends it.
                // A service without a choice would be left out silently, so that comes first too.
                title: sync.icloud == "code" ? qsTr("Finish sign-in") : sync.mustChoose ? qsTr("Choose what to sync") : qsTr("Sync")
                imageSource: "asset:///images/ic_sync.png"
                ActionBar.placement: ActionBarPlacement.Signature
                enabled: (sync.connected || sync.icloud == "code") && !sync.busy
                onTriggered: nav.mainAction()
            },
            ActionItem {
                // Also in the app menu, but not everybody finds that one.
                title: qsTr("Settings")
                imageSource: "asset:///images/ic_settings.png"
                ActionBar.placement: ActionBarPlacement.OnBar
                onTriggered: nav.openSettings()
            },
            ActionItem {
                title: qsTr("Bring back entries deleted here")
                imageSource: "asset:///images/ic_restore.png"
                ActionBar.placement: ActionBarPlacement.InOverflow
                enabled: !sync.busy
                onTriggered: sync.restoreDeleted()
            },
            ActionItem {
                title: qsTr("Copy log")
                imageSource: "asset:///images/ic_copy.png"
                ActionBar.placement: ActionBarPlacement.InOverflow
                onTriggered: sync.copyLog()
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
                    visible: sync.mustChoose
                    horizontalAlignment: HorizontalAlignment.Fill
                    topPadding: 20; leftPadding: 20; rightPadding: 20; bottomPadding: 20
                    background: Color.create("#cc3300")
                    Label {
                        text: qsTr("%1: connected, but nothing is synced yet. First choose what should come to the phone.").arg(sync.waitingFor)
                        multiline: true
                        textStyle.color: Color.White
                    }
                    Button {
                        text: qsTr("Choose what to sync")
                        enabled: !sync.busy
                        onClicked: nav.openChoice()
                    }
                }
                Container {
                    visible: !sync.connected && sync.icloud != "code"
                    Label {
                        text: qsTr("Nothing is connected yet. Connect TickTick, Notion or iCloud in Settings.")
                        multiline: true
                    }
                    Button {
                        text: qsTr("Open Settings")
                        onClicked: nav.openSettings()
                    }
                }
                Container {
                    id: codeBox
                    function submit() { sync.icloudSubmitCode(appleCodeField.text); appleCodeField.text = "" }
                    visible: sync.icloud == "code"
                    function focusField() { appleCodeField.requestFocus() }
                    onVisibleChanged: if (visible) focusField()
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
                    visible: (sync.notionNeedsParent || sync.notionAskPlace) && sync.notionPages.length > 0
                    text: qsTr("Choose where new Notion notes go")
                    enabled: !sync.busy
                    onClicked: parentDialog.choose()
                }
                Label {
                    visible: (sync.hasNotion && !sync.notionWaits) || (sync.hasIcloud && sync.icloudNotes)
                    text: (!sync.hasNotion || sync.notionWaits ? ""
                           : sync.notionFolder != "" ? qsTr("Your Notion notes are in Remember under Notes, in the folder \"%1\". What you add there goes to Notion with the next sync%2.").arg(sync.notionFolder).arg(sync.notionPlace != "" ? qsTr(", to \"%1\"").arg(sync.notionPlace) : "")
                           : qsTr("Your Notion notes come to Remember under Notes. To send a new one there, write #notion in it."))
                        + (sync.hasNotion && !sync.notionWaits && sync.hasIcloud && sync.icloudNotes ? "\n" : "")
                        + (!(sync.hasIcloud && sync.icloudNotes) ? ""
                           : sync.icloudFolder != "" ? qsTr("Your Apple notes are under Notes in the folder \"%1\". What you add there goes to iCloud with the next sync.").arg(sync.icloudFolder)
                           : qsTr("Your Apple notes come to Remember under Notes. To send a new one to iCloud, write #icloud in it."))
                    multiline: true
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
