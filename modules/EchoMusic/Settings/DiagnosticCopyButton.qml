pragma ComponentBehavior: Bound
import EchoMusic.Controls
import EchoMusic.Theme

EchoErrorCopyButton {
    required property var event
    property string errorMessage: ""
    colors: Theme.floating
    details: {
        const lines = [];
        if (event && event.id) {
            lines.push(qsTr("类型：%1").arg(event.kindText));
            lines.push((event.kind === "unclean_exit" ? qsTr("运行开始：%1") : qsTr("故障时间：%1")).arg(event.timeText));
            lines.push(qsTr("报告编号：%1").arg(event.id));
            lines.push(qsTr("事发版本：%1").arg(event.version || "—"));
            lines.push(qsTr("事发系统及架构：%1").arg(event.platformText || "—"));
            lines.push(qsTr("构建：%1").arg(event.buildId || "—"));
            if (event.detailText && event.detailText.trim() !== "{}")
                lines.push(event.detailText);
        }
        if (errorMessage)
            lines.push(qsTr("故障诊断"), errorMessage);
        return lines.join("\n");
    }
}
