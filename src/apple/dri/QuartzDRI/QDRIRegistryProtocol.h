/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistryProtocol.h
 *
 * Wire-protocol constants shared between the QDRIRegistry client library and the quartzdriregistryd
 * binary.  Not installed, and not part of the public API: nothing else may talk to the daemon.  A client uses
 * QDRIRegistry, and the wire format may change with the library and the daemon.
 *
 * Request shape:
 *   { KEY_OP: string, KEY_TOKEN: xpc_object_t (register only), KEY_COOKIE: uuid (fetch only) }
 *
 * Reply shape:
 *   { KEY_OK: true,  KEY_COOKIE: uuid (register success) }
 *   { KEY_OK: true,  KEY_TOKEN:  xpc_object_t (fetch success) }
 *   { KEY_OK: false, KEY_ERROR:  data: NSKeyedArchiver-encoded NSError }
 *
 * The service never looks inside a token.  It bounds only the top-level shape, so one peer cannot pin unbounded memory:
 * an array holds at most QDRI_REGISTRY_MAX_ARRAY_COUNT elements, a dictionary at most
 * QDRI_REGISTRY_MAX_DICTIONARY_COUNT keys, and a data blob at most QDRI_REGISTRY_MAX_DATA_LENGTH bytes.
 */

#ifndef __QDRI_REGISTRY_PROTOCOL_H__
#define __QDRI_REGISTRY_PROTOCOL_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Service limits.  Entries count against the registering connection and against the whole service. */
#define QDRI_REGISTRY_TTL_SECONDS            60
#define QDRI_REGISTRY_MAX_ENTRIES            256
#define QDRI_REGISTRY_MAX_ENTRIES_PER_PEER   32
#define QDRI_REGISTRY_MAX_ARRAY_COUNT        16
#define QDRI_REGISTRY_MAX_DICTIONARY_COUNT   64
#define QDRI_REGISTRY_MAX_DATA_LENGTH        (1024UL * 1024UL)

#define QDRI_REGISTRY_KEY_OP        "op"
#define QDRI_REGISTRY_KEY_TOKEN     "token"
#define QDRI_REGISTRY_KEY_COOKIE    "cookie"
#define QDRI_REGISTRY_KEY_OK        "ok"
#define QDRI_REGISTRY_KEY_ERROR     "error"

#define QDRI_REGISTRY_OP_REGISTER   "register"
#define QDRI_REGISTRY_OP_FETCH      "fetch"

#ifdef __cplusplus
}
#endif

#endif /* __QDRI_REGISTRY_PROTOCOL_H__ */
