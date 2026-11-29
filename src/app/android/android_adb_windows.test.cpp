#include "android_adb_test_host.hpp"
#include "os/state_file.hpp"
#include <stdexcept>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

std::string read_probe_output(const std::filesystem::path &path) {
    // The child may still hold its output open; the state reader shares it.
    auto file = voyemu::os::read_state_file(path, 4096);

    if (file.status != voyemu::os::StateRead::Status::read) {
        throw std::runtime_error("unreadable probe output");
    }

    return std::move(file.bytes);
}

bool await_probe_child(std::int64_t pid) {
    const HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));

    if (!child) {
        return false;
    }

    const auto terminal = WaitForSingleObject(child, 5000);
    CloseHandle(child);

    return terminal == WAIT_OBJECT_0;
}
