/* -*- mode: objc -*- */
//
// Project: NEXTSPACE - SystemKit framework
//
// Copyright (C) 2014-2019 Sergii Stoian
//
// This application is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//
// This application is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Library General Public License for more details.
//
// You should have received a copy of the GNU General Public
// License along with this library; if not, write to the Free
// Software Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111 USA.
//

#import "OSEBusConnection.h"
#import "OSEBusMessage.h"
#import "OSEPower.h"

//-------------------------------------------------------------------------------
#pragma mark - Notifications
//-------------------------------------------------------------------------------
NSString *OSEPowerPropertiesDidChangeNotification = @"OSEPowerPropertiesDidChangeNotification";
NSString *OSEPowerLidDidChangeNotification = @"OSEPowerLidDidChangeNotification";
NSString *OSEPowerDeviceDidAddNotification = @"OSEPowerDeviceDidAddNotification";
NSString *OSEPowerDeviceDidRemoveNotification = @"OSEPowerDeviceDidRemoveNotification";

//-------------------------------------------------------------------------------
#pragma mark - OSEPower implementation
//-------------------------------------------------------------------------------
static OSEPower *systemPower = nil;

@implementation OSEPower (Private)

- (id)_propertyValueWithName:(NSString *)propertyName ofClass:(Class)resultClass 
{
  OSEBusMessage *message;
  id result = nil;

  message = [[OSEBusMessage alloc] initWithService:self
                                         interface:@"org.freedesktop.DBus.Properties"
                                            method:@"Get"
                                         arguments:@[ @"org.freedesktop.UPower", propertyName ]
                                         signature:@"ss"];
  result = [message send];
  [message release];

  if (result != nil) {
    if ([result isKindOfClass:resultClass]) {
      return result;
    } else {
      [result release];
      result = nil;
    }
  }

  return result;
}

@end

@interface OSEPower (PlatformSleep)
+ (BOOL)_requestSleep;
@end

@implementation OSEPower

+ (BOOL)sleep
{
  return [self _requestSleep];
}

+ (BOOL)_requestSuspendWithService:(const char *)service
                            object:(const char *)object
                         interface:(const char *)interface
{
  DBusError error = DBUS_ERROR_INIT;
  // The request runs on a worker thread. The shared connection dispatches signals on the UI run loop.
  DBusConnection *connection = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
  if (connection == NULL) {
    NSLog(@"Could not connect to the system bus for sleep: %s", error.message);
    dbus_error_free(&error);
    return NO;
  }
  dbus_connection_set_exit_on_disconnect(connection, FALSE);

  dbus_bool_t interactive = TRUE;
  DBusMessage *message = dbus_message_new_method_call(service, object, interface, "Suspend");
  DBusMessage *reply = NULL;
  if (message != NULL) {
    if (dbus_message_append_args(message, DBUS_TYPE_BOOLEAN, &interactive, DBUS_TYPE_INVALID)) {
      // Allow time for the service to ask the user to authenticate.
      reply = dbus_connection_send_with_reply_and_block(connection, message, 120000, &error);
    }
    dbus_message_unref(message);
  }

  BOOL accepted = reply != NULL;
  if (accepted) {
    dbus_message_unref(reply);
  } else {
    NSLog(@"Sleep request to %s failed: %s", service,
          dbus_error_is_set(&error) ? error.message : "could not prepare the request");
  }
  dbus_error_free(&error);
  dbus_connection_close(connection);
  dbus_connection_unref(connection);
  return accepted;
}

+ (id)sharedPower
{
  if (systemPower == nil) {
    systemPower = [[[self alloc] init] autorelease];
  }

  // NSDebugLLog(@"dealloc", @"OSEPower +shared: retain count %lu", [systemPower retainCount]);

  return systemPower;
}

- (id)init
{
  if (systemPower != nil) {
    return systemPower;
  }

  [super init];

  self.objectPath = @"/org/freedesktop/UPower";
  self.serviceName = @"org.freedesktop.UPower";

  return self;
}

- (void)dealloc
{
  NSDebugLLog(@"dealloc", @"OSEPower: -dealloc (retain count: %lu) (connection retain count: %lu)",
              [self retainCount], [self.connection retainCount]);
  systemPower = nil;
  [super dealloc];
}

//-------------------------------------------------------------------------------
#pragma mark - Battery
//-------------------------------------------------------------------------------
+ (OSEBatteryStatus)batteryStatus
{
  return [OSESystemInfo batteryStatus];
}

- (OSEBatteryStatus)batteryStatus
{
  return [[self class] batteryStatus];
}

- (unsigned int)batteryLife
{
  return [OSESystemInfo batteryLife];
}

- (unsigned char)batteryPercent
{
  return [OSESystemInfo batteryPercent];
}

- (BOOL)isUsingBattery
{
#if defined(FREEBSD)
  return [OSESystemInfo isUsingBattery];
#else
  BOOL isOnBattery = NO;
  NSNumber *result = [self _propertyValueWithName:@"OnBattery" ofClass:[NSNumber class]];

  if (result != nil) {
    isOnBattery = [result boolValue];
    [result release];
  }

  return isOnBattery;
#endif
}

//-------------------------------------------------------------------------------
#pragma mark - Laptop lid
//-------------------------------------------------------------------------------
- (BOOL)isLidPresent
{
  BOOL isLidPresent = NO;
  NSNumber *result = [self _propertyValueWithName:@"LidIsPresent" ofClass:[NSNumber class]];

  if (result != nil) {
    isLidPresent = [result boolValue];
    [result release];
  }

  return isLidPresent;
}

- (BOOL)isLidClosed
{
  BOOL isLidClosed = NO;
  NSNumber *result = [self _propertyValueWithName:@"LidIsClosed" ofClass:[NSNumber class]];

  if (result != nil) {
    isLidClosed = [result boolValue];
    [result release];
  }

  return isLidClosed;
}

//-------------------------------------------------------------------------------
#pragma mark - UPower D-Bus events
//-------------------------------------------------------------------------------
- (void)handleLidNotification:(NSDictionary *)info
{
  NSDebugLLog(@"UPower", @"UPower received notification with user info: %@", info);

  NSArray *message = info[@"Message"];  // s a{sv} as
  NSArray *properties = message[1];     // a{sv}
  id propertyValue;

  // NSLog(@"\t Properties has been changed for interface %@:", message[0]);
  for (NSDictionary *property in properties) {
    for (NSString *propertyName in [property allKeys]) {
      // propertyValue = property[propertyName];
      // NSLog(@"\t\t %@ = %@", propertyName, propertyValue);
      if ([propertyName isEqualToString:@"LidIsClosed"]) {
        [[NSNotificationCenter defaultCenter] postNotificationName:OSEPowerLidDidChangeNotification
                                                            object:self
                                                          userInfo:property];
      }
    }
  }
}

- (void)deviceAdded:(NSNotification *)aNotif
{
  NSDebugLLog(@"UPower", @"UPower received notification DeviceAdded: %@", aNotif.userInfo);

  [[NSNotificationCenter defaultCenter] postNotificationName:OSEPowerDeviceDidAddNotification
                                                      object:self
                                                    userInfo:aNotif.userInfo];
}

- (void)deviceRemoved:(NSNotification *)aNotif
{
  NSDebugLLog(@"UPower", @"UPower received notification with object: %@", aNotif.userInfo);

  [[NSNotificationCenter defaultCenter] postNotificationName:OSEPowerDeviceDidRemoveNotification
                                                      object:self
                                                    userInfo:aNotif.userInfo];
}

- (void)startEventsMonitor
{
  [self.connection addSignalObserver:self
                            selector:@selector(handleLidNotification:)
                              signal:@"PropertiesChanged"
                              object:self.objectPath
                           interface:@"org.freedesktop.DBus.Properties"];

  [self.connection addSignalObserver:self
                            selector:@selector(deviceAdded:)
                              signal:@"DeviceAdded"
                              object:self.objectPath
                           interface:@"org.freedesktop.UPower"];
  [self.connection addSignalObserver:self
                            selector:@selector(deviceRemoved:)
                              signal:@"DeviceRemoved"
                              object:self.objectPath
                           interface:@"org.freedesktop.UPower"];
}

- (void)stopEventsMonitor
{
  [self.connection removeSignalObserver:self
                                 signal:@"PropertiesChanged"
                                 object:self.objectPath
                              interface:@"org.freedesktop.DBus.Properties"];
  [self.connection removeSignalObserver:self
                                 signal:@"DeviceAdded"
                                 object:self.objectPath
                              interface:@"org.freedesktop.UPower"];
  [self.connection removeSignalObserver:self
                                 signal:@"DeviceRemoved"
                                 object:self.objectPath
                              interface:@"org.freedesktop.UPower"];
}

@end
