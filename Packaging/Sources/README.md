# Building NEXTSPACE from sources

The scripts in this directory should make it easier to build NEXTSPACE and libraries it depends on from source. 
Versions of components are the same as in .spec files located in respective source directories.

Each script preform the following actions:
- installs package which are required for build;
- download or copy sorces into build directory (BUILD_ROOT);
- runs build and install of component;

Run the scripts from this directory as your regular user. On FreeBSD they
use `doas` when available and otherwise use `sudo`. Set
`NEXTSPACE_PRIVILEGE=doas` or `NEXTSPACE_PRIVILEGE=sudo` to select a
configured tool explicitly. The selected tool may prompt for a password.
An authorization failure stops the stage. When already running as root,
the FreeBSD scripts run administrative commands directly. Linux uses `sudo`.

Build scripts were tested on:
- FreeBSD 15
- Debian 12, Ubuntu 22.04
- Fedora 35, 39
- Rocky Linux 9, Alma Linux 9 and CentOS Stream 9

## Install from source on FreeBSD 15

Install Git with `pkg install git`, clone the repository, and run this
command from the checkout:

```sh
./Packaging/Sources/install-freebsd.sh
```

The installer downloads the build dependencies and sources and runs the
eleven stages below in order. NextSpace uses `/usr/local/NextSpace` on FreeBSD.
The installed GNUstep domains include `/Library` and `/Developer`.

## Build and install each dependency

Dependencies have to be built and installed in predetermined order like this:
```
$ ./0_build_libdispatch.sh
$ ./1_build_libcorefoundation.sh
$ ./2_build_libobjc2.sh
$ ./3_build_core.sh
$ ./3_build_tools-make.sh
$ ./4_build_libwraster.sh
$ ./5_build_libs-base.sh
$ ./6_build_libs-gui.sh
$ ./7_build_libs-back.sh
```
Once you install everything for the very first time, you can more selective as to what to build.

## Build and install NEXTSPACE itself

Building NEXTSPACE will simply use this source tree.
```
$ ./8_build_Frameworks.sh
$ ./9_build_Applications.sh
```

## Installing default profile and configuration

If you omit running `setup_user_home.sh` script at installation time, configuration files available at /etc/skel directory.

Before you can run NEXTSPACE, you need to make sure you install various scripts and configurations that the NEXTSPACE depends on at runtime. Some stuff is system-wide and it need to be installed by root, other is installed in user's home directory. For this reason you should run the following installation script twice. 
```
$ sudo ./setup_user_home.sh
$ ./setup_user_home.sh
```

Note that this is "minimal" startup configuration, which uses xinitrc script to start everything up (usually invoked as part of startx). If you want to use Login.app or start Workspace in any other way, you may have to create your own configuration.

User home directory profile consists of the following components:
- ~/Library contents contains NEXTSPACE and GNUstep specific data (configuration, caches, fonts and so on)
- ~/.config/fontconfig/fonts.conf - X11-specific fonts handling settings. Adds /Library/Fonts and ~/Library/Fonts to font path - make .nfont packages contents available to non-GNUstep applications
- ~/.config/pulse - PulseAudio-specific settings
