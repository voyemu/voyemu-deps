#include "pinned_asset.hpp"
#include "check.hpp"
#include "logging.hpp"
#include "model.hpp"
#include "os/platform.hpp"
#include "os/process.hpp"
#include "process.hpp"
#include "progress.hpp"
#include <algorithm>
#include <fstream>
#include <optional>
#include <string>
namespace voyemu {
namespace {
std::filesystem::path utf8_path(std::string_view text) {
    return std::u8string(text.begin(), text.end());
}

// The local file that a checksum list of VOYEMU_LOCAL_ASSETS names for sha256, if any.
std::optional<std::filesystem::path> local_asset(std::string_view sha256) {
    std::string lists;

    for (const auto &[name, value] : os::environment_variables()) {
        if (name == local_assets_variable) {
            lists = value;
        }
    }

    for (std::size_t start = 0; start <= lists.size();) {
        const auto end = std::min(lists.find(os::path_list_separator, start), lists.size());
        const std::filesystem::path list =
                utf8_path(std::string_view(lists).substr(start, end - start));
        start = end + 1;

        if (list.empty()) {
            continue;
        }

        std::ifstream in(list, std::ios::binary);

        if (!in) {
            throw VoyemuError("ASSET_LOCAL", "checksum list of " +
                                                     std::string(local_assets_variable) +
                                                     " cannot be read: " + list.string());
        }

        // Lines of sha256sum: the SHA-256, a space, a space or the binary marker *, the file.
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            if (line.empty()) {
                continue;
            }

            if (line.size() < 67 || !sha256_text(line.substr(0, 64)) || line[64] != ' ' ||
                (line[65] != ' ' && line[65] != '*')) {
                throw VoyemuError("ASSET_LOCAL", "checksum list line is not in the format of "
                                                 "sha256sum: " +
                                                         list.string());
            }

            if (line.compare(0, 64, sha256) == 0) {
                const auto file = utf8_path(std::string_view(line).substr(66));

                return file.is_absolute() ? file : list.parent_path() / file;
            }
        }
    }

    return std::nullopt;
}
} // namespace

std::filesystem::path pinned_asset_cache(const std::filesystem::path &root) {
    return root / ".local/toolchains/downloads/assets";
}

std::filesystem::path install_pinned_asset(const std::filesystem::path &root,
                                           const DownloadPin &pin, bool offline,
                                           std::uint64_t reserve,
                                           const DownloadTransport &transport) {
    const auto cache = pinned_asset_cache(root), blob = cache / (pin.sha256 + ".blob");

    if (!std::filesystem::exists(std::filesystem::symlink_status(blob)) &&
        sha256_text(pin.sha256)) {
        if (const auto local = local_asset(pin.sha256)) {
            // A developer build of the asset enters the cache only with the bytes of the pin.
            if (!std::filesystem::is_regular_file(*local) ||
                std::filesystem::file_size(*local) > pin.maximum_bytes) {
                throw VoyemuError("ASSET_LOCAL",
                                  "local asset is not a bounded ordinary file: " + local->string());
            }

            ensure_private_directory(cache);
            const auto temporary = cache / (".part-" + random_token());
            struct Cleanup {
                std::filesystem::path path;

                ~Cleanup() {
                    std::error_code ignored;
                    std::filesystem::remove(path, ignored);
                }
            } cleanup{temporary};
            std::filesystem::copy_file(*local, temporary);

            if (sha256_file(temporary) != pin.sha256) {
                throw VoyemuError("ASSET_LOCAL",
                                  "local asset differs from its SHA-256: " + local->string());
            }

            std::filesystem::rename(temporary, blob);
            auto names = download_names(pin);
            names["path"] = local->string();
            progress::report("asset_local", names);
            logging::write(logging::Level::info, "download", "local asset installed",
                           {{"file", local->string()}, {"sha256", pin.sha256}});
        }
    }

    try {
        return download_pinned(pin, cache, offline, reserve, transport).file;
    } catch (const DownloadHttpError &error) {
        if (error.status() != 404) {
            throw;
        }

        auto names = download_names(pin);
        names["url"] = pin.url;

        throw cli::LocalizedError("ASSET_MISSING", "error.asset_missing", progress::named(names));
    }
}
} // namespace voyemu
