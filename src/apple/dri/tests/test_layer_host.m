/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_layer_host.m
 *
 * Makes the layer of QDRILayerHost, registers its hosting token, and fetches the token again in the same process,
 * as the X server does.  The token must decode.  Then the test presents IOSurfaces and waits for the completion
 * handlers.  No X server takes part.  The test needs a window server session, and skips without one.
 */

#import "test_common.h"
#import <QuartzDRI/QDRILayerPrivate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <IOSurface/IOSurface.h>
#import <objc/message.h>
#import <libproc.h>

#define EXIT_SKIP 77

static IOSurfaceRef
make_surface(size_t width, size_t height, uint32_t bgra, BOOL tight)
{
    NSMutableDictionary *props = [@{
        (id)kIOSurfaceWidth: @(width),
        (id)kIOSurfaceHeight: @(height),
        (id)kIOSurfaceBytesPerElement: @4,
        (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA'),
    } mutableCopy];
    /* A pitch that is exactly the row size is what the zink ring uses. */
    if (tight)
        props[(id)kIOSurfaceBytesPerRow] = @(width * 4);

    IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
    if (surface == NULL)
        return NULL;

    IOSurfaceLock(surface, 0, NULL);
    uint8_t *base = IOSurfaceGetBaseAddress(surface);
    size_t stride = IOSurfaceGetBytesPerRow(surface);
    for (size_t y = 0; y < height; y++) {
        uint32_t *row = (uint32_t *)(base + y * stride);
        for (size_t x = 0; x < width; x++)
            row[x] = bgra;
    }
    IOSurfaceUnlock(surface, 0, NULL);
    return surface;
}

/* Present the surface and wait for the handler.  Return the number of handlers that said 'presented', or -1. */
static int
present_and_wait(QDRILayerHost *host, IOSurfaceRef surface)
{
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block int presented = 0;

    if (![host presentIOSurface:surface handler:^(BOOL ok) {
            presented = ok ? 1 : 0;
            dispatch_semaphore_signal(done);
        }])
        return -1;
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)) != 0)
        return -1;
    return presented;
}

static int
run(void)
{
    if (!QDRILayerHost.supported) {
        fprintf(stderr, "skip: this system cannot host layers\n");
        return EXIT_SKIP;
    }

    QDRILayerHost *host = [[QDRILayerHost alloc] initWithWidth:128 height:96];
    if (host == nil) {
        fprintf(stderr, "skip: no layer without a window server session\n");
        return EXIT_SKIP;
    }
    TEST_CHECK(host.width == 128 && host.height == 96, "the layer has the size that was asked for");

    /* Register through the private agent and fetch like the server. */
    NSError *error = nil;
    QDRICookie cookie;
    TEST_CHECK([host registerWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error],
               "register failed: %s", error.description.UTF8String);

    NSError *fetch_error = nil;
    xpc_object_t fetched = [test_registry() fetchHostingTokenForCookie:cookie timeout:10 error:&fetch_error];
    TEST_CHECK(fetched != NULL, "fetch failed: %s", fetch_error.description.UTF8String);

    Class token_class = NSClassFromString(@"CAHostingToken");
    SEL decode = NSSelectorFromString(@"tokenFromXPCRepresentation:error:");
    TEST_CHECK([token_class respondsToSelector:decode], "the token class cannot decode");

    NSError *decode_error = nil;
    id token = ((id (*)(id, SEL, xpc_object_t, NSError **))objc_msgSend)(token_class, decode, fetched, &decode_error);
    TEST_CHECK(token != nil, "the token does not decode: %s", decode_error.description.UTF8String);
    TEST_CHECK([token respondsToSelector:NSSelectorFromString(@"isAuthoritative")], "the token has no isAuthoritative");
    BOOL authoritative = ((BOOL (*)(id, SEL))objc_msgSend)(token, NSSelectorFromString(@"isAuthoritative"));
    TEST_CHECK(authoritative, "the token is not authoritative");

    /* A second fetch gets nothing: the entry is single shot. */
    TEST_CHECK([test_registry() fetchHostingTokenForCookie:cookie timeout:10 error:NULL] == NULL,
               "the cookie fetched twice");

    /* The host side makes a layer from the token of a second registration.  The layer is a container of a CALayerHost,
     * clips to its frame, and keeps the opaque token for a compositor that attaches the layer by itself. */
    TEST_CHECK(QDRIHostedLayer.supported, "the host side is not supported");
    TEST_CHECK([host registerWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error], "second register");
    QDRIHostedLayer *hosted = [test_registry() fetchHostedLayerForCookie:cookie timeout:10 error:&error];
    TEST_CHECK(hosted != nil, "hosted layer: %s", error.description.UTF8String);
    TEST_CHECK(hosted.valid && hosted.hostingToken != NULL, "hosted layer is not valid");
    TEST_CHECK(hosted.layer.masksToBounds, "the layer does not clip");
    TEST_CHECK(hosted.layer.sublayers.count == 1 &&
               [NSStringFromClass([hosted.layer.sublayers[0] class]) isEqualToString:@"CALayerHost"],
               "the content is no CALayerHost");
    hosted.frame = CGRectMake(10, 20, 128, 96);
    TEST_CHECK(CGRectEqualToRect(hosted.layer.frame, CGRectMake(10, 20, 128, 96)), "the frame did not stick");

    /* A cookie of another kind of object is no hosting token. */
    NSUUID *other = test_sync_register(xpc_string_create("no token"), &error);
    TEST_CHECK(other != nil, "register of a string");
    TEST_CHECK([test_registry() fetchHostedLayerForCookie:test_cookie_from_uuid(other) timeout:10 error:&error] == nil,
               "a string made a hosted layer");
    TEST_CHECK(error.code == QDRIRegistryErrorBadRequest, "string as token: %s", error.description.UTF8String);

    /* Frames: the pitch of the ring, a tight pitch, an odd size, and a size after a resize. */
    uint32_t colors[] = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF};
    for (int i = 0; i < 3; i++) {
        IOSurfaceRef surface = make_surface(128, 96, colors[i], i == 1);
        TEST_CHECK(surface != NULL, "cannot make a surface");
        TEST_CHECK(present_and_wait(host, surface) == 1, "frame %d", i);
        CFRelease(surface);
    }

    IOSurfaceRef odd = make_surface(131, 77, 0xFFFFFFFF, YES);
    TEST_CHECK(odd != NULL, "cannot make a surface of an odd size");
    TEST_CHECK(present_and_wait(host, odd) == 1, "odd size");
    CFRelease(odd);

    [host resizeToWidth:200 height:150];
    TEST_CHECK(host.width == 200 && host.height == 150, "the layer did not take the new size");
    IOSurfaceRef big_surface = make_surface(200, 150, 0xFF808080, NO);
    TEST_CHECK(big_surface != NULL, "cannot make a larger surface");
    for (int i = 0; i < 5; i++)
        TEST_CHECK(present_and_wait(host, big_surface) == 1, "frame %d after resize", i);

    /* The pixel scale changes the size of the layer in points and keeps the size of the frames in pixels. */
    TEST_CHECK(host.pixelScale == 1, "the default scale is not 1");
    host.pixelScale = 2;
    TEST_CHECK(host.pixelScale == 2 && host.width == 200 && host.height == 150,
               "a scale of 2 changed the size in pixels");
    TEST_CHECK(present_and_wait(host, big_surface) == 1, "frame at scale 2");
    host.pixelScale = 0;
    TEST_CHECK(host.pixelScale == 1, "a scale of 0 means 1");

    /* A resize while presents are in flight.  Setting the size of the drawables runs the handlers of the pending
     * drawables on the thread that resizes, and these handlers must not need a lock that the resize holds. */
    {
        dispatch_semaphore_t finished = dispatch_semaphore_create(0);

        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            for (int i = 0; i < 200; i++) {
                for (int j = 0; j < 3; j++)
                    [host presentIOSurface:big_surface handler:nil];
                [host resizeToWidth:(i % 2) ? 200 : 160 height:(i % 2) ? 150 : 120];
            }
            dispatch_semaphore_signal(finished);
        });
        TEST_CHECK(dispatch_semaphore_wait(finished, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC)) == 0,
                   "a resize with presents in flight did not return");
        [host resizeToWidth:200 height:150];
        TEST_CHECK(present_and_wait(host, big_surface) == 1, "no frame after the resizes");
    }

    /* A display makes the presents keep to its refresh period.  A display that does not exist leaves them free. */
    host.displayID = 0x7ffffff0;
    TEST_CHECK(present_and_wait(host, big_surface) == 1, "frame for an unknown display");

    CGDirectDisplayID main_display = CGMainDisplayID();
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(main_display);
    double rate = mode != NULL ? CGDisplayModeGetRefreshRate(mode) : 0;
    if (mode != NULL)
        CGDisplayModeRelease(mode);
    if (rate > 0) {
        enum { FRAMES = 20 };
        uint64_t start;

        host.displayID = main_display;
        TEST_CHECK(host.displayID == main_display, "the display ID did not stick");
        start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        for (int i = 0; i < FRAMES; i++)
            TEST_CHECK(present_and_wait(host, big_surface) == 1, "paced frame %d", i);
        double elapsed = (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e9;

        /* The first frame is free, so FRAMES - 1 periods pass.  The margin covers the rounding of the period. */
        TEST_CHECK(elapsed >= (FRAMES - 1) / rate * 0.95, "%d frames took %.3f s at %.1f Hz", FRAMES, elapsed, rate);
        host.displayID = 0;
        TEST_CHECK(host.displayID == 0, "the display ID did not reset");
    }
    else {
        fprintf(stdout, "layer host: no fixed refresh rate on the main display, pacing not checked\n");
    }
    /* A present that gets no drawable in time drops the frame at once, and the layer recovers.  A wait of no time
     * stands for a window that the window server does not show. */
    host.drawableTimeout = 0;
    uint64_t drop_start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    int dropped = 0;
    for (int i = 0; i < 50; i++) {
        if (![host presentIOSurface:big_surface handler:nil])
            dropped++;
    }
    TEST_CHECK(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - drop_start < 3 * NSEC_PER_SEC, "the drops took long");
    TEST_CHECK(dropped > 0, "no frame dropped without time for a drawable");
    host.drawableTimeout = 5;
    [NSThread sleepForTimeInterval:0.5];
    TEST_CHECK(present_and_wait(host, big_surface) == 1, "no frame after the drops");

    CFRelease(big_surface);

    /* After invalidate there is nothing to present into. */
    [host invalidate];

    IOSurfaceRef late = make_surface(200, 150, 0xFF000000, NO);
    TEST_CHECK(late != NULL, "cannot make a late surface");
    TEST_CHECK(![host presentIOSurface:late handler:nil], "a layer that is invalidated presented a frame");
    CFRelease(late);

    fprintf(stdout, "layer host: ok\n");
    return EXIT_SUCCESS;
}

/* The client of a hosted layer in another process: register, print the cookie, and live until stdin closes. */
static int
run_host_child(void)
{
    QDRILayerHost *host = [[QDRILayerHost alloc] initWithWidth:64 height:64];
    QDRICookie cookie;
    NSError *error = nil;

    TEST_CHECK(host != nil, "no layer in the child");
    TEST_CHECK([host registerWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error], "child register: %s",
               error.description.UTF8String);
    printf("%s\n", QDRICookieUUID(cookie).UUIDString.UTF8String);
    fflush(stdout);
    while (fgetc(stdin) != EOF)
        ;
    return EXIT_SUCCESS;
}

/* The host side learns that the process of the client is gone. */
static int
run_death_of_client(void)
{
    NSTask *task = [NSTask new];
    NSPipe *out = [NSPipe pipe], *in = [NSPipe pipe];
    char path[PATH_MAX];

    proc_pidpath(getpid(), path, sizeof(path));
    task.executableURL = [NSURL fileURLWithPath:@(path)];
    task.arguments = @[@"--host-child"];
    task.standardOutput = out;
    task.standardInput = in;
    NSError *error = nil;
    TEST_CHECK([task launchAndReturnError:&error], "launch: %s", error.description.UTF8String);

    NSMutableData *line = [NSMutableData data];
    for (;;) {
        NSData *byte = [out.fileHandleForReading readDataOfLength:1];
        if (byte.length == 0 || *(const char *)byte.bytes == '\n')
            break;
        [line appendData:byte];
    }
    NSString *text = [[NSString alloc] initWithData:line encoding:NSUTF8StringEncoding];
    NSUUID *uuid = [[NSUUID alloc] initWithUUIDString:text];
    TEST_CHECK(uuid != nil, "the child printed no cookie (the child may have skipped)");

    QDRIHostedLayer *hosted = [test_registry() fetchHostedLayerForCookie:test_cookie_from_uuid(uuid) timeout:10
                                                                   error:&error];
    TEST_CHECK(hosted != nil, "hosted layer of the child: %s", error.description.UTF8String);
    TEST_CHECK(hosted.valid, "the layer is not valid while the client lives");

    dispatch_semaphore_t died = dispatch_semaphore_create(0);
    [hosted setInvalidationHandler:^(QDRIHostedLayer *layer) { dispatch_semaphore_signal(died); }
                             queue:dispatch_get_global_queue(0, 0)];
    [in.fileHandleForWriting closeFile];
    TEST_CHECK(dispatch_semaphore_wait(died, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)) == 0,
               "the host side did not see the client go away");
    TEST_CHECK(!hosted.valid, "the layer is valid after the client went away");
    [task waitUntilExit];

    /* A handler set after the death runs at once. */
    dispatch_semaphore_t again = dispatch_semaphore_create(0);
    [hosted setInvalidationHandler:^(QDRIHostedLayer *layer) { dispatch_semaphore_signal(again); }
                             queue:dispatch_get_global_queue(0, 0)];
    TEST_CHECK(dispatch_semaphore_wait(again, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) == 0,
               "a late handler did not run");
    return EXIT_SUCCESS;
}

int
main(int argc, const char *argv[])
{
    @autoreleasepool {
        if (argc > 1 && strcmp(argv[1], "--host-child") == 0)
            return run_host_child();

        int status = run();
        if (status != EXIT_SUCCESS)
            return status;
        return run_death_of_client();
    }
}
