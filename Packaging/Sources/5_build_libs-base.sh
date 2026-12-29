#!/bin/sh

. ../environment.sh
. /Developer/Makefiles/GNUstep.sh
. /etc/profile.d/nextspace.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for GNUstep Base (Foundation) build"
if [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	$SUDO_CMD pkg install --yes --quiet ${GNUSTEP_BASE_DEPS} || exit 1
elif is_debian_like; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	install_apt_packages ${GNUSTEP_BASE_DEPS} || exit 1
else
	${ECHO} "RedHat-based Linux distribution: calling 'sudo ${RPM_PACKAGE_MANAGER} -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/nextspace-gnustep.spec
	install_rpm_spec_buildrequires "${SPEC_FILE}" "libobjc2" || exit 1
fi

#----------------------------------------
# Download
#----------------------------------------
GIT_PKG_NAME=libs-base-base-${gnustep_base_version}

if [ ! -d ${BUILD_ROOT}/${GIT_PKG_NAME} ]; then
	# download_tarball_once \
	# 	"https://github.com/gnustep/libs-base/archive/base-${gnustep_base_version}.tar.gz" \
	# 	"${BUILD_ROOT}/${GIT_PKG_NAME}.tar.gz" \
	# 	"${BUILD_ROOT}/${GIT_PKG_NAME}"
		git_remote_archive https://github.com/gnustep/libs-base "${BUILD_ROOT}/${GIT_PKG_NAME}" "base-${gnustep_base_version}" || exit 1
fi

#----------------------------------------
# Build
#----------------------------------------
cd ${BUILD_ROOT}/${GIT_PKG_NAME} || exit 1
git checkout "base-${gnustep_base_version}" || exit 1
# https://github.com/gnustep/libs-base/issues/589
# git cherry-pick --no-commit bace6f54fd5fb882cb3adc79c87cc82d5c6d9c70 || exit 1
# Patches
cd ${BUILD_ROOT}/${GIT_PKG_NAME}
patch -p1 < ${SOURCES_DIR}/libs-base_NSHost.patch
patch -p1 < ${SOURCES_DIR}/libs-base_NSRunLoop.patch
if [ -d obj ]; then
	$MAKE_CMD clean || exit 1
fi
./configure || exit 1
$MAKE_CMD || exit 1

#----------------------------------------
# Install
#----------------------------------------
run_install || exit 1
cd ${_PWD}

#----------------------------------------
# Install services
#----------------------------------------
SOURCES_DIR=${PROJECT_DIR}/Libraries/gnustep

$MKDIR_CMD ${DEST_DIR}${NEXTSPACE_PREFIX}/etc
$CP_CMD ${SOURCES_DIR}/gdomap.interfaces ${DEST_DIR}${NEXTSPACE_PREFIX}/etc/
if [ "${OS_ID}" = "freebsd" ]; then
	$SUDO_CMD $CP_CMD ${PROJECT_DIR}/OS/FreeBSD/rc.d/gdomap ${DEST_DIR}/usr/local/etc/rc.d/
	$SUDO_CMD service gdomap enable
else
	$MKDIR_CMD ${DEST_DIR}/usr/NextSpace/lib/systemd
	$CP_CMD ${SOURCES_DIR}/gdomap.service ${DEST_DIR}/usr/NextSpace/lib/systemd
	$CP_CMD ${SOURCES_DIR}/gdnc.service ${DEST_DIR}/usr/NextSpace/lib/systemd
	$CP_CMD ${SOURCES_DIR}/gdnc-local.service ${DEST_DIR}/usr/NextSpace/lib/systemd

	if [ "$DEST_DIR" = "" ] && [ "$GITHUB_ACTIONS" != "true" ] && [ "$CI" != "true" ]; then
		refresh_ldconfig
		reload_systemd_if_live
		enable_service_once gdomap /usr/NextSpace/lib/systemd/gdomap.service
		enable_service_once gdnc /usr/NextSpace/lib/systemd/gdnc.service
		enable_service_once gdnc-local /usr/NextSpace/lib/systemd/gdnc-local.service
	fi
fi
