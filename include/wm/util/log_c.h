#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WM_LOG_C_TRACE = 0,
    WM_LOG_C_DEBUG = 1,
    WM_LOG_C_INFO = 2,
    WM_LOG_C_WARN = 3,
    WM_LOG_C_ERROR = 4
} WmLogLevelC;

void wm_log_c(int level, const char* tag, const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

#ifdef __cplusplus
}
#endif
