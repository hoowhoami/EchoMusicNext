pragma ComponentBehavior: Bound
import QtQuick

// The transient route owns the view reference, never its persisted snapshot.
EchoPagePresentation {
    property Flickable playerView: null
    property Flickable scrollView: null
}
