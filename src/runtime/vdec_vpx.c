/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "o2n/arena.h"
#include "o2n/log.h"
#include "o2n/yuv.h"
#include "vdec_priv.h"
#include "vpx/vp8dx.h"
#include "vpx/vpx_decoder.h"
#include "vpx_glue.h"

#define WORKER_STACK   (1u << 20)
#define WORKER_PRIO    0x2C
#define WORKER_CORES   0x7
#define REPORT_PACKETS 600u
#define IN_MIN         (64u << 10)

enum {
    W_ONCE_DECODE = 1u << 0,
    W_ONCE_FORMAT = 1u << 1,
    W_ONCE_NOMEM  = 1u << 2,
    W_ONCE_SIZE   = 1u << 3
};

static const char *const k_codec[] = { "VP8", "VP9", "H.264", "AV1" };

static Thread g_worker;
static vpx_codec_ctx_t g_vpx[VD_MAX_DEC];
static bool g_vpx_on[VD_MAX_DEC];
static O2nVpxFbSet g_fbs[VD_MAX_DEC];

static uint64_t now_ns(void) {
    return armTicksToNs(armGetSystemTick());
}

static void *mem_alloc(size_t n) {
    void *p = o2n_gpu_arena_alloc(64u, n);
    return p ? p : malloc(n);
}

static void mem_free(void *p) {
    if (!p) return;
    if (o2n_gpu_arena_owns(p)) o2n_gpu_arena_free(p);
    else free(p);
}

static bool w_once(VdDec *d, uint32_t bit) {
    return !(__atomic_fetch_or(&d->once, bit, __ATOMIC_RELAXED) & bit);
}

static int frame_get(VdDec *d, uint32_t need) {
    o2n_spin_lock(&g_vd.lk);
    int slot = -1;
    for (int i = 0; i < VD_MAX_FRAMES; i++) {
        if (!g_vd.frm[i].refs && g_vd.frm[i].mem && g_vd.frm[i].cap >= need) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (int i = 0; i < VD_MAX_FRAMES; i++) {
            if (!g_vd.frm[i].refs && !g_vd.frm[i].mem) { slot = i; break; }
        }
    }
    if (slot < 0) {
        for (int i = 0; i < VD_MAX_FRAMES; i++) {
            if (!g_vd.frm[i].refs) { slot = i; break; }
        }
    }
    if (slot < 0) {
        o2n_spin_unlock(&g_vd.lk);
        if (w_once(d, W_ONCE_NOMEM))
            O2N_ERR("vdec: decoder %u: all %u pictures are in use: a picture is dropped",
                    (unsigned)(d - g_vd.dec), (unsigned)VD_MAX_FRAMES);
        return -1;
    }
    g_vd.frm[slot].refs = 1u;
    uint32_t cap = g_vd.frm[slot].cap;
    uint8_t *old = g_vd.frm[slot].mem;
    o2n_spin_unlock(&g_vd.lk);

    if (cap < need) {
        mem_free(old);
        uint8_t *mem = (uint8_t *)mem_alloc(need);
        o2n_spin_lock(&g_vd.lk);
        if (mem) {
            g_vd.frm[slot].mem = mem;
            g_vd.frm[slot].cap = need;
        } else {
            g_vd.frm[slot].mem = NULL;
            g_vd.frm[slot].cap = 0u;
            g_vd.frm[slot].refs = 0u;
        }
        o2n_spin_unlock(&g_vd.lk);
        if (!mem) {
            if (w_once(d, W_ONCE_NOMEM))
                O2N_ERR("vdec: decoder %u: no memory for a picture of %u bytes: dropped",
                        (unsigned)(d - g_vd.dec), need);
            return -1;
        }
    }
    return slot;
}

static size_t frames_in_use(uint32_t *n) {
    uint32_t cnt = 0;
    size_t sum = 0;
    for (int i = 0; i < VD_MAX_FRAMES; i++) {
        if (g_vd.frm[i].mem) {
            cnt++;
            sum += g_vd.frm[i].cap;
        }
    }
    *n = cnt;
    return sum;
}

static void codec_close(uint32_t k) {
    if (g_vpx_on[k]) {
        vpx_codec_destroy(&g_vpx[k]);
        g_vpx_on[k] = false;
    }
    o2n_vpx_fb_unuse(&g_fbs[k]);
}

static bool codec_open(VdDec *d, uint32_t k) {
    vpx_codec_dec_cfg_t cfg = {
        .threads = O2N_VPX_THREADS,
        .w = d->w,
        .h = d->h,
    };
    vpx_codec_iface_t *iface = (d->codec == VD_VP8) ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx();
    const char *cname = k_codec[d->codec & 3];
    vpx_codec_err_t er = vpx_codec_dec_init(&g_vpx[k], iface, &cfg, 0);
    if (er != VPX_CODEC_OK) {
        O2N_ERR("vdec: decoder %u: libvpx cannot make a %s decoder: %s",
                k, cname, vpx_codec_err_to_string(er));
        return false;
    }
    if (d->codec == VD_VP9) {
        g_fbs[k].who = "vdec";
        g_fbs[k].k = d->key & 0xFFu;
        er = vpx_codec_set_frame_buffer_functions(&g_vpx[k], o2n_vpx_get_fb,
                                                  o2n_vpx_release_fb, &g_fbs[k]);
        if (er != VPX_CODEC_OK)
            O2N_ERR("vdec: decoder %u: libvpx frame buffer callbacks: %s; its own allocation is used",
                    k, vpx_codec_err_to_string(er));
        vpx_codec_control(&g_vpx[k], VP9D_SET_ROW_MT, 1);
        vpx_codec_control(&g_vpx[k], VP9D_SET_LOOP_FILTER_OPT, 1);
    }
    g_vpx_on[k] = true;
    O2N_INFO("vdec: decoder %u: libvpx %s, %s decoder, %d threads",
             k, vpx_codec_version_str(), cname, O2N_VPX_THREADS);
    return true;
}

static void report(VdDec *d, uint32_t k, const char *when) {
    uint64_t n = d->dec_n ? d->dec_n : 1ull;
    uint32_t nf = 0;
    o2n_spin_lock(&g_vd.lk);
    size_t fb = frames_in_use(&nf);
    o2n_spin_unlock(&g_vd.lk);
    uint64_t d_avg = d->dec_ns / n;
    uint64_t c_avg = d->cvt_ns / n;
    O2N_INFO_LONG("vdec: %s decoder %u%s: %lu packets: libvpx %lu.%02lu ms a packet (longest %lu ms), to NV12 %lu.%02lu ms; %lu without a picture; %u frame buffers (%lu MiB), %u pictures (%lu MiB); the game has read out %u pictures (%u of them black: no picture to read); properties asked for before the picture %u times",
                  k_codec[d->codec & 3], k, when, (unsigned long)d->dec_n,
                  (unsigned long)(d_avg / 1000000ull), (unsigned long)((d_avg / 10000ull) % 100ull),
                  (unsigned long)(d->dec_max / 1000000ull),
                  (unsigned long)(c_avg / 1000000ull), (unsigned long)((c_avg / 10000ull) % 100ull),
                  (unsigned long)d->nopic,
                  o2n_vpx_fb_count(&g_fbs[k]), (unsigned long)(g_fbs[k].bytes >> 20),
                  nf, (unsigned long)(fb >> 20),
                  __atomic_load_n(&g_vd.reads, __ATOMIC_RELAXED),
                  __atomic_load_n(&g_vd.reads_black, __ATOMIC_RELAXED),
                  d->props_early);
}

static void decode_one(VdDec *d, uint32_t k, uint32_t slot, const O2nVdPacket *p,
                       uint32_t epoch, bool reopen) {
    if (reopen) codec_close(k);
    vpx_image_t *last = NULL;
    if (p->size && (g_vpx_on[k] || codec_open(d, k))) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t er = vpx_codec_decode(&g_vpx[k], d->in[slot], p->size, NULL, 0);
        if (er != VPX_CODEC_OK) {
            if (w_once(d, W_ONCE_DECODE)) {
                const char *det = vpx_codec_error_detail(&g_vpx[k]);
                O2N_ERR("vdec: decoder %u: %s decode error (first case, %lu bytes): %s %s",
                        k, k_codec[d->codec & 3], (unsigned long)p->size,
                        vpx_codec_error(&g_vpx[k]), det ? det : "");
            }
        } else {
            vpx_codec_iter_t iter = NULL;
            vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&g_vpx[k], &iter)) != NULL) last = img;
        }
        uint64_t t1 = now_ns();
        d->dec_n++;
        d->dec_ns += (t1 - t0);
        if (t1 - t0 > d->dec_max) d->dec_max = (t1 - t0);
    }

    int fi = -1;
    uint16_t pw = 0, ph = 0;
    if (last) {
        if (last->fmt != VPX_IMG_FMT_I420) {
            if (w_once(d, W_ONCE_FORMAT))
                O2N_ERR("vdec: decoder %u: picture format 0x%x is not 8-bit 4:2:0: no picture",
                        k, (unsigned)last->fmt);
        } else if (last->d_w <= 0xFFFFu && last->d_h <= 0xFFFFu) {
            pw = (uint16_t)last->d_w;
            ph = (uint16_t)last->d_h;
            if ((pw != d->w || ph != d->h) && w_once(d, W_ONCE_SIZE))
                O2N_INFO("vdec: decoder %u: pictures are %ux%u (made for %ux%u)",
                         k, (unsigned)pw, (unsigned)ph, (unsigned)d->w, (unsigned)d->h);
            fi = frame_get(d, (uint32_t)o2n_nv12_size(pw, ph));
            if (fi >= 0) {
                uint64_t c0 = now_ns();
                o2n_i420_to_nv12(last->planes[0], last->stride[0],
                                 last->planes[1], last->stride[1],
                                 last->planes[2], last->stride[2],
                                 pw, ph, g_vd.frm[fi].mem, pw, ph);
                d->cvt_ns += (now_ns() - c0);
                g_vd.frm[fi].w = pw;
                g_vd.frm[fi].h = ph;
                g_vd.frm[fi].bt709 = (last->cs == VPX_CS_BT_709 ||
                                      (last->cs == VPX_CS_UNKNOWN && ph >= 720u));
                g_vd.frm[fi].full = (last->range == VPX_CR_FULL_RANGE);
            }
        }
    } else {
        d->nopic++;
    }

    O2nVdFilled f = { 0 };
    O2nVdDropped drop = { 0 };
    o2n_spin_lock(&g_vd.lk);
    uint64_t before = d->c.pictures;
    int ev = o2n_vd_done(&d->c, epoch, fi >= 0 ? (uint32_t)fi : O2N_VD_NO_PIC,
                         pw, ph, p->ts, p->eos, &f, &drop);
    bool wake = vd_apply(d, &f, &drop, ev, false);
    bool first = (!before && d->c.pictures);
    o2n_spin_unlock(&g_vd.lk);

    if (wake) vd_wake_notifier();
    if (first)
        O2N_INFO("vdec: %s decoder %u: first picture %ux%u",
                 k_codec[d->codec & 3], k, (unsigned)pw, (unsigned)ph);
    if (p->eos)
        O2N_INFO("vdec: %s decoder %u: end of stream after %lu packets",
                 k_codec[d->codec & 3], k, (unsigned long)d->dec_n);
    if (d->dec_n && (d->dec_n % REPORT_PACKETS) == 0u)
        report(d, k, "");
}

static bool any_decoder(void) {
    for (int k = 0; k < VD_MAX_DEC; k++) {
        if (g_vd.dec[k].key) return true;
    }
    return false;
}

static void do_request(VdDec *d, uint32_t k, uint32_t req) {
    bool ok = true;
    if (req == VD_REQ_GROW) {
        uint32_t s = d->req_slot;
        uint64_t want = d->req_size;
        if (s < O2N_VD_HOLD && d->in_cap[s] < want) {
            size_t cap = (size_t)((want + want / 4u + 0xFFFull) & ~0xFFFull);
            if (cap < IN_MIN) cap = IN_MIN;
            uint8_t *np = (uint8_t *)mem_alloc(cap);
            if (np) {
                o2n_spin_lock(&g_vd.lk);
                uint8_t *old = d->in[s];
                d->in[s] = np;
                d->in_cap[s] = (uint32_t)cap;
                o2n_spin_unlock(&g_vd.lk);
                mem_free(old);
            } else {
                ok = false;
            }
        }
    } else if (req == VD_REQ_FREE) {
        report(d, k, " finalized");
        codec_close(k);
        o2n_vpx_fb_free_all(&g_fbs[k]);
        uint8_t *ins[O2N_VD_HOLD];
        uint8_t *frms[VD_MAX_FRAMES];
        uint32_t nfrm = 0u;
        o2n_spin_lock(&g_vd.lk);
        for (int b = 0; b < O2N_VD_BUFS; b++) {
            if (d->c.buf[b].filled && d->c.buf[b].pic < VD_MAX_FRAMES &&
                g_vd.frm[d->c.buf[b].pic].refs > 0u)
                g_vd.frm[d->c.buf[b].pic].refs--;
        }
        for (uint32_t h = 0; h < d->c.nheld; h++) {
            if (d->c.held[h].pic != O2N_VD_NO_PIC && d->c.held[h].pic < VD_MAX_FRAMES &&
                g_vd.frm[d->c.held[h].pic].refs > 0u)
                g_vd.frm[d->c.held[h].pic].refs--;
        }
        o2n_vd_init(&d->c);
        for (int h = 0; h < O2N_VD_HOLD; h++) {
            ins[h] = d->in[h];
            d->in[h] = NULL;
            d->in_cap[h] = 0u;
        }
        d->ev_pend = false;
        d->key = 0u;
        if (!any_decoder()) {
            for (int i = 0; i < VD_MAX_FRAMES; i++) {
                if (g_vd.frm[i].mem && !g_vd.frm[i].refs) {
                    frms[nfrm++] = g_vd.frm[i].mem;
                    g_vd.frm[i].mem = NULL;
                    g_vd.frm[i].cap = 0u;
                }
            }
        }
        o2n_spin_unlock(&g_vd.lk);
        for (int h = 0; h < O2N_VD_HOLD; h++) mem_free(ins[h]);
        for (uint32_t i = 0; i < nfrm; i++) mem_free(frms[i]);
        if (nfrm) o2n_gpu_arena_trim();
    }
    __atomic_store_n(&d->req_ok, ok ? 1u : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&d->req, 0u, __ATOMIC_RELEASE);
    svcSignalToAddress(&d->req, SignalType_Signal, 0, -1);
}

static void worker_main(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t seq = __atomic_load_n(&g_vd.work, __ATOMIC_ACQUIRE);
        bool did = false;
        for (uint32_t k = 0; k < VD_MAX_DEC; k++) {
            VdDec *d = &g_vd.dec[k];
            uint32_t req = __atomic_load_n(&d->req, __ATOMIC_ACQUIRE);
            if (req) {
                do_request(d, k, req);
                did = true;
                continue;
            }
            O2nVdPacket pk;
            uint32_t slot = 0, epoch = 0;
            bool reopen = false;
            o2n_spin_lock(&g_vd.lk);
            bool ok = d->key && !d->quit && o2n_vd_take(&d->c, &slot, &pk, &epoch, &reopen);
            o2n_spin_unlock(&g_vd.lk);
            if (ok) {
                decode_one(d, k, slot, &pk, epoch, reopen);
                did = true;
            }
        }
        if (!did)
            svcWaitForAddress(&g_vd.work, ArbitrationType_WaitIfEqual, (s32)seq, -1);
    }
}

bool vd_worker_start(void) {
    Result rc = threadCreate(&g_worker, worker_main, NULL, NULL, WORKER_STACK, WORKER_PRIO, -2);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(g_worker.handle, -3, WORKER_CORES);
        rc = threadStart(&g_worker);
        if (R_FAILED(rc)) threadClose(&g_worker);
    }
    if (R_FAILED(rc)) {
        O2N_ERR("vdec: decoder worker thread: 0x%x; nn::codec movies cannot play", rc);
        return false;
    }
    __atomic_store_n(&g_vd.worker_up, true, __ATOMIC_RELEASE);
    return true;
}

bool o2n_vdec_start(void) {
    size_t bad = 0;
    void *scratch = malloc(O2N_YUV_SELFTEST_BYTES);
    if (scratch) {
        bad = o2n_yuv_selftest(scratch);
        free(scratch);
    }
    if (bad)
        O2N_ERR("vdec: picture conversion self-test: the fast path differs at byte %lu",
                (unsigned long)(bad - 1u));
    bool ok = vd_worker_start();
    if (ok) {
        O2N_INFO("vdec: nn::codec decoder worker up (priority 0x%x, cores 0x%x, %d libvpx threads); picture conversion self-test %s",
                 WORKER_PRIO, WORKER_CORES, O2N_VPX_THREADS, bad ? "FAILED" : "ok");
    }
    return ok;
}
