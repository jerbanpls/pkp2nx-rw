// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/textdraw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)


int main(int argc, char **argv)
{
    uint32_t px[4*36]={0};
    const O2nCanvas canvas={px,36,34,3};
    o2n_fill_rect(&canvas,30,2,10,4,77);
    CHECK(px[2*36+29]==0 && px[2*36+30]==77 && px[2*36+33]==77);
    CHECK(!px[2*36+34] && !px[3*36+30]);
    uint16_t glyphs[3*16]={0};
    glyphs[0]=0x8000;
    glyphs[32]=0x0001;
    O2nFont font={glyphs,'?',3};
    CHECK(o2n_draw_text(&canvas,1,1,"A\nZA",&font,7,2)==3);
    CHECK(px[37]==2 && px[52]==7 && px[53]==7 && px[69]==7);
    CHECK(px[70]==0 && px[3*36+1]==0);
    CHECK(!o2n_draw_text(&canvas,1,3,"A",&font,7,2));
    CHECK(!o2n_draw_text(&canvas,34,1,"A",&font,7,2));
    if (failures) return 1;
    puts("TEXTDRAW_PASS");
}
