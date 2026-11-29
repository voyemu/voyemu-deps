// The provider request protocol behaves the same on every host: a durable new request beside its
// final name, no replacement of an existing request and one size limit.
#include "provider_files.hpp"
#include "error.hpp"
#include "model.hpp"
#include "process.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
using namespace voyemu;
using namespace voyemu::runtime;

namespace {
std::string text(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);

    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write(const std::filesystem::path &path, const std::string &bytes) {
    std::ofstream out(path, std::ios::binary);

    out << bytes;
    assert(out.good());
}

template <class F> void refused(const char *name, F f) {
    try {
        f();
    } catch (const VoyemuError &error) {
        if (error.code() == "PROVIDER_INVALID") {
            return;
        }

        std::cerr << name << ": " << error.what() << '\n';
    }

    std::cerr << name << ": PROVIDER_INVALID expected\n";
    std::exit(1);
}
} // namespace

int main(int argc, char **argv) try {
    assert(argc == 2);
    std::filesystem::create_directories(argv[1]);
    const auto root = std::filesystem::canonical(argv[1]) / ("provider-files-" + random_token());
    ensure_private_directory(root);
    struct Cleanup {
        std::filesystem::path path;

        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    } cleanup{root};
    const auto pending = root / "request.pending", request = root / "request.json";

    detail::provider_request(pending, request, "{\"schema\":1}");
    assert(text(request) == "{\"schema\":1}" && !std::filesystem::exists(pending));

    // An existing request stays as it was; the pending copy is left for the caller's cleanup.
    refused("existing request", [&] {
        detail::provider_request(pending, request, "{\"schema\":2}");
    });
    assert(text(request) == "{\"schema\":1}");
    std::filesystem::remove(pending);

    // A leftover pending file is never reused.
    const auto second = root / "second.json";
    write(pending, "stale");
    refused("existing pending", [&] {
        detail::provider_request(pending, second, "{}");
    });
    assert(text(pending) == "stale" && !std::filesystem::exists(second));
    std::filesystem::remove(pending);

    refused("request over the limit", [&] {
        detail::provider_request(pending, second,
                                 std::string(detail::provider_request_limit + 1, 'x'));
    });
    assert(!std::filesystem::exists(pending) && !std::filesystem::exists(second));
    detail::provider_request(pending, second, std::string(detail::provider_request_limit, 'x'));
    assert(text(second).size() == detail::provider_request_limit);

    const auto other = root / "other";
    ensure_private_directory(other);
    refused("pending in another directory", [&] {
        detail::provider_request(other / "request.pending", root / "third.json", "{}");
    });
    assert(!std::filesystem::exists(other / "request.pending") &&
           !std::filesystem::exists(root / "third.json"));

    std::cout << "provider files: ok\n";

    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';

    return 1;
}
