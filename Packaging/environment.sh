###############################################################################
# Variables
###############################################################################
ECHO="printf %b\n"
ECHO_N="printf %b"
_PWD=`pwd`


#----------------------------------------
# Operating system
#----------------------------------------
OS_TYPE=`uname -s`
if [ ${OS_TYPE} = "FreeBSD" ]; then
  OS_ID="freebsd"
  _RELEASE=`uname -r`
  OS_VERSION=`echo ${_RELEASE} | awk -F. '{print $1}'`
  OS_NAME="FreeBSD"
else
  . /etc/os-release
  # OS type like "rhel"
  OS_LIKE=`echo "${ID_LIKE}" | awk '{print $1}'`
  # OS name like "fedora"
  OS_ID="$ID"
  _ID=`echo "${ID}" | awk -F\" '{print $2}'`
  if [ -n "${_ID}" ] && [ "${_ID}" != " " ]; then
    OS_ID=${_ID}
  fi
  # OS version like "39"
  OS_VERSION="$VERSION_ID"
  _VER=`echo "${VERSION_ID}" | awk -F\. '{print $1}'`
  if [ -n "${_VER}" ] && [ "${_VER}" != " " ]; then
    OS_VERSION=$_VER
  fi
  # Name like "Fedora Linux"
  OS_NAME=$NAME
  ${ECHO} "OS:\t\t${OS_ID}-${OS_VERSION}"
fi

#----------------------------------------
# Libraries and applications
#----------------------------------------
# Apple
if [ ${OS_ID} = "freebsd" ]; then
  libdispatch_version=5.10.1
else
  libdispatch_version=6.0.2
  libcfnetwork_version=129.20
fi
libcorefoundation_version=5.9.2
# GNUstep
libobjc2_version=2.2.1
gnustep_make_version=2_9_2
gnustep_base_version=1_31_1
gnustep_gui_version=0_32_0
gorm_version=1_5_0
projectcenter_version=0_7_0

#---------------------------------------
# Machine
#---------------------------------------
MACHINE=`uname -m`
if [ -f /proc/device-tree/model ];then
	MODEL=`cat /proc/device-tree/model | awk '{print $1}'`
else
	MODEL="unkown"
fi

if [ -f /proc/device-tree/compatible ];then
	GPU=`tr -d '\0' < /proc/device-tree/compatible | awk -F, '{print $3}'`
else
	GPU="unknown"
fi

#----------------------------------------
# Install prefix
#----------------------------------------
# FreeBSD convention places add-on software under /usr/local; other
# platforms' packaging already targets /usr/NextSpace.
if [ ${OS_ID} = "freebsd" ]; then
  NEXTSPACE_PREFIX=/usr/local/NextSpace
else
  NEXTSPACE_PREFIX=/usr/NextSpace
fi

#----------------------------------------
# Directory where nextspace GitHub repo resides
#----------------------------------------
cd ../..
PROJECT_DIR=`pwd`
${ECHO} "NextSpace repo:\t${PROJECT_DIR}"
cd ${_PWD}

if [ -z "$BUILD_RPM" ]; then
  BUILD_ROOT="${BUILD_ROOT:-${_PWD}/BUILD_ROOT}"
  if [ ! -d ${BUILD_ROOT} ]; then
    mkdir ${BUILD_ROOT}
  fi
  ${ECHO} "Build in:\t${BUILD_ROOT}"

  if [ "$1" != "" ];then
    DEST_DIR=${1}
    ${ECHO} "Install in:\t${1}"
  else
    DEST_DIR=""
  fi
else
  print_H2 "===== Create rpmbuild directories..."
  RELEASE_USR="$_PWD/$OS_ID-$OS_VERSION/NSUser"
  RELEASE_DEV="$_PWD/$OS_ID-$OS_VERSION/NSDeveloper"
  mkdir -p ${RELEASE_USR}
  mkdir -p ${RELEASE_DEV}

  RPM_SOURCES_DIR=~/rpmbuild/SOURCES
  RPM_SPECS_DIR=~/rpmbuild/SPECS
  RPMS_DIR=~/rpmbuild/RPMS/`uname -m`
  mkdir -p $RPM_SOURCES_DIR
  mkdir -p $RPM_SPECS_DIR

  ${ECHO} "RPMs directory:\t$RPMS_DIR"
fi

. ../functions.sh
#----------------------------------------
# Package dependencies
#----------------------------------------
SUDO_CMD=sudo
if [ "${OS_ID}" = "debian" ] || [ "${OS_ID}" = "ubuntu" ]; then
  DEPS_FILE="./${OS_ID}-${OS_VERSION}.deps.sh"
  if [ ! -f "${DEPS_FILE}" ]; then
    echo "Unsupported ${OS_ID}-${OS_VERSION}: missing ${DEPS_FILE}"
    exit 1
  fi
  . "${DEPS_FILE}" || exit 1
elif [ ${OS_ID} = "freebsd" ]; then
  . ./${OS_ID}-${OS_VERSION}.deps.sh || exit 1
  SUDO_CMD=
  if [ "$(id -u)" != "0" ]; then
    SUDO_CMD=doas
  fi
  prepare_freebsd_environment || exit 1
else
  prepare_redhat_environment || exit 1
fi

#----------------------------------------
# Tools
#----------------------------------------
# Make
CMAKE_CMD=cmake
if type "gmake" 2>/dev/null >/dev/null ;then
  MAKE_CMD=gmake
else
  MAKE_CMD=make
fi
#
if [ "$1" != "" ];then
  INSTALL_CMD="${MAKE_CMD} install DESTDIR=${1}"
else
  INSTALL_CMD="sudo -E ${MAKE_CMD} install"
fi

# Utilities
if [ "$1" != "" ];then
  RM_CMD="rm"
  LN_CMD="ln -sf"
  MV_CMD="mv -v"
  CP_CMD="cp -R"
  MKDIR_CMD="mkdir -p"
else
  RM_CMD="${SUDO_CMD} rm"
  LN_CMD="${SUDO_CMD} ln -sf"
  MV_CMD="${SUDO_CMD} mv -v"
  CP_CMD="${SUDO_CMD} cp -R"
  MKDIR_CMD="${SUDO_CMD} mkdir -p"
fi

# Linker
if is_debian_like || [ ${OS_ID} = "freebsd" ]; then
  LD_GOLD_FLAG=""
  if [ -x /usr/bin/ld.gold ]; then
    LD_GOLD_FLAG="-fuse-ld=/usr/bin/ld.gold"
  fi
  if command -v ld >/dev/null 2>&1; then
    if ld -v 2>/dev/null | grep "gold" >/dev/null 2>&1; then
      ${ECHO} "Using linker:\tGold"
    else
      ${ECHO} "Using linker:\t`ld -v 2>&1 | head -n 1`"
    fi
  else
    ${ECHO} "Linker not found yet; build scripts will install binutils via BUILD_TOOLS."
  fi
else
  ld -v | grep "gold" 2>&1 > /dev/null
  if [ "$?" = "1" ]; then
    ${ECHO} "Setting up Gold linker..."
    ${SUDO_CMD} update-alternatives --install /usr/bin/ld ld /usr/bin/ld.gold 100
    ${SUDO_CMD} update-alternatives --install /usr/bin/ld ld /usr/bin/ld.bfd 10
    ${SUDO_CMD} update-alternatives --auto ld
    ld -v | grep "gold" 2>&1 > /dev/null
    if [ "$?" = "1" ]; then
      ${ECHO} "Failed to setup Gold linker"
      exit 1
    fi
  else
    ${ECHO} "Using linker:\tGold"
  fi
fi

# Compiler
if [ "$OS_ID" = "fedora" ] || [ "$OS_LIKE" = "rhel" ] || [ "$OS_ID" = "debian" ] || [ "$OS_ID" = "ubuntu" ] || [ "$OS_ID" = "ultramarine" ] || [ "$OS_ID" = "freebsd" ]; then
  if [ -n "${CC:-}" ]; then
    C_COMPILER="${CC}"
  elif command -v clang >/dev/null 2>&1; then
    C_COMPILER=`command -v clang`
  else
    ${ECHO} "clang not found yet; build scripts will install it via BUILD_TOOLS."
    C_COMPILER=clang
  fi
  if [ -n "${CXX:-}" ]; then
    CXX_COMPILER="${CXX}"
  elif command -v clang++ >/dev/null 2>&1; then
    CXX_COMPILER=`command -v clang++`
  else
    ${ECHO} "clang++ not found yet; build scripts will install it via BUILD_TOOLS."
    CXX_COMPILER=clang++
  fi
fi
