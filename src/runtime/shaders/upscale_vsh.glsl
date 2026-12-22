#version 460
// The vertex shader of all the up*_fsh passes (src/runtime/nvn_upscale.c). A
// single triangle, twice as wide and as high as the viewport, covers it all. Where
// the picture goes is up to the scissor, and what a fragment shows to
// gl_FragCoord: whichever way up the window is, nothing changes here.

void main()
{
    // Vertices 0, 1, 2: (0, 0), (2, 0), (0, 2), then moved to clip space.
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
