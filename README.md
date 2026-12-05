# Voyemu dependencies

Pinned build and runtime assets for [Voyemu](https://github.com/voyemu/voyemu). Each release records the source and build provenance of its assets.

## Licensing

The MIT license in this repository covers Voyemu's own documentation and workflow code. Published artifacts retain their respective component licenses. See the notices, license files and source packages attached to or referenced by each release. QEMU builds include their corresponding source archive alongside the binary. This repository does not redistribute vehicle firmware.

## Releases

The assets workflow of `voyemu/voyemu` builds the Java helper and runtimes, guest Java, native Android components, QNX guest modules, e2fsprogs image helpers, Uncrustify, the development kernels and the QNX engines on every push and publishes changed files as the release `<kind>-<key8>`, tagged on the source commit, where `<key8>` starts the input key of the build. This repository runs no workflows. Earlier releases named by the SHA-256 of their asset stay for the commits that pin them.

## Mirror of third-party files

The permanent releases `mirror-0` to `mirror-f` hold byte-for-byte copies of the third-party files that Voyemu pins, so every pin downloads from one source. Each asset is named by its SHA-256 and upstream file name and lives in the release of the first digit of its SHA-256, so its URL never changes. The release `mirror` holds the index `mirror.json` with the upstream URL, SHA-256 and license of each file, `NOTICE.md` with the corresponding source of each asset and `LICENSE-<id>.txt` with the text of each license. Files whose license forbids redistribution, such as the Android SDK packages under the Android Software Development Kit License Agreement, stay on their upstream hosts and are never mirrored. The mirror workflow of `voyemu/voyemu` uploads the files that a pushed manifest adds. The earlier releases `mirror-<sha8>` stay for the commits that name them.
