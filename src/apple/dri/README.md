# QuartzDRI

`libQuartzDRI.dylib` and the `quartzdriregistryd` daemon. They hand opaque `xpc_object_t` values (for example the
IOSurfaces of a swap chain, or the hosting token of a layer) from one process of a user to another, for example from an
X client to the X server. The classes of the library have the prefix `QDRI`.

## Layout of the source

- `QuartzDRI/`: the client library, its public headers and `module.modulemap`. The headers `QDRIRegistryProtocol.h` and
  `QDRIRegistryPrivate.h` are private: nothing installs them, and only the daemon, the library and the tests include
  them.
- `quartzdriregistryd/`: the daemon, its Info.plist and the template of the LaunchAgent plist.
- `loader/`: `qdri_loader`, a static library that libGL links. It loads `libQuartzDRI.dylib` at run time for both
  OpenGL clients (AppleGL and zink). It is not part of the dylib.
- `tests/`: the tests. They run the client and the daemon together.

When `with_quartz_dri` is true, meson builds this directory. It is true for a Darwin host that builds the GLX Apple
backend or zink.

The meson option `bundle-prefix` (default `com.mesa`, XQuartz uses `org.xquartz`) sets the bundle identifiers, the Mach
service name, the os_log subsystem and the NSError domain. The daemon runs as a per-user LaunchAgent.

## The public API

The API has no protocol version and no wire constant. A client never talks to the daemon directly.

- `QDRIRegistry.h`: `QDRIRegistry` (`+shared`) registers an xpc object and fetches it, asynchronously or with a
  timeout. `QDRICookie` is the 16 byte capability, with `QDRICookieMake()`, `QDRICookieIsEqual()` and
  `QDRICookieUUID()`.
- `QDRIRegistryErrors.h`: `QDRIRegistryErrorDomain` and the codes of `QDRIRegistryErrorCode`.
- `QDRIIOSurface.h`: `QDRIRegistry (IOSurface)` registers an array of IOSurfaces and fetches the array of a cookie.
- `QDRILayer.h`: `QDRILayerHost` (client side of a hosted layer), `QDRIHostedLayer` (host side) and
  `QDRIRegistry (Layer)`, which fetches a hosting token or a hosted layer.
- `QDRIRing.h`: `QDRIRing`, the accounting of a ring of IOSurfaces that a client needs (see below).
- `QuartzDRI.h`: the umbrella header.

The synchronous calls take a timeout in seconds and keep the back-off of the client (see the rules). The IOSurface
calls and the token fetch need no Metal and no QuartzCore at run time. The library links both weakly, so a process that
never hosts a layer, like the X server, does not load them.

### The X server

The server turns the 16 bytes of a request into a cookie and calls the library:

- `QDRICookieMake(bytes)` makes the cookie of `CreateSharedSurface` or `CreateHostedSurface`.
- `-[QDRIRegistry fetchIOSurfacesForCookie:timeout:error:]` returns the array of IOSurfaces. A cookie serves one fetch.
- `-[QDRIRegistry fetchHostingTokenForCookie:timeout:error:]` returns the opaque hosting token for
  `xp_window_attach_remote_layer`, and `-[QDRIRegistry fetchHostedLayerForCookie:timeout:error:]` returns a
  `QDRIHostedLayer`, which has the token (`hostingToken`), a `CALayerHost` based `layer` for a compositor of AppKit, and
  an invalidation handler that runs when the client goes away.

## What the packaging must install

meson installs these paths. A package that does not run `meson install` must create the same layout.

| Path | Content |
|---|---|
| `<prefix>/lib/libQuartzDRI.dylib` | The client library, a plain dylib. Its install name is this absolute path. |
| `<prefix>/include/QuartzDRI/*.h` | `QuartzDRI.h` and the public headers (see `quartz_dri_public_headers`) |
| `<prefix>/include/QuartzDRI/module.modulemap` | The module map for `import QuartzDRI` |
| `<prefix>/libexec/quartzdriregistryd` | The daemon, with an embedded Info.plist |
| `/Library/LaunchAgents/<bundle-prefix>.QuartzDRIRegistry.plist` | The LaunchAgent plist (root:wheel, mode 0644) |

The header directory is the meson variable `quartz_dri_header_dir` in `QuartzDRI/meson.build`. The module map must stay
next to the headers.

## What a client needs

- Objective-C or C: `-I<prefix>/include`, `#import <QuartzDRI/QuartzDRI.h>`, and `-L<prefix>/lib -lQuartzDRI`. Link
  Foundation as well.
- Swift and clang modules: `-I<prefix>/include`. `import QuartzDRI` or `@import QuartzDRI;` finds
  `<prefix>/include/QuartzDRI/module.modulemap`, and the `link "QuartzDRI"` directive adds `-lQuartzDRI`. Add
  `-L<prefix>/lib`. The Swift calls `register(object:queue:)` and `fetchObject(cookie:queue:)` are `async throws`.
- libGL does not link the library. It links `qdri_loader` and finds the classes by name after `qdri_loader_load()`.

## Packaging steps

- Sign `libQuartzDRI.dylib` and `quartzdriregistryd` with the Team ID of the X server. The hardened X servers use
  library validation. They load the library only with that Team ID. `install_name_tool` and `meson install` can
  invalidate a signature, so sign after the install.
- The plist of the daemon has no `UserName` key. launchd runs the daemon as the logged-in user, on demand, on the first
  lookup of the Mach service. The daemon exits when it holds no entries. The plist keys `EnableTransactions` and
  `EnablePressuredExit` set this.
- Load the plist for users who are logged in already, with `launchctl bootstrap gui/<uid> <plist>`. After an upgrade,
  `launchctl bootout` and `bootstrap` again, or the old daemon keeps running until it is idle.
- The `ProgramArguments` of the plist hold `<prefix>/libexec/quartzdriregistryd`. Build with the final `prefix`, or the
  plist points at the wrong path.
- The plist has no `LimitLoadToSessionType` key, so launchd can load it into every session type of the user. An ssh
  session has no GUI domain. If the plist is not loaded in the domain of that session, the first call fails with
  `QDRIRegistryErrorUnavailable`. The client opens a new connection on the next call. A call succeeds after
  `launchctl bootstrap user/<uid> <plist>` loads the plist.

## Rules of the registry

- The cookie is a random 16 byte value (122 random bits). It works for one fetch and expires after 60 seconds.
- Only processes with the effective uid of the daemon can connect.
- A process holds at most 32 entries, and the daemon holds at most 256. An array holds at most 16 elements, a
  dictionary at most 64 keys, and a data object at most 1 MiB. The daemon checks only this top-level shape. The limits
  are the macros of the private header `QDRIRegistryProtocol.h`.
- When the registering process exits, the daemon drops its entries. The registrant must stay alive until the fetch.
- A synchronous call that ends without an answer returns `QDRIRegistryErrorTimedOut` and starts a back-off of the
  client: for 5 seconds the next calls fail at once with `QDRIRegistryErrorUnavailable`, and then one call probes. The
  period doubles with each failure in a row, up to 60 seconds, and an answer resets it. This keeps an application that
  draws many frames from waiting for a lost daemon on every frame. A transport error runs the call once more, because
  the daemon can exit between two requests.
- A daemon that exits fails the requests that wait for it at once, with `QDRIRegistryErrorTransport`, and the next call
  reconnects: launchd starts the daemon again. The timer detects only a slow daemon.
- A caller that holds a lock must not wait for the registry. `-registerObject:timeout:queue:completion:` and
  `-fetchObjectForCookie:timeout:queue:completion:` never block, and use the same back-off with their own timeout. A
  cookie that the registry makes after the timeout is fetched and dropped.

## Layer hosting

`QDRILayerHost` (`QuartzDRI/QDRILayer.h`) is the client side of AppleDRI 1.3, `APPLE_DRI_CAP_CALAYERHOST`. It owns a
`CAContext` with a `CAMetalLayer`, registers the hosting token of the context with the registry, and presents an
`IOSurface` by a Metal blit into the next drawable. The X server fetches the token by the cookie and hosts the layer in
the window. The window server composites each frame, and the server does no work for it. The handler of a present runs
when the GPU is done with the surface, so the client reuses a buffer without an event from the server.

`QDRIHostedLayer` is the host side. It decodes the token and makes a layer that clips to its frame and holds a
`CALayerHost`, for a compositor that uses AppKit. A compositor that attaches the layer by itself takes `hostingToken`
and passes it on. The invalidation handler runs when the Mach port of the token dies, which is when the process of the
client exits.

- `CAContext`, `CALayerHost` and `CAHostingToken` are private. The classes look them up at run time, and the library
  links Metal and QuartzCore weakly. `+supported` tells whether they can work.
- A surface whose pitch Metal cannot wrap as a texture goes through a buffer over its memory. The zink ring has the
  pitch of the frame, so it takes this path when the width is not a multiple of 4.
- The hosted layer is above all X drawing in the window, also above child windows, and the server does not clip it to
  the visible region. Swap interval 0 is limited by the pool of drawables.
- `LIBGL_APPLEDRI_LAYERHOST=0` turns the path off in libGL.

## The ring

`QDRIRing` is the part of an IOSurface transport that every client of the X server needs and that has no X protocol in
it. It makes the surfaces of the ring (with a tight pitch, or with the pitch that IOSurface likes), registers them or a
layer, and keeps the buffers: which one is taken, which events of the server free it (`BufferIdle`), the size and the
display of the window (`Changed`), and the presents into a hosted layer, with the pixel scale and the display of the
window. The client sends the X requests, and gives the events to the class methods of `QDRIRing`, which find the ring by
the owner (the `Display`) and the uid. `-beginRegistrationHosted:registry:timeout:` registers without blocking, and the
client reads `registrationState` from a call that may send X requests, takes the cookie once, and sends
CreateSharedSurface or CreateHostedSurface itself. No thread of the library calls a client. A ring that the client drops
while the registration is pending, or after the cookie is ready, makes the registry drop the cookie. AppleGL
(`src/glx/apple/applegl/apple_glx_iosurface.m`) and zink (`src/glx/apple/drisw/drisw_iosurface.m`) are the two clients.

## Tests

`meson test --suite quartzdri` (needs `-Dbuild-tests=true`). `test_layer_host` and the hosted part of `test_ring` need a
window server session and skip without one. `tests/run-with-agent.sh` starts a private daemon with
`launchctl bootstrap` under a unique service name and removes it afterwards. When `swiftc` is available, meson also
builds the Swift test. The module tests use the module map of the source tree, which has the same layout as the
installed one. `test_iosurface_present` (in `src/glx/apple/applegl/iosurface-tests`) runs the AppleGL ring and the CGL
blit against the daemon.
