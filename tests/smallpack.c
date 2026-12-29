/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* For tests/test_small_pack.py: smallpack.c on the shaders of a small pack.

   smallpack <pack>           unpacks all, and writes for each its key and bytes'
                              size and then the bytes to stdout
   smallpack <pack> damage    unpacks each many times, cut short and with bytes
                              changed. Nothing may be read or written outside the
                              buffers (the sanitizers tell); prints how many of
                              those got through */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/nvn_pack.h"
#include "o2n/smallpack.h"

static void need(int good, const char *what)
{
    if (!good) {
        fprintf(stderr, "smallpack: %s\n", what);
        exit(1);
    }
}

static void *part(FILE *f, long at, size_t size)
{
    void *bytes = malloc(size ? size : 1); /* of its exact size, for the sanitizers */
    need(bytes && !fseek(f, at, SEEK_SET) && fread(bytes, 1, size, f) == size, "cut short");
    return bytes;
}

int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    need(f != NULL, "no pack");
    O2nPackHeader *head = part(f, 0, sizeof(*head));
    need(!memcmp(head->magic, O2N_PACK_MAGIC_SMALL, 8), "not a small pack");
    O2nPackShared *at = part(f, sizeof(*head), sizeof(*at));
    void *words = part(f, at->off, at->size);
    O2nPackDict *dict = at->size ? o2n_pack_dict(words, at->size) : NULL;
    O2nPackIndex *index = part(f, sizeof(*head) + sizeof(*at), head->count * sizeof(*index));
    O2nUnpacker *unpacker = NULL;
    unsigned through = 0, tries = 0;
    srand(1);
    for (uint32_t i = 0; i < head->count; i++) {
        const O2nPackIndex *ix = &index[i];
        uint8_t *packed = part(f, ix->off, ix->size), *shader;
        uint32_t size;
        if (argc < 3) {
            shader = o2n_pack_unpack(&unpacker, dict, packed, ix->size, &size);
            need(shader != NULL, "a shader does not unpack");
            fwrite(&ix->key, 8, 1, stdout);
            fwrite(&size, 4, 1, stdout);
            fwrite(shader, 1, size, stdout);
            free(shader);
        }
        for (int n = 0; argc > 2 && n < 60; n++, tries++) {
            const size_t left = n % 2 ? ix->size : (size_t)rand() % ix->size;
            uint8_t *bad = malloc(left ? left : 1);
            memcpy(bad, packed, left);
            if (left == ix->size) {
                bad[rand() % left] ^= (uint8_t)(1 + rand() % 255);
            }
            shader = o2n_pack_unpack(&unpacker, dict, bad, left, &size);
            through += shader != NULL;
            free(shader);
            free(bad);
        }
        free(packed);
    }
    if (argc > 2) {
        printf("%u of %u\n", through, tries);
    }
    o2n_unpacker_free(unpacker);
    o2n_pack_dict_free(dict);
    free(index);
    free(words);
    free(at);
    free(head);
    fclose(f);
    return 0;
}
