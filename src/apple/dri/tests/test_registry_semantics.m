/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_registry_semantics.m
 *
 * Checks the rules of the registry in one process against a private daemon: single use, unknown cookies, the payload
 * limits, the per-peer entry cap, a large payload, malformed raw requests, the death of a registrant, and the error a
 * client reports when no daemon exists.  The death test starts a child with `--register-and-exit`.
 */

#import "test_common.h"
#import <QuartzDRI/QDRIRegistryProtocol.h>

#define LARGE_PAYLOAD_BYTES  (QDRI_REGISTRY_MAX_DATA_LENGTH)

static BOOL
error_is(NSError * _Nullable error, QDRIRegistryErrorCode code)
{
    return error != nil && [error.domain isEqualToString:QDRIRegistryErrorDomain] && error.code == code;
}

static xpc_object_t
array_of_strings(size_t count)
{
    xpc_object_t array = xpc_array_create(NULL, 0);
    for (size_t i = 0; i < count; i++)
        xpc_array_set_string(array, XPC_ARRAY_APPEND, "element");
    return array;
}

static int
test_single_use_and_unknown_cookie(void)
{
    NSError *error = nil;
    xpc_object_t value = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(value, "key", "value");

    NSUUID *cookie = test_sync_register(value, &error);
    TEST_CHECK(cookie != nil, "register: %s", error.description.UTF8String);
    TEST_CHECK(test_sync_fetch(cookie, &error) != NULL, "first fetch: %s", error.description.UTF8String);

    error = nil;
    TEST_CHECK(test_sync_fetch(cookie, &error) == NULL, "second fetch succeeded");
    TEST_CHECK(error_is(error, QDRIRegistryErrorUnknownCookie), "second fetch: %s", error.description.UTF8String);

    error = nil;
    TEST_CHECK(test_sync_fetch([NSUUID UUID], &error) == NULL, "random cookie succeeded");
    TEST_CHECK(error_is(error, QDRIRegistryErrorUnknownCookie), "random cookie: %s", error.description.UTF8String);
    return EXIT_SUCCESS;
}

static int
test_payload_limits(void)
{
    NSError *error = nil;

    NSUUID *cookie = test_sync_register(array_of_strings(QDRI_REGISTRY_MAX_ARRAY_COUNT), &error);
    TEST_CHECK(cookie != nil, "largest array: %s", error.description.UTF8String);
    xpc_object_t fetched = test_sync_fetch(cookie, &error);
    TEST_CHECK(fetched != NULL && xpc_array_get_count(fetched) == QDRI_REGISTRY_MAX_ARRAY_COUNT,
               "array round trip");

    error = nil;
    TEST_CHECK(test_sync_register(array_of_strings(QDRI_REGISTRY_MAX_ARRAY_COUNT + 1), &error) == nil,
               "oversized array accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTooLarge), "oversized array: %s", error.description.UTF8String);

    error = nil;
    TEST_CHECK(test_sync_register(array_of_strings(0), &error) == nil, "empty array accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorBadRequest), "empty array: %s", error.description.UTF8String);

    xpc_object_t dictionary = xpc_dictionary_create(NULL, NULL, 0);
    for (size_t i = 0; i <= QDRI_REGISTRY_MAX_DICTIONARY_COUNT; i++) {
        char key[16];
        snprintf(key, sizeof(key), "k%zu", i);
        xpc_dictionary_set_bool(dictionary, key, true);
    }
    error = nil;
    TEST_CHECK(test_sync_register(dictionary, &error) == nil, "oversized dictionary accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTooLarge), "oversized dictionary: %s",
               error.description.UTF8String);

    /* The containers below the top level have limits too. */
    xpc_object_t wide = array_of_strings(QDRI_REGISTRY_MAX_ARRAY_COUNT + 1);
    xpc_object_t parent = xpc_array_create(&wide, 1);
    error = nil;
    TEST_CHECK(test_sync_register(parent, &error) == nil, "oversized nested array accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTooLarge), "nested array: %s", error.description.UTF8String);

    xpc_object_t deep = xpc_string_create("leaf");
    for (int i = 0; i < 8; i++)
        deep = xpc_array_create(&deep, 1);
    error = nil;
    TEST_CHECK(test_sync_register(deep, &error) == nil, "deeply nested array accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTooLarge), "deep array: %s", error.description.UTF8String);

    uint8_t *bytes = malloc(LARGE_PAYLOAD_BYTES + 1);
    TEST_CHECK(bytes != NULL, "malloc");
    for (size_t i = 0; i < LARGE_PAYLOAD_BYTES + 1; i++)
        bytes[i] = (uint8_t)(i * 31 + 7);

    xpc_object_t largest = xpc_data_create(bytes, LARGE_PAYLOAD_BYTES);
    cookie = test_sync_register(largest, &error);
    TEST_CHECK(cookie != nil, "largest data: %s", error.description.UTF8String);
    fetched = test_sync_fetch(cookie, &error);
    TEST_CHECK(fetched != NULL, "largest data fetch: %s", error.description.UTF8String);
    TEST_CHECK(xpc_data_get_length(fetched) == LARGE_PAYLOAD_BYTES &&
               memcmp(xpc_data_get_bytes_ptr(fetched), bytes, LARGE_PAYLOAD_BYTES) == 0, "large data differs");

    error = nil;
    xpc_object_t too_large = xpc_data_create(bytes, LARGE_PAYLOAD_BYTES + 1);
    TEST_CHECK(test_sync_register(too_large, &error) == nil, "oversized data accepted");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTooLarge), "oversized data: %s", error.description.UTF8String);
    free(bytes);
    return EXIT_SUCCESS;
}

static int
test_per_peer_cap(void)
{
    NSError *error = nil;
    NSMutableArray<NSUUID *> *cookies = [NSMutableArray new];
    xpc_object_t value = xpc_string_create("cap");

    for (size_t i = 0; i < QDRI_REGISTRY_MAX_ENTRIES_PER_PEER; i++) {
        NSUUID *cookie = test_sync_register(value, &error);
        TEST_CHECK(cookie != nil, "register %zu: %s", i, error.description.UTF8String);
        [cookies addObject:cookie];
    }
    error = nil;
    TEST_CHECK(test_sync_register(value, &error) == nil, "register past the cap succeeded");
    TEST_CHECK(error_is(error, QDRIRegistryErrorLimitExceeded), "past the cap: %s", error.description.UTF8String);

    TEST_CHECK(test_sync_fetch(cookies[0], &error) != NULL, "fetch frees a slot: %s", error.description.UTF8String);
    NSUUID *again = test_sync_register(value, &error);
    TEST_CHECK(again != nil, "register after a fetch: %s", error.description.UTF8String);
    [cookies addObject:again];

    for (NSUInteger i = 1; i < cookies.count; i++)
        TEST_CHECK(test_sync_fetch(cookies[i], &error) != NULL, "drain %lu", (unsigned long)i);
    return EXIT_SUCCESS;
}

/* Send a raw request and expect a refusal.  Stores the code of the decoded service error in *out_code. */
static int
raw_request_error_code(xpc_connection_t connection, xpc_object_t request, long *out_code)
{
    xpc_object_t reply = xpc_connection_send_message_with_reply_sync(connection, request);
    TEST_CHECK(xpc_get_type(reply) == XPC_TYPE_DICTIONARY, "reply is not a dictionary");
    TEST_CHECK(!xpc_dictionary_get_bool(reply, QDRI_REGISTRY_KEY_OK), "request was accepted");
    xpc_object_t archived = xpc_dictionary_get_value(reply, QDRI_REGISTRY_KEY_ERROR);
    TEST_CHECK(archived != NULL && xpc_get_type(archived) == XPC_TYPE_DATA, "reply has no error");
    NSData *data = [NSData dataWithBytes:xpc_data_get_bytes_ptr(archived) length:xpc_data_get_length(archived)];
    NSError *decoded = [NSKeyedUnarchiver unarchivedObjectOfClass:[NSError class] fromData:data error:NULL];
    TEST_CHECK(decoded != nil && [decoded.domain isEqualToString:QDRIRegistryErrorDomain],
               "error does not decode");
    *out_code = decoded.code;
    return EXIT_SUCCESS;
}

static xpc_object_t
raw_request(const char *op)
{
    xpc_object_t request = xpc_dictionary_create(NULL, NULL, 0);
    if (op != NULL)
        xpc_dictionary_set_string(request, QDRI_REGISTRY_KEY_OP, op);
    return request;
}

static xpc_object_t
raw_request_with_version(const char *op)
{
    xpc_object_t request = raw_request(op);
    xpc_dictionary_set_uint64(request, "version", 1);
    return request;
}

static int
test_malformed_requests(void)
{
    dispatch_queue_t queue = dispatch_queue_create("QuartzDRI.test.raw", DISPATCH_QUEUE_SERIAL);
    xpc_connection_t connection = xpc_connection_create_mach_service(test_service_name(), queue, 0);
    xpc_connection_set_event_handler(connection, ^(xpc_object_t event) {});
    xpc_connection_activate(connection);

    struct {
        const char *what;
        xpc_object_t request;
        QDRIRegistryErrorCode expected;
    } cases[] = {
        {"missing op", raw_request(NULL), QDRIRegistryErrorBadRequest},
        {"unknown op", raw_request("frobnicate"), QDRIRegistryErrorBadRequest},
        {"register without token", raw_request(QDRI_REGISTRY_OP_REGISTER), QDRIRegistryErrorBadRequest},
        {"fetch without cookie", raw_request(QDRI_REGISTRY_OP_FETCH), QDRIRegistryErrorBadRequest},
        /* The daemon ignores a "version" key, so the request fails on the missing cookie only. */
        {"fetch with a stray version key", raw_request_with_version(QDRI_REGISTRY_OP_FETCH),
         QDRIRegistryErrorBadRequest},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        long code = 0;
        int status = raw_request_error_code(connection, cases[i].request, &code);
        TEST_CHECK(status == EXIT_SUCCESS, "%s", cases[i].what);
        TEST_CHECK(code == cases[i].expected, "%s: got code %ld", cases[i].what, code);
    }
    xpc_connection_cancel(connection);
    return EXIT_SUCCESS;
}

static int
test_dead_registrant(void)
{
    NSString *output = nil;
    int status = test_run_child(@[@"--register-and-exit"], &output);
    TEST_CHECK(status == 0, "child returned %d", status);
    NSUUID *cookie = [[NSUUID alloc] initWithUUIDString:[output stringByTrimmingCharactersInSet:
                                                         [NSCharacterSet whitespaceAndNewlineCharacterSet]]];
    TEST_CHECK(cookie != nil, "child printed no cookie");

    /* The daemon learns of the exit from a Mach port death notice.  Give it a moment. */
    [NSThread sleepForTimeInterval:1.0];
    NSError *error = nil;
    TEST_CHECK(test_sync_fetch(cookie, &error) == NULL, "entry of a dead registrant was fetched");
    TEST_CHECK(error_is(error, QDRIRegistryErrorUnknownCookie), "dead registrant: %s",
               error.description.UTF8String);
    return EXIT_SUCCESS;
}

static int
test_unavailable_daemon(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc]
                                  initWithMachServiceName:@"com.mesa.test.no-such-daemon"];
    for (int attempt = 0; attempt < 2; attempt++) {
        NSError *error = nil;
        TEST_CHECK(test_sync_register_with(registry, xpc_string_create("x"), &error) == nil, "registered");
        TEST_CHECK(error_is(error, QDRIRegistryErrorUnavailable), "attempt %d: %s", attempt,
                   error.description.UTF8String);
    }
    return EXIT_SUCCESS;
}

static int
run_register_and_exit(void)
{
    NSError *error = nil;
    NSUUID *cookie = test_sync_register(xpc_string_create("orphan"), &error);
    TEST_CHECK(cookie != nil, "register: %s", error.description.UTF8String);
    printf("%s\n", cookie.UUIDString.UTF8String);
    fflush(stdout);
    return EXIT_SUCCESS;
}

int
main(int argc, const char *argv[])
{
    @autoreleasepool {
        if (argc > 1 && strcmp(argv[1], "--register-and-exit") == 0)
            return run_register_and_exit();

        struct {
            const char *name;
            int (*run)(void);
        } tests[] = {
            {"single use and unknown cookie", test_single_use_and_unknown_cookie},
            {"payload limits and large payload", test_payload_limits},
            {"per-peer entry cap", test_per_peer_cap},
            {"malformed requests", test_malformed_requests},
            {"dead registrant", test_dead_registrant},
            {"unavailable daemon", test_unavailable_daemon},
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
