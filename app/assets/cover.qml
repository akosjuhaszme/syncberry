// SPDX-License-Identifier: MIT
// Active Frame: what the minimised app shows on the home screen.
// The Passport has two sizes and wants a MultiCover with one cover for each.
import bb.cascades 1.4

MultiCover {
    SceneCover {
        MultiCover.level: CoverDetailLevel.High
        content: Container {
            background: Color.create("#24304a")
            leftPadding: 20
            rightPadding: 20
            topPadding: 16
            Label {
                text: "SyncBerry"
                textStyle.color: Color.White
                textStyle.base: SystemDefaults.TextStyles.TitleText
            }
            Label {
                text: sync.busy ? qsTr("Syncing...") : (sync.lastSync ? qsTr("Last sync: %1").arg(sync.lastSync) : qsTr("Not synced yet."))
                multiline: true
                textStyle.color: Color.create("#c6d0de")
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
            Label {
                visible: sync.lastBackground != ""
                text: qsTr("Background: %1").arg(sync.lastBackground)
                multiline: true
                textStyle.color: Color.create("#c6d0de")
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
            Label {
                visible: sync.pending > 0
                text: qsTr("Waiting for your approval: %1").arg(sync.pending)
                multiline: true
                textStyle.color: Color.White
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
        }
    }
    SceneCover {
        MultiCover.level: CoverDetailLevel.Medium
        content: Container {
            background: Color.create("#24304a")
            leftPadding: 16
            rightPadding: 16
            topPadding: 8
            Label {
                text: sync.pending > 0 ? qsTr("Approve: %1").arg(sync.pending) : "SyncBerry"
                textStyle.color: Color.White
                textStyle.base: SystemDefaults.TextStyles.BodyText
            }
            Label {
                text: sync.busy ? qsTr("Syncing...") : (sync.lastSync ? sync.lastSync : qsTr("Not synced yet."))
                textStyle.color: Color.create("#c6d0de")
                textStyle.base: SystemDefaults.TextStyles.SmallText
            }
        }
    }
}
