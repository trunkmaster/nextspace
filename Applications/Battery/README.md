# Battery dock monitor

Battery shows the current charge in its 64×64 application icon. It checks for
a system battery at launch. If SystemKit detects one, Battery updates every
30 seconds and on demand from the Refresh menu. Reads run off the UI thread,
with one outstanding read.

When SystemKit detects no battery at launch, the icon shows a gray circle and
slash. If presence is unknown, the icon shows `--`. In both cases, Battery
stays idle until relaunched.

The battery fills from left to right: green above 20%, yellow at 11–20%, red
at 0–10% or when the system reports a critical battery state. A centered
lightning bolt indicates external power or charging. The tooltip gives the
power source, and unavailable charge is shown as `--`.

On FreeBSD, SystemKit reads ACPI battery totals and AC line status via
`sysctlbyname(3)`. On Linux, it reads the kernel's power-supply attributes,
averages percentages if multiple system batteries report them, and reports
remaining time for a single battery when the kernel provides it.

## Build and run

With the NextSpace development environment loaded and SystemKit built:

```sh
gmake CC=clang
gmake install GNUSTEP_INSTALLATION_DOMAIN=USER
~/Applications/Battery.app/Battery -NXAutoLaunch YES
```

A normal system build includes Battery alongside the other applications.
Drag its running icon into the Dock and set AutoLaunch in the Dock icon's
settings to start it with the desktop.
