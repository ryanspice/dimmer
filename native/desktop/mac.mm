#import <AppKit/AppKit.h>
#include "level.hpp"
#include <cstring>

@interface DimmerApp : NSObject <NSApplicationDelegate> {
    Dimming dim;
    NSMutableArray<NSWindow *> *shades;
    NSStatusItem *status;
    NSSlider *slider;
    NSMenuItem *pauseItem, *titles;
    NSTextField *caption;
    double lastOpacity;
    bool ordered;
}
@end

@implementation DimmerApp
- (void)apply {
    caption.stringValue = [NSString stringWithFormat:titles.state == NSControlStateValueOn ?
        @"Extra dim  ·  %d%%" : @"%d%%", dim.level];
    pauseItem.title = dim.paused ? @"Resume" : @"Pause";
    double opacity = dim.opacity();
    bool visible = opacity > 0;
    if (opacity == lastOpacity && visible == ordered)
        return;
    for (NSWindow *w in shades) {
        if (opacity != lastOpacity)
            w.alphaValue = opacity;
        if (visible && !ordered) [w orderFrontRegardless];
        else if (!visible && ordered) [w orderOut:nil];
    }
    lastOpacity = opacity;
    ordered = visible;
}
- (void)rebuild {
    for (NSWindow *w in shades) [w orderOut:nil];
    shades = [NSMutableArray array];
    lastOpacity = -1.0;
    ordered = false;
    for (NSScreen *screen in NSScreen.screens) {
        NSWindow *w = [[NSWindow alloc] initWithContentRect:screen.frame
            styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        w.opaque = NO;
        w.backgroundColor = NSColor.blackColor;
        w.hasShadow = NO;
        w.ignoresMouseEvents = YES;
        w.level = NSStatusWindowLevel;
        w.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
            NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorIgnoresCycle;
        [shades addObject:w];
    }
    [self apply];
}
- (void)applicationDidChangeScreenParameters:(NSNotification *)notification { [self rebuild]; }
- (void)adjust:(NSSlider *)sender { dim.set(sender.intValue); [self apply]; }
- (void)toggleTitles:(id)sender {
    titles.state = titles.state == NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    [NSUserDefaults.standardUserDefaults setBool:titles.state == NSControlStateValueOff forKey:@"HideTitles"];
    [self apply];
}
- (void)toggle:(id)sender { dim.paused = !dim.paused; [self apply]; }
- (void)clear:(id)sender { slider.intValue = 0; [self adjust:slider]; }
- (void)about:(id)sender {
    NSAlert *alert = [NSAlert new];
    alert.messageText = @"Dimmer Native";
    alert.informativeText = @"A software shade for all displays. Inspired by Dimmer by Nelson Pires and Twinkle Tray by Alexander Frangos.";
    [alert runModal];
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    status = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    status.button.image = [NSImage imageWithSystemSymbolName:@"sun.max.fill" accessibilityDescription:@"Dimmer"];
    if (!status.button.image) status.button.title = @"Dimmer";
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Dimmer"];
    NSView *controls = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 260, 64)];
    caption = [NSTextField labelWithString:@"Extra dim"];
    caption.frame = NSMakeRect(16, 36, 228, 20);
    [controls addSubview:caption];
    slider = [NSSlider sliderWithValue:0 minValue:0 maxValue:75 target:self action:@selector(adjust:)];
    [slider setAccessibilityLabel:@"Extra dim, all displays"];
    slider.continuous = YES;
    slider.frame = NSMakeRect(14, 6, 232, 26);
    [controls addSubview:slider];
    NSMenuItem *row = [[NSMenuItem alloc] initWithTitle:@"" action:nullptr keyEquivalent:@""];
    row.view = controls;
    [menu addItem:row];
    [menu addItem:NSMenuItem.separatorItem];
    titles = [menu addItemWithTitle:@"Slider titles" action:@selector(toggleTitles:) keyEquivalent:@""];
    titles.target = self;
    titles.state = [NSUserDefaults.standardUserDefaults boolForKey:@"HideTitles"] ?
        NSControlStateValueOff : NSControlStateValueOn;
    pauseItem = [menu addItemWithTitle:@"Pause" action:@selector(toggle:) keyEquivalent:@"p"];
    pauseItem.target = self;
    NSMenuItem *clear = [menu addItemWithTitle:@"Clear dimming" action:@selector(clear:) keyEquivalent:@"0"];
    clear.target = self;
    NSMenuItem *info = [menu addItemWithTitle:@"About Dimmer Native" action:@selector(about:) keyEquivalent:@""];
    info.target = self;
    [menu addItemWithTitle:@"Quit Dimmer" action:@selector(terminate:) keyEquivalent:@"q"];
    status.menu = menu;
    [self rebuild];
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc == 2 && !std::strcmp(argv[1], "--check")) return Dimming::check() ? 0 : 1;
        NSApplication *app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        __attribute__((objc_precise_lifetime)) DimmerApp *delegate = [DimmerApp new];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
