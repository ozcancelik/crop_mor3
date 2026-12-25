/* DC-only baseline JPEG decoder for Crop Mor3 MJPEG MOV frames.
 * Gives one sample per 8x8 block: Y 1/8, Cb/Cr per MCU. Plain C, no allocation.
 * Supports baseline, 8-bit, 3 components, Y H=2 V=1 (4:2:2) or H=1 V=1, optional DRI. */
#ifndef MJDC_H
#define MJDC_H
#include <stdint.h>
#include <string.h>

#define MJDC_FAST 10   /* symbol lookup (cold, slow path only) */
#define MJDC_DCB  8    /* hot DC lookup bits */
#define MJDC_ACB  9    /* hot AC skip lookup bits */

struct mjdc_huff {
    uint16_t fast[1 << MJDC_FAST];  /* (len << 8) | symbol, 0 = slow path */
    int32_t  maxcode[18];
    int32_t  valptr[17];
    int32_t  mincode[17];
    uint8_t  vals[256];
    uint8_t  bits[16];              /* DHT code counts of the tables above (rebuild only if they change) */
};

/* Hot tables, together 3 KB so that they stay in the 8 KB D-cache with the bitstream streaming through.
 * dc: (len << 8) | size category, codes up to MJDC_DCB bits.
 * ac: (coefficient advance << 8) | total bits (code + extra) of all the consecutive symbols that fit
 *     completely in MJDC_ACB bits; advance = run + 1 per symbol, 16 = ZRL, 64 = EOB (always the last one,
 *     so advance >= 64 means "ends with EOB"); 0 = slow path. */
struct mjdc_hot {
    uint16_t dc[2][1 << MJDC_DCB];
    uint16_t ac[2][1 << MJDC_ACB];
};

struct mjdc {
    struct mjdc_hot hot;
    struct mjdc_huff dc[2], ac[2];
    int w, h, hy;             /* hy = Y horizontal factor (1 or 2) */
    int td[3], ta[3];
    int restart;
    const uint8_t *scan, *end;
    int mcux, mcuy;
    uint8_t q0[3];            /* DC quant per component */
    int qsel[3];
    uint8_t q[4][64];
};

/* single-symbol AC skip table -> several symbols per lookup */
static void mjdc_chain(uint16_t *hot)
{
    uint16_t one[1 << MJDC_ACB];
    int w;
    memcpy(one, hot, sizeof(one));
    for (w = 0; w < (1 << MJDC_ACB); w++) {
        int used = 0, adv = 0;
        while (used < MJDC_ACB && adv < 64) {
            int e = one[(w << used) & ((1 << MJDC_ACB) - 1)];
            int b = e & 0xFF, a = e >> 8;
            if (!e || used + b > MJDC_ACB) break;
            if (a < 64 && adv + a > 63) break;
            used += b; adv += a;
        }
        hot[w] = (uint16_t)((adv << 8) | used);
    }
}

static void mjdc_build(struct mjdc_huff *t, uint16_t *hot, const uint8_t *bits, const uint8_t *vals, int ac)
{
    int i, j, k = 0, code = 0, n = 0;
    int hb = ac ? MJDC_ACB : MJDC_DCB;
    for (i = 1; i <= 16; i++) n += bits[i - 1];
    /* every frame of a clip carries the same DHT */
    if (n > 0 && n <= 256 && !memcmp(t->bits, bits, 16) && !memcmp(t->vals, vals, n)) return;
    memcpy(t->bits, bits, 16);
    for (i = 0; i < n && i < 256; i++) t->vals[i] = vals[i];
    for (i = 0; i < (1 << MJDC_FAST); i++) t->fast[i] = 0;
    for (i = 0; i < (1 << hb); i++) hot[i] = 0;
    for (i = 1; i <= 16; i++) {
        t->valptr[i] = k;
        t->mincode[i] = code;
        for (j = 0; j < bits[i - 1]; j++, k++, code++) {
            if (i <= MJDC_FAST) {
                int sh = MJDC_FAST - i, f, c = code << sh;
                for (f = 0; f < (1 << sh); f++) {
                    uint8_t s = t->vals[k];
                    t->fast[c + f] = (uint16_t)((i << 8) | s);
                }
            }
            if (i <= hb) {
                int sh = hb - i, f, c = code << sh;
                uint8_t s = t->vals[k];
                for (f = 0; f < (1 << sh); f++) {
                    if (!ac) hot[c + f] = (uint16_t)((i << 8) | s);
                    else {
                        int sz = s & 15, run = s >> 4;
                        if (s == 0) hot[c + f] = (uint16_t)((64 << 8) | i);
                        else if (s == 0xF0) hot[c + f] = (uint16_t)((16 << 8) | i);
                        else if (i + sz <= hb) hot[c + f] = (uint16_t)(((run + 1) << 8) | (i + sz));
                    }
                }
            }
        }
        t->maxcode[i] = bits[i - 1] ? code - 1 : -1;
        code <<= 1;
    }
    t->maxcode[17] = 0x7FFFFFFF;
    if (ac) mjdc_chain(hot);
}

static int mjdc_be16(const uint8_t *p) { return (p[0] << 8) | p[1]; }

/* Parse headers up to SOS. Returns 0 on success. */
static int mjdc_parse(struct mjdc *d, const uint8_t *p, int size)
{
    const uint8_t *e = p + size;
    int ids[3] = {0, 0, 0}, ncomp = 0, i;
    d->restart = 0;
    if (size < 4 || p[0] != 0xFF || p[1] != 0xD8) return -1;
    p += 2;
    while (p + 4 <= e) {
        int m, len;
        if (p[0] != 0xFF) return -2;
        m = p[1];
        if (m == 0xFF) { p++; continue; }
        len = mjdc_be16(p + 2);
        if (p + 2 + len > e) return -3;
        const uint8_t *s = p + 4, *se = p + 2 + len;
        if (m == 0xDB) {
            while (s < se) {
                int pq = s[0] >> 4, tq = s[0] & 3;
                if (pq) return -4;
                for (i = 0; i < 64; i++) d->q[tq][i] = s[1 + i];
                s += 65;
            }
        } else if (m == 0xC4) {
            while (s + 17 <= se) {
                int tc = s[0] >> 4, th = s[0] & 1, n = 0;
                for (i = 0; i < 16; i++) n += s[1 + i];
                if (s + 17 + n > se) return -5;
                mjdc_build(tc ? &d->ac[th] : &d->dc[th], tc ? d->hot.ac[th] : d->hot.dc[th], s + 1, s + 17, tc);
                s += 17 + n;
            }
        } else if (m == 0xC0) {
            if (s[0] != 8) return -6;
            d->h = mjdc_be16(s + 1);
            d->w = mjdc_be16(s + 3);
            ncomp = s[5];
            if (ncomp != 3) return -7;
            for (i = 0; i < 3; i++) {
                ids[i] = s[6 + 3 * i];
                int hv = s[7 + 3 * i];
                d->qsel[i] = s[8 + 3 * i] & 3;
                if (i == 0) {
                    d->hy = hv >> 4;
                    if ((hv & 15) != 1 || (d->hy != 1 && d->hy != 2)) return -8;
                } else if (hv != 0x11) return -8;
            }
        } else if (m == 0xDD) {
            d->restart = mjdc_be16(s);
        } else if (m == 0xDA) {
            if (s[0] != 3) return -9;
            for (i = 0; i < 3; i++) {
                if (s[1 + 2 * i] != ids[i]) return -10;
                d->td[i] = s[2 + 2 * i] >> 4 & 1;
                d->ta[i] = s[2 + 2 * i] & 1;
            }
            d->scan = se;
            d->end = e;
            d->mcux = (d->w + 8 * d->hy - 1) / (8 * d->hy);
            d->mcuy = (d->h + 7) / 8;
            for (i = 0; i < 3; i++) d->q0[i] = d->q[d->qsel[i]][0];
            return 0;
        } else if (m == 0xC1 || m == 0xC2 || m == 0xC3) return -11;
        p += 2 + len;
    }
    return -12;
}

/* ---- decoder: buf holds n valid bits MSB-aligned; refill 16 bits at a time while no 0xFF is near ---- */
struct mjdc_br {
    const uint8_t *p, *e;
    uint32_t buf;
    int n;
};

/* byte-wise refill: byte stuffing (FF 00) and markers (feed zeros, do not advance) */
static void __attribute__((noinline)) mjdc_refill_slow(struct mjdc_br *b)
{
    while (b->n <= 24) {
        uint32_t c = 0;
        if (b->p < b->e) {
            c = b->p[0];
            if (c == 0xFF) {
                if (b->p + 1 < b->e && b->p[1] == 0) b->p += 2;
                else c = 0;                    /* marker: stay here */
            } else b->p++;
        }
        b->buf |= c << (24 - b->n);
        b->n += 8;
    }
}

#define MJDC_REFILL()                                                   \
    do {                                                                \
        if (n < 16) {                                                   \
            uint32_t a_ = p[0], b_ = p[1];                              \
            if (a_ != 0xFF && b_ != 0xFF && p + 2 <= e) {               \
                buf |= ((a_ << 24) | (b_ << 16)) >> n; p += 2; n += 16;  \
            } else {                                                    \
                struct mjdc_br br_ = { p, e, buf, n };                  \
                mjdc_refill_slow(&br_);                                 \
                p = br_.p; buf = br_.buf; n = br_.n;                    \
            }                                                           \
        }                                                               \
    } while (0)

/* code of 1..16 bits (n >= 16): returns (code length << 8) | symbol, -1 if invalid.
 * buf is passed by value so the caller keeps it in a register */
static int __attribute__((noinline)) mjdc_slow_sym(const struct mjdc_huff *t, uint32_t buf)
{
    uint16_t f = t->fast[buf >> (32 - MJDC_FAST)];
    int l;
    if (f) return f;
    for (l = MJDC_FAST + 1; l <= 16; l++) {
        int32_t code = buf >> (32 - l);
        if (code <= t->maxcode[l]) return (l << 8) | t->vals[t->valptr[l] + code - t->mincode[l]];
    }
    return -1;
}

static inline uint8_t mjdc_clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* one block, DC + AC skip; on a bad code returns from the caller with the rows done so far */
#define MJDC_BLOCK(dch, ach, dcs, acs, predv, outv)                                    \
    do {                                                                                \
        int s_, k_;                                                                     \
        MJDC_REFILL();                                                                  \
        {                                                                               \
            uint32_t f_ = (dch)[buf >> (32 - MJDC_DCB)];                                \
            if (f_) { int l_ = f_ >> 8; buf <<= l_; n -= l_; s_ = f_ & 0xFF; }          \
            else {                                                                      \
                int r_ = mjdc_slow_sym(dcs, buf);                                       \
                if (r_ < 0) return my;                                                  \
                buf <<= r_ >> 8; n -= r_ >> 8; s_ = r_ & 0xFF;                          \
            }                                                                           \
        }                                                                               \
        if (s_) {                                                                       \
            if (s_ > 11) return my;                                                     \
            MJDC_REFILL();                                                              \
            int v_ = buf >> (32 - s_);                                                  \
            buf <<= s_; n -= s_;                                                        \
            if (v_ < (1 << (s_ - 1))) v_ -= (1 << s_) - 1;                              \
            predv += v_;                                                                \
        }                                                                               \
        k_ = 1;                                                                         \
        for (;;) {                                                                      \
            MJDC_REFILL();                                                              \
            uint32_t en_ = (ach)[buf >> (32 - MJDC_ACB)];                               \
            if (en_) {                                                                  \
                int bits_ = en_ & 0xFF, kn_ = k_ + (int)(en_ >> 8);                     \
                if (kn_ < 64) { buf <<= bits_; n -= bits_; k_ = kn_; continue; }        \
                /* block end: exactly after coefficient 63, or by EOB. Anything else means that the\
                 * entry runs into the next block: take one symbol with the slow path instead */\
                if (kn_ == 64 || (en_ >= (64 << 8) && kn_ < 128)) { buf <<= bits_; n -= bits_; break; }\
            }                                                                           \
            {                                                                           \
                int r_ = mjdc_slow_sym(acs, buf);                                       \
                if (r_ < 0) return my;                                                  \
                buf <<= r_ >> 8; n -= r_ >> 8; r_ &= 0xFF;                              \
                if (r_ == 0) break;                                                     \
                if (r_ == 0xF0) k_ += 16;                                               \
                else {                                                                  \
                    MJDC_REFILL();                                                      \
                    s_ = r_ & 15;                                                       \
                    buf <<= s_; n -= s_;                                                \
                    k_ += (r_ >> 4) + 1;                                                \
                }                                                                       \
                if (k_ >= 64) break;                                                    \
            }                                                                           \
        }                                                                               \
        outv;                                                                           \
    } while (0)

/* Decode into DC planes: y[mcuy][mcux*hy], cb/cr[mcuy][mcux] as 8-bit samples (level shifted +128).
 * Restart intervals are not supported (our files have none). Returns MCU rows decoded fully. */
static int __attribute__((optimize("O2"))) mjdc_decode(struct mjdc *d, uint8_t *y, uint8_t *cb, uint8_t *cr)
{
    const uint8_t *p = d->scan, *e = d->end;
    uint32_t buf = 0;
    int n = 0;
    int py = 0, pb = 0, pr = 0;
    int yw = d->mcux * d->hy;
    int mx, my;
    if (d->restart) return 0;
    const uint16_t *dcy = d->hot.dc[d->td[0]], *dcb = d->hot.dc[d->td[1]], *dcr = d->hot.dc[d->td[2]];
    const uint16_t *acy = d->hot.ac[d->ta[0]], *acb = d->hot.ac[d->ta[1]], *acr = d->hot.ac[d->ta[2]];
    const struct mjdc_huff *sdy = &d->dc[d->td[0]], *sdb = &d->dc[d->td[1]], *sdr = &d->dc[d->td[2]];
    const struct mjdc_huff *say = &d->ac[d->ta[0]], *sab = &d->ac[d->ta[1]], *sar = &d->ac[d->ta[2]];
    int qy = d->q0[0], qb = d->q0[1], qr = d->q0[2];
    int hy = d->hy;
    for (my = 0; my < d->mcuy; my++) {
        uint8_t *yr = y + my * yw, *cbr = cb + my * d->mcux, *crr = cr + my * d->mcux;
        if (p > e) return my;
        for (mx = 0; mx < d->mcux; mx++) {
            MJDC_BLOCK(dcy, acy, sdy, say, py, *yr++ = mjdc_clamp(((py * qy) >> 3) + 128));
            if (hy == 2)
                MJDC_BLOCK(dcy, acy, sdy, say, py, *yr++ = mjdc_clamp(((py * qy) >> 3) + 128));
            MJDC_BLOCK(dcb, acb, sdb, sab, pb, *cbr++ = mjdc_clamp(((pb * qb) >> 3) + 128));
            MJDC_BLOCK(dcr, acr, sdr, sar, pr, *crr++ = mjdc_clamp(((pr * qr) >> 3) + 128));
        }
    }
    return my;
}
#endif
