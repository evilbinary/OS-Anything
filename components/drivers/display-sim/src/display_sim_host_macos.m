/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * macOS Cocoa presenter for display-sim.  AppKit requires its event loop on
 * the process main thread, so boot-sim runs the simulated kernel on a worker
 * thread and calls display_sim_host_run() here.  The framebuffer itself is
 * mapped by display_sim_host.c at DISPLAY_SIM_FB_BASE (ARGB8888, little-endian
 * 0xAARRGGBB words).
 */

#import <AppKit/AppKit.h>

#include <stdint.h>
#include <time.h>

#include "display_sim_abi.h"

extern int display_sim_host_fb_active(void);

@interface OADisplayView : NSView
- (void)tick:(NSTimer *)timer;
@end

@implementation OADisplayView

- (BOOL)isOpaque {
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect {
    NSRect bounds = [self bounds];
    unsigned int width = (unsigned int)bounds.size.width;
    unsigned int height = (unsigned int)bounds.size.height;
    if (width == 0 || height == 0) {
        return;
    }
    [[NSColor blackColor] setFill];
    NSRectFill(dirtyRect);

    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL
                      pixelsWide:width
                      pixelsHigh:height
                   bitsPerSample:8
                 samplesPerPixel:4
                        hasAlpha:YES
                        isPlanar:NO
                  colorSpaceName:NSDeviceRGBColorSpace
                     bytesPerRow:width * 4U
                    bitsPerPixel:32];
    if (!rep) {
        return;
    }
    const uint32_t *fb =
        (const uint32_t *)(uintptr_t)DISPLAY_SIM_FB_BASE;
    unsigned char *dst = [rep bitmapData];
    if (dst) {
        for (unsigned int y = 0; y < height; y++) {
            unsigned int sy = y;
            if (sy >= DISPLAY_SIM_MAX_HEIGHT) {
                sy = DISPLAY_SIM_MAX_HEIGHT - 1U;
            }
            const uint32_t *row =
                fb + (unsigned long)sy * DISPLAY_SIM_MAX_WIDTH;
            unsigned char *out = dst + (unsigned long)y * width * 4U;
            for (unsigned int x = 0; x < width; x++) {
                unsigned int sx = x;
                if (sx >= DISPLAY_SIM_MAX_WIDTH) {
                    sx = DISPLAY_SIM_MAX_WIDTH - 1U;
                }
                uint32_t px = row[sx];
                out[0] = (unsigned char)((px >> 16) & 0xffU);
                out[1] = (unsigned char)((px >> 8) & 0xffU);
                out[2] = (unsigned char)(px & 0xffU);
                out[3] = 0xffU;
                out += 4;
            }
        }
    }
    NSImage *image = [[NSImage alloc]
        initWithSize:NSMakeSize((CGFloat)width, (CGFloat)height)];
    if (image) {
        [image addRepresentation:rep];
        [image drawInRect:NSMakeRect(0, 0, bounds.size.width, bounds.size.height)
                 fromRect:NSZeroRect
                operation:NSCompositingOperationCopy
                 fraction:1.0
           respectFlipped:YES
                    hints:nil];
        [image release];
    }
    [rep release];
}

- (void)tick:(NSTimer *)timer {
    (void)timer;
    if (display_sim_host_fb_active()) {
        [self setNeedsDisplay:YES];
    }
}

@end

@interface OADisplayAppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation OADisplayAppDelegate

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender {
    (void)sender;
    return YES;
}

@end

int display_sim_host_run(void) {
    while (!display_sim_host_fb_active()) {
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 16000000L;
        nanosleep(&ts, 0);
    }
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        OADisplayAppDelegate *delegate =
            [[OADisplayAppDelegate alloc] init];
        [app setDelegate:delegate];

        NSRect frame = NSMakeRect(0, 0, DISPLAY_SIM_MAX_WIDTH,
                                  DISPLAY_SIM_MAX_HEIGHT);
        NSWindowStyleMask style = NSWindowStyleMaskTitled |
                                  NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable |
                                  NSWindowStyleMaskResizable;
        NSWindow *window = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:style
                        backing:NSBackingStoreBuffered
                          defer:NO];
        if (!window) {
            return -1;
        }
        [window setTitle:@"OS-Anything display-sim"];
        [window setReleasedWhenClosed:NO];
        OADisplayView *view = [[OADisplayView alloc] initWithFrame:frame];
        [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
        [window setContentView:view];
        [window setContentMinSize:NSMakeSize(160, 90)];
        [window makeKeyAndOrderFront:nil];
        [app activateIgnoringOtherApps:YES];
        [NSTimer scheduledTimerWithTimeInterval:(1.0 / 30.0)
                                         target:view
                                       selector:@selector(tick:)
                                       userInfo:nil
                                        repeats:YES];
        [app run];
        [view release];
        [window release];
        [delegate release];
    }
    return 0;
}
