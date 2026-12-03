# Wi-Fi Dock widget

Click the running Wi-Fi tile to open the picker beside the Dock. Opening the
panel or choosing **Rescan** discovers nearby networks without switching away
from the current connection. Saved profiles appear first, including ones
currently out of range. **Open only** filters the list. Signal strength is in
dBm and each nearby group shows the strongest scanned access point.

Select a saved profile and click **Connect**, or select a public hotspot
marked **Open** and click **Join Once**. The latter adds a temporary profile
to the running supplicant. When you switch away, the picker removes its
temporary profile. Use **Return to Previous** if a switch fails and **Resume
Automatic Selection** to restore the saved profiles' prior enabled states.
On normal quit the picker restores automatic selection and removes its
temporary profiles. A restart of the supplicant clears its runtime changes.

After association the widget runs the existing FreeBSD per-interface DHCP
service for a new connection. A status line distinguishes association
failure, DHCP failure, and missing default route. Once Wi-Fi has an address
and default route, **Open Login Page** opens the configured plain HTTP page
in LibreWolf when installed, or through Workspace’s URL handler. The venue
can redirect it to its own portal. **Check
DNS** performs an explicit lookup for example.com. Successful Wi-Fi
association and a lease establish local connectivity.

## Build and setup

From this directory on FreeBSD:

```sh
. /Developer/Makefiles/GNUstep.sh
gmake CC=clang
doas cp -R WiFi.app /Applications/
```

Launch `/Applications/WiFi.app/WiFi` and drag the tile into an empty Dock
slot. A running tile opens the picker on one click with the Workspace
Dock action hook used by Sleep and Controls. A stopped tile uses the normal
Workspace launch gesture. If you enable Dock AutoLaunch, the picker starts
with the panel closed.

The bundled `WiFiWidget.plist` sets `wlan0`, `/usr/sbin/wpa_cli`, `/usr/local/bin/librewolf`,
and `http://example.com/`. Set `BrowserPath` to an executable path or an empty
string to use Workspace’s URL handler. Copy it to
`~/Library/Preferences/WiFiWidget.plist` for overrides, then relaunch the app.
The widget uses the existing interface-specific socket at
`/var/run/wpa_supplicant`. A standard `wlanN` interface, a running supplicant
and FreeBSD interface-managed DHCP are expected. On homebsd the desktop
user already has access to the socket. For changing networks, homebsd's
existing noninteractive doas authorization runs the narrowly scoped
`/usr/sbin/service dhclient restart wlan0`. A missing authorization appears
as a DHCP failure. Start testing network switches from the local console.

## Isolated checks

```sh
. /Developer/Makefiles/GNUstep.sh
clang $(gnustep-config --objc-flags) Tests/WiFiNetworksTest.m WiFiNetworks.m \
  -o /tmp/nextspace-wifi-networks-test $(gnustep-config --base-libs)
/tmp/nextspace-wifi-networks-test
```

The simulated supplicant covers scan safety, exact SSID bytes, strongest
signal, shared names with different security, saved profiles, one-time
connection and cleanup, stale IDs, DHCP failure, and recovery.

## Verification on homebsd

The installed bundle built with Clang on FreeBSD 15.2-RC1. A single click on
the running Dock tile opened the picker beside the Dock. Live scan and rescan
checks retained the selected profile. The DNS button resolved example.com,
and Open Login Page opened Example Domain in LibreWolf. The switch, rollback,
transient cleanup and DHCP error paths were exercised against the simulated
supplicant. A real open hotspot was unavailable for this test, so DHCP
renewal on a different live Wi-Fi network and a venue portal remain unverified.
