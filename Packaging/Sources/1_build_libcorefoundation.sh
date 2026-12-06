#!/bin/sh

. ../environment.sh
#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for CoreFoundation library build"
if [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	ns_as_root pkg install --yes --quiet ${CORE_SYSTEM_DEPS} || exit 1
elif [ ${OS_ID} = "debian" ] || [ ${OS_ID} = "ubuntu" ]; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	sudo apt-get install -y ${RUNTIME_DEPS} || exit 1
else
	${ECHO} ">>> Installing ${OS_ID} packages for CoreFoundation build"
	${ECHO} "RedHat-based Linux distribution: calling 'yum -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/libcorefoundation.spec
	DEPS=`rpmspec -q --buildrequires ${SPEC_FILE} | awk -c '{print $1}'`
	sudo yum -y install ${DEPS} git || exit 1
fi

#----------------------------------------
# Download
#----------------------------------------
CF_PKG_NAME=apple-corefoundation-${libcorefoundation_version}
CFNET_PKG_NAME=apple-cfnetwork

if [ ${OS_ID} = "freebsd" ]; then
	# Upstream CoreFoundation includes FreeBSD build support at this revision.
	CF_SOURCE_REF=9e27fa550d759e8dc6132ce70834d3c94d493254
	if [ ! -d "${BUILD_ROOT}/${CF_PKG_NAME}" ]; then
		git clone https://github.com/trunkmaster/apple-corefoundation "${BUILD_ROOT}/${CF_PKG_NAME}" || exit 1
	fi
	git -C "${BUILD_ROOT}/${CF_PKG_NAME}" checkout --detach "$CF_SOURCE_REF" || exit 1
else
	if [ ! -d ${BUILD_ROOT}/${CF_PKG_NAME} ]; then
		git clone --depth 1 https://github.com/trunkmaster/apple-corefoundation ${BUILD_ROOT}/${CF_PKG_NAME}
	fi
	if [ ! -d ${BUILD_ROOT}/${CFNET_PKG_NAME} ]; then
		git clone --depth 1 https://github.com/trunkmaster/apple-cfnetwork ${BUILD_ROOT}/${CFNET_PKG_NAME}
	fi
fi

#----------------------------------------
# Build
#----------------------------------------
# CoreFoundation
cd ${BUILD_ROOT}/${CF_PKG_NAME} || exit 1
rm -rf .build 2>/dev/null
mkdir -p .build
cd .build
C_FLAGS="-I/usr/local/include -I${NEXTSPACE_PREFIX}/include -Wno-switch -Wno-enum-conversion"
$CMAKE_CMD .. \
	-DCMAKE_C_COMPILER=${C_COMPILER} \
	-DCMAKE_C_FLAGS="${C_FLAGS}" \
	-DCMAKE_SHARED_LINKER_FLAGS="-L/usr/local/lib -L${NEXTSPACE_PREFIX}/lib -luuid" \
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
# No support for FreeBSD yet
if [ ${OS_ID} != "freebsd" ]; then
	if [ -n  "$libcfnetwork_version" ]; then
		cd ${BUILD_ROOT}/${CFNET_PKG_NAME} || exit 1
		rm -rf .build 2>/dev/null
		mkdir -p .build
		cd .build
		CFN_CFLAGS="-F../../${CF_PKG_NAME}/.build -I/usr/local/include -I${NEXTSPACE_PREFIX}/include"
		CFN_LD_FLAGS="-L${NEXTSPACE_PREFIX}/lib -L../../${CF_PKG_NAME}/.build/CoreFoundation.framework"
		cmake .. \
			-DCMAKE_C_COMPILER=${C_COMPILER} \
			-DCMAKE_CXX_COMPILER=clang++ \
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
fi

#----------------------------------------
# Install
#----------------------------------------

### CoreFoundation
cd ${BUILD_ROOT}/${CF_PKG_NAME}/.build || exit 1
CF_DIR=${DEST_DIR}${NEXTSPACE_PREFIX}/Frameworks/CoreFoundation.framework
if [ ${OS_ID} = "freebsd" ]; then
    # A prior install leaves framework aliases pointing into Versions/.
    # Remove only these aliases so CMake installs fresh real files/directories
    # before the versioned layout below is rebuilt. Otherwise Headers becomes
    # a dangling self-referential alias when Versions/ is removed.
    for framework_alias in Headers PrivateHeaders Modules libCoreFoundation.so; do
        if [ -L "${CF_DIR}/${framework_alias}" ]; then
            $RM_CMD "${CF_DIR}/${framework_alias}" || exit 1
        fi
    done
fi
$INSTALL_CMD || exit 1

ver=${libcorefoundation_version}

if [ ${OS_ID} = "freebsd" ]; then
	# Move CMake's framework files into the NextSpace versioned layout.
	VDIR=${CF_DIR}/Versions/${ver}
	$RM_CMD -rf "${VDIR}" || exit 1
	$MKDIR_CMD "${VDIR}" || exit 1
	for directory in Headers PrivateHeaders Modules; do
		if [ -d "${CF_DIR}/${directory}" ]; then
			$MV_CMD "${CF_DIR}/${directory}" "${VDIR}/" || exit 1
			$LN_CMD "Versions/Current/${directory}" "${CF_DIR}/${directory}" || exit 1
		fi
	done
	$MV_CMD "${CF_DIR}"/libCoreFoundation.so* "${VDIR}/" || exit 1
	( cd "${CF_DIR}/Versions" && $LN_CMD "${ver}" Current ) || exit 1
	( cd "${CF_DIR}" &&
		$LN_CMD "Versions/Current/libCoreFoundation.so.${ver}" libCoreFoundation.so &&
		$LN_CMD "Versions/Current/libCoreFoundation.so.${ver}" CoreFoundation ) || exit 1
else
	$MKDIR_CMD ${CF_DIR}/Versions/${libcorefoundation_version}
	cd $CF_DIR
	# Headers
	$MV_CMD Headers Versions/${libcorefoundation_version}
	$LN_CMD Versions/Current/Headers Headers
	cd Versions
	$LN_CMD ${libcorefoundation_version} Current
	cd ..
	# Libraries
	$MV_CMD libCoreFoundation.so* Versions/${libcorefoundation_version}
	$LN_CMD Versions/Current/libCoreFoundation.so.${libcorefoundation_version} libCoreFoundation.so
	$LN_CMD Versions/Current/libCoreFoundation.so.${libcorefoundation_version} CoreFoundation
	cd ../../lib
	$RM_CMD libCoreFoundation.so*
	$LN_CMD ../Frameworks/CoreFoundation.framework/Versions/${libcorefoundation_version}/libCoreFoundation.so* ./
fi

### CFNetwork
if [ ${OS_ID} != "freebsd" ]; then
	if [ -n  "$libcfnetwork_version" ]; then
		cd ${BUILD_ROOT}/${CFNET_PKG_NAME}/.build || exit 1
		$INSTALL_CMD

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
fi

if [ "$DEST_DIR" = "" ]; then
	ns_refresh_linker_cache || exit 1
fi
