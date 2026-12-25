/* ---- Crop Mor3 MJPEG MOV playback (files written by crop_rec preview_mov.h) ----
 * Index: moov box (at the end of the file): video stsz + stco/co64, audio stsc + stco/co64.
 * Video: baseline JPEG decoded DC-only (one sample per 8x8 block, see mjdc.h) and scaled to the LCD;
 *        960x2256 6:1 -> 120x282 samples -> 720x282 on the LCD.
 * Audio: 16-bit little-endian PCM ('sowt') chunks, streamed through the ASIF path (aud_*). */

#include "mjdc.h"

typedef struct
{
    uint8_t *mem;               /* moov box (fio_malloc) */
    const uint8_t *moov;        /* cacheable view of mem */
    uint32_t moov_size;
    const uint8_t *stsz, *stco; /* video tables (start of entries) */
    int co64;
    uint32_t count, const_size, max_size;
    uint32_t w, h, sar_n, sar_d;
    uint32_t fps_nom, fps_den;
    const uint8_t *a_stsc, *a_stco;
    int a_co64;
    uint32_t a_runs, a_chunks;
    uint32_t a_rate, a_ch, a_bits;
} mov_index_t;

static uint32_t mov_be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t mov_be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

/* our files are named Mdd-hhmm.MOV; Canon's own H.264 clips are MVI_nnnn.MOV */
static int mov_name_ok(const char *name)
{
    int n = strlen(name);
    const char *s = strrchr(name, '/');
    if (s) { name = s + 1; n = strlen(name); }
    return n == 12 && (name[0] == 'M' || name[0] == 'm') && name[3] == '-' && name[8] == '.' &&
           (streq(name + 9, "MOV") || streq(name + 9, "mov"));
}

static int mov_is_mov_path(const char *path)
{
    int n = strlen(path);
    return n > 4 && (streq(path + n - 3, "MOV") || streq(path + n - 3, "mov"));
}

/* the D-cache may hold stale lines of a buffer that was just filled by DMA: drop them (by address,
 * so cache-locked patch lines elsewhere are not touched) */
static void mov_dcache_inval(const void *p, uint32_t n)
{
    uint32_t a = ((uint32_t) CACHEABLE(p)) & ~31u;
    uint32_t e = (uint32_t) CACHEABLE(p) + n;
    for (; a < e; a += 32)
    {
        asm volatile("mcr p15, 0, %0, c7, c6, 1" : : "r"(a));
    }
}

/* child box of type t inside [p, e); returns the box start or NULL */
static const uint8_t *mov_child(const uint8_t *p, const uint8_t *e, const char *t)
{
    while (p && p + 8 <= e)
    {
        uint32_t s = mov_be32(p);
        if (s < 8 || p + s > e) return NULL;
        if (!memcmp(p + 4, t, 4)) return p;
        p += s;
    }
    return NULL;
}
#define MOV_END(b) ((b) + mov_be32(b))

static void mov_free_index(mov_index_t *m)
{
    if (m->mem) fio_free(m->mem);
    memset(m, 0, sizeof(*m));
}

static void mov_snap_fps(mov_index_t *m, uint64_t fps1000)
{
    static const uint32_t ntsc[] = { 23976, 29970, 47952, 59940 };
    for (int i = 0; i < 4; i++)
    {
        if (fps1000 + 30 >= ntsc[i] && fps1000 <= ntsc[i] + 30)
        {
            m->fps_nom = ((ntsc[i] + 500) / 1000) * 1000;   /* 23976 -> 24000/1001 */
            m->fps_den = 1001;
            return;
        }
    }
    uint32_t r = (uint32_t)((fps1000 + 500) / 1000);
    if (r >= 1 && (uint64_t)r * 1000 + 30 >= fps1000 && fps1000 + 30 >= (uint64_t)r * 1000)
    {
        m->fps_nom = r; m->fps_den = 1;
        return;
    }
    m->fps_nom = (uint32_t)fps1000;
    m->fps_den = 1000;
}

/* Parse the video and audio tracks of a loaded moov. Returns 1 if a JPEG video track was found. */
static int mov_parse_moov(mov_index_t *m)
{
    const uint8_t *mv = m->moov, *me = mv + m->moov_size;
    const uint8_t *trak = mov_child(mv + 8, me, "trak");
    int have_video = 0;

    while (trak)
    {
        const uint8_t *te = MOV_END(trak);
        const uint8_t *mdia = mov_child(trak + 8, te, "mdia");
        const uint8_t *hdlr = mdia ? mov_child(mdia + 8, MOV_END(mdia), "hdlr") : NULL;
        const uint8_t *mdhd = mdia ? mov_child(mdia + 8, MOV_END(mdia), "mdhd") : NULL;
        const uint8_t *minf = mdia ? mov_child(mdia + 8, MOV_END(mdia), "minf") : NULL;
        const uint8_t *stbl = minf ? mov_child(minf + 8, MOV_END(minf), "stbl") : NULL;
        if (hdlr && mdhd && stbl && mov_be32(hdlr) >= 20 && mov_be32(mdhd) >= 32)
        {
            const uint8_t *se = MOV_END(stbl);
            const uint8_t *stsd = mov_child(stbl + 8, se, "stsd");
            const uint8_t *entry = (stsd && mov_be32(stsd) >= 16 + 36) ? stsd + 16 : NULL;
            const uint8_t *co = mov_child(stbl + 8, se, "stco");
            int is64 = 0;
            if (!co) { co = mov_child(stbl + 8, se, "co64"); is64 = 1; }
            uint32_t timescale, duration;
            if (mdhd[8] == 1) { timescale = mov_be32(mdhd + 28); duration = mov_be32(mdhd + 36); }
            else              { timescale = mov_be32(mdhd + 20); duration = mov_be32(mdhd + 24); }

            if (!memcmp(hdlr + 16, "vide", 4) && !have_video && entry && co && !memcmp(entry + 4, "jpeg", 4))
            {
                const uint8_t *stsz = mov_child(stbl + 8, se, "stsz");
                if (stsz && mov_be32(stsz) >= 20)
                {
                    m->const_size = mov_be32(stsz + 12);
                    m->count = mov_be32(stsz + 16);
                    m->stsz = stsz + 20;
                    m->stco = co + 16;
                    m->co64 = is64;
                    uint32_t ncho = mov_be32(co + 12);
                    if (ncho < m->count ||
                        (!m->const_size && m->stsz + 4 * m->count > MOV_END(stsz)) ||
                        m->stco + (is64 ? 8 : 4) * m->count > MOV_END(co) || !m->count)
                    {
                        return 0;
                    }
                    m->w = mov_be16(entry + 32);
                    m->h = mov_be16(entry + 34);
                    m->sar_n = m->sar_d = 1;
                    const uint8_t *ee = entry + mov_be32(entry);
                    const uint8_t *pasp = (ee > entry + 86 && ee <= MOV_END(stsd)) ? mov_child(entry + 86, ee, "pasp") : NULL;
                    if (pasp && mov_be32(pasp) >= 16 && mov_be32(pasp + 8) && mov_be32(pasp + 12))
                    {
                        m->sar_n = mov_be32(pasp + 8);
                        m->sar_d = mov_be32(pasp + 12);
                    }
                    m->max_size = m->const_size;
                    for (uint32_t i = 0; !m->const_size && i < m->count; i++)
                    {
                        uint32_t s = mov_be32(m->stsz + 4 * i);
                        if (s > m->max_size) m->max_size = s;
                    }
                    uint64_t fps1000 = (timescale && duration) ? (uint64_t)m->count * 1000 * timescale / duration : 24000;
                    mov_snap_fps(m, fps1000);
                    have_video = 1;
                }
            }
            else if (!memcmp(hdlr + 16, "soun", 4) && entry && co && !memcmp(entry + 4, "sowt", 4))
            {
                const uint8_t *stsc = mov_child(stbl + 8, se, "stsc");
                if (stsc && mov_be32(stsc) >= 16)
                {
                    m->a_runs = mov_be32(stsc + 12);
                    m->a_stsc = stsc + 16;
                    m->a_chunks = mov_be32(co + 12);
                    m->a_stco = co + 16;
                    m->a_co64 = is64;
                    m->a_ch = mov_be16(entry + 24);
                    m->a_bits = mov_be16(entry + 26);
                    m->a_rate = mov_be32(entry + 32) >> 16;
                    if (m->a_stsc + 12 * m->a_runs > MOV_END(stsc) ||
                        m->a_stco + (is64 ? 8 : 4) * m->a_chunks > MOV_END(co) ||
                        !m->a_runs || m->a_bits != 16 || m->a_ch < 1 || m->a_ch > 2 || !m->a_rate)
                    {
                        m->a_chunks = 0;
                    }
                }
            }
        }
        trak = mov_child(te, me, "trak");
    }
    return have_video;
}

/* Find and load the moov box (top-level walk: header, then one mdat per write batch, moov last).
 * Returns 1 on success; on failure m is zeroed. */
static int mov_load_index(FILE *f, mov_index_t *m)
{
    memset(m, 0, sizeof(*m));
    int64_t pos = 0;
    for (int step = 0; step < 200000; step++)
    {
        uint8_t h[16];
        if (FIO_SeekSkipFile(f, pos, SEEK_SET) != pos) return 0;
        if (mlv_play_read_small(f, h, 16) < 8) return 0;
        uint64_t size = mov_be32(h);
        uint32_t hl = 8;
        if (size == 1) { size = ((uint64_t)mov_be32(h + 8) << 32) | mov_be32(h + 12); hl = 16; }
        if (size < hl) return 0;
        if (!memcmp(h + 4, "moov", 4))
        {
            if (size > 16 * 1024 * 1024 || hl != 8) return 0;
            m->moov_size = (uint32_t) size;
            m->mem = fio_malloc(m->moov_size + 64);
            if (!m->mem) return 0;
            mov_dcache_inval(m->mem, m->moov_size + 64);
            FIO_SeekSkipFile(f, pos, SEEK_SET);
            int ok = FIO_ReadFile(f, m->mem, m->moov_size) == (int32_t) m->moov_size;
            mov_dcache_inval(m->mem, m->moov_size + 64);
            m->moov = (const uint8_t *) CACHEABLE(m->mem);
            if (ok && mov_parse_moov(m)) return 1;
            mov_free_index(m);
            return 0;
        }
        pos += (int64_t) size;
    }
    return 0;
}

static inline uint32_t mov_frame_size(const mov_index_t *m, uint32_t i)
{
    return m->const_size ? m->const_size : mov_be32(m->stsz + 4 * i);
}

static inline int64_t mov_frame_off(const mov_index_t *m, uint32_t i)
{
    if (m->co64) return (int64_t)(((uint64_t)mov_be32(m->stco + 8 * i) << 32) | mov_be32(m->stco + 8 * i + 4));
    return (int64_t) mov_be32(m->stco + 4 * i);
}

/* ---- DC planes -> UYVY, fitted (display aspect from SAR) and centred, black around ---- */
#define MOV_MAX_OW 1024
static uint16_t mov_lx_i[MOV_MAX_OW];      /* luma: source index, 8-bit fraction */
static uint8_t  mov_lx_f[MOV_MAX_OW];
static uint16_t mov_cx_i[MOV_MAX_OW / 2];  /* chroma per output pixel pair */
static uint8_t  mov_cx_f[MOV_MAX_OW / 2];
static uint32_t mov_cols_key = 0;

static void mov_col_tables(int ow, int vw, int vcw)
{
    uint32_t key = ((uint32_t)ow << 20) ^ ((uint32_t)vw << 10) ^ (uint32_t)vcw;
    if (key == mov_cols_key) return;
    for (int x = 0; x < ow; x++)
    {
        int s = (int)(((2 * x + 1) * vw * 128) / ow) - 128;
        if (s < 0) s = 0;
        int i = s >> 8, fr = s & 255;
        if (i >= vw - 1) { i = vw - 1; fr = 0; }
        mov_lx_i[x] = i; mov_lx_f[x] = fr;
    }
    for (int p = 0; p < ow / 2; p++)
    {
        int s = (int)(((2 * p + 1) * vcw * 256) / ow) - 128;
        if (s < 0) s = 0;
        int i = s >> 8, fr = s & 255;
        if (i >= vcw - 1) { i = vcw - 1; fr = 0; }
        mov_cx_i[p] = i; mov_cx_f[p] = fr;
    }
    mov_cols_key = key;
}

/* rows_ok: decoded MCU rows (rows below are drawn black) */
/* exact 6x horizontal, rows 1:1 (our 960-wide 4:2:2 frames with SAR 6:1 on the 720 px LCD).
 * Same sampling as mov_blit (pixel centres): output x shows source (x - 2.5) / 6, so every source sample
 * gives 6 outputs at fractions (k + 0.5) / 6 and 3 clamped outputs pad each end. */
__attribute__((optimize("O2")))
static void mov_blit6(const uint8_t *Y, const uint8_t *Cb, const uint8_t *Cr, int cw, int rows, uint32_t *o0, int pitch)
{
    /* fixed point 8.8, steps by addition: weights (k + 0.5) / 6 = (21 + 43 k) / 256 */
    static uint8_t ly[MOV_MAX_OW];
    int nl = cw * 2;
    for (int j = 0; j < rows; j++)
    {
        const uint8_t *yr = Y + j * nl, *ur = Cb + j * cw, *vr = Cr + j * cw;
        /* luma line */
        uint8_t *l = ly;
        int a = yr[0];
        l[0] = l[1] = l[2] = a; l += 3;
        for (int i = 1; i < nl; i++)
        {
            int b = yr[i], d = b - a;
            int acc = (a << 8) + d * 21, st = d * 43;
            l[0] = acc >> 8; acc += st;
            l[1] = acc >> 8; acc += st;
            l[2] = acc >> 8; acc += st;
            l[3] = acc >> 8; acc += st;
            l[4] = acc >> 8; acc += st;
            l[5] = acc >> 8;
            l += 6;
            a = b;
        }
        l[0] = l[1] = l[2] = a;
        /* words: chroma U (bits 0..15) and V (bits 16..31) interpolated together in 8.8, then signed */
        uint32_t *o = (uint32_t *)((uint8_t *) o0 + j * pitch);
        const uint8_t *py = ly;
        #define MJ_OUT(cword) do { *o++ = (cword) | ((uint32_t) py[0] << 8) | ((uint32_t) py[1] << 24); py += 2; } while (0)
        uint32_t c = ((uint32_t) ur[0] | ((uint32_t) vr[0] << 16)) ^ 0x00800080u;
        MJ_OUT(c); MJ_OUT(c); MJ_OUT(c);
        for (int q = 1; q < cw; q++)
        {
            int u0 = ur[q - 1], v0 = vr[q - 1], du = ur[q] - u0, dv = vr[q] - v0;
            uint32_t acc = (uint32_t)((u0 << 8) + du * 21) + ((uint32_t)((v0 << 8) + dv * 21) << 16);
            uint32_t st = (uint32_t)(du * 43) + ((uint32_t)(dv * 43) << 16);
            for (int k = 0; k < 6; k++)
            {
                MJ_OUT(((acc >> 8) & 0x00FF00FFu) ^ 0x00800080u);
                acc += st;
            }
        }
        c = ((uint32_t) ur[cw - 1] | ((uint32_t) vr[cw - 1] << 16)) ^ 0x00800080u;
        MJ_OUT(c); MJ_OUT(c); MJ_OUT(c);
        #undef MJ_OUT
    }
}

/* bars: 0 = leave the area outside the picture as it is (the LCD buffer still holds black there) */
static void mov_blit(const struct mjdc *d, const uint8_t *Y, const uint8_t *Cb, const uint8_t *Cr, int rows_ok,
                     uint32_t sar_n, uint32_t sar_d, uint8_t *dst, int pitch, int W, int H, int bars)
{
    int yw = d->mcux * d->hy, cw = d->mcux;
    int vw = (d->w + 7) / 8, vh = (d->h + 7) / 8, vcw = (vw + d->hy - 1) / d->hy;
    if (W > MOV_MAX_OW) W = MOV_MAX_OW;
    uint64_t dw = (uint64_t) d->w * (sar_n ? sar_n : 1), dh = (uint64_t) d->h * (sar_d ? sar_d : 1);
    int ow = W, oh = (int)((uint64_t) W * dh / dw);
    if (oh > H) { oh = H; ow = (int)((uint64_t) H * dw / dh); }
    ow &= ~1;
    if (ow < 2 || oh < 1) return;
    int ox = ((W - ow) / 2) & ~1, oy = (H - oh) / 2;
    if (bars)
    {
        if (oy > 0) memset(dst, 0, oy * pitch);
        if (oy + oh < H) memset(dst + (oy + oh) * pitch, 0, (H - oy - oh) * pitch);
    }
    if (ow == 6 * vw && ow <= MOV_MAX_OW && oh == vh && ox == 0 && d->hy == 2 && vw == yw && vcw == cw && rows_ok >= vh)
    {
        mov_blit6(Y, Cb, Cr, cw, oh, (uint32_t *)(dst + oy * pitch), pitch);
        return;
    }
    mov_col_tables(ow, vw, vcw);
    for (int j = 0; j < oh; j++)
    {
        uint32_t *o = (uint32_t *)(dst + (oy + j) * pitch);
        if (ox > 0 && bars)
        {
            memset(o, 0, ox * 2);
            memset((uint8_t *)o + (ox + ow) * 2, 0, (W - ox - ow) * 2);
        }
        o += ox / 2;
        int r = ((2 * j + 1) * vh) / (2 * oh);
        if (r >= rows_ok)
        {
            memset(o, 0, ow * 2);
            continue;
        }
        const uint8_t *yr = Y + r * yw, *ur = Cb + r * cw, *vr = Cr + r * cw;
        for (int p = 0; p < ow / 2; p++)
        {
            int x = 2 * p;
            int i0 = mov_lx_i[x], f0 = mov_lx_f[x];
            int i1 = mov_lx_i[x + 1], f1 = mov_lx_f[x + 1];
            int y0 = yr[i0] + (((yr[i0 + (f0 != 0)] - yr[i0]) * f0) >> 8);
            int y1 = yr[i1] + (((yr[i1 + (f1 != 0)] - yr[i1]) * f1) >> 8);
            int ci = mov_cx_i[p], cf = mov_cx_f[p], cn = ci + (cf != 0);
            int u = ur[ci] + (((ur[cn] - ur[ci]) * cf) >> 8) - 128;
            int v = vr[ci] + (((vr[cn] - vr[ci]) * cf) >> 8) - 128;
            o[p] = (uint32_t)(u & 0xFF) | ((uint32_t) y0 << 8) | ((uint32_t)(v & 0xFF) << 16) | ((uint32_t) y1 << 24);
        }
    }
}

/* DC planes: allocated for the largest frame seen */
typedef struct
{
    uint8_t *mem;
    uint32_t size;
    uint8_t *y, *cb, *cr;
} mov_planes_t;

static int mov_planes_get(mov_planes_t *pl, const struct mjdc *d)
{
    uint32_t ys = (uint32_t) d->mcux * d->hy * d->mcuy, cs = (uint32_t) d->mcux * d->mcuy;
    uint32_t need = ys + 2 * cs;
    if (need > pl->size)
    {
        if (pl->mem) free(pl->mem);
        pl->mem = malloc(need);
        pl->size = pl->mem ? need : 0;
        if (!pl->mem) return 0;
    }
    pl->y = pl->mem;
    pl->cb = pl->mem + ys;
    pl->cr = pl->cb + cs;
    return 1;
}

static void mov_planes_free(mov_planes_t *pl)
{
    if (pl->mem) free(pl->mem);
    memset(pl, 0, sizeof(*pl));
}

/* decode one JPEG (cacheable pointer) to DC planes; returns decoded MCU rows, -1 if the header is bad */
static int mov_decode(struct mjdc *d, mov_planes_t *pl, const uint8_t *jpg, uint32_t size)
{
    if (mjdc_parse(d, jpg, size)) return -1;
    if (!mov_planes_get(pl, d)) return -1;
    return mjdc_decode(d, pl->y, pl->cb, pl->cr);
}

/* ---- render task side ---- */
static struct mjdc mov_dec;
static mov_planes_t mov_pl;
static uint32_t mov_sar_n = 1, mov_sar_d = 1;
static volatile uint32_t mov_bad = 0;
static int mov_bar_frames = 0;

static void mov_render(frame_buf_t *b)
{
    struct vram_info *vr = get_yuv422_vram();
    if (!vr || !vr->vram || !b->frameData) return;
    const uint8_t *src = (const uint8_t *) CACHEABLE(b->frameData);
    mov_dcache_inval(src, b->dataSize);
    int rows = mov_decode(&mov_dec, &mov_pl, src, b->dataSize);
    if (rows < 0)
    {
        mov_bad++;
        return;
    }
    if (rows < mov_dec.mcuy) mov_bad++;
    /* bars on the first frames (all LCD buffers) and twice a second in case something drew there */
    int bars = mov_bar_frames < 4 || mov_bar_frames % 12 == 0 || rows < mov_dec.mcuy;
    mov_bar_frames++;
    mov_blit(&mov_dec, mov_pl.y, mov_pl.cb, mov_pl.cr, rows, mov_sar_n, mov_sar_d,
             vr->vram, vr->pitch, vr->width & ~1, vr->height, bars);
}

/* ---- audio: chunk table of the MOV (see aud_next_block) ---- */
static void aud_init_mov(FILE **chunk_files, const mov_index_t *m)
{
    aud_close();
    if (aud_is_5d3 < 0)
    {
        aud_is_5d3 = is_camera("5D3", "*") ? 1 : 0;
    }
    if (!m->a_chunks) return;
    aud_chunks = chunk_files;
    aud_chunk_count = 1;
    aud_mov_stsc = m->a_stsc;
    aud_mov_stco = m->a_stco;
    aud_mov_co64 = m->a_co64;
    aud_mov_runs = m->a_runs;
    aud_mov_chunks = m->a_chunks;
    aud_mov_chunk = 0;
    aud_mov_run = 0;
    aud_sample_rate = m->a_rate;
    aud_channels = m->a_ch;
    aud_block_align = m->a_ch * 2;
    aud_bytes_per_sec = m->a_rate * aud_block_align;
    aud_ready = 1;
}

/* ---- reader (mlv_play_task) ---- */
static void mlv_play_mov(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    mov_index_t m;
    FILE *f = chunk_files[0];
    if (!mov_load_index(f, &m))
    {
        bmp_printf(FONT_LARGE, 30, 100, "Cannot play MOV:");
        bmp_printf(FONT_MED, 40, 100 + font_large.height + 1, "%s", filename);
        bmp_printf(FONT_MED, 40, 100 + font_large.height + font_med.height + 2,
                   "no MJPEG index (not Crop Mor3, or recording cut off)");
        return;
    }

    aud_init_mov(chunk_files, &m);
    mov_sar_n = m.sar_n;
    mov_sar_d = m.sar_d;
    mov_bad = 0;
    mov_bar_frames = 0;

    msg_queue_post(mlv_play_queue_osd, (uint32_t) 0);

    uint32_t fps_timer_started = 0, i = 0;
    uint32_t alloc_size = m.max_size + 0x1100;
    int dw = (int)((uint64_t) m.w * m.sar_n / m.sar_d);

    while (1)
    {
        /* after playback is finished, return to beginning and put into pause */
        if (i >= m.count)
        {
            i = 0;
            aud_stop();
            mlv_play_flush_queue(mlv_play_queue_fps);
            mlv_play_info = (mlv_play_info == 1 ? 2 : mlv_play_info);
            mlv_play_paused = 1;
        }

        while (mlv_play_paused && !mlv_play_should_stop())
        {
            if (aud_playing) aud_stop();
            if (!mlv_play_osd_alive) mlv_play_inline_osd_poll(30);
            else msleep(50);
        }

        if (mlv_play_should_stop()) break;

        /* realtime: skip frames while behind the clock */
        if (fps_timer_started)
        {
            uint32_t behind = 0;
            msg_queue_count(mlv_play_queue_fps, &behind);
            if (behind > 0)
            {
                uint32_t temp = 0;
                msg_queue_receive(mlv_play_queue_fps, &temp, 50);
                i++;
                continue;
            }
        }

        frame_buf_t *buffer = NULL;
        while (msg_queue_receive(mlv_play_queue_empty, &buffer, 50) && !mlv_play_should_stop())
        {
            if (!mlv_play_osd_alive) mlv_play_inline_osd_poll(1);
        }
        if (mlv_play_should_stop())
        {
            if (buffer) msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            break;
        }

        if (buffer->allocSize < alloc_size || !buffer->frameBuffer)
        {
            if (buffer->frameBuffer) fio_free(buffer->frameBuffer);
            buffer->frameBuffer = fio_malloc(alloc_size);
            buffer->frameSize = 0;
            buffer->allocSize = buffer->frameBuffer ? alloc_size : 0;
            buffer->frameBufferAligned = buffer->frameBuffer ?
                (void *)(((uint32_t) buffer->frameBuffer + 0x1000) & ~0xFFF) : NULL;
        }
        if (!buffer->frameBuffer)
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            bmp_printf(FONT_MED, 30, 400, "allocation failed");
            beep();
            msleep(1000);
            break;
        }

        uint32_t sz = mov_frame_size(&m, i);
        int64_t off = mov_frame_off(&m, i);
        if (sz > m.max_size || FIO_SeekSkipFile(f, off, SEEK_SET) != off)
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            bmp_printf(FONT_MED, 30, 400, "bad frame %d", i);
            break;
        }
        mov_dcache_inval(buffer->frameBufferAligned, sz);
        int32_t r = FIO_ReadFile(f, buffer->frameBufferAligned, sz);
        if (r != (int32_t) sz)
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            bmp_printf(FONT_MED, 30, 400, "reading failed");
            beep();
            msleep(1000);
            break;
        }

        buffer->frameData = buffer->frameBufferAligned;
        buffer->dataSize = sz;
        buffer->isMjpeg = 1;
        buffer->isProxy = 0;
        buffer->xRes = m.w;
        buffer->yRes = m.h;
        buffer->frameIndex = i;
        buffer->totalFrames = m.count;

        snprintf(buffer->messages.topLeft, SCREEN_MSG_LEN, "");
        snprintf(buffer->messages.topRight, SCREEN_MSG_LEN, "");
        snprintf(buffer->messages.botLeft, SCREEN_MSG_LEN, "%s: %dx%d MJPEG%s",
                 filename + MAX(0, (int) strlen(filename) - 12), dw, m.h,
                 (aud_ready && mlv_play_audio > 0) ? " A" : "");
        snprintf(buffer->messages.botRight, SCREEN_MSG_LEN, "%s%d/%d",
                 mov_bad ? "ERR " : "", i + 1, m.count);

        if (!fps_timer_started)
        {
            mlv_play_start_fps_timer(m.fps_nom, m.fps_den);
            fps_timer_started = 1;
        }

        if (aud_ready && mlv_play_audio > 0 && !mlv_play_paused)
        {
            if (!aud_playing) aud_start_at_frame(i, m.fps_nom, m.fps_den);
            aud_pump();
        }
        else if (aud_playing)
        {
            aud_stop();
        }

        /* wait till it is time to show this frame */
        uint32_t temp = 0;
        while (msg_queue_receive(mlv_play_queue_fps, &temp, 50))
        {
            if (aud_playing) aud_pump();
            if (!mlv_play_osd_alive) mlv_play_inline_osd_poll(1);
            if (mlv_play_should_stop() || mlv_play_paused) break;
        }

        if (!mlv_play_render_alive)
        {
            static uint32_t inline_hud_loop = 0;
            if (i == 0) inline_hud_loop = 0;
            mlv_play_render_frame(buffer);
            mlv_play_draw_hud(buffer, &inline_hud_loop);
            mlv_play_inline_osd_poll(1);
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
        }
        else
        {
            if (!mlv_play_osd_alive) mlv_play_inline_osd_poll(1);
            while (msg_queue_post(mlv_play_queue_render, (uint32_t) buffer))
            {
                if (mlv_play_should_stop())
                {
                    msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                    break;
                }
                if (aud_playing) aud_pump();
                if (!mlv_play_osd_alive) mlv_play_inline_osd_poll(10);
                else msleep(10);
            }
        }
        i++;
    }

    if (fps_timer_started) mlv_play_stop_fps_timer();
    aud_close();
    /* the render task may still be decoding the last frame */
    for (int w = 0; w < 50 && mlv_play_render_alive; w++)
    {
        uint32_t queued = 0;
        msg_queue_count(mlv_play_queue_render, &queued);
        if (!queued) break;
        msleep(20);
    }
    mov_free_index(&m);
    (void) chunk_count;
}

/* ---- gallery thumbnail (mlv_play_task) ---- */
static int mov_thm_build(const char *path, uint32_t file_size, mlv_thm_hdr_t *hdr, uint8_t *uyvy_buf, int tw, int th)
{
    FILE *f = FIO_OpenFile(path, O_RDONLY | O_SYNC);
    if (!f) return 0;
    mov_index_t m;
    int ok = 0;
    if (mov_load_index(f, &m))
    {
        memset(hdr, 0, sizeof(*hdr));
        memcpy(hdr->magic, "MTHM", 4);
        hdr->version = 2;
        hdr->mlvSize = file_size;
        hdr->thumbW = tw;
        hdr->thumbH = th;
        hdr->xRes = m.w;
        hdr->yRes = m.h;
        hdr->xBin = (m.sar_n >= m.sar_d) ? (uint8_t)(m.sar_n / m.sar_d) : 1;
        hdr->yBin = (m.sar_d > m.sar_n) ? (uint8_t)(m.sar_d / m.sar_n) : 1;
        hdr->bpp = 8;
        hdr->fps100 = (uint16_t)((uint64_t) m.fps_nom * 100 / m.fps_den);
        hdr->frameCount = m.count;

        uint32_t sz = mov_frame_size(&m, 0);
        int64_t off = mov_frame_off(&m, 0);
        uint8_t *mem = fio_malloc(sz + 64);
        struct mjdc *d = malloc(sizeof(struct mjdc));
        mov_planes_t pl = { 0 };
        if (d) memset(d, 0, sizeof(*d));    /* mjdc_build compares with the previous tables */
        if (mem && d && FIO_SeekSkipFile(f, off, SEEK_SET) == off)
        {
            mov_dcache_inval(mem, sz + 64);
            if (FIO_ReadFile(f, mem, sz) == (int32_t) sz)
            {
                mov_dcache_inval(mem, sz + 64);
                int rows = mov_decode(d, &pl, (const uint8_t *) CACHEABLE(mem), sz);
                if (rows > 0)
                {
                    memset(uyvy_buf, 0, tw * th * 2);
                    mov_blit(d, pl.y, pl.cb, pl.cr, rows, m.sar_n, m.sar_d, uyvy_buf, tw * 2, tw, th, 1);
                    mov_cols_key = 0;   /* tables were built for the thumbnail */
                    ok = 1;
                }
            }
        }
        mov_planes_free(&pl);
        if (d) free(d);
        if (mem) fio_free(mem);
        mov_free_index(&m);
    }
    FIO_CloseFile(f);
    return ok;
}
