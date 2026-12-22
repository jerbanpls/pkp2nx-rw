// Ambient occlusion off: stands in for the horizontal blur
// 85446a6753300fc8. That blur divides a weighted sum by the sum of the same
// weights, so over an input of all ones its result is one.
#version 450 core
#pragma optionNV(fastmath off)

layout (location = 0) out vec4 visibility; // 1: nothing is occluded

void main()
{
    visibility = vec4(1.0);
}
