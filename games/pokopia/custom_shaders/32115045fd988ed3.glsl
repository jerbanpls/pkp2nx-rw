// Ambient occlusion off: stands in for 8193fa6e48428f54, the game's other
// build of the occlusion pass. A replacement module is tied to the bindings
// of the shader it replaces, so each build has its own file.
#version 450 core
#pragma optionNV(fastmath off)

layout (location = 0) out vec4 visibility; // 1: nothing is occluded

void main()
{
    visibility = vec4(1.0);
}
