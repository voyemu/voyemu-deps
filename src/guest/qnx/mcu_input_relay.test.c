/* The receipt-only vehicle relay of the Passion front library against a scripted host reply. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned long usize;
typedef struct {
    u32 magic, version, state, opcode, seq, in_len, out_len, fault;
    u64 args[16], result, tid, reserved[10];
    unsigned char data[3840];
} Packet;
static Packet storage, *packet = &storage;
static const char *relay = "1";
static unsigned calls, held;
static u64 reply_sequence, last_acknowledged;

static char *getenv(const char *name) {
    assert(!strcmp(name, "QGFX_MCU_RELAY"));

    return (char *)relay;
}

static void acquire(void) {
    assert(!held);
    held = 1;
}

static void release(void) {
    assert(held);
    held = 0;
}

static void copy(void *d, const void *s, usize n) {
    memcpy(d, s, n);
}

static void emit(const char *text) {
    (void)text;
}

/* The host answers opcode 364 with the scripted words and sequence. */
static u64 call(u32 op, const u64 *args, unsigned n, const void *input, unsigned bytes) {
    assert(held && op == 364 && n == 1 && !input && !bytes);
    calls++;
    last_acknowledged = args[0];

    return reply_sequence;
}

static void reply(u64 sequence, u32 first, u32 second, u32 bytes) {
    u32 words[2] = {first, second};

    reply_sequence = sequence;
    packet->out_len = bytes;
    packet->fault = 0;
    memcpy(packet->data, words, sizeof(words));
}

static void *mcu_file_open(const char *path, const char *mode) {
    (void)path;
    (void)mode;
    assert(!"a receipt-only relay never writes the OEM simulator stream");

    return 0;
}

static usize mcu_file_write(const void *data, usize size, usize count, void *file) {
    (void)data;
    (void)size;
    (void)file;

    return count;
}

static int mcu_file_close(void *file) {
    (void)file;

    return 0;
}

#define QGFX_MCU_TEST 1
#define QGFX_PASSION_ROOT_IMAGEFS 1
#include "mcu_input_relay.c"

int main(void) {
    (void)mcu_file_write;
    (void)mcu_file_close;
    (void)emit;
    /* A receipt of revision 5 with the 1598 fields of the catalogue is acknowledged with the next
     * request. */
    reply(5, 2, 1598, 8);
    relay_mcu_input();
    assert(calls == 1 && last_acknowledged == 0 && mcu_acknowledged == 5 && mcu_delivered == 1);
    reply(5, 2, 1598, 8);
    relay_mcu_input();
    assert(calls == 2 && last_acknowledged == 5 && mcu_acknowledged == 5 && mcu_delivered == 1);

    /* A full-values reply, a receipt without fields, a wrong format word, a faulted packet and an
     * older revision leave the acknowledgement where it was. */
    reply(6, 1, 579, 581 * 4);
    relay_mcu_input();
    reply(6, 2, 0, 8);
    relay_mcu_input();
    reply(6, 1, 1598, 8);
    relay_mcu_input();
    reply(6, 2, 1598, 8);
    packet->fault = 1;
    relay_mcu_input();
    reply(4, 2, 1598, 8);
    relay_mcu_input();
    assert(mcu_acknowledged == 5 && mcu_delivered == 1 && !held);

    /* Without the relay switch the host is never asked. */
    relay = "0";
    reply(7, 2, 1598, 8);
    relay_mcu_input();
    assert(calls == 7 && mcu_acknowledged == 5);
    puts("Passion receipt-only vehicle relay passed");

    return 0;
}
