#include "core/process.hpp"
#include "os/root_certificates.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace voyemu;

namespace {
void check(bool value, const std::string &message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
} // namespace

int main() try {
    const auto root = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
                      ("voyemu-ca-bundles-" + random_token());
    struct Cleanup {
        std::filesystem::path path;

        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    } cleanup{root};

    std::filesystem::create_directories(root / "directory.pem");
    std::ofstream(root / "second.pem") << "second";
    std::ofstream(root / "third.pem") << "third";
    std::filesystem::create_symlink(root / "third.pem", root / "linked.pem");
    std::filesystem::create_symlink(root / "absent.pem", root / "dangling.pem");

    // Absent files, directories and dangling links are skipped; the first regular file wins.
    check(os::first_ca_bundle({root / "absent.pem", root / "directory.pem", root / "dangling.pem",
                               root / "second.pem", root / "third.pem"}) == root / "second.pem",
          "first existing CA bundle not selected");
    // A distribution links its bundle into place.
    check(os::first_ca_bundle({root / "absent.pem", root / "linked.pem", root / "second.pem"}) ==
                  root / "linked.pem",
          "linked CA bundle not selected");
    check(os::first_ca_bundle({root / "absent.pem", root / "directory.pem"}).empty(),
          "missing CA bundle selected");
    check(os::first_ca_bundle({}).empty(), "CA bundle selected without candidates");

    const auto &bundles = os::linux_ca_bundles();
    check(!bundles.empty() && bundles.front() == "/etc/ssl/certs/ca-certificates.crt",
          "Debian CA bundle not tried first");

    // This host has a distribution CA bundle, which the backend reads as PEM certificates.
    check(os::root_certificates().find("-----BEGIN CERTIFICATE-----") != std::string::npos,
          "host CA bundle not read");
    std::cout << "Linux CA bundle selection passed\n";

    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';

    return 1;
}
