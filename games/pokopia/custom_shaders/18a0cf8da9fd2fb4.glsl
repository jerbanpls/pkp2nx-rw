// Stands in for the auto exposure's histogram pass 2118ab534fac88c6 (row in
// patches/76-exposure-histogram.ini). Result: identical bin counts. Cost:
// fewer contended atomics.
// One group of 8x8 threads handles a 16x16 tile, four pixels each. A pixel
// inside the measured area with a luminance above 0 falls into one of 64
// log2 bins. The replaced shader does a shared-memory atomic per pixel, and
// neighbouring pixels mostly share a bin, so a warp's lanes queue up on one
// word. Here the lanes of a warp that agree on a bin elect one, which adds
// their number at once. At the end thread n adds the tile's count of bin n
// to the frame's histogram, and skips a count of 0.
#version 450 core
#extension GL_ARB_gpu_shader_int64 : require // ballots are 64-bit masks
#extension GL_ARB_shader_ballot : require
#pragma optionNV(fastmath off)

layout (local_size_x = 8, local_size_y = 8) in;

layout (binding = 1, std140) uniform ExposureConstants
{
    precise vec4 constants[3];  // [2]: log scale, log offset, width, height
};

layout (binding = 0, std430) buffer FrameHistogram
{
    uint frame_bins[];
};

layout (binding = 0) uniform sampler2D scene;

shared uint tile_bins[64];

const uint NO_BIN = 64u;

// The bin of the pixel at (column, row), or NO_BIN when it does not count.
// Luminance below the smallest normal float is treated as 0.
uint bin_of(int column, int row, bool measured)
{
    if (!measured) {
        return NO_BIN;
    }
    precise vec3 rgb = texelFetch(scene, ivec2(column, row), 0).xyz;
    precise float luminance = fma(rgb.z, 0.0713300034, fma(rgb.x, 0.222014993, rgb.y * 0.706655025));
    if (!((abs(luminance) < 1.17549435E-38 ? 0.0 : luminance) > 0.0)) {
        return NO_BIN;
    }
    precise float scaled = clamp(fma(log2(luminance), constants[2].x, constants[2].y), 0.0, 1.0) * 63.0;
    return uint(max(trunc(scaled), 0.0));
}

// Counts the warp's bins in the tile. The loop condition comes from ballots,
// so all lanes go round it together, once per distinct bin.
void tally(uint mine)
{
    uint me = gl_SubGroupInvocationARB;
    uint waiting = unpackUint2x32(ballotARB(mine < NO_BIN)).x;
    while (waiting != 0u) {
        uint leader = uint(findLSB(waiting));
        uint chosen = readInvocationARB(mine, leader);
        uint agreeing = unpackUint2x32(ballotARB(mine == chosen)).x;
        if (me == leader) {
            atomicAdd(tile_bins[chosen], uint(bitCount(agreeing)));
        }
        waiting &= ~agreeing;
    }
}

void main()
{
    int thread = int(gl_LocalInvocationID.y) * 8 + int(gl_LocalInvocationID.x);
    tile_bins[thread] = 0u;
    uint width = uint(max(trunc(constants[2].z), 0.0));
    uint height = uint(max(trunc(constants[2].w), 0.0));
    // The thread's place in its 8x8 quarter: the index bits dealt in turn to
    // x and y. The other three quarters are 8 pixels on.
    int step_x = ((thread >> 4) & 1) * 4 + ((thread >> 2) & 1) * 2 + (thread & 1);
    int step_y = ((thread >> 5) & 1) * 4 + ((thread >> 3) & 1) * 2 + ((thread >> 1) & 1);
    int left = int(gl_WorkGroupID.x) * 16 + step_x, right = left + 8;
    int top = int(gl_WorkGroupID.y) * 16 + step_y, bottom = top + 8;
    bool left_in = uint(left) < width, right_in = uint(right) < width;
    bool top_in = uint(top) < height, bottom_in = uint(bottom) < height;
    // Every tile counter is zero before any lane adds to one.
    memoryBarrierShared();
    barrier();
    tally(bin_of(left, top, left_in && top_in));
    tally(bin_of(right, top, right_in && top_in));
    tally(bin_of(left, bottom, left_in && bottom_in));
    tally(bin_of(right, bottom, right_in && bottom_in));
    memoryBarrierShared(); // and every count is in before a total is read
    barrier();
    uint total = tile_bins[thread];
    if (total != 0u) {
        atomicAdd(frame_bins[thread], total);
    }
}
