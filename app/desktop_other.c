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
