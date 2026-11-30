#include "offline_system.hpp"
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
using namespace voyemu;

namespace {
void check(bool value, const char *message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

bool rejected(const std::function<void()> &call, std::string_view message) {
    try {
        call();
    } catch (const std::exception &error) {
        const std::string_view text = error.what();

        return text.starts_with("OFFLINE_SYSTEM: ") && text.find(message) != std::string::npos;
    }

    return false;
}

std::string label(const FileContexts &contexts, std::string_view path,
                  FileContextType type = FileContextType::regular) {
    return contexts.label(path, type).value_or("-");
}

// A plat_file_contexts in the shape of the API30 one, followed by lines a profile patch appends.
constexpr std::string_view plat = R"(###########################################
# Root
/                   u:object_r:rootfs:s0
/system(/.*)?       u:object_r:system_file:s0
/system/bin/sh      -- u:object_r:shell_exec:s0
/system/bin/toybox  -- u:object_r:toolbox_exec:s0
/system/bin/hw(/.*)?    u:object_r:system_file:s0
/system/lib(64)?(/.*)?  u:object_r:system_lib_file:s0
/system/lib(64)?/arm(64)?(/.*)? u:object_r:system_lib_file:s0
/system/etc/selinux(/.*)?       u:object_r:sepolicy_file:s0
/system/bin/.*\.sh  -- u:object_r:system_script_exec:s0
/system/etc/voyemu(/.*)?   -d u:object_r:system_file:s0
/system/vendor(/.*)?     <<none>>
/system/bin/voyemu-early-inputs u:object_r:can_early_inputs_exec:s0
/system/etc/voyemu/hybrid-nvram\.img u:object_r:can_early_input_file:s0
)";
constexpr std::string_view vendor = R"(/(vendor|system/vendor)/bin/hw(/.*)? u:object_r:hal_exec:s0
/system/bin/hw/.*   u:object_r:vendor_override_exec:s0
)";
} // namespace

int main() {
    try {
        // An absolute source path of this host.
        const auto host = std::filesystem::absolute("host").generic_string();
        const FileContexts contexts({plat, vendor});
        check(contexts.size() == 15, "every specification of both sources loads");

        // The last matching regular expression of all sources decides.
        check(label(contexts, "/system/framework/x.jar") == "u:object_r:system_file:s0",
              "general system file context");
        check(label(contexts, "/system/lib64/libc.so") == "u:object_r:system_lib_file:s0",
              "later expression wins over the general one");
        check(label(contexts, "/system/bin/hw/android.hidl") ==
                      "u:object_r:vendor_override_exec:s0",
              "a later source overrides an earlier expression");
        check(label(contexts, "/vendor/bin/hw/x") == "u:object_r:hal_exec:s0",
              "alternation in an expression");

        // A specification without meta characters wins over every expression, wherever it is.
        check(label(contexts, "/system/bin/sh") == "u:object_r:shell_exec:s0",
              "an exact path wins over a later expression");
        check(label(contexts, "/system/bin/voyemu-early-inputs") ==
                      "u:object_r:can_early_inputs_exec:s0",
              "an appended exact path labels its file");
        check(label(contexts, "/system/bin/sh", FileContextType::directory) ==
                      "u:object_r:system_file:s0",
              "a typed exact path does not label another file type");

        // An escaped dot is an expression, anchored at both ends.
        check(label(contexts, "/system/etc/voyemu/hybrid-nvram.img") ==
                      "u:object_r:can_early_input_file:s0",
              "escaped expression matches");
        check(label(contexts, "/system/etc/voyemu/hybrid-nvramximg") == "u:object_r:system_file:s0",
              "escaped dot matches only a dot");
        check(label(contexts, "/system/bin/a.sh") == "u:object_r:system_script_exec:s0" &&
                      label(contexts, "/system/bin/a.sh", FileContextType::directory) ==
                              "u:object_r:system_file:s0",
              "a typed expression applies only to its type");
        check(label(contexts, "/system/etc/voyemu", FileContextType::directory) ==
                              "u:object_r:system_file:s0" &&
                      label(contexts, "/systemx") == "-" && label(contexts, "/a/system") == "-",
              "expressions are anchored");
        check(!contexts.label("/system/vendor/lib/x.so", FileContextType::regular),
              "<<none>> yields no label");

        check(rejected(
                      [] {
                          FileContexts({"/a u:object_r:a:s0\n/a u:object_r:b:s0\n"});
                      },
                      "multiple different file_contexts"),
              "conflicting duplicate specifications are rejected");
        check(rejected(
                      [] {
                          FileContexts({"/a -d u:object_r:a:s0\n/a u:object_r:b:s0\n"});
                      },
                      "multiple different file_contexts"),
              "an untyped duplicate overlaps a typed one");
        check(FileContexts({"/a -d u:object_r:a:s0\n/a -- u:object_r:b:s0\n/a -- "
                            "u:object_r:b:s0\n"})
                              .size() == 3,
              "different types and identical duplicates load");
        check(rejected(
                      [] {
                          FileContexts({"/a -x u:object_r:a:s0\n"});
                      },
                      "unknown"),
              "an unknown type is rejected");
        check(rejected(
                      [] {
                          FileContexts({"/a\n"});
                      },
                      "needs an expression"),
              "a line without context is rejected");

        OfflineSystemManifest manifest;
        manifest.grow_blocks = 262144;
        manifest.entries = {{OfflineSystemEntry::Kind::directory,
                             "/system/etc/voyemu",
                             0755,
                             0,
                             2000,
                             "u:object_r:system_file:s0",
                             {},
                             {}},
                            {OfflineSystemEntry::Kind::file, "/system/etc/voyemu/a.img", 0444, 1000,
                             1000, "u:object_r:can_early_input_file:s0", std::string(64, 'a'),
                             host + "/a.img"},
                            {OfflineSystemEntry::Kind::remove,
                             "/system/framework/arm64/boot.art",
                             {},
                             {},
                             {},
                             {},
                             {},
                             {}}};
        check(offline_system_manifest_text(manifest) ==
                      "voyemu-offline-system\t1\ngrow\t262144\n"
                      "dir\t/system/etc/voyemu\t0755\t0\t2000\tu:object_r:system_file:s0\n"
                      "file\t/system/etc/voyemu/a.img\t0444\t1000\t1000\tu:object_r:can_early_"
                      "input_file:s0\t" +
                              std::string(64, 'a') + "\t" + host +
                              "/a.img\n"
                              "remove\t/system/framework/arm64/boot.art\n",
              "manifest text");

        for (const auto &[path, mode, label_text, source, message] :
             std::vector<std::tuple<std::string, unsigned, std::string, std::string, std::string>>{
                     {"system/x", 0644, "u:object_r:a:s0", "/h", "unique normalized"},
                     {"/system//x", 0644, "u:object_r:a:s0", "/h", "unique normalized"},
                     {"/system/../x", 0644, "u:object_r:a:s0", "/h", "unique normalized"},
                     {"/system/x/", 0644, "u:object_r:a:s0", "/h", "unique normalized"},
                     {"/system/x", 04755, "u:object_r:a:s0", "/h", "mode, owner or label"},
                     {"/system/x", 0644, "u:object_r:a b:s0", "/h", "mode, owner or label"},
                     {"/system/x", 0644, "u:object_r:a:s0", "relative", "absolute source"},
                     {"/system/x", 0644, "u:object_r:a:s0", "/h\tx", "absolute source"}}) {
            OfflineSystemManifest bad;
            bad.entries = {{OfflineSystemEntry::Kind::file, path, mode, 0, 0, label_text,
                            std::string(64, 'b'), source}};
            check(rejected(
                          [&] {
                              (void)offline_system_manifest_text(bad);
                          },
                          message),
                  "invalid manifest entry is rejected");
        }

        OfflineSystemManifest twice;
        twice.entries = {manifest.entries[2], manifest.entries[2]};
        check(rejected(
                      [&] {
                          (void)offline_system_manifest_text(twice);
                      },
                      "unique"),
              "a repeated path is rejected");

        // The image of a system-as-root filesystem holds /system/bin and /system/etc only.
        const std::map<std::string, OfflineSystemNode> image = {
                {"/system", OfflineSystemNode::directory},
                {"/system/bin", OfflineSystemNode::directory},
                {"/system/bin/sh", OfflineSystemNode::regular},
                {"/system/etc", OfflineSystemNode::directory},
                {"/system/etc/hosts", OfflineSystemNode::other}};
        const auto node = [&](const std::string &path) {
            const auto found = image.find(path);

            return found == image.end() ? OfflineSystemNode::absent : found->second;
        };
        const auto planned = plan_offline_system(
                {{"/system/lib64/arm64/libx.so", host + "/x", std::string(64, 'c'), 0644, 0, 0, {}},
                 {"/system/bin/sh", host + "/sh", std::string(64, 'd'), 0755, 0, 2000,
                  "u:object_r:shell_exec:s0"},
                 {"/system/etc/voyemu/hybrid-nvram.img",
                  host + "/n",
                  std::string(64, 'e'),
                  0444,
                  0,
                  0,
                  {}}},
                "", contexts, node);
        check(offline_system_manifest_text(planned) ==
                      "voyemu-offline-system\t1\n"
                      "file\t/system/bin/sh\t0755\t0\t2000\tu:object_r:shell_exec:s0\t" +
                              std::string(64, 'd') + "\t" + host +
                              "/sh\n"
                              "dir\t/system/etc/voyemu\t0755\t0\t0\tu:object_r:system_file:s0\n"
                              "file\t/system/etc/voyemu/hybrid-nvram.img\t0444\t0\t0\tu:object_"
                              "r:can_early_input_file:s0\t" +
                              std::string(64, 'e') + "\t" + host +
                              "/n\n"
                              "dir\t/system/lib64\t0755\t0\t0\tu:object_r:system_lib_file:s0\n"
                              "dir\t/system/lib64/arm64\t0755\t0\t0\tu:object_r:system_lib_file:"
                              "s0\n"
                              "file\t/system/lib64/arm64/libx.so\t0644\t0\t0\tu:object_r:system_"
                              "lib_file:s0\t" +
                              std::string(64, 'c') + "\t" + host + "/x\n",
              "planned manifest creates parents and labels every entry");

        // A vendor filesystem holds the guest paths below /vendor at its root.
        const auto vendor_plan = plan_offline_system(
                {{"/vendor/bin/hw/svc", host + "/s", std::string(64, 'f'), 0755, 0, 2000, {}}},
                "/vendor", contexts, [](const std::string &path) {
                    return path == "/bin" || path == "/bin/hw" ? OfflineSystemNode::directory
                                                               : OfflineSystemNode::absent;
                });
        check(vendor_plan.entries.size() == 1 && vendor_plan.entries[0].path == "/bin/hw/svc" &&
                      vendor_plan.entries[0].label == "u:object_r:hal_exec:s0",
              "a vendor target labels by its guest path inside its filesystem");

        const std::vector<std::pair<std::vector<OfflineSystemFile>, std::string>> invalid = {
                {{{"/system/bin/sh", "/h", std::string(64, 'a'), 0755, 0, 0,
                   "u:object_r:system_file:s0"}},
                 "declared context"},
                {{{"/system/etc/hosts/x", "/h", std::string(64, 'a'), 0644, 0, 0, {}}},
                 "parent is not a directory"},
                {{{"/system/etc", "/h", std::string(64, 'a'), 0644, 0, 0, {}}},
                 "not a regular file"},
                {{{"/system/vendor/x", "/h", std::string(64, 'a'), 0644, 0, 0, {}}},
                 "no file context"},
                {{{"/system/new", "/h", std::string(64, 'a'), 0644, 0, 0, {}},
                  {"/system/new/x", "/h", std::string(64, 'a'), 0644, 0, 0, {}}},
                 "parent of another"}};

        check(rejected(
                      [&] {
                          (void)plan_offline_system(
                                  {{"/system/x", "/h", std::string(64, 'a'), 0644, 0, 0, {}}},
                                  "/vendor", contexts, node);
                      },
                      "outside the filesystem"),
              "a target outside the filesystem root is rejected");

        for (const auto &[files, message] : invalid) {
            check(rejected(
                          [&] {
                              (void)plan_offline_system(files, "", contexts, node);
                          },
                          message),
                  "invalid plan is rejected");
        }

        std::cout << "offline system tests passed\n";

        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << "\n";

        return 1;
    }
}
