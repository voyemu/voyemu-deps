#pragma once
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace voyemu::os {
// The root certificate authorities that this host trusts for TLS servers, as concatenated PEM
// certificates, read once per process; throws DOWNLOAD_TRUST when the host has none.
const std::string &root_certificates();
// The host backend of root_certificates: the system ROOT store on Windows, the trust settings of
// the system, admin and user domains on macOS, the distribution CA bundle on Linux; returns an
// empty text or throws DOWNLOAD_TRUST when they cannot be read.
std::string read_root_certificates();
// Appends one DER certificate to pem as a PEM CERTIFICATE block.
void append_pem_certificate(std::string &pem, std::span<const unsigned char> der);
// The first regular file among candidates, empty when there is none, and the CA bundle files of
// the Linux distributions in the order that the Linux backend tries them. Linux backend.
std::filesystem::path first_ca_bundle(const std::vector<std::filesystem::path> &candidates);
const std::vector<std::filesystem::path> &linux_ca_bundles();
} // namespace voyemu::os
