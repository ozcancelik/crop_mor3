#ifndef CROP_REC_PREVIEW_MOV_H
#define CROP_REC_PREVIEW_MOV_H

#include <stdint.h>

#define PREVIEW_MOV_TIMESCALE 1000

struct preview_mov_sample {
    uint64_t offset;
    uint32_t size;
    uint32_t time_ms;
};

/* Audio: 16-bit little-endian PCM ('sowt'), written in chunks; one entry per chunk. */
struct preview_mov_audio_chunk {
    uint64_t offset;
    uint32_t samples;
    uint32_t reserved;
};

struct preview_mov_audio {
    const struct preview_mov_audio_chunk *chunks;
    unsigned count;          /* chunks; 0 = no audio track */
    unsigned rate, channels;
};

/* moov box without its per-frame / per-chunk tables. Each table is a "hole": its size is counted in
 * every enclosing box, its entries are streamed to the file in place. */
enum { PREVIEW_MOV_STTS, PREVIEW_MOV_STSZ, PREVIEW_MOV_STCO, PREVIEW_MOV_A_STSC, PREVIEW_MOV_A_STCO };
struct preview_mov_boxes {
    uint8_t data[1536];
    unsigned size, virt;
    struct { unsigned pos, virt; } mark[40];
    unsigned marks;
    unsigned hole[5], kind[5], holes;
};

static void preview_mov_store32(uint8_t *p, uint32_t value)
{
    p[0] = value >> 24;
    p[1] = value >> 16;
    p[2] = value >> 8;
    p[3] = value;
}

static void preview_mov_u32(struct preview_mov_boxes *b, uint32_t value)
{
    preview_mov_store32(b->data + b->size, value);
    b->size += 4;
}

static void preview_mov_tag(struct preview_mov_boxes *b, const char *tag)
{
    for (int i = 0; i < 4; i++) b->data[b->size++] = tag[i];
}

static unsigned preview_mov_begin(struct preview_mov_boxes *b, const char *tag)
{
    unsigned m = b->marks++;
    b->mark[m].pos = b->size;
    b->mark[m].virt = b->virt;
    preview_mov_u32(b, 0);
    preview_mov_tag(b, tag);
    return m;
}

static void preview_mov_end(struct preview_mov_boxes *b, unsigned m)
{
    preview_mov_store32(b->data + b->mark[m].pos, (b->size - b->mark[m].pos) + (b->virt - b->mark[m].virt));
}

static void preview_mov_hole(struct preview_mov_boxes *b, unsigned kind, unsigned bytes)
{
    b->kind[b->holes] = kind;
    b->hole[b->holes++] = b->size;
    b->virt += bytes;
}

static void preview_mov_zeros(struct preview_mov_boxes *b, unsigned words)
{
    while (words--) preview_mov_u32(b, 0);
}

static void preview_mov_matrix(struct preview_mov_boxes *b)
{
    preview_mov_u32(b, 1u << 16);
    preview_mov_zeros(b, 3);
    preview_mov_u32(b, 1u << 16);
    preview_mov_zeros(b, 3);
    preview_mov_u32(b, 1u << 30);
}

/* sar_n:sar_d = pixel aspect (2270p 1x3 + K1 halving: 960 columns span 5760 sensor columns -> 6:1). */
static unsigned preview_mov_stsc_runs(const struct preview_mov_audio *a)
{
    unsigned runs = 0;
    for (unsigned i = 0; i < a->count; i++)
        if (!i || a->chunks[i].samples != a->chunks[i - 1].samples) runs++;
    return runs;
}

static void preview_mov_build(struct preview_mov_boxes *b, unsigned count, uint32_t duration,
                              uint32_t width, uint32_t height, unsigned sar_n, unsigned sar_d,
                              const struct preview_mov_audio *a, uint32_t audio_samples, int co64)
{
    unsigned ob = co64 ? 8 : 4;                      /* chunk offset size: stco or co64 (exFAT, > 4 GiB) */
    b->size = b->virt = b->marks = b->holes = 0;
    int audio = a && a->count && audio_samples;
    uint32_t audio_ms = audio ? (uint32_t)((uint64_t)audio_samples * PREVIEW_MOV_TIMESCALE / a->rate) : 0;
    uint32_t movie = duration > audio_ms ? duration : audio_ms;
    unsigned moov = preview_mov_begin(b, "moov");
    unsigned box = preview_mov_begin(b, "mvhd");
    preview_mov_zeros(b, 3);                          /* flags and creation/modification times */
    preview_mov_u32(b, PREVIEW_MOV_TIMESCALE);
    preview_mov_u32(b, movie);
    preview_mov_u32(b, 1u << 16);                    /* playback rate */
    preview_mov_u32(b, 1u << 24);                    /* volume, then reserved */
    preview_mov_zeros(b, 2);
    preview_mov_matrix(b);
    preview_mov_zeros(b, 6);
    preview_mov_u32(b, audio ? 3 : 2);               /* next track ID */
    preview_mov_end(b, box);

    unsigned trak = preview_mov_begin(b, "trak");
    box = preview_mov_begin(b, "tkhd");
    preview_mov_u32(b, 7);                           /* enabled, in movie, in preview */
    preview_mov_zeros(b, 2);
    preview_mov_u32(b, 1);
    preview_mov_u32(b, 0);
    preview_mov_u32(b, duration);
    preview_mov_zeros(b, 4);                          /* reserved, layer/group, volume */
    preview_mov_matrix(b);
    preview_mov_u32(b, (width * sar_n / sar_d) << 16);      /* desqueezed display width */
    preview_mov_u32(b, height << 16);
    preview_mov_end(b, box);

    unsigned mdia = preview_mov_begin(b, "mdia");
    box = preview_mov_begin(b, "mdhd");
    preview_mov_zeros(b, 3);
    preview_mov_u32(b, PREVIEW_MOV_TIMESCALE);
    preview_mov_u32(b, duration);
    preview_mov_u32(b, 0);
    preview_mov_end(b, box);
    box = preview_mov_begin(b, "hdlr");
    preview_mov_zeros(b, 2);
    preview_mov_tag(b, "vide");
    preview_mov_zeros(b, 4);                          /* reserved, empty handler name */
    preview_mov_end(b, box);

    unsigned minf = preview_mov_begin(b, "minf");
    box = preview_mov_begin(b, "vmhd");
    preview_mov_u32(b, 1);
    preview_mov_zeros(b, 2);
    preview_mov_end(b, box);
    unsigned dinf = preview_mov_begin(b, "dinf");
    unsigned dref = preview_mov_begin(b, "dref");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, 1);
    box = preview_mov_begin(b, "url ");
    preview_mov_u32(b, 1);                           /* samples in this file */
    preview_mov_end(b, box);
    preview_mov_end(b, dref);
    preview_mov_end(b, dinf);

    unsigned stbl = preview_mov_begin(b, "stbl");
    unsigned stsd = preview_mov_begin(b, "stsd");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, 1);
    box = preview_mov_begin(b, "jpeg");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, 1);                           /* data reference index */
    preview_mov_zeros(b, 4);
    preview_mov_u32(b, (width << 16) | height);
    preview_mov_u32(b, 72u << 16);
    preview_mov_u32(b, 72u << 16);
    preview_mov_u32(b, 0);
    b->data[b->size++] = 0;
    b->data[b->size++] = 1;                          /* frame count */
    preview_mov_zeros(b, 8);                          /* compressor name */
    preview_mov_u32(b, 0x0018FFFF);                 /* depth, predefined */
    unsigned pasp = preview_mov_begin(b, "pasp");
    preview_mov_u32(b, sar_n);
    preview_mov_u32(b, sar_d);
    preview_mov_end(b, pasp);
    preview_mov_end(b, box);
    preview_mov_end(b, stsd);

    box = preview_mov_begin(b, "stts");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, count);
    preview_mov_hole(b, PREVIEW_MOV_STTS, 8 * count);                  /* {1, duration} per frame */
    preview_mov_end(b, box);
    box = preview_mov_begin(b, "stsc");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, 1);
    preview_mov_u32(b, 1);                           /* first chunk */
    preview_mov_u32(b, 1);                           /* one sample per chunk */
    preview_mov_u32(b, 1);                           /* sample description index */
    preview_mov_end(b, box);
    box = preview_mov_begin(b, "stsz");
    preview_mov_zeros(b, 2);                          /* variable sample sizes */
    preview_mov_u32(b, count);
    preview_mov_hole(b, PREVIEW_MOV_STSZ, 4 * count);
    preview_mov_end(b, box);
    box = preview_mov_begin(b, co64 ? "co64" : "stco");
    preview_mov_u32(b, 0);
    preview_mov_u32(b, count);
    preview_mov_hole(b, PREVIEW_MOV_STCO, ob * count);
    preview_mov_end(b, box);
    preview_mov_end(b, stbl);
    preview_mov_end(b, minf);
    preview_mov_end(b, mdia);
    preview_mov_end(b, trak);

    if (audio)
    {
        unsigned runs = preview_mov_stsc_runs(a);
        trak = preview_mov_begin(b, "trak");
        box = preview_mov_begin(b, "tkhd");
        preview_mov_u32(b, 7);
        preview_mov_zeros(b, 2);
        preview_mov_u32(b, 2);                       /* track ID */
        preview_mov_u32(b, 0);
        preview_mov_u32(b, audio_ms);
        preview_mov_zeros(b, 2);                      /* reserved */
        preview_mov_u32(b, 1);                       /* layer 0, alternate group 1 */
        preview_mov_u32(b, 0x01000000);              /* volume 1.0 */
        preview_mov_matrix(b);
        preview_mov_zeros(b, 2);                      /* no width/height */
        preview_mov_end(b, box);

        mdia = preview_mov_begin(b, "mdia");
        box = preview_mov_begin(b, "mdhd");
        preview_mov_zeros(b, 3);
        preview_mov_u32(b, a->rate);
        preview_mov_u32(b, audio_samples);
        preview_mov_u32(b, 0);
        preview_mov_end(b, box);
        box = preview_mov_begin(b, "hdlr");
        preview_mov_zeros(b, 2);
        preview_mov_tag(b, "soun");
        preview_mov_zeros(b, 4);
        preview_mov_end(b, box);

        minf = preview_mov_begin(b, "minf");
        box = preview_mov_begin(b, "smhd");
        preview_mov_zeros(b, 2);
        preview_mov_end(b, box);
        dinf = preview_mov_begin(b, "dinf");
        dref = preview_mov_begin(b, "dref");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, 1);
        box = preview_mov_begin(b, "url ");
        preview_mov_u32(b, 1);
        preview_mov_end(b, box);
        preview_mov_end(b, dref);
        preview_mov_end(b, dinf);

        stbl = preview_mov_begin(b, "stbl");
        stsd = preview_mov_begin(b, "stsd");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, 1);
        box = preview_mov_begin(b, "sowt");          /* QuickTime sound description, version 0 */
        preview_mov_u32(b, 0);
        preview_mov_u32(b, 1);                       /* data reference index */
        preview_mov_zeros(b, 2);                      /* version, revision, vendor */
        preview_mov_u32(b, (a->channels << 16) | 16); /* channels, bits per sample */
        preview_mov_u32(b, 0);                       /* compression id, packet size */
        preview_mov_u32(b, a->rate << 16);
        preview_mov_end(b, box);
        preview_mov_end(b, stsd);

        box = preview_mov_begin(b, "stts");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, 1);
        preview_mov_u32(b, audio_samples);
        preview_mov_u32(b, 1);
        preview_mov_end(b, box);
        box = preview_mov_begin(b, "stsc");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, runs);
        preview_mov_hole(b, PREVIEW_MOV_A_STSC, 12 * runs);   /* {first chunk, samples, 1} */
        preview_mov_end(b, box);
        box = preview_mov_begin(b, "stsz");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, 2 * a->channels);         /* constant: one sample = one PCM frame */
        preview_mov_u32(b, audio_samples);
        preview_mov_end(b, box);
        box = preview_mov_begin(b, co64 ? "co64" : "stco");
        preview_mov_u32(b, 0);
        preview_mov_u32(b, a->count);
        preview_mov_hole(b, PREVIEW_MOV_A_STCO, ob * a->count);
        preview_mov_end(b, box);
        preview_mov_end(b, stbl);
        preview_mov_end(b, minf);
        preview_mov_end(b, mdia);
        preview_mov_end(b, trak);
    }
    preview_mov_end(b, moov);
}

/* Write the moov box after the media. Tables are streamed through a small buffer, so the number of
 * frames is limited only by the caller's arrays. a may be NULL (no audio). */
static int preview_mov_write_index(FILE *file, const struct preview_mov_sample *samples, unsigned count,
                                   uint32_t width, uint32_t height, unsigned sar_n, unsigned sar_d,
                                   uint32_t last_ms, const struct preview_mov_audio *a)
{
    static struct preview_mov_boxes b;
    static uint8_t tmp[2048];
    if (!count) return 0;
    uint32_t duration = samples[count - 1].time_ms - samples[0].time_ms + last_ms;
    uint32_t audio_samples = 0;
    uint64_t last = samples[count - 1].offset;      /* offsets only grow */
    if (a) for (unsigned i = 0; i < a->count; i++)
    {
        audio_samples += a->chunks[i].samples;
        if (a->chunks[i].offset > last) last = a->chunks[i].offset;
    }
    int co64 = last > 0xFFFFFFFFull;
    preview_mov_build(&b, count, duration, width, height, sar_n, sar_d, a, audio_samples, co64);
    unsigned pos = 0;
    for (unsigned h = 0; h < b.holes; h++)
    {
        unsigned n = b.hole[h] - pos;
        if (FIO_WriteFile(file, b.data + pos, n) != (int)n) return 0;
        pos = b.hole[h];
        unsigned kind = b.kind[h];
        unsigned entries = kind >= PREVIEW_MOV_A_STSC ? a->count : count;
        unsigned used = 0;
        for (unsigned i = 0; i < entries; i++)
        {
            if (used > sizeof(tmp) - 12)
            {
                if (FIO_WriteFile(file, tmp, used) != (int)used) return 0;
                used = 0;
            }
            switch (kind)
            {
            case PREVIEW_MOV_STTS:
                preview_mov_store32(tmp + used, 1);
                preview_mov_store32(tmp + used + 4,
                    i + 1 < count ? samples[i + 1].time_ms - samples[i].time_ms : last_ms);
                used += 8;
                break;
            case PREVIEW_MOV_STSZ:
                preview_mov_store32(tmp + used, samples[i].size);
                used += 4;
                break;
            case PREVIEW_MOV_STCO:
                if (co64) { preview_mov_store32(tmp + used, samples[i].offset >> 32); used += 4; }
                preview_mov_store32(tmp + used, (uint32_t)samples[i].offset);
                used += 4;
                break;
            case PREVIEW_MOV_A_STSC:
                if (i && a->chunks[i].samples == a->chunks[i - 1].samples) break;
                preview_mov_store32(tmp + used, i + 1);
                preview_mov_store32(tmp + used + 4, a->chunks[i].samples);
                preview_mov_store32(tmp + used + 8, 1);
                used += 12;
                break;
            default:
                if (co64) { preview_mov_store32(tmp + used, a->chunks[i].offset >> 32); used += 4; }
                preview_mov_store32(tmp + used, (uint32_t)a->chunks[i].offset);
                used += 4;
                break;
            }
        }
        if (used && FIO_WriteFile(file, tmp, used) != (int)used) return 0;
    }
    unsigned n = b.size - pos;
    return FIO_WriteFile(file, b.data + pos, n) == (int)n;
}

#endif
