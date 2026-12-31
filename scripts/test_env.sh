#!/bin/sh

_eth_rundir() {
    if [ -n "${ETHICS_TEST_RUNDIR:-}" ]; then
        printf '%s\n' "$ETHICS_TEST_RUNDIR"
        return 0
    fi
    if [ -d /tmp/opencode ] && [ -w /tmp/opencode ]; then
        printf '%s\n' "/tmp/opencode/ethics-test-$$"
        return 0
    fi
    printf '%s\n' "${TMPDIR:-/tmp}/ethics-test-$$"
}

_eth_socket() {
    printf '%s\n' "${ETHICS_TEST_SOCKET:-ethics-test}"
}

_eth_root() {
    _eth_scan=$PWD
    while [ -n "$_eth_scan" ] && [ "$_eth_scan" != "/" ]; do
        if [ -f "$_eth_scan/scripts/test_env.sh" ] && [ -d "$_eth_scan/src" ]; then
            printf '%s\n' "$_eth_scan"
            return 0
        fi
        _eth_scan=$(dirname "$_eth_scan")
    done
    printf '%s\n' "$PWD"
}

_eth_alive() {
    _eth_check_pid=$1
    kill -0 "$_eth_check_pid" 2>/dev/null || return 1
    if [ -r "/proc/$_eth_check_pid/stat" ]; then
        _eth_check_state=$(sed 's/^.*) //' "/proc/$_eth_check_pid/stat" 2>/dev/null)
        _eth_check_state=${_eth_check_state%% *}
        if [ "$_eth_check_state" = "Z" ]; then
            return 1
        fi
    fi
    return 0
}

_eth_kill_pid() {
    _eth_kpid=$1
    [ -n "$_eth_kpid" ] || return 0
    if _eth_alive "$_eth_kpid"; then
        kill -TERM "$_eth_kpid" 2>/dev/null || true
        _eth_wait=0
        while _eth_alive "$_eth_kpid" && [ "$_eth_wait" -lt 100 ]; do
            sleep 0.05
            _eth_wait=$((_eth_wait + 1))
        done
        if _eth_alive "$_eth_kpid"; then
            kill -KILL "$_eth_kpid" 2>/dev/null || true
            printf 'eth_stop: pid %s did not exit on SIGTERM\n' "$_eth_kpid" >&2
            _eth_wait=0
            while _eth_alive "$_eth_kpid" && [ "$_eth_wait" -lt 40 ]; do
                sleep 0.05
                _eth_wait=$((_eth_wait + 1))
            done
        fi
    fi
    wait "$_eth_kpid" 2>/dev/null || true
    return 0
}

_eth_purge_leftovers() {
    if pgrep -x ethics >/dev/null 2>&1; then
        pkill -x ethics 2>/dev/null || true
        _eth_wait=0
        while pgrep -x ethics >/dev/null 2>&1 && [ "$_eth_wait" -lt 40 ]; do
            sleep 0.05
            _eth_wait=$((_eth_wait + 1))
        done
        if pgrep -x ethics >/dev/null 2>&1; then
            pkill -KILL -x ethics 2>/dev/null || true
            sleep 0.1
        fi
    fi
    _eth_left=$(pgrep -a ethics 2>/dev/null || true)
    if [ -n "$_eth_left" ]; then
        printf 'eth_cleanup: leftover ethics processes:\n%s\n' "$_eth_left" >&2
        return 1
    fi
    return 0
}

_eth_save_host_env() {
    if [ "${_ETH_TEST_ENV_ACTIVE:-0}" != 1 ]; then
        _ETH_HOST_XDG=${XDG_RUNTIME_DIR:-}
        _ETH_HOST_WL=${WAYLAND_DISPLAY:-}
    fi
}

_eth_use_test_env() {
    XDG_RUNTIME_DIR=$1
    WAYLAND_DISPLAY=$2
    export XDG_RUNTIME_DIR WAYLAND_DISPLAY
    _ETH_TEST_ENV_ACTIVE=1
}

_eth_restore_host_env() {
    if [ -n "${_ETH_HOST_XDG:-}" ]; then
        XDG_RUNTIME_DIR=$_ETH_HOST_XDG
        export XDG_RUNTIME_DIR
    else
        unset XDG_RUNTIME_DIR
    fi
    if [ -n "${_ETH_HOST_WL:-}" ]; then
        WAYLAND_DISPLAY=$_ETH_HOST_WL
        export WAYLAND_DISPLAY
    else
        unset WAYLAND_DISPLAY
    fi
    _ETH_TEST_ENV_ACTIVE=0
}

eth_start() {
    _eth_save_host_env
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"
    _eth_lf="$_eth_rd/ethics-$_eth_sock.log"
    _eth_sf="$_eth_rd/$_eth_sock"
    _eth_bd=$(_eth_root)
    _eth_bin="$_eth_bd/build/ethics"

    if [ ! -x "$_eth_bin" ]; then
        printf 'eth_start: binary not found: %s\n' "$_eth_bin" >&2
        _eth_purge_leftovers || true
        return 1
    fi

    _eth_backends=${WLR_BACKENDS:-headless}
    _eth_nested=0
    case "$_eth_backends" in
        *wayland*) _eth_nested=1 ;;
    esac
    case "${1:-}" in
        nested)
            _eth_nested=1
            _eth_backends=wayland
            ;;
        headless)
            _eth_nested=0
            _eth_backends=headless
            ;;
        "")
            ;;
        *)
            printf 'eth_start: unknown mode: %s\n' "$1" >&2
            return 2
            ;;
    esac

    _eth_host_xdg=${_ETH_HOST_XDG:-}
    _eth_host_wl=${_ETH_HOST_WL:-}
    _eth_host_wl_path=$_eth_host_wl
    if [ "$_eth_nested" = 1 ]; then
        if [ -n "$_eth_host_wl" ]; then
            case "$_eth_host_wl_path" in
                /*) ;;
                *)
                    if [ -z "$_eth_host_xdg" ]; then
                        printf 'eth_start: nested mode requires host XDG_RUNTIME_DIR or absolute WAYLAND_DISPLAY\n' >&2
                        _eth_purge_leftovers || true
                        return 1
                    fi
                    _eth_host_wl_path="$_eth_host_xdg/$_eth_host_wl"
                    ;;
            esac
        else
            printf 'eth_start: nested mode requires host WAYLAND_DISPLAY\n' >&2
            _eth_purge_leftovers || true
            return 1
        fi
    fi

    if [ -f "$_eth_pf" ]; then
        _eth_old=$(cat "$_eth_pf" 2>/dev/null)
        if [ -n "$_eth_old" ] && _eth_alive "$_eth_old"; then
            _eth_use_test_env "$_eth_rd" "$_eth_sock"
            printf 'eth_start: ethics already running (pid %s)\n' "$_eth_old" >&2
            return 0
        fi
        rm -f "$_eth_pf"
    fi

    mkdir -p "$_eth_rd" || return 1
    chmod 700 "$_eth_rd" 2>/dev/null || true
    rm -f "$_eth_sf"

    _eth_outputs=${ETHICS_HEADLESS_OUTPUTS:-1}
    _eth_size=${ETHICS_HEADLESS_SIZE:-1024x768}

    if [ "$_eth_nested" = 1 ]; then
        if ! command -v hyprctl >/dev/null 2>&1 || [ -z "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]; then
            printf 'eth_start: nested mode requires Hyprland to place the window on workspace 5 silently\n' >&2
            _eth_purge_leftovers || true
            return 1
        fi
        _eth_ws=${ETHICS_NESTED_WORKSPACE:-5}
        _eth_launch="$_eth_rd/ethics-$_eth_sock.launch.sh"
        {
            printf '#!/bin/sh\n'
            printf 'printf "%%s\\n" "$$" > %s\n' "'$_eth_pf'"
            printf 'cd %s || exit 1\n' "'$_eth_bd'"
            printf 'exec >%s 2>&1\n' "'$_eth_lf'"
            printf 'exec env XDG_RUNTIME_DIR=%s WAYLAND_DISPLAY=%s WLR_BACKENDS=%s ./build/ethics --socket %s\n' \
                "'$_eth_rd'" "'$_eth_host_wl_path'" "'$_eth_backends'" "'$_eth_sock'"
        } >"$_eth_launch"
        chmod 700 "$_eth_launch" 2>/dev/null || true
        rm -f "$_eth_pf"
        if ! hyprctl dispatch "hl.dsp.exec_cmd(\"sh $_eth_launch\", {workspace=\"$_eth_ws silent\", no_focus=true})" >/dev/null 2>&1; then
            if ! hyprctl dispatch exec "[workspace $_eth_ws silent] sh $_eth_launch" >/dev/null 2>&1; then
                printf 'eth_start: failed to launch nested window on workspace %s\n' "$_eth_ws" >&2
                rm -f "$_eth_launch"
                _eth_purge_leftovers || true
                return 1
            fi
        fi
        _eth_pid=""
        _eth_wait=0
        while [ "$_eth_wait" -lt 100 ]; do
            if [ -f "$_eth_pf" ]; then
                _eth_pid=$(cat "$_eth_pf" 2>/dev/null)
                break
            fi
            sleep 0.05
            _eth_wait=$((_eth_wait + 1))
        done
        if [ -z "$_eth_pid" ]; then
            printf 'eth_start: nested launcher did not report a pid\n' >&2
            rm -f "$_eth_launch"
            _eth_purge_leftovers || true
            return 1
        fi
    else
        (
            exec >"$_eth_lf" 2>&1
            cd "$_eth_bd" || exit 1
            unset WAYLAND_DISPLAY
            exec env XDG_RUNTIME_DIR="$_eth_rd" \
                WLR_BACKENDS="$_eth_backends" \
                ETHICS_HEADLESS_OUTPUTS="$_eth_outputs" \
                ETHICS_HEADLESS_SIZE="$_eth_size" \
                ./build/ethics --socket "$_eth_sock"
        ) &
        _eth_pid=$!
        printf '%s\n' "$_eth_pid" >"$_eth_pf"
    fi

    _eth_wait=0
    while [ "$_eth_wait" -lt 100 ]; do
        if [ -S "$_eth_sf" ]; then
            _eth_use_test_env "$_eth_rd" "$_eth_sock"
            printf 'eth_start: pid %s socket %s\n' "$_eth_pid" "$_eth_sf" >&2
            return 0
        fi
        if ! _eth_alive "$_eth_pid"; then
            break
        fi
        sleep 0.05
        _eth_wait=$((_eth_wait + 1))
    done

    _eth_kill_pid "$_eth_pid"
    rm -f "$_eth_pf"
    [ "$_eth_nested" = 1 ] && rm -f "$_eth_rd/ethics-$_eth_sock.launch.sh"
    printf 'eth_start: socket did not appear: %s\n' "$_eth_sf" >&2
    if [ -f "$_eth_lf" ]; then
        tail -n 20 "$_eth_lf" >&2 || true
    fi
    _eth_purge_leftovers || true
    return 1
}

eth_stop() {
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"
    _eth_sf="$_eth_rd/$_eth_sock"

    if [ -f "$_eth_pf" ]; then
        _eth_pid=$(cat "$_eth_pf" 2>/dev/null)
        _eth_kill_pid "$_eth_pid"
        rm -f "$_eth_pf"
    fi
    rm -f "$_eth_sf"
    rm -f "$_eth_rd/ethics-$_eth_sock.launch.sh"
    _eth_restore_host_env
    return 0
}

eth_cleanup() {
    eth_stop
    _eth_purge_leftovers
}

eth_client() {
    if [ "$#" -eq 0 ]; then
        printf 'usage: eth_client CMD [ARG...]\n' >&2
        return 2
    fi
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    WAYLAND_DISPLAY=$_eth_sock
    XDG_RUNTIME_DIR=$_eth_rd
    export WAYLAND_DISPLAY XDG_RUNTIME_DIR
    "$@"
}
