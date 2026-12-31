// SPDX-License-Identifier: MIT
import bb.cascades 1.4

Page {
    id: choicePage
    signal saved()

    property bool busy: sync.busy
    property bool loading: false
    // For the button: a binding does not notice that sections.count() changed, so up to 0.16.0
    // the button stayed disabled for good.
    property bool filled: false
    onBusyChanged: if (!busy && loading) fill()

    function fill() {
        loading = false;
        sections.removeAll();
        var list = sync.choices();
        for (var i = 0; i < list.length; i++) {
            var section = sectionDefinition.createObject();
            section.kind = list[i].kind;
            section.name = list[i].name;
            section.automatic = list[i].automatic;
            section.fill(list[i].items);
            sections.add(section);
        }
        filled = list.length > 0;
    }
    function save() {
        for (var i = 0; i < sections.count(); i++)
            sync.saveChoice(sections.at(i).kind, sections.at(i).automatic, sections.at(i).chosen());
        saved();
    }

    titleBar: TitleBar {
        title: qsTr("Choose what to sync")
    }
    actions: [
        ActionItem {
            title: qsTr("Save and sync")
            imageSource: "asset:///images/ic_sync.png"
            ActionBar.placement: ActionBarPlacement.OnBar
            enabled: !sync.busy && choicePage.filled
            onTriggered: choicePage.save()
        }
    ]
    attachedObjects: [
        ComponentDefinition {
            id: sectionDefinition
            source: "asset:///ChoiceSection.qml"
        }
    ]
    onCreationCompleted: load()
    function load() {
        filled = false;
        loading = true;
        sync.loadLists();
        if (!sync.busy) // could not start
            fill();
    }

    ScrollView {
        Container {
            Container {
                leftPadding: 20
                rightPadding: 20
                topPadding: 20
                Label {
                    text: qsTr("What has no check mark is taken off the phone, but stays in the service.")
                    multiline: true
                }
                ActivityIndicator {
                    running: choicePage.loading
                    visible: choicePage.loading
                    preferredWidth: 100
                    horizontalAlignment: HorizontalAlignment.Center
                }
                Label {
                    visible: choicePage.loading
                    text: qsTr("Loading your lists...")
                }
                Label {
                    visible: sync.listsMessage != ""
                    text: sync.listsMessage
                    multiline: true
                }
                Button {
                    visible: sync.listsMessage != ""
                    text: qsTr("Try again")
                    enabled: !sync.busy && !choicePage.loading
                    onClicked: choicePage.load()
                }
                Label {
                    text: qsTr("Then tap Save and sync at the bottom.")
                    multiline: true
                }
            }
            Container {
                id: sections
                topMargin: 20
                horizontalAlignment: HorizontalAlignment.Fill
            }
        }
    }
}
