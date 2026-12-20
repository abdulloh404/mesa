/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistry.m
 *
 * Implementation of the public Objective-C API.  Sends register/fetch requests over a process-wide XPC connection to
 * the per-user quartzdriregistryd and translates the replies back to cookies, xpc objects and typed NSError.  The
 * reverse-DNS bundle prefix (default 'com.mesa', overridden to 'org.xquartz' for XQuartz builds) is fixed at build time
 * via meson's bundle-prefix option and reaches us as QDRI_BUNDLE_PREFIX.
 */

#ifndef QDRI_BUNDLE_PREFIX
#error "QDRI_BUNDLE_PREFIX must be defined at build time"
#endif

#import <QuartzDRI/QDRIRegistry.h>
#import <QuartzDRI/QDRIRegistryPrivate.h>
#import <QuartzDRI/QDRIRegistryProtocol.h>
#import <os/lock.h>
#import <os/log.h>
#import <time.h>

NS_ASSUME_NONNULL_BEGIN

/* After a sync call ends without an answer, the next calls fail at once for this long.  The first call after it
 * probes.  The period doubles with each failure in a row, up to the maximum. */
#define BACKOFF_NS (5ull * NSEC_PER_SEC)
#define BACKOFF_MAX_NS (60ull * NSEC_PER_SEC)

@interface QDRIRegistry () {
    /* Guards _connection and _generation.  Held only to read or swap them, never across an XPC call. */
    os_unfair_lock _lock;
    xpc_connection_t _connection;
    uint64_t _generation;
    NSString *_serviceName;
    dispatch_queue_t _connectionQueue;
    dispatch_queue_t _syncQueue;

    /* The back-off.  _blockedUntil is 0 while the registry is considered reachable.  _probing is set while one call
     * tests whether it came back. */
    os_unfair_lock _backoffLock;
    uint64_t _blockedUntil;
    unsigned _failures;
    BOOL _probing;
}

@property (nonatomic, class, readonly) os_log_t log;

@end


/* Decode an NSError previously archived by the service via NSKeyedArchiver.  Returns nil if the data is missing or
 * malformed; callers should substitute a generic Internal error in that case. */
static NSError * _Nullable
decode_archived_error(xpc_object_t _Nullable archived)
{
    if (archived == NULL || xpc_get_type(archived) != XPC_TYPE_DATA)
        return nil;
    size_t len = xpc_data_get_length(archived);
    if (len == 0)
        return nil;
    NSData *data = [NSData dataWithBytesNoCopy:(void *)xpc_data_get_bytes_ptr(archived)
                                        length:len
                                  freeWhenDone:NO];
    NSError *unarchive_error = nil;
    NSError *decoded = [NSKeyedUnarchiver unarchivedObjectOfClass:[NSError class]
                                                         fromData:data
                                                            error:&unarchive_error];
    if (decoded == nil) {
        os_log_error(QDRIRegistry.log, "failed to unarchive NSError from wire transport: %{public}@",
                     unarchive_error);
    }
    return decoded;
}

/* The state of one attempt.  Either the reply or the timer ends it first. */
@interface QDRIRegistryAttempt : NSObject
@property (nonatomic) BOOL replied;
@property (nonatomic) BOOL timedOut;
/* The reply cancels the timer, so that the timer holds nothing after the reply. */
@property (nonatomic, nullable) dispatch_source_t timer;
@end

@implementation QDRIRegistryAttempt
@end

@implementation QDRIRegistry

static os_log_t _sLog;

+ (void)initialize {
    /* Ensure this happens only once in case we're subclassed */
    if (self == [QDRIRegistry class]) {
        _sLog = os_log_create(QDRI_BUNDLE_PREFIX ".quartz-dri", "client");
    }
}

+ (os_log_t)log
{
    return _sLog;
}

+ (QDRIRegistry *)shared
{
    static QDRIRegistry *sharedQDRIRegistry;
    static dispatch_once_t qdriRegistryOnce;
    dispatch_once(&qdriRegistryOnce, ^{
        sharedQDRIRegistry = [[QDRIRegistry alloc] initWithMachServiceName:
                                  @QDRI_BUNDLE_PREFIX ".QuartzDRIRegistry"];
    });
    return sharedQDRIRegistry;
}

- (instancetype)initWithMachServiceName:(NSString *)name
{
    self = [super init];
    NSCAssert(self, @"API VIOLATION: -init returned nil");

    _lock = OS_UNFAIR_LOCK_INIT;
    _backoffLock = OS_UNFAIR_LOCK_INIT;
    _serviceName = [name copy];
    _syncQueue = dispatch_queue_create(QDRI_BUNDLE_PREFIX ".QDRIRegistry.sync", DISPATCH_QUEUE_CONCURRENT);
    _connectionQueue = dispatch_queue_create(QDRI_BUNDLE_PREFIX ".QDRIRegistry.client",
                                             DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
    return self;
}

- (instancetype)init
{
    return [self initWithMachServiceName:@QDRI_BUNDLE_PREFIX ".QuartzDRIRegistry"];
}

/* Drop the connection of this generation, so that the next call makes a new one. */
- (void)forgetConnectionOfGeneration:(uint64_t)generation
{
    os_unfair_lock_lock(&_lock);
    if (_generation == generation)
        _connection = NULL;
    os_unfair_lock_unlock(&_lock);
}

/* A request on an invalidated connection fails before the event handler runs.  The retry must not use that connection
 * again. */
- (void)forgetConnection:(xpc_connection_t)connection
{
    os_unfair_lock_lock(&_lock);
    if (_connection == connection)
        _connection = NULL;
    os_unfair_lock_unlock(&_lock);
}

- (pid_t)connectionProcessIdentifier
{
    os_unfair_lock_lock(&_lock);
    xpc_connection_t connection = _connection;
    os_unfair_lock_unlock(&_lock);
    return connection != NULL ? xpc_connection_get_pid(connection) : 0;
}

/* Return the live connection, creating it on first use and after an invalidation.  An invalidated connection never
 * recovers, and it is what a client holds when it starts before the daemon is installed.  An interruption (the daemon
 * exited) fails the requests that wait for a reply, and the same connection reaches the next instance that launchd
 * starts. */
- (xpc_connection_t)activeConnection
{
    os_unfair_lock_lock(&_lock);
    if (_connection == NULL) {
        uint64_t generation = ++_generation;
        xpc_connection_t connection = xpc_connection_create_mach_service(_serviceName.UTF8String, _connectionQueue, 0);
        __weak QDRIRegistry *weakSelf = self;
        xpc_connection_set_event_handler(connection, ^(xpc_object_t event) {
            if (event == XPC_ERROR_CONNECTION_INTERRUPTED) {
                os_log(QDRIRegistry.log, "registry connection interrupted");
                return;
            }
            if (event != XPC_ERROR_CONNECTION_INVALID)
                return;
            os_log(QDRIRegistry.log, "registry connection invalidated");
            QDRIRegistry *strongSelf = weakSelf;
            if (strongSelf != nil)
                [strongSelf forgetConnectionOfGeneration:generation];
        });
        xpc_connection_activate(connection);
        _connection = connection;
    }
    xpc_connection_t connection = _connection;
    os_unfair_lock_unlock(&_lock);
    return connection;
}

/* Translate an XPC reply into an NSError; returns nil on success.  Service-side errors are decoded directly from the
 * archived NSError data the service stashed under QDRI_REGISTRY_KEY_ERROR: domain, code, and userInfo
 * round-trip with full fidelity. */
- (nullable NSError *)errorFromReply:(xpc_object_t)reply
{
    NSCParameterAssert(reply);

    xpc_type_t type = xpc_get_type(reply);
    if (type == XPC_TYPE_ERROR) {
        QDRIRegistryErrorCode code = (reply == XPC_ERROR_CONNECTION_INVALID)
            ? QDRIRegistryErrorUnavailable
            : QDRIRegistryErrorTransport;
        const char *desc = xpc_dictionary_get_string(reply, XPC_ERROR_KEY_DESCRIPTION);
        return [NSError errorWithQDRIRegistryCode:code
                                          description:desc != NULL ? @(desc) : nil];
    }
    if (type != XPC_TYPE_DICTIONARY)
        return [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorTransport
                                          description:@"non-dictionary reply from registry"];
    if (xpc_dictionary_get_bool(reply, QDRI_REGISTRY_KEY_OK))
        return nil;

    NSError *error = decode_archived_error(xpc_dictionary_get_value(reply, QDRI_REGISTRY_KEY_ERROR));
    if (error != nil)
        return error;
    return [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorInternal
                                      description:@"registry replied with ok=false but no decodable error"];
}

- (void)registerObject:(xpc_object_t)object
                queue:(dispatch_queue_t)queue
           completion:(QDRIRegistryRegisterHandler)completion
{
    NSCParameterAssert(object);
    NSCParameterAssert(queue);
    NSCParameterAssert(completion);

    xpc_object_t request = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(request, QDRI_REGISTRY_KEY_OP, QDRI_REGISTRY_OP_REGISTER);
    xpc_dictionary_set_value(request, QDRI_REGISTRY_KEY_TOKEN, object);

    xpc_connection_t connection = [self activeConnection];

    xpc_connection_send_message_with_reply(connection, request, queue, ^(xpc_object_t reply) {
        QDRICookie cookie = {{0}};
        if (reply == XPC_ERROR_CONNECTION_INVALID)
            [self forgetConnection:connection];
        NSError *error = [self errorFromReply:reply];
        if (error != nil) {
            completion(cookie, error);
            return;
        }
        const uint8_t *bytes = xpc_dictionary_get_uuid(reply, QDRI_REGISTRY_KEY_COOKIE);
        if (bytes == NULL) {
            completion(cookie, [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorInternal
                                                          description:@"reply missing 'cookie'"]);
            return;
        }
        completion(QDRICookieMake(bytes), nil);
    });
}

- (void)fetchObjectForCookie:(QDRICookie)cookie
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryFetchHandler)completion
{
    NSCParameterAssert(queue);
    NSCParameterAssert(completion);

    xpc_object_t request = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(request, QDRI_REGISTRY_KEY_OP, QDRI_REGISTRY_OP_FETCH);
    xpc_dictionary_set_uuid(request, QDRI_REGISTRY_KEY_COOKIE, cookie.bytes);

    xpc_connection_t connection = [self activeConnection];

    xpc_connection_send_message_with_reply(connection, request, queue, ^(xpc_object_t reply) {
        if (reply == XPC_ERROR_CONNECTION_INVALID)
            [self forgetConnection:connection];
        NSError *error = [self errorFromReply:reply];
        if (error != nil) {
            completion(nil, error);
            return;
        }
        xpc_object_t object = xpc_dictionary_get_value(reply, QDRI_REGISTRY_KEY_TOKEN);
        if (object == NULL) {
            completion(nil, [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorInternal
                                                       description:@"reply missing 'token'"]);
            return;
        }
        completion(object, nil);
    });
}

#pragma mark Back-off

- (BOOL)backoffAllowsRequestAtTime:(uint64_t)now
{
    BOOL allow;

    os_unfair_lock_lock(&_backoffLock);
    if (_blockedUntil == 0) {
        allow = YES;
    } else if (now >= _blockedUntil && !_probing) {
        _probing = YES;
        allow = YES;
    } else {
        allow = NO;
    }
    os_unfair_lock_unlock(&_backoffLock);
    return allow;
}

/* The registry answered, with success or with a refusal.  A reply that comes after the wait ended counts too, so a
 * registry that was slow and not dead ends the back-off. */
- (void)backoffNoteAnswer
{
    os_unfair_lock_lock(&_backoffLock);
    _blockedUntil = 0;
    _failures = 0;
    _probing = NO;
    os_unfair_lock_unlock(&_backoffLock);
}

/* The registry did not answer in time, or the transport failed. */
- (void)backoffNoteFailureAtTime:(uint64_t)now
{
    os_unfair_lock_lock(&_backoffLock);
    _blockedUntil = now + MIN(BACKOFF_NS << MIN(_failures, 4u), BACKOFF_MAX_NS);
    _failures++;
    _probing = NO;
    os_unfair_lock_unlock(&_backoffLock);
}

+ (uint64_t)backoffPeriodNanoseconds
{
    return BACKOFF_NS;
}

+ (uint64_t)backoffMaximumPeriodNanoseconds
{
    return BACKOFF_MAX_NS;
}

#pragma mark Calls with a timeout

typedef void (^QDRIRegistrySyncStart)(dispatch_queue_t queue, void (^done)(id _Nullable, NSError * _Nullable));

static BOOL
is_transport_error(NSError * _Nullable error)
{
    return error != nil && [error.domain isEqualToString:QDRIRegistryErrorDomain] &&
           (error.code == QDRIRegistryErrorTransport || error.code == QDRIRegistryErrorUnavailable);
}

/* Run one request without blocking.  'start' sends the request and calls 'done' once with the result.  A dead daemon
 * shows at once as an XPC error (interruption or invalidation), and the timer only tells that the daemon is slow.  A
 * slow daemon starts the back-off, and its late answer ends it.  'late' gets the value of a reply that came after the
 * timeout. */
- (void)performWithTimeout:(NSTimeInterval)timeout
                     start:(QDRIRegistrySyncStart)start
                   attempt:(int)attemptNumber
                     queue:(dispatch_queue_t)queue
                completion:(void (^)(id _Nullable, NSError * _Nullable))completion
                      late:(void (^ _Nullable)(id))late
{
    if (attemptNumber == 0 && ![self backoffAllowsRequestAtTime:clock_gettime_nsec_np(CLOCK_UPTIME_RAW)]) {
        NSError *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnavailable
                                                description:@"the registry did not answer lately, not asking"];
        dispatch_async(queue, ^{ completion(nil, error); });
        return;
    }

    QDRIRegistryAttempt *attempt = [[QDRIRegistryAttempt alloc] init];
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, _syncQueue);

    attempt.timer = timer;
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(MAX(timeout, 0) * NSEC_PER_SEC)),
                              DISPATCH_TIME_FOREVER, 0);
    dispatch_source_set_event_handler(timer, ^{
        @synchronized (attempt) {
            dispatch_source_cancel(timer);
            if (attempt.replied)
                return;
            attempt.timedOut = YES;
        }
        [self backoffNoteFailureAtTime:clock_gettime_nsec_np(CLOCK_UPTIME_RAW)];
        NSError *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorTimedOut
                                                description:@"the registry did not answer"];
        dispatch_async(queue, ^{ completion(nil, error); });
    });
    dispatch_resume(timer);

    start(_syncQueue, ^(id _Nullable value, NSError * _Nullable error) {
        BOOL abandoned;

        @synchronized (attempt) {
            abandoned = attempt.timedOut;
            attempt.replied = YES;
            dispatch_source_cancel(attempt.timer);
        }
        if (abandoned) {
            if (!is_transport_error(error))
                [self backoffNoteAnswer];
            if (value != nil && late != nil)
                late(value);
            return;
        }
        if (value == nil && attemptNumber == 0 && is_transport_error(error)) {
            [self performWithTimeout:timeout start:start attempt:1 queue:queue completion:completion late:late];
            return;
        }
        if (is_transport_error(error))
            [self backoffNoteFailureAtTime:clock_gettime_nsec_np(CLOCK_UPTIME_RAW)];
        else
            [self backoffNoteAnswer];
        dispatch_async(queue, ^{ completion(value, error); });
    });
}

- (void)registerObject:(xpc_object_t)object
               timeout:(NSTimeInterval)timeout
                 queue:(dispatch_queue_t)queue
            completion:(QDRIRegistryRegisterHandler)completion
{
    [self performWithTimeout:timeout
                       start:^(dispatch_queue_t replyQueue, void (^done)(id, NSError *)) {
        [self registerObject:object queue:replyQueue completion:^(QDRICookie c, NSError *e) {
            done(e == nil ? [NSData dataWithBytes:c.bytes length:sizeof(c.bytes)] : nil, e);
        }];
    } attempt:0 queue:queue completion:^(NSData *bytes, NSError *error) {
        completion(bytes != nil ? QDRICookieMake(bytes.bytes) : (QDRICookie){{0}}, error);
    } late:^(NSData *bytes) {
        /* Nobody uses this cookie.  The fetch drops the entry, which would stay until the TTL otherwise. */
        [self fetchObjectForCookie:QDRICookieMake(bytes.bytes) queue:self->_syncQueue
                        completion:^(xpc_object_t o, NSError *e) {}];
    }];
}

- (void)fetchObjectForCookie:(QDRICookie)cookie
                     timeout:(NSTimeInterval)timeout
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryFetchHandler)completion
{
    [self performWithTimeout:timeout
                       start:^(dispatch_queue_t replyQueue, void (^done)(id, NSError *)) {
        [self fetchObjectForCookie:cookie queue:replyQueue completion:^(xpc_object_t object, NSError *e) {
            done(object, e);
        }];
    } attempt:0 queue:queue completion:^(id object, NSError *error) {
        completion(object, error);
    } late:nil];
}

#pragma mark Synchronous calls

- (BOOL)registerObject:(xpc_object_t)object
               timeout:(NSTimeInterval)timeout
                cookie:(QDRICookie *)cookie
                 error:(NSError * _Nullable * _Nullable)error
{
    __block QDRICookie result = {{0}};
    __block NSError *failure = nil;
    dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);

    [self registerObject:object timeout:timeout queue:_syncQueue completion:^(QDRICookie c, NSError *e) {
        result = c;
        failure = e;
        dispatch_semaphore_signal(semaphore);
    }];
    dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);

    if (failure != nil) {
        if (error != NULL)
            *error = failure;
        return NO;
    }
    *cookie = result;
    return YES;
}

- (nullable xpc_object_t)fetchObjectForCookie:(QDRICookie)cookie
                                      timeout:(NSTimeInterval)timeout
                                        error:(NSError * _Nullable * _Nullable)error
{
    __block xpc_object_t result = nil;
    __block NSError *failure = nil;
    dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);

    [self fetchObjectForCookie:cookie timeout:timeout queue:_syncQueue completion:^(xpc_object_t o, NSError *e) {
        result = o;
        failure = e;
        dispatch_semaphore_signal(semaphore);
    }];
    dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);

    if (result == nil && error != NULL)
        *error = failure;
    return result;
}

@end

NS_ASSUME_NONNULL_END
