/* SPDX-License-Identifier: GPL-2.0-or-later */
#import "WSDesktopApplications.h"
#include <gtk/gtk.h>
#include <librsvg/rsvg.h>

NSString *const WSDesktopApplicationsDidChange = @"WSDesktopApplicationsDidChange";

static GtkIconTheme *preferredTheme, *breezeTheme;
static BOOL iconThemeChanged;

static void markIconThemeChanged(GtkIconTheme *theme, gpointer data)
{
  iconThemeChanged = YES;
}

static NSString *desktopString(const char *string)
{
  return string ? [NSString stringWithUTF8String:string] : nil;
}

static void dispatchDesktopEvents(void)
{
  for (int count = 0; count < 16 && g_main_context_iteration(NULL, FALSE); count++) {}
}

static void desktopApplicationActivated(GObject *source, GAsyncResult *result, gpointer data)
{
  NSTimer *dispatch = data;
  [dispatch invalidate];
  [dispatch release];
  GError *failure = NULL;
  if (!g_app_info_launch_uris_finish(G_APP_INFO(source), result, &failure)) {
    NSString *name = desktopString(g_app_info_get_name(G_APP_INFO(source)));
    NSString *message = failure ? desktopString(failure->message) : nil;
    NSString *detail = [NSString stringWithFormat:@"%@\n%@", name,
      message ?: NSLocalizedString(@"The application could not be activated.", @"")];
    // Present the alert after the GLib dispatch returns to AppKit.
    [NSTimer scheduledTimerWithTimeInterval:0 target:[WSDesktopApplication class]
      selector:@selector(showActivationFailure:) userInfo:detail repeats:NO];
  }
  g_clear_error(&failure);
}

static GtkIconTheme *desktopIconTheme(void)
{
  if (preferredTheme) return preferredTheme;

  preferredTheme = gtk_icon_theme_new();
  gchar *settingsPath = g_build_filename(g_get_user_config_dir(), "gtk-3.0", "settings.ini", NULL);
  GKeyFile *settings = g_key_file_new();
  gchar *themeName = NULL;
  if (g_key_file_load_from_file(settings, settingsPath, G_KEY_FILE_NONE, NULL))
    themeName = g_key_file_get_string(settings, "Settings", "gtk-icon-theme-name", NULL);
  gtk_icon_theme_set_custom_theme(preferredTheme, themeName && *themeName ? themeName : "Adwaita");
  // Keep the standard unthemed fallback even when GTK was built with another prefix.
  gtk_icon_theme_append_search_path(preferredTheme, "/usr/share/pixmaps");
  g_signal_connect(preferredTheme, "changed", G_CALLBACK(markIconThemeChanged), NULL);
  g_free(themeName);
  g_key_file_unref(settings);
  g_free(settingsPath);
  return preferredTheme;
}

static GtkIconInfo *lookupApplicationIcon(GIcon *icon)
{
  GtkIconLookupFlags flags = GTK_ICON_LOOKUP_FORCE_SIZE | GTK_ICON_LOOKUP_FORCE_SVG;
  GtkIconInfo *match = gtk_icon_theme_lookup_by_gicon_for_scale(
    desktopIconTheme(), icon, 48, 2, flags);
  if (match || !G_IS_THEMED_ICON(icon)) return match;

  // Some KDE entries name icons installed only by the Breeze theme.
  if (!breezeTheme) {
    breezeTheme = gtk_icon_theme_new();
    gtk_icon_theme_set_custom_theme(breezeTheme, "breeze");
    g_signal_connect(breezeTheme, "changed", G_CALLBACK(markIconThemeChanged), NULL);
  }
  return gtk_icon_theme_lookup_by_gicon_for_scale(breezeTheme, icon, 48, 2, flags);
}

static GdkPixbuf *loadApplicationIcon(GtkIconInfo *icon)
{
  const char *path = gtk_icon_info_get_filename(icon);
  if (!path || !g_str_has_suffix(path, ".svg")) return gtk_icon_info_load_icon(icon, NULL);

  // SVG icons also work on systems without the optional GdkPixbuf SVG loader.
  RsvgHandle *svg = rsvg_handle_new_from_file(path, NULL);
  if (!svg) return NULL;
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 96, 96);
  cairo_t *drawing = cairo_create(surface);
  RsvgRectangle viewport = {0, 0, 96, 96};
  GdkPixbuf *pixels = rsvg_handle_render_document(svg, drawing, &viewport, NULL) ?
    gdk_pixbuf_get_from_surface(surface, 0, 0, 96, 96) : NULL;
  cairo_destroy(drawing);
  cairo_surface_destroy(surface);
  g_object_unref(svg);
  return pixels;
}

@interface WSDesktopApplication ()
- (id)initWithInfo:(GDesktopAppInfo *)info;
- (void)invalidateImage;
@end

@implementation WSDesktopApplication
+ (void)dispatchActivation:(NSTimer *)timer
{
  dispatchDesktopEvents();
}
+ (void)showActivationFailure:(NSTimer *)timer
{
  NSAlert *alert = [[NSAlert alloc] init];
  [alert setMessageText:NSLocalizedString(@"Could Not Open Application", @"")];
  [alert setInformativeText:[timer userInfo]];
  [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
  [alert runModal];
  [alert release];
}
- (id)initWithInfo:(GDesktopAppInfo *)info
{
  if ((self = [super init])) _info = g_object_ref(info);
  return self;
}
- (void)dealloc
{
  g_object_unref(_info);
  [_image release];
  [super dealloc];
}
- (NSString *)identifier { return desktopString(g_app_info_get_id(G_APP_INFO(_info))); }
- (NSString *)name { return desktopString(g_app_info_get_name(G_APP_INFO(_info))) ?: [self identifier]; }
- (NSString *)launcherExecutable { return desktopString(g_app_info_get_executable(G_APP_INFO(_info))); }
- (BOOL)isVisible
{
  // The Applications catalog is an inventory of installed launchers.
  // OnlyShowIn and NotShowIn control desktop menu placement.
  return !g_desktop_app_info_get_nodisplay(_info);
}
- (void)invalidateImage
{
  [_image release];
  _image = nil;
}
- (NSImage *)image
{
  if (_image) return _image;

  GIcon *icon = g_app_info_get_icon(G_APP_INFO(_info));
  if (!icon) return nil;
  GtkIconInfo *match = lookupApplicationIcon(icon);
  if (!match) return nil;
  GdkPixbuf *pixels = loadApplicationIcon(match);
  g_object_unref(match);
  if (!pixels) return nil;

  gchar *buffer = NULL;
  gsize length = 0;
  if (gdk_pixbuf_save_to_buffer(pixels, &buffer, &length, "png", NULL, NULL)) {
    _image = [[NSImage alloc] initWithData:[NSData dataWithBytes:buffer length:length]];
    [_image setSize:NSMakeSize(gdk_pixbuf_get_width(pixels) / 2.0,
                              gdk_pixbuf_get_height(pixels) / 2.0)];
  }
  g_free(buffer);
  g_object_unref(pixels);
  return _image;
}
- (BOOL)launchWithError:(NSString **)error
{
  GError *failure = NULL;
  // Reopen by ID to respect an uninstall or an override since the grid was populated.
  GDesktopAppInfo *current = g_desktop_app_info_new([[self identifier] UTF8String]);
  BOOL launched = NO;
  if (current) {
    if (!g_desktop_app_info_get_is_hidden(current)) {
      if (g_desktop_app_info_get_boolean(current, "DBusActivatable")) {
        // The synchronous launch API returns before D-Bus answers Activate.
        NSTimer *dispatch = [NSTimer timerWithTimeInterval:0.05 target:[WSDesktopApplication class]
          selector:@selector(dispatchActivation:) userInfo:nil repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:dispatch forMode:NSRunLoopCommonModes];
        g_app_info_launch_uris_async(G_APP_INFO(current), NULL, NULL, NULL,
          desktopApplicationActivated, [dispatch retain]);
        launched = YES;
      } else {
        launched = g_app_info_launch(G_APP_INFO(current), NULL, NULL, &failure);
      }
    }
    g_object_unref(current);
  }
  if (!launched && error)
    *error = failure ? desktopString(failure->message) :
      NSLocalizedString(@"The application is no longer available.", @"");
  g_clear_error(&failure);
  return launched;
}
@end

static void indexAlias(NSMutableDictionary *aliases, NSString *name, WSDesktopApplication *app)
{
  if (![name length]) return;
  NSString *key = [name lowercaseString];
  id existing = [aliases objectForKey:key];
  [aliases setObject:existing && existing != app ? (id)[NSNull null] : app forKey:key];
}

static WSDesktopApplication *uniqueAlias(NSDictionary *aliases, NSString *key)
{
  id result = [aliases objectForKey:key];
  return result == [NSNull null] ? nil : result;
}

@interface WSDesktopApplicationCatalog : NSObject
{
@public
  NSDictionary *entries, *caseInsensitiveIDs, *startupClasses, *executables;
  NSArray *visible;
}
- (void)reload;
@end

static void desktopApplicationsChanged(GAppInfoMonitor *monitor, gpointer data)
{
  WSDesktopApplicationCatalog *catalog = data;
  [catalog reload];
  [[NSNotificationCenter defaultCenter] postNotificationName:WSDesktopApplicationsDidChange object:nil];
}

@implementation WSDesktopApplicationCatalog
- (id)init
{
  if (!(self = [super init])) return nil;
  GAppInfoMonitor *monitor = g_app_info_monitor_get();
  g_signal_connect(monitor, "changed", G_CALLBACK(desktopApplicationsChanged), self);
  // Workspace runs the AppKit event loop, while GIO's install notifications use GLib.
  [NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(dispatchChanges:)
    userInfo:nil repeats:YES];
  [self reload];
  return self;
}
- (void)dispatchChanges:(NSTimer *)timer
{
  // A package can publish its desktop entry before updating the icon theme.
  if (preferredTheme && gtk_icon_theme_rescan_if_needed(preferredTheme)) iconThemeChanged = YES;
  if (breezeTheme && gtk_icon_theme_rescan_if_needed(breezeTheme)) iconThemeChanged = YES;
  dispatchDesktopEvents();
  if (iconThemeChanged) {
    iconThemeChanged = NO;
    @synchronized (self) {
      for (WSDesktopApplication *app in [entries objectEnumerator]) [app invalidateImage];
    }
    [[NSNotificationCenter defaultCenter] postNotificationName:WSDesktopApplicationsDidChange object:nil];
  }
}
- (void)reload
{
  NSMutableDictionary *byID = [NSMutableDictionary dictionary];
  NSMutableDictionary *byFoldedID = [NSMutableDictionary dictionary];
  NSMutableDictionary *byClass = [NSMutableDictionary dictionary];
  NSMutableDictionary *byExecutable = [NSMutableDictionary dictionary];
  NSMutableArray *shown = [NSMutableArray array];
  GList *apps = g_app_info_get_all();
  for (GList *entry = apps; entry; entry = entry->next) {
    GDesktopAppInfo *info = G_DESKTOP_APP_INFO(entry->data);
    if (g_desktop_app_info_get_is_hidden(info)) continue;
    WSDesktopApplication *app = [[[WSDesktopApplication alloc] initWithInfo:info] autorelease];
    NSString *identifier = [app identifier];
    if (![identifier length]) continue;
    [byID setObject:app forKey:identifier];
    indexAlias(byFoldedID, identifier, app);
    indexAlias(byClass, desktopString(g_desktop_app_info_get_startup_wm_class(info)), app);
    // GTK may set the executable basename as app_id. Limit this fallback to the
    // main desktop entry, so entries such as Mousepad Preferences cannot take its place.
    NSString *executable = [desktopString(g_app_info_get_executable(G_APP_INFO(info))) lastPathComponent];
    NSString *stem = [[identifier stringByDeletingPathExtension] componentsSeparatedByString:@"."].lastObject;
    if (executable && [stem caseInsensitiveCompare:executable] == NSOrderedSame)
      indexAlias(byExecutable, executable, app);
    if ([app isVisible]) [shown addObject:app];
  }
  g_list_free_full(apps, g_object_unref);
  @synchronized (self) {
    [entries release]; entries = [byID copy];
    [caseInsensitiveIDs release]; caseInsensitiveIDs = [byFoldedID copy];
    [startupClasses release]; startupClasses = [byClass copy];
    [executables release]; executables = [byExecutable copy];
    [visible release]; visible = [shown copy];
  }
}
@end

static WSDesktopApplicationCatalog *desktopCatalog(void)
{
  static WSDesktopApplicationCatalog *catalog;
  @synchronized ([WSDesktopApplicationCatalog class]) {
    if (!catalog) catalog = [WSDesktopApplicationCatalog new];
  }
  return catalog;
}

NSArray *WSVisibleDesktopApplications(void)
{
  WSDesktopApplicationCatalog *catalog = desktopCatalog();
  @synchronized (catalog) {
    return [[catalog->visible retain] autorelease];
  }
}

WSDesktopApplication *WSDesktopApplicationForID(NSString *identifier)
{
  if (![identifier length]) return nil;
  WSDesktopApplicationCatalog *catalog = desktopCatalog();
  @synchronized (catalog) {
    return [[[catalog->entries objectForKey:identifier] retain] autorelease];
  }
}

WSDesktopApplication *WSVisibleDesktopApplicationForID(NSString *identifier)
{
  WSDesktopApplication *app = WSDesktopApplicationForID(identifier);
  return [app isVisible] ? app : nil;
}

WSDesktopApplication *WSDesktopApplicationForWindowID(NSString *identifier)
{
  if (![identifier length] || [identifier hasPrefix:@"org.nextspace."]) return nil;
  WSDesktopApplicationCatalog *catalog = desktopCatalog();
  NSString *desktopID = [identifier hasSuffix:@".desktop"] ?
    identifier : [identifier stringByAppendingPathExtension:@"desktop"];
  NSString *key = [identifier lowercaseString];
  @synchronized (catalog) {
    WSDesktopApplication *app = [catalog->entries objectForKey:desktopID] ?:
      uniqueAlias(catalog->startupClasses, key) ?:
      uniqueAlias(catalog->caseInsensitiveIDs, [desktopID lowercaseString]) ?:
      uniqueAlias(catalog->executables, key);
    return [[app retain] autorelease];
  }
}
