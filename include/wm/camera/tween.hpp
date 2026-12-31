#pragma once

#include <cmath>
#include <time.h>

namespace wm {

inline double monotonic_seconds() {
    struct timespec ts {};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

struct Tween {
    double current = 0.0;
    double target = 0.0;
    double start = 0.0;
    double duration = 0.0;
    double from = 0.0;
    bool active = false;
};

inline void tween_snap(Tween& t, double value) {
    if (!std::isfinite(value)) {
        value = std::isfinite(t.current) ? t.current : 0.0;
    }
    t.current = value;
    t.target = value;
    t.from = value;
    t.start = 0.0;
    t.active = false;
}

inline double tween_sample(Tween& t, double now) {
    if (!t.active) {
        return t.current;
    }
    if (!std::isfinite(now) || !std::isfinite(t.start) || !std::isfinite(t.duration) ||
        !std::isfinite(t.from) || !std::isfinite(t.target) || t.duration <= 0.0) {
        t.current = std::isfinite(t.target) ? t.target : t.current;
        t.active = false;
        return t.current;
    }
    const double elapsed = now - t.start;
    if (!std::isfinite(elapsed) || elapsed <= 0.0) {
        t.current = t.from;
        return t.current;
    }
    if (elapsed >= t.duration) {
        t.current = t.target;
        t.active = false;
        return t.current;
    }
    const double p = elapsed / t.duration;
    t.current = t.from + (t.target - t.from) * p;
    return t.current;
}

inline void tween_retarget(Tween& t, double new_target, double now, double duration_seconds) {
    if (!std::isfinite(new_target)) {
        new_target = std::isfinite(t.current) ? t.current : 0.0;
    }
    if (!std::isfinite(now)) {
        tween_snap(t, new_target);
        return;
    }
    const double sampled = tween_sample(t, now);
    if (!std::isfinite(duration_seconds) || duration_seconds <= 0.0 || new_target == sampled) {
        tween_snap(t, new_target);
        return;
    }
    t.current = sampled;
    t.from = sampled;
    t.target = new_target;
    t.start = now;
    t.duration = duration_seconds;
    t.active = true;
}

inline bool tween_done(const Tween& t) {
    return !t.active && std::isfinite(t.current) && std::isfinite(t.target) &&
           std::fabs(t.current - t.target) < 1e-9;
}

} // namespace wm
