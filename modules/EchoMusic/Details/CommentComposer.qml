pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoInputBackground {
    id: root
    required property CommentsController controller
    property bool compact: false
    property string label: qsTr("发表评论")
    readonly property int characterCount: Array.from(editor.text).length
    implicitHeight: row.implicitHeight + 20 + (strip.visible ? 62 : 0)
    radius: Theme.cardRadius
    baseColor: Theme.elevated
    focused: editor.activeFocus
    EchoDashedFrame {
        anchors.fill: parent
        solid: true
        strokeColor: Theme.border
        radius: Theme.cardRadius
    }
    EchoFileDialogLoader {
        id: picker
        hostItem: root
        sourceComponent: Component {
            EchoFileDialog {
                title: qsTr("选择评论图片")
                fileMode: EchoFileDialog.OpenFiles
                nameFilters: [qsTr("图片 (*.jpg *.jpeg *.png *.webp)")]
                onAccepted: root.controller.addImages(selectedFiles)
            }
        }
    }
    Connections {
        target: root.controller
        function onScopeReset(): void {
            picker.close();
        }
    }
    RowLayout {
        id: strip
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 10
        height: 54
        visible: root.controller.imagePreviews.length > 0
        ListView {
            id: previews
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            orientation: ListView.Horizontal
            spacing: 6
            model: root.controller.imagePreviews
            delegate: Item {
                id: preview
                required property int index
                required property string modelData
                width: 54
                height: 54
                EchoCover {
                    anchors.fill: parent
                    objectName: "commentDraftThumbnail"
                    source: preview.modelData
                    placeholderGlyph: "photo"
                    cornerRadius: Theme.itemRadius
                }
                EchoIconButton {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    implicitWidth: 24
                    implicitHeight: 24
                    padding: 5
                    glyph: "x"
                    text: qsTr("移除图片")
                    background: Rectangle {
                        radius: width / 2
                        color: Theme.elevated
                    }
                    enabled: !root.controller.busy
                    onClicked: root.controller.removeImage(preview.index)
                }
            }
        }
        Label {
            text: previews.count + " / 9"
            font: Theme.font(12, Theme.regularWeight)
            color: Theme.secondaryText
        }
    }
    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 10
        anchors.topMargin: strip.visible ? 72 : 10
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 12
        EchoTextArea {
            id: editor
            EchoInputFocus.boundary: root
            objectName: "commentDraft"
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignBottom
            Layout.preferredHeight: Math.min(112, Math.max(32, contentHeight + 12))
            font: Theme.font(13, Theme.regularWeight)
            color: Theme.text
            placeholderTextColor: Theme.secondaryText
            wrapMode: TextEdit.Wrap
            text: root.controller.draft
            enabled: !root.controller.busy
            padding: 4
            leftPadding: 4
            rightPadding: 4
            topPadding: 6
            bottomPadding: 6
            background: null
            placeholderText: root.controller.signedIn ? qsTr("写下你的评论…") : qsTr("登录后即可发送")
            placeholderBaseline: paragraphStyle.firstLineBaseline
            Accessible.name: root.label
            Accessible.description: qsTr("Enter 发送，Shift + Enter 换行")
            CommentTextStyle {
                id: paragraphStyle
                document: editor.textDocument
                lineHeight: 20
            }
            onTextChanged: root.controller.draft = text
            Keys.onReturnPressed: event => {
                if (inputMethodComposing || event.modifiers !== Qt.NoModifier)
                    event.accepted = false;
                else if (!event.isAutoRepeat) {
                    event.accepted = true;
                    root.controller.send();
                }
            }
            Keys.onEnterPressed: event => {
                if (inputMethodComposing || event.modifiers !== Qt.NoModifier)
                    event.accepted = false;
                else if (!event.isAutoRepeat) {
                    event.accepted = true;
                    root.controller.send();
                }
            }
        }
        Label {
            objectName: "commentCharacterCount"
            Layout.alignment: Qt.AlignBottom
            text: root.characterCount + " / 200"
            font: Theme.font(12, Theme.regularWeight)
            lineHeightMode: Text.FixedHeight
            lineHeight: 18
            color: root.characterCount > 200 ? Theme.colors.dangerText : Theme.secondaryText
        }
        EchoIconButton {
            objectName: "commentAddImage"
            Layout.alignment: Qt.AlignBottom
            glyph: "photo"
            text: qsTr("添加图片")
            enabled: root.controller.signedIn && !root.controller.busy && root.controller.imagePreviews.length < 9
            onClicked: picker.open()
        }
        EchoSendButton {
            objectName: "commentSend"
            Layout.alignment: Qt.AlignBottom
            actionLabel: qsTr("发送评论")
            loading: root.controller.busy
            cooldownSeconds: root.controller.sendCooldownSeconds
            enabled: root.controller.signedIn && !root.controller.busy && cooldownSeconds === 0 && (editor.text.trim().length > 0 || strip.visible) && root.characterCount <= 200
            onClicked: root.controller.send()
        }
    }
}
