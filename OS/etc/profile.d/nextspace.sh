### NextSpace additions to /etc/profile

OS_TYPE=`uname`
if [ ${OS_TYPE} = "Linux" ];then
    export NS_PREFIX="/usr/NextSpace"
else
    export NS_PREFIX="/usr/local/NextSpace"
fi

#
# Paths
#
NS_PATH="$NS_PREFIX/bin:/Library/bin:/usr/NextSpace/sbin:/Library/sbin"
export PATH=$NS_PATH:$PATH
export MANPATH=":/Library/Documentation/man:${NS_PREFIX}/Documentation/man"
# Only user home lib dir here. Others in /etc/ld.so.conf.d/nextspace.conf
export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:$HOME/Library/Libraries"
export GNUSTEP_PATHLIST="$HOME:/:${NS_PREFIX}:/Network"
export INFOPATH="$HOME/Library/Documentation/info:/Library/Documentation/info:${NS_PREFIX}/Documentation/info"

#
# Localization
#
# Initialize time zone to system time zone, but only if not yet set.
if [ -x /Library/bin/defaults ] &&
   ! /Library/bin/defaults read NSGlobalDomain "Local Time Zone" >/dev/null 2>&1; then
    ns_timezone=
    if [ "$OS_TYPE" = "FreeBSD" ] && [ -r /var/db/zoneinfo ]; then
        ns_timezone=$(head -n 1 /var/db/zoneinfo)
    else
        ns_timezone=$(readlink /etc/localtime 2>/dev/null || :)
        case "$ns_timezone" in
            */zoneinfo/*) ns_timezone=${ns_timezone#*/zoneinfo/} ;;
            *) ns_timezone= ;;
        esac
    fi
    case "$ns_timezone" in
        ""|/*|*[!A-Za-z0-9/_+-]*) ;;
        *)
            if [ -f "/usr/share/zoneinfo/$ns_timezone" ]; then
                printf "Updating Local Time Zone preference...\n"
                /Library/bin/defaults write NSGlobalDomain "Local Time Zone" "\"$ns_timezone\""
            fi
            ;;
    esac
    unset ns_timezone
fi
export LC_CTYPE=$LANG
### NSString encoding should be determined from system locale
#export GNUSTEP_STRING_ENCODING="NSUTF8StringEncoding"

if [ -d /Developer/Makefiles ];then
    export GNUSTEP_MAKEFILES="/Developer/Makefiles"
fi

#
# Log file
#
export USER=`whoami`
if [ ! -n "$UID" ];then
    export UID=`id -u`
fi
GS_SECURE="/tmp/GNUstepSecure"$UID
export NS_LOGFILE="$GS_SECURE/console.log"
if [ ! -d $GS_SECURE ];then
    mkdir $GS_SECURE
    chmod 700 $GS_SECURE
fi
 
#
# ZSH: replace ~/.zshrc with NextSpace supplied version
#
if [ -n "$SHELL" -a "$SHELL" = "/bin/zsh" ]; then
    if [ -f ~/.zshrc.nextspace ]; then
        echo "Replacing .zshrc with .zshrc.nextspace"
        mv -f ~/.zshrc.nextspace ~/.zshrc
    fi
fi
