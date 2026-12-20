/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_ring.m
 *
 * Checks the accounting of QDRIRing without an X server: the buffers that the events of the server free, the size
 * events and the lost-event rule, the resize, the registration of the surfaces with the private daemon, and the
 * presents into a hosted layer.  The hosted part needs a window server session and is skipped without one.
 */

#import "test_common.h"
#import <IOSurface/IOSurfaceObjC.h>

static int owner_a, owner_b;

static int
test_surfaces(void)
{
    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:61 height:40 bufferCount:3 tightlyPacked:YES];
    TEST_CHECK(ring != nil && ring.bufferCount == 3 && ring.width == 61 && ring.height == 40, "ring");
    for (NSUInteger i = 0; i < 3; i++) {
        IOSurfaceRef surface = [ring surfaceAtIndex:i];
        TEST_CHECK(surface != NULL && IOSurfaceGetWidth(surface) == 61 && IOSurfaceGetPixelFormat(surface) == 'BGRA',
                   "surface %lu", (unsigned long)i);
        TEST_CHECK(IOSurfaceGetBytesPerRow(surface) == 61 * 4, "a tight ring has a tight pitch");
    }
    TEST_CHECK([ring surfaceAtIndex:3] == NULL, "a surface past the end");

    TEST_CHECK([[QDRIRing alloc] initWithOwner:NULL width:0 height:10 bufferCount:3 tightlyPacked:NO] == nil, "0 wide");
    TEST_CHECK([[QDRIRing alloc] initWithOwner:NULL width:10 height:10 bufferCount:0 tightlyPacked:NO] == nil,
               "0 buffers");
    TEST_CHECK([[QDRIRing alloc] initWithOwner:NULL width:10 height:10 bufferCount:QDRIRingMaximumBufferCount + 1
                                 tightlyPacked:NO] == nil, "too many buffers");
    [ring invalidate];
    return EXIT_SUCCESS;
}

static int
test_buffers(void)
{
    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:100 height:60 bufferCount:3 tightlyPacked:NO];
    TEST_CHECK(ring != nil, "ring");

    TEST_CHECK([ring acquireBuffer] == 0 && [ring acquireBuffer] == 1 && [ring acquireBuffer] == 2, "first three");
    TEST_CHECK([ring acquireBuffer] == -1, "all taken");

    ring.uid = 42;
    TEST_CHECK(![QDRIRing noteBufferIdleForOwner:&owner_a uid:43 index:0], "event of another uid");
    TEST_CHECK(![QDRIRing noteBufferIdleForOwner:&owner_b uid:42 index:0], "event of another owner");
    TEST_CHECK([ring acquireBuffer] == -1, "events of other rings freed a buffer");
    TEST_CHECK([QDRIRing noteBufferIdleForOwner:&owner_a uid:42 index:7], "an event with a bad index is for the ring");
    TEST_CHECK([ring acquireBuffer] == -1, "a bad index freed a buffer");
    TEST_CHECK(ring.idleTimeout == 1.0, "the timeout before the first event is not the longest");
    [NSThread sleepForTimeInterval:0.1];
    TEST_CHECK([QDRIRing noteBufferIdleForOwner:&owner_a uid:42 index:1], "idle");
    /* The server needed about 0.1 s, so the timeout is about four times that. */
    TEST_CHECK(ring.idleTimeout > 0.35 && ring.idleTimeout < 0.7, "timeout %f after a latency of 0.1 s",
               ring.idleTimeout);
    TEST_CHECK([ring acquireBuffer] == 1, "reuse after idle");

    [ring releaseBuffer:1];
    TEST_CHECK([ring acquireBuffer] == 1, "reuse after release");
    TEST_CHECK([ring stealBuffer] == 2, "steal takes the next index");
    TEST_CHECK([ring acquireBuffer] == 0, "steal freed the other buffers");

    /* A wait that nobody ends, and a wait that an event ends. */
    [ring releaseBuffer:0];
    [ring releaseBuffer:1];
    [ring releaseBuffer:2];
    for (int i = 0; i < 3; i++)
        [ring acquireBuffer];
    uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    TEST_CHECK([ring acquireBufferWithTimeout:0.1] == -1, "a wait without an event");
    TEST_CHECK(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start >= 80000000ull, "the wait was short");
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_global_queue(0, 0), ^{
        [QDRIRing noteBufferIdleForOwner:&owner_a uid:42 index:2];
    });
    TEST_CHECK([ring acquireBufferWithTimeout:5] == 2, "the event did not end the wait");
    [ring invalidate];
    TEST_CHECK(![QDRIRing noteBufferIdleForOwner:&owner_a uid:42 index:0], "an invalid ring takes events");
    return EXIT_SUCCESS;
}

static int
test_sizes_and_resize(void)
{
    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:100 height:60 bufferCount:3 tightlyPacked:NO];
    TEST_CHECK(ring != nil, "ring");
    TEST_CHECK(ring.windowWidth == 100 && ring.windowHeight == 60, "the window starts with the size of the ring");
    TEST_CHECK(!ring.needsGeometry, "a new ring knows its size");

    ring.uid = 42;
    TEST_CHECK([QDRIRing noteWindowSizeForOwner:&owner_a uid:42 width:200 height:120], "event");
    TEST_CHECK(ring.windowWidth == 200 && ring.windowHeight == 120 && ring.eventCount == 1, "size from the event");
    TEST_CHECK(![ring takeGeometryWanted], "an event with a size asks for nothing");

    /* An event without a size asks for the geometry once. */
    TEST_CHECK([QDRIRing noteWindowSizeForOwner:&owner_a uid:42 width:0 height:0], "event without size");
    TEST_CHECK(ring.needsGeometry, "no size");
    TEST_CHECK(ring.needsGeometry, "needsGeometry changes nothing");
    TEST_CHECK([ring takeGeometryWanted] && ![ring takeGeometryWanted], "the geometry is asked once");

    /* An event that no ring takes makes every ring ask once. */
    TEST_CHECK(![QDRIRing noteWindowSizeForOwner:&owner_a uid:99 width:5 height:5], "event of no ring");
    TEST_CHECK(ring.needsGeometry, "a lost event needs the geometry");
    [ring setWindowWidth:200 height:120];
    TEST_CHECK(!ring.needsGeometry && ![ring takeGeometryWanted], "the answer ends the question");

    /* A resize replaces the surfaces and the uid.  The events of the old uid still reach the ring. */
    uint64_t generation = ring.generation;
    IOSurfaceRef old_surface = [ring surfaceAtIndex:0];
    TEST_CHECK([ring acquireBuffer] == 0, "buffer");
    TEST_CHECK([ring resizeSurfacesToWidth:200 height:120], "resize");
    TEST_CHECK(ring.width == 200 && ring.height == 120 && ring.generation != generation, "size after the resize");
    TEST_CHECK([ring surfaceAtIndex:0] != old_surface && IOSurfaceGetWidth([ring surfaceAtIndex:0]) == 200, "surfaces");
    TEST_CHECK(ring.uid == 0, "uid after the resize");
    TEST_CHECK([ring acquireBuffer] == 0, "buffers are free after the resize");
    TEST_CHECK([QDRIRing noteWindowSizeForOwner:&owner_a uid:42 width:210 height:130], "the old uid is still known");
    ring.uid = 43;
    TEST_CHECK([QDRIRing noteWindowSizeForOwner:&owner_a uid:43 width:220 height:140], "the new uid");
    TEST_CHECK(![QDRIRing noteBufferIdleForOwner:&owner_a uid:42 index:0],
               "idle events of the old uid are not for the ring");
    TEST_CHECK(![ring resizeSurfacesToWidth:0 height:10], "a resize to 0");
    [ring invalidate];
    return EXIT_SUCCESS;
}

static int
test_registration(void)
{
    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:64 height:48 bufferCount:3 tightlyPacked:NO];
    NSError *error = nil;
    QDRICookie cookie;

    TEST_CHECK([ring registerSurfacesWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error],
               "register: %s", error.description.UTF8String);
    NSArray<IOSurface *> *fetched = [test_registry() fetchIOSurfacesForCookie:cookie timeout:10 error:&error];
    TEST_CHECK(fetched.count == 3, "fetch: %s", error.description.UTF8String);
    for (NSUInteger i = 0; i < 3; i++)
        TEST_CHECK(IOSurfaceGetID((__bridge IOSurfaceRef)fetched[i]) == IOSurfaceGetID([ring surfaceAtIndex:i]),
                   "surface %lu is another surface", (unsigned long)i);
    [ring invalidate];
    return EXIT_SUCCESS;
}

static BOOL
wait_for_state(QDRIRing *ring, QDRIRingRegistrationState state, NSTimeInterval seconds)
{
    uint64_t end = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + (uint64_t)(seconds * 1e9);

    while (ring.registrationState != state && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) < end)
        usleep(1000);
    return ring.registrationState == state;
}

/* A client that holds a lock must be able to register without waiting.  The call returns at once, and a registry that
 * does not answer ends the registration with a timeout. */
static int
test_registration_does_not_block(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@(test_service_name())];
    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:64 height:48 bufferCount:3 tightlyPacked:NO];
    NSError *error = nil;
    QDRICookie cookie;

    /* The answer comes, and the cookie fetches the surfaces. */
    [ring beginRegistrationHosted:NO registry:registry timeout:10];
    TEST_CHECK(wait_for_state(ring, QDRIRingRegistrationReady, 5), "no answer");
    TEST_CHECK([ring takeRegistrationCookie:&cookie error:&error], "take: %s", error.description.UTF8String);
    TEST_CHECK(ring.registrationState == QDRIRingRegistrationNone, "the result stays after the take");
    TEST_CHECK([registry fetchIOSurfacesForCookie:cookie timeout:10 error:&error].count == 3, "fetch: %s",
               error.description.UTF8String);

    /* A cookie that the server did not take goes from the registry. */
    [ring beginRegistrationHosted:NO registry:registry timeout:10];
    TEST_CHECK(wait_for_state(ring, QDRIRingRegistrationReady, 5), "no second answer");
    TEST_CHECK([ring takeRegistrationCookie:&cookie error:&error], "second take");
    [ring discardCookie:cookie];
    [NSThread sleepForTimeInterval:0.3];
    error = nil;
    TEST_CHECK([registry fetchObjectForCookie:cookie timeout:10 error:&error] == NULL, "a discarded cookie is here");
    TEST_CHECK([error.domain isEqualToString:QDRIRegistryErrorDomain] && error.code == QDRIRegistryErrorUnknownCookie,
               "discarded cookie: %s", error.description.UTF8String);

    /* A daemon that does not answer.  The call returns at once, and the wait ends with a timeout. */
    pid_t daemon = registry.connectionProcessIdentifier;
    TEST_CHECK(daemon > 1, "no daemon");
    kill(daemon, SIGSTOP);

    uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    [ring beginRegistrationHosted:NO registry:registry timeout:0.5];
    uint64_t took = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start;
    TEST_CHECK(took < 100000000ull, "the call waited %llu ms", took / 1000000);
    TEST_CHECK(ring.registrationState == QDRIRingRegistrationPending, "not pending");
    BOOL failed = wait_for_state(ring, QDRIRingRegistrationFailed, 5);
    TEST_CHECK(failed, "no timeout");
    TEST_CHECK(![ring takeRegistrationCookie:&cookie error:&error] && error.code == QDRIRegistryErrorTimedOut,
               "timeout: %s", error.description.UTF8String);

    /* A registration that the client abandons while it is pending leaves nothing behind when the answer comes. */
    [ring beginRegistrationHosted:NO registry:registry timeout:10];
    [ring abandonRegistration];
    TEST_CHECK(ring.registrationState == QDRIRingRegistrationNone, "abandoned registration");
    kill(daemon, SIGCONT);
    [NSThread sleepForTimeInterval:0.5];
    TEST_CHECK(ring.registrationState == QDRIRingRegistrationNone, "the late answer came back to life");
    TEST_CHECK([registry backoffAllowsRequestAtTime:0], "the late answer did not open the latch");
    [ring invalidate];
    return EXIT_SUCCESS;
}

static int
test_hosted(void)
{
    if (!QDRILayerHost.supported) {
        printf("SKIP: hosted ring, this system cannot host layers\n");
        return EXIT_SUCCESS;
    }

    QDRIRing *ring = [[QDRIRing alloc] initWithOwner:&owner_a width:128 height:96 bufferCount:3 tightlyPacked:YES];
    NSError *error = nil;
    QDRICookie cookie;

    if (![ring hostLayerWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error]) {
        printf("SKIP: hosted ring, no layer without a window server session: %s\n", error.description.UTF8String);
        return EXIT_SUCCESS;
    }
    TEST_CHECK(ring.hosted, "the ring is not hosted");
    TEST_CHECK(![ring hostLayerWithRegistry:test_registry() timeout:10 cookie:&cookie error:&error], "two layers");

    /* The host side takes the layer. */
    QDRIHostedLayer *hosted = [test_registry() fetchHostedLayerForCookie:cookie timeout:10 error:&error];
    TEST_CHECK(hosted != nil, "hosted layer: %s", error.description.UTF8String);

    ring.uid = 7;
    [ring noteDisplay:CGMainDisplayID() scale:2];
    /* Nobody shows the layer, so the window server can hold the drawables, and a present then starts no copy.  The
     * buffer is free again at once.  The copies that start end the busy state of their buffers. */
    int started = 0;
    for (int i = 0; i < 9; i++) {
        NSInteger index = [ring acquireBufferWithTimeout:5];
        TEST_CHECK(index >= 0, "no buffer came free: the copies end the busy state (frame %d)", i);
        if ([ring presentHostedBuffer:(NSUInteger)index])
            started++;
        else
            [NSThread sleepForTimeInterval:0.02];
    }
    TEST_CHECK(started >= 2, "only %d presents started", started);
    TEST_CHECK([ring resizeSurfacesToWidth:160 height:100] && ring.hosted && ring.uid == 7,
               "a hosted ring keeps its uid");
    NSInteger index = [ring acquireBufferWithTimeout:5];
    TEST_CHECK(index >= 0, "no buffer after the resize");
    [ring presentHostedBuffer:(NSUInteger)index];
    TEST_CHECK([QDRIRing noteWindowSizeForOwner:&owner_a uid:7 width:300 height:200], "size event");
    TEST_CHECK(hosted.valid, "the host side died while the client lives");

    [ring invalidate];
    return EXIT_SUCCESS;
}

int
main(int argc, const char *argv[])
{
    @autoreleasepool {
        struct {
            const char *name;
            int (*run)(void);
        } tests[] = {
            {"surfaces", test_surfaces},
            {"buffers", test_buffers},
            {"sizes and resize", test_sizes_and_resize},
            {"registration", test_registration},
            {"registration does not block", test_registration_does_not_block},
            {"hosted ring", test_hosted},
        };
        for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
            int status = tests[i].run();
            printf("%s: %s\n", status == EXIT_SUCCESS ? "PASS" : "FAIL", tests[i].name);
            if (status != EXIT_SUCCESS)
                return status;
        }
        return EXIT_SUCCESS;
    }
}
