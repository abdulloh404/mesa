/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_iosurface_translation.m
 *
 * Validates the translation of IOSurfaces (QDRIRegistry (IOSurface)): the surfaces of a swap chain registered in one
 * process and fetched in another.  The fetching process checks every surface and that it sees the pixels of the
 * registrant, then writes a marker into each surface.  The registrant checks the markers afterwards, which shows that
 * both processes map the same surface and not a copy.  Objects that are no arrays of surfaces fail with a typed error.
 *
 * Run modes:
 *   register side (default): create the surfaces, register the array, spawn a `--fetch` child, check the markers.
 *   fetch side (--fetch UUID): fetch the array, look up the surfaces, verify the pixels, write the markers.
 */

#import "test_common.h"
#import <IOSurface/IOSurface.h>
#import <IOSurface/IOSurfaceObjC.h>

#define BUFFER_COUNT   3
#define WIDTH          64
#define HEIGHT         48
#define PIXEL_BYTES    4
#define MARKER         0xEE

/* Distinct per buffer, so a swapped or duplicated surface shows. */
static uint8_t
fill_byte(size_t index)
{
    return (uint8_t)(0x10 * (index + 1));
}

static IOSurfaceRef _Nullable
create_surface(void)
{
    NSDictionary *properties = @{
        (id)kIOSurfaceWidth : @(WIDTH),
        (id)kIOSurfaceHeight : @(HEIGHT),
        (id)kIOSurfaceBytesPerElement : @(PIXEL_BYTES),
        (id)kIOSurfacePixelFormat : @((uint32_t)'BGRA'),
    };
    return IOSurfaceCreate((__bridge CFDictionaryRef)properties);
}

static int
run_register_side(void)
{
    NSMutableArray<IOSurface *> *list = [NSMutableArray array];
    IOSurfaceRef surfaces[BUFFER_COUNT] = {NULL};

    for (size_t i = 0; i < BUFFER_COUNT; i++) {
        surfaces[i] = create_surface();
        TEST_CHECK(surfaces[i] != NULL, "IOSurfaceCreate %zu", i);
        IOSurfaceLock(surfaces[i], 0, NULL);
        memset(IOSurfaceGetBaseAddress(surfaces[i]), fill_byte(i), IOSurfaceGetAllocSize(surfaces[i]));
        IOSurfaceUnlock(surfaces[i], 0, NULL);
        [list addObject:(__bridge IOSurface *)surfaces[i]];
    }

    NSError *error = nil;
    QDRICookie cookie;
    TEST_CHECK([test_registry() registerIOSurfaces:list timeout:10 cookie:&cookie error:&error],
               "register failed: %s", error.localizedDescription.UTF8String);

    int child_status = test_spawn_fetch_child(QDRICookieUUID(cookie));
    TEST_CHECK(child_status == 0, "fetch child returned %d", child_status);

    for (size_t i = 0; i < BUFFER_COUNT; i++) {
        IOSurfaceLock(surfaces[i], kIOSurfaceLockReadOnly, NULL);
        const uint8_t *base = IOSurfaceGetBaseAddress(surfaces[i]);
        uint8_t first = base[0];
        uint8_t second = base[1];
        IOSurfaceUnlock(surfaces[i], kIOSurfaceLockReadOnly, NULL);
        TEST_CHECK(first == MARKER, "surface %zu: marker missing (got 0x%02x)", i, first);
        TEST_CHECK(second == fill_byte(i), "surface %zu: pixels changed (got 0x%02x)", i, second);
    }

    /* An empty array and an object of another kind are refused with a typed error. */
    error = nil;
    TEST_CHECK(![test_registry() registerIOSurfaces:@[] timeout:10 cookie:&cookie error:&error], "empty array");
    TEST_CHECK([error.domain isEqualToString:QDRIRegistryErrorDomain] && error.code == QDRIRegistryErrorBadRequest,
               "empty array: %s", error.description.UTF8String);

    NSUUID *other = test_sync_register(xpc_string_create("not surfaces"), &error);
    TEST_CHECK(other != nil, "register of a string: %s", error.description.UTF8String);
    error = nil;
    TEST_CHECK([test_registry() fetchIOSurfacesForCookie:test_cookie_from_uuid(other) timeout:10 error:&error] == nil,
               "a string came back as surfaces");
    TEST_CHECK(error.code == QDRIRegistryErrorBadRequest, "string as surfaces: %s", error.description.UTF8String);

    for (size_t i = 0; i < BUFFER_COUNT; i++)
        CFRelease(surfaces[i]);
    printf("register: all %d surfaces shared with the child\n", BUFFER_COUNT);
    return EXIT_SUCCESS;
}

static int
run_fetch_side(NSUUID *cookie)
{
    NSError *error = nil;
    NSArray<IOSurface *> *fetched = [test_registry() fetchIOSurfacesForCookie:test_cookie_from_uuid(cookie)
                                                                      timeout:10
                                                                        error:&error];
    TEST_CHECK(fetched != nil, "fetch failed: %s", error.localizedDescription.UTF8String);
    TEST_CHECK(fetched.count == BUFFER_COUNT, "got %zu elements", (size_t)fetched.count);

    for (size_t i = 0; i < BUFFER_COUNT; i++) {
        IOSurfaceRef surface = (__bridge IOSurfaceRef)fetched[i];
        TEST_CHECK(IOSurfaceGetWidth(surface) == WIDTH && IOSurfaceGetHeight(surface) == HEIGHT, "size of %zu", i);

        IOSurfaceLock(surface, 0, NULL);
        uint8_t *base = IOSurfaceGetBaseAddress(surface);
        size_t size = IOSurfaceGetAllocSize(surface);
        BOOL match = base[0] == fill_byte(i) && base[size - 1] == fill_byte(i);
        base[0] = MARKER;
        IOSurfaceUnlock(surface, 0, NULL);
        TEST_CHECK(match, "surface %zu: pixels do not match the registrant", i);
    }

    /* The cookie served one fetch. */
    TEST_CHECK([test_registry() fetchIOSurfacesForCookie:test_cookie_from_uuid(cookie) timeout:10 error:&error] == nil,
               "a second fetch succeeded");
    printf("fetch: %d surfaces verified\n", BUFFER_COUNT);
    return EXIT_SUCCESS;
}

int
main(int argc, const char *argv[])
{
    @autoreleasepool {
        NSUUID *cookie = test_parse_fetch_cookie(argc, argv);
        if (cookie != nil)
            return run_fetch_side(cookie);
        return run_register_side();
    }
}
