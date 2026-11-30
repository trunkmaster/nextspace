#!/bin/sh
# Launch the existing preview after its guest storage preflight.
set -eu
vm_lima=${1:?Pass the bundled limactl path}

preview_password_status() {
  "$vm_lima" shell --workdir / nextspace-gui /bin/sh -c '
    [ -x /workspace/.build/native-ui/runtime-update/Login.app/Login ] && [ -r /etc/pam.d/swaylock ] &&
      [ -x /workspace/OS/Linux/usr/NextSpace/bin/nextspace-wayland-locker ] || exit 0
    user=$(id -nu 501) || exit 1
    status=$(sudo -n /usr/bin/passwd -S "$user") || exit 1
    printf "%s\n" "$status" | awk "{print \$1, \$2}"
  '
}

password_status=$(preview_password_status) || password_status=''
if [ -n "$password_status" ] && [ "${password_status#* }" != P ] && [ -t 0 ] && [ -t 1 ]; then
  printf 'Set a password for Lock Screen in the NEXTSPACE preview VM? [y/N] '
  read -r reply || reply=''
  case "$reply" in
    y|Y|yes|YES)
      preview_user=${password_status%% *}
      if "$vm_lima" --tty=true shell --workdir / nextspace-gui sudo -n /usr/bin/passwd "$preview_user"; then
        password_status=$(preview_password_status) || password_status=''
      fi
      ;;
  esac
fi

preview_locker=''
if [ "${password_status#* }" = P ]; then
  preview_locker=/workspace/OS/Linux/usr/NextSpace/bin/nextspace-wayland-locker
fi

exec "$vm_lima" shell --workdir / nextspace-gui \
  sudo -n /usr/bin/setpriv --reuid=501 --regid=44 --init-groups --reset-env -- \
  env NEXTSPACE_PREVIEW_LOCKER="$preview_locker" python3 /workspace/.build/native-ui/macbook-preview.py
