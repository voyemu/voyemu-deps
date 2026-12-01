#include "qnx_sa8155_osm.hpp"
#include "check.hpp"
#include <algorithm>
#include <array>
#include <vector>
namespace voyemu {
namespace {
constexpr Check need{"QNX_SA8155_OSM"};

// The clock domains in the order the OEM clock driver numbers them, each with the rail index of
// the TrustZone plan and the base of its table in APSS_HM; the readers add 0x110 for row 0.
struct Rail {
    unsigned plan;
    std::uint32_t offset;
};
constexpr std::array<Rail, 4> rails{Rail{0, 0xb23000}, Rail{2, 0xb25800}, Rail{3, 0xb27800},
                                    Rail{1, 0xb21000}};
constexpr unsigned rows = 40, level_bytes = 0x60, corner_bytes = 0x20;
// A plan ends at a record whose first word is this marker.
constexpr std::uint32_t end_marker = 0x7fffffff;
// TrustZone never programs an open-loop voltage below this floor.
constexpr unsigned voltage_floor_mv = 756;

std::uint64_t le(std::string_view bytes, std::size_t at, unsigned width) {
    need(at <= bytes.size() && width <= bytes.size() - at, "TrustZone image read beyond its end");
    std::uint64_t value = 0;

    for (unsigned i = 0; i < width; ++i) {
        value |= std::uint64_t(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }

    return value;
}

// The file bytes behind one virtual address range of a loadable segment.
class Elf {
    struct Segment {
        std::uint64_t address, bytes, offset;
    };
    std::string_view image_;
    std::vector<Segment> segments_;

public:
    explicit Elf(std::string_view image) : image_(image) {
        need(image.size() >= 0x40 &&
                     image.substr(0, 4) == "\x7f"
                                           "ELF" &&
                     image[4] == 2 && image[5] == 1,
             "TrustZone image is not a little-endian ELF64 file");
        const auto table = le(image, 0x20, 8), entry = le(image, 0x36, 2),
                   count = le(image, 0x38, 2);
        need(entry == 56 && count && count <= 256, "TrustZone program header table");

        for (std::uint64_t index = 0; index < count; ++index) {
            const auto at = table + index * entry;
            need(at <= image.size() && entry <= image.size() - at, "TrustZone program header");

            if (le(image, at, 4) == 1 && le(image, at + 32, 8)) {
                segments_.push_back(
                        {le(image, at + 16, 8), le(image, at + 32, 8), le(image, at + 8, 8)});
            }
        }
    }

    std::string_view read(std::uint64_t address, std::uint64_t bytes) const {
        for (const auto &segment : segments_) {
            if (address >= segment.address && bytes <= segment.bytes &&
                address - segment.address <= segment.bytes - bytes) {
                const auto at = segment.offset + (address - segment.address);
                need(at <= image_.size() && bytes <= image_.size() - at,
                     "TrustZone segment beyond the file");

                return image_.substr(at, bytes);
            }
        }

        need(false, "TrustZone plan outside every file-backed segment");

        return {};
    }
};

// The records of one plan, up to the end marker or the row count of a table.
std::vector<std::string_view> records(const Elf &elf, std::uint64_t address, unsigned bytes) {
    std::vector<std::string_view> out;

    for (unsigned index = 0; index < rows; ++index) {
        const auto at = address + std::uint64_t(index) * bytes;

        // The end marker may close the segment, so only its first word is read.
        if (le(elf.read(at, 4), 0, 4) == end_marker) {
            break;
        }

        out.push_back(elf.read(at, bytes));
    }

    return out;
}

void put(std::string &image, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        image[at + i] = static_cast<char>(value >> (8 * i));
    }
}
} // namespace

QnxSa8155OsmPlan qnx_sa8155_osm_plan(const Json &definition) {
    const auto number = [&](const char *key) {
        return definition.contains(key) && definition.at(key).is_number_integer() &&
               definition.at(key).get<std::int64_t>() >= 0;
    };

    need(definition.is_object() && definition.size() == 4 &&
                 definition.value("original", std::string{}) == "tz.mbn" && number("level_table") &&
                 number("corner_table") && number("chip") &&
                 definition.at("chip").get<std::int64_t>() < 2,
         "profile-qnx.json trustzone_osm needs original tz.mbn, level_table, corner_table and a "
         "chip plan set of 0 or 1");

    return {definition.at("level_table").get<std::uint64_t>(),
            definition.at("corner_table").get<std::uint64_t>(),
            definition.at("chip").get<unsigned>()};
}

std::string qnx_sa8155_apss_hm_image(std::string_view trustzone, const QnxSa8155OsmPlan &plan) {
    const Elf elf(trustzone);
    const auto levels_of = elf.read(plan.level_table, 16 * 8),
               corners_of = elf.read(plan.corner_table, 16 * 8);
    std::string image(qnx_sa8155_apss_hm_bytes, '\0');

    for (const auto &rail : rails) {
        const auto slot = (plan.chip * 8 + rail.plan * 2) * 8;
        const auto levels = records(elf, le(levels_of, slot, 8), level_bytes),
                   corners = records(elf, le(corners_of, slot, 8), corner_bytes);
        need(corners.size() > 8 && levels.size() >= corners.size(),
             "TrustZone rail plan has too few levels");
        unsigned voltage = 0;

        for (unsigned index = 0; index < rows; ++index) {
            // The writer repeats the last level up to the end of the table.
            const auto level = std::min<std::size_t>(index, corners.size() - 1);
            const auto corner = corners[level], plan_level = levels[level];
            const auto frequency = le(corner, 4, 4);
            need(frequency == le(plan_level, 4, 4), "TrustZone level and corner plans differ");
            const auto byte = [&](unsigned at) {
                return unsigned(static_cast<unsigned char>(corner[at]));
            };
            const unsigned lval = byte(8), mode = byte(10) & 3, source = byte(11) & 3,
                           mode4 = byte(12) & 7, field = byte(13) & 0x7f, l = byte(14),
                           pll_l = byte(16), corner_hi = byte(18) & 0xf,
                           corner_index = byte(19) & 0x3f;
            // The nominal open-loop voltage: lval plus the anchor of the level plus its signed
            // margin, never below the floor and never below the row before.
            const int anchor = int((le(plan_level, 8, 4) >> 16) & 0xffff),
                      margin = static_cast<std::int16_t>(le(plan_level, 56, 4) & 0xffff);
            voltage = std::max<unsigned>(
                    voltage,
                    unsigned(std::max<int>(int(voltage_floor_mv), int(lval) + anchor + margin)));
            const std::size_t row = rail.offset + 0x110 + index * 0x20;
            put(image, row,
                source << 30 | mode << 28 | field << 19 | mode4 << 16 | (index & 0x3f) << 8 | lval);
            put(image, row + 4, corner_hi << 24 | corner_index << 16 | (voltage & 0xfff));
            put(image, row + 8, (lval <= 1 ? lval : 0) << 16 | pll_l << 8 | l);
        }
    }

    return image;
}
} // namespace voyemu
