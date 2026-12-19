BUILD_TOOLS="
    git
    cmake
    gmake
    bash
    doas
"

# CoreFoundation
CORE_SYSTEM_DEPS="
    libxml2
    icu
    curl
    libuuid
    pkgconf
"

# libwraster
WRASTER_DEPS="
  giflib
  jpeg-turbo
  png
  tiff
  webp
  libXpm
  libXmu
"

# GNUstep Base
GNUSTEP_BASE_DEPS="
    libffi
    libxml2
    libxslt
    avahi-libdns
    cups
    gnutls
"

GNUSTEP_GUI_DEPS="libsndfile"

# ART and Cairo backends
BACK_ART_DEPS="
  libart_lgpl
  cairo
  libXfixes
  libXcursor
  libXrandr
  freetype2
  libXft
"

FRAMEWORKS_DEPS="
  dbus
  consolekit2
  upower
  libudisks
  libxkbfile
  pulseaudio
"


APPLICATIONS_DEPS="
  libinotify
  libiconv
  libXcomposite
  libXdamage
  xorg-server
  xinit
  xf86-input-keyboard
  xf86-input-evdev
"
