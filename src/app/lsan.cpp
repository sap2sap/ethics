#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define WM_HAVE_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define WM_HAVE_ASAN 1
#endif

#ifdef WM_HAVE_ASAN
extern "C" const char* __asan_default_options(void) {
    return "print_suppressions=0";
}

extern "C" const char* __lsan_default_suppressions(void) {
    return "leak:libEGL\n"
           "leak:libgallium\n"
           "leak:libdrm\n";
}
#endif
