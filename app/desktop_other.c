// background.m and gestures.m for Linux and Windows. The UI library delivers a pinch there as
// the wheel with Ctrl, so the gesture functions have nothing to report.
#include <stdint.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>

static BOOL CALLBACK to_back(HWND w, LPARAM unused) {
    (void)unused;
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return TRUE;
}
#endif

uint64_t retake_bg_wanted(void) {
    const char *v = getenv("RETAKE_BACKGROUND");
    return v && v[0] == '1';
}

void retake_bg_order_back(void) {
#ifdef _WIN32
    EnumThreadWindows(GetCurrentThreadId(), to_back, 0);
#endif
}

// menu.m for Linux and Windows: no native menus.
uint64_t retake_menu_install(void) { return 0; }
uint64_t retake_menu_next(void) { return 0; }
void retake_menu_state(uint64_t on, uint64_t can_panel, uint64_t panel_open) { (void)on; (void)can_panel; (void)panel_open; }
void retake_menu_takes(uint64_t current, uint64_t viewing) { (void)current; (void)viewing; }
void retake_menu_take(uint64_t number, const uint8_t *label, uint64_t len, uint64_t ready, uint64_t heard) {
    (void)number; (void)label; (void)len; (void)ready; (void)heard;
}

void retake_gesture_start(void) {}
double retake_gesture_take_zoom(void) { return 1.0; }
uint64_t retake_gesture_take_smart(void) { return 0; }
double retake_gesture_x(void) { return 0.0; }
double retake_gesture_y(void) { return 0.0; }
void retake_gesture_post_test(double magnification) { (void)magnification; }

// 1 open hand, 2 closed hand, 3 cross, 0 the arrow. On Linux the app uses the shapes of the UI
// library instead.
void retake_gesture_cursor(uint64_t shape) {
#ifdef _WIN32
    LPCWSTR name = shape == 1 ? (LPCWSTR)IDC_HAND : shape == 2 ? (LPCWSTR)IDC_SIZEALL
        : shape == 3 ? (LPCWSTR)IDC_CROSS : (LPCWSTR)IDC_ARROW;
    SetCursor(LoadCursorW(NULL, name));
#else
    (void)shape;
#endif
}

uint64_t retake_gesture_less_motion(void) {
#ifdef _WIN32
    BOOL moves = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0) && !moves;
#else
    return 0;
#endif
}

#ifdef _WIN32
static BOOL CALLBACK to_front(HWND w, LPARAM unused) {
    (void)unused;
    if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    if (!SetForegroundWindow(w)) FlashWindow(w, TRUE);
    return FALSE;
}
#endif

void retake_bg_order_front(void) {
#ifdef _WIN32
    EnumThreadWindows(GetCurrentThreadId(), to_front, 0);
#endif
}
