# Sourced by the native user launcher when this optional package is installed.
# GPL-2.0-or-later.
if [ "${NEXTSPACE_TOOLKIT_UI:-on}" != off ]; then
  nextspace_scroller_libdir=${NEXTSPACE_SCROLLER_LIBDIR:-/usr/NextSpace/lib/nextspace-scrollbars}
  nextspace_theme_data="$nextspace_scroller_libdir/share"
  if [ -r "$nextspace_theme_data/themes/OneStepBack/gtk-3.0/gtk.css" ]; then
    case ":${XDG_DATA_DIRS:-}:" in
      *":$nextspace_theme_data:"*) ;;
      *) export XDG_DATA_DIRS="$nextspace_theme_data:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" ;;
    esac
    export GTK_THEME=${GTK_THEME:-OneStepBack}
    if [ "$GTK_THEME" = OneStepBack ] && [ -z "${GTK2_RC_FILES:-}" ]; then
      export GTK2_RC_FILES="$nextspace_theme_data/themes/OneStepBack/gtk-2.0/gtkrc:/etc/gtk-2.0/gtkrc:$HOME/.gtkrc-2.0"
    fi
  fi
  unset nextspace_theme_data
  if [ -z "${GTK_USE_PORTAL:-}" ]; then
    export GTK_USE_PORTAL=1
    export NEXTSPACE_GTK_PORTAL_DEFAULT=1
  fi
  if [ -r "$nextspace_scroller_libdir/libnextspace-gtk-bootstrap.so" ]; then
    export GTK_CSD=${GTK_CSD:-0}
    # Keep the compositor frame and disable Gecko's in-tab window buttons.
    export MOZ_GTK_TITLEBAR_DECORATION=${MOZ_GTK_TITLEBAR_DECORATION:-none}
    # Gecko reads these GTK backend defaults at startup. User preferences and
    # any defaults already supplied by the caller retain precedence.
    nextspace_gecko_defaults=
    if [ "${NEXTSPACE_NATIVE_MENUS:-on}" != off ]; then
      nextspace_gecko_defaults='pref("widget.gtk.global-menu.enabled", true);
pref("widget.gtk.global-menu.wayland.enabled", true);'
    fi
    if [ "${NEXTSPACE_NATIVE_CONTEXT_MENUS:-on}" != off ]; then
      nextspace_gecko_defaults="$nextspace_gecko_defaults
pref(\"widget.gtk.native-context-menus\", true);"
    fi
    if [ -n "$nextspace_gecko_defaults" ]; then
      export MOZ_DEFAULT_PREFS="$nextspace_gecko_defaults
${MOZ_DEFAULT_PREFS:-}"
    fi
    unset nextspace_gecko_defaults
    case ":${LD_PRELOAD:-}:" in
      *":$nextspace_scroller_libdir/libnextspace-gtk-bootstrap.so:"*) ;;
      *) export LD_PRELOAD="${LD_PRELOAD:+$LD_PRELOAD:}$nextspace_scroller_libdir/libnextspace-gtk-bootstrap.so" ;;
    esac
  fi
  if [ -r "$nextspace_scroller_libdir/qt6/generic/libnextspace-qt-scrollbars.so" ]; then
    if [ -z "${QT_QPA_PLATFORMTHEME:-}" ]; then
      for nextspace_qt_plugins in /usr/lib/*/qt6/plugins/platformthemes; do
        if [ -r "$nextspace_qt_plugins/KDEPlasmaPlatformTheme6.so" ]; then
          export QT_QPA_PLATFORMTHEME=kde
          if [ -r "$nextspace_qt_plugins/libqxdgdesktopportal.so" ]; then
            # Qt's portal decorator exports the Wayland parent and delegates
            # the application menu to the installed KDE platform theme.
            export QT_QPA_PLATFORMTHEME=xdgdesktopportal
            case ":${XDG_CURRENT_DESKTOP:-NEXTSPACE}:" in
              *:KDE:*) ;;
              *) export XDG_CURRENT_DESKTOP="${XDG_CURRENT_DESKTOP:-NEXTSPACE}:KDE" ;;
            esac
          fi
          break
        fi
      done
      unset nextspace_qt_plugins
    fi
  fi
  for nextspace_qt_version in 5 6; do
    nextspace_qt_root="$nextspace_scroller_libdir/qt$nextspace_qt_version"
    if [ ! -r "$nextspace_qt_root/generic/libnextspace-qt-scrollbars.so" ]; then
      continue
    fi
    case ":${QT_PLUGIN_PATH:-}:" in
      *":$nextspace_qt_root:"*) ;;
      *) export QT_PLUGIN_PATH="$nextspace_qt_root${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}" ;;
    esac
    if [ "${GTK_THEME:-}" = OneStepBack ] && [ -r "$nextspace_qt_root/styles/libonestepback.so" ]; then
      export QT_STYLE_OVERRIDE=${QT_STYLE_OVERRIDE:-OneStepBack}
    fi
    case ",${QT_QPA_GENERIC_PLUGINS:-}," in
      *,nextspace-scrollbars,*) ;;
      *) export QT_QPA_GENERIC_PLUGINS="${QT_QPA_GENERIC_PLUGINS:+$QT_QPA_GENERIC_PLUGINS,}nextspace-scrollbars" ;;
    esac
  done
  if [ "${QT_QPA_PLATFORMTHEME:-}" = xdgdesktopportal ] &&
     [ -d "$nextspace_scroller_libdir/qt6-portal" ]; then
    # The upstream portal plugin uses Qt's private ABI. Use the rebuilt plugin
    # only alongside its exact distribution counterpart.
    for nextspace_qt_portal in /usr/lib/*/qt6/plugins/platformthemes/libqxdgdesktopportal.so; do
      [ -r "$nextspace_qt_portal" ] || continue
      nextspace_qt_digest=$(sha256sum "$nextspace_qt_portal") || continue
      nextspace_qt_root="$nextspace_scroller_libdir/qt6-portal/${nextspace_qt_digest%% *}"
      [ -r "$nextspace_qt_root/platformthemes/libqxdgdesktopportal.so" ] || continue
      case ":${QT_PLUGIN_PATH:-}:" in
        *":$nextspace_qt_root:"*) ;;
        *) export QT_PLUGIN_PATH="$nextspace_qt_root${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}" ;;
      esac
      break
    done
    unset nextspace_qt_portal nextspace_qt_digest
  fi
  unset nextspace_scroller_libdir nextspace_qt_version nextspace_qt_root
fi
