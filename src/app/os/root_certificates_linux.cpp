#include "error.hpp"
#include "root_certificates.hpp"
#include <fstream>
#include <iterator>
#include <system_error>

namespace voyemu::os {
const std::vector<std::filesystem::path> &linux_ca_bundles() {
    // Debian, Ubuntu, Arch and Gentoo; Fedora and RHEL; openSUSE; the extracted bundle of RHEL and
    // CentOS; Alpine.
    static const std::vector<std::filesystem::path> bundles{
            "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
            "/etc/ssl/ca-bundle.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
            "/etc/ssl/cert.pem"};

    return bundles;
}

std::filesystem::path first_ca_bundle(const std::vector<std::filesystem::path> &candidates) {
    for (const auto &candidate : candidates) {
        std::error_code error;

        // A distribution links its bundle into place, so the link target counts.
        if (std::filesystem::is_regular_file(candidate, error)) {
            return candidate;
        }
    }

    return {};
}

// The distribution CA bundle that the system TLS libraries of Linux read.
std::string read_root_certificates() {
    const auto bundle = first_ca_bundle(linux_ca_bundles());

    if (bundle.empty()) {
        throw VoyemuError("DOWNLOAD_TRUST",
                          "a distribution CA bundle is required for HTTPS; install the "
                          "ca-certificates package");
    }

    std::ifstream input(bundle, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

    if (!input.good() && !input.eof()) {
        throw VoyemuError("DOWNLOAD_TRUST", "CA bundle unreadable: " + bundle.string());
    }

    return text;
}
} // namespace voyemu::os
