#include "offline_system.hpp"
#include "model.hpp"
#include <algorithm>
#include <map>
#include <set>
namespace voyemu {
namespace {
[[noreturn]] void reject(const std::string &message) {
    throw VoyemuError("OFFLINE_SYSTEM", message);
}

// libselinux string_to_mode.
FileContextType context_type(std::string_view token) {
    static const std::map<std::string_view, FileContextType> types = {
            {"--", FileContextType::regular},   {"-d", FileContextType::directory},
            {"-l", FileContextType::symlink},   {"-b", FileContextType::block},
            {"-c", FileContextType::character}, {"-p", FileContextType::fifo},
            {"-s", FileContextType::socket}};
    const auto found = types.find(token);

    if (found == types.end()) {
        reject("unknown file_contexts type " + std::string(token));
    }

    return found->second;
}

// libselinux spec_hasMetaChars: a backslash hides the next character.
bool meta(std::string_view expression) {
    for (std::size_t i = 0; i < expression.size(); ++i) {
        if (std::string_view(".^$?*+|[({").find(expression[i]) != std::string_view::npos) {
            return true;
        }

        if (expression[i] == '\\') {
            ++i;
        }
    }

    return false;
}

std::vector<std::string_view> fields(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t at = 0;

    while (at < line.size()) {
        while (at < line.size() && std::isspace(static_cast<unsigned char>(line[at]))) {
            ++at;
        }

        if (at == line.size() || (out.empty() && line[at] == '#')) {
            break;
        }

        const auto begin = at;

        while (at < line.size() && !std::isspace(static_cast<unsigned char>(line[at]))) {
            ++at;
        }

        out.push_back(line.substr(begin, at - begin));
    }

    return out;
}

bool valid_path(std::string_view path) {
    if (path.size() < 2 || path.size() > 4096 || path.front() != '/' || path.back() == '/') {
        return false;
    }

    for (const auto c : path) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
            return false;
        }
    }

    for (std::size_t at = 1; at <= path.size();) {
        auto end = path.find('/', at);
        end = end == std::string_view::npos ? path.size() : end;
        const auto part = path.substr(at, end - at);

        if (part.empty() || part.size() > 255 || part == "." || part == "..") {
            return false;
        }

        at = end + 1;
    }

    return true;
}

bool valid_label(std::string_view label) {
    return label.size() >= 12 && label.size() <= 255 && label.starts_with("u:object_r:") &&
           std::all_of(label.begin(), label.end(), [](char c) {
               return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':' ||
                      c == '.' || c == ',';
           });
}

std::string octal(unsigned mode) {
    std::string out = "0000";

    for (int i = 3; i > 0; --i, mode >>= 3) {
        out[static_cast<std::size_t>(i)] = static_cast<char>('0' + (mode & 7));
    }

    return out;
}
} // namespace

FileContexts::FileContexts(const std::vector<std::string_view> &sources) {
    std::vector<Spec> loaded;

    for (const auto source : sources) {
        std::size_t at = 0;

        while (at < source.size()) {
            auto end = source.find('\n', at);
            end = end == std::string_view::npos ? source.size() : end;
            const auto items = fields(source.substr(at, end - at));
            at = end + 1;

            if (items.empty()) {
                continue;
            }

            if (items.size() < 2 || items.size() > 3) {
                reject("file_contexts line needs an expression, an optional type and a context");
            }

            Spec spec;
            spec.expression = std::string(items[0]);
            spec.context = std::string(items.back());
            spec.type = items.size() == 3 ? context_type(items[1]) : FileContextType::any;
            spec.literal = !meta(spec.expression) &&
                           spec.expression.find('\\') == std::string::npos;

            for (const auto &other : loaded) {
                if (other.expression == spec.expression &&
                    (other.type == FileContextType::any || spec.type == FileContextType::any ||
                     other.type == spec.type) &&
                    other.context != spec.context) {
                    reject("multiple different file_contexts for " + spec.expression);
                }
            }

            loaded.push_back(std::move(spec));
        }
    }

    // libselinux sort_specs: a stable move of the specifications without meta characters behind
    // all others.
    std::stable_partition(loaded.begin(), loaded.end(), [](const Spec &spec) {
        return meta(spec.expression);
    });
    specs = std::move(loaded);
}

std::optional<std::string> FileContexts::label(std::string_view path, FileContextType type) const {
    for (auto spec = specs.rbegin(); spec != specs.rend(); ++spec) {
        if (type != FileContextType::any && spec->type != FileContextType::any &&
            spec->type != type) {
            continue;
        }

        bool matched;

        if (spec->literal) {
            matched = spec->expression == path;
        } else {
            if (!spec->compiled) {
                try {
                    spec->compiled.emplace(spec->expression, std::regex::ECMAScript);
                } catch (const std::regex_error &) {
                    reject("invalid file_contexts expression " + spec->expression);
                }
            }

            matched = std::regex_match(path.begin(), path.end(), *spec->compiled);
        }

        if (matched) {
            if (spec->context == "<<none>>") {
                return std::nullopt;
            }

            return spec->context;
        }
    }

    return std::nullopt;
}

std::string offline_system_manifest_text(const OfflineSystemManifest &manifest) {
    std::string out = "voyemu-offline-system\t1\n";
    std::set<std::string> paths;

    if (manifest.grow_blocks) {
        out += "grow\t" + std::to_string(manifest.grow_blocks) + "\n";
    }

    for (const auto &entry : manifest.entries) {
        if (!valid_path(entry.path) || !paths.insert(entry.path).second) {
            reject("unique normalized absolute path required: " + entry.path);
        }

        if (entry.kind == OfflineSystemEntry::Kind::remove) {
            out += "remove\t" + entry.path + "\n";
            continue;
        }

        if (entry.mode > 0777 || entry.uid > 65535 || entry.gid > 65535 ||
            !valid_label(entry.label)) {
            reject("mode, owner or label invalid: " + entry.path);
        }

        const auto common = entry.path + "\t" + octal(entry.mode) + "\t" +
                            std::to_string(entry.uid) + "\t" + std::to_string(entry.gid) + "\t" +
                            entry.label;

        if (entry.kind == OfflineSystemEntry::Kind::directory) {
            out += "dir\t" + common + "\n";
            continue;
        }

        const auto source = entry.source.string();

        if (entry.sha256.size() != 64 ||
            entry.sha256.find_first_not_of("0123456789abcdef") != std::string::npos ||
            !entry.source.is_absolute() || source.find_first_of("\t\n\r") != std::string::npos) {
            reject("file entry needs a SHA-256 and an absolute source: " + entry.path);
        }

        out += "file\t" + common + "\t" + entry.sha256 + "\t" + source + "\n";
    }

    return out;
}

OfflineSystemManifest
plan_offline_system(const std::vector<OfflineSystemFile> &files, std::string_view guest_root,
                    const FileContexts &contexts,
                    const std::function<OfflineSystemNode(const std::string &)> &node) {
    const auto inside = [&](const std::string &target) {
        if (!target.starts_with(guest_root) || target.size() <= guest_root.size() + 1 ||
            target[guest_root.size()] != '/') {
            reject("target outside the filesystem at " + std::string(guest_root) + ": " + target);
        }

        return target.substr(guest_root.size());
    };
    const auto label = [&](const std::string &target, FileContextType type) {
        const auto context = contexts.label(target, type);

        if (!context) {
            reject("no file context for " + target);
        }

        return *context;
    };
    std::map<std::string, const OfflineSystemFile *> sorted;

    for (const auto &file : files) {
        if (!valid_path(file.target) || !sorted.emplace(file.target, &file).second) {
            reject("unique normalized guest path required: " + file.target);
        }
    }

    OfflineSystemManifest manifest;
    std::set<std::string> directories;

    for (const auto &[target, file] : sorted) {
        const auto path = inside(target);
        std::vector<std::string> parents;

        for (auto at = path.rfind('/'); at && at != std::string::npos;
             at = path.rfind('/', at - 1)) {
            parents.push_back(path.substr(0, at));
        }

        for (auto parent = parents.rbegin(); parent != parents.rend(); ++parent) {
            if (directories.contains(*parent)) {
                continue;
            }

            const auto present = node(*parent);

            if (present == OfflineSystemNode::absent) {
                if (sorted.contains(std::string(guest_root) + *parent)) {
                    reject("a file target is the parent of another: " + *parent);
                }

                const auto guest = std::string(guest_root) + *parent;
                manifest.entries.push_back({OfflineSystemEntry::Kind::directory,
                                            *parent,
                                            0755,
                                            0,
                                            0,
                                            label(guest, FileContextType::directory),
                                            {},
                                            {}});
            } else if (present != OfflineSystemNode::directory) {
                reject("parent is not a directory: " + *parent);
            }

            directories.insert(*parent);
        }

        const auto present = node(path);

        if (present == OfflineSystemNode::directory || present == OfflineSystemNode::other) {
            reject("target is not a regular file: " + target);
        }

        const auto context = label(target, FileContextType::regular);

        if (!file->context.empty() && file->context != context) {
            reject("declared context " + file->context + " differs from " + context + ": " +
                   target);
        }

        manifest.entries.push_back({OfflineSystemEntry::Kind::file, path, file->mode, file->uid,
                                    file->gid, context, file->sha256, file->source});
    }

    return manifest;
}
} // namespace voyemu
