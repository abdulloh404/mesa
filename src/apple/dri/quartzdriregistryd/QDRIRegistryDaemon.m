/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistryDaemon.m
 *
 * Per-user LaunchAgent (quartzdriregistryd) that hands opaque xpc_object_t instances from one process of a user to
 * another, for example from an X client to the X server.  A register call stores the object under a random NSUUID
 * cookie and returns the cookie.  A fetch call with the cookie returns the object once and removes it.
 *
 * Trust model: launchd serves the Mach service from the user's own domain, and the daemon also refuses any peer whose
 * effective uid differs from its own.  The cookie is the capability for one entry.  It has 122 random bits, works
 * once, and expires after the TTL.  The daemon never looks inside a token, apart from the size limits on its top-level
 * shape.  It logs no payload data.
 *
 * Concurrency: every listener, peer and timer callback runs on registry_queue, so the state below needs no lock.
 */

#ifndef QDRI_BUNDLE_PREFIX
#error "QDRI_BUNDLE_PREFIX must be defined at build time"
#endif

#import <QuartzDRI/QDRIRegistryErrors.h>
#import <QuartzDRI/QDRIRegistryProtocol.h>
#import <Foundation/Foundation.h>
#import <os/log.h>
#import <stdio.h>
#import <string.h>
#import <sysexits.h>
#import <time.h>
#import <unistd.h>
#import <xpc/xpc.h>

NS_ASSUME_NONNULL_BEGIN

#define DEFAULT_SERVICE_NAME  QDRI_BUNDLE_PREFIX ".QuartzDRIRegistry"
#define SWEEP_INTERVAL_SECONDS  5.0

/* One connected client.  Entries point at their registrant so that its death can drop them. */
@interface RegistryPeer : NSObject
@property (nonatomic, readonly) pid_t pid;
@property (nonatomic) NSUInteger entryCount;
@end

@implementation RegistryPeer
- (instancetype)initWithPid:(pid_t)pid
{
    self = [super init];
    _pid = pid;
    return self;
}
@end

@interface RegistryEntry : NSObject
@property (nonatomic, readonly) xpc_object_t token;
@property (nonatomic, readonly) uint64_t deadline; /* CLOCK_MONOTONIC nanoseconds */
@property (nonatomic, readonly) RegistryPeer *owner;
@end

@implementation RegistryEntry
- (instancetype)initWithToken:(xpc_object_t)token deadline:(uint64_t)deadline owner:(RegistryPeer *)owner
{
    self = [super init];
    _token = token;
    _deadline = deadline;
    _owner = owner;
    return self;
}
@end

static os_log_t log_h;
static const char *service_name = DEFAULT_SERVICE_NAME;
static uint64_t ttl_ns = QDRI_REGISTRY_TTL_SECONDS * NSEC_PER_SEC;

/* All of this state is touched only on registry_queue. */
static dispatch_queue_t registry_queue;
static NSMutableDictionary<NSUUID *, RegistryEntry *> *registry;
static BOOL sweep_pending;
/* A listener that nothing retains is invalidated, so keep it for the life of the process. */
static xpc_connection_t listener;

static uint64_t
now_ns(void)
{
    return clock_gettime_nsec_np(CLOCK_MONOTONIC);
}

/* The one place an entry leaves the registry, so the owner's count and the transaction stay in step.  launchd may
 * idle-exit the daemon only while the registry is empty. */
static RegistryEntry * _Nullable
registry_remove(NSUUID *cookie)
{
    RegistryEntry *entry = registry[cookie];
    if (entry == nil)
        return nil;
    [registry removeObjectForKey:cookie];
    entry.owner.entryCount--;
    if (registry.count == 0)
        xpc_transaction_end();
    return entry;
}

static void
schedule_sweep(void)
{
    if (sweep_pending)
        return;
    sweep_pending = YES;
    uint64_t interval = MIN((uint64_t)(SWEEP_INTERVAL_SECONDS * NSEC_PER_SEC), ttl_ns);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)interval), registry_queue, ^{
        sweep_pending = NO;
        uint64_t now = now_ns();
        for (NSUUID *cookie in registry.allKeys) {
            if (registry[cookie].deadline <= now) {
                os_log(log_h, "expired unredeemed cookie %{private}@", cookie);
                registry_remove(cookie);
            }
        }
        if (registry.count > 0)
            schedule_sweep();
    });
}

/* Store 'token' for 'owner'.  Returns the new cookie, or nil with *error set when a limit applies. */
static NSUUID * _Nullable
registry_insert(xpc_object_t token, RegistryPeer *owner, NSError * _Nullable __autoreleasing * _Nonnull error)
{
    if (registry.count >= QDRI_REGISTRY_MAX_ENTRIES ||
        owner.entryCount >= QDRI_REGISTRY_MAX_ENTRIES_PER_PEER) {
        *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorLimitExceeded
                                            description:@"too many unredeemed entries"];
        return nil;
    }

    NSUUID *cookie;
    do {
        cookie = [NSUUID UUID];
    } while (registry[cookie] != nil);

    if (registry.count == 0)
        xpc_transaction_begin();
    registry[cookie] = [[RegistryEntry alloc] initWithToken:token deadline:now_ns() + ttl_ns owner:owner];
    owner.entryCount++;
    schedule_sweep();
    return cookie;
}

/* Remove the entries of a peer that went away.  Nobody can use them for a surface that no client draws to. */
static void
registry_drop_peer(RegistryPeer *peer)
{
    for (NSUUID *cookie in registry.allKeys) {
        if (registry[cookie].owner == peer)
            registry_remove(cookie);
    }
}

/* A token nests at most this deep, and holds at most this many values in all.  A container below the top level has the
 * limits of the top level too, and all data of a token together stay under the limit of one blob.
 */
#define TOKEN_MAX_DEPTH 4
#define TOKEN_MAX_VALUES 1024

/* Return the reason to refuse a value of a token, or nil.  The function reads the shape and never the contents. */
static NSString *
value_problem(xpc_object_t value, unsigned depth, size_t *values, size_t *data_bytes)
{
    xpc_type_t type = xpc_get_type(value);
    __block NSString *problem = nil;

    if (++*values > TOKEN_MAX_VALUES)
        return @"token has too many values";

    if (type == XPC_TYPE_ARRAY) {
        if (depth >= TOKEN_MAX_DEPTH)
            return @"containers nest too deep";
        if (xpc_array_get_count(value) > QDRI_REGISTRY_MAX_ARRAY_COUNT)
            return @"array has too many elements";
        xpc_array_apply(value, ^bool(size_t index, xpc_object_t child) {
            problem = value_problem(child, depth + 1, values, data_bytes);
            return problem == nil;
        });
    } else if (type == XPC_TYPE_DICTIONARY) {
        if (depth >= TOKEN_MAX_DEPTH)
            return @"containers nest too deep";
        if (xpc_dictionary_get_count(value) > QDRI_REGISTRY_MAX_DICTIONARY_COUNT)
            return @"dictionary has too many keys";
        xpc_dictionary_apply(value, ^bool(const char *key, xpc_object_t child) {
            problem = value_problem(child, depth + 1, values, data_bytes);
            return problem == nil;
        });
    } else if (type == XPC_TYPE_DATA) {
        *data_bytes += xpc_data_get_length(value);
        if (xpc_data_get_length(value) > QDRI_REGISTRY_MAX_DATA_LENGTH ||
            *data_bytes > QDRI_REGISTRY_MAX_DATA_LENGTH)
            return @"data is too long";
    }
    return problem;
}

/* Bound the shape of a token without reading its contents. */
static BOOL
token_shape_acceptable(xpc_object_t token, NSError * _Nullable __autoreleasing * _Nonnull error)
{
    xpc_type_t type = xpc_get_type(token);
    NSString *problem = nil;
    QDRIRegistryErrorCode code = QDRIRegistryErrorTooLarge;

    if (type == XPC_TYPE_ARRAY) {
        size_t count = xpc_array_get_count(token);
        if (count == 0) {
            problem = @"empty array";
            code = QDRIRegistryErrorBadRequest;
        } else if (count > QDRI_REGISTRY_MAX_ARRAY_COUNT) {
            problem = @"array has too many elements";
        }
    } else if (type == XPC_TYPE_DICTIONARY) {
        if (xpc_dictionary_get_count(token) > QDRI_REGISTRY_MAX_DICTIONARY_COUNT)
            problem = @"dictionary has too many keys";
    } else if (type == XPC_TYPE_DATA) {
        if (xpc_data_get_length(token) > QDRI_REGISTRY_MAX_DATA_LENGTH)
            problem = @"data is too long";
    } else if (type == XPC_TYPE_ERROR) {
        problem = @"error objects cannot be stored";
        code = QDRIRegistryErrorBadRequest;
    }

    if (problem == nil) {
        size_t values = 0, data_bytes = 0;

        problem = value_problem(token, 0, &values, &data_bytes);
    }

    if (problem == nil)
        return YES;
    *error = [NSError errorWithQDRIRegistryCode:code description:problem];
    return NO;
}

/* Encode an NSError as a NSKeyedArchiver blob and stash it in the reply dictionary under
 * QDRI_REGISTRY_KEY_ERROR.  The full error round-trips (domain, code, and userInfo). */
static void
reply_set_error(xpc_object_t reply, NSError *error)
{
    xpc_dictionary_set_bool(reply, QDRI_REGISTRY_KEY_OK, false);
    NSError *encode_error = nil;
    NSData *data = [NSKeyedArchiver archivedDataWithRootObject:error
                                         requiringSecureCoding:YES
                                                         error:&encode_error];
    if (data != nil) {
        xpc_dictionary_set_data(reply, QDRI_REGISTRY_KEY_ERROR, data.bytes, data.length);
    } else {
        os_log_error(log_h, "failed to archive NSError for wire transport: %{public}@", encode_error);
    }
}

static void
reply_set_bad_request(xpc_object_t reply, NSString *description)
{
    reply_set_error(reply, [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                                      description:description]);
}

static void
handle_register(RegistryPeer *peer, xpc_object_t msg, xpc_object_t reply)
{
    xpc_object_t token = xpc_dictionary_get_value(msg, QDRI_REGISTRY_KEY_TOKEN);
    if (token == NULL) {
        reply_set_bad_request(reply, @"register request missing 'token'");
        return;
    }

    NSError *error = nil;
    NSUUID *cookie = nil;
    if (token_shape_acceptable(token, &error))
        cookie = registry_insert(token, peer, &error);
    if (cookie == nil) {
        os_log_error(log_h, "register by pid=%{public}d refused: %{public}@", (int)peer.pid, error);
        reply_set_error(reply, error);
        return;
    }

    uuid_t cookie_bytes;
    [cookie getUUIDBytes:cookie_bytes];
    xpc_dictionary_set_bool(reply, QDRI_REGISTRY_KEY_OK, true);
    xpc_dictionary_set_uuid(reply, QDRI_REGISTRY_KEY_COOKIE, cookie_bytes);

    os_log_debug(log_h, "register: cookie=%{private}@ by pid=%{public}d (registry size %{public}lu)",
                 cookie, (int)peer.pid, (unsigned long)registry.count);
}

static void
handle_fetch(RegistryPeer *peer, xpc_object_t msg, xpc_object_t reply)
{
    const uint8_t *cookie_bytes = xpc_dictionary_get_uuid(msg, QDRI_REGISTRY_KEY_COOKIE);
    if (cookie_bytes == NULL) {
        reply_set_bad_request(reply, @"fetch request missing 'cookie'");
        return;
    }

    NSUUID *cookie = [[NSUUID alloc] initWithUUIDBytes:cookie_bytes];
    RegistryEntry *entry = registry_remove(cookie);
    /* An expired entry the sweep has not reached yet counts as a miss, and the removal above still releases it. */
    if (entry == nil || entry.deadline <= now_ns()) {
        reply_set_error(reply, [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnknownCookie
                                                          description:@"unknown or expired cookie"]);
        os_log_error(log_h, "fetch by pid=%{public}d: miss", (int)peer.pid);
        return;
    }

    xpc_dictionary_set_bool(reply, QDRI_REGISTRY_KEY_OK, true);
    xpc_dictionary_set_value(reply, QDRI_REGISTRY_KEY_TOKEN, entry.token);
    os_log_debug(log_h, "fetch: cookie=%{private}@ -> hit (caller pid=%{public}d)", cookie, (int)peer.pid);
}

static void
incoming_request(RegistryPeer *peer, xpc_connection_t conn, xpc_object_t msg)
{
    if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
        return;

    /* A NULL reply means the peer does not expect one.  Fill a scratch dictionary then, so the handlers stay simple. */
    xpc_object_t reply = xpc_dictionary_create_reply(msg);
    xpc_object_t out = (reply != NULL) ? reply : xpc_dictionary_create(NULL, NULL, 0);

    const char *op = xpc_dictionary_get_string(msg, QDRI_REGISTRY_KEY_OP);
    /* The daemon ignores keys it does not know, such as the "version" key of an older client. */
    if (op == NULL) {
        reply_set_bad_request(out, @"request missing 'op'");
    } else if (strcmp(op, QDRI_REGISTRY_OP_REGISTER) == 0) {
        handle_register(peer, msg, out);
    } else if (strcmp(op, QDRI_REGISTRY_OP_FETCH) == 0) {
        handle_fetch(peer, msg, out);
    } else {
        reply_set_bad_request(out, [NSString stringWithFormat:@"unknown op '%.32s'", op]);
    }

    if (reply != NULL)
        xpc_connection_send_message(conn, reply);
}

static void
incoming_peer(xpc_connection_t conn)
{
    pid_t pid = xpc_connection_get_pid(conn);

    /* launchd already limits the service to the user's domain.  This check keeps the daemon safe when it runs outside
     * launchd or the plist changes. */
    if (xpc_connection_get_euid(conn) != geteuid()) {
        os_log_error(log_h, "refusing peer pid=%{public}d with uid=%{public}u", (int)pid,
                     (unsigned)xpc_connection_get_euid(conn));
        xpc_connection_cancel(conn);
        return;
    }

    RegistryPeer *peer = [[RegistryPeer alloc] initWithPid:pid];
    xpc_connection_set_target_queue(conn, registry_queue);
    xpc_connection_set_event_handler(conn, ^(xpc_object_t event) {
        if (xpc_get_type(event) != XPC_TYPE_ERROR) {
            incoming_request(peer, conn, event);
            return;
        }
        /* The peer exited or closed the connection.  Ignore the termination notice, which comes before exit. */
        if (event == XPC_ERROR_TERMINATION_IMMINENT)
            return;
        os_log_debug(log_h, "peer pid=%{public}d gone: %{public}s", (int)peer.pid,
                     xpc_dictionary_get_string(event, XPC_ERROR_KEY_DESCRIPTION) ?: "(none)");
        registry_drop_peer(peer);
    });
    xpc_connection_activate(conn);
}

static void
usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [--service-name NAME] [--ttl-seconds N]\n"
                    "  The options exist for tests.  launchd starts the daemon without arguments.\n", argv0);
    exit(EX_USAGE);
}

int
main(int argc, const char * _Nonnull argv[_Nonnull])
{
    @autoreleasepool {
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--service-name") == 0 && i + 1 < argc) {
                service_name = argv[++i];
            } else if (strcmp(argv[i], "--ttl-seconds") == 0 && i + 1 < argc) {
                long seconds = strtol(argv[++i], NULL, 10);
                if (seconds <= 0)
                    usage(argv[0]);
                ttl_ns = (uint64_t)seconds * NSEC_PER_SEC;
            } else {
                usage(argv[0]);
            }
        }

        log_h = os_log_create(QDRI_BUNDLE_PREFIX ".quartz-dri", "registry");
        os_log(log_h, "QDRIRegistry %{public}s starting as uid=%{public}u", service_name, (unsigned)geteuid());

        registry = [NSMutableDictionary new];
        registry_queue = dispatch_queue_create(QDRI_BUNDLE_PREFIX ".QDRIRegistry.registry",
                                               DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);

        listener = xpc_connection_create_mach_service(service_name, registry_queue,
                                                      XPC_CONNECTION_MACH_SERVICE_LISTENER);
        xpc_connection_set_event_handler(listener, ^(xpc_object_t event) {
            if (xpc_get_type(event) == XPC_TYPE_CONNECTION) {
                incoming_peer((xpc_connection_t)event);
            } else if (event == XPC_ERROR_CONNECTION_INVALID) {
                /* launchd removed the service, or the name is not ours to serve.  Nothing is left to do. */
                os_log_error(log_h, "listener invalid, exiting");
                exit(EXIT_FAILURE);
            }
        });
        xpc_connection_activate(listener);
    }
    dispatch_main();
}

NS_ASSUME_NONNULL_END
