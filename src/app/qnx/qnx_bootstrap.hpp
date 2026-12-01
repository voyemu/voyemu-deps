#pragma once
#include <cstdint>
#include <string>
namespace voyemu {
// The shared memory image a QNX guest boots with. Every guest reads item 402 of the common
// partition; a guest whose libsmem checks SMEM v12 also needs the whole partition table and the
// target info record.
enum class QnxSmemLayout {
    common_partition,
    v12
};
std::string qnx_smem_memory(std::uint64_t base = 0x50000000, std::uint64_t bytes = 0x60000000,
                            QnxSmemLayout layout = QnxSmemLayout::common_partition);
} // namespace voyemu
