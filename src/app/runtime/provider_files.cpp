// The provider request protocol of every host; provider_files_posix.cpp and
// provider_files_windows.cpp hold the walks that reach provider files without links.
#include "provider_files.hpp"
#include "error.hpp"
#include "os/fs.hpp"

namespace voyemu::runtime::detail {
namespace {
[[noreturn]] void invalid() {
    throw VoyemuError("PROVIDER_INVALID", "invalid provider");
}
} // namespace

void provider_request(const std::filesystem::path &pending, const std::filesystem::path &request,
                      const std::string &bytes) {
    if (pending.filename().empty() || request.filename().empty() ||
        pending.parent_path() != request.parent_path() || pending == request ||
        bytes.size() > provider_request_limit) {
        invalid();
    }

    {
        os::ExclusiveFile file(pending, false, os::ExclusiveFile::Owner::current_user);

        if (!file.open() || !file.write(bytes.data(), bytes.size()) || !file.sync() ||
            !file.close()) {
            invalid();
        }
    }

    // A worker may already read a published request, so an existing one is never replaced.
    if (!os::rename_exclusive(pending, request) || !os::sync_directory(request.parent_path())) {
        invalid();
    }
}
} // namespace voyemu::runtime::detail
