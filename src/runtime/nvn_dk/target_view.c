/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* Whether a view of a format has the memory layout of the image's own: as
   many bytes in blocks as large. Formats we do not know pass. */
static bool view_format_fits(uint32_t image, uint32_t view, char *why, size_t n)
{
    const O2nNvnFormat *fi = o2n_nvn_format(image), *fv = o2n_nvn_format(view);
    uint32_t iw = 1, ih = 1, vw = 1, vh = 1;
    const uint32_t ib = fi && fi->image ? o2n_dk_format_block(fi->image, &iw, &ih) : 0;
    const uint32_t vb = fv && fv->image ? o2n_dk_format_block(fv->image, &vw, &vh) : 0;
    if (!ib || !vb || (ib == vb && iw == vw && ih == vh)) {
        return true;
    }
    snprintf(why, n, "format 0x%x (%u bytes a %ux%u block, the image's %u a %ux%u)", view, vb, vw,
             vh, ib, iw, ih);
    return false;
}

/* What of a view is not inside the image of texture slot h, in why; true if
   something is. */
static bool view_outside(const NvnTexHost *h, const NvnView *view, char *why, size_t n)
{
    if ((view->set & NVN_VIEW_FORMAT) && !view_format_fits(h->format, view->format, why, n)) {
        return true;
    }
    /* The image starts at the game's level h->cut (texture_size). */
    if ((view->set & NVN_VIEW_LEVELS) && h->levels && view->base_level >= h->cut + h->levels) {
        snprintf(why, n, "level %u, past the %u the image has from its level %u up",
                 view->base_level, h->levels, h->cut);
        return true;
    }
    if ((view->set & NVN_VIEW_LAYERS) && h->layers && view->min_layer >= h->layers) {
        snprintf(why, n, "layer %u, past the %u of the image", view->min_layer, h->layers);
        return true;
    }
    return false;
}

/* Whether a target, clear or copy through view stays inside the image of
   texture slot h. deko3d checks views only in its debug build (dk_image.cpp
   ImageInfo::fromImageView). In the release build a format with more bytes
   a block makes the target wider in memory, and a level or layer that does
   not exist starts behind the image: the GPU writes over other textures or
   faults on unmapped space. Too many layers are no reason to refuse;
   target_view cuts them. */
static bool view_fits(uint32_t slot, const NvnTexHost *h, const NvnView *view)
{
    static uint32_t told;
    char why[96];
    if (!view_outside(h, view, why, sizeof(why))) {
        return true;
    }
    if (told < 16) {
        told++;
        O2N_ERR("NVN: texture %u (%ux%u format 0x%x, pool %u +0x%lx): a render target, clear or "
                "copy asks for a view with %s. deko3d would address memory past the image, so "
                "this is skipped",
                slot, h->width, h->height, h->format, h->pool, LU(h->poff), why);
    }
    return false;
}

/* texture_size left the target's level out of the image. Counted next to its
   other numbers (cut_log); a few are told. */
static void target_cut_note(const RecTarget *t, const NvnTexHost *h)
{
    const uint32_t before = __atomic_fetch_add(&g_cut.refused, 1, __ATOMIC_RELAXED);
    if (before < 4) {
        O2N_INFO("NVN: skipped: a copy or target use of level %u of texture %u, of which "
                 "texture_size keeps the levels from %u on",
                 view_level(&t->view), t->tex, h->cut);
    }
}

/* The game has finalized the target's texture. A few are told, which is
   enough: the self-test makes one at each start. */
static void target_kept_note(const RecTarget *t, const NvnTexHost *h)
{
    static uint32_t told;
    dd_kept_target(t, h);
    if (told < 3) {
        told++;
        O2N_INFO("NVN: the game finalized render target texture %u (%ux%u, NVN format 0x%x) "
                 "before an earlier recorded command with it ran. Such commands still get its "
                 "image, as on the console, where a command holds the texture's address",
                 t->tex, h->width, h->height, h->format);
    }
}

/* The deko3d view of a render target or of one side of a copy or clear.
   False: there is nothing to draw into or copy, and the work is skipped. */
static bool target_view(const RecTarget *t, DkImageView *v)
{
    const NvnTexHost *const h = t->tex ? nvn_tex_host(t->tex) : NULL;
    if (!(h && h->ok)) {
        return false;
    }
    if (view_level(&t->view) < h->cut) {
        target_cut_note(t, h);
        return false;
    }
    if (h->fini) {
        target_kept_note(t, h);
    }
    const NvnView *const asked = t->view.set ? &t->view : NULL;
    if ((asked && !view_fits(t->tex, h, asked)) || !o2n_nvn_view(t->tex, asked, v)) {
        return false;
    }
    if (h->target == NVN_TARGET_3D) {
        /* Always the whole volume, typed as 3D. deko3d's release build takes
           a layer offset on a 3D target as whole volumes to skip (its debug
           build refuses one) and targets all slices anyway; typed as
           anything else, a step of one layer is again a whole volume. Clears
           per slice would land far behind the texture. The callers choose
           the slices: clear_texture by layer, copies by the region's z
           (view_slices). Registered textures and images do not come through
           here: a descriptor's address does not move with the layer of a 3D
           image. */
        v->type = DkImageType_None; /* the image's own */
        v->layerOffset = v->layerCount = 0;
    } else if (h->layers) {
        /* view_fits let only a first layer through that is there. */
        const uint32_t left = h->layers - v->layerOffset;
        v->layerCount = v->layerCount < left ? v->layerCount : (uint16_t)left;
    }
    return true;
}
