pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls

// Keep the order editor trigger in sync with the other header actions.
EchoSoftButton {
    required property SongDetailHeader detailHeader
    plain: detailHeader.pinnedActions
    hoverBackground: true
    display: plain || detailHeader.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
    glyph: "arrows-sort"
    glyphSize: plain ? 18 : 16
    leftPadding: detailHeader.tightActions ? 5 : plain ? 9 : EchoControlSize.buttonPaddingFor(size)
    text: display === AbstractButton.IconOnly ? qsTr("调整歌曲顺序") : qsTr("排序")
    Accessible.name: qsTr("调整歌曲顺序")
}
