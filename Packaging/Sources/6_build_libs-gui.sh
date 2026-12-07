#!/bin/sh

. ../environment.sh
. /Developer/Makefiles/GNUstep.sh
if [ "$OS_ID" != "freebsd" ]; then
	. /etc/profile.d/nextspace.sh
fi

#----------------------------------------
# Install package dependecies
#----------------------------------------
if [ ${OS_ID} = "debian" ] || [ ${OS_ID} = "ubuntu" ]; then
  	${ECHO} ">>> Installing packages for GNUstep GUI (AppKit) build"
	sudo apt-get install -q -y ${GNUSTEP_GUI_DEPS}
fi

#----------------------------------------
# Download
#----------------------------------------
GIT_PKG_NAME=libs-gui-gui-${gnustep_gui_version}
SOURCES_DIR=${PROJECT_DIR}/Libraries/gnustep

if [ ! -d ${BUILD_ROOT}/${GIT_PKG_NAME} ]; then
	curl -L https://github.com/gnustep/libs-gui/archive/gui-${gnustep_gui_version}.tar.gz -o ${BUILD_ROOT}/${GIT_PKG_NAME}.tar.gz
	cd ${BUILD_ROOT}
	tar zxf ${GIT_PKG_NAME}.tar.gz || exit 1
	# Patches
	cd ${BUILD_ROOT}/${GIT_PKG_NAME}
	patch -p1 < ${SOURCES_DIR}/libs-gui_NSApplication.patch
	patch -p1 < ${SOURCES_DIR}/libs-gui_NSPopUpButton.patch
	patch -p1 < ${SOURCES_DIR}/libs-gui_GSThemeDrawing.patch
#	cd Images
#	tar zxf ${SOURCES_DIR}/gnustep-gui-images.tar.gz
fi

#----------------------------------------
# Build
#----------------------------------------
cd ${BUILD_ROOT}/${GIT_PKG_NAME} || exit 1
if [ -d obj ]; then
	$MAKE_CMD clean
fi
if [ ${OS_ID} = "debian" ] || [ ${OS_ID} = "ubuntu" ]; then
	./configure --disable-icu-config || exit 1
else
	./configure || exit 1
fi
$MAKE_CMD || exit 1

#----------------------------------------
# Install
#----------------------------------------
$INSTALL_CMD || exit 1
# libwraster crashes on loading default GNUstep common_Tile.tiff.
# Replace it in case when NextSpace theme will be disabled.
print_H2 "Replacing /Library/Images/common_Tile.tiff..."
$CP_CMD -f -v ${SOURCES_DIR}/nextspace-theme/Resources/ThemeImages/common_Tile.tiff /Library/Images || exit 1

#----------------------------------------
# Download theme
#----------------------------------------
THEME_SOURCES_DIR=${SOURCES_DIR}/nextspace-theme
BUILD_DIR=${BUILD_ROOT}/nextspace-theme

if [ -d ${BUILD_DIR} ]; then
	rm -rf ${BUILD_DIR} || exit 1
fi
cp -R ${THEME_SOURCES_DIR} ${BUILD_ROOT} || exit 1

#----------------------------------------
# Build and install theme
#----------------------------------------
cd ${BUILD_DIR} || exit 1
$MAKE_CMD || exit 1
$INSTALL_CMD || exit 1

#----------------------------------------
# Install global defaults
#----------------------------------------
print_H2 "Installing /Libraries/Preferences/GlobalDefaults.plist..."
if ! [ -d $DEST_DIR/Library/Preferences ];then
	$MKDIR_CMD -v $DEST_DIR/Library/Preferences || exit 1
fi
$CP_CMD ${SOURCES_DIR}/GlobalDefaults.plist $DEST_DIR/Library/Preferences || exit 1

#----------------------------------------
# Install services
#----------------------------------------
if [ ${OS_ID} != "freebsd" ]; then
	$CP_CMD ${SOURCES_DIR}/gpbs.service $DEST_DIR${NEXTSPACE_PREFIX}/lib/systemd || exit 1
	if [ "$DEST_DIR" = "" ] && [ "$GITHUB_ACTIONS" != "true" ]; then
		sudo ldconfig
		sudo systemctl daemon-reload || exit 1
		systemctl status gpbs || sudo systemctl enable ${NEXTSPACE_PREFIX}/lib/systemd/gpbs.service;
	fi
fi

