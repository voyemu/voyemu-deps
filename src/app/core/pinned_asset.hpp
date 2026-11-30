#pragma once
#include "download.hpp"
#include <filesystem>
namespace voyemu {
// The shared cache of the release assets of root, one <sha256>.blob per asset.
std::filesystem::path pinned_asset_cache(const std::filesystem::path &root);
// Installs the release asset that pin names, a {url, sha256} pin of toolchain.json built in CI and
// published as a release asset, into the asset cache of root and returns the verified file. The
// cache is keyed by the SHA-256 of the asset. Every caller gets the same behavior: a cached file is
// used offline, offline without one stops with DOWNLOAD_OFFLINE, an unpublished asset (HTTP 404)
// stops with ASSET_MISSING, and a network failure or a file that differs from its pin stops with
// its own error. Nothing is built.
std::filesystem::path install_pinned_asset(const std::filesystem::path &root,
                                           const DownloadPin &pin, bool offline,
                                           std::uint64_t reserve,
                                           const DownloadTransport &transport = {});
} // namespace voyemu
