pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Details

// The view owns both popups. A recycled row never becomes the source of a
// later copy or a different picture while a preview is open.
Item {
    id: media
    objectName: "commentMedia"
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
            EchoImagePreview {
                heading: qsTr("评论图片")
                uiScale: media.uiScale
                menuVisible: menu.visible
                copyEnabled: true
                onCopyRequested: source => media.controller.copyContent(media, "", source)
                onMenuRequested: (anchor, position, source) => media.showMenu(anchor, position, "", source, true)
            }
        }
    }
}
