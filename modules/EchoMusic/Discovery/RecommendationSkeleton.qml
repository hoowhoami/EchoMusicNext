pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Match the bounded preview shapes without creating song delegates or images.
Item {
    id: skeleton
    objectName: "recommendationSkeleton"
    property bool resourceActive: true
    property int presentationMode: 0 // songs, VIP sleeves, feature, groups
    property int songColumns: 1
    property real sleeveWidth: 206
    property real sleeveHeight: 276
    readonly property int compositionColumns: Math.max(1, Math.floor((width + 12) / 332))
    readonly property real compositionWidth: Math.max(0, (width - 12 * (compositionColumns - 1)) / compositionColumns)
    clip: true
    component Bone: EchoSkeleton {
        animate: skeleton.resourceActive
    }
    // The six song slots mount and retire together. Their highlights use
    // one phase and one overlay while each bone keeps its own native layout.
    EchoSkeletonSweep {
        id: sweep
        objectName: "recommendationSweep"
        anchors.fill: parent
        z: 1
        visible: skeleton.presentationMode === 0 && skeleton.resourceActive && Theme.store.motionEnabled && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
        shimmerColor: Theme.mix(Theme.mutedSurface, Theme.hover, 0.72)
        EchoSkeletonAnimation {
            target: sweep
            running: sweep.visible
        }
    }
    component SongBone: Bone {
        shimmer: false
        Component.onCompleted: sweep.track(this, radius)
        onRadiusChanged: sweep.track(this, radius)
    }
    Loader {
        anchors.fill: parent
        sourceComponent: skeleton.presentationMode === 0 ? songs : skeleton.presentationMode === 1 ? sleeves : compositions
    }
    Component {
        id: songs
        Grid {
            columns: skeleton.songColumns
            columnSpacing: 12
            Repeater {
                model: 6
                delegate: Item {
                    width: Math.max(0, (skeleton.width - 12 * (skeleton.songColumns - 1)) / skeleton.songColumns)
                    height: 84
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 10
                        SongBone {
                            Layout.preferredWidth: 54
                            Layout.preferredHeight: 54
                        }
                        Item {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredHeight: 32
                            Column {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 8
                                SongBone {
                                    objectName: "recommendationSkeletonTitle"
                                    width: parent.width * .72
                                    height: 13
                                    variant: EchoSkeleton.Text
                                }
                                SongBone {
                                    width: parent.width * .42
                                    height: 11
                                    variant: EchoSkeleton.Text
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    Component {
        id: sleeves
        Row {
            spacing: 12
            Repeater {
                model: Math.min(6, Math.ceil(skeleton.width / Math.max(1, skeleton.sleeveWidth + 12)))
                delegate: Column {
                    width: skeleton.sleeveWidth
                    spacing: 8
                    Bone {
                        width: parent.width
                        height: skeleton.sleeveHeight
                    }
                    Bone {
                        width: parent.width * .8
                        height: 13
                        variant: EchoSkeleton.Text
                    }
                    Bone {
                        width: parent.width * .5
                        height: 11
                        variant: EchoSkeleton.Text
                    }
                }
            }
        }
    }
    Component {
        id: compositions
        Row {
            spacing: 12
            Repeater {
                model: skeleton.compositionColumns
                delegate: Item {
                    id: composition
                    width: skeleton.compositionWidth
                    height: skeleton.height
                    readonly property real artworkWidth: skeleton.presentationMode === 3 ? Math.min(116, width * .38) : Math.min(190, width * .42)
                    readonly property real textWidth: Math.max(0, width - artworkWidth - 16)
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 16
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 16
                            Bone {
                                Layout.preferredWidth: composition.artworkWidth
                                Layout.preferredHeight: skeleton.presentationMode === 3 ? composition.artworkWidth : Math.min(skeleton.height, composition.artworkWidth * 4 / 3)
                                Layout.alignment: Qt.AlignTop
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.alignment: Qt.AlignTop
                                spacing: 12
                                Bone {
                                    Layout.preferredWidth: composition.textWidth * .9
                                    Layout.preferredHeight: 18
                                    variant: EchoSkeleton.Text
                                }
                                Bone {
                                    Layout.preferredWidth: composition.textWidth * .55
                                    Layout.preferredHeight: 12
                                    variant: EchoSkeleton.Text
                                }
                                Bone {
                                    Layout.preferredWidth: composition.textWidth * .8
                                    Layout.preferredHeight: 12
                                    variant: EchoSkeleton.Text
                                }
                            }
                        }
                        Repeater {
                            model: skeleton.presentationMode === 3 ? 3 : 0
                            Bone {
                                Layout.preferredWidth: skeleton.compositionWidth * .72
                                Layout.preferredHeight: 13
                                variant: EchoSkeleton.Text
                            }
                        }
                    }
                }
            }
        }
    }
}
