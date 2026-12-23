#include "PlaybackNetwork.h"
#import <CoreLocation/CoreLocation.h>
#import <CoreWLAN/CoreWLAN.h>
#import <SystemConfiguration/SystemConfiguration.h>

namespace EchoMusic::PlaybackNetwork
{
QString permission()
{
    if (![CLLocationManager locationServicesEnabled])
        return "disabled";
    switch ([CLLocationManager new].authorizationStatus) {
    case kCLAuthorizationStatusNotDetermined:
        return "undetermined";
    case kCLAuthorizationStatusRestricted:
        return "restricted";
    case kCLAuthorizationStatusDenied:
        return "denied";
    case kCLAuthorizationStatusAuthorized:
        return "authorized";
    default:
        return "unavailable";
    }
}

void requestPermission()
{
    if (permission() == "undetermined") {
        static CLLocationManager *manager = [CLLocationManager new];
        [manager requestWhenInUseAuthorization];
    }
}

static NSString *primary(CFStringRef key)
{
    id state = CFBridgingRelease(SCDynamicStoreCopyValue(nullptr, key));
    if (![state isKindOfClass:NSDictionary.class])
        return nil;
    id name = state[@"PrimaryInterface"];
    return [name isKindOfClass:NSString.class] ? name : nil;
}

static Identity snapshot()
{
    if (permission() != "authorized")
        return {};
    NSString *v4 = primary(CFSTR("State:/Network/Global/IPv4"));
    NSString *v6 = primary(CFSTR("State:/Network/Global/IPv6"));
    if ((!v4 && !v6) || (v4 && v6 && ![v4 isEqualToString:v6]))
        return {};
    CWInterface *adapter = [[CWWiFiClient sharedWiFiClient] interfaceWithName:v4 ? v4 : v6];
    if (!adapter.powerOn || !adapter.hardwareAddress || !adapter.ssid)
        return {};
    return wifi(QString::fromNSString(adapter.hardwareAddress),
                QString::fromNSString(adapter.ssid));
}

Identity current()
{
    @autoreleasepool {
        const auto first = snapshot();
        return !first.key.isEmpty() && first == snapshot() ? first : Identity{};
    }
}
} // namespace EchoMusic::PlaybackNetwork
