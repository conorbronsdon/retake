// Use the real AppKit modal loop and target only this process's panel.
// AppKit hosts the OK button in a separate process, so check the returned
// file URL separately without requiring desktop accessibility permissions.
#include <assert.h>
#include "../../app/menu.m"

int main(int argc, char **argv) {
    @autoreleasepool {
        assert(argc == 2);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        NSString *folder = [NSString stringWithUTF8String:argv[1]];
        NSURL *dir = [NSURL fileURLWithPath:folder isDirectory:YES];
        NSOpenPanel *p = [NSOpenPanel openPanel];
        p.directoryURL = dir;
        NSTimer *timer = [NSTimer timerWithTimeInterval:0.75 repeats:YES block:^(NSTimer *t) {
            assert(p.canChooseDirectories && !p.canChooseFiles && !p.allowsMultipleSelection);
            [p cancel:nil];
        }];
        [NSRunLoop.currentRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
        [NSRunLoop.currentRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
        uint8_t bytes[8192];
        assert(run_export_panel(p, bytes, sizeof bytes) == 0);
        [timer invalidate];
        int32_t len = export_folder_path(dir, bytes, sizeof bytes);
        assert(len > 0 && len <= sizeof bytes);
        NSString *returned = [[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
        assert([returned.precomposedStringWithCanonicalMapping isEqualToString:folder.precomposedStringWithCanonicalMapping]);
        [returned release];
        assert(export_folder_path(dir, bytes, len - 1) == -1);
        assert(export_folder_path(nil, bytes, sizeof bytes) == -1);
        puts("ok   native export panel cancellation and UTF-8 file URL conversion");
    }
}
