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

eth_start() {
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"
    _eth_lf="$_eth_rd/ethics-$_eth_sock.log"
    _eth_sf="$_eth_rd/$_eth_sock"
    _eth_bd=$(_eth_root)
    _eth_bin="$_eth_bd/build/ethics"

    if [ ! -x "$_eth_bin" ]; then
        printf 'eth_start: binary not found: %s\n' "$_eth_bin" >&2
        return 1
    fi

    if [ -f "$_eth_pf" ]; then
        _eth_old=$(cat "$_eth_pf" 2>/dev/null)
        if [ -n "$_eth_old" ] && _eth_alive "$_eth_old"; then
            printf 'eth_start: ethics already running (pid %s)\n' "$_eth_old" >&2
            return 0
        fi
        rm -f "$_eth_pf"
    fi

    mkdir -p "$_eth_rd" || return 1
    chmod 700 "$_eth_rd" 2>/dev/null || true
    rm -f "$_eth_sf"

    (
        exec >"$_eth_lf" 2>&1
        cd "$_eth_bd" || exit 1
        exec env XDG_RUNTIME_DIR="$_eth_rd" WLR_BACKENDS=headless ETHICS_HEADLESS_OUTPUTS=1 \
            ./build/ethics --socket "$_eth_sock"
    ) &
    _eth_pid=$!
    printf '%s\n' "$_eth_pid" >"$_eth_pf"

    _eth_wait=0
    while [ "$_eth_wait" -lt 100 ]; do
        if [ -S "$_eth_sf" ]; then
            XDG_RUNTIME_DIR=$_eth_rd
            WAYLAND_DISPLAY=$_eth_sock
            export XDG_RUNTIME_DIR WAYLAND_DISPLAY
            printf 'eth_start: pid %s socket %s\n' "$_eth_pid" "$_eth_sf" >&2
            return 0
        fi
        if ! _eth_alive "$_eth_pid"; then
            break
        fi
        sleep 0.05
        _eth_wait=$((_eth_wait + 1))
    done

    if _eth_alive "$_eth_pid"; then
        kill -TERM "$_eth_pid" 2>/dev/null || true
    fi
    wait "$_eth_pid" 2>/dev/null || true
    rm -f "$_eth_pf"
    printf 'eth_start: socket did not appear: %s\n' "$_eth_sf" >&2
    if [ -f "$_eth_lf" ]; then
        tail -n 20 "$_eth_lf" >&2 || true
    fi
    return 1
}

eth_stop() {
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"

    if [ ! -f "$_eth_pf" ]; then
        return 0
    fi

    _eth_pid=$(cat "$_eth_pf" 2>/dev/null)
    if [ -n "$_eth_pid" ] && _eth_alive "$_eth_pid"; then
        kill -TERM "$_eth_pid" 2>/dev/null || true
        _eth_wait=0
        while _eth_alive "$_eth_pid" && [ "$_eth_wait" -lt 100 ]; do
            sleep 0.05
            _eth_wait=$((_eth_wait + 1))
        done
        if _eth_alive "$_eth_pid"; then
            kill -KILL "$_eth_pid" 2>/dev/null || true
            printf 'eth_stop: pid %s did not exit on SIGTERM\n' "$_eth_pid" >&2
        fi
    fi
    wait "$_eth_pid" 2>/dev/null || true
    rm -f "$_eth_pf"
    return 0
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
