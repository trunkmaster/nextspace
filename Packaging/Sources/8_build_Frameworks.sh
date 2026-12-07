#!/bin/sh

. ../environment.sh
if [ "$OS_ID" != "freebsd" ]; then
	. /etc/profile.d/nextspace.sh
fi

#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for NextSpace frameworks build"
if [ ${OS_ID} = "debian" ] || [ ${OS_ID} = "ubuntu" ]; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	sudo apt-get install -y ${FRAMEWORKS_BUILD_DEPS}
	sudo apt-get install -y ${FRAMEWORKS_RUN_DEPS}
elif [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	ns_as_root pkg install --yes --quiet ${FRAMEWORKS_DEPS} || exit 1
else
	${ECHO} "RedHat-based Linux distribution: calling 'yum -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/nextspace-frameworks.spec
	DEPS=`rpmspec -q --buildrequires ${SPEC_FILE} | grep -v "nextspace" | awk -c '{print $1}'`
	sudo yum -y install ${DEPS} || exit 1
	DEPS=`rpmspec -q --requires ${SPEC_FILE} | grep -v corefoundation | grep -v nextspace | awk -c '{print $1}'`
	sudo yum -y install ${DEPS} || exit 1
fi

#----------------------------------------
# Download
#----------------------------------------
SOURCES_DIR=${PROJECT_DIR}/Frameworks
BUILD_DIR=${BUILD_ROOT}/Frameworks

if [ -d ${BUILD_DIR} ]; then
	rm -rf ${BUILD_DIR}
fi
cp -R ${SOURCES_DIR} ${BUILD_ROOT}

#----------------------------------------
# Build
#----------------------------------------
. /Developer/Makefiles/GNUstep.sh
cd ${BUILD_DIR}

$MAKE_CMD clean
$MAKE_CMD || exit 1

#----------------------------------------
# Install
#----------------------------------------
$INSTALL_CMD || exit 1
if [ "$DEST_DIR" = "" ]; then
	ns_refresh_linker_cache || exit 1
	if [ ${OS_ID} = "freebsd" ]; then
		$LN_CMD ${NEXTSPACE_PREFIX}/Frameworks/DesktopKit.framework/Resources/25-nextspace-fonts.conf /usr/local/etc/fonts/conf.d/25-nextspace-fonts.conf || exit 1
	else
		$LN_CMD ${NEXTSPACE_PREFIX}/Frameworks/DesktopKit.framework/Resources/25-nextspace-fonts.conf /etc/fonts/conf.d/25-nextspace-fonts.conf || exit 1
	fi
fi
