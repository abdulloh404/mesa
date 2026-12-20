/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRILayerPrivate.h
 *
 * Not installed.  Lets the tests change the longest wait of a present for a drawable.
 */

#ifndef __QDRI_LAYER_PRIVATE_H__
#define __QDRI_LAYER_PRIVATE_H__

#import <QuartzDRI/QDRILayer.h>

NS_ASSUME_NONNULL_BEGIN

@interface QDRILayerHost (Private)

/* The longest wait of a present for a drawable, in seconds.  A present that runs out of time returns NO and drops the
 * frame. */
@property (nonatomic) NSTimeInterval drawableTimeout;

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_LAYER_PRIVATE_H__ */
