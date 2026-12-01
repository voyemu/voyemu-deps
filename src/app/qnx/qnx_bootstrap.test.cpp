#include "qnx_bootstrap.hpp"
#include "process.hpp"
#include "qnx_passion_smem.hpp"
#include <cassert>
#include <initializer_list>
#include <iostream>

static void passion_bank_test() {
    using voyemu::qnx_passion_smem_bank_valid;
    assert(qnx_passion_smem_bank_valid(0x40400000, 0x6fc00000));
    assert(qnx_passion_smem_bank_valid(0x50000000, 0x60000000));

    for (auto base : {0x3ffff000ULL, 0x40000000ULL, 0x40100000ULL, 0x40200000ULL, 0x40300000ULL,
                      0x40301000ULL, 0x40302000ULL}) {
        assert(!qnx_passion_smem_bank_valid(base, 0xb0000000 - base));
    }

    assert(!qnx_passion_smem_bank_valid(0x40400001, 0x6fbfffff));
    assert(!qnx_passion_smem_bank_valid(0x40400000, 0x6fc01000));
    assert(!qnx_passion_smem_bank_valid(0x40400000, 0x6fbff000));
    assert(!qnx_passion_smem_bank_valid(0x50001000, 0x5ffff000));
    assert(!qnx_passion_smem_bank_valid(0xfffffffffffff000ULL, 0x1000));
    const auto memory = voyemu::qnx_passion_smem_memory();
    auto read = [](const std::string &image, unsigned offset, unsigned width) {
        std::uint64_t v = 0;

        for (unsigned i = 0; i < width; i++) {
            v |= std::uint64_t(static_cast<unsigned char>(image.at(offset + i))) << (8 * i);
        }

        return v;
    };
    assert(memory.size() == 2 * 1024 * 1024 && read(memory, 0x1058, 8) == 0x40400000 &&
           read(memory, 0x1088, 8) == 0x6fc00000);
    // The guest spins until the allocator word is set and describes partitions from the table.
    assert(read(memory, 0xc0, 4) == 1 && read(memory, 0x1ff004, 4) == 1 &&
           read(memory, 0x1ff008, 4) == 17 && read(memory, 0x1ff350, 4) == 0x49494953);
    const auto wonce = voyemu::qnx_passion_wonce_memory();
    assert(wonce.size() == voyemu::qnx_passion_wonce_bytes &&
           read(wonce, voyemu::qnx_passion_wonce_offset, 8) == voyemu::qnx_passion_smem_target);
    assert(wonce.find_first_not_of('\0') == voyemu::qnx_passion_wonce_offset);
    // The WONCE pointer names the target info record, which describes the loaded image.
    const auto target = voyemu::qnx_passion_smem_target - 0x86000000;
    assert(read(memory, target, 4) == 0x49494953 && read(memory, target + 4, 4) == memory.size() &&
           read(memory, target + 8, 8) == 0x86000000);
    // As libsmem checks it: every partition between the table page and the sentinel starts with a
    // $PRT header whose size and hosts repeat its table entry, inside the image and unshared.
    const auto entries = read(memory, 0x1ff008, 4);
    std::uint64_t covered = 0;

    for (unsigned index = 1; index + 1 < entries; ++index) {
        const unsigned entry = 0x1ff020 + 0x30 * index;
        const auto start = read(memory, entry, 4), bytes = read(memory, entry + 4, 4);
        assert(start % 4096 == 0 && bytes % 4096 == 0 && start + bytes <= 0x1ff000);
        assert(read(memory, start, 4) == 0x54525024 && read(memory, start + 8, 4) == bytes &&
               read(memory, start + 4, 4) == read(memory, entry + 0xc, 4));
        covered += bytes;
    }

    assert(covered == 0x1ff000 - 0x1000);
    // Item 402 stays in the common partition the allocator word names.
    assert(read(memory, 0xc4, 4) == 0x1000 && read(memory, 0x1022, 2) == 402);
    auto baseline = voyemu::qnx_smem_memory(0x50000000, 0x60000000, voyemu::QnxSmemLayout::v12);

    for (unsigned i = 0; i < 8; i++) {
        baseline[0x1058 + i] = memory[0x1058 + i];
        baseline[0x1088 + i] = memory[0x1088 + i];
    }

    assert(baseline == memory); // No other Qualcomm SMEM fields change.
}

int main() {
    try {
        passion_bank_test();
        const auto bytes = voyemu::qnx_smem_memory();

        if (voyemu::sha256_bytes(bytes) !=
            "613cabce3ed6e0e9cbce818bbb6560ea0e08dfa977ae12f7bd175bc26d6d3127") {
            throw std::runtime_error("SMEM source parity");
        }

        bool failed = false;
        try {
            voyemu::qnx_smem_memory(1, 1);
        } catch (...) {
            failed = true;
        }

        if (!failed) {
            throw std::runtime_error("unaligned bank accepted");
        }

        std::cout
                << "SMEM constructed from memory geometry; exact accepted SHA and invalid bank guard passed\n";

        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';

        return 1;
    }
}
