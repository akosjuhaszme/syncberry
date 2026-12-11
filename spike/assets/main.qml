import bb.cascades 1.2

Page {
    Container {
        topPadding: 20; leftPadding: 20; rightPadding: 20
        Label {
            text: "Remember (Notebook API) próba"
            textStyle.base: SystemDefaults.TextStyles.TitleText
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            Button { text: "1. Lista"; onClicked: tester.listNotebooks() }
            Button { text: "2. Írás"; onClicked: tester.createTestData() }
            Button { text: "3. Változás"; onClicked: tester.showRevision() }
        }
        Button { text: "Másolás vágólapra"; onClicked: tester.copyLog() }
        ScrollView {
            Label {
                text: tester.log
                multiline: true
                textStyle.fontFamily: "Monospace"
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
        }
    }
}
