#include "root_certificates.hpp"
#include "error.hpp"

namespace voyemu::os {
void append_pem_certificate(std::string &pem, std::span<const unsigned char> der) {
    static constexpr char alphabet[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;

    encoded.reserve((der.size() + 2) / 3 * 4);

    for (std::size_t i = 0; i < der.size(); i += 3) {
        const auto remaining = der.size() - i;
        const unsigned value = (unsigned{der[i]} << 16) |
                               (remaining > 1 ? unsigned{der[i + 1]} << 8 : 0) |
                               (remaining > 2 ? unsigned{der[i + 2]} : 0);
        encoded += alphabet[(value >> 18) & 63];
        encoded += alphabet[(value >> 12) & 63];
        encoded += remaining > 1 ? alphabet[(value >> 6) & 63] : '=';
        encoded += remaining > 2 ? alphabet[value & 63] : '=';
    }

    pem += "-----BEGIN CERTIFICATE-----\n";

    // PEM lines carry 64 characters.
    for (std::size_t i = 0; i < encoded.size(); i += 64) {
        pem.append(encoded, i, 64);
        pem += '\n';
    }

    pem += "-----END CERTIFICATE-----\n";
}

const std::string &root_certificates() {
    // A failed read throws out of the initialization, so the next download reads again.
    static const std::string certificates = [] {
        auto text = read_root_certificates();

        if (text.find("-----BEGIN CERTIFICATE-----") == std::string::npos) {
            throw VoyemuError("DOWNLOAD_TRUST",
                              "the host has no root certificate authorities for HTTPS");
        }

        return text;
    }();

    return certificates;
}
} // namespace voyemu::os
