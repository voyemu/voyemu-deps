#include "qnx_sa8155_osm.hpp"
#include "process.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <string>
using namespace voyemu;

namespace {
// A synthetic TrustZone image: one loadable segment that holds the two plan tables and the records
// of chip plan set 1. The numbers are made up; no OEM plan is reproduced here.
constexpr std::uint64_t segment = 0x1c000000, level_table = segment + 0x100,
                        corner_table = segment + 0x200;

void put(std::string &bytes, std::size_t at, std::uint64_t value, unsigned width) {
    if (bytes.size() < at + width) {
        bytes.resize(at + width, '\0');
    }

    for (unsigned i = 0; i < width; ++i) {
        bytes[at + i] = static_cast<char>(value >> (8 * i));
    }
}

std::uint32_t word(const std::string &image, std::size_t at) {
    std::uint32_t value = 0;

    for (unsigned i = 0; i < 4; ++i) {
        value |= std::uint32_t(static_cast<unsigned char>(image[at + i])) << (8 * i);
    }

    return value;
}

struct Fixture {
    std::string data; // segment contents
    std::size_t cursor = 0x1000;

    // A rail with `count` corners whose frequencies rise by 100 MHz from 300 MHz.
    void rail(unsigned plan, unsigned count, int anchor, int margin) {
        const auto levels = cursor, corners = cursor + 0x60 * (count + 1);
        put(data, 0x100 + (8 + plan * 2) * 8, segment + levels, 8);
        put(data, 0x200 + (8 + plan * 2) * 8, segment + corners, 8);

        for (unsigned i = 0; i < count; ++i) {
            const auto level = levels + 0x60 * i, corner = corners + 0x20 * i;
            const std::uint32_t frequency = 300000 + 100000 * i;
            put(data, level + 4, frequency, 4);
            put(data, level + 8, std::uint32_t(anchor + 10 * int(i)) << 16, 4);
            put(data, level + 56, std::uint16_t(margin), 4);
            put(data, corner + 4, frequency, 4);
            put(data, corner + 8, 16 + i, 1);     // lval
            put(data, corner + 10, i & 3, 1);     // mode
            put(data, corner + 11, i ? 1 : 0, 1); // source
            put(data, corner + 12, 4, 1);         // mode4
            put(data, corner + 13, 0x11, 1);      // field
            put(data, corner + 14, 30 + i, 1);    // l
            put(data, corner + 16, 40 + i, 1);    // pll_l
            put(data, corner + 18, 2, 1);         // corner_hi
            put(data, corner + 19, i, 1);         // corner
        }

        put(data, levels + 0x60 * count, 0x7fffffff, 4);
        put(data, corners + 0x20 * count, 0x7fffffff, 4);
        cursor = corners + 0x20 * (count + 1);
    }

    std::string elf() const {
        std::string image(0x1000, '\0');
        image.replace(0, 4,
                      "\x7f"
                      "ELF");
        image[4] = 2;
        image[5] = 1;
        put(image, 0x20, 0x40, 8);
        put(image, 0x36, 56, 2);
        put(image, 0x38, 2, 2);
        // A note segment first, then the loadable one.
        put(image, 0x40, 4, 4);
        put(image, 0x78, 1, 4);
        put(image, 0x78 + 8, 0x1000, 8);
        put(image, 0x78 + 16, segment, 8);
        put(image, 0x78 + 32, data.size(), 8);
        put(image, 0x78 + 40, data.size(), 8);

        return image + data;
    }
};

Fixture fixture() {
    Fixture f;

    f.rail(0, 12, 700, -20); // Silver
    f.rail(1, 10, 760, 0);   // L3
    f.rail(2, 15, 600, 100); // Gold
    f.rail(3, 20, 800, 30);  // Gold_Plus

    return f;
}

void rejects(const std::function<void()> &f) {
    try {
        f();
    } catch (const VoyemuError &) {
        return;
    }

    assert(false);
}
} // namespace

// The OEM part: the plan that profile-qnx.json declares, applied to the imported TrustZone image
// it pins, gives the four tables the Passion runs booted with.
int oem(const std::filesystem::path &definition_file, const std::filesystem::path &trustzone) {
    if (!std::filesystem::is_regular_file(trustzone)) {
        std::cout << "Passion TrustZone original absent, skipped: " << trustzone.string() << '\n';

        return 77;
    }

    std::ifstream definition_input(definition_file);
    const auto definition = Json::parse(definition_input);
    std::ifstream input(trustzone, std::ios::binary);
    const std::string image((std::istreambuf_iterator<char>(input)), {});
    const auto &pin = definition.at("originals").at("tz.mbn");
    assert(image.size() == pin.at("bytes").get<std::size_t>() &&
           sha256_bytes(image) == pin.at("sha256").get<std::string>());
    const auto tables =
            qnx_sa8155_apss_hm_image(image, qnx_sa8155_osm_plan(definition.at("trustzone_osm")));
    // The APSS_HM window of the R55-R98 runs that passed Clock_DriverInit.
    assert(sha256_bytes(tables) ==
           "63dac28913400cf171771bca3a6d4adc03f8e91d6ffdda5893a81cf2c4d2390c");
    std::cout << "Passion OSM tables derived from the imported TrustZone image\n";

    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3) {
        return oem(argv[1], argv[2]);
    }

    const auto plan = qnx_sa8155_osm_plan(Json{{"original", "tz.mbn"},
                                               {"level_table", level_table},
                                               {"corner_table", corner_table},
                                               {"chip", 1}});

    assert(plan.level_table == level_table && plan.corner_table == corner_table && plan.chip == 1);
    rejects([] {
        qnx_sa8155_osm_plan(Json{{"original", "tz.mbn"}, {"level_table", 1}, {"chip", 1}});
    });
    rejects([] {
        qnx_sa8155_osm_plan(Json{
                {"original", "xbl.elf"}, {"level_table", 1}, {"corner_table", 2}, {"chip", 1}});
    });

    const auto image = qnx_sa8155_apss_hm_image(fixture().elf(), plan);
    assert(image.size() == qnx_sa8155_apss_hm_bytes);
    // Silver row 1: every field of the corner record lands in its bit range, and the index too.
    const std::size_t silver = 0xb23000 + 0x110, row1 = silver + 0x20;
    assert(word(image, row1) == (1U << 30 | 1U << 28 | 0x11U << 19 | 4U << 16 | 1U << 8 | 17U));
    assert(word(image, row1 + 8) == (41U << 8 | 31U));
    // lval + anchor + margin = 17 + 710 - 20 is below the floor of 756 mV.
    assert((word(image, row1 + 4) & 0xfff) == 756 && word(image, row1 + 4) >> 24 == 2 &&
           (word(image, row1 + 4) >> 16 & 0x3f) == 1);
    // Row 0 runs from the reference clock: lval 16 is no PLL lock value, so the PLL word has none.
    assert(word(image, silver) >> 30 == 0 && word(image, silver + 8) >> 16 == 0);
    // The voltage never falls; rows past the last level repeat it with their own index.
    unsigned previous = 0;

    for (unsigned index = 0; index < 40; ++index) {
        const auto row = silver + index * 0x20;
        const auto voltage = word(image, row + 4) & 0xfff;
        assert(voltage >= previous && (word(image, row) >> 8 & 0x3f) == index);
        previous = voltage;

        if (index >= 11) {
            assert((word(image, row) & 0xff) == 27 &&
                   word(image, row + 8) == word(image, silver + 11 * 0x20 + 8));
        }
    }

    // Each domain sits at its own base: L3 is plan rail 1, Gold rail 2, Gold_Plus rail 3.
    assert((word(image, 0xb21000 + 0x110 + 9 * 0x20) & 0xff) == 25 &&
           (word(image, 0xb21000 + 0x110 + 39 * 0x20) & 0xff) == 25);
    assert((word(image, 0xb25800 + 0x110 + 14 * 0x20) & 0xff) == 30);
    assert((word(image, 0xb27800 + 0x110 + 19 * 0x20) & 0xff) == 35);
    // Nothing outside the four tables is written.
    std::size_t written = 0;

    for (std::size_t at = 0; at < image.size(); at += 4) {
        written += word(image, at) != 0;
    }

    assert(written <= 4 * 40 * 3);
    assert(image.substr(0, 0xb21000).find_first_not_of('\0') == std::string::npos);

    // A plan set that is not in the image, too short a rail, plans that disagree and a non-ELF
    // input are refused.
    rejects([&] {
        qnx_sa8155_apss_hm_image(fixture().elf(), {level_table + 0x100000, corner_table, 1});
    });
    rejects([&] {
        auto short_rail = fixture();
        short_rail.rail(0, 8, 700, 0);
        qnx_sa8155_apss_hm_image(short_rail.elf(), plan);
    });
    rejects([&] {
        auto f = fixture();
        put(f.data, 0x1000 + 4, 1, 4);
        qnx_sa8155_apss_hm_image(f.elf(), plan);
    });
    rejects([] {
        qnx_sa8155_apss_hm_image(std::string(0x1000, 'x'), {level_table, corner_table, 1});
    });

    std::cout << "SA8155 OSM tables derived from a synthetic TrustZone plan\n";

    return 0;
}
