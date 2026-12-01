#include "qnx_bootstrap.hpp"
#include "error.hpp"
#include <stdexcept>
namespace voyemu {
namespace {
// The launcher loads every QNX profile image at this address, so the target info record describes
// this window and not the emulated RAM bank the profile declares.
constexpr std::uint64_t smem_load_base = 0x86000000;
constexpr std::uint64_t smem_load_bytes = 0x200000;
// The partition table owns the last page of the image; entries follow its header at a fixed stride.
constexpr std::size_t smem_table = 0x1ff000, smem_entry = 0x20, smem_stride = 0x30;
// The target info record starts right after the last table entry.
constexpr std::size_t smem_target_info = 0x1ff350;
// One row per partition in table order: the geometry the SA8155 boot loader gives SMEM v12.
struct SmemPartition {
    std::uint32_t start;
    std::uint32_t bytes;
    std::uint32_t tag;
    std::uint16_t left;
    std::uint16_t right;
    std::uint32_t tail;
};
constexpr SmemPartition smem_partitions[] = {
        {0x1ff000, 0x001000, 1, 0xffff, 0xffff, 0x00},
        {0x1cf000, 0x030000, 3, 0x0000, 0x0002, 0x20},
        {0x1af000, 0x020000, 3, 0x0000, 0x0005, 0x20},
        {0x17f000, 0x030000, 3, 0x0000, 0x0003, 0x20},
        {0x173000, 0x00c000, 3, 0x0002, 0x0003, 0x20},
        {0x16f000, 0x004000, 3, 0x0000, 0x0008, 0x20},
        {0x16b000, 0x004000, 3, 0x0007, 0x0008, 0x20},
        {0x169000, 0x002000, 3, 0x0005, 0x0007, 0x20},
        {0x167000, 0x002000, 3, 0x0003, 0x0007, 0x20},
        {0x165000, 0x002000, 3, 0x0002, 0x0007, 0x20},
        {0x163000, 0x002000, 3, 0x0007, 0x0001, 0x20},
        {0x15f000, 0x004000, 3, 0x0001, 0x0008, 0x20},
        {0x0e3000, 0x07c000, 3, 0x0000, 0x0001, 0x20},
        {0x0c3000, 0x020000, 3, 0x0001, 0x0002, 0x20},
        {0x0b3000, 0x010000, 3, 0x0001, 0x0003, 0x20},
        {0x001000, 0x0b2000, 3, 0xfffe, 0xfffe, 0x20},
        {0x000000, 0x001000, 3, 0xffff, 0xffff, 0x00},
};
constexpr std::size_t smem_partition_count = sizeof(smem_partitions) / sizeof(smem_partitions[0]);
// The common partition is the one the launcher allocates its own records from.
constexpr std::uint32_t smem_common_start = 0x1000;
constexpr std::uint32_t smem_common_cursor = 0x90;
} // namespace

std::string qnx_smem_memory(std::uint64_t base, std::uint64_t bytes, QnxSmemLayout layout) {
    if (base % 4096 || bytes % 4096 || bytes < 64 * 1024 * 1024 || base > 0xffffffffULL ||
        bytes > 0x100000000ULL - base) {
        throw VoyemuError("QNX_SMEM_RAM_GEOMETRY", "unsupported shared memory RAM geometry");
    }

    std::string output(smem_load_bytes, 0);
    auto put = [&](std::size_t at, std::uint64_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) {
            output[at + i] = static_cast<char>(value >> (i * 8));
        }
    };

    if (layout == QnxSmemLayout::common_partition) {
        // One partition table entry: the common partition that holds item 402.
        put(0x1ff000, 0x434f5424, 4);
        put(0x1ff008, 1, 4);
        put(0x1ff020, 0x1000, 4);
        put(0x1ff02c, 0xfffefffe, 4);
        put(0x1000, 0x54525024, 4);
        put(0x1004, 0xfffefffe, 4);
        put(0x100c, 0x90, 4);
    } else {
        // The guest reads the version, then spins until the allocator word says the partitions
        // exist; it checks every partition header against its table entry and maps the target
        // info that the WONCE pointer names.
        put(0x5c, 0x000c0000, 4);
        put(0xc0, 1, 4);
        put(0xc4, smem_common_start, 4);
        put(smem_table, 0x434f5424, 4);
        put(smem_table + 4, 1, 4);
        put(smem_table + 8, smem_partition_count, 4);

        for (std::size_t index = 0; index < smem_partition_count; ++index) {
            const auto &partition = smem_partitions[index];
            const auto entry = smem_table + smem_entry + smem_stride * index;
            put(entry, partition.start, 4);
            put(entry + 4, partition.bytes, 4);
            put(entry + 8, partition.tag, 4);
            put(entry + 0xc, partition.left, 2);
            put(entry + 0xe, partition.right, 2);
            put(entry + 0x10, partition.tail, 4);

            // The table entry describes the table page and the sentinel describes nothing.
            if (index == 0 || index + 1 == smem_partition_count) {
                continue;
            }

            put(partition.start, 0x54525024, 4);
            put(partition.start + 4, partition.left, 2);
            put(partition.start + 6, partition.right, 2);
            put(partition.start + 8, partition.bytes, 4);
            put(partition.start + 0xc,
                partition.start == smem_common_start ? smem_common_cursor : smem_entry, 4);
            put(partition.start + 0x10, partition.bytes, 4);
        }

        put(smem_target_info, 0x49494953, 4);
        put(smem_target_info + 4, smem_load_bytes, 4);
        put(smem_target_info + 8, smem_load_base, 8);
        put(smem_target_info + 0x10, 625, 2);
    }

    // Item 402 of the common partition describes the emulated RAM bank.
    put(0x1020, 0xa5a5, 2);
    put(0x1022, 402, 2);
    put(0x1024, 0x60, 4);
    put(0x1030, 0xaf9ec4e29da5e0a8ULL, 8);
    put(0x1040, 1, 4);
    put(0x1058, base, 8);
    put(0x106c, 14, 4);
    put(0x1074, 1, 4);
    put(0x1088, bytes, 8);

    return output;
}
} // namespace voyemu
