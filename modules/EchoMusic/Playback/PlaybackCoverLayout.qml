pragma ComponentBehavior: Bound
pragma Singleton
import QtQuick
import EchoMusic.Theme

// Shared by the playback page, its wallpaper and the bar's flight source.
QtObject {
    readonly property int narrowWidth: 768
    readonly property real coverRatio: .45
    readonly property int topInset: 56
    readonly property int toolsInset: 80

    function classic(pageWidth: real): bool {
        return pageWidth > narrowWidth && Theme.store.extensions.selectedSkin === "cover";
    }
    function artworkSize(pageWidth: real, pageHeight: real): real {
        // A 48 px gutter on each side of the cover column precedes sizing.
        const available = pageWidth * coverRatio - 96;
        return Math.max(200, Math.min(available * .85, pageHeight * .5));
    }
    function decodeSize(pageWidth: real, pageHeight: real): real {
        return classic(pageWidth) ? Math.max(380, artworkSize(pageWidth, pageHeight)) : 380;
    }
}
