#pragma once
#include "model.hpp"
#include <cstdint>
#include <string>
#include <string_view>
namespace voyemu {
// The OSM lookup tables of the four SA8155 CPU clock domains. On hardware TrustZone writes them
// into APSS_HM before the HLOS starts, and the OEM clock driver of the QNX guest reads them back;
// with zero tables it stops in Clock_DriverInit. The tables are OEM firmware data, so they are
// derived at preparation from the imported TrustZone image and never stored in the repository.
inline constexpr std::uint64_t qnx_sa8155_apss_hm_address = 0x17800000;
inline constexpr std::uint64_t qnx_sa8155_apss_hm_bytes = 0xd00000;

// Where the TrustZone image keeps its DCVS plans, as profile-qnx.json declares under
// "trustzone_osm": two tables of 16 record pointers indexed by chip plan set and rail, one to the
// level records (0x60 bytes) and one to the corner records (0x20 bytes) of each rail.
struct QnxSa8155OsmPlan {
    std::uint64_t level_table = 0, corner_table = 0;
    unsigned chip = 0;
};

QnxSa8155OsmPlan qnx_sa8155_osm_plan(const Json &definition);

// The whole APSS_HM window with the four tables, rebuilt the way the TrustZone writer lays out
// each row; the open-loop voltage is the plan value without the fuse terms TrustZone adds at boot.
std::string qnx_sa8155_apss_hm_image(std::string_view trustzone, const QnxSa8155OsmPlan &plan);
} // namespace voyemu
