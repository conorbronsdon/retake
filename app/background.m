// Test-only background mode (RETAKE_BACKGROUND=1). The window must never take the focus
// from the person who works on this Mac.
#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdlib.h>

uint64_t retake_bg_wanted(void) {
    const char *v = getenv("RETAKE_BACKGROUND");
    return v && v[0] == '1';
}

// No Dock icon, normal level, behind all other windows. Call on the main thread.
void retake_bg_order_back(void) {
    @autoreleasepool {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        for (NSWindow *w in NSApp.windows) {
            [w setLevel:NSNormalWindowLevel];
            [w orderBack:nil];
        }
    }
}

void retake_bg_order_front(void) {
    @autoreleasepool {
        NSWindow *window = NSApp.mainWindow ?: NSApp.windows.firstObject;
        if (window.miniaturized) [window deminiaturize:nil];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }
}

// Ordering a visible surface alone can leave it behind the main window.
void retake_bg_front_plugin(const uint8_t *title, uint64_t len) {
    @autoreleasepool {
        NSString *name = [[[NSString alloc] initWithBytes:title length:len encoding:NSUTF8StringEncoding] autorelease];
        for (NSWindow *window in NSApp.windows) {
            if (![window.title isEqualToString:name]) continue;
            if (window.miniaturized) [window deminiaturize:nil];
            [window makeKeyAndOrderFront:nil];
            break;
        }
    }
}
