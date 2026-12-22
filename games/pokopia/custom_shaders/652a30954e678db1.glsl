// Ambient occlusion off: stands in for 6ffac9cb6b9e8f53, the game's other
// build of the horizontal blur; writes what that blur gives over all ones.
#version 450 core
#pragma optionNV(fastmath off)

layout (location = 0) out vec4 visibility; // 1: nothing is occluded

void main()
{
    visibility = vec4(1.0);
}
