#!/bin/sh

. ../environment.sh

#----------------------------------------
# Install system configuration files
#----------------------------------------
CORE_SOURCES=${PROJECT_DIR}/OS/Linux

# /.hidden
if [ "${OS_ID}" = "freebsd" ]; then
    $CP_CMD "${CORE_SOURCES}/dot_hidden" "$DEST_DIR/.hidden" || exit 1
else
    $CP_CMD ${CORE_SOURCES}/dot_hidden /.hidden || exit 1
fi

# Preferences
#$MKDIR_CMD $DEST_DIR/Library/Preferences
#$CP_CMD ${CORE_SOURCES}/Library/Preferences/* $DEST_DIR/Library/Preferences/

# Linker cache
if [ ${OS_ID} = "freebsd" ]; then
	linker_paths=$(sed "s|/usr/NextSpace|${NEXTSPACE_PREFIX}|g" \
	    "${CORE_SOURCES}/etc/ld.so.conf.d/nextspace.conf") || exit 1
	$MKDIR_CMD "$DEST_DIR/etc" || exit 1
	if [ -n "$DEST_DIR" ]; then
	    printf '%s\n' "$linker_paths" > "$DEST_DIR/etc/ld-elf.so.conf" || exit 1
	else
	    ns_as_root /bin/sh -c '
	        config=$1
	        while IFS= read -r directory; do
	            if [ ! -f "$config" ] || ! grep -Fqx -- "$directory" "$config"; then
	                printf "\n%s\n" "$directory" >> "$config" || exit 1
	            fi
	        done <<EOF
$2
EOF
	    ' sh /etc/ld-elf.so.conf "$linker_paths" || exit 1
	fi
else
	if ! [ -d $DEST_DIR/etc/ld.so.conf.d ];then
		$MKDIR_CMD -v $DEST_DIR/etc/ld.so.conf.d || exit 1
	fi
	$CP_CMD -v ${CORE_SOURCES}/etc/ld.so.conf.d/nextspace.conf $DEST_DIR/etc/ld.so.conf.d/ || exit 1

	# X11
	$CP_CMD ${CORE_SOURCES}/etc/X11/Xresources.nextspace $DEST_DIR/etc/X11 || exit 1

fi
if [ "${OS_ID}" != "freebsd" ] || [ -z "$DEST_DIR" ]; then
    ns_refresh_linker_cache || exit 1
fi


# User environment
if ! [ -d $DEST_DIR/etc/profile.d ];then
	$MKDIR_CMD -v $DEST_DIR/etc/profile.d || exit 1
fi
if [ ${OS_ID} = "freebsd" ]; then
	# The profile script hardcodes /usr/NextSpace; rewrite it to the FreeBSD
	# prefix for the copy actually installed. The source file is left
	# untouched for other platforms.
	(
	    profile=$(mktemp) || exit 1
	    trap 'rm -f "$profile"' EXIT
	    sed "s|/usr/NextSpace|${NEXTSPACE_PREFIX}|g" \
	        "${CORE_SOURCES}/etc/profile.d/nextspace.sh" > "$profile" || exit 1
	    chmod 644 "$profile" || exit 1
	    $CP_CMD "$profile" "$DEST_DIR/etc/profile.d/nextspace.sh" || exit 1
	) || exit 1
else
	$CP_CMD ${CORE_SOURCES}/etc/profile.d/nextspace.sh $DEST_DIR/etc/profile.d/ || exit 1
fi

if ! [ -d $DEST_DIR/etc/skel ];then
	$MKDIR_CMD -v $DEST_DIR/etc/skel || exit 1
fi
$CP_CMD ${CORE_SOURCES}/etc/skel/Library $DEST_DIR/etc/skel/ || exit 1
$CP_CMD ${CORE_SOURCES}/etc/skel/.config $DEST_DIR/etc/skel/ || exit 1
$CP_CMD ${CORE_SOURCES}/etc/skel/.gtkrc-2.0 $DEST_DIR/etc/skel/ || exit 1
$CP_CMD ${CORE_SOURCES}/etc/skel/.*.nextspace $DEST_DIR/etc/skel/ || exit 1

# /root
if [ "${OS_ID}" = "freebsd" ]; then
    $MKDIR_CMD "$DEST_DIR/root" || exit 1
    $CP_CMD "${CORE_SOURCES}/etc/skel/.config" "$DEST_DIR/root/" || exit 1
    $CP_CMD "${CORE_SOURCES}/etc/skel/Library" "$DEST_DIR/root/" || exit 1
else
    $CP_CMD ${CORE_SOURCES}/etc/skel/.config /root || exit 1
    $CP_CMD ${CORE_SOURCES}/etc/skel/Library /root || exit 1
fi

# Scripts
if ! [ -d $DEST_DIR${NEXTSPACE_PREFIX}/bin ];then
	$MKDIR_CMD -v $DEST_DIR${NEXTSPACE_PREFIX}/bin || exit 1
fi
$CP_CMD ${CORE_SOURCES}/usr/NextSpace/bin/* $DEST_DIR${NEXTSPACE_PREFIX}/bin/ || exit 1

# Icons, Plymouth resources and fontconfig configuration
if ! [ -d $DEST_DIR/usr/share ];then
	$MKDIR_CMD -v $DEST_DIR/usr/share || exit 1
fi
# Copy directory contents into an explicit directory destination. FreeBSD
# hosts may already symlink /usr/share/icons to /usr/local/share/icons;
# copying the directory itself with cp -R fails on that existing symlink.
for resource_dir in "${CORE_SOURCES}"/usr/share/*; do
    resource_name=$(basename "$resource_dir")
    $MKDIR_CMD "$DEST_DIR/usr/share/$resource_name" || exit 1
    $CP_CMD "$resource_dir/." "$DEST_DIR/usr/share/$resource_name/" || exit 1
done
