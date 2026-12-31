// SPDX-License-Identifier: MIT
import bb.cascades 1.4

// The lists of one service with a check mark each, filled by ChoicePage.qml.
Container {
    id: section
    property string kind
    property string name
    property alias automatic: automaticToggle.checked

    function fill(items) {
        for (var i = 0; i < items.length; i++) {
            var box = rowDefinition.createObject();
            box.key = items[i].id;
            box.text = items[i].name;
            box.checked = items[i].on;
            rows.add(box);
        }
    }
    function chosen() {
        var ids = [];
        for (var i = 0; i < rows.count(); i++)
            if (rows.at(i).checked)
                ids.push(rows.at(i).key);
        return ids.join("\n");
    }
    function setAll(on) {
        for (var i = 0; i < rows.count(); i++)
            rows.at(i).checked = on;
    }

    horizontalAlignment: HorizontalAlignment.Fill
    bottomMargin: 40
    attachedObjects: [
        ComponentDefinition {
            id: rowDefinition
            CheckBox {
                property string key
                horizontalAlignment: HorizontalAlignment.Fill
            }
        }
    ]
    Header {
        title: section.name
    }
    Container {
        leftPadding: 20
        rightPadding: 20
        topPadding: 20
        horizontalAlignment: HorizontalAlignment.Fill
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            Label {
                text: qsTr("Sync new ones too")
                verticalAlignment: VerticalAlignment.Center
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            }
            ToggleButton {
                id: automaticToggle
            }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            Button {
                text: qsTr("All")
                onClicked: section.setAll(true)
            }
            Button {
                text: qsTr("None")
                onClicked: section.setAll(false)
            }
        }
        Container {
            id: rows
            topMargin: 20
            horizontalAlignment: HorizontalAlignment.Fill
        }
    }
}
