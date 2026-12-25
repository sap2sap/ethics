#!/bin/sh

_eth_rundir() {
    if [ -n "${ETHICS_TEST_RUNDIR:-}" ]; then
        printf '%s\n' "$ETHICS_TEST_RUNDIR"
        return 0
    fi
    if [ -d /tmp/opencode ] && [ -w /tmp/opencode ]; then
        printf '%s\n' /tmp/opencode
        return 0
    fi
    printf '%s\n' "${TMPDIR:-/tmp}"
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

eth_start() {
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"
    _eth_lf="$_eth_rd/ethics-$_eth_sock.log"
    _eth_bd=$(_eth_root)
    _eth_bin="$_eth_bd/build/ethics"

    if [ ! -x "$_eth_bin" ]; then
        printf 'eth_start: binary not found: %s\n' "$_eth_bin" >&2
        return 1
    fi

    if [ -f "$_eth_pf" ]; then
        _eth_old=$(cat "$_eth_pf" 2>/dev/null)
        if [ -n "$_eth_old" ] && kill -0 "$_eth_old" 2>/dev/null; then
            printf 'eth_start: ethics already running (pid %s)\n' "$_eth_old" >&2
            return 0
        fi
        rm -f "$_eth_pf"
    fi

    mkdir -p "$_eth_rd" || return 1

    (
        exec >"$_eth_lf" 2>&1
        cd "$_eth_bd" || exit 1
        exec env WLR_BACKENDS=headless ETHICS_HEADLESS_OUTPUTS=1 \
            ./build/ethics --socket "$_eth_sock"
    ) &
    _eth_pid=$!
    printf '%s\n' "$_eth_pid" >"$_eth_pf"
    printf 'eth_start: pid %s socket %s\n' "$_eth_pid" "$_eth_sock" >&2
    return 0
}

eth_stop() {
    _eth_sock=$(_eth_socket)
    _eth_rd=$(_eth_rundir)
    _eth_pf="$_eth_rd/ethics-$_eth_sock.pid"

    if [ ! -f "$_eth_pf" ]; then
        return 0
    fi

    _eth_pid=$(cat "$_eth_pf" 2>/dev/null)
    if [ -n "$_eth_pid" ]; then
        kill -TERM "$_eth_pid" 2>/dev/null || true
    fi
    rm -f "$_eth_pf"
    return 0
}

eth_client() {
    if [ "$#" -eq 0 ]; then
        printf 'usage: eth_client CMD [ARG...]\n' >&2
        return 2
    fi
    _eth_sock=$(_eth_socket)
    WAYLAND_DISPLAY=$_eth_sock
    export WAYLAND_DISPLAY
    "$@"
}
