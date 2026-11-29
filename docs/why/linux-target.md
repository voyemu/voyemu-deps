# Linux x64 as a host

## Decision

Linux x64 is a host like macOS on Apple Silicon and Windows x64. The launcher targets glibc 2.34. HTTPS on every host, Linux included, goes through one implementation: the pinned curl with nghttp2 and Mbed TLS, linked statically into the launcher, trusting the root certificate authorities of the host. On Linux these are the CA bundle of the distribution. For APK signing Linux loads OpenSSL 3 libcrypto (`libcrypto.so.3`) of the system.

## Context

Many developers and CI runners work on Linux. RHEL 9, Ubuntu 22.04 and Debian 12 ship glibc 2.34 or newer together with a CA bundle and OpenSSL 3. Distributions build their libcurl with different TLS libraries, resolvers, proxy support and certificate paths, and a minimal installation may have no libcurl at all. The pinned Android Emulator on Linux x64 requires an x86_64 Android system image for Passion multimedia. The [Passion `x86` target](../profiles/passion-11-russian-20260403-2.1.4.80.md#x86-target) uses that ABI with hardware acceleration and the host GPU.

## Alternatives

**Linux only as a build and test target.** The shared code would compile and pass its tests on Linux, but Linux users could not prepare or run machines.

**The HTTPS stack of each host: the system libcurl on Linux and macOS, WinHTTP on Windows.** Each host would get TLS updates from its vendor, but downloads would behave differently on each host and each distribution, a host without libcurl could not download, and Windows would keep a second HTTP implementation with its own redirect, timeout and error handling.

**A pinned TLS library with its own certificate authorities.** Voyemu would carry a CA list and would not follow the certificate authorities that the user or the administrator of the host trusts.

## Argument

The [single implementation](single-implementation.md) keeps host code in thin `os/` backends, so Linux adds backends instead of branches in shared code. One pinned curl gives every host the same redirects, timeouts, proxy handling and errors, and the SDK media client already uses it for HTTP/2. Mbed TLS builds with the Zig toolchain on all three hosts and is small. The only HTTPS code that differs between hosts is the backend that reads the root certificate authorities, so the trust of the host still applies. Voyemu updates the curl, nghttp2 and Mbed TLS pins when their vulnerabilities are published, as for every [pin](pins.md). The same Linux runner runs clang-tidy over the shared code and cross-builds the Windows executable with the [Zig toolchain](zig-toolchain.md).

## Consequences

Linux has its own `os/` backends: `root_certificates_linux` reads the first CA bundle of the usual distribution paths, such as `/etc/ssl/certs/ca-certificates.crt` and `/etc/pki/tls/certs/ca-bundle.crt`, and `rsa_linux` loads libcrypto. Without a CA bundle downloads stop with `DOWNLOAD_TRUST`, without libcrypto `build` stops with `APK_CRYPTO_LIBRARY`; see [deps](../how/preparation.md#deps). The QNX engine runs the cluster with single-thread TCG and the clock of the Windows engine and keeps the guest RAM in a shared file, as on macOS; it is QEMU from the `linux_x64` recipe of `src/app/qnx-host.json`. The graphics worker runs ANGLE of the pinned Emulator on its Vulkan backend, which renders through the Vulkan driver of the system with or without a display server. The window opens on X11 or Wayland through SDL3, which loads the X11, Wayland, xkbcommon and libdecor libraries of the system. [Build](../dev/build.md) gives the toolchain files and the glibc baseline.
