/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * test_objc_module.m
 *
 * Compiles with -fmodules and imports the library as a clang module (`@import QuartzDRI;`), the way a client that finds
 * the installed module map does.  Then it registers a token with the daemon, fetches it back, and checks the typed
 * constants and the error vocabulary that the module exports.
 */

@import QuartzDRI;
@import QuartzDRIPrivate;
@import Foundation;
#import <stdio.h>
#import <stdlib.h>

#define CHECK(cond)                                                                                                 \
    do {                                                                                                            \
        if (!(cond)) {                                                                                              \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);                                \
            return EXIT_FAILURE;                                                                                    \
        }                                                                                                           \
    } while (0)

int
main(void)
{
    @autoreleasepool {
        const char *service = getenv("QUARTZ_DRI_TEST_SERVICE");
        CHECK(service != NULL);

        CHECK(QDRIRegistry.shared != nil);

        QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:@(service)];
        dispatch_queue_t queue = dispatch_queue_create("QuartzDRI.test.objc-module", DISPATCH_QUEUE_SERIAL);
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);

        xpc_object_t token = xpc_dictionary_create(NULL, NULL, 0);
        xpc_dictionary_set_string(token, "greeting", "objc-module");

        __block QDRICookie cookie;
        __block NSError *error = nil;
        [registry registerObject:token queue:queue completion:^(QDRICookie c, NSError *e) {
            cookie = c;
            error = e;
            dispatch_semaphore_signal(sem);
        }];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        CHECK(error == nil);

        __block xpc_object_t fetched = nil;
        [registry fetchObjectForCookie:cookie queue:queue completion:^(xpc_object_t t, NSError *e) {
            fetched = t;
            error = e;
            dispatch_semaphore_signal(sem);
        }];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        CHECK(fetched != nil && error == nil);
        CHECK(strcmp(xpc_dictionary_get_string(fetched, "greeting"), "objc-module") == 0);

        /* A second fetch fails with the typed error. */
        [registry fetchObjectForCookie:cookie queue:queue completion:^(xpc_object_t t, NSError *e) {
            fetched = t;
            error = e;
            dispatch_semaphore_signal(sem);
        }];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        CHECK(fetched == nil);
        CHECK([error.domain isEqualToString:QDRIRegistryErrorDomain]);
        CHECK(error.code == QDRIRegistryErrorUnknownCookie);

        /* The classes of the translations and of the ring come with the module. */
        CHECK([QDRIHostedLayer class] != Nil && [QDRIRing class] != Nil && [QDRILayerHost class] != Nil);
        CHECK([registry respondsToSelector:@selector(fetchIOSurfacesForCookie:timeout:error:)]);
    }
    return EXIT_SUCCESS;
}
