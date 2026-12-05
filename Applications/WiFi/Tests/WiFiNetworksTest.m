#import <Foundation/Foundation.h>
#import "../WiFiNetworks.h"
#include <stdlib.h>
#include <stdio.h>

@interface WiFiNetworks (Testing)
- (NSString *)wpa:(NSArray *)arguments;
- (BOOL)scan;
- (BOOL)waitFor:(NSString *)identifier;
- (NSString *)address;
- (BOOL)hasRoute;
- (NSString *)renew;
@end

@interface Fixture : WiFiNetworks
{
@public
  NSString *current;
  NSString *ssidHex;
  NSMutableDictionary *profiles;
  NSMutableDictionary *keys;
  NSMutableDictionary *labels;
  NSMutableSet *disabled;
  NSUInteger renewals;
  NSUInteger scans;
  BOOL associationFails;
  BOOL dhcpFails;
}
@end

@implementation Fixture
- (instancetype)initWithSettings:(NSDictionary *)settings
{
  self = [super initWithSettings:settings];
  if (self) {
    current = [@"0" retain];
    profiles = [@{@"0":@"Home", @"7":@"Office", @"8":@"Disabled"} mutableCopy];
    keys = [@{@"0":@"WPA-PSK", @"7":@"WPA-EAP", @"8":@"WPA-PSK"} mutableCopy];
    labels = [NSMutableDictionary new];
    disabled = [[NSMutableSet alloc] initWithObjects:@"8",nil];
  }
  return self;
}
- (void)dealloc
{
  [current release];
  [ssidHex release];
  [profiles release];
  [keys release];
  [labels release];
  [disabled release];
  [super dealloc];
}
- (BOOL)scan { scans++; return YES; }
- (BOOL)waitFor:(NSString *)identifier { return [current isEqual:identifier]; }
- (NSString *)address { return current ? @"192.0.2.50" : nil; }
- (BOOL)hasRoute { return current != nil; }
- (NSString *)renew
{
  renewals++;
  if (dhcpFails) return @"DHCP failure";
  refreshLease = NO;
  return @"Lease renewed";
}
- (NSString *)wpa:(NSArray *)arguments
{
  NSString *operation = arguments[0];
  NSString *identifier = [arguments count] > 1 ? arguments[1] : nil;
  if ([operation isEqual:@"list_networks"]) {
    NSMutableString *result = [NSMutableString stringWithString:@"network id / ssid / bssid / flags"];
    for (NSString *key in profiles)
      [result appendFormat:@"\n%@\t%@\tany\t%@",key,profiles[key],
        [disabled containsObject:key] ? @"[DISABLED]" : [current isEqual:key] ? @"[CURRENT]" : @""];
    return result;
  }
  if ([operation isEqual:@"scan_results"])
    return @"bssid / frequency / signal level / flags / ssid\n"
      @"02:00:00:00:00:01\t2412\t-67\t[ESS]\t_Free JFK WiFi\n"
      @"02:00:00:00:00:02\t2412\t-41\t[ESS]\t_Free JFK WiFi\n"
      @"02:00:00:00:00:03\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\t_Free JFK WiFi\n"
      @"02:00:00:00:00:04\t2412\t-52\t[WPA2-PSK-CCMP][ESS]\tHome\n"
      @"02:00:00:00:00:05\t2412\t-54\t[OWE-TRANS][ESS]\tEnhanced\n"
      @"02:00:00:00:00:06\t2412\t-55\t[ESS]\tCafe\\x09\\x80";
  if ([operation isEqual:@"status"])
    return current ? [NSString stringWithFormat:@"id=%@\nssid=%@\nwpa_state=COMPLETED",
      current,profiles[current]] : @"wpa_state=SCANNING";
  if ([operation isEqual:@"signal_poll"]) return @"RSSI=-48\nLINKSPEED=86";
  if ([operation isEqual:@"get_network"]) {
    if ([arguments[2] isEqual:@"key_mgmt"]) return keys[identifier] ?: @"FAIL";
    if ([arguments[2] isEqual:@"id_str"]) return labels[identifier] ?: @"FAIL";
    abort();
  }
  if ([operation isEqual:@"add_network"]) {
    profiles[@"9"] = @"";
    [disabled addObject:@"9"];
    return @"9";
  }
  if ([operation isEqual:@"set_network"]) {
    if ([arguments[2] isEqual:@"ssid"]) {
      [ssidHex release];
      ssidHex = [arguments[3] copy];
      profiles[identifier] = @"_Free JFK WiFi";
    } else if ([arguments[2] isEqual:@"key_mgmt"]) keys[identifier] = arguments[3];
    else if ([arguments[2] isEqual:@"id_str"]) labels[identifier] = arguments[3];
    else abort();
    return @"OK";
  }
  if ([operation isEqual:@"select_network"]) {
    [disabled addObjectsFromArray:[profiles allKeys]];
    [disabled removeObject:identifier];
    [current release];
    current = associationFails ? nil : [identifier copy];
    return @"OK";
  }
  if ([operation isEqual:@"remove_network"]) {
    [profiles removeObjectForKey:identifier];
    [keys removeObjectForKey:identifier];
    [labels removeObjectForKey:identifier];
    [disabled removeObject:identifier];
    if ([current isEqual:identifier]) {
      [current release];
      current = nil;
    }
    return @"OK";
  }
  if ([operation isEqual:@"enable_network"]) {
    [disabled removeObject:identifier];
    return @"OK";
  }
  if ([operation isEqual:@"disable_network"]) {
    [disabled addObject:identifier];
    return @"OK";
  }
  fprintf(stderr,"Unexpected command: %s\n",[operation UTF8String]);
  abort();
}
@end

static void check(BOOL condition, const char *message)
{
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", message);
    exit(1);
  }
  printf("PASS: %s\n", message);
}
static NSDictionary *findRow(NSDictionary *result, NSString *name, NSString *security)
{
  for (NSDictionary *row in result[@"rows"])
    if ([row[@"name"] isEqual:name] && (!security || [row[@"security"] isEqual:security])) return row;
  return nil;
}

int main(void)
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  Fixture *fixture = [[Fixture alloc] initWithSettings:@{@"Interface":@"wlan0", @"WPACli":@"/usr/sbin/wpa_cli"}];
  NSDictionary *link = [fixture linkStatus];
  check([link[@"available"] boolValue] && [link[@"associated"] boolValue] &&
    [link[@"current"] isEqual:@"Home"] && [link[@"address"] isEqual:@"192.0.2.50"] &&
    [link[@"signal"] isEqual:@"-48"] && fixture->scans == 0 && fixture->renewals == 0,
    "Dock status observes the link without scanning or renewing DHCP");
  NSDictionary *result = [fixture perform:@"scan" network:nil];
  NSDictionary *open = findRow(result, @"_Free JFK WiFi", @"Open");
  NSDictionary *office = findRow(result, @"Office", @"Enterprise");
  NSDictionary *odd = findRow(result, @"Cafe\\x09\\x80", @"Open");
  const unsigned char oddBytes[] = {'C','a','f','e','\t',0x80};
  check([odd[@"ssid"] isEqual:[NSData dataWithBytes:oddBytes length:sizeof(oddBytes)]],
    "non-UTF-8 and control bytes are preserved independently of the display name");
  check(fixture->scans == 1 && [fixture->current isEqual:@"0"] && fixture->renewals == 0,
    "scanning preserves association and does not restart DHCP");
  check([open[@"signal"] integerValue] == -41 && findRow(result, @"_Free JFK WiFi", @"WPA") &&
    findRow(result, @"Enhanced", @"Enhanced Open") && office && !office[@"signal"],
    "group by SSID and security, keep the strongest BSS and show out-of-range saved profiles");
  result = [fixture perform:@"join" network:open];
  check([fixture->ssidHex isEqual:@"5f46726565204a464b2057694669"] &&
    [fixture->keys[@"9"] isEqual:@"NONE"] && [fixture->current isEqual:@"9"] && fixture->renewals == 1,
    "Join Once preserves the SSID bytes and renews DHCP only after association");
  result = [fixture perform:@"previous" network:nil];
  check([fixture->current isEqual:@"0"] && !fixture->profiles[@"9"], "return restores the previous profile and removes the temporary one");
  result = [fixture perform:@"automatic" network:nil];
  check(![result[@"automatic"] boolValue] && [fixture->disabled isEqualToSet:[NSSet setWithObject:@"8"]],
    "automatic selection restores previous eligibility and leaves the disabled profile disabled");

  fixture->associationFails = YES;
  NSUInteger renewals = fixture->renewals;
  result = [fixture perform:@"join" network:open];
  check([result[@"message"] hasPrefix:@"Association failed."] && [result[@"previous"] boolValue] &&
    !fixture->profiles[@"9"] && fixture->renewals == renewals,
    "failed association removes the temporary profile, offers rollback, and skips DHCP");
  fixture->associationFails = NO;
  [fixture perform:@"previous" network:nil];
  [fixture perform:@"automatic" network:nil];

  fixture->dhcpFails = YES;
  result = [fixture perform:@"join" network:office];
  check([fixture->current isEqual:@"7"] && [result[@"message"] isEqual:@"DHCP failure"] &&
    [result[@"address"] length] == 0, "DHCP failure suppresses a stale lease without calling association a failure");
  fixture->profiles[@"7"] = @"Different SSID";
  result = [fixture perform:@"join" network:office];
  check([result[@"message"] hasPrefix:@"The saved profile changed."], "stale profile selection is rejected");

  [fixture release];
  [pool drain];
  return 0;
}
