#version 460
// FXAA for a scene that is about to be upscaled (scene_fxaa; o2n/upscale.h), in one
// pass and at the scene's own size. The method is Timothy Lottes' FXAA 3.11, the
// "quality" one, as he published it; the code is not his.
//
//   1. Where a pixel and the four beside it have nearly the same luma, there is
//      nothing to smooth.
//   2. Of rows and columns, the edge follows those along which the luma bends less.
//      It lies between the pixel and one neighbour across: the more different one.
//   3. From the pixel, walk that border both ways until the luma is no longer the
//      border's. The nearer end says how much of the neighbour belongs in the pixel:
//      half at the end, less further away, none if the pixel is on the side that the
//      end does not cut into.
//   4. A pixel that differs from everything around it gets some of the neighbour
//      in any case.
//
// Luma is taken from the colour as stored, which for RGBA8 is encoded, as FXAA wants
// it. With O2N_TM (from app/Makefile) the source is linear light: everything is done
// on tone-mapped light, and its luma's square root is near enough to encoded.

layout (location = 0) out vec4 result;
layout (binding = 0) uniform sampler2D picture;

// O2nUpUniforms (o2n/upscale.h), the same for every pass.
layout (std140, binding = 0) uniform Block {
    vec4 pixel;   // gl_FragCoord to output position: x + pixel.x, y * pixel.y + pixel.z
    vec4 scale;   // output position to source texel: * scale.xy + scale.zw
    vec4 centres; // of the crop's first texel and its last
    vec4 extra;   // xy: 1 / the picture's size
    ivec4 crop;   // not used here
};

// An edge has at least this contrast, and at least this part of its brightest luma.
const float CONTRAST = 0.0312, CONTRAST_PART = 0.125;
// The most of the neighbour that step 4 gives.
const float LONE_PIXEL = 0.75;
// The walk's strides in pixels: exact at first, then ever longer.
const int STRIDES = 12;
const float STRIDE[STRIDES] = float[](1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0);

// Linear light to 0..1. What is below 0, which signed floats can hold, is black, or
// the divisor could be 0.
vec3 mapped(vec3 c)
{
#ifdef O2N_TM
    vec3 light = max(c, 0.0);
    return light / (1.0 + max(light.r, max(light.g, light.b)));
#else
    return c;
#endif
}

vec4 stored(vec2 at)
{
    return textureLod(picture, clamp(at, centres.xy, centres.zw) * extra.xy, 0.0);
}

vec4 light(vec2 at)
{
    vec4 c = stored(at);
    c.rgb = mapped(c.rgb);
    return c;
}

float luma(vec4 c)
{
    float l = dot(c.rgb, vec3(0.299, 0.587, 0.114));
#ifdef O2N_TM
    l = sqrt(l);
#endif
    return l;
}

// How far three lumas are from a straight line.
float bend(float a, float middle, float b)
{
    return abs(a + b - 2.0 * middle);
}

void main()
{
    vec2 at = vec2(gl_FragCoord.x + pixel.x, gl_FragCoord.y * pixel.y + pixel.z) * scale.xy + scale.zw;
    vec4 as_stored = stored(at);
    vec4 middle = as_stored;
    middle.rgb = mapped(middle.rgb);
    vec4 up = light(at + vec2(0.0, -1.0));
    vec4 down = light(at + vec2(0.0, 1.0));
    vec4 left = light(at + vec2(-1.0, 0.0));
    vec4 right = light(at + vec2(1.0, 0.0));
    float l_middle = luma(middle), l_up = luma(up), l_down = luma(down);
    float l_left = luma(left), l_right = luma(right);

    float darkest = min(l_middle, min(min(l_up, l_down), min(l_left, l_right)));
    float brightest = max(l_middle, max(max(l_up, l_down), max(l_left, l_right)));
    float contrast = brightest - darkest;
    if (contrast < max(CONTRAST, brightest * CONTRAST_PART)) {
        result = as_stored;
        return;
    }

    float l_up_left = luma(light(at + vec2(-1.0, -1.0)));
    float l_up_right = luma(light(at + vec2(1.0, -1.0)));
    float l_down_left = luma(light(at + vec2(-1.0, 1.0)));
    float l_down_right = luma(light(at + vec2(1.0, 1.0)));

    // The three columns' bends, then the three rows'; the pixel's own count twice.
    float in_columns = bend(l_up_left, l_left, l_down_left) + 2.0 * bend(l_up, l_middle, l_down) +
                       bend(l_up_right, l_right, l_down_right);
    float in_rows = bend(l_up_left, l_up, l_up_right) + 2.0 * bend(l_left, l_middle, l_right) +
                    bend(l_down_left, l_down, l_down_right);
    bool level = in_columns >= in_rows; // the edge follows the rows

    float l_before = level ? l_up : l_left, l_after = level ? l_down : l_right;
    float to_before = l_before - l_middle, to_after = l_after - l_middle;
    bool before = abs(to_before) >= abs(to_after); // the neighbour it lies toward
    float enough = 0.25 * max(abs(to_before), abs(to_after));
    float l_border = 0.5 * (l_middle + (before ? l_before : l_after));
    vec4 neighbour = before ? (level ? up : left) : (level ? down : right);
    vec2 across = level ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    vec2 along = level ? vec2(1.0, 0.0) : vec2(0.0, 1.0);

    // Half a pixel across, the texture's filter gives the mean of both sides.
    vec2 border = at + across * (before ? -0.5 : 0.5);
    vec2 back = border - along * STRIDE[0], ahead = border + along * STRIDE[0];
    float d_back = luma(light(back)) - l_border, d_ahead = luma(light(ahead)) - l_border;
    bool back_done = abs(d_back) >= enough, ahead_done = abs(d_ahead) >= enough;
    for (int i = 1; i < STRIDES; i++) {
        if (back_done && ahead_done) {
            break;
        }
        if (!back_done) {
            back -= along * STRIDE[i];
            d_back = luma(light(back)) - l_border;
            back_done = abs(d_back) >= enough;
        }
        if (!ahead_done) {
            ahead += along * STRIDE[i];
            d_ahead = luma(light(ahead)) - l_border;
            ahead_done = abs(d_ahead) >= enough;
        }
    }

    float far_back = level ? at.x - back.x : at.y - back.y;
    float far_ahead = level ? ahead.x - at.x : ahead.y - at.y;
    bool back_nearer = far_back < far_ahead;
    float share = 0.5 - min(far_back, far_ahead) / (far_back + far_ahead);
    bool darker = l_middle < l_border;
    if (((back_nearer ? d_back : d_ahead) < 0.0) == darker) {
        share = 0.0; // the end does not cut into this side
    }

    // Step 4: against the mean of the 3x3 around, the four beside counted twice.
    float l_around = (2.0 * (l_up + l_down + l_left + l_right) + l_up_left + l_up_right +
                      l_down_left + l_down_right) / 12.0;
    float lone = clamp(abs(l_around - l_middle) / contrast, 0.0, 1.0);
    lone = (-2.0 * lone + 3.0) * lone * lone;
    share = max(share, lone * lone * LONE_PIXEL);

    vec4 c = mix(middle, neighbour, share);
#ifdef O2N_TM
    // Back to linear light: c / (1 - its largest part), which must stay below 1.
    c.rgb = clamp(c.rgb, vec3(0.0), vec3(1.0 - 1.0 / 4096.0));
    c.rgb = c.rgb / (1.0 - max(max(c.r, c.g), c.b));
#endif
    result = c;
}
