#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for CoreFoundation library build"
if is_debian_like; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	install_apt_packages ${RUNTIME_DEPS}
elif [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	${SUDO_CMD} pkg install --yes ${BUILD_TOOLS} ${CORE_SYSTEM_DEPS}
else
	${ECHO} ">>> Installing ${OS_ID} packages for CoreFoundation build"
	${ECHO} "RedHat-based Linux distribution: calling 'sudo ${RPM_PACKAGE_MANAGER} -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/libcorefoundation.spec
	install_rpm_spec_buildrequires "${SPEC_FILE}"
	install_rpm_packages git
fi

#----------------------------------------
# Download
#----------------------------------------
CF_PKG_NAME=apple-corefoundation-${libcorefoundation_version}
CFNET_PKG_NAME=apple-cfnetwork

if [ ! -d ${BUILD_ROOT}/${CF_PKG_NAME} ]; then
    git clone --depth 1 https://github.com/trunkmaster/apple-corefoundation ${BUILD_ROOT}/${CF_PKG_NAME}
fi
if [ ! -d ${BUILD_ROOT}/${CFNET_PKG_NAME} ]; then
    git clone --depth 1 https://github.com/trunkmaster/apple-cfnetwork ${BUILD_ROOT}/${CFNET_PKG_NAME}
fi

#----------------------------------------
# Build
#----------------------------------------
# CoreFoundation
cd ${BUILD_ROOT}/${CF_PKG_NAME} || exit 1
rm -rf .build 2>/dev/null
mkdir -p .build
cd .build
C_FLAGS="-I${NEXTSPACE_PREFIX}/include -I/usr/local/include -Wno-switch -Wno-enum-conversion"
$CMAKE_CMD .. \
	-DCMAKE_C_COMPILER=${C_COMPILER} \
	-DCMAKE_C_FLAGS="${C_FLAGS}" \
	-DCMAKE_SHARED_LINKER_FLAGS="-L${NEXTSPACE_PREFIX}/lib -L/usr/local/lib -luuid" \
	-DCF_DEPLOYMENT_SWIFT=NO \
	-DBUILD_SHARED_LIBS=YES \
	-DCMAKE_INSTALL_PREFIX=${NEXTSPACE_PREFIX} \
	-DCMAKE_INSTALL_LIBDIR=${NEXTSPACE_PREFIX}/lib \
	-DCMAKE_LIBRARY_PATH=${NEXTSPACE_PREFIX}/lib \
	\
	-DCMAKE_SKIP_RPATH=ON \
	-DCMAKE_BUILD_TYPE=Debug \
	|| exit 1

$MAKE_CMD || exit 1

# CFNetwork
if [ -n  "$libcfnetwork_version" ]; then
	cd ${BUILD_ROOT}/${CFNET_PKG_NAME} || exit 1
	rm -rf .build 2>/dev/null
	mkdir -p .build
	cd .build
	CFN_CFLAGS="-F../../${CF_PKG_NAME}/.build -I${NEXTSPACE_PREFIX}/include"
	CFN_LD_FLAGS="-L../../${CF_PKG_NAME}/.build/CoreFoundation.framework -L${NEXTSPACE_PREFIX}/lib"
	cmake .. \
		-DCMAKE_C_COMPILER=${C_COMPILER} \
		-DCMAKE_CXX_COMPILER=${CXX_COMPILER} \
		-DCFNETWORK_CFLAGS="${CFN_CFLAGS}" \
		-DCFNETWORK_LDLAGS="${CFN_LD_FLAGS}" \
		-DBUILD_SHARED_LIBS=YES \
		-DCMAKE_INSTALL_PREFIX=${NEXTSPACE_PREFIX} \
		-DCMAKE_INSTALL_LIBDIR=${NEXTSPACE_PREFIX}/lib \
		\
		-DCMAKE_SKIP_RPATH=ON \
		-DCMAKE_BUILD_TYPE=Debug
	$MAKE_CMD || exit 1
fi

#----------------------------------------
# Install
#----------------------------------------

### CoreFoundation
cd "${BUILD_ROOT}/${CF_PKG_NAME}/.build" || exit 1
CF_DIR=${DEST_DIR}${NEXTSPACE_PREFIX}/Frameworks/CoreFoundation.framework
ver=${libcorefoundation_version}
version_headers=${CF_DIR}/Versions/${ver}/Headers

if [ "$OS_ID" = freebsd ] && [ -L "${CF_DIR}/Headers" ] &&
    ! [ "${CF_DIR}/Headers" -ef "$version_headers" ]; then
    # Keep CMake from writing through an alias to an earlier version.
    $RM_CMD -f "${CF_DIR}/Headers" || exit 1
fi
if [ "$OS_ID" = freebsd ] && [ -n "$DEST_DIR" ]; then
    "$MAKE_CMD" install "DESTDIR=$DEST_DIR" || exit 1
else
    run_install || exit 1
fi

$MKDIR_CMD "${CF_DIR}/Versions/${ver}" || exit 1
cd "$CF_DIR" || exit 1

# On a FreeBSD reinstall, CMake installs through the existing Headers alias.
# Moving the alias would try to replace the directory it points to.
if [ "$OS_ID" = freebsd ] && [ -L Headers ]; then
    if ! [ Headers -ef "$version_headers" ] || [ ! -f Headers/CoreFoundation.h ]; then
        echo "CoreFoundation headers are missing from $version_headers" >&2
        exit 1
    fi
else
    if [ "$OS_ID" = freebsd ]; then
        [ -f Headers/CoreFoundation.h ] || exit 1
        $RM_CMD -rf "$version_headers" || exit 1
    fi
    $MV_CMD Headers "Versions/${ver}" || exit 1
    $LN_CMD Versions/Current/Headers Headers || exit 1
fi

cd Versions || exit 1
# Replace Current itself when it is already a symlink to a directory.
$LN_CMD -n "$ver" Current || exit 1
if [ "$OS_ID" = freebsd ] && [ -L "$ver/$ver" ] &&
    [ "$(readlink "$ver/$ver")" = "$ver" ]; then
    # A previous reinstall may have followed Current and left this link.
    $RM_CMD -f "$ver/$ver" || exit 1
fi
cd .. || exit 1
# Libraries
$MV_CMD libCoreFoundation.so* "Versions/${ver}" || exit 1
$LN_CMD "Versions/Current/libCoreFoundation.so.${ver}" libCoreFoundation.so || exit 1
$LN_CMD "Versions/Current/libCoreFoundation.so.${ver}" CoreFoundation || exit 1
cd ../../lib || exit 1
$RM_CMD libCoreFoundation.so* || exit 1
$LN_CMD "../Frameworks/CoreFoundation.framework/Versions/${ver}"/libCoreFoundation.so* ./ || exit 1

### CFNetwork
if [ -n  "$libcfnetwork_version" ]; then
	cd ${BUILD_ROOT}/${CFNET_PKG_NAME}/.build || exit 1
	run_install

	CFNET_DIR=${DEST_DIR}${NEXTSPACE_PREFIX}/Frameworks/CFNetwork.framework

	$MKDIR_CMD $CFNET_DIR/Versions/${libcfnetwork_version}
	cd $CFNET_DIR
	# Headers
	$MV_CMD Headers Versions/${libcfnetwork_version}
	$LN_CMD Versions/Current/Headers Headers
	cd Versions
	$LN_CMD ${libcfnetwork_version} Current
	cd ..
	# Libraries
	$MV_CMD libCFNetwork.so* Versions/${libcfnetwork_version}
	$LN_CMD Versions/Current/libCFNetwork.so.${libcfnetwork_version} libCFNetwork.so
	$LN_CMD Versions/Current/libCFNetwork.so.${libcfnetwork_version} CFNetwork
	cd ../../lib
	$RM_CMD libCFNetwork.so*
	$LN_CMD ../Frameworks/CFNetwork.framework/Versions/${libcfnetwork_version}/libCFNetwork.so* ./
fi

refresh_ldconfig
