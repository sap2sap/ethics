#!/bin/sh
set -u

_script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
_root=$(CDPATH= cd -- "$_script_dir/../.." && pwd)
cd "$_root" || exit 1

. "$_root/scripts/test_env.sh"

_probe="$_root/build/tests/probe_outputs"
_rundir="${TMPDIR:-/tmp}/ethics-stage5-$$"
_fail=0
_nested_log=""
_host_display="${WAYLAND_DISPLAY:-}"
_host_xdg="${XDG_RUNTIME_DIR:-}"

if [ ! -x "$_probe" ]; then
    printf 'test_stage5: missing probe binary: %s\n' "$_probe" >&2
    exit 1
fi

mkdir -p "$_rundir" || exit 1
chmod 700 "$_rundir" 2>/dev/null || true

_fail_msg() {
    printf 'test_stage5: FAIL: %s\n' "$1" >&2
    _fail=1
}

_check_no_ethics() {
    if pgrep -a ethics >/dev/null 2>&1; then
        printf 'test_stage5: FAIL: leftover ethics process after stop:\n' >&2
        pgrep -a ethics >&2 || true
        _fail=1
        return 1
    fi
    return 0
}

_check_log_clean() {
    _log_path=$1
    if [ ! -f "$_log_path" ]; then
        return 0
    fi
    if grep -E 'AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer|runtime error:' \
        "$_log_path" >/dev/null 2>&1; then
        printf 'test_stage5: FAIL: sanitizer report in %s:\n' "$_log_path" >&2
        sed -n '1,120p' "$_log_path" >&2
        _fail=1
        return 1
    fi
    return 0
}

_cleanup() {
    eth_stop >/dev/null 2>&1 || true
    pkill -x ethics 2>/dev/null || true
    _wait=0
    while pgrep -x ethics >/dev/null 2>&1 && [ "$_wait" -lt 40 ]; do
        sleep 0.05
        _wait=$((_wait + 1))
    done
    if pgrep -x ethics >/dev/null 2>&1; then
        pkill -KILL -x ethics 2>/dev/null || true
        sleep 0.05
    fi
    if pgrep -a ethics >/dev/null 2>&1; then
        printf 'test_stage5: cleanup left ethics processes:\n' >&2
        pgrep -a ethics >&2 || true
    fi
    if [ -n "$_nested_log" ]; then
        rm -f "$_nested_log" 2>/dev/null || true
    fi
    rm -rf "$_rundir" 2>/dev/null || true
}
trap _cleanup EXIT INT TERM

export ETHICS_TEST_RUNDIR="$_rundir"
export ETHICS_TEST_SOCKET="ethics-stage5"

# 1. Default headless startup: one 1024x768 output with xdg_output.
unset ETHICS_HEADLESS_OUTPUTS ETHICS_HEADLESS_SIZE WLR_BACKENDS
if eth_start; then
    if ! "$_probe" --expect-outputs 1 --expect-size 1024x768; then
        _fail_msg "default headless probe failed"
    fi
    if ! eth_stop; then
        _fail_msg "eth_stop failed for default headless run"
    fi
    _check_log_clean "$_rundir/ethics-$ETHICS_TEST_SOCKET.log"
    _check_no_ethics
else
    _fail_msg "eth_start failed for default headless run"
fi

# 2. Multi-output headless startup with custom size.
ETHICS_HEADLESS_OUTPUTS=2 ETHICS_HEADLESS_SIZE=800x600 WLR_BACKENDS=headless \
    eth_start
if [ "$?" -eq 0 ]; then
    if ! "$_probe" --expect-outputs 2 --expect-size 800x600; then
        _fail_msg "two-output headless probe failed"
    fi
    if ! eth_stop; then
        _fail_msg "eth_stop failed for two-output headless run"
    fi
    _check_log_clean "$_rundir/ethics-$ETHICS_TEST_SOCKET.log"
    _check_no_ethics
else
    _fail_msg "eth_start failed for two-output headless run"
fi

# 3. Nested WLR_BACKENDS=wayland run. Never on the user's active workspace:
# eth_start nested forces the host window onto workspace 5 silently.
if [ -n "$_host_display" ] && [ -n "$_host_xdg" ]; then
    case "$_host_display" in
        /*) _host_path="$_host_display" ;;
        *) _host_path="$_host_xdg/$_host_display" ;;
    esac
    if [ -S "$_host_path" ]; then
        _nested_rd="$_rundir/nested"
        mkdir -p "$_nested_rd" || exit 1
        chmod 700 "$_nested_rd" 2>/dev/null || true
        _nested_sock="ethics-nested-$$"
        _nested_log="$_nested_rd/ethics-$_nested_sock.log"
        ETHICS_TEST_RUNDIR="$_nested_rd" ETHICS_TEST_SOCKET="$_nested_sock" \
            WLR_BACKENDS=wayland WAYLAND_DISPLAY="$_host_path" \
            eth_start
        if [ "$?" -eq 0 ]; then
            _nested_pid=$(cat "$_nested_rd/ethics-$_nested_sock.pid" 2>/dev/null)
            _nested_ws=${ETHICS_NESTED_WORKSPACE:-5}
            _found=0
            _poll=0
            while [ "$_poll" -lt 200 ]; do
                if XDG_RUNTIME_DIR="$_host_xdg" WAYLAND_DISPLAY="$_host_display" \
                    hyprctl clients -j 2>/dev/null | python3 -c '
import json, sys
pid = int(sys.argv[1])
ws = int(sys.argv[2])
try:
    clients = json.load(sys.stdin)
except Exception:
    sys.exit(1)
ok = any(c.get("pid") == pid and c.get("workspace", {}).get("id") == ws for c in clients)
sys.exit(0 if ok else 1)
' "$_nested_pid" "$_nested_ws" 2>/dev/null; then
                    _found=1
                    break
                fi
                sleep 0.05
                _poll=$((_poll + 1))
            done
            if [ "$_found" -ne 1 ]; then
                _fail_msg "nested wayland window not found on workspace $_nested_ws"
            fi
            if ! ETHICS_TEST_RUNDIR="$_nested_rd" ETHICS_TEST_SOCKET="$_nested_sock" \
                eth_stop; then
                _fail_msg "eth_stop failed for nested wayland run"
            fi
            _check_log_clean "$_nested_log"
            _check_no_ethics
        else
            _fail_msg "eth_start failed for nested wayland run"
        fi
    else
        printf 'test_stage5: SKIP nested run: host socket %s not found\n' "$_host_path" >&2
    fi
else
    printf 'test_stage5: SKIP nested run: no host WAYLAND_DISPLAY/XDG_RUNTIME_DIR\n' >&2
fi

if [ "$_fail" -ne 0 ]; then
    printf 'test_stage5: FAILED\n' >&2
    exit 1
fi
printf 'test_stage5: all integration checks passed\n'
exit 0
