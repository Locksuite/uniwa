#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "host_dictado.h"

HostDictado g_hd;

static void falta(const char *f, ...) {
    va_list a; va_start(a, f);
    vsnprintf(g_hd.ultima, sizeof(g_hd.ultima), f, a);
    va_end(a);
    g_hd.faltas++;
    if (g_hd.faltas < 6) fprintf(stderr, "  [FALTA] %s\n", g_hd.ultima);
}

/* ---------------- Datos moviles ---------------- */
typedef struct { uint32 app, apn, usr, psw, sim, x[16], prio, r58, cb, param, sto, r68; } Info;
_Static_assert(sizeof(Info) == 0x6C, "MMIPDP_ACTIVE_INFO_T");
static struct { uint8 vivo, on; uint32 cb, param, app, netid; uint32 cuando; uint32 sim; } g_pdp;
static uint32 g_netid = 6;
static uint8 g_items[2][12][0x14B * 4 / 4 + 0x100];

static void avisar(uint32 ev, uint32 res) {
    static uint32 m[6];             /* el firmware lo libera al volver: aca se pisa */
    m[0] = g_pdp.app; m[1] = (ev == 2 && !res) ? g_pdp.netid : 0; m[2] = 0; m[3] = ev; m[4] = g_pdp.param; m[5] = res;
    ((void (*)(uint32 *))g_pdp.cb)(m);
    memset(m, 0xEE, sizeof(m));
}

uint32 host_PDP_Active(const void *p) {
    const Info *i = p;
    g_hd.activaciones++;
    if (!p || !i->cb || !i->apn || i->sim > 1) { falta("PDP_Active con datos invalidos"); return 0; }
    if (g_pdp.vivo && g_pdp.app == i->app) falta("PDP_Active con el pedido anterior sin soltar");
    if (i->sto != 2 || i->app != 0x30) falta("PDP_Active: campos raros");
    snprintf(g_hd.apn, sizeof(g_hd.apn), "%s", (const char *)i->apn);
    g_pdp.vivo = 1; g_pdp.on = 0; g_pdp.cb = i->cb; g_pdp.param = i->param; g_pdp.app = i->app; g_pdp.sim = i->sim;
    g_pdp.netid = ++g_netid;
    g_pdp.cuando = host_ms() + g_hd.pdp_ms;
    if (g_hd.pdp_en_el_acto) {
        uint32 r = g_hd.pdp_res[i->sim];
        g_pdp.cuando = 0;
        if (!r) { g_pdp.on = 1; g_hd.pdp_on = 1; } else g_pdp.vivo = 0;
        avisar(2, r);
    }
    return 1;
}
uint32 host_PDP_Deactive(uint32 app) {
    g_hd.bajas++;
    if (!g_pdp.vivo || g_pdp.app != app) return 0;
    avisar(4, 0);
    g_pdp.vivo = 0; g_pdp.on = 0; g_hd.pdp_on = 0;
    return 1;
}
void host_dictado_cortar_datos(void) { if (g_pdp.on) { g_pdp.on = 0; g_hd.pdp_on = 0; avisar(5, 3); } }
uint32 host_PDP_LinkIndex(uint32 sim) { return sim ? 0 : 3; }
static void item(uint32 s, uint32 k, const char *apn, const char *u, const char *c) {
    uint8 *b = g_items[s][k];
    memset(b, 0xA5, sizeof(g_items[s][k])); /* lo que no se conoce, con basura */
    b[0xF6] = (uint8)strlen(apn); memcpy(b + 0xD7, apn, strlen(apn));
    b[0xB6] = (uint8)strlen(u); memcpy(b + 0x97, u, strlen(u));
    b[0xD6] = (uint8)strlen(c); memcpy(b + 0xB7, c, strlen(c));
}
const uint8 *host_PDP_LinkItem(uint32 sim, uint32 k) {
    if (sim > 1) return NULL;
    if (k >= 5) k = 0;               /* el firmware vuelve al primero si el indice se pasa */
    static const char *t[5] = { "ims", "blocked", "mms.prueba", "internet.prueba", "otro.prueba" };
    item(sim, k, (k == 3 && g_hd.apn_vacio) ? "" : t[k], k == 3 ? "usu" : "", k == 3 ? "cla" : "");
    return g_items[sim][k];
}

/* ---------------- DNS y sockets ---------------- */
static struct { int fd; uint8 usado, sin_bloqueo, pidio, conectado; int err; uint32 netid; } g_so[8];
#define SO_BASE 0x91000000u          /* en el telefono el socket es una direccion: "negativa" como entero */
static int so_idx(uint32 so, const char *q) {
    uint32 k = (so - SO_BASE) / 64u;
    if (so < SO_BASE || k >= 8 || !g_so[k].usado) { falta("%s sobre un socket que no existe (%#x)", q, so); return -1; }
    return (int)k;
}
uint32 host_dns_netif(uint32 netid) { return 0x00515100u + netid; }
const uint8 *host_dns_consulta(const char *n, uint32 af, uint32 netif, int32 *err, void *cero) {
    static uint32 he[7]; static uint32 lista[2]; static uint8 ip[4] = { 127, 0, 0, 1 };
    g_hd.dns_consultas++;
    if (!g_pdp.on || netif != host_dns_netif(g_pdp.netid)) falta("DNS sin datos moviles");
    if (af != 2 || !err || cero) falta("DNS con argumentos raros");
    *err = 3;                       /* pendiente */
    if (g_hd.sin_red) return NULL;
    if (g_hd.dns_falta) { g_hd.dns_falta--; return NULL; }
    if (strcmp(n, "dictado.prueba")) return NULL;
    *err = 0;
    lista[0] = (uint32)ip; lista[1] = 0;
    memset(he, 0, sizeof(he)); he[3] = 4; he[6] = (uint32)lista;
    return (const uint8 *)he;
}
uint32 host_sock_socket(uint32 f, uint32 t, uint32 p, uint32 netid) {
    (void)p;
    if (f != 2 || t != 1) falta("socket(%u,%u)", f, t);
    if (!g_pdp.on || netid != g_pdp.netid) return 0xFFFFFFFFu;
    for (int i = 0; i < 8; i++) if (!g_so[i].usado) {
        memset(&g_so[i], 0, sizeof(g_so[i]));
        g_so[i].fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0); g_so[i].usado = 1; g_so[i].netid = netid;
        int uno = 1; setsockopt(g_so[i].fd, IPPROTO_TCP, TCP_NODELAY, &uno, sizeof(uno));
        g_hd.sockets_abiertos++;
        return SO_BASE + 64u * (uint32)i;
    }
    falta("se acabaron los sockets: no se cierran");
    return 0xFFFFFFFFu;
}
int32 host_sock_setsockopt(uint32 so, uint32 name, void *val) {
    int k = so_idx(so, "setsockopt"); if (k < 0) return -1;
    if (name != 0x1014u || val) { falta("setsockopt(%#x)", name); return -1; }
    if (g_hd.socket_bloqueante) return -1;
    g_so[k].sin_bloqueo = 1;
    return 0;
}
static int red_viva(int k) { return g_pdp.on && g_so[k].netid == g_pdp.netid; }
int32 host_sock_connect(uint32 so, const void *a, uint32 n) {
    int k = so_idx(so, "connect"); if (k < 0) return -1;
    if (!g_so[k].sin_bloqueo) falta("connect() en un socket bloqueante: congela la pantalla");
    struct sockaddr_in s;
    if (n != 16) { falta("connect con largo %u", n); return -1; }
    memcpy(&s, a, 16);
    if (s.sin_family != AF_INET) falta("connect: familia %u", s.sin_family);
    if (!red_viva(k)) { g_so[k].err = 51; return -1; }
    if (g_hd.sin_red) { g_so[k].err = 36; return -1; }
    if (!g_so[k].pidio) {
        g_so[k].pidio = 1; g_hd.conexiones++;
        if (connect(g_so[k].fd, (struct sockaddr *)&s, sizeof(s)) < 0 && errno != EINPROGRESS) { g_so[k].err = 61; return -1; }
        g_so[k].err = 36; return -1;
    }
    struct pollfd f = { g_so[k].fd, POLLOUT, 0 };
    if (poll(&f, 1, 0) <= 0) { g_so[k].err = 36; return -1; }
    int e = 0; socklen_t l = sizeof(e);
    getsockopt(g_so[k].fd, SOL_SOCKET, SO_ERROR, &e, &l);
    if (e) { g_so[k].err = (e == ECONNREFUSED) ? 61 : 60; return -1; }
    g_so[k].conectado = 1;
    return 0;
}
static int32 pasar(int k, int32 r) {
    if (r >= 0) return r;
    g_so[k].err = (errno == EAGAIN || errno == EWOULDBLOCK) ? 35 : 54;
    return -1;
}
int32 host_sock_send(uint32 so, const void *b, uint32 n, uint32 fl) {
    int k = so_idx(so, "send"); if (k < 0) return -1;
    if (!g_so[k].conectado || fl || !n) falta("send() mal usado");
    if (!red_viva(k)) { g_so[k].err = 54; return -1; }
    if (g_hd.sin_red) { g_so[k].err = 35; return -1; }
    if (g_hd.envio_max && n > g_hd.envio_max) n = g_hd.envio_max;
    return pasar(k, (int32)send(g_so[k].fd, b, n, MSG_NOSIGNAL));
}
int32 host_sock_recv(uint32 so, void *b, uint32 n, uint32 fl) {
    int k = so_idx(so, "recv"); if (k < 0) return -1;
    if (!g_so[k].conectado || fl || !n) falta("recv() mal usado");
    if (!red_viva(k)) { g_so[k].err = 54; return -1; }
    if (g_hd.sin_red) { g_so[k].err = 35; return -1; }
    return pasar(k, (int32)recv(g_so[k].fd, b, n, 0));
}
int32 host_sock_errno(uint32 so) { uint32 k = (so - SO_BASE) / 64u; return (so >= SO_BASE && k < 8 && g_so[k].usado) ? g_so[k].err : 38; }
int32 host_sock_close(uint32 so) {
    int k = so_idx(so, "close"); if (k < 0) return -1;
    close(g_so[k].fd); g_so[k].usado = 0; g_hd.sockets_abiertos--;
    return 0;
}

/* ---------------- Microfono ---------------- */
#define H_REC 0x4051A1u
static struct { uint8 abierto, suena, en_irq; uint32 cb, t0, dado; uint32 obj[0x240 / 4], dev[0x110 / 4]; } g_mic;

static void mic_leer(int16 *l, int16 *r, uint32 n, uint32 *bytes) {
    if (!g_mic.en_irq) falta("ReadData fuera de la interrupcion: pierde audio");
    if (r) falta("ReadData: canal derecho");
    for (uint32 i = 0; i < n; i++) { uint32 p = g_mic.dado + i; l[i] = (p < g_hd.pcm_n) ? g_hd.pcm[p] : (int16)(p % 7u); }
    *bytes = n * 2u;
}
static uint32 mic_reg(uint32 cb) { if (g_mic.cb) return 0; g_mic.cb = cb; return cb; }
static uint32 mic_unreg(uint32 cb) { if (g_mic.cb != cb) falta("se quita un aviso de microfono que no estaba"); g_mic.cb = 0; return 0; }

uint32 host_AUDIO_CreateRec(uint32 c, uint32 a1, uint32 d, uint32 a3, void *buf, uint32 len, uint32 a6, uint32 a7, uint32 a8) {
    if (c != 0x2D12A1u || d != 0x3604A1u || a1 || a3 || !buf || len != 0x140 || a6 || a7 || a8) falta("AUDIO_Create con argumentos raros");
    if (g_mic.abierto) falta("dos grabadores a la vez");
    if (g_hd.mic_ocupado) return 0;
    memset(&g_mic, 0, sizeof(g_mic));
    g_mic.abierto = 1; g_hd.grabadores_abiertos++;
    g_mic.obj[2] = d; g_mic.obj[0x238 / 4] = 8000;
    g_mic.dev[0xF8 / 4] = (uint32)mic_reg; g_mic.dev[0xFC / 4] = (uint32)mic_unreg; g_mic.dev[0x100 / 4] = (uint32)mic_leer;
    return H_REC;
}
uint32 *host_AUDIO_GetObject(uint32 h) { return (h == H_REC && g_mic.abierto) ? g_mic.obj : NULL; }
uint32 *host_AUDIO_GetDevice(uint32 d) { return (d == 0x3604A1u) ? g_mic.dev : NULL; }
uint32 host_AUDIO_Play(uint32 h, uint32 z) {
    if (h != H_REC || !g_mic.abierto || z) { falta("AUDIO_Play sin grabador"); return 1; }
    if (!g_mic.cb) falta("AUDIO_Play sin nadie que escuche");
    if (g_hd.mic_sin_play) return 9;
    if (g_mic.obj[0x238 / 4] != 16000) falta("grabando a %u Hz", g_mic.obj[0x238 / 4]);
    g_mic.suena = 1; g_mic.t0 = host_ms();
    return 0;
}
uint32 host_AUDIO_Stop(uint32 h) { if (h != H_REC || !g_mic.abierto) falta("AUDIO_Stop sin grabador"); g_mic.suena = 0; return 0; }
uint32 host_AUDIO_Close(uint32 h) {
    if (h != H_REC || !g_mic.abierto) { falta("AUDIO_Close sin grabador"); return 1; }
    if (g_mic.cb) falta("se cierra el grabador con el aviso puesto: la interrupcion llamaria a memoria liberada");
    g_mic.abierto = 0; g_hd.grabadores_abiertos--;
    return 0;
}

uint32 host_GetTickMs(void) { return 0xFFFFE000u + host_ms(); } /* da la vuelta a los 8 s: tiene que dar igual */
void host_AllowTurnOffBackLight(uint32 y) { g_hd.luz_fija = y ? 0 : 1; }

/* Cada 10 ms: lo que en el telefono hacen la interrupcion de audio y la maquina de datos */
void host_dictado_10ms(void) {
    if (g_mic.suena && !g_hd.mic_mudo) {
        g_mic.en_irq = 1;
        ((uint32 (*)(uint32))g_mic.cb)(160u);
        g_mic.en_irq = 0;
        g_mic.dado += 160u; g_hd.bloques++;
    }
    if (g_pdp.vivo && !g_pdp.on && !g_hd.pdp_mudo && g_pdp.cuando && host_ms() >= g_pdp.cuando) {
        uint32 r = g_hd.pdp_res[g_pdp.sim];
        g_pdp.cuando = 0;
        if (!r) { g_pdp.on = 1; g_hd.pdp_on = 1; avisar(2, 0); }
        else { avisar(2, r); g_pdp.vivo = 0; }
    }
}

void host_dictado_reset(void) {
    memset(&g_hd, 0, sizeof(g_hd));
    g_hd.pdp_ms = 800;
    *(volatile uint32 *)0x81703cb4u = 0x2D12A1u;
    *(volatile uint32 *)0x81703cf8u = 0x3604A1u;
}
