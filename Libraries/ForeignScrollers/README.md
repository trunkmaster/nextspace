# Native scrollbars in foreign applications

This is the initial scrollbar component of the broader
[native application integration](../../docs/Native-Control-Integration.md).
The project goal covers native appearance and behavior throughout non-GNUstep
applications, including GTK and Qt/KDE applications and browsers.

These adapters host the existing GNUstep `NSScroller`. They contain no scrollbar
drawing, geometry, arrow repeat, jump-to-point or drag implementations.
`NativeScroller.c` forwards the existing C interface to the separate
[native UI provider](../NativeUI/README.md). Its GNUstep provider calls the real
`NSScroller` and translates the host's range and pointer events. The application's
existing scroll model, content widget and accessibility object remain in place.

Rendering uses the installed NextSpace theme through ordinary AppKit drawing,
including its shared artwork and backing-density selection. During mouse
tracking a private, unshown backing window supplies NSCell's focus contract.
The native tracking loop dispatches the host toolkit on the same thread.

GTK3 and GTK4 adapters install through the shared session environment, including
GtkBuilder-created widgets. Qt6 loads a generic plugin. Its scrollbar wrapper supplies native metrics and drawing.
Placement changes do not change the application's text or layout direction.

Qt's standard scroll areas have no independent public scrollbar-side setting,
so their adapter moves the existing bar and viewport, keeping item-view headers
aligned. Konsole has its own terminal layout. The small launcher selects its
existing `ScrollBarPosition=0` option; the shared adapter still supplies its
native scrollbar. No application is patched or recompiled.

## Build and check

On Debian 13 ARM64 with the installed native NEXTSPACE SDK, Clang, CMake,
`libgtk-3-dev`, `libgtk-4-dev`, `libdbusmenu-gtk3-dev`, `libwayland-dev`,
`qt6-base-dev` and `qt6-wayland`:

```sh
cmake -S Libraries/ForeignScrollers -B .build/foreign-scrollbars \
  -DCMAKE_OBJC_COMPILER=clang
cmake --build .build/foreign-scrollbars -j2
python3 Tests/ForeignScrollers/run.py --build .build/foreign-scrollbars \
  --artifacts .build/foreign-scrollbar-results
```

Installing `qtbase5-dev` also builds the same adapter for Qt5 Widgets.
Qt5 applications use Debian's `qtwayland5` platform plugin in a Wayland session.
Install the matching `qt6-base-private-dev` or `qtbase5-private-dev` build
headers to enable native Qt context menus. Extracted matching headers can be
supplied via `NEXTSPACE_QT6_PRIVATE_HEADERS` and `NEXTSPACE_QT5_PRIVATE_HEADERS`.

The tests run ordinary Qt/GTK apps with and without the adapters on native
Wayland. They check placement without RTL changes, native pixels, arrow actions,
dragging outside the scrollbar, pressed artwork, arrow repeat, repainting during
tracking, clean shutdown, resizing and table/tree-header alignment at 100%,
125%, 150%, 175% and 200%, including live fractional scale changes in Qt/GTK4.
Fractional pixel comparisons exclude the last pixel
column/row where host-widget clipping composites against the application's
background. Stock GTK3 uses its toolkit's integer backing scale.

Build an optional package against the installed native SDK:

```sh
python3 Packaging/Debian/build-foreign-scrollbars.py \
  --build-dir .build/foreign-scrollbar-package \
  --output .build/packages --version '0.1.0~scrollbars1'
```

This branch's native user launcher sources the integration only when this optional
package is installed. For an existing installation with the older launcher,
`nextspace-native-scrollbars` starts its standard user session with integration
enabled; `nextspace-native-scrollbars COMMAND` enables it for a test command.
Existing sessions need a fresh login. `NEXTSPACE_SCROLLBARS=off`
before launching a session disables integration; removing the package restores
the existing launcher behavior. Existing GTK modules, Qt plugins and preload
entries are preserved. No system loader configuration or application profiles
are overwritten.

The install also supplies the [shared native UI host](../NativeUI/Host/README.md)
and its transport modules. The current user launcher automatically starts this
foreground host through the session supervisor when present; set
`NEXTSPACE_NATIVE_UI=off` to disable the session host independently of the local scrollbar adapter.
Python 3, PyGObject and GLib/Gio introspection are runtime dependencies. Native
widgets are in the separate provider library. The session enables GTK, Qt
and portal integration through their respective interfaces. Any application
that calls the XDG file picker receives the same native panel.

## Coverage boundary

This integrates GTK3/GTK4 scrollbars and Qt Widgets scrollbars. It cannot replace
scrollbars painted internally by Chromium/Blink, Qt Quick, games or other custom
renderers: they do not expose a GTK/Qt scrollbar widget to host `NSScroller`.
That remains an open integration gap, not a claim of native scrollbar support.
Sandboxed application runtimes are outside this package's qualification.

## Toolkit bridge

The Debian preview includes a shared Clutter 1.26 GDK fix for GTK3 applications
that embed a Wayland stage. Clutter sizes the drawing buffer using the scale
that GDK sets on the subsurface and refreshes it before drawing after a scale
change. The [patch](patches/clutter-1.26-gdk-wayland-scale.patch) applies to
Debian’s Clutter source package (`1.26.4+git2779b932+dfsg-7` for Debian 13).
Rebuild the package with its normal GDK and Wayland backends enabled.

The GTK3 and Qt Widgets adapters use the shared NativeUI provider to draw
ordinary labeled push buttons, checkboxes and radio buttons. The original
toolkit owns the widget, accessibility, actions and focus order. The same
provider resolves editing keys for GTK3 and GTK4 entries and text views and
for Qt editors. Movement and selection follow GNUstep's bindings, including
compound commands. Unsupported commands follow the toolkit's ordinary path.
On Wayland, a focused text input receives navigation keys before desktop
switching. The configured workspace shortcuts are available outside text input.

Single-line fields use GNUstep's preferred height, font, selection colors and
bezel. GTK3, GTK4 and Qt Widgets mirror ordinary single-line entries and masked
entries into the corresponding GNUstep field. GTK also mirrors search fields. GTK draws its own text during input-method
composition and for entries with custom icons or text attributes. GTK search
fields retain their original clear action. Qt keeps its editor for custom palettes,
inline actions, input masks and composition. The application owns its original
text buffer and editing signals. GTK attaches the adapter when a field maps, and
Qt attaches it when the field is polished. This covers subclasses and fields
created after a window opens.

The packaged preview draws single-line fields at the backing scale and pixel
position of their host window. Its private GTK3 Cairo and Qt5 shared-memory
Wayland clients use the compositor's preferred fractional scale. The launcher
selects each backport by the SHA-256 of the installed distribution library.
The patches apply to Debian's GTK 3.24.49-3 and Qt Wayland 5.15.15-3.
[GTK3 patch](patches/gtk3-wayland-fractional-cairo.patch) · [Qt5 patch](patches/qt5-wayland-fractional-shm.patch)

The preview also selects a matching GTK3 print library. GTK uses its local
print dialog when NEXTSPACE enabled the portal by default and the session
lacks a Print interface or the application supplies a custom print panel.
Sandboxed apps and explicit portal settings keep GTK's portal path.
[GTK3 print routing patch](patches/gtk3-print-routing.patch)

The GTK3 and GTK4 file chooser path bars use GNUstep path component cells for
left-to-right folder navigation. GTK keeps the original folder buttons, keyboard
focus, overflow behavior and directory model in Open, Save and folder selection.

Standard GTK3 font buttons open GNUstep's font panel. The bridge preserves
the application's font filter and updates the GTK setting when the user
chooses Set. Cancel, Escape and closing the panel discard the draft.

Standard modal GTK3 message dialogs opened with `gtk_window_present` use
GNUstep's `NSAlert`. The original GTK buttons handle the responses. Dialogs
with embedded controls or interactive message text retain the GTK dialog.

The session uses Jean-Pierre Bucciol’s OneStepBack 0.997 as its GTK theme.
The GTK3 stylesheet uses OneStepBack’s paper colors for the print preview.
The GTK2, GTK3, GTK4 and image files are included with their license in
`themes/OneStepBack`. Existing explicit theme overrides take precedence.
The Qt5 and Qt6 OneStepBack widget style uses GTK-rendered artwork for toolbars,
buttons, entries, menus, headers and tabs. Its palette comes from the same
stylesheet. Run `OneStepBackQt/render.py` in a GTK3 graphical session to
regenerate the bundled artwork after updating the theme. Qt keeps its original
actions, hit testing and keyboard handling.
The upstream ZIP has SHA-256 `b81ea97e74e430a78fef5ac0be7d6894925e08bf38db6d944f9bb11bbdaccb01`.
[Upstream release](https://www-vide-memoire.pages-perso.free.fr/pages/onestepback/OneStepBack-v0.997.zip)

On the NEXTSPACE Wayland desktop, GTK3 exports its GtkMenuBar through
libdbusmenu. KDE's platform theme exports Qt menu bars. The same session host
binds both exports to the active compositor surface and presents the menus
through GNUstep. The Qt XDG desktop portal theme wraps the KDE theme when both
are installed. File dialogs using the standard portal receive the existing
GNUstep chooser and the original Wayland parent. GTK3 menus opened through the
public pointer-popup entry point can use the shared native context menu host.

The Qt 6 portal patch supplies the focused Qt window for modal file dialogs
that lack an explicit Wayland parent. The existing portal still exports the
handle and returns the selected files. Build the patch with the distribution's
matching Qt private headers and pass its `xdgdesktopportal` sources to the
Debian builder with `--qt6-portal-source`. The session uses the resulting plugin
when the system plugin matches the build's SHA-256 digest.

The local packaged preview exercised Konsole and Kate through the KDE binding
and Mousepad and Thunar through the GTK3 binding. Konsole Save Output As and
Kate Open used the native file panel. Thunar's native context menu ran the
original Rename action and accepted Escape. Mousepad uses its internal GTK
editor menu and encoding-aware file chooser. Qt context menus, additional
control types and the fractional-density release gate require dedicated checks.

Qt Widgets context requests that present an ordinary action-only `QMenu`
reuse the GNUstep menu provider. The menu reads the original actions, including
checked and disabled state, and Qt dispatches the selected action. The existing
Wayland owner observation supplies positioning, parentage and input activation.
Menus with embedded widgets, live submenus or tear-off behavior use Qt's
presentation. Qt Quick and application-drawn menus have their own rendering.

The GTK3 context bridge consumes public GTK menu requests and uses the
actual popup parent. The Wayland session requests Gecko's system window frame
and enables Gecko's GTK menu exports through startup defaults. The shared host
uses the browser's own menu models and actions. Existing profile preferences
take precedence.

Applications can set `nextspace-original-control` on a GTK widget or
`nextspaceOriginalControl` on a Qt widget before it is mapped or polished. A
custom button that uses the toolkit's standard painting path can opt into a
provider kind with `nextspace-control-kind` or `nextspaceControlKind`. Kate's
KTextEditor minimap retains its custom scrollbar. Konsole's launcher selects
left placement for its terminal scrollbar.

Set `NEXTSPACE_TOOLKIT_UI=off` before starting the session to disable the
toolkit adapters. `NEXTSPACE_NATIVE_CONTROLS`, `NEXTSPACE_NATIVE_EDITING`,
`NEXTSPACE_NATIVE_MENUS`, `NEXTSPACE_NATIVE_CONTEXT_MENUS` and
`NEXTSPACE_SCROLLBARS` accept `off` for their respective adapter paths.
`KDE_NO_GLOBAL_MENU` controls the stock KDE menu export.
