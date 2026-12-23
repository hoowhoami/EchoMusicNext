#include "PlaybackNetwork.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QMap>
#include <limits>
#ifdef Q_OS_LINUX
#include <QDeadlineTimer>
#include <QProcess>
#include <QStandardPaths>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netlistmgr.h>
#include <wrl/client.h>
#include <QScopeGuard>
#include <QUuid>
#endif

namespace EchoMusic::PlaybackNetwork
{
static QString digest(const QJsonArray &fields)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(fields).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
}

QString wifiKey(QString mac, const QString &ssid)
{
    mac = mac.remove(':').remove('-').toLower();
    static const QRegularExpression address("^[0-9a-f]{12}$");
    static const QStringList unknown{"unknown", "<redacted>", "--", "(null)"};
    if (!address.match(mac).hasMatch() || mac == "000000000000" ||
        (mac.left(2).toInt(nullptr, 16) & 1) || ssid.trimmed().isEmpty() ||
        unknown.contains(ssid.trimmed(), Qt::CaseInsensitive))
        return {};
    return digest({"wifi", mac, ssid});
}

Identity wifi(const QString &mac, const QString &ssid)
{
    const auto key = wifiKey(mac, ssid);
    return key.isEmpty() ? Identity{} : Identity{key, ssid};
}

#ifdef Q_OS_LINUX
// Run fixed tools directly, never a shell. All snapshots share one deadline.
static QByteArray query(const QString &name, const QStringList &args, QDeadlineTimer deadline)
{
    const auto exe =
        QStandardPaths::findExecutable(name, {"/usr/sbin", "/usr/bin", "/sbin", "/bin"});
    if (exe.isEmpty() || deadline.hasExpired())
        return {};
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process.setProcessEnvironment(env);
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(exe, args, QIODevice::ReadOnly);
    if (!process.waitForFinished(int(deadline.remainingTime()))) {
        process.kill();
        process.waitForFinished(250);
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return {};
    return process.readAllStandardOutput();
}

static Identity snapshot(QDeadlineTimer deadline)
{
    const auto links =
        QJsonDocument::fromJson(query("ip", {"-j", "link", "show"}, deadline)).array();
    QMap<QString, QString> adapters;
    for (const auto &value : links) {
        const auto link = value.toObject();
        const auto flags = link["flags"].toArray();
        if (flags.contains("UP") && flags.contains("LOWER_UP") && !flags.contains("LOOPBACK"))
            adapters.insert(link["ifname"].toString(),
                            link["permaddr"].toString(link["address"].toString()));
    }
    QSet<QString> best;
    qint64 metric = std::numeric_limits<qint64>::max();
    for (const auto *family : {"-4", "-6"}) {
        const auto routes = QJsonDocument::fromJson(
            query("ip", {"-j", family, "route", "show", "default"}, deadline));
        if (!routes.isArray())
            return {};
        for (const auto &value : routes.array()) {
            const auto route = value.toObject();
            const auto device = route["dev"].toString();
            if (route["dst"] != "default" || route["type"].toString("unicast") != "unicast" ||
                route["flags"].toArray().contains("linkdown"))
                continue;
            const auto cost = route["metric"].toInteger();
            if (cost < metric) {
                best.clear();
                metric = cost;
            }
            if (cost == metric)
                best.insert(route.contains("nexthops") ? QString() : device);
        }
    }
    if (best.size() != 1)
        return {};
    const auto iface = *best.cbegin();
    static const QRegularExpression valid("^[a-zA-Z0-9_.:-]+$");
    if (!adapters.contains(iface) || !valid.match(iface).hasMatch())
        return {};
    const auto scan = query("nmcli",
                            {"-t", "--escape", "no", "-f", "IN-USE,SSID", "device", "wifi", "list",
                             "ifname", iface, "--rescan", "no"},
                            deadline);
    if (!scan.isEmpty()) {
        QStringList names;
        for (const auto &line : scan.split('\n'))
            if (line.startsWith("*:"))
                names.append(QString::fromUtf8(line.mid(2)));
        return names.size() == 1 ? wifi(adapters.value(iface), names.first()) : Identity{};
    }
    const auto link = query("iw", {"dev", iface, "link"}, deadline);
    if (link.startsWith("Connected to "))
        for (const auto &line : link.split('\n'))
            if (line.startsWith("\tSSID: "))
                return wifi(adapters.value(iface), QString::fromUtf8(line.mid(7)));
    return {};
}

Identity current()
{
    QDeadlineTimer deadline(8000);
    const auto first = snapshot(deadline);
    return !first.key.isEmpty() && first == snapshot(deadline) ? first : Identity{};
}
#elif defined(Q_OS_WIN)
static Identity snapshot()
{
    using Microsoft::WRL::ComPtr;
    MIB_IPFORWARD_TABLE2 *table = nullptr;
    if (GetIpForwardTable2(AF_UNSPEC, &table) != NO_ERROR)
        return {};
    const auto freeTable = qScopeGuard([table] { FreeMibTable(table); });
    quint64 metric = std::numeric_limits<quint64>::max();
    NET_IFINDEX index = 0;
    bool ambiguous = false;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const auto &route = table->Table[i];
        if (route.DestinationPrefix.PrefixLength != 0 || route.Loopback)
            continue;
        MIB_IPINTERFACE_ROW ip{};
        ip.Family = route.DestinationPrefix.Prefix.si_family;
        ip.InterfaceLuid = route.InterfaceLuid;
        if (GetIpInterfaceEntry(&ip) != NO_ERROR)
            return {};
        if (!ip.Connected)
            continue;
        const auto cost = quint64(ip.Metric) + route.Metric;
        if (cost < metric) {
            metric = cost;
            index = route.InterfaceIndex;
            ambiguous = false;
        } else if (cost == metric && index != route.InterfaceIndex)
            ambiguous = true;
    }
    MIB_IF_ROW2 adapter{};
    adapter.InterfaceIndex = index;
    if (!index || ambiguous || GetIfEntry2(&adapter) != NO_ERROR ||
        !adapter.InterfaceAndOperStatusFlags.HardwareInterface ||
        adapter.OperStatus != IfOperStatusUp ||
        adapter.MediaConnectState != MediaConnectStateConnected ||
        QUuid(adapter.InterfaceGuid).isNull())
        return {};
    ComPtr<INetworkListManager> manager;
    ComPtr<IEnumNetworkConnections> connections;
    if (FAILED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&manager))) ||
        FAILED(manager->GetNetworkConnections(&connections)))
        return {};
    QUuid network;
    QString name;
    for (;;) {
        ComPtr<INetworkConnection> connection;
        ULONG count = 0;
        const auto hr = connections->Next(1, &connection, &count);
        if (hr == S_FALSE)
            break;
        if (hr != S_OK || count != 1)
            return {};
        GUID id{};
        VARIANT_BOOL connected = VARIANT_FALSE;
        if (FAILED(connection->GetAdapterId(&id)) || !IsEqualGUID(id, adapter.InterfaceGuid) ||
            FAILED(connection->get_IsConnected(&connected)) || connected != VARIANT_TRUE)
            continue;
        ComPtr<INetwork> current;
        BSTR label = nullptr;
        if (FAILED(connection->GetNetwork(&current)) ||
            FAILED(current->get_IsConnected(&connected)) || connected != VARIANT_TRUE ||
            FAILED(current->GetNetworkId(&id)) || FAILED(current->GetName(&label)))
            return {};
        const auto text = QString::fromWCharArray(label);
        SysFreeString(label);
        if (QUuid(id).isNull() || text.trimmed().isEmpty() ||
            (!network.isNull() && (network != QUuid(id) || name != text)))
            return {};
        network = QUuid(id);
        name = text;
    }
    if (network.isNull())
        return {};
    return {digest({"nlm", QUuid(adapter.InterfaceGuid).toString(), network.toString()}), name};
}

Identity current()
{
    const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return {};
    const auto cleanup = qScopeGuard([hr] {
        if (SUCCEEDED(hr))
            CoUninitialize();
    });
    const auto first = snapshot();
    return !first.key.isEmpty() && first == snapshot() ? first : Identity{};
}
#endif
} // namespace EchoMusic::PlaybackNetwork
