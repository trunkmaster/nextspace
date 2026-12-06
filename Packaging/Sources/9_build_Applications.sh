#!/bin/sh

. ../environment.sh
. /etc/profile.d/nextspace.sh

_PWD=`pwd`

#----------------------------------------
# Install package dependecies
#----------------------------------------
${ECHO} ">>> Installing ${OS_ID} packages for NextSpace applications build"
if [ ${OS_ID} = "debian" ] || [ ${OS_ID} = "ubuntu" ]; then
	${ECHO} "Debian-based Linux distribution: calling 'apt-get install'."
	sudo apt-get install -y ${APPS_BUILD_DEPS}
	sudo apt-get install -y ${APPS_RUN_DEPS}
elif [ ${OS_ID} = "freebsd" ]; then
	${ECHO} "FreeBSD: calling 'pkg install'..."
	ns_as_root pkg install --yes --quiet ${APPLICATIONS_DEPS} || exit 1
else
	${ECHO} "RedHat-based Linux distribution: calling 'yum -y install'."
	SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/nextspace-applications.spec
	DEPS=`rpmspec -q --buildrequires ${SPEC_FILE} | grep -v "nextspace" | grep -v "corefoundation" | awk -c '{print $1}'`
	sudo yum -y install ${DEPS} || exit 1
	DEPS=`rpmspec -q --requires ${SPEC_FILE} | grep -v corefoundation | grep -v nextspace`
	sudo yum -y install ${DEPS} || exit 1
fi

#----------------------------------------
# Download
#----------------------------------------
SOURCES_DIR=${PROJECT_DIR}
APP_BUILD_DIR=${BUILD_ROOT}/Applications
GORM_BUILD_DIR=${BUILD_ROOT}/gorm-${gorm_version}
PC_BUILD_DIR=${BUILD_ROOT}/projectcenter-${projectcenter_version}

if [ -d ${APP_BUILD_DIR} ]; then
	ns_as_root rm -rf "$APP_BUILD_DIR" || exit 1
fi
cp -R ${SOURCES_DIR}/Applications ${BUILD_ROOT}

# GORM
if [ -d ${GORM_BUILD_DIR} ]; then
	ns_as_root rm -rf "$GORM_BUILD_DIR" || exit 1
fi
git_remote_archive https://github.com/gnustep/apps-gorm ${GORM_BUILD_DIR} gorm-${gorm_version}

# ProjectCenter
if [ -d ${PC_BUILD_DIR} ]; then
	ns_as_root rm -rf "$PC_BUILD_DIR" || exit 1
fi
git_remote_archive https://github.com/gnustep/apps-projectcenter ${PC_BUILD_DIR} projectcenter-${projectcenter_version}

#----------------------------------------
# Build
#----------------------------------------
if [ "${OS_ID}" = "freebsd" ]; then
    sh "${SOURCES_DIR}/Libraries/libghostty-vt/freebsd/build.sh" \
        "${BUILD_ROOT}/ghostty-vt" "${NEXTSPACE_PREFIX}" || exit 1
fi

. /Developer/Makefiles/GNUstep.sh

cd ${APP_BUILD_DIR}
export CC=${C_COMPILER}
export CMAKE=${CMAKE_CMD}
$MAKE_CMD clean
$MAKE_CMD || exit 1
$INSTALL_CMD || exit

export GNUSTEP_INSTALLATION_DOMAIN=NETWORK
cd ${GORM_BUILD_DIR}
tar zxf ${SOURCES_DIR}/Libraries/gnustep/gorm-images.tar.gz
patch -p1 < ${SOURCES_DIR}/Libraries/gnustep/gorm.patch
$MAKE_CMD
$INSTALL_CMD || exit

cd ${PC_BUILD_DIR}
tar zxf ${SOURCES_DIR}/Libraries/gnustep/projectcenter-images.tar.gz
patch -p1 < ${SOURCES_DIR}/Libraries/gnustep/pc.patch
$MAKE_CMD
$INSTALL_CMD || exit

if [ "${OS_ID}" != "freebsd" ] || [ -z "$DEST_DIR" ]; then
    ns_refresh_linker_cache || exit 1
fi

#----------------------------------------
# Post install
#----------------------------------------
if [ "$DEST_DIR" = "" ] && [ "$GITHUB_ACTIONS" != "true" ] && [ ${OS_ID} != "freebsd" ]; then
	# Login
	systemctl --quiet is-active loginwindow.service
	if [ $? -eq 0 ];then
		${ECHO} "A Login panel is already running: refresh systemd unit info."
		sudo systemctl daemon-reload
	else
		print_H2 "Setting up Login window service to run at system startup..."
		systemctl --quiet is-active display-manager.service
		if [ $? -eq 0 ];then
			if [ -z $DISPLAY ];then
				print_H2 "A session manager is already running: we must stop it now."
				sudo systemctl stop display-manager.service
			else
				print_H1 "You're in graphical session.\nTo enable Login panel you need to execute the following commands in console:\n  $ sudo systemctl stop display-manager.service\n  $ sudo systemctl enable ${NEXTSPACE_PREFIX}/lib/systemd/loginwindow.service"
			fi
		else
			systemctl --quiet is-enabled display-manager.service
			if [ $? -eq 0 ];then
				print_H2 "A session manager is already set: we must disable it now."
				sudo systemctl disable display-manager.service
			fi
			${ECHO} "Setting up Login window service..."
			sudo systemctl enable ${NEXTSPACE_PREFIX}/lib/systemd/loginwindow.service
			sudo systemctl set-default graphical.target
		fi
	fi

	# SELinux
	if [ -f /etc/selinux/config ]; then
		SELINUX_STATE=`grep "^SELINUX=.*" /etc/selinux/config | awk -F= '{print $2}'`
		if [ "${SELINUX_STATE}" != "disabled" ]; then
			${ECHO} -n "SELinux enabled - dissabling it..."
			sudo sed -i -e ' s/SELINUX=.*/SELINUX=disabled/' /etc/selinux/config
			${ECHO} "done"
			${ECHO} "Please reboot to apply changes."
		fi
	fi

fi

cd ${_PWD} || exit 1

#---------------------------------------
# Inform about the RPI flickering issue
#---------------------------------------

if [ "$MACHINE" = "aarch64" ] && [ "$MODEL" = "Raspberry" ] && [ "$GPU" = "bcm2711" ];then
	if [ -f ${_PWD}/rpi_info.sh ];then
		. "${_PWD}/rpi_info.sh"
	fi
fi