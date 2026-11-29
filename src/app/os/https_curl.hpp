#pragma once
#include "https.hpp"

namespace voyemu::os {
// https_get that trusts the PEM certificate authorities in authorities instead of those of the
// host, for tests against a local server.
void https_get_trusting(const std::string &authorities, const std::string &url,
                        const std::vector<std::string> &headers,
                        const std::function<void(std::string_view)> &sink,
                        const std::function<void(std::uint64_t)> &length = {});
} // namespace voyemu::os
