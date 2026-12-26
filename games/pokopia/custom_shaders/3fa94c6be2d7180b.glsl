// Stands in for the plain copy that brings a smaller picture up to the screen's
// size (97b3b56827e33df2; rows in patches/40-upscaling.ini): the plain stretch
// at a pixel and the four beside it, and on those five RCAS, the sharpening of
// AMD FidelityFX FSR 1 (MIT, notice in src/runtime/shaders/LICENSE-FSR1.txt).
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

vec3 read_at(vec2 at, vec2 size)
{
    return to_eye(textureLod(scene, at / size, 0.0).rgb);
}

// By FSR 1's cheap weights, on twice the usual scale.
float luma(vec3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

// The colour at a place in texels, `rate` texels from the next pixel's;
// `middle` is the plain stretch there. The result is the pixel with a share
// (`lobe`, never positive) of each of the four, scaled back to a sum of 1.
vec3 enlarged(vec2 at, vec2 size, vec2 rate, vec3 middle)
{
    vec3 up = read_at(at - vec2(0.0, rate.y), size);
    vec3 down = read_at(at + vec2(0.0, rate.y), size);
    vec3 left = read_at(at - vec2(rate.x, 0.0), size);
    vec3 right = read_at(at + vec2(rate.x, 0.0), size);

    // A pixel that stands out from all four is likely noise: down to half as much.
    vec4 around = vec4(luma(up), luma(left), luma(right), luma(down));
    float here = luma(middle);
    float most = max(max(max(around.x, around.y), max(around.z, around.w)), here);
    float least = min(min(min(around.x, around.y), min(around.z, around.w)), here);
    float stands_out = abs(dot(around, vec4(0.25)) - here);
    float trust = 1.0 - 0.5 * clamp(stands_out / max(most - least, 1.0 / 1024.0), 0.0, 1.0);

    // As far as no channel can leave 0 to 1, and never beyond 3/16.
    vec3 low = min(min(up, left), min(right, down));
    vec3 high = max(max(up, left), max(right, down));
    vec3 to_black = low / max(4.0 * high, vec3(1.0 / 1024.0));
    vec3 to_white = (1.0 - high) / min(4.0 * low - 4.0, vec3(-1.0 / 1024.0));
    vec3 room = max(-to_black, to_white);
    float lobe = max(-0.1875, min(max(room.r, max(room.g, room.b)), 0.0)) * trust;
    return clamp((lobe * (up + left + right + down) + middle) / (4.0 * lobe + 1.0), 0.0, 1.0);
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
        vec3 c = enlarged(at, size, rate, to_eye(colour.rgb));
        colour.rgb = c * c;
    }
    result = colour * tint;
}
