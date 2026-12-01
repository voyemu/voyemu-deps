# Voyemu dependencies

Pinned build and runtime assets for [Voyemu](https://github.com/voyemu/voyemu). Each release records the source and build provenance of its assets.

## Licensing

The MIT license in this repository covers Voyemu's own documentation and workflow code. Published artifacts retain their respective component licenses. See the notices, license files and source packages attached to or referenced by each release. QEMU builds include their corresponding source archive alongside the binary. This repository does not redistribute vehicle firmware.

## Mirror of third-party files

Releases `mirror-<sha8>` hold byte-for-byte copies of the third-party files that Voyemu pins, so every pin downloads from one source. `<sha8>` starts the SHA-256 of `src/app/mirror.json` of the tagged commit, which lists each file with its upstream URL, SHA-256 and license; each asset is named by its SHA-256 and upstream file name. Each release carries that manifest as `mirror.json`, `NOTICE.md` with the upstream URL, license and corresponding source of each asset, and `LICENSE-<id>.txt` with the text of each license. Files whose license forbids redistribution, such as the Android SDK packages under the Android Software Development Kit License Agreement, stay on their upstream hosts and are never mirrored. The `mirror` workflow of the tag downloads every file, checks its SHA-256, publishes the release and opens the pull request that points the pins of Voyemu at it.

## CI caches

The cache workflow runs on the default branch so resource tags can reuse those entries. For a new recipe, dispatch `caches.yml` with the full Voyemu source commit SHA and update the scheduled SHA when the resource tags change.
