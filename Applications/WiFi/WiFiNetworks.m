#import "WiFiNetworks.h"
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static NSString *command(NSString *path, NSArray *arguments, NSInteger timeout)
{
  if (![path isAbsolutePath]) return nil;
  char name[] = "/tmp/NextSpaceWiFi.XXXXXX";
  int fd = mkstemp(name);
  if (fd < 0) return nil;
  unlink(name);
  NSFileHandle *output = [[[NSFileHandle alloc] initWithFileDescriptor:fd closeOnDealloc:YES] autorelease];
  NSFileHandle *null = [NSFileHandle fileHandleWithNullDevice];
  NSTask *task = [[[NSTask alloc] init] autorelease];
  @try {
    [task setLaunchPath:@"/bin/timeout"];
    [task setArguments:[@[@"-k", @"1", [@(timeout) stringValue], path] arrayByAddingObjectsFromArray:arguments]];
    [task setStandardInput:null];
    [task setStandardOutput:output];
    [task setStandardError:null];
    [task launch];
    [task waitUntilExit];
    if ([task terminationStatus] != 0) return nil;
    [output seekToFileOffset:0];
    NSData *data = [output readDataOfLength:262145];
    if ([data length] > 262144) return nil;
    // The control protocol escapes bytes that are not safe to display.
    return [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
  } @catch (NSException *exception) {
    return nil;
  } @finally {
    [output closeFile];
  }
}

static NSDictionary *propertyLines(NSString *output)
{
  NSMutableDictionary *values = [NSMutableDictionary dictionary];
  for (NSString *line in [output componentsSeparatedByString:@"\n"]) {
    NSRange split = [line rangeOfString:@"="];
    if (split.location != NSNotFound)
      [values setObject:[line substringFromIndex:split.location + 1] forKey:[line substringToIndex:split.location]];
  }
  return values;
}

static int hexDigit(unsigned char ch)
{
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

static NSData *ssidBytes(NSString *encoded)
{
  if (!encoded) return nil;
  NSData *source = [encoded dataUsingEncoding:NSUTF8StringEncoding];
  NSMutableData *result = [NSMutableData data];
  const unsigned char *bytes = [source bytes];
  NSUInteger length = [source length];
  for (NSUInteger index = 0; index < length; index++) {
    unsigned char value = bytes[index];
    if (value == '\\' && index + 1 < length) {
      unsigned char next = bytes[index + 1];
      if (next == 'x' && index + 3 < length) {
        int high = hexDigit(bytes[index + 2]);
        int low = hexDigit(bytes[index + 3]);
        if (high >= 0 && low >= 0) {
          value = high * 16 + low;
          index += 3;
        }
      } else if (next == '\\' || next == '"' || next == 'n' || next == 'r' || next == 't' || next == 'e') {
        value = next == 'n' ? '\n' : next == 'r' ? '\r' : next == 't' ? '\t' : next == 'e' ? 27 : next;
        index++;
      }
    }
    [result appendBytes:&value length:1];
  }
  return result;
}

static NSString *displaySSID(NSString *encoded)
{
  NSString *decoded = [[[NSString alloc] initWithData:ssidBytes(encoded) encoding:NSUTF8StringEncoding] autorelease];
  if (!decoded || [decoded rangeOfCharacterFromSet:[NSCharacterSet controlCharacterSet]].location != NSNotFound)
    return encoded;
  return decoded;
}

static NSString *networkSecurity(NSString *flags)
{
  if ([flags containsString:@"OWE"]) return @"Enhanced Open";
  if ([flags containsString:@"EAP"]) return @"Enterprise";
  if ([flags containsString:@"SAE"]) return @"WPA3";
  if ([flags containsString:@"WPA"] || [flags containsString:@"RSN"]) return @"WPA";
  if ([flags containsString:@"WEP"]) return @"WEP";
  // Only known non-security flags are eligible for Join Once.
  NSScanner *scan = [NSScanner scannerWithString:flags];
  BOOL ess = NO;
  while (![scan isAtEnd]) {
    NSString *flag = nil;
    if (![scan scanString:@"[" intoString:NULL] || ![scan scanUpToString:@"]" intoString:&flag] ||
        ![scan scanString:@"]" intoString:NULL]) return @"Other";
    if ([flag isEqualToString:@"ESS"]) ess = YES;
    else if (![flag isEqualToString:@"WPS"] && ![flag isEqualToString:@"P2P"]) return @"Other";
  }
  return ess ? @"Open" : @"Other";
}

static BOOL numericID(NSString *identifier)
{
  return [identifier length] && [identifier rangeOfCharacterFromSet:
    [[NSCharacterSet characterSetWithCharactersInString:@"0123456789"] invertedSet]].location == NSNotFound;
}

NSDictionary *WiFiLoadSettings(NSBundle *bundle)
{
  NSString *path = [bundle pathForResource:@"WiFiWidget" ofType:@"plist"];
  NSDictionary *defaults = path ? [NSDictionary dictionaryWithContentsOfFile:path] : nil;
  NSMutableDictionary *settings = [NSMutableDictionary dictionaryWithDictionary:defaults ?: @{}];
  NSString *userPath = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences/WiFiWidget.plist"];
  if ([[NSFileManager defaultManager] fileExistsAtPath:userPath]) {
    NSDictionary *user = [NSDictionary dictionaryWithContentsOfFile:userPath];
    if (!user) return nil;
    [settings addEntriesFromDictionary:user];
  }
  return settings;
}

@implementation WiFiNetworks
- (instancetype)initWithSettings:(NSDictionary *)settings
{
  self = [super init];
  if (self) {
    id device = [settings objectForKey:@"Interface"];
    id executable = [settings objectForKey:@"WPACli"];
    if (![device isKindOfClass:[NSString class]] || ![device hasPrefix:@"wlan"] ||
        !numericID([device substringFromIndex:4]) ||
        ![executable isKindOfClass:[NSString class]] || ![executable isAbsolutePath]) {
      [self release];
      return nil;
    }
    interface = [device copy];
    client = [executable copy];
    temporary = [NSMutableDictionary new];
  }
  return self;
}
- (void)dealloc
{
  [interface release];
  [client release];
  [eligible release];
  [previous release];
  [temporary release];
  [super dealloc];
}
- (NSString *)wpa:(NSArray *)arguments
{
  NSString *output = command(client, [@[@"-i", interface] arrayByAddingObjectsFromArray:arguments], 2);
  return [output stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]];
}
- (BOOL)accept:(NSArray *)arguments { return [[self wpa:arguments] isEqualToString:@"OK"]; }
- (NSDictionary *)saved
{
  NSString *output = [self wpa:@[@"list_networks"]];
  if (![output hasPrefix:@"network id"]) return nil;
  NSMutableDictionary *rows = [NSMutableDictionary dictionary];
  for (NSString *line in [output componentsSeparatedByString:@"\n"]) {
    NSArray *columns = [line componentsSeparatedByString:@"\t"];
    if ([columns count] < 4 || !numericID(columns[0])) continue;
    rows[columns[0]] = @{@"id":columns[0], @"ssid":ssidBytes(columns[1]),
      @"name":displaySSID(columns[1]), @"flags":columns[3], @"bssid":columns[2]};
  }
  return rows;
}
// Use an attached control socket only to wait for scan completion. Requests
// and profile operations continue to use wpa_cli.
- (BOOL)scan
{
  char directory[] = "/tmp/NextSpaceWiFi-scan.XXXXXX";
  if (!mkdtemp(directory)) return NO;
  struct sockaddr_un local = {0};
  struct sockaddr_un remote = {0};
  local.sun_family = remote.sun_family = AF_UNIX;
  snprintf(local.sun_path, sizeof(local.sun_path), "%s/event", directory);
  snprintf(remote.sun_path, sizeof(remote.sun_path), "/var/run/wpa_supplicant/%s",
    [interface UTF8String]);
  int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
  BOOL finished = NO;
  if (fd >= 0 && bind(fd, (struct sockaddr *)&local, sizeof(local)) == 0 &&
      connect(fd, (struct sockaddr *)&remote, sizeof(remote)) == 0 &&
      send(fd, "ATTACH", 6, 0) == 6) {
    struct pollfd poller = {fd, POLLIN, 0};
    char response[2048];
    ssize_t count = poll(&poller, 1, 500) > 0 ? recv(fd, response, sizeof(response) - 1, 0) : -1;
    if (count >= 2 && memcmp(response, "OK", 2) == 0) {
      NSString *reply = [self wpa:@[@"scan"]];
      if ([reply isEqual:@"OK"] || [reply isEqual:@"FAIL-BUSY"]) {
        struct timespec start, now;
        clock_gettime(CLOCK_MONOTONIC, &start);
        do {
          if (poll(&poller, 1, 200) > 0) {
            count = recv(fd, response, sizeof(response) - 1, 0);
            if (count <= 0) break;
            response[count] = 0;
            if (strstr(response, "CTRL-EVENT-SCAN-RESULTS")) {
              finished = YES;
              break;
            }
            if (strstr(response, "CTRL-EVENT-SCAN-FAILED")) break;
          }
          clock_gettime(CLOCK_MONOTONIC, &now);
        } while (now.tv_sec - start.tv_sec < 7);
      }
      send(fd, "DETACH", 6, 0);
    }
  }
  if (fd >= 0) close(fd);
  unlink(local.sun_path);
  rmdir(directory);
  return finished;
}
- (NSDictionary *)accessPoints
{
  NSString *output = [self wpa:@[@"scan_results"]];
  if (![output hasPrefix:@"bssid"]) return nil;
  NSMutableDictionary *groups = [NSMutableDictionary dictionary];
  for (NSString *line in [output componentsSeparatedByString:@"\n"]) {
    NSArray *columns = [line componentsSeparatedByString:@"\t"];
    if ([columns count] < 5) continue;
    NSData *ssid = ssidBytes(columns[4]);
    if (![ssid length] || [ssid length] > 32) continue;
    NSString *security = networkSecurity(columns[3]);
    NSArray *key = @[ssid, security];
    NSInteger signal = [columns[2] integerValue];
    NSNumber *old = groups[key][@"signal"];
    if (!old || signal > [old integerValue])
      groups[key] = @{@"ssid":ssid, @"name":displaySSID(columns[4]), @"security":security, @"signal":@(signal)};
  }
  return groups;
}
- (BOOL)same:(NSDictionary *)first as:(NSDictionary *)second
{
  return first && second && [first[@"id"] isEqual:second[@"id"]] &&
    [first[@"ssid"] isEqual:second[@"ssid"]] && [first[@"bssid"] isEqual:second[@"bssid"]];
}
- (BOOL)isTemporary:(NSDictionary *)row
{
  NSString *identifier = row[@"id"];
  if (!identifier) return NO;
  NSDictionary *profile = temporary[identifier];
  if (![self same:row as:profile]) return NO;
  return [[self wpa:@[@"get_network", identifier, @"id_str"]] isEqual:profile[@"label"]];
}
- (BOOL)cleanTemporaryUnlessCurrent:(NSDictionary *)status
{
  if (![temporary count]) return YES;
  NSDictionary *live = [self saved];
  if (!live) return NO;
  BOOL cleaned = YES;
  for (NSString *identifier in [temporary allKeys]) {
    if ([status[@"id"] isEqual:identifier]) continue;
    if ([self isTemporary:live[identifier]] && ![self accept:@[@"remove_network", identifier]]) {
      cleaned = NO;
      continue;
    }
    [temporary removeObjectForKey:identifier];
  }
  return cleaned;
}
- (NSArray *)rows:(NSDictionary *)saved nearby:(NSDictionary *)nearby
{
  NSMutableArray *profiles = [NSMutableArray array];
  NSMutableArray *accessPoints = [NSMutableArray array];
  NSArray *sorted = [[nearby allValues] sortedArrayUsingDescriptors:
    @[[NSSortDescriptor sortDescriptorWithKey:@"signal" ascending:NO],
      [NSSortDescriptor sortDescriptorWithKey:@"name" ascending:YES selector:@selector(localizedCaseInsensitiveCompare:)]]];
  for (NSDictionary *profile in [[saved allValues] sortedArrayUsingDescriptors:
      @[[NSSortDescriptor sortDescriptorWithKey:@"name" ascending:YES selector:@selector(localizedCaseInsensitiveCompare:)]]]) {
    if ([self isTemporary:profile]) continue;
    NSString *keyManagement = [self wpa:@[@"get_network", profile[@"id"], @"key_mgmt"]];
    if (!keyManagement || [keyManagement isEqualToString:@"FAIL"]) continue;
    NSString *security = [keyManagement isEqualToString:@"NONE"] ? @"Open" :
      [keyManagement containsString:@"OWE"] ? @"Enhanced Open" :
      [keyManagement containsString:@"EAP"] ? @"Enterprise" : @"Secured";
    NSMutableDictionary *row = [NSMutableDictionary dictionaryWithDictionary:profile];
    row[@"keyManagement"] = keyManagement;
    row[@"security"] = security;
    for (NSDictionary *ap in sorted) {
      BOOL matches = [security isEqual:ap[@"security"]] ||
        ([security isEqualToString:@"Secured"] && [@[@"WPA", @"WPA3", @"WEP"] containsObject:ap[@"security"]]);
      if (matches && [profile[@"ssid"] isEqual:ap[@"ssid"]]) {
        row[@"signal"] = ap[@"signal"];
        break;
      }
    }
    [profiles addObject:row];
  }
  for (NSDictionary *ap in sorted) {
    BOOL represented = NO;
    for (NSDictionary *profile in profiles) {
      if ([profile[@"ssid"] isEqual:ap[@"ssid"]] && [profile[@"security"] isEqual:ap[@"security"]]) {
        represented = YES;
        break;
      }
    }
    if (!represented) [accessPoints addObject:ap];
  }
  return [profiles arrayByAddingObjectsFromArray:accessPoints];
}
- (NSString *)address
{
  NSString *output = command(@"/sbin/ifconfig", @[interface, @"inet"], 2);
  for (NSString *line in [output componentsSeparatedByString:@"\n"]) {
    NSScanner *scanner = [NSScanner scannerWithString:line];
    NSString *address = nil;
    if ([scanner scanString:@"inet " intoString:NULL] &&
        [scanner scanUpToCharactersFromSet:[NSCharacterSet whitespaceCharacterSet] intoString:&address] &&
        ![address hasPrefix:@"169.254."] && ![address isEqualToString:@"0.0.0.0"]) return address;
  }
  return nil;
}
- (BOOL)hasRoute
{
  NSString *route = command(@"/sbin/route", @[@"-n", @"get", @"-inet", @"default"], 2);
  for (NSString *line in [route componentsSeparatedByString:@"\n"]) {
    NSString *trimmed = [line stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    if ([trimmed hasPrefix:@"interface:"])
      return [[[trimmed substringFromIndex:10] stringByTrimmingCharactersInSet:
        [NSCharacterSet whitespaceCharacterSet]] isEqual:interface];
  }
  return NO;
}
- (NSDictionary *)state { return propertyLines([self wpa:@[@"status"]]); }
// The Dock tile only observes the link. Profile state and recovery live in Preferences.
- (NSDictionary *)linkStatus
{
  NSDictionary *status = [self state];
  NSString *state = status[@"wpa_state"];
  if (![state isEqual:@"COMPLETED"]) return @{@"available":@([state length] > 0)};

  NSDictionary *signal = propertyLines([self wpa:@[@"signal_poll"]]);
  NSString *rssi = signal[@"RSSI"];
  NSScanner *scanner = rssi ? [NSScanner scannerWithString:rssi] : nil;
  int dbm;
  NSString *level = [scanner scanInt:&dbm] && [scanner isAtEnd] && dbm <= 0 && dbm >= -127
    ? [NSString stringWithFormat:@"%d", dbm] : @"";
  return @{@"available":@(YES), @"associated":@(YES), @"current":displaySSID(status[@"ssid"]) ?: @"",
           @"address":[self address] ?: @"", @"signal":level};
}
- (NSString *)renew
{
  [[NSNotificationCenter defaultCenter] postNotificationName:@"WiFiAcquiringAddress" object:self];
  NSString *output = command(@"/usr/local/bin/doas",
      @[@"-n", @"/usr/sbin/service", @"dhclient", @"restart", interface], 20);
  if (!output) return @"Associated. DHCP renewal failed or was unavailable.";
  for (NSUInteger attempt = 0; attempt < 10 && ![self address]; attempt++)
    [NSThread sleepForTimeInterval:0.3];
  if (![self address]) return @"Associated. Waiting for an IPv4 DHCP lease.";
  refreshLease = NO;
  if (![self hasRoute]) return @"IPv4 acquired. No default route over Wi-Fi.";
  return @"Connected to Wi-Fi. Internet access has not been checked.";
}
- (BOOL)waitFor:(NSString *)identifier
{
  for (NSUInteger attempt = 0; attempt < 24; attempt++) {
    NSDictionary *state = [self state];
    if ([state[@"id"] isEqual:identifier] && [state[@"wpa_state"] isEqual:@"COMPLETED"]) return YES;
    [NSThread sleepForTimeInterval:0.5];
  }
  return NO;
}
- (void)remember:(NSDictionary *)saved current:(NSDictionary *)status
{
  if (!eligible) eligible = [saved copy];
  [previous release];
  previous = [saved[status[@"id"] ?: @""] copy];
}
- (NSString *)restoreAutomatic
{
  if (!eligible) return @"Automatic selection is already enabled.";
  NSDictionary *live = [self saved];
  if (!live) return @"Could not read saved profiles. Try again.";
  BOOL restored = YES;
  for (NSString *identifier in live) {
    NSDictionary *row = live[identifier];
    if ([self isTemporary:row]) continue;
    NSDictionary *original = eligible[identifier];
    if (![self same:row as:original] || [row[@"flags"] containsString:@"P2P-PERSISTENT"]) continue;
    BOOL wasDisabled = [original[@"flags"] containsString:@"DISABLED"];
    BOOL nowDisabled = [row[@"flags"] containsString:@"DISABLED"];
    if (wasDisabled != nowDisabled &&
        ![self accept:@[wasDisabled ? @"disable_network" : @"enable_network", identifier]])
      restored = NO;
  }
  if (!restored) return @"Some saved profiles could not be restored. Try again.";
  if (![self cleanTemporaryUnlessCurrent:nil])
    return @"Could not remove the temporary profile. Try again.";
  [eligible release]; eligible = nil;
  [previous release]; previous = nil;
  refreshLease = NO;
  return @"Automatic selection resumed.";
}
- (NSString *)join:(NSDictionary *)network
{
  NSDictionary *saved = [self saved];
  NSDictionary *state = [self state];
  if (!saved) return @"Cannot read saved Wi-Fi profiles.";
  NSString *identifier = network[@"id"];
  if (identifier) {
    if (![self same:network as:saved[identifier]] ||
        ![[self wpa:@[@"get_network", identifier, @"key_mgmt"]] isEqual:network[@"keyManagement"]])
      return @"The saved profile changed. Rescan before selecting it.";
    if ([state[@"id"] isEqual:identifier] && [state[@"wpa_state"] isEqual:@"COMPLETED"])
      return [self address] && !refreshLease ? @"Already connected to this Wi-Fi network." : [self renew];
  } else {
    NSDictionary *ap = [self accessPoints][@[network[@"ssid"], @"Open"]];
    if (!ap) return @"This open network is no longer in the scan results.";
    NSDictionary *currentTemporary = temporary[state[@"id"] ?: @""];
    if ([currentTemporary[@"ssid"] isEqual:network[@"ssid"]] &&
        [self isTemporary:saved[state[@"id"]]])
      return [self address] && !refreshLease ? @"Already connected to this hotspot." : [self renew];
    [self cleanTemporaryUnlessCurrent:state];
    identifier = [self wpa:@[@"add_network"]];
    if (!numericID(identifier)) return @"Could not create a temporary Wi-Fi profile.";
    NSData *ssid = ap[@"ssid"];
    NSMutableString *hex = [NSMutableString string];
    const unsigned char *bytes = [ssid bytes];
    for (NSUInteger index = 0; index < [ssid length]; index++) [hex appendFormat:@"%02x", bytes[index]];
    NSString *label = [NSString stringWithFormat:@"\"nextspace-%@\"", [[NSUUID UUID] UUIDString]];
    if (![self accept:@[@"set_network", identifier, @"id_str", label]] ||
        ![self accept:@[@"set_network", identifier, @"ssid", hex]] ||
        ![self accept:@[@"set_network", identifier, @"key_mgmt", @"NONE"]]) {
      [self accept:@[@"remove_network", identifier]];
      return @"Could not configure the temporary open profile.";
    }
    temporary[identifier] = @{@"id":identifier, @"ssid":ssid, @"bssid":@"any", @"label":label};
  }
  [self remember:saved current:state];
  refreshLease = YES;
  if (![self accept:@[@"select_network", identifier]] || ![self waitFor:identifier]) {
    if (temporary[identifier] && [self isTemporary:[self saved][identifier]] &&
        [self accept:@[@"remove_network", identifier]])
      [temporary removeObjectForKey:identifier];
    return @"Association failed. Return to the previous network or resume automatic selection.";
  }
  [self cleanTemporaryUnlessCurrent:[self state]];
  return [self renew];
}
- (NSDictionary *)perform:(NSString *)operation network:(NSDictionary *)network
{
  NSString *message = nil;
  if ([operation isEqual:@"scan"]) {
    if (![self scan]) message = @"Scan did not complete. Showing cached results.";
  } else if ([operation isEqual:@"join"]) {
    message = [self join:network];
  } else if ([operation isEqual:@"automatic"]) {
    message = [self restoreAutomatic];
  } else if ([operation isEqual:@"previous"]) {
    NSDictionary *live = previous ? [self saved][previous[@"id"]] : nil;
    refreshLease = YES;
    if ([self same:live as:previous] && [self accept:@[@"select_network", live[@"id"]]] &&
        [self waitFor:live[@"id"]]) {
      [self cleanTemporaryUnlessCurrent:[self state]];
      message = [self renew];
    } else message = @"The previous network could not be restored. Try automatic selection.";
  } else if ([operation isEqual:@"dns"]) {
    if (![self address] || ![self hasRoute]) message = @"Wi-Fi needs an IPv4 address and default route before checking DNS.";
    else {
      NSString *answer = command(@"/usr/bin/drill", @[@"example.com", @"A"], 5);
      message = [answer containsString:@"rcode: NOERROR"] && [answer containsString:@"IN\tA\t"] ?
        @"DNS lookup succeeded. Internet access has not been checked." : @"DNS lookup failed or timed out.";
    }
  }
  NSDictionary *status = [self state];
  if ([status[@"wpa_state"] isEqual:@"COMPLETED"]) [self cleanTemporaryUnlessCurrent:status];
  if (![status count]) message = @"Cannot reach wpa_supplicant on the configured interface.";
  BOOL associated = [status[@"wpa_state"] isEqual:@"COMPLETED"];
  NSString *name = associated ? displaySSID(status[@"ssid"]) : nil;
  NSString *address = associated && !refreshLease ? [self address] : nil;
  BOOL defaultRoute = address && [self hasRoute];
  if (!message) {
    if (!associated) message = @"Not associated.";
    else if (!address) message = @"Associated. No IPv4 DHCP lease.";
    else if (!defaultRoute) message = @"IPv4 acquired. No default route over Wi-Fi.";
    else message = @"Connected to Wi-Fi.";
  }
  NSMutableDictionary *result = [NSMutableDictionary dictionaryWithDictionary:@{
    @"current":name ?: @"", @"address":address ?: @"", @"automatic":@(eligible != nil),
    @"previous":@(previous != nil), @"defaultRoute":@(defaultRoute)}];
  BOOL statusOnly = [operation isEqual:@"status"];
  if (!statusOnly || !associated) result[@"message"] = message;
  if (!statusOnly) result[@"rows"] = [self rows:[self saved] nearby:[self accessPoints]];
  return result;
}
@end
