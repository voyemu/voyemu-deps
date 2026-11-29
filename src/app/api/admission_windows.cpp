#include "../platform/wine_native_backend_windows.hpp"
#include "admission_store.hpp"
#include "error.hpp"
#include "os/current_user_windows.hpp"
#include "os/fs.hpp"
#include "process.hpp"
#include <cstdlib>
#include <stdexcept>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <memory>
#include <vector>

namespace voyemu::api::admission {
namespace {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;

    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}

    ~Handle() {
        if (value != INVALID_HANDLE_VALUE) {
            CloseHandle(value);
        }
    }

    Handle(const Handle &) = delete;
};
struct Identity {
    os::CurrentUser user;
    os::TrustedAccounts accounts;

    Identity() {
        if (user.read() != os::CurrentUser::Reading::read || !accounts.create()) {
            fail();
        }
    }

    PSID sid() {
        return user.sid();
    }

    bool trusted(PSID value) {
        return EqualSid(value, sid()) || accounts.contains(value);
    }
};

bool is_system_volume_root(const BY_HANDLE_FILE_INFORMATION &info) {
    wchar_t windows[MAX_PATH]{};
    const auto size = GetSystemWindowsDirectoryW(windows, MAX_PATH);

    if (!size || size >= MAX_PATH) {
        return false;
    }

    wchar_t root[MAX_PATH]{};

    if (!GetVolumePathNameW(windows, root, MAX_PATH)) {
        return false;
    }

    const Handle system_root(CreateFileW(
            root, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    BY_HANDLE_FILE_INFORMATION system_info{};

    return system_root.value != INVALID_HANDLE_VALUE &&
           GetFileInformationByHandle(system_root.value, &system_info) &&
           info.dwVolumeSerialNumber == system_info.dwVolumeSerialNumber &&
           info.nFileIndexHigh == system_info.nFileIndexHigh &&
           info.nFileIndexLow == system_info.nFileIndexLow;
}

void check(HANDLE file, bool directory = false, bool parent = false,
           const std::filesystem::path *volume = nullptr, bool volume_root = false) {
    BY_HANDLE_FILE_INFORMATION info{};

    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
        (!directory && info.nNumberOfLinks != 1)) {
        throw VoyemuError("ADMISSION_STATE", "ordinary non-reparse storage required");
    }

    // Wine reports the anonymous logon owner for every node of the DOS volume mapped to the Unix
    // root, so on a Wine host that whole volume is exempt; ordinary non-reparse storage,
    // single-link files and every other volume keep their owner and DACL checks.
    if (volume && wine_native_host() && wine_native_unix_path(*volume) == "/") {
        return;
    }

    Identity identity;
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;

    if (GetSecurityInfo(file, SE_FILE_OBJECT,
                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr,
                        &acl, nullptr, &descriptor) != ERROR_SUCCESS) {
        fail();
    }

    struct Release {
        PSECURITY_DESCRIPTOR value;

        ~Release() {
            if (value) {
                LocalFree(value);
            }
        }
    } release{descriptor};

    const bool system_root = volume_root && is_system_volume_root(info);
    PSID installer = nullptr;

    if (system_root &&
        !ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464",
                                &installer)) {
        fail();
    }

    const Release installer_release{installer};
    const bool installer_owns_root = owner && installer && EqualSid(owner, installer);

    if (!owner || !acl ||
        (parent ? !identity.trusted(owner) && !installer_owns_root
                : !EqualSid(owner, identity.sid()))) {
        throw VoyemuError("ADMISSION_STATE", "storage owner or DACL differs");
    }

    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void *raw = nullptr;

        if (!GetAce(acl, i, &raw)) {
            fail();
        }

        const auto *header = static_cast<const ACE_HEADER *>(raw);

        if (header->AceFlags & INHERIT_ONLY_ACE) {
            continue;
        }

        if (header->AceType == ACCESS_DENIED_ACE_TYPE) {
            continue;
        }

        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) {
            fail();
        }

        const auto *ace = static_cast<const ACCESS_ALLOWED_ACE *>(raw);
        auto mutation = GENERIC_ALL | GENERIC_WRITE | WRITE_DAC | WRITE_OWNER | DELETE |
                        FILE_DELETE_CHILD | FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA |
                        FILE_WRITE_ATTRIBUTES;

        // Windows allows ordinary users to create subdirectories at the system volume
        // root. Every descendant is opened and checked separately; replacement, deletion
        // and all other foreign mutations remain forbidden at the root.
        if (system_root) {
            mutation &= ~FILE_ADD_SUBDIRECTORY;
        }

        const auto trustee = const_cast<DWORD *>(&ace->SidStart);

        if (!identity.trusted(trustee) && !(installer && EqualSid(trustee, installer)) &&
            (!parent || (ace->Mask & mutation))) {
            throw VoyemuError("ADMISSION_STATE", parent ? "writable foreign parent ACL"
                                                        : "foreign access in private receipt ACL");
        }
    }
}

struct PrivateSecurity {
    Identity identity;
    PACL acl = nullptr;
    SECURITY_DESCRIPTOR descriptor{};
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};

    PrivateSecurity() {
        EXPLICIT_ACCESSW access{};
        access.grfAccessPermissions = FILE_ALL_ACCESS;
        access.grfAccessMode = SET_ACCESS;
        access.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
        access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        access.Trustee.TrusteeType = TRUSTEE_IS_USER;
        access.Trustee.ptstrName = static_cast<LPWSTR>(identity.sid());

        if (SetEntriesInAclW(1, &access, nullptr, &acl) != ERROR_SUCCESS) {
            fail();
        }

        if (!InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
            !SetSecurityDescriptorOwner(&descriptor, identity.sid(), FALSE) ||
            !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
            !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) {
            LocalFree(acl);
            acl = nullptr;
            fail();
        }
    }

    ~PrivateSecurity() {
        if (acl) {
            LocalFree(acl);
        }
    }
};
struct Directory {
    std::filesystem::path path;
    std::vector<std::unique_ptr<Handle>> ancestry;

    Directory(const std::filesystem::path &directory, bool create) : path(directory) {
        if (!path.is_absolute() || path.filename().empty()) {
            fail();
        }

        PrivateSecurity security;
        auto current = path.root_path();
        const std::filesystem::path drive_root = path.root_path();
        auto claim = [&](bool leaf, bool volume_root = false) {
            auto file = std::make_unique<Handle>(CreateFileW(
                    current.c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | (volume_root ? 0 : FILE_FLAG_OPEN_REPARSE_POINT),
                    nullptr));

            if (file->value == INVALID_HANDLE_VALUE) {
                fail();
            }

            check(file->value, true, !leaf, &drive_root, volume_root);
            ancestry.push_back(std::move(file));
        };
        // Resolve the DOS drive mapping once, then reject reparses in every path component.
        claim(false, true);

        for (const auto &component : path.relative_path()) {
            current /= component;

            if (create && !CreateDirectoryW(current.c_str(), &security.attributes) &&
                GetLastError() != ERROR_ALREADY_EXISTS) {
                fail();
            }

            claim(current == path);
        }
    }
};

std::string read(HANDLE file) {
    check(file);
    LARGE_INTEGER size{}, start{};

    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > record_limit ||
        !SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) {
        fail();
    }

    std::string text(static_cast<std::size_t>(size.QuadPart), '\0');
    std::size_t offset = 0;

    while (offset < text.size()) {
        DWORD count = 0;

        if (!ReadFile(file, text.data() + offset, static_cast<DWORD>(text.size() - offset), &count,
                      nullptr) ||
            !count) {
            fail();
        }

        offset += count;
    }

    return text;
}

void write(HANDLE file, const std::string &text) {
    if (text.size() > record_limit) {
        fail();
    }

    LARGE_INTEGER start{};

    if (!SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) {
        fail();
    }

    std::size_t offset = 0;

    while (offset < text.size()) {
        DWORD count = 0;

        if (!WriteFile(file, text.data() + offset, static_cast<DWORD>(text.size() - offset), &count,
                       nullptr) ||
            !count) {
            fail();
        }

        offset += count;
    }

    if (!SetEndOfFile(file) || !FlushFileBuffers(file)) {
        fail();
    }
}

struct Locked {
    Directory dir;
    bool created = false;
    Handle reservation;

    Locked(const std::filesystem::path &path, const std::string &file, bool create)
        : dir(path, false) {
        const auto filename = path / file;
        PrivateSecurity security;

        if (create) {
            reservation.value = CreateFileW(
                    filename.c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, &security.attributes, CREATE_NEW,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH,
                    nullptr);
            created = reservation.value != INVALID_HANDLE_VALUE;

            if (!created && GetLastError() != ERROR_FILE_EXISTS &&
                GetLastError() != ERROR_ALREADY_EXISTS) {
                fail();
            }
        }

        if (!created) {
            reservation.value = CreateFileW(
                    filename.c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH,
                    nullptr);
        }

        if (reservation.value == INVALID_HANDLE_VALUE) {
            fail();
        }

        check(reservation.value);
        OVERLAPPED position{};

        if (!LockFileEx(reservation.value, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD,
                        &position)) {
            fail();
        }
    }
};
} // namespace

struct Reservation::Impl {
    Locked lock;

    Impl(const std::filesystem::path &store, const std::string &file, bool create)
        : lock(store, file, create) {}
};

void Reservation::ImplDelete::operator()(Impl *impl) const noexcept {
    delete impl;
}

void open_store_directory(const std::filesystem::path &store, bool create) {
    Directory directory_handle(store, create);
}

bool store_entry_exists(const std::filesystem::path &store, const std::string &file) {
    Directory directory(store, false);
    const auto path = store / file;
    const auto attributes = GetFileAttributesW(path.c_str());

    if (attributes == INVALID_FILE_ATTRIBUTES) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            return false;
        }

        fail();
    }

    return true;
}

Reservation::Impl *Reservation::open(const std::filesystem::path &store, const std::string &file,
                                     bool create) {
    return new Impl(store, file, create);
}

bool Reservation::created() const {
    return impl_->lock.created;
}

std::string Reservation::read_reservation() {
    return read(impl_->lock.reservation.value);
}

void Reservation::write_reservation(const std::string &text) {
    write(impl_->lock.reservation.value, text);
}

std::optional<std::string> Reservation::read_entry(const std::string &file) {
    const auto filename = impl_->lock.dir.path / file;
    Handle entry(CreateFileW(filename.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));

    if (entry.value == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            return std::nullopt;
        }

        fail();
    }

    return read(entry.value);
}

void Reservation::create_durable(const std::string &file, const std::string &text) {
    PrivateSecurity security;
    const auto filename = impl_->lock.dir.path / file;
    Handle created(CreateFileW(filename.c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL, 0,
                               &security.attributes, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT |
                                       FILE_FLAG_WRITE_THROUGH,
                               nullptr));

    if (created.value == INVALID_HANDLE_VALUE) {
        fail();
    }

    check(created.value);
    write(created.value, text);
}

void Reservation::replace(const std::string &from, const std::string &to) {
    if (!os::replace_file(impl_->lock.dir.path / from, impl_->lock.dir.path / to)) {
        fail();
    }
}

void Reservation::flush_directory() {
    if (!os::sync_directory(impl_->lock.dir.path)) {
        fail();
    }
}
} // namespace voyemu::api::admission
