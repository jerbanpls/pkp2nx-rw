// Stands in for the plain copy that brings a smaller picture up to the screen's
// size (97b3b56827e33df2; rows in patches/40-upscaling.ini): Snapdragon Game
// Super Resolution 1, the variant with edge directions, which enlarges and
// sharpens in one pass.
// Copyright (c) 2025, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause (text in third_party/sgsr/LICENSE)
// Changed for PKP2NX: it reads linear light, keeps to the part of the texture
// that holds the scene, and its strength is set by comparing it with the game's
// own picture at the full size.
// The game uses that shader for other copies, too: whatever is not enlarged stays
// a plain copy, and so do the two texels at the picture's rim.
#version 450 core
#pragma optionNV(fastmath off)

layout (binding = 0) uniform sampler2D scene;

layout (location = 0) in vec4 tint;
layout (location = 1) in vec4 place;

layout (location = 0) out vec4 result;

// The scene is read as linear light. The filter works on its square root, which
// is close to what the eye sees.
vec3 to_eye(vec3 light)
{
    return sqrt(max(light, vec3(0.0)));
}

const float EDGE_THRESHOLD = 4.0 / 255.0; // below it the plain stretch stays
const float EDGE_SHARPNESS = 2.0;
const float MOST_CHANGE = 48.0 / 255.0;
const float BEYOND = 0.1; // of the four nearest texels' range: how far past it

float lanczos2(float x)
{
    float a = x - 4.0;
    float b = x * a - a;
    return b * a * a;
}

// Weight, and weighted value, of the texel `off` away with the green value c.
vec2 tap(vec2 off, float c, float contrast, vec2 dir)
{
    float across = off.x * dir.y + off.y * dir.x;
    float x = dot(off, off) + across * across * (clamp(c * c * contrast, 0.0, 1.0) * 0.7 - 1.0);
    float w = lanczos2(x);
    return vec2(w, w * c);
}

// The green of the four texels that meet at a corner: lower left, lower right,
// upper right, upper left as xyzw, "lower" meaning the larger y.
vec4 green_at(vec2 corner, vec2 size)
{
    return sqrt(max(textureGather(scene, corner / size, 1), vec4(0.0)));
}

// The colour at a place in texels; `colour` is the plain stretch there.
vec3 enlarged(vec2 at, vec2 size, vec3 colour)
{
    vec2 base = floor(at - 0.5);
    vec2 part = at - 0.5 - base;
    vec4 left = green_at(base + vec2(0.0, 1.0), size);
    float vote = abs(left.z - left.y) + abs(colour.y - left.y) + abs(colour.y - left.z);
    if (vote <= EDGE_THRESHOLD) {
        return colour;
    }
    vec4 right = green_at(base + vec2(2.0, 1.0), size);
    vec2 above = green_at(base + vec2(1.0, 0.0), size).wz;
    vec2 below = green_at(base + vec2(1.0, 2.0), size).xy;

    float mean = (left.y + left.z + right.x + right.w) * 0.25;
    left -= mean;
    right -= mean;
    above -= mean;
    below -= mean;
    float sum = dot(abs(left) + abs(right), vec4(1.0)) + dot(abs(above) + abs(below), vec2(1.0));
    float contrast = 10.14185 / max(sum, 1.0 / 1024.0);
    contrast *= contrast;

    float a = right.x - left.z, b = right.w - left.y;
    vec2 dir = vec2(a + b, a - b);
    dir *= inversesqrt(dot(dir, dir) + 3.075740e-05);

    vec2 all = tap(part + vec2(0.0, 1.0), above.x, contrast, dir);
    all += tap(part + vec2(-1.0, 1.0), above.y, contrast, dir);
    all += tap(part + vec2(0.0, -2.0), below.x, contrast, dir);
    all += tap(part + vec2(-1.0, -2.0), below.y, contrast, dir);
    all += tap(part + vec2(1.0, -1.0), left.x, contrast, dir);
    all += tap(part + vec2(0.0, -1.0), left.y, contrast, dir);
    all += tap(part, left.z, contrast, dir);
    all += tap(part + vec2(1.0, 0.0), left.w, contrast, dir);
    all += tap(part + vec2(-1.0, -1.0), right.x, contrast, dir);
    all += tap(part + vec2(-2.0, -1.0), right.y, contrast, dir);
    all += tap(part + vec2(-2.0, 0.0), right.z, contrast, dir);
    all += tap(part + vec2(-1.0, 0.0), right.w, contrast, dir);

    float highest = max(max(left.y, left.z), max(right.x, right.w));
    float lowest = min(min(left.y, left.z), min(right.x, right.w));
    float past = BEYOND * (highest - lowest);
    float change = clamp(EDGE_SHARPNESS * all.y / all.x, lowest - past, highest + past) - (colour.y - mean);
    return clamp(colour + clamp(change, -MOST_CHANGE, MOST_CHANGE), 0.0, 1.0);
}

void main()
{
    vec2 size = vec2(textureSize(scene, 0));
    vec4 colour = texture(scene, place.xy);
    vec2 rate = max(abs(dFdx(place.xy)), abs(dFdy(place.xy))) * size; // texels a pixel
    vec2 at = place.xy * size;
    // The scene fills a corner of its texture, which is as large as the target:
    // it ends at rate * size, and no tap may come from beyond.
    bool rim = any(lessThan(at, vec2(2.0))) ||
               any(lessThan(abs(at - rate * size + 0.25), vec2(2.25)));
    bool enlarges = max(rate.x, rate.y) < 0.99 && min(rate.x, rate.y) > 0.3;
    if (enlarges && !rim) {
        vec3 c = enlarged(at, size, to_eye(colour.rgb));
        colour.rgb = c * c;
    }
    result = colour * tint;
}
