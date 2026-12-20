/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_ttl_expiry.m
 *
 * Validates that an entry expires.  run-with-agent.sh starts the daemon with a TTL of 2 seconds for this test.  A fetch
 * before the TTL succeeds.  A fetch after it fails with QDRIRegistryErrorUnknownCookie, even when the daemon has
 * not swept the entry yet.
 */

#import "test_common.h"

#define TEST_TTL_SECONDS  2

int
main(void)
{
    @autoreleasepool {
        NSError *error = nil;
        xpc_object_t value = xpc_string_create("expires");

        NSUUID *fresh = test_sync_register(value, &error);
        TEST_CHECK(fresh != nil, "register failed: %s", error.localizedDescription.UTF8String);
        NSUUID *stale = test_sync_register(value, &error);
        TEST_CHECK(stale != nil, "register failed: %s", error.localizedDescription.UTF8String);

        TEST_CHECK(test_sync_fetch(fresh, &error) != NULL, "fetch before the TTL failed: %s",
                   error.localizedDescription.UTF8String);

        [NSThread sleepForTimeInterval:TEST_TTL_SECONDS + 1];

        error = nil;
        TEST_CHECK(test_sync_fetch(stale, &error) == NULL, "fetch after the TTL succeeded");
        TEST_CHECK([error.domain isEqualToString:QDRIRegistryErrorDomain] &&
                   error.code == QDRIRegistryErrorUnknownCookie, "wrong error: %s", error.description.UTF8String);
        printf("expired entry is gone\n");
        return EXIT_SUCCESS;
    }
}
