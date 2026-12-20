/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_common.h
 *
 * Header-only helpers shared by the QuartzDRI integration tests.  run-with-agent.sh starts a private instance of
 * the daemon under a test-only Mach service name and passes the name in QUARTZ_DRI_TEST_SERVICE.  Each test binary is
 * both the registering "parent" (default invocation) and, where it needs another process, the "child" (when it runs
 * with `--fetch <uuid>` or another mode flag).  The parent starts the child with proc_pidpath() so one binary covers
 * both halves.
 */

#ifndef __QDRI_TEST_COMMON_H__
#define __QDRI_TEST_COMMON_H__

#import <QuartzDRI/QDRIRegistryPrivate.h>
#import <QuartzDRI/QuartzDRI.h>
#import <Foundation/Foundation.h>
#import <libproc.h>
#import <limits.h>
#import <stdio.h>
#import <stdlib.h>
#import <string.h>
#import <unistd.h>

NS_ASSUME_NONNULL_BEGIN

/* Fail the calling function with a message that names the line.  The functions return an exit status. */
#define TEST_CHECK(cond, ...)                                                                                       \
    do {                                                                                                            \
        if (!(cond)) {                                                                                              \
            fprintf(stderr, "%s:%d: check failed: %s: ", __FILE__, __LINE__, #cond);                                \
            fprintf(stderr, "" __VA_ARGS__);                                                                        \
            fprintf(stderr, "\n");                                                                                  \
            return EXIT_FAILURE;                                                                                    \
        }                                                                                                           \
    } while (0)

static inline const char *
test_service_name(void)
{
    const char *name = getenv("QUARTZ_DRI_TEST_SERVICE");
    if (name == NULL) {
        fprintf(stderr, "QUARTZ_DRI_TEST_SERVICE is not set; run the test through run-with-agent.sh\n");
        exit(EXIT_FAILURE);
    }
    return name;
}

/* The client of the test daemon.  One per process, like QDRIRegistry.shared in production. */
static inline QDRIRegistry *
test_registry(void)
{
    static QDRIRegistry *registry;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        registry = [[QDRIRegistry alloc] initWithMachServiceName:@(test_service_name())];
    });
    return registry;
}

/* The cookies of the tests travel as UUID strings on the command line of the child. */
static inline QDRICookie
test_cookie_from_uuid(NSUUID *uuid)
{
    uuid_t bytes;

    [uuid getUUIDBytes:bytes];
    return QDRICookieMake(bytes);
}

/* Synchronously register an xpc_object_t with 'registry', returning the cookie on success or nil on failure (with
 * *out_error populated, if non-nil). */
static inline NSUUID * _Nullable
test_sync_register_with(QDRIRegistry *registry, xpc_object_t value,
                        NSError * _Nullable __autoreleasing * _Nullable out_error)
{
    QDRICookie cookie;

    if (![registry registerObject:value timeout:10 cookie:&cookie error:out_error])
        return nil;
    return QDRICookieUUID(cookie);
}

static inline NSUUID * _Nullable
test_sync_register(xpc_object_t value, NSError * _Nullable __autoreleasing * _Nullable out_error)
{
    return test_sync_register_with(test_registry(), value, out_error);
}

/* Synchronously fetch a previously-registered xpc_object_t, returning it on success or NULL on failure (with
 * *out_error populated, if non-nil). */
static inline xpc_object_t _Nullable
test_sync_fetch(NSUUID *cookie, NSError * _Nullable __autoreleasing * _Nullable out_error)
{
    return [test_registry() fetchObjectForCookie:test_cookie_from_uuid(cookie) timeout:10 error:out_error];
}

/* Start another copy of the running test binary with 'arguments' and wait for it.  Returns its exit status, or a
 * negative value on launch failure.  When 'out_stdout' is non-NULL it receives the child's standard output. */
static inline int
test_run_child(NSArray<NSString *> *arguments, NSString * _Nullable __autoreleasing * _Nullable out_stdout)
{
    char self_path[PATH_MAX];
    int len = proc_pidpath(getpid(), self_path, sizeof(self_path));
    if (len <= 0) {
        fprintf(stderr, "test: proc_pidpath failed\n");
        return -1;
    }

    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@(self_path)];
    task.arguments = arguments;
    NSPipe *pipe = out_stdout != NULL ? [NSPipe pipe] : nil;
    if (pipe != nil)
        task.standardOutput = pipe;
    NSError *err = nil;
    if (![task launchAndReturnError:&err]) {
        fprintf(stderr, "test: failed to launch child: %s\n", err.description.UTF8String);
        return -1;
    }
    if (pipe != nil) {
        NSData *data = [pipe.fileHandleForReading readDataToEndOfFile];
        *out_stdout = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    }
    [task waitUntilExit];
    return task.terminationStatus;
}

/* Start the running test binary with `--fetch <cookie>` and return its exit status. */
static inline int
test_spawn_fetch_child(NSUUID *cookie)
{
    return test_run_child(@[@"--fetch", cookie.UUIDString], NULL);
}

/* If argv looks like `--fetch <uuid>`, return the parsed cookie; otherwise return nil so the binary takes the
 * register-side path. */
static inline NSUUID * _Nullable
test_parse_fetch_cookie(int argc, const char * _Nonnull argv[_Nonnull])
{
    if (argc < 3 || strcmp(argv[1], "--fetch") != 0)
        return nil;
    return [[NSUUID alloc] initWithUUIDString:@(argv[2])];
}

NS_ASSUME_NONNULL_END

#endif /* __QDRI_TEST_COMMON_H__ */
