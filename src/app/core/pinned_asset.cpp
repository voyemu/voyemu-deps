#include "pinned_asset.hpp"
#include "progress.hpp"
namespace voyemu {
std::filesystem::path pinned_asset_cache(const std::filesystem::path &root) {
    return root / ".local/toolchains/downloads/assets";
}

std::filesystem::path install_pinned_asset(const std::filesystem::path &root,
                                           const DownloadPin &pin, bool offline,
                                           std::uint64_t reserve,
                                           const DownloadTransport &transport) {
    const auto cache = pinned_asset_cache(root);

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
