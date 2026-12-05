# NextSpace Wi-Fi picker requirements

The WiFi Dock tile uses a 64×64 TIFF with the universal Wi-Fi arcs and dot.
A click on the running tile opens a native panel beside the Dock and starts a
background scan. Rescan leaves the existing connection in place. Show saved
profiles first, nearby SSIDs with signal and security, and an Open only filter.
Group access points by exact SSID and security. Keep unavailable saved profiles
visible and preserve byte-exact names in selection.

Connect to saved profiles by freshly validated supplicant ID. Join Once creates
only a transient open profile. No password entry or permanent profile changes.
Clean up temporary profiles after leaving them. Resume Automatic Selection
restores previously eligible profiles, including preserving deliberate disables.
On a failed join offer return to the prior network.

Use the existing FreeBSD wpa_cli control socket on wlan0. Use argument arrays
without a shell. Keep the UI responsive and bound command duration. No permission
changes, secret reads, resolver edits, saved-config writes or TLS bypasses.
Distinguish association, fresh IPv4 lease, default route and DNS diagnostics.
Use the existing per-interface FreeBSD DHCP service only when needed and only
for the selected interface. Open Login Page opens a configurable HTTP URL in
the browser on explicit request. Link and lease do not prove Internet access.

Integrate a FreeBSD build in NextSpace sgharms-qol-fixes. Include widget source,
TIFF, defaults plist and installation notes. Verify scan safety, menu selection,
temporary open join and cleanup, exact SSIDs, DHCP failure, rollback and portal
handoff. Real network switches require local console availability or an isolated
test environment to keep the live management connection reachable.
