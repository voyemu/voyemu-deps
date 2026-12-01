#include <cinttypes>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using hv_vcpu_t = std::uint64_t;
using hv_return_t = int;
constexpr hv_return_t HV_SUCCESS = 0;
constexpr unsigned HV_GIC_DISTRIBUTOR_REG_GICD_TYPER = 4;
enum MemTxResult {
    MEMTX_OK,
    MEMTX_ERROR
};
static unsigned dist_reads, dist_writes, redist_reads, redist_writes, syncs, writebacks;
static std::map<unsigned, std::uint64_t> dist_registers;

static hv_return_t hv_gic_get_distributor_reg(unsigned reg, std::uint64_t *value) {
    ++dist_reads;
    *value = dist_registers[reg];

    return HV_SUCCESS;
}

static hv_return_t hv_gic_set_distributor_reg(unsigned reg, std::uint64_t value) {
    ++dist_writes;
    dist_registers[reg] = value;

    return HV_SUCCESS;
}

static hv_return_t hv_gic_get_redistributor_reg(hv_vcpu_t, unsigned, std::uint64_t *value) {
    ++redist_reads;
    *value = 0;

    return HV_SUCCESS;
}

static hv_return_t hv_gic_set_redistributor_reg(hv_vcpu_t, unsigned, std::uint64_t) {
    ++redist_writes;

    return HV_SUCCESS;
}

// Generated from the actual owned bridge in qnx-host.patch, never a test copy.
#include VOYEMU_HVF_GIC_TRANSFER_HEADER

struct Env {
    bool a64 = true, big_endian = false;
};
struct ARMCPU {
    Env env;
};
struct Accel {
    hv_vcpu_t fd = 0;
};
struct CPUState {
    int cpu_index = 0;
    ARMCPU arm;
    Accel data;
    Accel *accel = &data;
};
struct AddressSpace {};
static CPUState current_cpu;
static std::uint64_t regs[33];
static std::uint32_t instruction = 0xf8008402U;
constexpr unsigned HV_REG_PC = 32;
constexpr unsigned MEMTXATTRS_UNSPECIFIED = 0;

static ARMCPU *ARM_CPU(CPUState *cpu) {
    return &cpu->arm;
}

static bool is_a64(Env *env) {
    return env->a64;
}

static bool arm_cpu_data_is_big_endian(Env *env) {
    return env->big_endian;
}

static void cpu_synchronize_state(CPUState *) {
    ++syncs;
}

static hv_return_t hv_vcpu_get_reg(hv_vcpu_t, unsigned reg, std::uint64_t *value) {
    *value = regs[reg];

    return HV_SUCCESS;
}

static int cpu_memory_rw_debug(CPUState *, std::uint64_t, std::uint8_t *bytes, unsigned length,
                               bool write) {
    if (length != 4 || write) {
        return -1;
    }

    std::memcpy(bytes, &instruction, 4);

    return 0;
}

static std::uint32_t ldl_le_p(const std::uint8_t *bytes) {
    std::uint32_t value;

    std::memcpy(&value, bytes, 4);

    return value;
}

static void stq_le_p(std::uint8_t *bytes, std::uint64_t value) {
    std::memcpy(bytes, &value, 8);
}

static std::uint64_t ldn_le_p(const std::uint8_t *bytes, unsigned length) {
    std::uint64_t value = 0;

    std::memcpy(&value, bytes, length);

    return value;
}

static void stn_le_p(std::uint8_t *bytes, std::uint64_t value, unsigned length) {
    std::memcpy(bytes, &value, length);
}

static std::uint32_t extract32(std::uint32_t value, unsigned start, unsigned length) {
    return (value >> start) & (length == 32 ? ~0U : (1U << length) - 1);
}

static std::int64_t sextract64(std::uint64_t value, unsigned start, unsigned length) {
    return static_cast<std::int64_t>(value << (64 - length - start)) >> (64 - length);
}

static unsigned ctz32(std::uint32_t value) {
    return static_cast<unsigned>(__builtin_ctz(value));
}

// A device window without a valid syndrome, like the AOP message RAM the OEM qcore reads by pairs.
constexpr std::uint64_t device_base = 0x0c3f0000, device_bytes = 0x1000;
static std::uint8_t device[device_bytes];
static unsigned device_reads, device_writes;

static MemTxResult address_space_read(AddressSpace *, std::uint64_t ipa, unsigned,
                                      std::uint8_t *bytes, unsigned length) {
    if (ipa < device_base || ipa + length > device_base + device_bytes) {
        return MEMTX_ERROR;
    }

    ++device_reads;
    std::memcpy(bytes, device + (ipa - device_base), length);

    return MEMTX_OK;
}

static std::uint64_t hvf_get_reg(CPUState *, unsigned reg) {
    return reg == 31 ? 0 : regs[reg];
}

static void hvf_set_reg(CPUState *, unsigned reg, std::uint64_t value) {
    ++writebacks;
    regs[reg] = value;
}

static void error_report(const char *, ...) {}

static MemTxResult address_space_write(AddressSpace *, std::uint64_t ipa, unsigned,
                                       const std::uint8_t *bytes, unsigned length) {
    if (ipa >= device_base && ipa + length <= device_base + device_bytes) {
        ++device_writes;
        std::memcpy(device + (ipa - device_base), bytes, length);

        return MEMTX_OK;
    }

    if (ipa < 0x08000000 || ipa >= 0x08010000 || length > 8) {
        return MEMTX_ERROR;
    }

    std::uint64_t value = 0;
    std::memcpy(&value, bytes, length);
    HVFGICMMIO op = {};
    op.offset = static_cast<std::uint32_t>(ipa - 0x08000000);
    op.length = length;
    op.value = value;
    op.writing = true;
    hvf_gic_mmio_transfer(0, &op);

    return op.result;
}

// Actual patched QEMU decoder/handler with a fake CPU and actual bridge above.
#include VOYEMU_HVF_STR_WRITEBACK_HEADER

static void check(bool ok, std::string_view message) {
    if (!ok) {
        throw std::runtime_error(std::string(message));
    }
}

static unsigned calls() {
    return dist_reads + dist_writes + redist_reads + redist_writes;
}

static void reset() {
    dist_reads = dist_writes = redist_reads = redist_writes = syncs = writebacks = 0;
    dist_registers.clear();
    std::memset(regs, 0, sizeof(regs));
    std::memset(device, 0, sizeof(device));
    device_reads = device_writes = 0;
    current_cpu.arm.env = {};
    instruction = 0xf8008402U;
}

static void put_device(unsigned offset, std::uint64_t value, unsigned length) {
    std::memcpy(device + offset, &value, length);
}

static std::uint64_t device_value(unsigned offset, unsigned length) {
    std::uint64_t value = 0;

    std::memcpy(&value, device + offset, length);

    return value;
}

// Every addressing form of the integer decoder, run through the actual handler of the patch.
static void integer_access_tests() {
    AddressSpace space;
    HVFIntegerAccess access;

    // LDP W8, W9, [X0, #12]: the qcore read of the AOP DRV15 block that stopped the engine.
    reset();
    instruction = 0x2941a408U;
    check(hvf_decode_integer_access(instruction, &access) && access.load && access.rn == 0 &&
                  access.rt == 8 && access.rt2 == 9 && access.size == 4 && access.offset == 12 &&
                  access.writeback == 0 && !access.sixty_four,
          "LDP W8, W9, [X0, #12] decoded");
    put_device(0xc, 0x85f20000U, 4);
    put_device(0x10, 0x9d8U, 4);
    regs[0] = device_base;
    regs[8] = regs[9] = ~std::uint64_t{0};
    check(hvf_handle_integer_access(&current_cpu, &space, device_base + 12, device_base + 12,
                                    false) &&
                  regs[8] == 0x85f20000U && regs[9] == 0x9d8U && regs[0] == device_base &&
                  device_reads == 2,
          "pair load fills both registers zero-extended and keeps the base");
    check(!hvf_handle_integer_access(&current_cpu, &space, device_base + 12, device_base + 12,
                                     true),
          "a store abort never runs a load");
    check(!hvf_handle_integer_access(&current_cpu, &space, device_base + 16, device_base + 16,
                                     false),
          "an address other than base plus offset is rejected");

    // LDR X3, [X1, X2, LSL #3]: register offset, scaled by the access size.
    reset();
    instruction = 0xf8627823U;
    put_device(0x10, 0x1122334455667788ULL, 8);
    regs[1] = device_base;
    regs[2] = 2;
    check(hvf_decode_integer_access(instruction, &access) && access.register_offset &&
                  access.shift && access.rm == 2 && access.size == 8,
          "LDR X3, [X1, X2, LSL #3] decoded");
    check(hvf_handle_integer_access(&current_cpu, &space, device_base + 16, device_base + 16,
                                    false) &&
                  regs[3] == 0x1122334455667788ULL && regs[1] == device_base && regs[2] == 2 &&
                  writebacks == 1,
          "register-offset load reads the scaled address and never writes the base back");

    // STR W5, [X6, #-4]!: pre-index store moves the base once.
    reset();
    instruction = 0xb81fccc5U;
    regs[5] = 0xffffffffcafef00dULL;
    regs[6] = device_base + 0x24;
    check(hvf_handle_integer_access(&current_cpu, &space, device_base + 0x20, device_base + 0x20,
                                    true) &&
                  device_value(0x20, 8) == 0xcafef00dU && regs[6] == device_base + 0x20 &&
                  device_writes == 1,
          "pre-index store writes the low word and moves the base");

    // LDP X1, X2, [X0], #16: post-index pair reads at the base and moves it after both loads.
    reset();
    instruction = 0xa8c10801U;
    put_device(0x40, 1, 8);
    put_device(0x48, 2, 8);
    regs[0] = device_base + 0x40;
    check(hvf_handle_integer_access(&current_cpu, &space, device_base + 0x40, device_base + 0x40,
                                    false) &&
                  regs[1] == 1 && regs[2] == 2 && regs[0] == device_base + 0x50,
          "post-index pair moves the base by the immediate");

    // STP X3, XZR, [X0, #16]: a pair whose second register is XZR still stores both halves.
    reset();
    instruction = 0xa9017c03U;
    put_device(0x18, ~std::uint64_t{0}, 8);
    regs[0] = device_base;
    regs[3] = 0x0102030405060708ULL;
    check(hvf_decode_integer_access(instruction, &access) && access.pair && access.rt2 == 31 &&
                  hvf_handle_integer_access(&current_cpu, &space, device_base + 16,
                                            device_base + 16, true) &&
                  device_value(0x10, 8) == 0x0102030405060708ULL && device_value(0x18, 8) == 0 &&
                  device_writes == 2 && writebacks == 0,
          "STP with XZR stores zero as the second half and leaves the base alone");

    // LDRSW X7, [X0, #4]: sign-extended word.
    reset();
    instruction = 0xb9800407U;
    put_device(4, 0x80000001U, 4);
    regs[0] = device_base;
    check(hvf_handle_integer_access(&current_cpu, &space, device_base + 4, device_base + 4,
                                    false) &&
                  regs[7] == 0xffffffff80000001ULL,
          "LDRSW sign-extends into the 64-bit register");

    // LDR Q0, [X0]: SIMD stays unsupported, and a pair crossing a page is refused.
    reset();
    instruction = 0x3dc00000U;
    check(!hvf_decode_integer_access(instruction, &access), "SIMD load refused");
    instruction = 0x29402408U;
    regs[0] = device_base + 0xffc;
    check(!hvf_handle_integer_access(&current_cpu, &space, device_base + 0xffc, device_base + 0xffc,
                                     false) &&
                  device_reads == 0 && writebacks == 0,
          "pair crossing a page refused before any access");
    // LDR X1, [SP, #8]: SP addressing is refused.
    instruction = 0xf94007e1U;
    check(hvf_decode_integer_access(instruction, &access) && access.rn == 31 &&
                  !hvf_handle_integer_access(&current_cpu, &space, 8, 8, false),
          "SP base refused");
}

static HVFGICMMIO transfer(bool redist, unsigned offset, unsigned length, bool writing,
                           std::uint64_t value = 0) {
    HVFGICMMIO op = {};

    op.redist = redist;
    op.writing = writing;
    op.offset = offset;
    op.length = length;
    op.value = value;
    hvf_gic_mmio_transfer(0, &op);

    return op;
}

int main() {
    try {
        reset();

        for (unsigned offset : {0x6000U, 0x6008U, 0x60f8U}) {
            auto read = transfer(false, offset, 8, false, ~std::uint64_t{0});
            check(read.result == MEMTX_OK && read.value == 0,
                  "reserved IROUTER IRQ0..31 must read zero");
            auto write = transfer(false, offset, 8, true, ~std::uint64_t{0});
            check(write.result == MEMTX_OK && calls() == 0,
                  "reserved IROUTER IRQ0..31 must ignore writes without HV API");
        }

        for (unsigned offset : {0x6000U, 0x6004U, 0x60f8U, 0x60fcU}) {
            auto read = transfer(false, offset, 4, false, ~std::uint64_t{0});
            check(read.result == MEMTX_OK && read.value == 0, "reserved 32-bit lanes read zero");
            check(transfer(false, offset, 4, true, 0x12345678).result == MEMTX_OK && calls() == 0,
                  "reserved 32-bit writes ignored without API");
        }

        auto final_byte = transfer(false, 0x60ff, 1, false, 0xff);
        check(final_byte.result == MEMTX_OK && final_byte.value == 0 && calls() == 0,
              "reserved final byte lane");

        for (auto [offset, length] :
             {std::pair{0x6000U, 16U}, std::pair{0x6001U, 8U}, std::pair{0x60fcU, 8U},
              std::pair{0x6000U, 0U}, std::pair{0x6000U, 3U}}) {
            check(transfer(false, offset, length, true).result == MEMTX_ERROR && calls() == 0,
                  "invalid reserved access rejected");
        }

        check(transfer(false, 0x5ff8, 8, true).result == MEMTX_ERROR && calls() == 0,
              "previous unknown distributor register stays unknown");
        check(transfer(true, 0x6000, 8, true).result == MEMTX_ERROR && calls() == 0,
              "redistributor offset6000 stays unknown");
        check(transfer(false, 0x6100, 8, true, 0x1122334455667788ULL).result == MEMTX_OK &&
                      dist_writes == 1 && dist_reads == 0,
              "first valid SPI retains API write");
        auto first_spi = transfer(false, 0x6100, 8, false);
        check(first_spi.result == MEMTX_OK && first_spi.value == 0x1122334455667788ULL &&
                      dist_reads == 1,
              "first valid SPI retains API read");
        check(transfer(false, 0x6104, 4, true, 0xaabbccdd).result == MEMTX_OK &&
                      dist_registers[0x6100] == 0xaabbccdd55667788ULL,
              "valid SPI partial update preserves other lane");
        check(transfer(false, 0x7fd8, 8, true, 0x55).result == MEMTX_OK &&
                      dist_registers[0x7fd8] == 0x55,
              "last normal SPI route remains implemented");
        reset();
        unsigned rn, rt, length;
        std::int32_t offset;
        bool preindex;
        check(hvf_decode_str_writeback(instruction, &rn, &rt, &offset, &length, &preindex) &&
                      rn == 0 && rt == 2 && offset == 8 && length == 8 && !preindex,
              "actual OEM instruction decoded as STR X2,[X0],#8");
        AddressSpace space;
        regs[0] = 0x08006000;
        regs[2] = 0xfedcba9876543210ULL;
        regs[HV_REG_PC] = 0x85708214;
        check(hvf_handle_str_writeback_mmio(&current_cpu, &space, regs[0], regs[0]),
              "actual reserved IROUTER STR completed");
        check(regs[0] == 0x08006008 && writebacks == 1 && calls() == 0 &&
                      regs[2] == 0xfedcba9876543210ULL && regs[HV_REG_PC] == 0x85708214,
              "successful reserved store advances base once without changing PC/source or HV API");
        reset();
        regs[0] = 0x08006100;
        regs[2] = 0x1234;
        regs[HV_REG_PC] = 0x85708214;
        check(hvf_handle_str_writeback_mmio(&current_cpu, &space, regs[0], regs[0]) &&
                      regs[0] == 0x08006108 && dist_registers[0x6100] == 0x1234 && dist_writes == 1,
              "valid route store and writeback still reach API");
        reset();
        regs[0] = 0x08005ff8;
        regs[2] = 0x1234;
        check(!hvf_handle_str_writeback_mmio(&current_cpu, &space, regs[0], regs[0]) &&
                      regs[0] == 0x08005ff8 && writebacks == 0 && calls() == 0,
              "unknown bus rejection cannot advance base");
        reset();
        regs[0] = 0x08006001;
        check(!hvf_handle_str_writeback_mmio(&current_cpu, &space, regs[0], regs[0]) &&
                      writebacks == 0,
              "misaligned store rejected without writeback");
        reset();
        regs[0] = 0x08006000;
        current_cpu.arm.env.big_endian = true;
        check(!hvf_handle_str_writeback_mmio(&current_cpu, &space, regs[0], regs[0]) &&
                      writebacks == 0 && calls() == 0,
              "unsupported endian rejected");
        integer_access_tests();
        std::cout << "HVF reserved IROUTER, actual STR writeback and integer access regression "
                     "passed\n";

        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';

        return 1;
    }
}
