# Wi-Fi in NextSpace Preferences

Open **Network** in Preferences to see nearby Wi-Fi and saved profiles,
including profiles that are out of range. **Rescan** discovers networks
without switching away from the current connection. **Open only** filters the
list. Signal strength is in dBm and each nearby group shows the strongest
scanned access point.

Select a saved profile and click **Connect**, or select a network marked
**Open** and click **Join Once**. A one-time connection creates a temporary
profile in the running supplicant. Switching away removes it. Use **Return
to Previous** if a switch fails and **Resume Automatic Selection** to
restore the saved profiles' prior enabled states. Quitting Preferences also
tries to restore those states and remove temporary profiles. A restart of the
supplicant clears its runtime changes.

After association, Preferences uses the FreeBSD per-interface DHCP service.
The status line distinguishes association failure, DHCP failure, and a missing
default route. When the Wi-Fi interface has an address and default route,
**Open Login Page** opens the configured plain HTTP page for captive portals.
**Check DNS** resolves example.com.

The Wi-Fi Dock tile shows the current signal when available. Its tooltip
displays the network and IPv4 address. Click the running tile to open Network
Preferences. The tile reads status without scanning or changing associations.
The Network pane manages profiles on a configured interface. Radio power and
interface administration stay with FreeBSD.

## Build and setup

Build and install both Preferences and WiFi with the FreeBSD Packaging
application stage. For an existing development install, build the two
applications individually with GNUstep Make and install their bundles together.

Launch WiFi and drag its tile into an empty Dock slot. With Dock AutoLaunch
enabled, the tile starts monitoring the link without opening Preferences.

The bundled `WiFiWidget.plist` sets `wlan0`, `/usr/sbin/wpa_cli`,
`/usr/local/bin/librewolf`, and `http://example.com/`. Copy it to
`~/Library/Preferences/WiFiWidget.plist` for overrides, then relaunch WiFi and
Preferences. An empty `BrowserPath` uses Workspace’s URL handler.

A running supplicant and access to its interface-specific socket are required.
The existing noninteractive doas authorization for
`/usr/sbin/service dhclient restart wlan0` allows DHCP renewal. Preferences
reports failed authorization as a DHCP failure.

## Isolated checks

```sh
. /Developer/Makefiles/GNUstep.sh
clang $(gnustep-config --objc-flags) Tests/WiFiNetworksTest.m WiFiNetworks.m \
  -o /tmp/nextspace-wifi-networks-test $(gnustep-config --base-libs)
/tmp/nextspace-wifi-networks-test
```

The simulated supplicant covers read-only tile status, scan safety, exact SSID
bytes, strongest signal, shared names with different security, saved profiles,
one-time connection and cleanup, stale IDs, DHCP failure, and recovery.
