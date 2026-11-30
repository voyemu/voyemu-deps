#include "pinned_asset.hpp"
#include "model.hpp"
#include "os/https.hpp"
#include "process.hpp"
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace voyemu;
namespace {
void check(bool value, const std::string &label) {
    if (!value) {
        throw std::runtime_error("check failed: " + label);
    }
}

std::string failure(const std::function<void()> &action) {
    try {
        action();
    } catch (const std::exception &error) {
        return error.what();
    }

    return {};
}

std::string text(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);

    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
} // namespace

int main(int argc, char **) {
    try {
        check(argc == 1, "usage: no arguments");
        const auto scratch = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
                             ("voyemu-pinned-asset-" + random_token());
        ensure_private_directory(scratch);
        struct Cleanup {
            std::filesystem::path path;

            ~Cleanup() {
                std::error_code ignored;
                std::filesystem::remove_all(path, ignored);
            }
        } cleanup{scratch};
        const std::string bytes = "pinned asset\n";
        const DownloadPin pin{"https://github.com/voyemu/voyemu-deps/releases/download/x-0/asset",
                              sha256_bytes(bytes), 1024};
        int served = 0;
        const DownloadTransport serve = [&](const DownloadPin &, const DownloadSink &sink) {
            ++served;
            sink(bytes);
        };
        const DownloadTransport missing = [](const DownloadPin &, const DownloadSink &) {
            throw os::HttpsFailure(os::HttpsFailure::Kind::status, 404, "fixture");
        };
        const DownloadTransport unreachable = [](const DownloadPin &, const DownloadSink &) {
            throw os::HttpsFailure(os::HttpsFailure::Kind::unreachable, 0, "fixture");
        };

        // Every asset fails the same way without a cached file.
        const auto empty = scratch / "empty";
        check(failure([&] {
                  install_pinned_asset(empty, pin, false, 0, missing);
              }).starts_with("ASSET_MISSING:"),
              "an unpublished asset is ASSET_MISSING");
        check(failure([&] {
                  install_pinned_asset(empty, pin, false, 0, unreachable);
              }).starts_with("DOWNLOAD_HTTP: no connection"),
              "a network failure keeps its error");
        check(failure([&] {
                  install_pinned_asset(empty, pin, true, 0, serve);
              }).starts_with("DOWNLOAD_OFFLINE:") &&
                      served == 0,
              "offline without a cached asset is DOWNLOAD_OFFLINE");
        check(!std::filesystem::exists(pinned_asset_cache(empty) / (pin.sha256 + ".blob")),
              "a failed installation caches nothing");
        std::cout << "PASS missing\n";

        // The cache is keyed by the SHA-256 of the asset and serves offline.
        const auto downloaded = scratch / "downloaded";
        const auto blob = install_pinned_asset(downloaded, pin, false, 0, serve);
        check(blob == pinned_asset_cache(downloaded) / (pin.sha256 + ".blob") && served == 1 &&
                      text(blob) == bytes,
              "the downloaded asset is cached by its SHA-256");
        check(install_pinned_asset(downloaded, pin, true, 0, missing) == blob && served == 1,
              "a cached asset is used offline");
        auto other = pin;
        other.url = "https://github.com/voyemu/voyemu-deps/releases/download/x-1/renamed";
        check(install_pinned_asset(downloaded, other, true, 0, missing) == blob,
              "the cache key is the SHA-256, not the URL");
        std::cout << "PASS cache\n";

        return 0;
    } catch (const std::exception &error) {
        std::cerr << "FAIL " << error.what() << '\n';

        return 1;
    }
}
