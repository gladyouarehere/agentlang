# Private Xvfb display for display tests. Source it, then:
#
#   xvfb_start "$E2E_TMP" -screen 0 640x480x24 -nolisten tcp -noreset || e2e_fail "..."
#   DISPLAY=$xvfb_display          # ":N"; kill "$xvfb_pid" when done
#
# Never use `Xvfb -displayfd`: it turns off the X server's lock check and takes the first display
# whose abstract socket is free, which can be the desktop's own display (a lazy XWayland that
# listens only on /tmp/.X11-unix/X0). Xvfb unlinks an existing /tmp/.X11-unix/XN before it binds
# and again when it exits, so it would remove the desktop's socket.
#
# Instead this picks a random high display number that has no lock file, no socket file and no
# bound socket (filesystem or abstract) in /proc/net/unix, and starts Xvfb on it explicitly. With an
# explicit display Xvfb takes /tmp/.XN-lock atomically before it creates any socket and refuses a
# display whose lock names a live process, so concurrent tests cannot share or steal a display. A
# lost race exits Xvfb, and another number is tried. Plain POSIX sh: no other helper is required.

# xvfb_display_in_use N: whether display N may belong to another X server.
xvfb_display_in_use() {
    [ -e "/tmp/.X$1-lock" ] || [ -L "/tmp/.X$1-lock" ] && return 0
    [ -e "/tmp/.X11-unix/X$1" ] || [ -L "/tmp/.X11-unix/X$1" ] && return 0
    awk -v f="/tmp/.X11-unix/X$1" -v a="@/tmp/.X11-unix/X$1" \
        'NR > 1 && ($8 == f || $8 == a) { found = 1 } END { exit !found }' /proc/net/unix
}

# xvfb_ready N PID: whether Xvfb PID holds the lock of display N and listens on its socket.
xvfb_ready() {
    xvfb_lock=$(tr -d ' \n' 2>/dev/null <"/tmp/.X$1-lock") || return 1
    case $xvfb_lock in ''|*[!0-9]*) return 1;; esac
    [ "$xvfb_lock" -eq "$2" ] || return 1
    awk -v f="/tmp/.X11-unix/X$1" 'NR > 1 && $8 == f && $4 == "00010000" { found = 1 } END { exit !found }' \
        /proc/net/unix
}

# xvfb_start DIR [XVFB_OPTION...]: starts Xvfb on a private display with its output in
# DIR/xvfb.log; sets xvfb_pid and xvfb_display. Returns nonzero, with the reason in DIR/xvfb.log,
# if no display could be started.
xvfb_start() {
    xvfb_dir=$1
    shift
    xvfb_pid= xvfb_display=
    xvfb_attempt=0
    : >"$xvfb_dir/xvfb.log"
    while [ "$xvfb_attempt" -lt 20 ]; do
        xvfb_attempt=$((xvfb_attempt + 1))
        # Displays 1000-30999: far above the numbers desktops, XWayland and ssh forwarding use.
        xvfb_number=$(od -An -N2 -tu2 /dev/urandom | tr -d ' \n')
        xvfb_number=$((1000 + xvfb_number % 30000))
        xvfb_display_in_use "$xvfb_number" && continue
        Xvfb ":$xvfb_number" "$@" >"$xvfb_dir/xvfb.attempt.log" 2>&1 &
        xvfb_pid=$!
        xvfb_wait=0
        while [ "$xvfb_wait" -lt 200 ] && kill -0 "$xvfb_pid" 2>/dev/null; do
            if xvfb_ready "$xvfb_number" "$xvfb_pid"; then
                cat "$xvfb_dir/xvfb.attempt.log" >>"$xvfb_dir/xvfb.log"
                rm -f "$xvfb_dir/xvfb.attempt.log"
                xvfb_display=:$xvfb_number
                return 0
            fi
            xvfb_wait=$((xvfb_wait + 1))
            sleep .05
        done
        kill "$xvfb_pid" 2>/dev/null || :
        wait "$xvfb_pid" 2>/dev/null || :
        {
            echo "xvfb: display :$xvfb_number not started (attempt $xvfb_attempt)"
            cat "$xvfb_dir/xvfb.attempt.log"
        } >>"$xvfb_dir/xvfb.log"
        xvfb_pid=
    done
    rm -f "$xvfb_dir/xvfb.attempt.log"
    echo 'xvfb: no private display could be started' >>"$xvfb_dir/xvfb.log"
    return 1
}
