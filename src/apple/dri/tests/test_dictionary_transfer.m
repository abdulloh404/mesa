/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_dictionary_transfer.m
 *
 * Validates that an xpc_dictionary registered in one process round-trips byte-for-byte to a fetch made from another
 * process, covering the common XPC primitive types (string / uint64 / bool / data).
 *
 * Run modes:
 *   register side (default): build a dictionary with known fields, register it, spawn a `--fetch` child with the
 *                            cookie, and propagate the child's exit status.
 *   fetch side (--fetch UUID): fetch the value, validate every field matches the expected payload, and exit 0/1.
 */

#import "test_common.h"
#import <xpc/xpc.h>

static const char     *kStringValue   = "QuartzDRI-dictionary-transfer";
static const uint64_t  kUint64Value   = 0xDEADBEEFCAFEBABEULL;
static const bool      kBoolValue     = true;
static const uint8_t   kDataValue[]   = {0x00, 0x01, 0x7f, 0x80, 0xff, 0xa5, 0x5a, 0x42};

#define KEY_STRING  "magic-string"
#define KEY_UINT64  "magic-uint64"
#define KEY_BOOL    "magic-bool"
#define KEY_DATA    "magic-data"

static int
run_register_side(void)
{
    xpc_object_t dict = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(dict, KEY_STRING, kStringValue);
    xpc_dictionary_set_uint64(dict, KEY_UINT64, kUint64Value);
    xpc_dictionary_set_bool(dict, KEY_BOOL, kBoolValue);
    xpc_dictionary_set_data(dict, KEY_DATA, kDataValue, sizeof(kDataValue));

    NSError *error = nil;
    NSUUID *cookie = test_sync_register(dict, &error);
    if (cookie == nil) {
        fprintf(stderr, "register: failed: %s\n", error.localizedDescription.UTF8String ?: "(no description)");
        return EXIT_FAILURE;
    }
    fprintf(stdout, "register: cookie=%s\n", cookie.UUIDString.UTF8String);

    int child_status = test_spawn_fetch_child(cookie);
    if (child_status != 0) {
        fprintf(stderr, "register: child fetch returned %d\n", child_status);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int
run_fetch_side(NSUUID *cookie)
{
    NSError *error = nil;
    xpc_object_t fetched = test_sync_fetch(cookie, &error);
    if (fetched == NULL) {
        fprintf(stderr, "fetch: failed: %s\n", error.localizedDescription.UTF8String ?: "(no description)");
        return EXIT_FAILURE;
    }
    if (xpc_get_type(fetched) != XPC_TYPE_DICTIONARY) {
        fprintf(stderr, "fetch: expected XPC_TYPE_DICTIONARY, got something else\n");
        return EXIT_FAILURE;
    }

    const char *got_string = xpc_dictionary_get_string(fetched, KEY_STRING);
    if (got_string == NULL || strcmp(got_string, kStringValue) != 0) {
        fprintf(stderr, "fetch: %s mismatch (got '%s', want '%s')\n",
                KEY_STRING, got_string ?: "(null)", kStringValue);
        return EXIT_FAILURE;
    }

    uint64_t got_uint64 = xpc_dictionary_get_uint64(fetched, KEY_UINT64);
    if (got_uint64 != kUint64Value) {
        fprintf(stderr, "fetch: %s mismatch (got 0x%llx, want 0x%llx)\n",
                KEY_UINT64, (unsigned long long)got_uint64, (unsigned long long)kUint64Value);
        return EXIT_FAILURE;
    }

    bool got_bool = xpc_dictionary_get_bool(fetched, KEY_BOOL);
    if (got_bool != kBoolValue) {
        fprintf(stderr, "fetch: %s mismatch (got %d, want %d)\n", KEY_BOOL, got_bool, kBoolValue);
        return EXIT_FAILURE;
    }

    size_t got_data_len = 0;
    const void *got_data = xpc_dictionary_get_data(fetched, KEY_DATA, &got_data_len);
    if (got_data == NULL || got_data_len != sizeof(kDataValue) ||
        memcmp(got_data, kDataValue, sizeof(kDataValue)) != 0) {
        fprintf(stderr, "fetch: %s mismatch (len=%zu, want=%zu)\n", KEY_DATA, got_data_len, sizeof(kDataValue));
        return EXIT_FAILURE;
    }

    fprintf(stdout, "fetch: all fields match\n");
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
