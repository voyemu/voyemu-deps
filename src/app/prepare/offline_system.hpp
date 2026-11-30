#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <vector>
namespace voyemu {
// The file type a file_contexts specification may restrict itself to.
enum class FileContextType {
    any,
    regular,
    directory,
    symlink,
    block,
    character,
    fifo,
    socket
};
// SELinux file_contexts with the lookup of the libselinux file backend that restorecon uses:
// the specifications of all sources in load order, with those without regular expression
// characters moved behind the others, are checked from the last to the first; the first one whose
// anchored expression matches the path and whose type is absent or that of the file decides.
class FileContexts {
public:
    // Sources in the load order of the guest, such as plat_file_contexts before
    // vendor_file_contexts. Fails with OFFLINE_SYSTEM on a malformed line, an unknown type or two
    // different contexts for the same expression and an overlapping type.
    explicit FileContexts(const std::vector<std::string_view> &sources);
    // The context of path, nothing for <<none>> or when no specification matches.
    std::optional<std::string> label(std::string_view path, FileContextType type) const;

    std::size_t size() const {
        return specs.size();
    }

private:
    struct Spec {
        std::string expression, context;
        FileContextType type{};
        bool literal{};
        mutable std::optional<std::regex> compiled;
    };
    std::vector<Spec> specs;
};
// One entry of the manifest of the offline-system e2fs helper.
struct OfflineSystemEntry {
    enum class Kind {
        directory,
        file,
        remove
    };
    Kind kind{};
    // A path inside the filesystem.
    std::string path;
    unsigned mode{}, uid{}, gid{};
    std::string label, sha256;
    std::filesystem::path source;
};
struct OfflineSystemManifest {
    // The block count to grow the filesystem to first, or 0.
    std::uint64_t grow_blocks{};
    std::vector<OfflineSystemEntry> entries;
};
// The manifest text the helper reads; fails with OFFLINE_SYSTEM on a value the helper rejects.
std::string offline_system_manifest_text(const OfflineSystemManifest &manifest);
// A file to place in the guest, at a guest path such as /system/lib64/x.so.
struct OfflineSystemFile {
    std::string target;
    std::filesystem::path source;
    std::string sha256;
    unsigned mode{0644}, uid{}, gid{};
    // The context the file must get, when the profile declares one.
    std::string context;
};
// What the image already holds at a filesystem path.
enum class OfflineSystemNode {
    absent,
    directory,
    regular,
    other
};
// Plans the files of one filesystem mounted at guest_root ("" for a system-as-root image whose
// root is /, "/vendor" for a vendor image): each missing parent becomes a directory 0755 0:0,
// files sorted by target follow their parents, and every label comes from contexts by the guest
// path. Fails with OFFLINE_SYSTEM when a target is outside guest_root, a parent is not a
// directory, a path has no context or a declared context differs.
OfflineSystemManifest
plan_offline_system(const std::vector<OfflineSystemFile> &files, std::string_view guest_root,
                    const FileContexts &contexts,
                    const std::function<OfflineSystemNode(const std::string &)> &node);
} // namespace voyemu
