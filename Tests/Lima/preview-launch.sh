#!/bin/sh
# Retry the existing VM once when the guest storage preflight asks for space.
set -eu
vm_lima=${1:?Pass the bundled limactl path}
vm_instance=${2:?Pass the existing preview instance}
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

launch_desktop() {
  "$vm_lima" shell --workdir / nextspace-gui \
    sudo -n /usr/bin/setpriv --reuid=501 --regid=44 --init-groups --reset-env -- \
    python3 /workspace/.build/native-ui/macbook-preview.py
}

if launch_desktop; then
  exit 0
else
  status=$?
fi
# The guest reserves EX_TEMPFAIL for failed space preflight, before GUI startup.
[ "$status" -eq 75 ] || exit "$status"
/bin/sh "$script_dir/preview-capacity.sh" "$vm_lima" "$vm_instance" recovery
"$vm_lima" --tty=false start nextspace-gui
launch_desktop
