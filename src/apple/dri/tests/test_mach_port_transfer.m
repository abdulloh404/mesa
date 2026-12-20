/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_mach_port_transfer.m
 *
 * Validates that mach send rights survive an QDRIRegistry round-trip by registering an xpc_endpoint_t in the
 * parent and using the fetched copy from the child to open a real XPC connection back to the parent.
 *
 * Flow:
 *   1. Register-side (parent) creates an anonymous xpc listener, captures its endpoint, and registers it.
 *   2. Parent spawns itself as `--fetch <cookie>`.
 *   3. Fetch-side (child) retrieves the endpoint, opens a connection from it, and sends a known dictionary message
 *      via send_message_with_reply_sync.
 *   4. Parent's per-peer event handler validates the message contents, sends an ack reply, and signals a semaphore.
 *   5. Child's sync send returns with the ack; child exits 0.
 *   6. Parent waits for both the message-received semaphore and the child's exit, then reports.
 *
 * Successful end-to-end transfer means:
 *   - the endpoint xpc_object_t (which carries a mach send right) was preserved by the registry,
 *   - the fetched endpoint can be turned back into a working connection, and
 *   - both directions of the connection actually carry traffic.
 */

#import "test_common.h"
#import <xpc/xpc.h>

#define KEY_MAGIC     "magic"
#define KEY_ACK       "ack"
#define MAGIC_VALUE   "QuartzDRI-mach-port-transfer"
#define WAIT_TIMEOUT  (10 * NSEC_PER_SEC)

static int
run_register_side(void)
{
    dispatch_semaphore_t got_message = dispatch_semaphore_create(0);
    __block bool message_valid = false;

    dispatch_queue_t listener_queue = dispatch_queue_create("QuartzDRI.test.listener",
                                                           DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    xpc_connection_t listener = xpc_connection_create(NULL, listener_queue);
    xpc_connection_set_event_handler(listener, ^(xpc_object_t event) {
        if (xpc_get_type(event) != XPC_TYPE_CONNECTION)
            return;
        xpc_connection_t peer = (xpc_connection_t)event;
        xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
            if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
                return;
            const char *magic = xpc_dictionary_get_string(msg, KEY_MAGIC);
            if (magic != NULL && strcmp(magic, MAGIC_VALUE) == 0) {
                message_valid = true;
                xpc_object_t reply = xpc_dictionary_create_reply(msg);
                if (reply != NULL) {
                    xpc_dictionary_set_bool(reply, KEY_ACK, true);
                    xpc_connection_send_message(peer, reply);
                }
                dispatch_semaphore_signal(got_message);
            }
        });
        xpc_connection_activate(peer);
    });
    xpc_connection_activate(listener);

    xpc_endpoint_t endpoint = xpc_endpoint_create(listener);

    NSError *error = nil;
    NSUUID *cookie = test_sync_register(endpoint, &error);
    if (cookie == nil) {
        fprintf(stderr, "register: failed: %s\n", error.localizedDescription.UTF8String ?: "(no description)");
        return EXIT_FAILURE;
    }
    fprintf(stdout, "register: cookie=%s, awaiting child\n", cookie.UUIDString.UTF8String);

    int child_status = test_spawn_fetch_child(cookie);

    long timed_out = dispatch_semaphore_wait(got_message, dispatch_time(DISPATCH_TIME_NOW, WAIT_TIMEOUT));
    if (timed_out != 0) {
        fprintf(stderr, "register: timed out waiting for message from child\n");
        return EXIT_FAILURE;
    }
    if (!message_valid) {
        fprintf(stderr, "register: child sent a message but the magic field did not match\n");
        return EXIT_FAILURE;
    }
    if (child_status != 0) {
        fprintf(stderr, "register: child fetch returned %d\n", child_status);
        return EXIT_FAILURE;
    }
    fprintf(stdout, "register: round-trip succeeded\n");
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
    if (xpc_get_type(fetched) != XPC_TYPE_ENDPOINT) {
        fprintf(stderr, "fetch: expected XPC_TYPE_ENDPOINT, got something else\n");
        return EXIT_FAILURE;
    }

    dispatch_queue_t conn_queue = dispatch_queue_create("QuartzDRI.test.fetcher",
                                                        DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    xpc_connection_t conn = xpc_connection_create_from_endpoint((xpc_endpoint_t)fetched);
    xpc_connection_set_target_queue(conn, conn_queue);
    xpc_connection_set_event_handler(conn, ^(xpc_object_t event) {
        if (xpc_get_type(event) == XPC_TYPE_ERROR) {
            const char *desc = xpc_dictionary_get_string(event, XPC_ERROR_KEY_DESCRIPTION);
            fprintf(stderr, "fetch: connection event: %s\n", desc ?: "(none)");
        }
    });
    xpc_connection_activate(conn);

    xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(msg, KEY_MAGIC, MAGIC_VALUE);

    xpc_object_t reply = xpc_connection_send_message_with_reply_sync(conn, msg);
    if (reply == NULL || xpc_get_type(reply) != XPC_TYPE_DICTIONARY) {
        fprintf(stderr, "fetch: did not receive a dictionary reply\n");
        return EXIT_FAILURE;
    }
    if (!xpc_dictionary_get_bool(reply, KEY_ACK)) {
        fprintf(stderr, "fetch: reply missing ack=true\n");
        return EXIT_FAILURE;
    }

    fprintf(stdout, "fetch: ack received\n");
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
