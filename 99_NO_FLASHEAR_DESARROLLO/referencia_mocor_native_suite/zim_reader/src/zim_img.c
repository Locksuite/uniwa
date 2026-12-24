/* Compact Baseline JPEG -> RGB565 decoder for Mocor RTOS (no .data/.bss, byte reads). */
#include "zim_img.h"
#include "pal.h"
#include <stdlib.h>
#include <string.h>

static const kx_u8 s_zigzag[64] = {
    0,  1,  8, 16,  9,  2,  3, 10,
   17, 24, 32, 25, 18, 11,  4,  5,
   12, 19, 26, 33, 40, 48, 41, 34,
   27, 20, 13,  6,  7, 14, 21, 28,
   35, 42, 49, 56, 57, 50, 43, 36,
   29, 22, 15, 23, 30, 37, 44, 51,
   58, 59, 52, 45, 38, 31, 39, 46,
   53, 60, 61, 54, 47, 55, 62, 63
};

typedef struct {
    kx_u8  bits[16];
    kx_u8  vals[256];
    kx_u16 maxcode[17];
    kx_i32 valoffset[17];
    kx_u8  fast_len[256];
    kx_u8  fast_val[256];
} j_huff_t;

typedef struct {
    kx_u8 id, h, v, tq, td, ta;
    kx_i32 dc_pred;
} j_comp_t;

typedef struct {
    const kx_u8 *src;
    size_t len, pos;
    kx_u32 bit_buf;
    int bit_cnt;
    int w, h, ncomp;
    int max_h, max_v;
    int restart_interval;
    j_comp_t comp[3];
    kx_i16 qt[4][64];
    j_huff_t huff_dc[2];
    j_huff_t huff_ac[2];
    kx_u8 qt_valid[4];
    kx_u8 huff_dc_valid[2];
    kx_u8 huff_ac_valid[2];
    kx_i32 block[64];
    kx_u8 mcu_buf[3 * 256];
} j_dec_t;

static kx_u16 rd16_be(const kx_u8 *p) { return (kx_u16)(((kx_u16)p[0] << 8) | p[1]); }

static kx_u8 clamp8(int v) {
    return (kx_u8)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static kx_u16 rgb565(int r, int g, int b) {
    return (kx_u16)(((clamp8(r) >> 3) << 11) | ((clamp8(g) >> 2) << 5) | (clamp8(b) >> 3));
}

static void huff_build(j_huff_t *h) {
    int i, j, k = 0, code = 0;
    for (i = 0; i < 256; i++) h->fast_len[i] = 0;
    for (i = 1; i <= 16; i++) {
        h->valoffset[i] = k - code;
        for (j = 0; j < h->bits[i - 1]; j++) {
            kx_u8 sym = h->vals[k++];
            if (i <= 8) {
                int shift = 8 - i;
                int base = code << shift;
                int cnt = 1 << shift;
                int m;
                for (m = 0; m < cnt; m++) {
                    h->fast_len[base + m] = (kx_u8)i;
                    h->fast_val[base + m] = sym;
                }
            }
            code++;
        }
        code <<= 1;
    }
    code = 0;
    for (i = 1; i <= 16; i++) {
        if (h->bits[i - 1] == 0) {
            h->maxcode[i] = 0xFFFF;
        } else {
            code += h->bits[i - 1];
            h->maxcode[i] = (kx_u16)(code - 1);
        }
        code <<= 1;
    }
}

static int next_byte(j_dec_t *d) {
    if (d->pos >= d->len) return 0;
    kx_u8 b = d->src[d->pos++];
    if (b == 0xFF) {
        while (d->pos < d->len && d->src[d->pos] == 0xFF) d->pos++;
        if (d->pos < d->len && d->src[d->pos] == 0x00) {
            d->pos++;
        } else if (d->pos < d->len) {
            d->pos--;
            return 0;
        }
    }
    return b;
}

static void fill_bits(j_dec_t *d, int n) {
    while (d->bit_cnt < n) {
        d->bit_buf = (d->bit_buf << 8) | (kx_u32)next_byte(d);
        d->bit_cnt += 8;
    }
}

static int get_bits(j_dec_t *d, int n) {
    int v;
    if (n == 0) return 0;
    fill_bits(d, n);
    d->bit_cnt -= n;
    v = (int)((d->bit_buf >> d->bit_cnt) & ((1u << n) - 1u));
    return v;
}

static int extend_sign(int v, int n) {
    if (n > 0 && v < (1 << (n - 1))) v -= (1 << n) - 1;
    return v;
}

static int huff_decode(j_dec_t *d, const j_huff_t *h) {
    int code = 0, len;
    fill_bits(d, 8);
    int peek = (int)((d->bit_buf >> (d->bit_cnt - 8)) & 0xFF);
    if (h->fast_len[peek] > 0) {
        d->bit_cnt -= h->fast_len[peek];
        return h->fast_val[peek];
    }
    for (len = 1; len <= 16; len++) {
        code = (code << 1) | get_bits(d, 1);
        if (h->maxcode[len] != 0xFFFF && code <= (int)h->maxcode[len]) {
            int idx = code + h->valoffset[len];
            return (idx >= 0 && idx < 256) ? h->vals[idx] : 0;
        }
    }
    return 0;
}

static void idct_block(kx_i32 *b, kx_u8 *out, int stride) {
    static const kx_i16 cos8[8][8] = {
        {1024, 1420, 1338, 1204, 1024,  805,  554,  283},
        {1024, 1204,  554, -283,-1024,-1420,-1338, -805},
        {1024,  805, -554,-1420,-1024,  283, 1338, 1204},
        {1024,  283,-1338, -805, 1024, 1204, -554,-1420},
        {1024, -283,-1338,  805, 1024,-1204, -554, 1420},
        {1024, -805, -554, 1420,-1024, -283, 1338,-1204},
        {1024,-1204,  554,  283,-1024, 1420,-1338,  805},
        {1024,-1420, 1338,-1204, 1024, -805,  554, -283}
    };
    int i;
    for (i = 0; i < 8; i++) {
        kx_i32 *p = b + i * 8;
        kx_i32 r[8];
        int x, u;
        for (x = 0; x < 8; x++) {
            kx_i32 sum = 0;
            for (u = 0; u < 8; u++) sum += p[u] * cos8[x][u];
            r[x] = (sum + 512) >> 10;
        }
        for (x = 0; x < 8; x++) p[x] = r[x];
    }
    for (i = 0; i < 8; i++) {
        int y, v;
        for (y = 0; y < 8; y++) {
            kx_i32 sum = 0;
            for (v = 0; v < 8; v++) sum += b[v * 8 + i] * cos8[y][v];
            out[y * stride + i] = clamp8(((sum + 16384) >> 15) + 128);
        }
    }
}

static kx_bool decode_block(j_dec_t *d, int ci, kx_u8 *out, int stride) {
    j_comp_t *c = &d->comp[ci];
    const kx_i16 *qt = d->qt[c->tq];
    int k, s, r;
    memset(d->block, 0, sizeof(d->block));

    s = huff_decode(d, &d->huff_dc[c->td]);
    if (s > 15) return KX_FALSE;
    c->dc_pred += extend_sign(get_bits(d, s), s);
    d->block[0] = c->dc_pred * qt[0];

    k = 1;
    while (k < 64) {
        int rs = huff_decode(d, &d->huff_ac[c->ta]);
        if (rs == 0) break;
        r = (rs >> 4) & 0x0F;
        s = rs & 0x0F;
        if (s == 0) {
            if (r == 15) k += 16;
            else break;
        } else {
            k += r;
            if (k >= 64) break;
            d->block[s_zigzag[k]] = extend_sign(get_bits(d, s), s) * qt[k];
            k++;
        }
    }
    idct_block(d->block, out, stride);
    return KX_TRUE;
}

kx_bool zim_img_decode_jpeg(const kx_u8 *data, size_t len,
                            int max_w, int max_h,
                            kx_u16 **out_pixels, int *out_w, int *out_h)
{
    j_dec_t *d;
    int scale = 1, ow, oh;
    kx_u16 *pix;
    int mcu_w, mcu_h, mcus_x, mcus_y, mx, my, mcu_cnt = 0;
    kx_bool sos_found = KX_FALSE;

    if (!data || len < 4 || data[0] != 0xFF || data[1] != 0xD8) return KX_FALSE;
    d = (j_dec_t *)calloc(1, sizeof(*d));
    if (!d) return KX_FALSE;
    d->src = data;
    d->len = len;
    d->pos = 2;

    while (d->pos + 2 <= d->len && !sos_found) {
        kx_u8 m;
        int seg_len;
        if (d->src[d->pos++] != 0xFF) continue;
        while (d->pos < d->len && d->src[d->pos] == 0xFF) d->pos++;
        if (d->pos >= d->len) break;
        m = d->src[d->pos++];
        if (m == 0x00 || m == 0xD9 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (d->pos + 2 > d->len) break;
        seg_len = rd16_be(d->src + d->pos) - 2;
        d->pos += 2;
        if (seg_len < 0 || d->pos + (size_t)seg_len > d->len) break;

        if (m == 0xDB) {
            size_t end = d->pos + (size_t)seg_len;
            while (d->pos < end) {
                kx_u8 pq_tq = d->src[d->pos++];
                int prec = pq_tq >> 4, tq = pq_tq & 15, i;
                if (tq >= 4) break;
                for (i = 0; i < 64; i++) {
                    if (prec) {
                        if (d->pos + 2 > end) break;
                        d->qt[tq][i] = (kx_i16)rd16_be(d->src + d->pos);
                        d->pos += 2;
                    } else {
                        if (d->pos + 1 > end) break;
                        d->qt[tq][i] = d->src[d->pos++];
                    }
                }
                d->qt_valid[tq] = 1;
            }
        } else if (m == 0xC0) {
            int i;
            if (seg_len < 6 || d->src[d->pos] != 8) { free(d); return KX_FALSE; }
            d->h = rd16_be(d->src + d->pos + 1);
            d->w = rd16_be(d->src + d->pos + 3);
            d->ncomp = d->src[d->pos + 5];
            if (d->w <= 0 || d->h <= 0 || (d->ncomp != 1 && d->ncomp != 3)) {
                free(d); return KX_FALSE;
            }
            d->max_h = 1; d->max_v = 1;
            for (i = 0; i < d->ncomp; i++) {
                const kx_u8 *cp = d->src + d->pos + 6 + i * 3;
                d->comp[i].id = cp[0];
                d->comp[i].h = cp[1] >> 4;
                d->comp[i].v = cp[1] & 15;
                d->comp[i].tq = cp[2];
                if (d->comp[i].h > 2 || d->comp[i].v > 2 || d->comp[i].tq >= 4) {
                    free(d); return KX_FALSE;
                }
                if (d->comp[i].h > d->max_h) d->max_h = d->comp[i].h;
                if (d->comp[i].v > d->max_v) d->max_v = d->comp[i].v;
            }
            d->pos += (size_t)seg_len;
        } else if (m == 0xC2) {
            free(d); return KX_FALSE;
        } else if (m == 0xC4) {
            size_t end = d->pos + (size_t)seg_len;
            while (d->pos < end) {
                kx_u8 tc_th = d->src[d->pos++];
                int tc = tc_th >> 4, th = tc_th & 15, i, tot = 0;
                j_huff_t *ht;
                if (th >= 2 || tc >= 2 || d->pos + 16 > end) break;
                ht = tc ? &d->huff_ac[th] : &d->huff_dc[th];
                for (i = 0; i < 16; i++) {
                    ht->bits[i] = d->src[d->pos++];
                    tot += ht->bits[i];
                }
                if (tot > 256 || d->pos + (size_t)tot > end) break;
                memcpy(ht->vals, d->src + d->pos, (size_t)tot);
                d->pos += (size_t)tot;
                huff_build(ht);
                if (tc) d->huff_ac_valid[th] = 1;
                else    d->huff_dc_valid[th] = 1;
            }
        } else if (m == 0xDD) {
            if (seg_len >= 2) d->restart_interval = rd16_be(d->src + d->pos);
            d->pos += (size_t)seg_len;
        } else if (m == 0xDA) {
            int ns = d->src[d->pos], i, j;
            for (i = 0; i < ns; i++) {
                kx_u8 cid = d->src[d->pos + 1 + i * 2];
                kx_u8 td_ta = d->src[d->pos + 2 + i * 2];
                for (j = 0; j < d->ncomp; j++) {
                    if (d->comp[j].id == cid) {
                        d->comp[j].td = td_ta >> 4;
                        d->comp[j].ta = td_ta & 15;
                    }
                }
            }
            d->pos += (size_t)seg_len;
            sos_found = KX_TRUE;
        } else {
            d->pos += (size_t)seg_len;
        }
    }

    if (!sos_found || d->w <= 0 || d->h <= 0) { free(d); return KX_FALSE; }

    while ((d->w / scale > max_w || d->h / scale > max_h) && scale < 8) scale *= 2;
    ow = d->w / scale; if (ow < 1) ow = 1;
    oh = d->h / scale; if (oh < 1) oh = 1;
    if (ow > max_w) ow = max_w;
    if (oh > max_h) oh = max_h;

    pix = (kx_u16 *)calloc((size_t)(ow * oh), sizeof(kx_u16));
    if (!pix) { free(d); return KX_FALSE; }

    mcu_w = d->max_h * 8;
    mcu_h = d->max_v * 8;
    mcus_x = (d->w + mcu_w - 1) / mcu_w;
    mcus_y = (d->h + mcu_h - 1) / mcu_h;

    for (my = 0; my < mcus_y; my++) {
        for (mx = 0; mx < mcus_x; mx++) {
            int ci, by, bx, py, px;
            if (d->restart_interval > 0 && mcu_cnt > 0 && (mcu_cnt % d->restart_interval) == 0) {
                d->bit_cnt = 0;
                d->bit_buf = 0;
                while (d->pos + 1 < d->len && !(d->src[d->pos] == 0xFF &&
                       d->src[d->pos + 1] >= 0xD0 && d->src[d->pos + 1] <= 0xD7)) {
                    d->pos++;
                }
                if (d->pos + 2 <= d->len) d->pos += 2;
                for (ci = 0; ci < d->ncomp; ci++) d->comp[ci].dc_pred = 0;
            }
            mcu_cnt++;

            for (ci = 0; ci < d->ncomp; ci++) {
                int cw = d->comp[ci].h * 8;
                kx_u8 *cbuf = d->mcu_buf + ci * 256;
                for (by = 0; by < d->comp[ci].v; by++) {
                    for (bx = 0; bx < d->comp[ci].h; bx++) {
                        decode_block(d, ci, cbuf + (by * 8) * cw + bx * 8, cw);
                    }
                }
            }

            for (py = 0; py < mcu_h; py += scale) {
                int iy = my * mcu_h + py;
                int oy = iy / scale;
                if (iy >= d->h || oy >= oh) continue;
                for (px = 0; px < mcu_w; px += scale) {
                    int ix = mx * mcu_w + px;
                    int ox = ix / scale;
                    if (ix >= d->w || ox >= ow) continue;
                    if (d->ncomp == 1) {
                        int y = d->mcu_buf[py * (d->comp[0].h * 8) + px];
                        pix[oy * ow + ox] = rgb565(y, y, y);
                    } else {
                        int c0w = d->comp[0].h * 8;
                        int y  = d->mcu_buf[0 * 256 + (py * d->comp[0].v / d->max_v) * c0w + (px * d->comp[0].h / d->max_h)];
                        int c1w = d->comp[1].h * 8;
                        int cb = d->mcu_buf[1 * 256 + (py * d->comp[1].v / d->max_v) * c1w + (px * d->comp[1].h / d->max_h)] - 128;
                        int c2w = d->comp[2].h * 8;
                        int cr = d->mcu_buf[2 * 256 + (py * d->comp[2].v / d->max_v) * c2w + (px * d->comp[2].h / d->max_h)] - 128;
                        int r = y + ((359 * cr) >> 8);
                        int g = y - ((88 * cb + 183 * cr) >> 8);
                        int b = y + ((454 * cb) >> 8);
                        pix[oy * ow + ox] = rgb565(r, g, b);
                    }
                }
            }
        }
    }

    free(d);
    *out_pixels = pix;
    *out_w = ow;
    *out_h = oh;
    return KX_TRUE;
}
