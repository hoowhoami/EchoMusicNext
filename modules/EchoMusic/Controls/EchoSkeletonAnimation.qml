pragma ComponentBehavior: Bound
import QtQuick

NumberAnimation {
    property: "phase"
    from: 0
    to: 1
    duration: 1350
    easing.type: Easing.BezierSpline
    easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
    loops: Animation.Infinite
    running: true
}
