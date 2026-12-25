#define _GNU_SOURCE
#include "ops_posix.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static double reloj(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

void ops_posix_init(OpsPosix *p, const int16_t *pcm, uint32_t n, double factor) {
    memset(p, 0, sizeof(*p));
    p->sock = -1; p->pcm = pcm; p->pcm_n = n; p->factor = factor; p->t0 = reloj();
}

/* Arranca cerca del desborde de 32 bits: el cliente tiene que tolerar que el reloj de la vuelta */
static uint32_t o_now(void *u) { OpsPosix *p = u; return 0xFFFFF000u + (uint32_t)((reloj() - p->t0) * 1000.0 * p->factor); }

static void o_close(void *u) { OpsPosix *p = u; if (p->sock >= 0) close(p->sock); p->sock = -1; }

static int32_t o_open(void *u, uint8_t ep) {
    OpsPosix *p = u;
    struct sockaddr_in a;
    o_close(u);
    p->aperturas++;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)p->puerto[ep]);
    if (inet_pton(AF_INET, p->host[ep], &a.sin_addr) != 1) return -1;
    p->sock = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (p->sock < 0) return -1;
    int uno = 1;
    setsockopt(p->sock, IPPROTO_TCP, TCP_NODELAY, &uno, sizeof(uno));
    if (connect(p->sock, (struct sockaddr *)&a, sizeof(a)) < 0 && errno != EINPROGRESS) { o_close(u); return -1; }
    return 0;
}

static int32_t o_state(void *u) {
    OpsPosix *p = u;
    struct pollfd f = { p->sock, POLLOUT, 0 };
    if (p->sock < 0) return -1;
    if (poll(&f, 1, 0) <= 0) return 0;
    int e = 0;
    socklen_t n = sizeof(e);
    if (getsockopt(p->sock, SOL_SOCKET, SO_ERROR, &e, &n) < 0 || e != 0) return -1;
    return (f.revents & POLLOUT) ? 1 : 0;
}

static int32_t o_send(void *u, const uint8_t *b, uint32_t n) {
    OpsPosix *p = u;
    ssize_t r = send(p->sock, b, n, MSG_NOSIGNAL);
    if (r < 0) return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
    return (int32_t)r;
}

static int32_t o_recv(void *u, uint8_t *b, uint32_t n) {
    OpsPosix *p = u;
    ssize_t r = recv(p->sock, b, n, 0);
    if (r == 0) return -1;
    if (r < 0) return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
    return (int32_t)r;
}

static int32_t o_mic_start(void *u, uint32_t rate) {
    OpsPosix *p = u;
    p->rate = rate; p->pcm_pos = 0; p->mic_on = 1; p->mic_t0 = o_now(u);
    return p->pcm ? 0 : -1;
}

static int32_t o_mic_read(void *u, int16_t *o, uint32_t max) {
    OpsPosix *p = u;
    uint32_t hasta = (uint32_t)((uint64_t)(o_now(u) - p->mic_t0) * p->rate / 1000u);
    if (hasta > p->pcm_n) hasta = p->pcm_n;
    if (p->mic_falla_en > 0 && p->pcm_pos >= (uint32_t)p->mic_falla_en) return -1;
    uint32_t k = hasta - p->pcm_pos;
    if (k > max) k = max;
    memcpy(o, p->pcm + p->pcm_pos, k * 2u);
    p->pcm_pos += k;
    return (int32_t)k;
}

static void o_mic_stop(void *u) { ((OpsPosix *)u)->mic_on = 0; }

static void o_entropy(void *u, uint8_t *o, uint32_t n) {
    (void)u;
    int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (f >= 0) { ssize_t r = read(f, o, n); (void)r; close(f); }
}

const VdOps ops_posix = { o_open, o_state, o_send, o_recv, o_close, o_mic_start, o_mic_read, o_mic_stop, o_now, o_entropy };
