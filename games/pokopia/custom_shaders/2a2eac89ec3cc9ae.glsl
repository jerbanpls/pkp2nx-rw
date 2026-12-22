// Ambient occlusion off: stands in for the occlusion pass
// 45afc24df093ab72 (rows in patches/75-ambient-occlusion.ini) and answers
// "fully lit" for every pixel without reading anything.
#version 450 core
#pragma optionNV(fastmath off)

layout (location = 0) out vec4 visibility; // 1: nothing is occluded

void main()
{
    visibility = vec4(1.0);
}
