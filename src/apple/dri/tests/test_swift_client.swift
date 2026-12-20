// Copyright (c) 2026 Apple Inc.
// SPDX-License-Identifier: MIT

// Imports the library as a Swift module and drives the daemon through the async API.  It checks that the
// completion-handler methods import as async throws, that the error codes import as a Swift error type, and that the
// translations of IOSurfaces and layers and the ring import with their types.

import QuartzDRI
import QuartzDRIPrivate
import Foundation
import IOSurface
import XPC

func fail(_ message: String, line: Int = #line) -> Never {
    FileHandle.standardError.write(Data("test_swift_client.swift:\(line): \(message)\n".utf8))
    exit(1)
}

guard let service = ProcessInfo.processInfo.environment["QUARTZ_DRI_TEST_SERVICE"] else {
    fail("QUARTZ_DRI_TEST_SERVICE is not set")
}

// The private module exposes the wire constants to the tests only, and the public one has none.
if Int(QDRI_REGISTRY_MAX_ARRAY_COUNT) != 16 {
    fail("the private header does not match the daemon")
}

let registry = QDRIRegistry(machServiceName: service)
let queue = DispatchQueue(label: "QuartzDRI.test.swift")

let object = xpc_dictionary_create(nil, nil, 0)
xpc_dictionary_set_string(object, "greeting", "swift")

do {
    let cookie = try await registry.register(object: object, queue: queue)
    let fetched = try await registry.fetchObject(cookie: cookie, queue: queue)
    guard let text = xpc_dictionary_get_string(fetched, "greeting"), String(cString: text) == "swift" else {
        fail("fetched object has the wrong content")
    }

    do {
        _ = try await registry.fetchObject(cookie: cookie, queue: queue)
        fail("a second fetch must fail")
    } catch let error as QDRIRegistryError {
        if error.code != .unknownCookie {
            fail("wrong error code: \(error.code)")
        }
    }

    // The translation of IOSurfaces refuses an object of another kind.
    let other = try await registry.register(object: xpc_string_create("text"), queue: queue)
    do {
        _ = try registry.fetchIOSurfaces(cookie: other, timeout: 10)
        fail("a string came back as IOSurfaces")
    } catch let error as QDRIRegistryError {
        if error.code != .badRequest {
            fail("wrong error code for a string: \(error.code)")
        }
    }
} catch {
    fail("unexpected error: \(error)")
}

// The types of the host side and of the ring are visible.
_ = QDRIHostedLayer.supported
if QDRIRing(owner: nil, width: 16, height: 16, bufferCount: 3, tightlyPacked: false) == nil {
    fail("no ring")
}
