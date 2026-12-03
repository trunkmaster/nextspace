# Brightness & Volume Dock widget

Controls is a native GNUstep app for the NextSpace Dock. Click its running
tile to open the panel. Drag either slider or focus it and use the arrow
keys. The quiet speaker button toggles mute and shows a muted speaker when
active. The volume slider still shows the set level while muted.

The app reads both devices each time the panel opens. During a drag it
applies changes at most once every 150 ms, then applies the final position
on release and reads back the device's actual value. FreeBSD backlight
hardware can round a requested percentage to an adjacent level. If one
device is unavailable, the other remains usable.

## Build and install

From this directory on the NextSpace host:

```sh
. /Developer/Makefiles/GNUstep.sh
gmake CC=clang
doas cp -R Controls.app /Applications/
```

Launch `/Applications/Controls.app/Controls` and drag its icon to an empty
Dock slot. On a Workspace with the Sleep widget's Dock action hook, one click
on the running tile opens the panel. Launching a stopped tile follows
Workspace's normal launch gesture. Dock AutoLaunch is optional. The startup
invocation supplied by Workspace, `-autolaunch YES`, leaves the panel closed.

## Configuration

Copy the bundled [ControlsWidget.plist](ControlsWidget.plist) to
`~/Library/Preferences/ControlsWidget.plist` to override the defaults. The
widget reloads the file each time the panel opens. Commands are argument
arrays with an absolute executable path. Set commands substitute
`%value%` with the integer slider percentage. To choose particular
devices, add `-f /dev/backlight/backlight0` or `-f /dev/mixer0` to the appropriate
command arrays. `MinimumBrightness` defaults to 5 and accepts 1 through 100.

The commands run as the desktop user with the existing FreeBSD device
permissions. The read commands expect a bare integer from `backlight -q`
and the `vol.volume` and `vol.mute` lines from `mixer -o vol`. Replacement
commands can emit the same format, or the parsers can be updated when the
system interface changes. The volume slider shows the mean of the left and
right channels and sets both to the selected level.

The five endpoint images are rasterized glyphs from
[Noto Color Emoji](https://github.com/googlefonts/noto-emoji), so they work
with GNUstep backends that lack color emoji font rendering.

## Verification on homebsd

Built with Clang on FreeBSD 15.2-RC1. Verified the installed app opens by a
single click on its running Dock tile and places the panel beside the tile.
Live tests checked both sliders against `backlight -q` and `mixer -o vol`,
verified mute and unmute preserved the 70% volume, and verified that
reopening picked up changes made from the shell. Initial hardware readings
of 32% brightness and 70% volume with mute off were restored.
