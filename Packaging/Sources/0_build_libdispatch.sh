#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for Grand Central Dispatch build"
if is_debian_like; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	install_apt_packages ${BUILD_TOOLS} ${RUNTIME_DEPS}
elif [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	${SUDO_CMD} pkg install --yes ${BUILD_TOOLS} ${CORE_SYSTEM_DEPS}
else
	if [ "${OS_ID}" = "fedora" ] || [ "$OS_ID" = "ultramarine" ]; then
		${ECHO} "No need to build - installing 'libdispatch-devel' from Fedora repository..."
		install_rpm_packages libdispatch-devel
		exit 0
	fi
	${ECHO} "RedHat-based Linux distribution: calling 'sudo ${RPM_PACKAGE_MANAGER} -y install'."
	SPEC_FILE=${PROJECT_DIR}/Libraries/libdispatch/libdispatch.spec
	install_rpm_spec_buildrequires "${SPEC_FILE}"
fi

#----------------------------------------
# Download
#----------------------------------------
GIT_PKG_NAME=swift-corelibs-libdispatch-swift-${libdispatch_version}-RELEASE

if [ ! -d ${BUILD_ROOT}/${GIT_PKG_NAME} ]; then
	download_tarball_once \
		"https://github.com/apple/swift-corelibs-libdispatch/archive/swift-${libdispatch_version}-RELEASE.tar.gz" \
		"${BUILD_ROOT}/${GIT_PKG_NAME}.tar.gz" \
		"${BUILD_ROOT}/${GIT_PKG_NAME}"
fi

#----------------------------------------
# Build
#----------------------------------------
cd ${BUILD_ROOT}/${GIT_PKG_NAME} || exit 1
if [ "${OS_ID}" = "debian" ] && [ "${OS_VERSION}" = "13" ]; then
	${ECHO} "Patching libdispatch compiler warnings for Debian 13..."
	find . -name 'CMakeLists.txt' -o -name '*.cmake' | xargs sed -i \
		-e 's/-Werror=cast-function-type-mismatch//g' \
		-e 's/-Werror //g' \
		-e 's/ -Werror//g'
elif [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "Patching libdispatch for FreeBSD..."
	SOURCES_DIR=${PROJECT_DIR}/Libraries/libdispatch/freebsd/patches
	for patch_file in ${PROJECT_DIR}/Libraries/libdispatch/freebsd/*.patch; do
    patch -p1 < ${patch_file}
	done
	# Match dispatch's public ABI major (project VERSION 1.3), including existing
	# FreeBSD consumers linked against libdispatch.so.1. Never rename a symlink
	# over its missing target as the old postinstall did.
	dispatch_abi="set_target_properties(dispatch PROPERTIES VERSION 1.3 SOVERSION 1)"
	if ! grep -Fqx "$dispatch_abi" src/CMakeLists.txt; then
		printf '\n%s\n' "$dispatch_abi" >> src/CMakeLists.txt || exit 1
	fi
fi
rm -rf _build 2>/dev/null
mkdir -p _build
cd _build

C_FLAGS="-Wno-error=unused-but-set-variable -Wno-error=cast-function-type-mismatch -Wno-cast-function-type-mismatch"
$CMAKE_CMD .. \
	-DCMAKE_C_COMPILER="${C_COMPILER}" \
	-DCMAKE_CXX_COMPILER="${CXX_COMPILER}" \
	-DCMAKE_C_FLAGS="${C_FLAGS}" \
	-DCMAKE_CXX_FLAGS="${C_FLAGS}" \
	-DCMAKE_INSTALL_PREFIX=${NEXTSPACE_PREFIX} \
	-DCMAKE_INSTALL_LIBDIR=${NEXTSPACE_PREFIX}/lib \
	-DCMAKE_INSTALL_MANDIR=${NEXTSPACE_PREFIX}/Documentation/man \
	-DINSTALL_PRIVATE_HEADERS=YES \
	-DBUILD_TESTING=OFF \
	\
	-DCMAKE_SKIP_RPATH=ON \
	-DCMAKE_BUILD_TYPE=Debug \
	|| exit 1
#	-DCMAKE_LINKER=/usr/bin/ld.gold \

$MAKE_CMD clean
$MAKE_CMD

#----------------------------------------
# Install
#----------------------------------------
run_install

#----------------------------------------
# Postinstall
#----------------------------------------
$RM_CMD $DEST_DIR${NEXTSPACE_PREFIX}/include/Block_private.h
SHORT_VER=`echo ${libdispatch_version} | awk -F. '{print $1}'`

cd ${DEST_DIR}${NEXTSPACE_PREFIX}/lib

$ECHO "-- Creating link for libBlocksRuntime.so.${libdispatch_version}"
$MV_CMD libBlocksRuntime.so libBlocksRuntime.so.${libdispatch_version}
$LN_CMD libBlocksRuntime.so.${libdispatch_version} libBlocksRuntime.so.${SHORT_VER}
$LN_CMD libBlocksRuntime.so.${libdispatch_version} libBlocksRuntime.so

$ECHO "-- Creating link for libdispatch.so.${libdispatch_version}"
$MV_CMD libdispatch.so libdispatch.so.${libdispatch_version}
$LN_CMD libdispatch.so.${libdispatch_version} libdispatch.so.${SHORT_VER}
$LN_CMD libdispatch.so.${libdispatch_version} libdispatch.so

refresh_ldconfig
