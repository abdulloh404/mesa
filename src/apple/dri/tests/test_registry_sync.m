/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_registry_sync.m
 *
 * Checks the synchronous calls of QDRIRegistry against a private daemon: the round trip with a cookie value, the
 * timeout, and the back-off that a timeout starts.  The back-off takes its time from the test, so the test runs through
 * the whole cycle (closed, blocked, probe, closed) without a wait.
 */

#import "test_common.h"

#define SECOND 1000000000ull

static BOOL
error_is(NSError * _Nullable error, QDRIRegistryErrorCode code)
{
    return error != nil && [error.domain isEqualToString:QDRIRegistryErrorDomain] && error.code == code;
}

static int
test_cookie_values(void)
{
    uint8_t raw[16];
    for (int i = 0; i < 16; i++)
        raw[i] = (uint8_t)(0xA0 + i);

    QDRICookie a = QDRICookieMake(raw);
    QDRICookie b = QDRICookieMake(raw);
    TEST_CHECK(QDRICookieIsEqual(a, b), "equal cookies differ");
    raw[15] ^= 1;
    TEST_CHECK(!QDRICookieIsEqual(a, QDRICookieMake(raw)), "different cookies are equal");
    TEST_CHECK(memcmp(QDRICookieUUID(a).UUIDString.UTF8String, "A0A1A2A3-A4A5-A6A7-A8A9-AAABACADAEAF", 36) == 0,
               "the UUID of a cookie has other bytes");
    return EXIT_SUCCESS;
}

static int
test_round_trip(void)
{
    NSError *error = nil;
    QDRICookie cookie;
    xpc_object_t value = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(value, "greeting", "sync");

    TEST_CHECK([test_registry() registerObject:value timeout:10 cookie:&cookie error:&error], "register: %s",
               error.description.UTF8String);
    xpc_object_t fetched = [test_registry() fetchObjectForCookie:cookie timeout:10 error:&error];
    TEST_CHECK(fetched != NULL, "fetch: %s", error.description.UTF8String);
    TEST_CHECK(strcmp(xpc_dictionary_get_string(fetched, "greeting"), "sync") == 0, "wrong content");

    error = nil;
    TEST_CHECK([test_registry() fetchObjectForCookie:cookie timeout:10 error:&error] == NULL, "second fetch");
    TEST_CHECK(error_is(error, QDRIRegistryErrorUnknownCookie), "second fetch: %s", error.description.UTF8String);
    return EXIT_SUCCESS;
}

/* A refusal is an answer: it does not start the back-off. */
static int
test_refusal_keeps_the_latch_closed(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@(test_service_name())];
    NSError *error = nil;

    for (int i = 0; i < 3; i++) {
        error = nil;
        TEST_CHECK([registry fetchObjectForCookie:test_cookie_from_uuid([NSUUID UUID]) timeout:10 error:&error] == NULL,
                   "random cookie");
        TEST_CHECK(error_is(error, QDRIRegistryErrorUnknownCookie), "fetch %d: %s", i, error.description.UTF8String);
    }
    return EXIT_SUCCESS;
}

/* A timeout means that the registry is slow, not dead.  The reply that comes late opens the latch again. */
static int
test_timeout_and_late_answer(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@(test_service_name())];
    NSError *error = nil;
    QDRICookie cookie;

    /* No answer can arrive in no time. */
    TEST_CHECK(![registry registerObject:xpc_string_create("late") timeout:0 cookie:&cookie error:&error],
               "an answer came in no time");
    TEST_CHECK(error_is(error, QDRIRegistryErrorTimedOut), "timeout: %s", error.description.UTF8String);

    /* The daemon answers a moment later, and the latch is closed again.  A time of 0 is before the end of any
     * period. */
    [NSThread sleepForTimeInterval:0.5];
    TEST_CHECK([registry backoffAllowsRequestAtTime:0], "the late answer did not open the latch");

    error = nil;
    TEST_CHECK([registry registerObject:xpc_string_create("again") timeout:10 cookie:&cookie error:&error],
               "register after the late answer: %s", error.description.UTF8String);
    return EXIT_SUCCESS;
}

/* A daemon that dies fails the request that waits for it at once, not after the timeout, and the next call reaches the
 * daemon that launchd starts.  The test stops the daemon so that the request stays pending, then kills it. */
static int
test_dead_daemon_fails_pending_request(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@(test_service_name())];
    NSError *error = nil;
    QDRICookie cookie;

    TEST_CHECK([registry registerObject:xpc_string_create("wake") timeout:10 cookie:&cookie error:&error],
               "register: %s", error.description.UTF8String);
    pid_t daemon = registry.connectionProcessIdentifier;
    TEST_CHECK(daemon > 1, "no daemon process");

    __block NSError *pendingError = nil;
    __block uint64_t failedAt = 0;
    dispatch_semaphore_t failed = dispatch_semaphore_create(0);
    dispatch_queue_t queue = dispatch_queue_create("test.pending", DISPATCH_QUEUE_SERIAL);

    kill(daemon, SIGSTOP);
    [registry registerObject:xpc_string_create("pending") queue:queue completion:^(QDRICookie c, NSError *e) {
        pendingError = e;
        failedAt = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        dispatch_semaphore_signal(failed);
    }];
    TEST_CHECK(dispatch_semaphore_wait(failed, dispatch_time(DISPATCH_TIME_NOW, SECOND / 4)) != 0,
               "the stopped daemon answered");

    uint64_t killedAt = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    kill(daemon, SIGKILL);
    TEST_CHECK(dispatch_semaphore_wait(failed, dispatch_time(DISPATCH_TIME_NOW, 5 * SECOND)) == 0,
               "the pending request did not fail after the daemon died");
    TEST_CHECK(failedAt - killedAt < 2 * SECOND, "the request failed %llu ms after the kill",
               (failedAt - killedAt) / 1000000);
    TEST_CHECK(error_is(pendingError, QDRIRegistryErrorTransport) ||
                   error_is(pendingError, QDRIRegistryErrorUnavailable),
               "pending request: %s", pendingError.description.UTF8String);

    /* The same client works again: launchd starts the daemon on the next request. */
    error = nil;
    TEST_CHECK([registry registerObject:xpc_string_create("after") timeout:10 cookie:&cookie error:&error],
               "register after the death: %s", error.description.UTF8String);
    TEST_CHECK(registry.connectionProcessIdentifier != daemon, "the same daemon answered");
    return EXIT_SUCCESS;
}

static int
test_backoff_cycle_with_a_fake_clock(void)
{
    QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@"com.mesa.test.no-such-daemon"];
    uint64_t period = QDRIRegistry.backoffPeriodNanoseconds;
    uint64_t now = 100 * SECOND;

    /* A closed latch lets every caller ask, and an answer keeps it closed. */
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "closed 1");
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "closed 2");
    [registry backoffNoteAnswer];
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "closed after an answer");

    /* After a failure no caller asks for the period. */
    [registry backoffNoteFailureAtTime:now];
    TEST_CHECK(![registry backoffAllowsRequestAtTime:now], "blocked at once");
    TEST_CHECK(![registry backoffAllowsRequestAtTime:now + period - 1], "blocked up to the period");

    /* The first caller after the period probes.  The others wait for its result. */
    now += period;
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "no probe");
    TEST_CHECK(![registry backoffAllowsRequestAtTime:now], "a second probe");

    /* A failed probe starts the period again, and the period doubles with each failure in a row up to the maximum. */
    uint64_t maximum = QDRIRegistry.backoffMaximumPeriodNanoseconds;
    uint64_t expected = period;

    for (int failure = 0; failure < 6; failure++) {
        expected = MIN(expected * 2, maximum);
        [registry backoffNoteFailureAtTime:now];
        TEST_CHECK(![registry backoffAllowsRequestAtTime:now + SECOND], "blocked after a failed probe");
        TEST_CHECK(![registry backoffAllowsRequestAtTime:now + expected - 1], "blocked up to the period %d", failure);
        now += expected;
        TEST_CHECK([registry backoffAllowsRequestAtTime:now], "no probe after the period %d", failure);
    }
    TEST_CHECK(expected == maximum, "the period reached %llu", expected);

    /* A probe that gets an answer closes the latch and resets the period. */
    [registry backoffNoteAnswer];
    [registry backoffNoteFailureAtTime:now];
    TEST_CHECK(![registry backoffAllowsRequestAtTime:now + period - 1], "blocked after the reset");
    now += period;
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "the first period after the reset is the shortest");
    [registry backoffNoteAnswer];
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "closed after the probe");
    TEST_CHECK([registry backoffAllowsRequestAtTime:now], "still closed");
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
            {"cookie values", test_cookie_values},
            {"round trip", test_round_trip},
            {"a refusal keeps the latch closed", test_refusal_keeps_the_latch_closed},
            {"timeout and late answer", test_timeout_and_late_answer},
            {"back-off cycle", test_backoff_cycle_with_a_fake_clock},
            {"a dead daemon fails the pending request", test_dead_daemon_fails_pending_request},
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
