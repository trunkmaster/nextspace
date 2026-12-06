# Shared by the FreeBSD source stages and their build helpers.
ns_select_freebsd_privilege()
{
    ns_privilege=
    [ "$(id -u)" -ne 0 ] || return 0
    case "${NEXTSPACE_PRIVILEGE:-}" in
        doas|sudo)
            ns_privilege=$(command -v "$NEXTSPACE_PRIVILEGE") || {
                printf '%s is not available in PATH.\n' "$NEXTSPACE_PRIVILEGE" >&2
                return 1
            }
            ;;
        '')
            ns_privilege=$(command -v doas || command -v sudo) || {
                printf '%s\n' 'Install and configure doas or sudo, or run as root.' >&2
                return 1
            }
            ;;
        *)
            printf '%s\n' 'Set NEXTSPACE_PRIVILEGE to doas or sudo.' >&2
            return 1
            ;;
    esac
}

ns_as_root()
{
    if [ -n "$ns_privilege" ]; then
        "$ns_privilege" "$@"
    else
        "$@"
    fi
}
