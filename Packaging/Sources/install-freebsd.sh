#!/bin/sh
set -e

case "$(uname -s):$(uname -r)" in
    FreeBSD:15.*) ;;
    *) printf '%s\n' 'This source installer requires FreeBSD 15.' >&2; exit 1 ;;
esac

cd "$(dirname "$0")"
. ../privilege.sh
. ./freebsd-15.deps.sh
ns_select_freebsd_privilege
ns_as_root pkg install -y ca_root_nss \
    ${BUILD_TOOLS} ${CORE_SYSTEM_DEPS} ${WRASTER_DEPS} \
    ${GNUSTEP_BASE_DEPS} ${GNUSTEP_GUI_DEPS} ${BACK_ART_DEPS} \
    ${FRAMEWORKS_DEPS} ${APPLICATIONS_DEPS}

for stage in \
    0_build_libdispatch.sh 1_build_libcorefoundation.sh 2_build_libobjc2.sh \
    3_build_core.sh 3_build_tools-make.sh 4_build_libwraster.sh \
    5_build_libs-base.sh 6_build_libs-gui.sh 7_build_libs-back.sh \
    8_build_Frameworks.sh 9_build_Applications.sh
do
    printf '=== Building %s ===\n' "$stage"
    sh -e "./$stage" || {
        status=$?
        printf '%s failed (exit %s).\n' "$stage" "$status" >&2
        exit "$status"
    }
done
printf '%s\n' 'NextSpace source installation complete.'
