#pragma once
#include "model.hpp"
namespace voyemu {
const Json &qnx_host_catalog();
// Installs the pinned host engine without administrator access.
Json install_qnx_host(const std::filesystem::path &root, bool offline = false,
                      std::uint64_t reserve_bytes = 20ULL << 30);
// Why deps cannot install the QNX engine of this host, empty when it can: while the prebuilt pin is
// pending and no engine is cached, where deps throws QNX_HOST_ASSET_MISSING.
std::string qnx_host_unavailable(const std::filesystem::path &root);

// Single shared host binding file: macOS or Linux factory keys at the top level, the Windows
// binding under the "windows" section.
inline std::filesystem::path qnx_host_bindings_path(const std::filesystem::path &root) {
    return root / ".local/toolchains/installed.json";
}

// Platform view over the shared binding document: on Windows the "windows" section, else the flat
// document; the flat document elsewhere.
Json qnx_host_binding_view(const std::filesystem::path &root, const Json &shared);
// Creates local paths and pins from this installation's tools; never replaces explicit bindings.
Json ensure_qnx_host_bindings(const std::filesystem::path &root, bool offline = false);
// Installs the QNX engine of this host from the published asset of its prebuilt pin in
// qnx-host.json and throws QNX_HOST_ASSET_MISSING while that asset is not published; the launcher
// never builds the engine. Each host compiles only its own definition: qnx_host_posix.cpp or
// qnx_host_windows.cpp.
Json install_qnx_host_engine(const std::filesystem::path &, bool, std::uint64_t);
// The DT_NEEDED libraries of an x86-64 ELF executable, in file order.
std::vector<std::string> qnx_host_elf_needed(const std::filesystem::path &file);
} // namespace voyemu
