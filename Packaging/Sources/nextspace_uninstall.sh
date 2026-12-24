#!/bin/sh

ECHO="printf %b\n"
ECHO_N="printf %b"
RM_CMD="rm -rf"
OS_TYPE=`uname -s`

clear
${ECHO_N} "\033[1m"
${ECHO}   "==============================================================================="
${ECHO}   "This script will REMOVE NextSpace"
${ECHO}   "==============================================================================="
${ECHO_N} "\033[33m"
${ECHO_N} "Do you want to continue? [y/N]: "
${ECHO_N} "\033[0m"
read YN
if [ "$YN" != "y" ]; then
    ${ECHO} "Great! I hope you enjoyed using NextSpace."
    exit
fi

if [ ${OS_TYPE} = "FreeBSD" ]; then
    SUDO_CMD=doas
    ${SUDO_CMD} service loginwindow disable
    ${SUDO_CMD} service loginwindow stop
    ${SUDO_CMD} service gdomap disable
    ${SUDO_CMD} service gdomap stop

    ${SUDO_CMD} ${RM_CMD} /usr/local/etc/rc.d/loginwindow
    ${SUDO_CMD} ${RM_CMD} /usr/local/etc/rc.d/gdomap

    ${SUDO_CMD} ${RM_CMD} /usr/local/share/icons/NextSpace
    ${SUDO_CMD} ${RM_CMD} /usr/lolcal/etc/X11/Xresources.nextspace
#    sudo rm -rf /etc/ld.so.conf.d/nextspace.conf
    ${SUDO_CMD} ${RM_CMD} /etc/skel/Library/.zsh.nextspace
    ${SUDO_CMD} ${RM_CMD} /etc/skel/Library/.gtkrc-2.0
    ${SUDO_CMD} ${RM_CMD} /etc/skel/.config/gtk-3.0
    ${SUDO_CMD} ${RM_CMD} /etc/skel/.config/pulse
    ${SUDO_CMD} ${RM_CMD} /etc/profile.d/nextspace.sh

    ${SUDO_CMD} ${RM_CMD} /usr/local/NextSpace
else
    SUDO_CMD=sudo
    ${SUDO_CMD} systemctl stop loginwindow gpbs gdnc-local gdnc gdomap 
    ${SUDO_CMD} systemctl disable loginwindow gdomap gdnc gpbs gdnc-local

    ${SUDO_CMD} ${RM_CMD} /etc/X11/Xresources.nextspace
    ${SUDO_CMD} ${RM_CMD} /etc/polkit-1/rules.d/10-udisks2.rules
    ${SUDO_CMD} ${RM_CMD} /etc/ld.so.conf.d/nextspace.conf
    ${SUDO_CMD} ${RM_CMD} /etc/skel/Library/.zsh.nextspace
    ${SUDO_CMD} ${RM_CMD} /etc/skel/Library/.gtkrc-2.0
    ${SUDO_CMD} ${RM_CMD} /etc/skel/.config/gtk-3.0
    ${SUDO_CMD} ${RM_CMD} /etc/skel/.config/pulse
    ${SUDO_CMD} ${RM_CMD} /etc/udev/rules.d/99-udisks2.rules
    ${SUDO_CMD} ${RM_CMD} /etc/profile.d/nextspace.sh

    ${SUDO_CMD} ${RM_CMD} /usr/share/icons/NextSpace
    ${SUDO_CMD} ${RM_CMD} /usr/share/plymouth/themes/nextspace
    ${SUDO_CMD} ${RM_CMD} /usr/share/plymouth/themes/plymouth-preview
    ${SUDO_CMD} ${RM_CMD} /usr/NextSpace
fi

${SUDO_CMD} ${RM_CMD} /Applications
${SUDO_CMD} ${RM_CMD} /Developer
${SUDO_CMD} ${RM_CMD} /Library
${SUDO_CMD} ${RM_CMD} /.hidden
