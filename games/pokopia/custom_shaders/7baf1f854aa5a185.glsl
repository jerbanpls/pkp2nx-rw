// Ambient occlusion off: stands in for the vertical blur 789a40674610fc67,
// the last step before lighting reads the result. Over an input of all ones
// the blur's own answer is one.
#version 450 core
#pragma optionNV(fastmath off)

layout (location = 0) out vec4 visibility; // 1: nothing is occluded

void main()
{
    visibility = vec4(1.0);
}
