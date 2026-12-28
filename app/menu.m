// The menus of Retake in the macOS menu bar: Settings, File, Take and the side panel. The UI
// library makes the App, Edit, View and Window menus; this file adds to them. A click puts a
// command into a queue, and the window loop takes it from there. The codes stand in menu.blood.
#import <AppKit/AppKit.h>
#include <stdint.h>

enum { SETTINGS = 1, EXPORT = 2, PANEL = 3, MAKE = 4, BACK = 5, ADD_TRACK = 6, DEL_TRACK = 7, MIDI_LEARN = 8, MIDI_MAPS = 9, TAKE = 1000 };
#define WAITING 16u

static uint64_t waiting[WAITING];
static unsigned first, count;
static NSMenu *takes;
static NSMenuItem *settings, *export_song, *panel;

@interface RetakeMenu : NSObject
- (void)pick:(NSMenuItem *)item;
@end
@implementation RetakeMenu
- (void)pick:(NSMenuItem *)item {
    if (count < WAITING) waiting[(first + count++) % WAITING] = (uint64_t)item.tag;
}
@end
static RetakeMenu *target;

static NSMenuItem *entry(NSString *title, NSInteger tag, NSString *key) {
    NSMenuItem *i = [[NSMenuItem alloc] initWithTitle:title action:@selector(pick:) keyEquivalent:key];
    i.target = target;
    i.tag = tag;
    return [i autorelease];
}

// An upper case key means Cmd and Shift.
static NSMenu *add_menu(NSMenu *bar, NSString *title, NSInteger at) {
    NSMenuItem *top = [[NSMenuItem alloc] init];
    NSMenu *sub = [[NSMenu alloc] initWithTitle:title];
    top.submenu = sub;
    [sub release];
    // This file says which entries are on.
    sub.autoenablesItems = NO;
    [bar insertItem:top atIndex:at];
    [top release];
    return sub;
}

// Call on the main thread, after the window opened. 1 when the menus are there.
uint64_t retake_menu_install(void) {
    @autoreleasepool {
        if (target) return 1;
        NSMenu *bar = NSApp.mainMenu;
        // App, Edit, View, Window.
        if (bar.numberOfItems < 3) return 0;
        NSMenu *app = [bar itemAtIndex:0].submenu, *view = [bar itemAtIndex:2].submenu;
        target = [[RetakeMenu alloc] init];
        settings = entry(@"Settings…", SETTINGS, @",");
        [app insertItem:settings atIndex:0];
        [app insertItem:[NSMenuItem separatorItem] atIndex:1];
        view.autoenablesItems = YES;
        panel = entry(@"Side Panel", PANEL, @"P");
        [view insertItem:panel atIndex:0];
        [view insertItem:[NSMenuItem separatorItem] atIndex:1];
        [view insertItem:entry(@"MIDI Learn", MIDI_LEARN, @"M") atIndex:2];
        [view insertItem:entry(@"MIDI Mappings…", MIDI_MAPS, @"") atIndex:3];
        [view insertItem:[NSMenuItem separatorItem] atIndex:4];
        NSMenu *file = add_menu(bar, @"File", 1);
        [file addItem:entry(@"New Track…", ADD_TRACK, @"N")];
        [file addItem:entry(@"Delete Track", DEL_TRACK, @"\b")];
        [file addItem:[NSMenuItem separatorItem]];
        export_song = entry(@"Export Song…", EXPORT, @"E");
        [file addItem:export_song];
        // App, File, Edit, Take, View, Window.
        takes = add_menu(bar, @"Take", 3);
        return 1;
    }
}

static int32_t export_folder_path(NSURL *url, uint8_t *out, uint64_t cap) {
    if (!url.isFileURL) return -1;
    NSData *path = [url.path dataUsingEncoding:NSUTF8StringEncoding];
    if (!path.length || path.length > cap) return -1;
    [path getBytes:out length:path.length];
    return (int32_t)path.length;
}

// Run on the window thread. Only the folder choice is modal, never the WAV render.
static int32_t run_export_panel(NSOpenPanel *panel, uint8_t *out, uint64_t cap) {
    panel.title = @"Export Song";
    panel.message = @"Choose a folder for the exported WAV file.";
    panel.prompt = @"Export";
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.allowsMultipleSelection = NO;
    NSModalResponse result = [panel runModal];
    if (result == NSModalResponseCancel) return 0;
    return result == NSModalResponseOK ? export_folder_path(panel.URL, out, cap) : -1;
}

int32_t retake_menu_export_folder(uint8_t *out, uint64_t cap) {
    @autoreleasepool {
        return run_export_panel([NSOpenPanel openPanel], out, cap);
    }
}

// The next command, or 0.
uint64_t retake_menu_next(void) {
    if (count == 0) return 0;
    uint64_t c = waiting[first];
    first = (first + 1) % WAITING;
    count--;
    return c;
}

// `on`: a song is open. A wide window always shows the side panel, so the entry is hidden there.
void retake_menu_state(uint64_t on, uint64_t can_panel, uint64_t panel_open) {
    export_song.enabled = on != 0;
    panel.hidden = can_panel == 0;
    [panel.menu itemAtIndex:1].hidden = can_panel == 0;
    panel.state = panel_open ? NSControlStateValueOn : NSControlStateValueOff;
}

// Starts a new list of takes. `viewing` is the older take that plays, or 0.
void retake_menu_takes(uint64_t current, uint64_t viewing) {
    @autoreleasepool {
        [takes removeAllItems];
        if (viewing != 0) {
            [takes addItem:entry([NSString stringWithFormat:@"Back to Take %llu", current], BACK, @"")];
            [takes addItem:entry([NSString stringWithFormat:@"Make Take %llu Current", viewing], MAKE, @"")];
            [takes addItem:[NSMenuItem separatorItem]];
        }
    }
}

// One take. A take without audio cannot play. `heard`: the take in the ears.
void retake_menu_take(uint64_t number, const uint8_t *label, uint64_t len, uint64_t ready, uint64_t heard) {
    @autoreleasepool {
        NSString *s = [[[NSString alloc] initWithBytes:label length:len encoding:NSUTF8StringEncoding] autorelease];
        NSMenuItem *i = entry(s ?: [NSString stringWithFormat:@"Take %llu", number], (NSInteger)(TAKE + number), @"");
        i.enabled = ready != 0;
        i.state = heard ? NSControlStateValueOn : NSControlStateValueOff;
        [takes addItem:i];
    }
}
