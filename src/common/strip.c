// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/strip.h>

#include <string.h>

#define COLOUR 0x00ffffffu
#define OPAQUE 0xff000000u
/* R, G and B added up: more than this is not black. */
#define BLACK_SUM 24u
/* A colour this close to the one before is left as it was. */
#define NEAR 2u
/* Pictures one call of o2n_strip_show reads at most. */
#define CATCH_UP 12u

static uint32_t sum(uint32_t c)
{
    return (c & 255u) + (c >> 8 & 255u) + (c >> 16 & 255u);
}

bool o2n_strip_grid(const bool lit[O2N_LOADING_GRID])
{
    for (uint32_t i = 0; i < O2N_LOADING_GRID; i++) {
        const uint32_t x = i % O2N_LOADING_GRID_W, y = i / O2N_LOADING_GRID_W;
        const bool strip = y >= 2 && y <= 4;
        /* Under it is a box of text, not as wide as the picture. */
        const bool text = y >= 6 && x >= 3 && x < O2N_LOADING_GRID_W - 3u;
        if (!text && lit[i] != strip)
            return false;
    }
    return true;
}

static bool row_is(const uint32_t *row, bool lit)
{
    uint32_t n = 0;
    for (uint32_t x = 0; x < O2N_LOADING_W; x++)
        n += sum(row[x]) > BLACK_SUM;
    return lit ? n >= O2N_LOADING_W * 9u / 10u : n == 0;
}

bool o2n_strip_there(const uint32_t *px)
{
    static const uint16_t black[] = {0, 1, 2, O2N_STRIP_H - 2, O2N_STRIP_H - 1};
    static const uint16_t lit[] = {8, 64, 128, 192, O2N_STRIP_H - 8};
    for (uint32_t i = 0; i < 5; i++) {
        if (!row_is(px + black[i] * O2N_LOADING_W, false) ||
            !row_is(px + lit[i] * O2N_LOADING_W, true))
            return false;
    }
    return true;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint32_t get16(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static bool close_to(uint32_t a, uint32_t b)
{
    for (uint32_t s = 0; s < 24; s += 8) {
        const uint32_t x = a >> s & 255u, y = b >> s & 255u;
        if ((x > y ? x - y : y - x) > NEAR)
            return false;
    }
    return true;
}

static bool stays(uint32_t a, uint32_t b)
{
    return !((a ^ b) & COLOUR) || close_to(a, b);
}

/* The changes from ref to px into raw, and ref brought up to them. */
static size_t band_raw(uint8_t *raw, uint32_t *ref, const uint32_t *px)
{
    size_t out = 0;
    uint32_t done = 0;
    while (done < O2N_STRIP_BAND) {
        uint32_t from = done;
        while (from < O2N_STRIP_BAND && stays(px[from], ref[from]))
            from++;
        if (from == O2N_STRIP_BAND)
            break;
        uint32_t end = from + 1;
        for (uint32_t i = end; i < O2N_STRIP_BAND && i < end + O2N_STRIP_JOIN; i++) {
            if (!stays(px[i], ref[i]))
                end = i + 1;
        }
        put16(raw + out, from - done);
        put16(raw + out + 2, end - from);
        out += 4;
        for (uint32_t i = from; i < end; i++, out += 3) {
            const uint32_t c = px[i] & COLOUR;
            ref[i] = c;
            raw[out] = (uint8_t)c;
            raw[out + 1] = (uint8_t)(c >> 8);
            raw[out + 2] = (uint8_t)(c >> 16);
        }
        done = end;
    }
    return out;
}

static size_t band_pack(O2nStripPacker *p, uint32_t band, const uint32_t *px, uint8_t *out)
{
    const size_t raw = band_raw(p->raw, p->ref + band * O2N_STRIP_BAND, px);
    size_t n = raw ? o2n_lz4_compress(p->raw, raw, out + 4, raw - 1, p->tab) : 0;
    if (raw && !n) {
        memcpy(out + 4, p->raw, raw);
        n = raw;
    }
    put16(out, (uint32_t)raw);
    put16(out + 2, (uint32_t)n);
    return 4 + n;
}

static size_t finish(O2nStripPacker *p, size_t size, uint32_t ms)
{
    const uint32_t head[2] = {ms, (uint32_t)size - 8u};
    memcpy(p->out, head, sizeof head);
    return size;
}

size_t o2n_strip_pack(O2nStripPacker *p, const uint32_t *px, uint32_t ms)
{
    size_t at = 8;
    for (uint32_t b = 0; b < O2N_STRIP_BANDS; b++)
        at += band_pack(p, b, px + b * O2N_STRIP_BAND, p->out + at);
    return finish(p, at, ms);
}

size_t o2n_strip_pack_dim(O2nStripPacker *p, uint32_t num, uint32_t den, uint32_t ms)
{
    size_t at = 8;
    for (uint32_t b = 0; b < O2N_STRIP_BANDS; b++) {
        const uint32_t *ref = p->ref + b * O2N_STRIP_BAND;
        for (uint32_t i = 0; i < O2N_STRIP_BAND; i++) {
            uint32_t c = 0;
            for (uint32_t s = 0; s < 24; s += 8)
                c |= ((ref[i] >> s & 255u) * num / den) << s;
            p->dim[i] = c;
        }
        at += band_pack(p, b, p->dim, p->out + at);
    }
    return finish(p, at, ms);
}

bool o2n_strip_dark(const O2nStripPacker *p)
{
    uint32_t most = 0;
    for (uint32_t i = 0; i < O2N_STRIP_PIXELS; i += 7) {
        const uint32_t v = sum(p->ref[i]);
        most = v > most ? v : most;
    }
    return most < 5u * BLACK_SUM;
}

bool o2n_strip_open(O2nStrip *s, const uint8_t *file, size_t size)
{
    O2nStripHead h;
    if (size <= sizeof h || size > O2N_STRIP_FILE_MAX)
        return false;
    memcpy(&h, file, sizeof h);
    if (memcmp(h.magic, "PKD1", 4) || h.w != O2N_LOADING_W || h.y != O2N_STRIP_Y ||
        h.h != O2N_STRIP_H || h.bands != O2N_STRIP_BANDS || h.bytes != size - sizeof h ||
        !h.pictures || h.ms < O2N_STRIP_MS_MIN || h.ms > 2u * O2N_STRIP_MS_MAX)
        return false;
    s->data = file + sizeof h;
    s->bytes = h.bytes;
    s->pictures = h.pictures;
    s->ms = h.ms;
    uint32_t at = 0, last = 0;
    for (uint32_t i = 0; i < h.pictures; i++) {
        uint32_t head[2];
        if (s->bytes - at < sizeof head)
            return false;
        memcpy(head, s->data + at, sizeof head);
        at += sizeof head;
        if (head[0] < last || head[0] > h.ms || head[1] > s->bytes - at)
            return false;
        last = head[0];
        at += head[1];
    }
    return at == s->bytes;
}

static bool band_apply(uint32_t *px, const uint8_t *raw, uint32_t n)
{
    uint32_t at = 0, i = 0;
    while (i < n) {
        if (n - i < 4)
            return false;
        const uint32_t skip = get16(raw + i), count = get16(raw + i + 2);
        i += 4;
        if (skip > O2N_STRIP_BAND - at || count > O2N_STRIP_BAND - at - skip || count * 3u > n - i)
            return false;
        at += skip;
        for (uint32_t k = 0; k < count; k++, i += 3)
            px[at + k] = OPAQUE | raw[i] | (uint32_t)raw[i + 1] << 8 | (uint32_t)raw[i + 2] << 16;
        at += count;
    }
    return true;
}

static bool picture_apply(uint32_t *px, const uint8_t *p, uint32_t size, uint8_t *work)
{
    uint32_t at = 0;
    for (uint32_t b = 0; b < O2N_STRIP_BANDS; b++) {
        if (size - at < 4)
            return false;
        const uint32_t raw = get16(p + at), n = get16(p + at + 2);
        at += 4;
        if (n > size - at || raw > O2N_STRIP_BAND_MAX || n > raw)
            return false;
        const uint8_t *from = p + at;
        if (n != raw) {
            if (o2n_lz4_decompress(from, n, work, raw) != (long)raw)
                return false;
            from = work;
        }
        if (!band_apply(px + b * O2N_STRIP_BAND, from, raw))
            return false;
        at += n;
    }
    return at == size;
}

O2nStripStep o2n_strip_show(const O2nStrip *s, O2nStripPlace *place, uint32_t *px, uint8_t *work,
                            uint64_t ms)
{
    const uint64_t round = ms / (s->ms + O2N_STRIP_GAP_MS) + 1u;
    const uint32_t now = (uint32_t)(ms % (s->ms + O2N_STRIP_GAP_MS));
    O2nStripStep step = O2N_STRIP_SAME;
    /* The gap after the last picture is black too. */
    const bool gap = now >= s->ms;
    if (place->round != round || (gap && place->picture)) {
        for (uint32_t i = 0; i < O2N_STRIP_PIXELS; i++)
            px[i] = OPAQUE;
        *place = (O2nStripPlace){.round = round};
        step = O2N_STRIP_CHANGED;
    }
    for (uint32_t k = 0; !gap && k < CATCH_UP && place->picture < s->pictures; k++) {
        uint32_t head[2];
        memcpy(head, s->data + place->at, sizeof head);
        if (head[0] > now)
            break;
        if (!picture_apply(px, s->data + place->at + sizeof head, head[1], work))
            return O2N_STRIP_BAD;
        place->at += (uint32_t)sizeof head + head[1];
        place->picture++;
        step = O2N_STRIP_CHANGED;
    }
    return step;
}
