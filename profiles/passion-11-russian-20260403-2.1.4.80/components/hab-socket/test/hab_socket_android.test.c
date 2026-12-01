#ifdef NDEBUG
#undef NDEBUG
#endif
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#include <android/log.h>
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static unsigned port_offset, logs;
static char connected_address[INET_ADDRSTRLEN];
static int connected_port;

int __android_log_write(int priority, const char *tag, const char *text) {
    assert(priority == ANDROID_LOG_INFO && !strcmp(tag, "VoyemuHab") && text);
    ++logs;
    return 1;
}

/* Records the cluster address the libuhab dials and reaches the test peer on loopback. */
static int test_connect(int fd, const struct sockaddr *address, socklen_t size) {
    struct sockaddr_in local;
    assert(size == sizeof(local));
    memcpy(&local, address, sizeof(local));
    inet_ntop(AF_INET, &local.sin_addr, connected_address, sizeof(connected_address));
    connected_port = ntohs(local.sin_port);
    local.sin_port = htons((uint16_t)(connected_port + port_offset));
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return connect(fd, (struct sockaddr *)&local, sizeof(local));
}

#include "hab_socket.c"
#define connect test_connect
#include "hab_socket_android.c"
#undef connect

/* The cluster end of channel 16, as the QNX message_center accepts it. */
static int listener(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)(HAB_PORT_BASE + 16 + port_offset));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    assert(!bind(fd, (struct sockaddr *)&address, sizeof(address)) && !listen(fd, 2));
    return fd;
}

static void frame(int fd, const void *data, uint32_t size) {
    uint8_t head[4] = {(uint8_t)(size >> 24), (uint8_t)(size >> 16), (uint8_t)(size >> 8),
                       (uint8_t)size};
    assert(write(fd, head, 4) == 4 && write(fd, data, size) == (long)size);
}

int main(void) {
    const uint32_t output = 601U | 16U << 16;
    char buffer[512];
    uint32_t size;
    int32_t handle = 0;
    port_offset = (unsigned)(getpid() % 1000) * 4;

    /* Only MM_MISC channels are served; a missing cluster times out after a retry. */
    assert(habmm_socket_open(&handle, 502U | 16U << 16, 0xffffffffU, 0) == -HAB_EINVAL);
    assert(habmm_socket_open(&handle, output, 1, 0) == -ETIMEDOUT);
    assert(!strcmp(connected_address, "172.30.100.1") && connected_port == 47216);

    int server = listener();
    assert(!habmm_socket_open(&handle, output, 0xffffffffU, 0) && handle >= 0x7ff00000);
    int fd = accept(server, 0, 0);
    assert(fd >= 0);

    /* rpc_conn_send writes the 8-byte header and the body as two messages. */
    assert(!habmm_socket_send(handle, "HEADER08", 8, 0) &&
           !habmm_socket_send(handle, "body", 4, 0));
    uint8_t head[4];
    assert(!hab_read_all(fd, head, 4) && head[3] == 8 && !hab_read_all(fd, (uint8_t *)buffer, 8) &&
           !memcmp(buffer, "HEADER08", 8));
    assert(!hab_read_all(fd, head, 4) && head[3] == 4 && !hab_read_all(fd, (uint8_t *)buffer, 4) &&
           !memcmp(buffer, "body", 4));

    frame(fd, "{\"value\":6}", 11);
    size = sizeof(buffer);
    assert(!habmm_socket_recv(handle, buffer, &size, 0xffffffffU, 0) && size == 11 &&
           !memcmp(buffer, "{\"value\":6}", 11));

    /* An oversized message is consumed and refused; the next one stays whole. */
    memset(buffer, 'x', 300);
    frame(fd, buffer, 300);
    frame(fd, "next", 4);
    size = 8;
    assert(habmm_socket_recv(handle, buffer, &size, 0xffffffffU, 0) == -HAB_EINVAL && size == 0);
    size = 8;
    assert(!habmm_socket_recv(handle, buffer, &size, 0xffffffffU, 0) && size == 4);
    size = 8;
    assert(habmm_socket_recv(handle, buffer, &size, 50, 0) == -ETIMEDOUT);

    /* The cluster closing the channel fails it; libmrpc closes and dials again. */
    close(fd);
    size = 8;
    assert(habmm_socket_recv(handle, buffer, &size, 0xffffffffU, 0) == -HAB_EIO);
    assert(!habmm_socket_close(handle) && habmm_socket_send(handle, "a", 1, 0) == -HAB_EINVAL);
    assert(!habmm_socket_open(&handle, output, 0xffffffffU, 0));
    fd = accept(server, 0, 0);
    frame(fd, "again", 5);
    size = 8;
    assert(!habmm_socket_recv(handle, buffer, &size, 0xffffffffU, 0) && size == 5);
    assert(!habmm_socket_close(handle) && logs > 0);
    close(fd);
    close(server);
    puts("hab_socket_android ok");

    return 0;
}
