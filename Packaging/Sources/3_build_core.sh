#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install package dependecies
#----------------------------------------
if [ ${OS_ID} != "freebsd" ]; then
	if is_debian_like; then
		install_apt_packages ${RUNTIME_RUN_DEPS} ${GNUSTEP_MAKE_DEPS} || exit 1
	else
		SPEC_FILE=${PROJECT_DIR}/Packaging/RedHat/SPECS/nextspace-core.spec
		install_rpm_spec_requires "${SPEC_FILE}" "libobjc2" "libdispatch" "nextspace-core" "git" "clang"  || exit 1
	fi
fi

#----------------------------------------
# Install system configuration files
#----------------------------------------
CORE_OS_SOURCES=${PROJECT_DIR}/OS
if [ ${OS_ID} = "freebsd" ]; then
	CORE_SOURCES=${CORE_OS_SOURCES}/FreeBSD
else
	CORE_SOURCES=${CORE_OS_SOURCES}/Linux
fi

if [ ! -d "${CORE_OS_SOURCES}" ]; then
	print_ERR "ERROR: Missing core resources directory: ${CORE_SOURCES}\033[0m"
	exit 1
fi

print_H2 "Populating /etc... /usr..."

# /.hidden
if [ -f "${CORE_OS_SOURCES}/dot_hidden" ]; then
	$CP_CMD "${CORE_OS_SOURCES}/dot_hidden" /.hidden || exit 1
fi

# Preferences
# The source tree keeps user defaults under /etc/skel. Do not install global
# /Library/Preferences here; the clean project leaves this disabled.
#$MKDIR_CMD $DEST_DIR/Library/Preferences
#$CP_CMD "${CORE_SOURCES}"/Library/Preferences/* $DEST_DIR/Library/Preferences/

# Linker cache
print_H2 "Linker cache"
if [ ${OS_ID} = "freebsd" ]; then
	if ! [ -f /etc/ld-elf.so.conf.d ]; then
		$CP_CMD -v "${CORE_SOURCES}/etc/ld-elf.so.conf" $DEST_DIR/etc/  || exit 1
	else
		grep NextSpace /etc/ld-elf.so.conf
		if [ $? = 1 ];then
			cat "${CORE_SOURCES}/etc/ld-elf.so.conf" >> $DEST_DIR/etc/ld-elf.so.conf  || exit 1
		fi
	fi
else
	if ! [ -d $DEST_DIR/etc/ld.so.conf.d ]; then
		$MKDIR_CMD -v $DEST_DIR/etc/ld.so.conf.d  || exit 1
	fi
	$CP_CMD -v "${CORE_SOURCES}/etc/ld.so.conf.d/nextspace.conf" $DEST_DIR/etc/ld.so.conf.d/  || exit 1
fi

$MKDIR_CMD /Library/Libraries  || exit 1
$MKDIR_CMD /Developer/Libraries  || exit 1
refresh_ldconfig

# X11
print_H2 "X11 resources"
if [ -f "${CORE_OS_SOURCES}/etc/X11/Xresources.nextspace" ]; then
	if ! [ -d $DEST_DIR/etc/X11 ]; then
		$MKDIR_CMD -v $DEST_DIR/etc/X11  || exit 1
	fi
	if [ ${OS_ID} = "freebsd" ]; then
		$CP_CMD "${CORE_OS_SOURCES}/etc/X11/Xresources.nextspace" $DEST_DIR/usr/local/etc/X11  || exit 1
	else
		$CP_CMD "${CORE_OS_SOURCES}/etc/X11/Xresources.nextspace" $DEST_DIR/etc/X11  || exit 1
	fi
fi
if [ -d "${CORE_OS_SOURCES}/etc/X11/xorg.conf.d" ]; then
	if ! [ -d $DEST_DIR/etc/X11/xorg.conf.d ]; then
		$MKDIR_CMD -v $DEST_DIR/etc/X11/xorg.conf.d  || exit 1
	fi
	$CP_CMD "${CORE_OS_SOURCES}"/etc/X11/xorg.conf.d/*.conf $DEST_DIR/etc/X11/xorg.conf.d/  || exit 1
fi

# PolKit & udev
if ! [ ${OS_ID} = "freebsd" ]; then
	print_H2 "PolKit and udev rules"
	if [ -d "${CORE_SOURCES}/etc/polkit-1/rules.d" ]; then
		if ! [ -d $DEST_DIR/etc/polkit-1/rules.d ]; then
			$MKDIR_CMD -v $DEST_DIR/etc/polkit-1/rules.d  || exit 1
		fi
	#	$CP_CMD "${CORE_SOURCES}"/etc/polkit-1/rules.d/*.rules $DEST_DIR/etc/polkit-1/rules.d/
	fi
	#if [ -d "${CORE_SOURCES}/etc/udev/rules.d" ]; then
	#	if ! [ -d $DEST_DIR/etc/udev/rules.d ]; then
	#		$MKDIR_CMD -v $DEST_DIR/etc/udev/rules.d
	#	fi
	#	$CP_CMD "${CORE_SOURCES}"/etc/udev/rules.d/*.rules $DEST_DIR/etc/udev/rules.d/
	#fi
fi

# User environment
print_H2 "User environment"
if [ -f "${CORE_OS_SOURCES}/etc/profile.d/nextspace.sh" ]; then
	if ! [ -d $DEST_DIR/etc/profile.d ]; then
		$MKDIR_CMD -v $DEST_DIR/etc/profile.d  || exit 1
	fi
	$CP_CMD -v "${CORE_OS_SOURCES}/etc/profile.d/nextspace.sh" $DEST_DIR/etc/profile.d/  || exit 1
fi

if [ -d "${CORE_OS_SOURCES}/etc/skel" ]; then
	$ECHO "/etc/skel"
	if ! [ -d $DEST_DIR/etc/skel ]; then
		$MKDIR_CMD -v $DEST_DIR/etc/skel
	fi
	[ -d "${CORE_OS_SOURCES}/etc/skel/Library" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/Library $DEST_DIR/etc/skel/ || exit 1
	[ -d "${CORE_OS_SOURCES}/etc/skel/.config" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/.config $DEST_DIR/etc/skel/ || exit 1
	[ -f "${CORE_OS_SOURCES}/etc/skel/.gtkrc-2.0" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/.gtkrc-2.0 $DEST_DIR/etc/skel/ || exit 1
	[ -f "${CORE_OS_SOURCES}/etc/skel/.zshrc.nextspace" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/.zshrc.nextspace $DEST_DIR/etc/skel/ || exit 1
	for nextspace_file in "${CORE_OS_SOURCES}"/etc/skel/.*.nextspace; do
		[ -f "$nextspace_file" ] && $CP_CMD "$nextspace_file" $DEST_DIR/etc/skel/ || exit 1
	done

	if [ "$DEST_DIR" = "" ] && [ -d /root ]; then
		[ -d "${CORE_OS_SOURCES}/etc/skel/.config" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/.config $DEST_DIR/root  || exit 1
		[ -d "${CORE_OS_SOURCES}/etc/skel/Library" ] && $CP_CMD "${CORE_OS_SOURCES}"/etc/skel/Library $DEST_DIR/root  || exit 1
	fi
fi

# Scripts
print_H2 "Tools in ${DEST_DIR}${NEXTSPACE_PREFIX}/bin/"
if [ -d "${CORE_OS_SOURCES}/bin" ]; then
	if ! [ -d "${DEST_DIR}${NEXTSPACE_PREFIX}/bin" ]; then
		$MKDIR_CMD -v ${DEST_DIR}${NEXTSPACE_PREFIX}/bin  || exit 1
	fi
	$CP_CMD -v "${CORE_OS_SOURCES}"/bin/* ${DEST_DIR}${NEXTSPACE_PREFIX}/bin/ || exit 1
fi

# Icons, Plymouth resources and fontconfig configuration
if [ -d "${CORE_OS_SOURCES}/share" ]; then
	if ! [ -d $DEST_DIR${NEXTSPACE_PREFIX}/../usr/share ]; then
		$MKDIR_CMD -v $DEST_DIR${NEXTSPACE_PREFIX}/../usr/share || exit 1
	fi
	print_H2 "Mouse cursors at $DEST_DIR${NEXTSPACE_PREFIX}/../share/icons"
	$CP_CMD -v "${CORE_OS_SOURCES}"/share/icons ${DEST_DIR}${NEXTSPACE_PREFIX}/../share/ || exit 1
	if ! [ ${OS_ID} = "freebsd" ]; then
		print_H2 "Plymouth theme at $DEST_DIR${NEXTSPACE_PREFIX}${NEXTSPACE_PREFIX}/../share/plymouth"
		$CP_CMD -v "${CORE_SOURCES}"/share/plymouth ${DEST_DIR}${NEXTSPACE_PREFIX}/../share/ || exit 1
		print_H2 "Set the NEXTSPACE theme as the default for Plymouth on live systems..."
		configure_plymouth_theme nextspace || exit 1
	fi
fi
