#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
if [ ${OS_ID} != "debian" ] && [ ${OS_ID} != "ubuntu" ] && [ ${OS_ID} != "freebsd" ]; then
	${ECHO} ">>> Installing ${OS_ID} packages for ObjC 2.0 runtime build"
	${ECHO} "RedHat-based Linux distribution: calling 'yum -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/libobjc2.spec
	DEPS=`rpmspec -q --buildrequires ${SPEC_FILE} | grep -v "libdispatch-devel" | awk -c '{print $1}'`
	sudo yum -y install ${DEPS} || exit 1
fi

#----------------------------------------
# Download
#----------------------------------------
OBJC_PKG_NAME=libobjc2-${libobjc2_version}
ROBIN_MAP_VERSION=1.2.1
ROBIN_MAP_PKG_NAME=v${ROBIN_MAP_VERSION}.tar.gz

if [ ! -d ${BUILD_ROOT}/libobjc2-${libobjc2_version} ]; then
	curl -L https://github.com/gnustep/libobjc2/archive/v${libobjc2_version}.tar.gz -o ${BUILD_ROOT}/libobjc2-${libobjc2_version}.tar.gz
	curl -L https://github.com/Tessil/robin-map/archive/${ROBIN_MAP_PKG_NAME} -o ${BUILD_ROOT}/libobjc2_robin-map.tar.gz

	cd ${BUILD_ROOT}
	tar zxf libobjc2-${libobjc2_version}.tar.gz
	tar zxf libobjc2_robin-map.tar.gz
fi

#----------------------------------------
# Build
#----------------------------------------
# build robin-map
${CMAKE_CMD} \
	-DCMAKE_CXX_COMPILER=${CXX_COMPILER} \
	-B${BUILD_ROOT}/robin-map-${ROBIN_MAP_VERSION} \
	-S${BUILD_ROOT}/robin-map-${ROBIN_MAP_VERSION}
${CMAKE_CMD} --build ${BUILD_ROOT}/robin-map-${ROBIN_MAP_VERSION}
# build libobjc2
cd ${BUILD_ROOT}/${OBJC_PKG_NAME} || exit 1
rm -rf .build 2>/dev/null
mkdir -p .build
cd ./.build

$CMAKE_CMD .. \
	-Dtsl-robin-map_DIR=${BUILD_ROOT}/robin-map-${ROBIN_MAP_VERSION} \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
	-DCMAKE_C_COMPILER=${C_COMPILER} \
	-DCMAKE_CXX_COMPILER=${CXX_COMPILER} \
	-DGNUSTEP_INSTALL_TYPE=NONE \
	-DCMAKE_C_FLAGS="-I/usr/local/include -I${NEXTSPACE_PREFIX}/include -g" \
	-DCMAKE_LIBRARY_PATH=${NEXTSPACE_PREFIX}/lib \
	-DCMAKE_INSTALL_LIBDIR=lib \
	-DCMAKE_INSTALL_PREFIX=${NEXTSPACE_PREFIX} \
	-DCMAKE_MODULE_LINKER_FLAGS="-Wl,-rpath,${NEXTSPACE_PREFIX}/lib" \
	-DCMAKE_SKIP_RPATH=ON \
	-DTESTS=OFF \
	-DCMAKE_BUILD_TYPE=Release \
	|| exit 1

$MAKE_CMD clean
$MAKE_CMD

#----------------------------------------
# Install
#----------------------------------------
if [ -f $DEST_DIR${NEXTSPACE_PREFIX}/include/Block.h ]; then
	$MV_CMD $DEST_DIR${NEXTSPACE_PREFIX}/include/Block.h $DEST_DIR${NEXTSPACE_PREFIX}/include/Block-libdispatch.h || exit 1
fi
$INSTALL_CMD || exit 1
if [ -f $DEST_DIR${NEXTSPACE_PREFIX}/include/Block-libdispatch.h ]; then
	$MV_CMD $DEST_DIR${NEXTSPACE_PREFIX}/include/Block.h $DEST_DIR${NEXTSPACE_PREFIX}/include/Block-libobjc.h || exit 1
	$MV_CMD $DEST_DIR${NEXTSPACE_PREFIX}/include/Block-libdispatch.h $DEST_DIR${NEXTSPACE_PREFIX}/include/Block.h || exit 1
fi

if [ "$DEST_DIR" = "" ]; then
	ns_refresh_linker_cache || exit 1
fi
