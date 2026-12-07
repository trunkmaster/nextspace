#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
if [ ${OS_ID} != "freebsd" ]; then
${ECHO} ">>> Installing ${OS_ID} packages for GNUstep Make build"
	if is_debian_like; then
		${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
		install_apt_packages ${GNUSTEP_MAKE_DEPS}
	else
		${ECHO} "RedHat-based Linux distribution: calling 'sudo ${RPM_PACKAGE_MANAGER} -y install'."
		SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/nextspace-core.spec
		install_rpm_spec_buildrequires "${SPEC_FILE}" "libobjc2" "libdispatch-devel"
	fi
fi

#----------------------------------------
# Download
#----------------------------------------
GIT_PKG_NAME=tools-make-make-${gnustep_make_version}
if [ ! -d ${BUILD_ROOT}/${GIT_PKG_NAME} ]; then
	download_tarball_once \
		"https://github.com/gnustep/tools-make/archive/make-${gnustep_make_version}.tar.gz" \
		"${BUILD_ROOT}/${GIT_PKG_NAME}.tar.gz" \
		"${BUILD_ROOT}/${GIT_PKG_NAME}"
fi

#----------------------------------------
# Build
#----------------------------------------
cd ${BUILD_ROOT}/${GIT_PKG_NAME}
# A fresh release archive has no generated Makefile until configure runs.
if [ -f config.status ]; then
	$MAKE_CMD clean
fi
#export RUNTIME_VERSION="gnustep-1.8"
export PKG_CONFIG_PATH="${NEXTSPACE_PREFIX}/lib/pkgconfig"
export CC=clang
export CXX=clang++
export CFLAGS="-F${NEXTSPACE_PREFIX}/Frameworks -I/usr/local/include"
export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:"${NEXTSPACE_PREFIX}/lib -L/usr/local/lib"

#cp ${PROJECT_DIR}/Libraries/gnustep/nextspace.fsl ${BUILD_ROOT}/tools-make-make-${gnustep_make_version}/FilesystemLayouts/nextspace
FSL_DEST=${BUILD_ROOT}/tools-make-make-${gnustep_make_version}/FilesystemLayouts/nextspace
# The .fsl SYSTEM paths are hardcoded to ${NEXTSPACE_PREFIX}; rewrite them to
# the FreeBSD prefix in the copy used for this build. The source file is
# left untouched for other platforms.
sed "s|/usr/NextSpace|${NEXTSPACE_PREFIX}|g" ${PROJECT_DIR}/Libraries/gnustep/nextspace.fsl > ${FSL_DEST}

./configure \
	--prefix=/ \
	--with-config-file=/Library/Preferences/GNUstep.conf \
	--with-layout=nextspace \
	--enable-native-objc-exceptions \
	--enable-debug-by-default \
	--with-library-combo=ng-gnu-gnu

#----------------------------------------
# Install
#----------------------------------------
run_install || exit 1
cd ${_PWD}
