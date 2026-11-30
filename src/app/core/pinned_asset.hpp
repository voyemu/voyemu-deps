#pragma once
#include "download.hpp"
#include <filesystem>
#include <string_view>
namespace voyemu {
// The environment variable through which a developer supplies locally built assets: one or more
// checksum lists in the format of sha256sum, separated by os::path_list_separator. Each line names
// a file by its SHA-256 and its path, relative to the directory of the list.
inline constexpr std::string_view local_assets_variable = "VOYEMU_LOCAL_ASSETS";
// The shared cache of the release assets of root, one <sha256>.blob per asset.
std::filesystem::path pinned_asset_cache(const std::filesystem::path &root);
// Installs the release asset that pin names, a {url, sha256} pin of toolchain.json built in CI and
// published as a release asset, into the asset cache of root and returns the verified file. The
// cache is keyed by the SHA-256 of the asset. Without a cached file it takes the file with that
// SHA-256 from a checksum list of VOYEMU_LOCAL_ASSETS, or else downloads the asset. Every caller
// gets the same behavior: a cached or local file is used offline, offline without one stops with
// DOWNLOAD_OFFLINE, an unpublished asset (HTTP 404) stops with ASSET_MISSING, and a network failure
// or a file that differs from its pin stops with its own error. Nothing is built.
std::filesystem::path install_pinned_asset(const std::filesystem::path &root,
                                           const DownloadPin &pin, bool offline,
                                           std::uint64_t reserve,
                                           const DownloadTransport &transport = {});
} // namespace voyemu
