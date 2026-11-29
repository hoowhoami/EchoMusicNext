pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Theme

Rectangle {
    id: details
    required property AccountService account
    readonly property real contentPadding: Window.window && Window.window.width <= 600 ? 16 : 24
    implicitHeight: body.implicitHeight + contentPadding * 2
    color: Theme.mutedSurface
    radius: Theme.cardRadius
    ColumnLayout {
        id: body
        width: parent.width - details.contentPadding * 2
        x: details.contentPadding
        y: details.contentPadding
        spacing: 24
        // Personal facts and optional student details stay separate from the growth summary.
        // On narrow layouts, location spans the basics row.
        Repeater {
            model: [[
                    {
                        label: qsTr("用户 ID"),
                        value: String(details.account.userId)
                    },
                    {
                        label: qsTr("性别"),
                        value: details.account.genderLabel
                    },
                    {
                        label: qsTr("所在地区"),
                        value: details.account.location
                    }
                ], [
                    {
                        label: qsTr("学生学校"),
                        value: details.account.studentSchool
                    },
                    {
                        label: qsTr("学生认证到期"),
                        value: details.account.studentExpiry
                    }
                ].filter(item => item.value.length > 0)]
            delegate: GridLayout {
                id: group
                required property var modelData
                required property int index
                objectName: "profileAccountGroup" + index
                visible: modelData.length > 0
                Layout.fillWidth: true
                uniformCellWidths: true
                columns: body.width <= 360 && index > 0 ? 1 : body.width <= 440 ? 2 : 3
                columnSpacing: 24
                rowSpacing: 18
                Repeater {
                    model: group.modelData
                    delegate: ColumnLayout {
                        id: detail
                        required property var modelData
                        required property int index
                        objectName: "profileAccountField"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.columnSpan: group.index === 0 && index === 2 && group.columns === 2 ? 2 : 1
                        spacing: 8
                        Label {
                            objectName: "profileAccountFieldLabel"
                            text: detail.modelData.label
                            color: Theme.secondaryText
                            font: Theme.font(12, Theme.regularWeight)
                            lineHeightMode: Text.FixedHeight
                            lineHeight: 18
                        }
                        Label {
                            Layout.fillWidth: true
                            text: detail.modelData.value
                            color: Theme.text
                            font: Theme.font(13, Theme.mediumWeight)
                            wrapMode: Text.WrapAnywhere
                            lineHeightMode: Text.FixedHeight
                            lineHeight: 19.5
                        }
                    }
                }
                // CSS retains the third track even when a group has two cells.
                Repeater {
                    model: Math.max(0, group.columns - group.modelData.length)
                    delegate: Item {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                    }
                }
            }
        }
    }
}
