pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// The view owns both popups. A recycled row never becomes the source of a
// later copy or a different picture while a preview is open.
Item {
    id: media
    required property CommentsController controller
    required property real uiScale
    function showMenu(anchor: Item, position: point, value: string, image: string, picture: bool): void {
        if (!value && !image)
            return;
        const at = anchor.mapToItem(media, position);
        menu.popup(media, at.x, at.y, {
            value,
            image,
            picture
        });
    }
    function preview(images: var, index: int): void {
        viewer.open({
            images,
            index
        });
    }
    function dismiss(): void {
        menu.close();
        viewer.close();
    }
    Connections {
        target: media.controller
        function onScopeReset(): void {
            media.dismiss();
        }
    }
    EchoPopupLoader {
        id: menu
        hostItem: media
        sourceComponent: Component {
            EchoMenu {
                id: actions
                objectName: "commentCopyMenu"
                required property string value
                required property string image
                required property bool picture
                uiScale: media.uiScale
                popupType: Popup.Item
                EchoMenuEntry {
                    uiScale: actions.uiScale
                    text: qsTr("复制文字")
                    visible: !!actions.value
                    onTriggered: media.controller.copyContent(media, actions.value, "")
                }
                EchoMenuEntry {
                    uiScale: actions.uiScale
                    visible: !!actions.image && !!actions.value
                    text: qsTr("复制文字和图片")
                    onTriggered: media.controller.copyContent(media, actions.value, actions.image)
                }
                EchoMenuEntry {
                    uiScale: actions.uiScale
                    visible: !!actions.image
                    text: qsTr("复制图片")
                    onTriggered: media.controller.copyContent(media, "", actions.image)
                }
                EchoMenuEntry {
                    uiScale: actions.uiScale
                    visible: actions.picture
                    text: qsTr("复制图片地址")
                    onTriggered: media.controller.copyContent(media, actions.image, "")
                }
            }
        }
    }
    EchoPopupLoader {
        id: viewer
        hostItem: media
        sourceComponent: Component {
            EchoDialog {
                id: dialog
                objectName: "commentImagePreview"
                required property var images
                required property int index
                readonly property string current: images[index]?.url || ""
                uiScale: media.uiScale
                heading: qsTr("评论图片")
                preferredWidth: 860
                windowHeightMargin: 80
                function step(delta: int): void {
                    index = (index + images.length + delta) % images.length;
                }
                Shortcut {
                    sequences: [StandardKey.Copy]
                    enabled: dialog.opened && !menu.visible
                    onActivated: media.controller.copyContent(media, "", dialog.current)
                }
                Shortcut {
                    sequence: "Left"
                    enabled: dialog.opened && !menu.visible
                    onActivated: dialog.step(-1)
                }
                Shortcut {
                    sequence: "Right"
                    enabled: dialog.opened && !menu.visible
                    onActivated: dialog.step(1)
                }
                body: Component {
                    ColumnLayout {
                        spacing: 12
                        Image {
                            id: picture
                            objectName: "commentPreviewImage"
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.max(0, Math.min(640, dialog.bodyHeightLimit - (nav.visible ? 44 : 0)))
                            Layout.minimumHeight: 0
                            source: dialog.current
                            sourceSize: Qt.size(2048, 2048)
                            asynchronous: true
                            cache: false
                            fillMode: Image.PreserveAspectFit
                            Accessible.name: qsTr("评论图片")
                            ContextMenu.onRequested: position => media.showMenu(picture, position, "", dialog.current, true)
                            EchoSpinner {
                                anchors.centerIn: parent
                                visible: picture.status === Image.Loading
                            }
                            Label {
                                anchors.centerIn: parent
                                visible: picture.status === Image.Error
                                text: qsTr("图片加载失败")
                                color: Theme.floatingSecondaryText
                            }
                        }
                        RowLayout {
                            id: nav
                            Layout.alignment: Qt.AlignHCenter
                            visible: dialog.images.length > 1
                            spacing: 12
                            EchoSoftButton {
                                text: qsTr("上一张")
                                onClicked: dialog.step(-1)
                            }
                            Label {
                                text: (dialog.index + 1) + " / " + dialog.images.length
                                color: Theme.floatingText
                                font: Theme.font(13, Theme.mediumWeight)
                            }
                            EchoSoftButton {
                                text: qsTr("下一张")
                                onClicked: dialog.step(1)
                            }
                        }
                    }
                }
            }
        }
    }
}
