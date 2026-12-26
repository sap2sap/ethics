#!/bin/sh
set -u

_script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
_root=$(CDPATH= cd -- "$_script_dir/../.." && pwd)
cd "$_root" || exit 1

_probe="$_root/build/tests/probe_globals"
_fake="$_root/build/tests/fake_host_wayland"
_ethics="$_root/build/ethics"
_rundir="${TMPDIR:-/tmp}/ethics-stage6-$$"
_xdg="$_rundir/xdg"
_fail=0
_eth_pid=""
_fake_pid=""
_fake_log=""
_eth_log=""
_key_press_re='^\[debug\]\[event\] key .*keycode=30 .*keysym=97 .*pressed=1|^\[debug\]\[event\] key .*keycode=30 .*keysym=65 .*modifiers=[1-9].*pressed=1'

if [ ! -x "$_probe" ]; then
    printf 'test_stage6: FAIL: missing probe binary: %s\n' "$_probe" >&2
    exit 1
fi
if [ ! -x "$_fake" ]; then
    printf 'test_stage6: FAIL: missing fake host binary: %s\n' "$_fake" >&2
    exit 1
fi
if [ ! -x "$_ethics" ]; then
    printf 'test_stage6: FAIL: missing ethics binary: %s\n' "$_ethics" >&2
    exit 1
fi

mkdir -p "$_xdg" || exit 1
chmod 700 "$_rundir" "$_xdg" 2>/dev/null || true

_fail_msg() {
    printf 'test_stage6: FAIL: %s\n' "$1" >&2
    _fail=1
}

_proc_alive() {
    _pa_pid=$1
    [ -n "$_pa_pid" ] || return 1
    kill -0 "$_pa_pid" 2>/dev/null || return 1
    if [ -r "/proc/$_pa_pid/stat" ]; then
        _pa_state=$(sed 's/^.*) //' "/proc/$_pa_pid/stat" 2>/dev/null)
        _pa_state=${_pa_state%% *}
        if [ "$_pa_state" = "Z" ]; then
            return 1
        fi
    fi
    return 0
}

_check_no_ethics() {
    if pgrep -a ethics >/dev/null 2>&1; then
        printf 'test_stage6: FAIL: leftover ethics process after stop:\n' >&2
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
        printf 'test_stage6: FAIL: sanitizer report in %s:\n' "$_log_path" >&2
        sed -n '1,120p' "$_log_path" >&2
        _fail=1
        return 1
    fi
    return 0
}

_dump_logs() {
    if [ -n "$_eth_log" ] && [ -f "$_eth_log" ]; then
        printf 'test_stage6: --- ethics log tail ---\n' >&2
        tail -n 80 "$_eth_log" >&2 || true
    fi
    if [ -n "$_fake_log" ] && [ -f "$_fake_log" ]; then
        printf 'test_stage6: --- fake host log tail ---\n' >&2
        tail -n 80 "$_fake_log" >&2 || true
    fi
}

_stop_ethics() {
    if [ -z "$_eth_pid" ]; then
        return 0
    fi
    _se_pid=$_eth_pid
    _eth_pid=""
    if _proc_alive "$_se_pid"; then
        kill -TERM "$_se_pid" 2>/dev/null || true
        _se_wait=0
        while _proc_alive "$_se_pid" && [ "$_se_wait" -lt 200 ]; do
            sleep 0.05
            _se_wait=$((_se_wait + 1))
        done
        if _proc_alive "$_se_pid"; then
            kill -KILL "$_se_pid" 2>/dev/null || true
            wait "$_se_pid" 2>/dev/null || true
            _fail_msg "ethics did not exit on SIGTERM"
            return 1
        fi
    fi
    wait "$_se_pid"
    _se_status=$?
    if [ "$_se_status" -ne 0 ]; then
        _fail_msg "ethics exited with status $_se_status after SIGTERM"
        return 1
    fi
    return 0
}

_stop_fake() {
    if [ -z "$_fake_pid" ]; then
        return 0
    fi
    _sf_pid=$_fake_pid
    _fake_pid=""
    _sf_wait=0
    while _proc_alive "$_sf_pid" && [ "$_sf_wait" -lt 100 ]; do
        sleep 0.05
        _sf_wait=$((_sf_wait + 1))
    done
    if _proc_alive "$_sf_pid"; then
        kill -TERM "$_sf_pid" 2>/dev/null || true
        _sf_wait=0
        while _proc_alive "$_sf_pid" && [ "$_sf_wait" -lt 100 ]; do
            sleep 0.05
            _sf_wait=$((_sf_wait + 1))
        done
    fi
    if _proc_alive "$_sf_pid"; then
        kill -KILL "$_sf_pid" 2>/dev/null || true
        wait "$_sf_pid" 2>/dev/null || true
        _fail_msg "fake host did not exit on disconnect/SIGTERM"
        return 1
    fi
    wait "$_sf_pid"
    _sf_status=$?
    if [ "$_sf_status" -ne 0 ]; then
        _fail_msg "fake host exited with status $_sf_status"
        return 1
    fi
    return 0
}

_cleanup() {
    if [ -n "$_eth_pid" ]; then
        kill -TERM "$_eth_pid" 2>/dev/null || true
        _cl_wait=0
        while _proc_alive "$_eth_pid" && [ "$_cl_wait" -lt 100 ]; do
            sleep 0.05
            _cl_wait=$((_cl_wait + 1))
        done
        if _proc_alive "$_eth_pid"; then
            kill -KILL "$_eth_pid" 2>/dev/null || true
        fi
        wait "$_eth_pid" 2>/dev/null || true
        _eth_pid=""
    fi
    if [ -n "$_fake_pid" ]; then
        kill -TERM "$_fake_pid" 2>/dev/null || true
        _cl_wait=0
        while _proc_alive "$_fake_pid" && [ "$_cl_wait" -lt 100 ]; do
            sleep 0.05
            _cl_wait=$((_cl_wait + 1))
        done
        if _proc_alive "$_fake_pid"; then
            kill -KILL "$_fake_pid" 2>/dev/null || true
        fi
        wait "$_fake_pid" 2>/dev/null || true
        _fake_pid=""
    fi
    pkill -x ethics 2>/dev/null || true
    _cl_wait=0
    while pgrep -x ethics >/dev/null 2>&1 && [ "$_cl_wait" -lt 40 ]; do
        sleep 0.05
        _cl_wait=$((_cl_wait + 1))
    done
    if pgrep -x ethics >/dev/null 2>&1; then
        pkill -KILL -x ethics 2>/dev/null || true
        sleep 0.05
    fi
    if pgrep -a ethics >/dev/null 2>&1; then
        printf 'test_stage6: cleanup left ethics processes:\n' >&2
        pgrep -a ethics >&2 || true
    fi
    rm -rf "$_rundir" 2>/dev/null || true
}
trap _cleanup EXIT INT TERM

_require_fixed() {
    _rf_file=$1
    _rf_pattern=$2
    _rf_desc=$3
    if ! grep -F -q -- "$_rf_pattern" "$_rf_file" 2>/dev/null; then
        _fail_msg "$_rf_desc (missing '$_rf_pattern')"
    fi
}

_require_ere() {
    _re_file=$1
    _re_pattern=$2
    _re_desc=$3
    if ! grep -E -q -- "$_re_pattern" "$_re_file" 2>/dev/null; then
        _fail_msg "$_re_desc (missing /$_re_pattern/)"
    fi
}

_patterns_present() {
    _pp_log=$1
    [ -f "$_pp_log" ] || return 1
    grep -F -q -- '[debug][input] new keyboard' "$_pp_log" 2>/dev/null || return 1
    grep -F -q -- '[debug][input] new pointer' "$_pp_log" 2>/dev/null || return 1
    grep -E -q -- "$_key_press_re" "$_pp_log" 2>/dev/null || return 1
    grep -E -q -- '^\[debug\]\[event\] key_modifiers .*modifiers=0*[1-9][0-9]*( |$)' "$_pp_log" 2>/dev/null || return 1
    grep -F -q -- '[debug][event] pointer_motion ' "$_pp_log" 2>/dev/null || return 1
    grep -E -q -- '^\[debug\]\[event\] pointer_button .*button=272( |$)' "$_pp_log" 2>/dev/null || return 1
    grep -F -q -- '[debug][event] pointer_axis ' "$_pp_log" 2>/dev/null || return 1
    return 0
}

_fake_sock="ethics-fake-host-$$"
_eth_sock="ethics-stage6-$$"
_fake_log="$_rundir/fake-host.log"
_eth_log="$_rundir/ethics.log"

(
    unset ETHICS_LOG ETHICS_LOG_FILE WAYLAND_DISPLAY
    cd "$_root" || exit 1
    exec env XDG_RUNTIME_DIR="$_xdg" NO_COLOR=1 \
        "$_fake" --socket "$_fake_sock" --timeout 60
) >"$_fake_log" 2>&1 &
_fake_pid=$!

_ready=0
_i=0
while [ "$_i" -lt 400 ]; do
    if [ -f "$_fake_log" ] && grep -F -q -- 'ready' "$_fake_log" 2>/dev/null; then
        _ready=1
        break
    fi
    if ! _proc_alive "$_fake_pid"; then
        break
    fi
    sleep 0.05
    _i=$((_i + 1))
done

if [ "$_ready" -ne 1 ]; then
    _fail_msg "fake host did not report ready"
    _dump_logs
    _stop_fake || true
    exit 1
fi

(
    unset ETHICS_LOG_FILE ETHICS_HEADLESS_OUTPUTS ETHICS_HEADLESS_SIZE
    cd "$_root" || exit 1
    exec env XDG_RUNTIME_DIR="$_xdg" \
        WAYLAND_DISPLAY="$_fake_sock" \
        WLR_BACKENDS=wayland \
        ETHICS_LOG=debug \
        NO_COLOR=1 \
        ./build/ethics --socket "$_eth_sock"
) >"$_eth_log" 2>&1 &
_eth_pid=$!

_events_ok=0
_i=0
while [ "$_i" -lt 600 ]; do
    if [ -f "$_fake_log" ] && grep -F -q -- 'events-sent' "$_fake_log" 2>/dev/null; then
        _events_ok=1
        break
    fi
    if ! _proc_alive "$_eth_pid"; then
        break
    fi
    sleep 0.05
    _i=$((_i + 1))
done

if [ "$_events_ok" -ne 1 ]; then
    _fail_msg "fake host did not report events-sent within timeout"
fi

_probe_log="$_rundir/probe.log"
if [ -S "$_xdg/$_eth_sock" ]; then
    if ! env XDG_RUNTIME_DIR="$_xdg" WAYLAND_DISPLAY="$_eth_sock" \
        "$_probe" --require-seat-caps keyboard,pointer \
        >"$_probe_log" 2>&1; then
        _fail_msg "probe_globals --require-seat-caps keyboard,pointer failed"
        sed -n '1,120p' "$_probe_log" >&2
    elif ! grep -F -q -- 'seat-caps 0x' "$_probe_log" 2>/dev/null; then
        _fail_msg "probe_globals did not report wl_seat capabilities"
        sed -n '1,120p' "$_probe_log" >&2
    fi
else
    _fail_msg "ethics socket not found: $_xdg/$_eth_sock"
fi

_i=0
while [ "$_i" -lt 200 ]; do
    if _patterns_present "$_eth_log"; then
        break
    fi
    sleep 0.05
    _i=$((_i + 1))
done

if [ ! -f "$_eth_log" ]; then
    _fail_msg "ethics log not created: $_eth_log"
else
    _require_fixed "$_eth_log" '[debug][input] new keyboard' \
        "ethics debug log missing keyboard device creation"
    _require_fixed "$_eth_log" '[debug][input] new pointer' \
        "ethics debug log missing pointer device creation"
    _require_ere "$_eth_log" "$_key_press_re" \
        "ethics debug log missing KEY_A press event (keysym=97, or shifted keysym=65 with nonzero modifiers)"
    _require_ere "$_eth_log" '^\[debug\]\[event\] key_modifiers .*modifiers=0*[1-9][0-9]*( |$)' \
        "ethics debug log missing nonzero key_modifiers event"
    _require_fixed "$_eth_log" '[debug][event] pointer_motion ' \
        "ethics debug log missing pointer_motion event"
    _require_ere "$_eth_log" '^\[debug\]\[event\] pointer_button .*button=272( |$)' \
        "ethics debug log missing pointer_button event with button=272"
    _require_fixed "$_eth_log" '[debug][event] pointer_axis ' \
        "ethics debug log missing pointer_axis event"
fi

_stop_ethics
_stop_fake

_check_log_clean "$_eth_log"
_check_log_clean "$_fake_log"
_check_log_clean "$_probe_log"
_check_no_ethics
if [ "$_fail" -ne 0 ]; then
    _dump_logs
fi

if [ "$_fail" -ne 0 ]; then
    printf 'test_stage6: FAILED\n' >&2
    exit 1
fi
printf 'test_stage6: all integration checks passed\n'
exit 0
