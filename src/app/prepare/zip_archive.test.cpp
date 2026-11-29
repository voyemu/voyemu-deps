#include "zip_archive.hpp"
#include "model.hpp"
#include "os/platform.hpp"
#include "process.hpp"
#include "progress.hpp"
#include "quickboot.hpp"
#include "sdk_archive.hpp"
#include "zip_layout.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
using namespace voyemu;

static void check(bool value, const char *text) {
    if (!value) {
        throw std::runtime_error(text);
    }
}

// Python zipfile vectors of an SDK component: an executable, a link to it, a link to that link and
// a 256 KiB zero member whose last input the decoder consumes while output is still pending; and a
// link that escapes the component.
constexpr char sdk_links_hex[] =
        "504b030414000000000000006d5d0000000000000000000000000400000073646b2f504b030414000000000000006d"
        "5d0841f57b0f0000000f0000001500000073646b2f736f757263652e70726f70657274696573506b672e5265766973"
        "696f6e3d310a504b030414000000080000006d5def1723c307000000050000000c00000073646b2f62696e2f746f6f"
        "6c2bc9cfcfe10200504b030414000000000000006d5dd13ef32004000000040000000d00000073646b2f62696e2f61"
        "6c696173746f6f6c504b030414000000000000006d5d653c65570c0000000c0000000d00000073646b2f6c69622f63"
        "6861696e2e2e2f62696e2f616c696173504b030414000000080000006d5d22ea0ee20f010000000004001100000073"
        "646b2f6c69622f7a65726f732e62696eedc13101000000c2a0f54fed6d07a000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "000000de00504b0102140314000000000000006d5d000000000000000000000000040000000000000000000000ed41"
        "0000000073646b2f504b0102140314000000000000006d5d0841f57b0f0000000f0000001500000000000000000000"
        "00a4812200000073646b2f736f757263652e70726f70657274696573504b0102140314000000080000006d5def1723"
        "c307000000050000000c0000000000000000000000ed816400000073646b2f62696e2f746f6f6c504b010214031400"
        "0000000000006d5dd13ef32004000000040000000d0000000000000000000000ffa19500000073646b2f62696e2f61"
        "6c696173504b0102140314000000000000006d5d653c65570c0000000c0000000d0000000000000000000000ffa1c4"
        "00000073646b2f6c69622f636861696e504b0102140314000000080000006d5d22ea0ee20f01000000000400110000"
        "000000000000000000a481fb00000073646b2f6c69622f7a65726f732e62696e504b05060000000006000600640100"
        "00390200000000";
constexpr char sdk_escape_hex[] =
        "504b030414000000000000006d5d0000000000000000000000000400000073646b2f504b030414000000080000006d"
        "5def1723c307000000050000000c00000073646b2f62696e2f746f6f6c2bc9cfcfe10200504b030414000000000000"
        "006d5d404affb10d0000000d0000000e00000073646b2f62696e2f6573636170652e2e2f2e2e2f6f75747369646550"
        "4b0102140314000000000000006d5d000000000000000000000000040000000000000000000000ed41000000007364"
        "6b2f504b0102140314000000080000006d5def1723c307000000050000000c0000000000000000000000ed81220000"
        "0073646b2f62696e2f746f6f6c504b0102140314000000000000006d5d404affb10d0000000d0000000e0000000000"
        "000000000000ffa15300000073646b2f62696e2f657363617065504b05060000000003000300a80000008c00000000"
        "00";
// The case aliases xt_MARK.h and xt_mark.h, as in the Linux NDK sysroot.
constexpr char sdk_case_hex[] =
        "504b030414000000000000006d5d0000000000000000000000000400000073646b2f504b030414000000000000006d"
        "5d238600cb06000000060000000d00000073646b2f78745f4d41524b2e6875707065720a504b030414000000000000"
        "006d5d9aedbe9006000000060000000d00000073646b2f78745f6d61726b2e686c6f7765720a504b01021403140000"
        "00000000006d5d000000000000000000000000040000000000000000000000ed410000000073646b2f504b01021403"
        "14000000000000006d5d238600cb06000000060000000d0000000000000000000000a4812200000073646b2f78745f"
        "4d41524b2e68504b0102140314000000000000006d5d9aedbe9006000000060000000d0000000000000000000000a4"
        "815300000073646b2f78745f6d61726b2e68504b05060000000003000300a8000000840000000000";
// Independently generated Python zipfile vectors: stored/deflated and UTF-8 names.
constexpr char good_hex[] =
        "504b030414000000080083314c5d12e573450e0000000c00000013000000416e64726f69644d616e69666573742e78"
        "6d6ccb4b2cc92c4b65a8ca2cf8cf0500504b030414000008080083314c5d03ea60490d0000000b0000001700000061"
        "73736574732fd0b4d0b0d0bdd0bdd18bd0b52e747874cb2fcf5348cbac28292d4a0500504b01021403140000000800"
        "83314c5d12e573450e0000000c000000130000000000000000000000800100000000416e64726f69644d616e696665"
        "73742e786d6c504b0102140314000008080083314c5d03ea60490d0000000b00000017000000000000000000000080"
        "013f0000006173736574732fd0b4d0b0d0bdd0bdd18bd0b52e747874504b0506000000000200020086000000810000"
        "000000";
constexpr char duplicate_hex[] =
        "504b030414000000000083314c5d12e573450c0000000c00000013000000416e64726f69644d616e69666573742e78"
        "6d6c6e6174697665007a6970ff0a504b030414000000000083314c5d12e573450c0000000c00000013000000416e64"
        "726f69644d616e69666573742e786d6c6e6174697665007a6970ff0a504b0102140314000000000083314c5d12e573"
        "450c0000000c000000130000000000000000000000800100000000416e64726f69644d616e69666573742e786d6c50"
        "4b0102140314000000000083314c5d12e573450c0000000c00000013000000000000000000000080013d000000416e"
        "64726f69644d616e69666573742e786d6c504b05060000000002000200820000007a0000000000";
constexpr char traversal_hex[] =
        "504b030414000000000083314c5d12e573450c0000000c000000090000002e2e2f6573636170656e6174697665007a"
        "6970ff0a504b0102140314000000000083314c5d12e573450c0000000c000000090000000000000000000000800100"
        "0000002e2e2f657363617065504b0506000000000100010037000000330000000000";
constexpr char symlink_hex[] =
        "504b030414000000000000002100fc2f6f460600000006000000040000006c696e6b746172676574504b0102140314"
        "000000000000002100fc2f6f460600000006000000040000000000000000000000ffa1000000006c696e6b504b0506"
        "000000000100010032000000280000000000";
constexpr char crc_hex[] =
        "504b030414000000000083314c5d12e573450c0000000c00000013000000416e64726f69644d616e69666573742e78"
        "6d6c6f6174697665007a6970ff0a504b0102140314000000000083314c5d12e573450c0000000c0000001300000000"
        "00000000000000800100000000416e64726f69644d616e69666573742e786d6c504b05060000000001000100410000"
        "003d0000000000";

static std::string decode(const std::string &hex) {
    std::string bytes;

    for (std::size_t i = 0; i < hex.size(); i += 2) {
        bytes += static_cast<char>(std::stoul(hex.substr(i, 2), nullptr, 16));
    }

    return bytes;
}

int main() {
    try {
        const auto directory = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
                               ("voyemu-zip-" + random_token());
        ensure_private_directory(directory);
        struct Cleanup {
            std::filesystem::path path;

            ~Cleanup() {
                std::error_code error;
                std::filesystem::remove_all(path, error);
            }
        } cleanup{directory};
        auto store = [&](const std::string &name, const std::string &bytes) {
            auto path = directory / name;
            std::ofstream file(path, std::ios::binary);
            file.write(bytes.data(), bytes.size());
            file.close();
            check(bool(file), "fixture persisted");

            return path;
        };
        const auto good = store("good.zip", decode(good_hex));
        const auto pin = sha256_file(good);
        const std::string expected("native\0zip\xff\n", 12);
        const auto tree_file = directory / "tree-manifest";
        extract_pinned_zip_tree(good, pin, {{"AndroidManifest.xml", tree_file, 12}}, 0);
        check(sha256_file(tree_file) == sha256_bytes(expected),
              "tree streaming preserves deflated bytes");
        bool tree_overwrite = false;
        try {
            extract_pinned_zip_tree(good, pin, {{"AndroidManifest.xml", tree_file, 12}}, 0);
        } catch (...) {
            tree_overwrite = true;
        }

        check(tree_overwrite && sha256_file(tree_file) == sha256_bytes(expected),
              "tree rejects existing output");
        const auto bad_tree = store("tree-crc.zip", decode(crc_hex));
        bool tree_crc = false;
        try {
            extract_pinned_zip_tree(bad_tree, sha256_file(bad_tree),
                                    {{"AndroidManifest.xml", directory / "bad-tree", 12}}, 0);
        } catch (...) {
            tree_crc = true;
        }

        check(tree_crc, "tree rejects corrupt CRC");
        const auto links = store("sdk-links.zip", decode(sdk_links_hex));
        const auto component = directory / "sdk-links";
        extract_sdk_archive(links, sha256_file(links), component, 0, 1 << 20, true);
        auto text = [](const std::filesystem::path &file) {
            std::ifstream stream(file, std::ios::binary);

            return std::string((std::istreambuf_iterator<char>(stream)), {});
        };
        check(text(component / "bin/tool") == "tool\n" &&
                      text(component / "bin/alias") == "tool\n" &&
                      text(component / "lib/chain") == "tool\n" &&
                      !std::filesystem::is_symlink(component / "bin/alias") &&
                      !std::filesystem::is_symlink(component / "lib/chain"),
              "SDK links become copies of their final target");
        check(text(component / "lib/zeros.bin") == std::string(256 * 1024, '\0'),
              "SDK member with pending decoder output extracts completely");

        if (os::executable_format != "PE") {
            const auto mode = [](const std::filesystem::path &file) {
                return std::filesystem::status(file).permissions() &
                       std::filesystem::perms::owner_exec;
            };
            check(mode(component / "bin/tool") != std::filesystem::perms::none &&
                          mode(component / "source.properties") == std::filesystem::perms::none,
                  "SDK executables keep their executable mode");
        }

        // The aliases extract to a case-sensitive volume and stop on a case-insensitive one.
        std::ofstream(directory / "probe") << "case";
        const bool insensitive = std::filesystem::exists(directory / "PROBE");
        const auto aliases = store("sdk-case.zip", decode(sdk_case_hex));
        bool aliased = true;
        try {
            extract_sdk_archive(aliases, sha256_file(aliases), directory / "sdk-case", 0, 1 << 20,
                                true);
            aliased = text(directory / "sdk-case/xt_MARK.h") == "upper\n" &&
                      text(directory / "sdk-case/xt_mark.h") == "lower\n";
        } catch (const std::runtime_error &) {
            aliased = false;
        }

        check(aliased != insensitive, "SDK case aliases follow the volume case sensitivity");
        const auto escape = store("sdk-escape.zip", decode(sdk_escape_hex));
        bool escaped = false;
        try {
            extract_sdk_archive(escape, sha256_file(escape), directory / "sdk-escape", 0, 1 << 20,
                                true);
        } catch (const std::runtime_error &) {
            escaped = true;
        }

        check(escaped && !std::filesystem::exists(directory / "outside") &&
                      !std::filesystem::exists(directory / "sdk-escape"),
              "SDK link outside the component rejected");
        const auto sdk = store(
                "sdk.zip",
                decode("504b0304140000000800b380625d86a6103607000000050000000c00000073646b2f62696e2f746f6f6ccb48cdc9c90700504b0304140000000000b380625d0000000000000000000000000d00000073646b2f62696e2f656d707479504b0304140000000000b380625d2e272a2507000000070000001200000073646b2f6c69622f756e757365642e6a61726f6d6974746564504b01021403140000000800b380625d86a6103607000000050000000c000000000000000000000080010000000073646b2f62696e2f746f6f6c504b01021403140000000000b380625d0000000000000000000000000d000000000000000000000080013100000073646b2f62696e2f656d707479504b01021403140000000000b380625d2e272a25070000000700000012000000000000000000000080015c00000073646b2f6c69622f756e757365642e6a6172504b05060000000003000300b5000000930000000000"));
        const auto sdk_out = directory / "sdk-tree";
        const auto sdk_result = extract_sdk_archive(sdk, sha256_file(sdk), sdk_out, 0, 1024);
        check(sdk_result.at("files") == 2 &&
                      sha256_file(sdk_out / "bin/tool") == sha256_bytes("hello") &&
                      std::filesystem::file_size(sdk_out / "bin/empty") == 0 &&
                      !std::filesystem::exists(sdk_out / "lib/unused.jar"),
              "pinned SDK extracts compressed and empty files and excludes jar");
        auto entries = pinned_zip_inventory(good, pin);
        check(read_pinned_zip_entry(good, pin, "AndroidManifest.xml", std::size_t{32}) == expected,
              "archive-pinned payload read");

        for (unsigned bad = 0; bad < 4; ++bad) {
            bool rejected = false;
            try {
                read_pinned_zip_entry(good, bad == 0 ? std::string(64, '0') : pin,
                                      bad == 1 ? "missing" : "AndroidManifest.xml",
                                      bad == 2   ? 0U
                                      : bad == 3 ? 1U
                                                 : 32U);
            } catch (...) {
                rejected = true;
            }

            check(rejected, "archive-pinned payload inverse guard");
        }

        check(entries.size() == 2 && entries[0].name == "AndroidManifest.xml" &&
                      entries[1].name == "assets/данные.txt",
              "ordinary UTF8 ZIP inventory preserved");
        check(read_pinned_zip_entry(good, pin, "AndroidManifest.xml", sha256_bytes(expected)) ==
                      expected,
              "deflated binary entry survives NUL and nonUTF8 data");

        for (unsigned mode = 0; mode < 4; ++mode) {
            bool rejected = false;
            try {
                if (mode == 0) {
                    read_pinned_zip_entry(good, std::string(64, '0'), "AndroidManifest.xml",
                                          sha256_bytes(expected));
                }

                if (mode == 1) {
                    read_pinned_zip_entry(good, pin, "AndroidManifest.xml", std::string(64, '0'));
                }

                if (mode == 2) {
                    read_pinned_zip_entry(good, pin, "missing", sha256_bytes(expected));
                }

                if (mode == 3) {
                    read_pinned_zip_entry(good, pin, "AndroidManifest.xml", sha256_bytes(expected),
                                          4);
                }
            } catch (...) {
                rejected = true;
            }

            check(rejected, "wrong archive/entry pin missing entry and small bound rejected");
        }

        for (const auto &item :
             std::vector<std::pair<std::string, std::string>>{{"duplicate", duplicate_hex},
                                                              {"traversal", traversal_hex},
                                                              {"symlink", symlink_hex},
                                                              {"crc", crc_hex}}) {
            const auto file = store(item.first + ".zip", decode(item.second));
            bool rejected = false;
            try {
                read_pinned_zip_entry(file, sha256_file(file), "AndroidManifest.xml",
                                      sha256_bytes(expected));
            } catch (...) {
                rejected = true;
            }

            check(rejected, "duplicate unsafe linked or corrupt archive rejected");
        }

        check(sha256_file(good) == pin, "reader never modifies source archive");
        // A large pinned input is hashed once while its identity holds: the first use shows its
        // bytes, a repeated use is silent.
        {
            const auto large = directory / "large.bin";
            std::ofstream(large).close();
            std::filesystem::resize_file(large, 256ULL << 20);
            const auto expected = sha256_file(large);
            std::ostringstream console;
            auto *prior = std::cerr.rdbuf(console.rdbuf());
            progress::console(cli::Language::english, false);
            const auto first = pinned_file_sha256(large);
            const auto shown = console.str();
            const auto second = pinned_file_sha256(large);
            const auto repeated = console.str().size() - shown.size();
            std::cerr.rdbuf(prior);
            check(first == expected && second == expected &&
                          shown.find("Checking large.bin (256 MiB)\n") != std::string::npos,
                  "a large pinned input shows the bytes of its hash");
            bool stable = true;
            try {
                cache_file_identity(large);
            } catch (const std::exception &) {
                stable = false;
            }

            check(!stable || repeated == 0, "an unchanged large input is hashed again");
            std::filesystem::remove(large);
        }
        std::cout << "pinned ZIP inventory and binary read guards passed\n";

        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';

        return 1;
    }
}
