pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: row
    objectName: "songSkeletonRow"
    required property SongListGeometry geometry
    property bool animate: true
    property bool showAlbum: true
    // A Layout owns and recalculates its implicit height from its children.
    // Keep the 60px delegate extent on this Item so standalone ListViews and
    // parent layouts receive the same row height.
    implicitHeight: row.geometry.rowHeight
    RowLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            objectName: "songSkeletonIndexColumn"
            Layout.preferredWidth: row.geometry.indexWidth
            Layout.minimumWidth: row.geometry.indexWidth
            Layout.maximumWidth: row.geometry.indexWidth
            Layout.fillHeight: true
            EchoSkeleton {
                variant: EchoSkeleton.Text
                x: Math.max(0, row.geometry.indexCenter - width / 2)
                anchors.verticalCenter: parent.verticalCenter
                width: 18
                height: 12
                opacity: 0.76
                animate: row.animate
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: row.geometry.compactTrack(row.width, row.showAlbum) ? 6 : row.geometry.coverSpacing
            Item {
                Layout.preferredWidth: row.geometry.coverSize
                Layout.preferredHeight: row.geometry.coverSize
                EchoSurfaceShadow {
                    anchors.fill: parent
                    surface: cover
                    z: -1
                    radius: 8
                    blur: 3
                    offset: Qt.vector2d(0, 1)
                    color: Qt.rgba(0, 0, 0, Theme.dark ? .18 : .1)
                }
                EchoSkeleton {
                    id: cover
                    objectName: "songSkeletonCover"
                    anchors.fill: parent
                    radius: 8
                    animate: row.animate
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: row.geometry.textSpacing
                Item {
                    Layout.fillWidth: true
                    implicitHeight: row.geometry.titleFont.pixelSize * 1.5
                    EchoSkeleton {
                        objectName: "songSkeletonTitle"
                        variant: EchoSkeleton.Text
                        width: parent.width * 0.64
                        height: 13
                        anchors.verticalCenter: parent.verticalCenter
                        animate: row.animate
                    }
                }
                Item {
                    Layout.fillWidth: true
                    implicitHeight: row.geometry.artistFont.pixelSize * 1.5
                    EchoSkeleton {
                        objectName: "songSkeletonArtist"
                        variant: EchoSkeleton.Text
                        width: parent.width * 0.38
                        height: 11
                        anchors.verticalCenter: parent.verticalCenter
                        animate: row.animate
                    }
                }
            }
        }
        Item {
            visible: row.showAlbum && row.geometry.fitsAlbum(row.width)
            Layout.preferredWidth: row.geometry.albumWidth
            Layout.fillHeight: true
            EchoSkeleton {
                variant: EchoSkeleton.Text
                anchors.verticalCenter: parent.verticalCenter
                width: (parent.width - 12) * 0.72
                height: 12
                animate: row.animate
            }
        }
        Item {
            visible: row.geometry.fitsDuration(row.width)
            Layout.preferredWidth: row.geometry.durationWidth
            Layout.fillHeight: true
            EchoSkeleton {
                variant: EchoSkeleton.Text
                objectName: "songSkeletonDuration"
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 34
                height: 12
                animate: row.animate
            }
        }
    }
}
