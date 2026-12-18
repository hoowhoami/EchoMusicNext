#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#endif
#include "PrecisionTouchpad.h"
#include "TouchpadGesture.h"
#include <QMap>
#include <QDebug>
#include <QHash>
#include <QLoggingCategory>
#include <cmath>
#include <utility>
#include <vector>
#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
#include <hidusage.h>
}
#ifndef HID_USAGE_PAGE_DIGITIZER
#define HID_USAGE_PAGE_DIGITIZER 0x0D
#endif
#ifndef HID_USAGE_DIGITIZER_TOUCH_PAD
#define HID_USAGE_DIGITIZER_TOUCH_PAD 0x05
#endif
#endif
namespace EchoMusic
{
#ifdef Q_OS_WIN
namespace
{
Q_LOGGING_CATEGORY(touchpadLog, "echo.platform.touchpad")
double clampUnit(double value)
{
    if (!std::isfinite(value) || value < 0.0)
        return 0.0;
    return value > 1.0 ? 1.0 : value;
}
constexpr USHORT kUsagePageGenericDesktop = 0x01;
constexpr USHORT kUsagePageDigitizer = HID_USAGE_PAGE_DIGITIZER;
constexpr USHORT kUsageTouchPad = HID_USAGE_DIGITIZER_TOUCH_PAD;
constexpr USHORT kUsageX = 0x30;
constexpr USHORT kUsageY = 0x31;
constexpr USHORT kUsageTipSwitch = 0x42;
constexpr USHORT kUsageConfidence = 0x47;
constexpr USHORT kUsageContactId = 0x51;
constexpr USHORT kContactCount = 0x54;
constexpr USHORT kScanTime = 0x56;
template <typename Caps> bool includesUsage(const Caps &caps, USHORT usage)
{
    return caps.IsRange ? caps.Range.UsageMin <= usage && usage <= caps.Range.UsageMax
                        : caps.NotRange.Usage == usage;
}
constexpr int kMaxButtonUsages = 16;
bool hidSucceeded(LONG status)
{
    return status >= 0;
}
constexpr wchar_t kWindowClass[] = L"EchoMusicPrecisionTouchpadRawInput";
double physicalSpanMillimetres(const HIDP_VALUE_CAPS &caps)
{
    if (caps.PhysicalMax <= caps.PhysicalMin)
        return -1.0;
    // HID encodes the decimal exponent as a signed four-bit value.
    const int exponent = int(caps.UnitsExp & 15);
    const double power = std::pow(10.0, exponent >= 8 ? exponent - 16 : exponent);
    const ULONG lengthUnit = caps.Units & 0xF;
    double factor = 0.0;
    if (lengthUnit == 3)
        factor = 25.4; // English linear inch.
    else if (lengthUnit == 1)
        factor = 10.0; // SI linear centimetre.
    else
        return -1.0;
    const double span = (double(caps.PhysicalMax) - caps.PhysicalMin) * factor * power;
    return span > 0.0 && span < 1000.0 ? span : -1.0;
}
} // namespace
struct PrecisionTouchpad::Impl
{
    struct ContactCaps
    {
        USHORT linkCollection = 0;
        bool hasX = false, hasY = false;
        LONG xMin = 0, xMax = 0, yMin = 0, yMax = 0;
        bool hasTipButton = false, hasConfidenceButton = false;
        bool hasTipValue = false, hasConfidenceValue = false, hasId = false;
    };
    struct Device
    {
        std::vector<BYTE> descriptor;
        TouchpadScan scan;
        int reportId = -1;
        PHIDP_PREPARSED_DATA preparsed = nullptr;
        HIDP_CAPS caps{};
        QList<ContactCaps> contacts;
        double widthMm = -1.0;
        double heightMm = -1.0;
    };
    PrecisionTouchpad *owner = nullptr;
    HWND window = nullptr;
    int refs = 0;
    QString error;
    bool present = false;
    quintptr currentDevice = 0;
    quint64 generation = 0;
    QHash<quintptr, std::shared_ptr<Device>> devices;
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE) {
            const auto *create = reinterpret_cast<const CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return TRUE;
        }
        auto *impl = reinterpret_cast<Impl *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (impl && message == WM_INPUT) {
            impl->handleInput(reinterpret_cast<HRAWINPUT>(lParam));
            if (GET_RAWINPUT_CODE_WPARAM(wParam) == RIM_INPUT)
                return DefWindowProcW(hwnd, message, wParam, lParam);
            return 0;
        }
        if (impl && message == WM_INPUT_DEVICE_CHANGE && impl->refs) {
            impl->refresh();
            emit impl->owner->interrupted();
            if (!impl->error.isEmpty())
                emit impl->owner->inputError(impl->error);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    bool createWindow()
    {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW cls{};
        cls.cbSize = sizeof(cls);
        cls.lpfnWndProc = windowProc;
        cls.hInstance = instance;
        cls.lpszClassName = kWindowClass;
        RegisterClassExW(&cls);
        window = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                 instance, this);
        if (!window) {
            error =
                QStringLiteral("Failed to create the raw input window (%1)").arg(GetLastError());
            return false;
        }
        return true;
    }
    void destroyWindow()
    {
        if (window) {
            DestroyWindow(window);
            window = nullptr;
        }
    }
    QList<HANDLE> touchpads() const
    {
        QList<HANDLE> result;
        UINT count = 0;
        if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || !count)
            return result;
        std::vector<RAWINPUTDEVICELIST> list(count);
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (got == UINT(-1))
            return result;
        for (UINT i = 0; i < got; ++i) {
            if (list[i].dwType != RIM_TYPEHID)
                continue;
            RID_DEVICE_INFO info{};
            info.cbSize = sizeof(info);
            UINT size = sizeof(info);
            if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) !=
                    UINT(-1) &&
                info.hid.usUsagePage == kUsagePageDigitizer && info.hid.usUsage == kUsageTouchPad)
                result.append(list[i].hDevice);
        }
        return result;
    }
    void refresh()
    {
        ++generation;
        currentDevice = 0;
        devices.clear();
        const auto handles = touchpads();
        present = !handles.isEmpty();
        error.clear();
        for (auto handle : handles) {
            if (auto device = openDevice(handle))
                devices.insert(reinterpret_cast<quintptr>(handle), device);
        }
        if (devices.isEmpty())
            error = present ? QStringLiteral("Cannot read the precision touchpad HID descriptor")
                            : QStringLiteral("No Windows Precision Touchpad is connected");
    }
    std::shared_ptr<Device> openDevice(HANDLE rawHandle)
    {
        // Raw Input already owns the device. Opening a second GENERIC_READ handle
        // fails on input collections reserved by the Windows HID stack.
        UINT size = 0;
        if (GetRawInputDeviceInfoW(rawHandle, RIDI_PREPARSEDDATA, nullptr, &size) == UINT(-1) ||
            !size)
            return {};
        auto device = std::make_shared<Device>();
        device->descriptor.resize(size);
        if (GetRawInputDeviceInfoW(rawHandle, RIDI_PREPARSEDDATA, device->descriptor.data(),
                                   &size) == UINT(-1))
            return {};
        device->preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(device->descriptor.data());
        if (!hidSucceeded(HidP_GetCaps(device->preparsed, &device->caps))) {
            qCWarning(touchpadLog) << "Cannot query touchpad HID caps";
            return {};
        }
        QMap<USHORT, ContactCaps> contacts;
        USHORT valueCount = device->caps.NumberInputValueCaps;
        if (valueCount > 0) {
            std::vector<HIDP_VALUE_CAPS> values(valueCount);
            if (hidSucceeded(
                    HidP_GetValueCaps(HidP_Input, values.data(), &valueCount, device->preparsed))) {
                for (USHORT i = 0; i < valueCount; ++i) {
                    const auto &value = values[i];
                    if (value.UsagePage == kUsagePageDigitizer &&
                        includesUsage(value, kContactCount))
                        device->reportId = value.ReportID;
                    if (value.LinkCollection == 0)
                        continue;
                    auto &contact = contacts[value.LinkCollection];
                    contact.linkCollection = value.LinkCollection;
                    if (value.UsagePage == kUsagePageGenericDesktop &&
                        includesUsage(value, kUsageX)) {
                        contact.hasX = true;
                        contact.xMin = value.LogicalMin;
                        contact.xMax = value.LogicalMax;
                        if (device->widthMm < 0.0)
                            device->widthMm = physicalSpanMillimetres(value);
                    }
                    if (value.UsagePage == kUsagePageGenericDesktop &&
                        includesUsage(value, kUsageY)) {
                        contact.hasY = true;
                        contact.yMin = value.LogicalMin;
                        contact.yMax = value.LogicalMax;
                        if (device->heightMm < 0.0)
                            device->heightMm = physicalSpanMillimetres(value);
                    }
                    if (value.UsagePage == kUsagePageDigitizer &&
                        includesUsage(value, kUsageContactId)) {
                        contact.hasId = true;
                    }
                    if (value.UsagePage == kUsagePageDigitizer &&
                        includesUsage(value, kUsageTipSwitch)) {
                        contact.hasTipValue = true;
                    }
                    if (value.UsagePage == kUsagePageDigitizer &&
                        includesUsage(value, kUsageConfidence)) {
                        contact.hasConfidenceValue = true;
                    }
                }
            }
        }
        USHORT buttonCount = device->caps.NumberInputButtonCaps;
        if (buttonCount > 0) {
            std::vector<HIDP_BUTTON_CAPS> buttons(buttonCount);
            if (hidSucceeded(HidP_GetButtonCaps(HidP_Input, buttons.data(), &buttonCount,
                                                device->preparsed))) {
                for (USHORT i = 0; i < buttonCount; ++i) {
                    const auto &button = buttons[i];
                    if (button.UsagePage != kUsagePageDigitizer || button.LinkCollection == 0)
                        continue;
                    auto &contact = contacts[button.LinkCollection];
                    contact.linkCollection = button.LinkCollection;
                    if (includesUsage(button, kUsageTipSwitch))
                        contact.hasTipButton = true;
                    if (includesUsage(button, kUsageConfidence))
                        contact.hasConfidenceButton = true;
                }
            }
        }
        for (const auto &contact : std::as_const(contacts)) {
            if (contact.hasX && contact.hasY && contact.hasId &&
                (contact.hasTipButton || contact.hasTipValue) && contact.xMax > contact.xMin &&
                contact.yMax > contact.yMin)
                device->contacts.append(contact);
        }
        if (device->contacts.isEmpty() || device->reportId < 0) {
            qCWarning(touchpadLog) << "Touchpad HID descriptor has no contact collections";
            return {};
        }
        return device;
    }
    bool readValue(const Device &device, const ContactCaps &contact, USHORT usagePage, USHORT usage,
                   ULONG *value, const BYTE *report, ULONG length)
    {
        return hidSucceeded(HidP_GetUsageValue(
            HidP_Input, usagePage, contact.linkCollection, usage, value, device.preparsed,
            reinterpret_cast<PCHAR>(const_cast<BYTE *>(report)), length));
    }
    void parseReport(Device &device, const BYTE *report, ULONG length)
    {
        if (device.reportId && report[0] != device.reportId)
            return;
        ULONG count = 0, scan = 0;
        if (!readValue(device, {}, kUsagePageDigitizer, kContactCount, &count, report, length) ||
            !readValue(device, {}, kUsagePageDigitizer, kScanTime, &scan, report, length)) {
            device.scan.reset();
            failInput(QStringLiteral("Invalid touchpad contact count or scan time"));
            return;
        }
        TouchpadFrame frame;
        frame.widthMm = device.widthMm;
        frame.heightMm = device.heightMm;
        for (const auto &contact : std::as_const(device.contacts)) {
            bool tip = false;
            bool confident = !contact.hasConfidenceButton && !contact.hasConfidenceValue;
            if (contact.hasTipButton || contact.hasConfidenceButton) {
                USAGE usages[kMaxButtonUsages]{};
                ULONG count = kMaxButtonUsages;
                if (hidSucceeded(HidP_GetUsages(
                        HidP_Input, kUsagePageDigitizer, contact.linkCollection, usages, &count,
                        device.preparsed, reinterpret_cast<PCHAR>(const_cast<BYTE *>(report)),
                        length))) {
                    for (ULONG i = 0; i < count; ++i) {
                        if (usages[i] == kUsageTipSwitch)
                            tip = true;
                        else if (usages[i] == kUsageConfidence)
                            confident = true;
                    }
                }
            }
            if (contact.hasTipValue) {
                ULONG value = 0;
                if (readValue(device, contact, kUsagePageDigitizer, kUsageTipSwitch, &value, report,
                              length))
                    tip = value != 0;
            }
            if (contact.hasConfidenceValue) {
                ULONG value = 0;
                if (readValue(device, contact, kUsagePageDigitizer, kUsageConfidence, &value,
                              report, length))
                    confident = value != 0;
            }
            ULONG id = 0;
            if (!readValue(device, contact, kUsagePageDigitizer, kUsageContactId, &id, report,
                           length))
                continue;
            ULONG rawX = 0, rawY = 0;
            const bool gotX = readValue(device, contact, kUsagePageGenericDesktop, kUsageX, &rawX,
                                        report, length);
            const bool gotY = readValue(device, contact, kUsagePageGenericDesktop, kUsageY, &rawY,
                                        report, length);
            if (!gotX || !gotY)
                continue;
            TouchpadContact out;
            out.id = int(id);
            out.tip = tip;
            out.confident = confident;
            out.x = contact.xMax > contact.xMin ? clampUnit(double(LONG(rawX) - contact.xMin) /
                                                            double(contact.xMax - contact.xMin))
                                                : 0.0;
            out.y = contact.yMax > contact.yMin ? clampUnit(double(LONG(rawY) - contact.yMin) /
                                                            double(contact.yMax - contact.yMin))
                                                : 0.0;
            frame.contacts.append(out);
        }
        if (count && frame.contacts.isEmpty()) {
            device.scan.reset();
            failInput(QStringLiteral("Cannot decode precision touchpad contacts"));
            return;
        }
        if (auto complete = device.scan.append(int(count), int(scan), frame)) {
            error.clear();
            emit owner->frame(*complete);
        }
    }
    void failInput(const QString &message)
    {
        if (error == message)
            return;
        error = message;
        emit owner->interrupted();
        emit owner->inputError(message);
    }
    void handleInput(HRAWINPUT rawInput)
    {
        UINT size = 0;
        if (GetRawInputData(rawInput, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 ||
            size == 0)
            return;
        std::vector<BYTE> buffer(size);
        if (GetRawInputData(rawInput, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) !=
            size)
            return;
        const auto *raw = reinterpret_cast<const RAWINPUT *>(buffer.data());
        if (raw->header.dwType != RIM_TYPEHID)
            return;
        auto key = reinterpret_cast<quintptr>(raw->header.hDevice);
        // A precision pad may report a null hDevice. Only map it if unambiguous.
        if (!key && devices.size() == 1)
            key = devices.constBegin().key();
        auto device = devices.value(key);
        if (!device) {
            failInput(QStringLiteral("Cannot identify the precision touchpad"));
            return;
        }
        const auto &hid = raw->data.hid;
        if (!hid.dwSizeHid || !hid.dwCount ||
            quint64(hid.dwSizeHid) * hid.dwCount + offsetof(RAWINPUT, data.hid.bRawData) > size)
            return;
        const auto epoch = generation;
        if (currentDevice && currentDevice != key) {
            device->scan.reset();
            emit owner->interrupted();
        }
        currentDevice = key;
        // A JS callback may dispose the final lease while handling a batch.
        for (DWORD i = 0; i < hid.dwCount && generation == epoch; ++i)
            parseReport(*device, hid.bRawData + size_t(i) * hid.dwSizeHid, hid.dwSizeHid);
    }
};
PrecisionTouchpad::PrecisionTouchpad(QObject *parent)
    : QObject(parent), m_impl(std::make_unique<Impl>())
{
    m_impl->owner = this;
    qRegisterMetaType<TouchpadFrame>("EchoMusic::TouchpadFrame");
}
PrecisionTouchpad::~PrecisionTouchpad()
{
    while (m_impl->refs > 0)
        stop();
    m_impl->devices.clear();
    m_impl->destroyWindow();
}
TouchpadStatus PrecisionTouchpad::status() const
{
    TouchpadStatus result;
    result.supported = true;
    if (!m_impl->refs) {
        // Probe before staging a plugin subscription, so an unreadable collection
        // does not make an optional input path fail the whole activation.
        const auto handles = m_impl->touchpads();
        result.devicePresent = !handles.isEmpty();
        for (auto handle : handles)
            if (m_impl->openDevice(handle))
                return result;
        result.reason = result.devicePresent
                            ? QStringLiteral("Cannot read the precision touchpad HID descriptor")
                            : QStringLiteral("No Windows Precision Touchpad is connected");
        return result;
    }
    result.devicePresent = m_impl->present;
    result.reading = m_impl->refs > 0 && !m_impl->devices.isEmpty() && m_impl->error.isEmpty();
    if (!result.devicePresent)
        result.reason = QStringLiteral("No Windows Precision Touchpad is connected");
    else if (!m_impl->error.isEmpty() && !result.reading)
        result.reason = m_impl->error;
    return result;
}
bool PrecisionTouchpad::start(QString *reason)
{
    if (m_impl->refs > 0) {
        ++m_impl->refs;
        return true;
    }
    if (!m_impl->createWindow()) {
        if (reason)
            *reason = m_impl->error;
        return false;
    }
    RAWINPUTDEVICE device{};
    device.usUsagePage = kUsagePageDigitizer;
    device.usUsage = kUsageTouchPad;
    // Foreground input only. Keep notifications for reconnects while a wall is visible.
    device.dwFlags = RIDEV_DEVNOTIFY;
    device.hwndTarget = m_impl->window;
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
        m_impl->error =
            QStringLiteral("Failed to register raw touchpad input (%1)").arg(GetLastError());
        m_impl->destroyWindow();
        if (reason)
            *reason = m_impl->error;
        return false;
    }
    m_impl->refresh();
    m_impl->refs = 1;
    return true;
}
void PrecisionTouchpad::stop()
{
    if (m_impl->refs <= 0)
        return;
    if (--m_impl->refs > 0)
        return;
    if (m_impl->window) {
        RAWINPUTDEVICE device{};
        device.usUsagePage = kUsagePageDigitizer;
        device.usUsage = kUsageTouchPad;
        device.dwFlags = RIDEV_REMOVE;
        device.hwndTarget = nullptr;
        RegisterRawInputDevices(&device, 1, sizeof(device));
    }
    ++m_impl->generation;
    m_impl->devices.clear();
    m_impl->error.clear();
    m_impl->destroyWindow();
}
int PrecisionTouchpad::subscriptions() const
{
    return m_impl->refs;
}
#else
struct PrecisionTouchpad::Impl
{
};
PrecisionTouchpad::PrecisionTouchpad(QObject *parent)
    : QObject(parent), m_impl(std::make_unique<Impl>())
{
    qRegisterMetaType<TouchpadFrame>("EchoMusic::TouchpadFrame");
}
PrecisionTouchpad::~PrecisionTouchpad() = default;
TouchpadStatus PrecisionTouchpad::status() const
{
    TouchpadStatus result;
    result.reason = QStringLiteral("Precision touchpad raw input is only supported on Windows");
    return result;
}
bool PrecisionTouchpad::start(QString *reason)
{
    if (reason)
        *reason = QStringLiteral("Precision touchpad raw input is only supported on Windows");
    return false;
}
void PrecisionTouchpad::stop() {}
int PrecisionTouchpad::subscriptions() const
{
    return 0;
}
#endif
} // namespace EchoMusic
