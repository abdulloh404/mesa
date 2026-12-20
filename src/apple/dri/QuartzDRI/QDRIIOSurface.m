/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#import <QuartzDRI/QDRIIOSurface.h>

@implementation QDRIRegistry (IOSurface)

/* The array of the surfaces as one xpc object, or NULL. */
static xpc_object_t
create_array(NSArray<IOSurface *> *surfaces)
{
    xpc_object_t array = xpc_array_create(NULL, 0);

    for (IOSurface *surface in surfaces) {
        xpc_object_t element = IOSurfaceCreateXPCObject((__bridge IOSurfaceRef)surface);

        if (element == NULL)
            return NULL;
        xpc_array_append_value(array, element);
    }
    return array;
}

static NSError *
not_an_object_error(void)
{
    return [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                  description:@"a surface cannot go into an xpc object"];
}

- (BOOL)registerIOSurfaces:(NSArray<IOSurface *> *)surfaces
                   timeout:(NSTimeInterval)timeout
                    cookie:(QDRICookie *)cookie
                     error:(NSError * _Nullable * _Nullable)error
{
    xpc_object_t array = create_array(surfaces);

    if (array == NULL) {
        if (error != NULL)
            *error = not_an_object_error();
        return NO;
    }
    return [self registerObject:array timeout:timeout cookie:cookie error:error];
}

- (void)registerIOSurfaces:(NSArray<IOSurface *> *)surfaces
                   timeout:(NSTimeInterval)timeout
                     queue:(dispatch_queue_t)queue
                completion:(QDRIRegistryRegisterHandler)completion
{
    xpc_object_t array = create_array(surfaces);

    if (array == NULL) {
        NSError *error = not_an_object_error();

        dispatch_async(queue, ^{ completion((QDRICookie){{0}}, error); });
        return;
    }
    [self registerObject:array timeout:timeout queue:queue completion:completion];
}

- (nullable NSArray<IOSurface *> *)fetchIOSurfacesForCookie:(QDRICookie)cookie
                                                    timeout:(NSTimeInterval)timeout
                                                      error:(NSError * _Nullable * _Nullable)error
{
    xpc_object_t array = [self fetchObjectForCookie:cookie timeout:timeout error:error];

    if (array == NULL)
        return nil;

    NSMutableArray<IOSurface *> *surfaces = nil;

    if (xpc_get_type(array) == XPC_TYPE_ARRAY && xpc_array_get_count(array) > 0) {
        surfaces = [NSMutableArray arrayWithCapacity:xpc_array_get_count(array)];
        for (size_t i = 0; i < xpc_array_get_count(array); i++) {
            IOSurfaceRef surface = IOSurfaceLookupFromXPCObject(xpc_array_get_value(array, i));

            if (surface == NULL) {
                surfaces = nil;
                break;
            }
            [surfaces addObject:CFBridgingRelease(surface)];
        }
    }
    if (surfaces == nil && error != NULL)
        *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                            description:@"the registered object is not an array of IOSurfaces"];
    return surfaces;
}

@end
