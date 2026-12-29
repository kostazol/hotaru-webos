# Building the optional Chiaki-ng Core LAN player

The adapter is a separate CMake project. Hotaru continues to use its existing SDK
and libchiaki for pairing, PSN and fallback. The adapter exposes a C interface
and carries its own C++ runtime on webOS. Build both sides from the same Hotaru
revision. The adapter build uses local sources and does not download anything.

## Inputs

- CMake 3.24 or newer, a C compiler and a C++23 toolchain with `std::expected`
  and `std::format`. Core checks the compiler and library at configure time.
- A local [Chiaki-ng Core](https://github.com/chiaki-ng/chiaki-ng-core)
  checkout. The tested revision is `4e685d3f1cf3fc4cf0e1dcb80d5bafe230bd0d94`
  ([ARM32 fixes](https://github.com/chiaki-ng/chiaki-ng-core/pull/6)
  on top of `4b371b98`). Set `CHIAKI_CORE_SOURCE` to its absolute
  path. Core reads the revision from Git. For an archive of this revision
  without Git metadata, export `LIBCHIAKING_COMMIT=4e685d3f1cf3` for the
  webOS script or pass `-DLIBCHIAKING_COMMIT=4e685d3f1cf3` to CMake.
- OpenSSL and curl with HTTP, HTTPS, WS and WSS. Core's default platform uses
  both providers even when Hotaru starts only local sessions. Cloud streaming,
  Kakusan, UPnP, WebRTC and Core's Opus provider are disabled.

To reproduce the tested Core revision in a new directory, run

```sh
git clone https://github.com/chiaki-ng/chiaki-ng-core.git out/core-src
git -C out/core-src fetch origin refs/pull/6/head
git -C out/core-src checkout --detach 4e685d3f1cf3fc4cf0e1dcb80d5bafe230bd0d94
export CHIAKI_CORE_SOURCE="$PWD/out/core-src"
```

## Native tests

Use a C++23 compiler such as Clang with a recent libc++ or GCC 16. Point
`CURL_DIR` at a curl CMake package that includes the required protocols.
For example, with Linux development headers for OpenSSL and an unpacked
curl 8.24.0 source tree in `$CURL_SOURCE`, run from Hotaru's root

```sh
cmake -S "$CURL_SOURCE" -B out/core-host-curl \
    -DCMAKE_INSTALL_PREFIX="$PWD/out/core-host-deps" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF \
    -DCURL_USE_OPENSSL=ON -DOPENSSL_USE_STATIC_LIBS=ON -DCURL_DISABLE_WEBSOCKETS=OFF \
    -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DCURL_USE_LIBSSH=OFF -DCURL_USE_LIBIDN2=OFF \
    -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DCURL_ZLIB=OFF -DUSE_NGHTTP2=OFF \
    -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DCMAKE_INSTALL_LIBDIR=lib
cmake --build out/core-host-curl --parallel 4
cmake --install out/core-host-curl

cmake -S cmake/core -B out/core-host -DCMAKE_BUILD_TYPE=Release \
    -DCHIAKI_CORE_SOURCE="$CHIAKI_CORE_SOURCE" -DBUILD_TESTING=ON \
    -DCURL_DIR="$PWD/out/core-host-deps/lib/cmake/CURL"
cmake --build out/core-host --parallel 4
ctest --test-dir out/core-host --output-on-failure
```

The bridge test uses Core's scripted console. The loader test opens the real
module and exercises fallback with incompatible fixtures. Neither test needs
a TV or a PlayStation. Keep host artifacts out of the webOS staging tree.

## webOS ARMv7

Prepare the usual webOS SDK and libchiaki staging tree first, following the
[app build instructions](../README.md). Use a fresh staging directory if the
SDK or dependency revisions change. The adapter reuses the PIC archives,
headers and license texts staged by `scripts/chiaki-lib-build-webos.sh`.
It checks the four handlers in that script's pinned curl archive with the
target `nm`. The app SDK compiler can remain at its original version.

Set `ZIG_DIR` to an unpacked Zig 0.17.1 distribution for the build host,
including its license and the libc++, libc++abi, libunwind and glibc notices.
The loader uses the TV's glibc. The runtime notices also include the LGPL 2.1
text when available in `/usr/share/common-licenses` or via `LGPL_LICENSE_FILE`.
Use the same `TOOLCHAIN_DIR` and `CHIAKI_LIB_STAGING` as the app if you have
overridden their defaults. Then run

```sh
export CHIAKI_CORE_SOURCE=/absolute/path/to/chiaki-ng-core
export ZIG_DIR=/absolute/path/to/zig
bash scripts/chiaki-core-build-webos.sh
HOTARU_CORE_STAGING="$PWD/out/chiaki-core-webos/staging" ./build.sh
```

The adapter script stages `lib/libhotaru-core.so` and four notice files under
`licenses/`. The app copies the module next to its executable and the notices
into `licenses/chiaki-core/`. Leave `HOTARU_CORE_STAGING` unset for the standard
build. `CORE_BUILD_DIR` and `JOBS` control the separate adapter build directory
and parallelism. `WEBOS_SYSROOT`, `NM` and `READELF` allow an extracted SDK
sysroot and host tools that understand ARM ELF.

The target is ARMv7 little-endian soft-float with a glibc 2.12 baseline.
The webOS runtime supplies aligned allocation with `posix_memalign` and
`getentropy` using the kernel random interface on this older libc. Only the
`session_core_*` symbols are exported. Both builds check the adapter's ABI,
glibc version requirements and shared dependencies against the SDK. Static
checks do not exercise the TV loader, decoder or playback. Test those on a
supported TV before distributing a build.

### Optional ARM tests

The allocator used inside Core must align queue slots to 64 bytes.
Zig disables aligned allocation in libc++ for this glibc target, so the
cross build enables it for every C++ translation unit and links the
operators in `webos/runtime.cpp`. The bridge test checks the allocator
before opening a scripted session.

To run both tests without a console, set `ARMEL_ROOT` to a runnable
soft-float ARM userspace with `lib/ld-linux.so.3`. The SDK sysroot alone
may contain link-only libraries. With the webOS inputs above, run

```sh
BUILD_TESTING=ON bash scripts/chiaki-core-build-webos.sh
b=${CORE_BUILD_DIR:-"$PWD/out/chiaki-core-webos"}
qemu-arm -cpu cortex-a7 -L "$ARMEL_ROOT" "$b/hotaru-core-test"
qemu-arm -cpu cortex-a7 -L "$ARMEL_ROOT" "$b/loader-tests/core-loader-test" \
    "$b/loader-tests/wrong_abi" "$b/loader-tests/missing_symbol" "$b/staging/lib"
```

Tests stay in the build directory. Only the player and its notices are staged.

## Selection and LG checks

Only a build with `HOTARU_CORE_STAGING` tries the module. For an IPv4 LAN
connection it uses the existing pairing, account ID and console MAC. A
console saved for both routes still takes this path when LAN is selected.
The adapter keeps a copy of the pairing in memory for the session. Discovery,
wake, registration, PSN sign-in and remote connections stay with libchiaki.
So do hostnames and older pairings without a console ID or account ID.

At launch, set `HOTARU_LAN_BACKEND=legacy` to use libchiaki for all playback
in the same build. Unset it to try Core again. A missing module, unresolved
dependency, wrong ABI or incomplete interface falls back to libchiaki before
starting playback. Once Core starts, Hotaru handles its events and retains
its regular LAN-to-PSN retry for unreachable consoles.

1. Compare both backends with the same saved console and network. Check
   discovery, PIN pairing, wake from rest and login PIN. Confirm the Core
   run logs `started with chiaki-ng Core (LAN)`.
2. Verify PS4 H.264 and PS5 H.264, HEVC and HDR on compatible panels. On a
   v1 media TV confirm H.264 SDR. Check that the first picture appears, audio
   stays in sync and playback resumes after a blocked scene.
3. Check buttons, sticks, triggers, touch, motion and rumble on supported
   hardware. Change quality, disconnect, reconnect and request rest mode.
4. Choose PSN on a dual-route console, then test automatic fallback from a
   disconnected LAN. Verify PSN still works with the module absent. Repeat
   a local connection with the module absent to verify libchiaki fallback.

Compare frame gaps and feeder drops in Diagnostics. The Core path reports
socket drops and FEC/IDR counters as unavailable because the legacy session
does not own that socket.
