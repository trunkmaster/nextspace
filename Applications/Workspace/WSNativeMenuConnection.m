/* Event-driven active-window metadata to the independent native host.
   SPDX-License-Identifier: GPL-2.0-or-later */
#import "WSNativeMenuConnection.h"
#import "WSShellConnection.h"
#import "WSDesktopApplications.h"
#import "nextspace-shell-v1-client-protocol.h"
#import <AppKit/NSApplication.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

NSString * const WSNativeMenuSelectionDidChangeNotification = @"WSNativeMenuSelectionDidChangeNotification";

static pid_t accessoryParentPID(pid_t pid)
{
  if (pid <= 1) return 0;
  char path[64], line[256];
  snprintf(path, sizeof(path), "/proc/%d/status", pid);
  FILE *status = fopen(path, "re");
  if (!status) return 0;
  int parent = 0;
  unsigned realUID = (unsigned)-1, effectiveUID = (unsigned)-1;
  while (fgets(line, sizeof(line), status)) {
    if (sscanf(line, "PPid: %d", &parent) == 1) continue;
    if (sscanf(line, "Uid: %u %u", &realUID, &effectiveUID) == 2) break;
  }
  fclose(status);
  return parent > 1 && realUID == getuid() && effectiveUID == getuid() ? parent : 0;
}

static NSString *windowApplicationID(NSDictionary *window)
{
  NSString *identifier = [window objectForKey:@"app_id"];
  return [identifier hasSuffix:@".desktop"] ? [identifier stringByDeletingPathExtension] : identifier;
}

static BOOL usableMenuWindow(NSDictionary *window)
{
  uint32_t excluded = NEXTSPACE_SHELL_V1_FLAGS_LEGACY | NEXTSPACE_SHELL_V1_FLAGS_MINIMIZED |
    NEXTSPACE_SHELL_V1_FLAGS_NOT_PRESENTED;
  return !([[window objectForKey:@"flags"] unsignedIntValue] & excluded);
}

static NSDictionary *menuSnapshot(NSDictionary *request, NSNumber *window, NSNumber *pid)
{
  NSMutableDictionary *snapshot = [[request mutableCopy] autorelease];
  [snapshot setObject:window ?: @0 forKey:@"focused_window"];
  [snapshot setObject:pid ?: @0 forKey:@"focused_pid"];
  return snapshot;
}

int WSConsumeNativeMenuDescriptor(void)
{
  static BOOL consumed = NO;
  if (consumed) return -1;
  consumed = YES;
  NSArray *arguments = [[NSProcessInfo processInfo] arguments];
  int descriptor = -1;
  for (NSUInteger index = 1; index < [arguments count]; index++) {
    if (![[arguments objectAtIndex:index] isEqual:@"--nextspace-native-menu-fd"]) continue;
    if (descriptor >= 0 || ++index == [arguments count]) return -1;
    const char *value = [[arguments objectAtIndex:index] UTF8String];
    if (!value || !*value) return -1;
    for (const char *p = value; *p; p++) if (*p < '0' || *p > '9') return -1;
    errno = 0; char *end;
    long parsed = strtol(value, &end, 10);
    if (errno || *end || parsed < 3 || parsed > INT_MAX) return -1;
    descriptor = (int)parsed;
    /* Mark immediately so even malformed duplicate arguments cannot leak it. */
    int flags = fcntl(descriptor, F_GETFD);
    if (flags < 0 || fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC) < 0) return -1;
  }
  return descriptor;
}

@implementation WSNativeMenuConnection
- (pid_t)hostPID { return _hostPID; }
- (pid_t)selectedHostPID
{
  return _descriptor >= 0 && !_waiting && [_desired isEqual:_sent] &&
    [[_desired objectForKey:@"operation"] isEqual:@"bind"] ? _hostPID : 0;
}
- (void)selectionChanged
{
  pid_t host = [self selectedHostPID];
  uint32_t owner = host > 0 ? [[_sent objectForKey:@"window"] unsignedIntValue] : 0;
  [_shell setDetachedMenuHost:host > 0 ? (uint32_t)host : 0 owner:owner];
  [[NSNotificationCenter defaultCenter] postNotificationName:
    WSNativeMenuSelectionDidChangeNotification object:self];
}
- (void)watchWrite:(BOOL)watch
{
  if (_watchingWrite == watch || _descriptor < 0) return;
  _watchingWrite = watch;
  for (NSString *mode in _modes) {
    void *descriptor = (void *)(intptr_t)_descriptor;
    if (watch) [_runLoop addEvent:descriptor type:ET_WDESC watcher:self forMode:mode];
    else [_runLoop removeEvent:descriptor type:ET_WDESC forMode:mode all:NO];
  }
}
- (void)sendDesired
{
  if (_descriptor < 0 || _waiting || [_desired isEqual:_sent]) return;
  NSData *bytes = [NSJSONSerialization dataWithJSONObject:_desired options:0 error:NULL];
  if (!bytes || [bytes length] > 8192) { [self invalidate]; return; }
  ssize_t count = send(_descriptor, [bytes bytes], [bytes length], MSG_DONTWAIT | MSG_NOSIGNAL);
  if (count < 0 && (errno == EAGAIN || errno == EINTR)) { [self watchWrite:YES]; return; }
  if (count != (ssize_t)[bytes length]) { [self invalidate]; return; }
  [self watchWrite:NO];
  [_sent release]; _sent = [_desired copy]; _waiting = YES;
}
- (NSDictionary *)menuForAccessoryWindow:(NSDictionary *)focused
{
  NSArray *windows = [_shell windows];
  NSNumber *parentID = [focused objectForKey:@"parent_id"];
  if (!parentID || [parentID unsignedIntValue] || !usableMenuWindow(focused)) return nil;

  /* A launcher may open a private companion process without an xdg parent.
     Only use an installed NoDisplay entry with the same launcher and a
     direct process relationship to the window exporting the menu. */
  NSString *accessoryID = windowApplicationID(focused);
  WSDesktopApplication *accessory = WSDesktopApplicationForID([accessoryID stringByAppendingPathExtension:@"desktop"]);
  NSString *executable = [accessory launcherExecutable];
  if ([accessory isVisible] || ![executable length]) return nil;
  pid_t parentPID = accessoryParentPID([[focused objectForKey:@"pid"] intValue]);
  if (!parentPID) return nil;

  NSMutableDictionary *owners = [NSMutableDictionary dictionary];
  for (NSDictionary *window in windows) {
    if ([[window objectForKey:@"pid"] intValue] != parentPID || !usableMenuWindow(window) ||
        ![[window objectForKey:@"appmenu_service"] length] || ![[window objectForKey:@"appmenu_path"] length]) continue;
    NSString *appID = windowApplicationID(window);
    if (![appID length] || ![accessoryID hasPrefix:[appID stringByAppendingString:@"."]]) continue;
    WSDesktopApplication *owner = WSVisibleDesktopApplicationForID([appID stringByAppendingPathExtension:@"desktop"]);
    if ([[owner launcherExecutable] isEqualToString:executable])
      [owners setObject:window forKey:[window objectForKey:@"id"]];
  }

  NSDictionary *ownerWindow = nil;
  for (NSNumber *identifier in _recentMenuWindows) {
    ownerWindow = [owners objectForKey:identifier];
    if (ownerWindow) break;
  }
  if (!ownerWindow && [owners count] == 1) ownerWindow = [[owners objectEnumerator] nextObject];
  if (!ownerWindow) return nil;
  uint32_t sourceID = [[focused objectForKey:@"id"] unsignedIntValue];
  uint32_t ownerID = [[ownerWindow objectForKey:@"id"] unsignedIntValue];
  if (sourceID != _focusReturnSource || ownerID != _focusReturnOwner) {
    _focusReturnSource = sourceID;
    _focusReturnOwner = ownerID;
    [_shell setFocusReturnForWindow:sourceID owner:ownerID];
  }
  NSString *title = windowApplicationID(ownerWindow);
  if ([title length] > 256) title = [title substringToIndex:256];
  return @{@"operation": @"bind", @"window": [ownerWindow objectForKey:@"id"],
    @"pid": [ownerWindow objectForKey:@"pid"], @"service": [ownerWindow objectForKey:@"appmenu_service"],
    @"path": [ownerWindow objectForKey:@"appmenu_path"], @"title": title};
}
- (void)windowsChanged:(NSNotification *)notification
{
  if (![_shell isConnected]) { [self invalidate]; return; }
  NSDictionary *focused = nil;
  for (NSDictionary *window in [_shell windows]) {
    if ([[window objectForKey:@"flags"] unsignedIntValue] & NEXTSPACE_SHELL_V1_FLAGS_FOCUSED) {
      focused = window;
      break;
    }
  }
  if (![_shell windowForID:@(_focusReturnSource)]) {
    _focusReturnSource = 0;
    _focusReturnOwner = 0;
  }
  for (NSUInteger index = [_recentMenuWindows count]; index > 0; index--) {
    if (![_shell windowForID:[_recentMenuWindows objectAtIndex:index - 1]])
      [_recentMenuWindows removeObjectAtIndex:index - 1];
  }
  NSDictionary *desired = [_shell activeApplicationMenu];
  NSNumber *directOwner = [desired objectForKey:@"window"];
  if (directOwner && ![directOwner isEqual:[_recentMenuWindows firstObject]]) {
    [_recentMenuWindows removeObject:directOwner];
    [_recentMenuWindows insertObject:directOwner atIndex:0];
  }
  if (!desired) desired = [self menuForAccessoryWindow:focused] ?: @{@"operation": @"clear"};
  NSNumber *identifier = [desired objectForKey:@"window"];
  if (identifier) {
    NSDictionary *window = [_shell windowForID:identifier];
    NSString *name = [WSDesktopApplicationForWindowID([window objectForKey:@"app_id"]) name];
    if (name) {
      NSMutableDictionary *named = [[desired mutableCopy] autorelease];
      [named setObject:[name length] > 256 ? [name substringToIndex:256] : name forKey:@"title"];
      desired = named;
    }
  }
  NSNumber *focusedID = [focused objectForKey:@"id"];
  NSNumber *focusedPID = [focused objectForKey:@"pid"];
  desired = menuSnapshot(desired, focusedID, focusedPID);
  if ([_rejected isEqual:desired]) desired = menuSnapshot(@{@"operation": @"clear"}, focusedID, focusedPID);
  else { [_rejected release]; _rejected = nil; }
  if ([_desired isEqual:desired]) return;
  [_desired release]; _desired = [desired copy];
  [self sendDesired];
  [self selectionChanged];
}
- (void)shellClosed:(NSNotification *)notification { [self invalidate]; }
- (id)initWithShell:(WSShellConnection *)shell fileDescriptor:(int)descriptor
{
  if (!(self = [super init])) { if (descriptor >= 0) close(descriptor); return nil; }
  _descriptor = descriptor;
  int type = 0, flags = fcntl(descriptor, F_GETFD);
  socklen_t length = sizeof(type), addressLength = sizeof(struct sockaddr_un);
  struct sockaddr_un address;
  if (!shell || ![shell isConnected] || descriptor < 0 || flags < 0 ||
      fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC) < 0 ||
      getsockopt(descriptor, SOL_SOCKET, SO_TYPE, &type, &length) < 0 || type != SOCK_SEQPACKET ||
      getpeername(descriptor, (struct sockaddr *)&address, &addressLength) < 0 || address.sun_family != AF_UNIX) {
    [self release]; return nil;
  }
  _shell = [shell retain]; _runLoop = [[NSRunLoop currentRunLoop] retain];
  _recentMenuWindows = [NSMutableArray new];
  _modes = [[NSArray alloc] initWithObjects:NSDefaultRunLoopMode, NSConnectionReplyMode,
    NSModalPanelRunLoopMode, NSEventTrackingRunLoopMode, nil];
  for (NSString *mode in _modes) [_runLoop addEvent:(void *)(intptr_t)_descriptor
    type:ET_RDESC watcher:self forMode:mode];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:self selector:@selector(windowsChanged:) name:WSShellWindowsDidChangeNotification object:shell];
  [center addObserver:self selector:@selector(windowsChanged:) name:WSDesktopApplicationsDidChange object:nil];
  [center addObserver:self selector:@selector(shellClosed:) name:WSShellConnectionDidCloseNotification object:shell];
  [self windowsChanged:nil];
  return self;
}
- (void)receivedEvent:(void *)data type:(RunLoopEventType)type extra:(void *)extra forMode:(NSString *)mode
{
  if (_descriptor < 0) return;
  if (type == ET_WDESC) { [self sendDesired]; return; }
  char buffer[1024];
  ssize_t count = recv(_descriptor, buffer, sizeof(buffer), MSG_DONTWAIT | MSG_TRUNC);
  if (count < 0 && (errno == EAGAIN || errno == EINTR)) return;
  if (count <= 0 || count > sizeof(buffer)) { [self invalidate]; return; }
  NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:
    [NSData dataWithBytes:buffer length:count] options:0 error:NULL];
  if ([reply isKindOfClass:[NSDictionary class]] && [[reply objectForKey:@"operation"] isEqual:@"host"]) {
    id pid = [reply objectForKey:@"pid"];
    if (![pid isKindOfClass:[NSNumber class]] || [pid longLongValue] < 0 ||
        [pid longLongValue] == 1 || [pid longLongValue] > INT_MAX) { [self invalidate]; return; }
    _hostPID = [pid intValue]; [self selectionChanged]; return;
  }
  if (![reply isKindOfClass:[NSDictionary class]] || ![[reply objectForKey:@"accepted"] isKindOfClass:[NSNumber class]]) {
    [self invalidate]; return;
  }
  if (!_waiting) { [self invalidate]; return; }
  _waiting = NO;
  if (![[reply objectForKey:@"accepted"] boolValue]) {
    NSLog(@"[Workspace] Native menu address rejected: %@", _sent);
    if ([[_sent objectForKey:@"operation"] isEqual:@"bind"] && [_desired isEqual:_sent]) {
      [_rejected release]; _rejected = [_sent copy];
      [_desired release];
      _desired = [menuSnapshot(@{@"operation": @"clear"}, [_sent objectForKey:@"focused_window"],
        [_sent objectForKey:@"focused_pid"]) copy];
    }
  }
  [self sendDesired];
  [self selectionChanged];
}
- (void)invalidate
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  if (_descriptor < 0) return;
  for (NSString *mode in _modes) {
    void *descriptor = (void *)(intptr_t)_descriptor;
    [_runLoop removeEvent:descriptor type:ET_RDESC forMode:mode all:NO];
    if (_watchingWrite) [_runLoop removeEvent:descriptor type:ET_WDESC forMode:mode all:NO];
  }
  close(_descriptor); _descriptor = -1; _watchingWrite = NO;
  _hostPID = 0; [self selectionChanged];
}
- (void)dealloc
{
  [self invalidate];
  [_shell release]; [_runLoop release]; [_modes release]; [_desired release]; [_sent release]; [_rejected release];
  [_recentMenuWindows release];
  [super dealloc];
}
@end
