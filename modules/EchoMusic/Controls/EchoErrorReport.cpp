#include "EchoErrorReport.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QSysInfo>
#include <QMimeData>

namespace EchoMusic
{
void EchoErrorReport::copy(const QString &details)
{
    if (details.trimmed().isEmpty())
        return;
    const auto version = QCoreApplication::applicationVersion();
    auto os = QSysInfo::prettyProductName();
    const auto kernel = QSysInfo::kernelVersion();
    if (!kernel.isEmpty() && !os.contains(kernel))
        os += QStringLiteral(" (%1 %2)").arg(QSysInfo::kernelType(), kernel);
    const auto arch = QSysInfo::currentCpuArchitecture();
    const auto build = QSysInfo::buildCpuArchitecture();
    QStringList lines{
        tr("客户端版本：%1").arg(version.isEmpty() ? tr("未知") : version),
        tr("操作系统：%1").arg(os),
        tr("系统架构：%1").arg(arch),
    };
    // An emulated or translated client can differ from the host architecture.
    if (build != arch)
        lines.append(tr("客户端架构：%1").arg(build));
    // A diagnostic can contain a share link. Keep it out of incoming share detection.
    auto *report = new QMimeData;
    report->setText(lines.join('\n') + "\n\n" + details);
    report->setData(mimeType, "1");
    QGuiApplication::clipboard()->setMimeData(report);
    emit copied();
}
} // namespace EchoMusic
