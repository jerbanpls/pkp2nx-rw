// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the compiler of the output can do. These are the answers for uam and the runtime on the console; the
// optional host file replaces any of them by the question's name (an A/B pack is built that way).

using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

sealed partial class Accessor
{
    readonly JsonObject _host;

    bool Answer(bool otherwise, [CallerMemberName] string question = null) =>
        _host != null && _host[question] is JsonNode n ? (bool)n : otherwise;

    // Yes when the output is GLSL, which uam compiles

    // uam's nvc0 backend flushes denormal inputs of float comparisons in graphics stages.
    public bool QueryHostFlushesGraphicsCompareDenormals() => Answer(Glsl);

    // GLSL says that !(a < b) is true for a NaN. Mesa made a >= b of it, which is not; o2n-uam.patch ends that, so
    // the library can write the short form.
    public bool QueryHostNegatedFloatCompareIsUnordered() => Answer(Glsl);

    // uam's GLSL has no separate textures and samplers, but GL_ARB_bindless_texture; the runtime binds the
    // game's pools as deko3d's descriptor sets.
    public bool QueryHostBindlessPoolHandles() => Answer(Glsl);

    // The runtime's support buffer always has render scale 1 (nvn_dk.c).
    public bool QueryHostNeverScalesRenderTargets() => Answer(Glsl);

    // Choices of this translator

    // Short predicated blocks run before their branch (ConditionalHoist).
    public bool QueryHostConditionalHoist() => Answer(true);

    // Compute loops end after 2^20 rounds (GlslGenerator MaxLoopRounds): their bounds often come from storage
    // buffers, and one that reads differently than on the Switch 2 must not keep the GPU busy. The host file
    // sets it for every stage.
    public bool QueryHostLoopGuard() => Answer(_job.Stage == "cs");

    // Float temporaries without "precise", so uam may fuse and reassociate. Off; an A/B pack may ask for it
    // everywhere, or in pixel shaders only (vertex positions stay exact, so depth passes still match).
    public bool QueryHostReducedPrecision() =>
        Answer(false) || (Answer(false, "QueryHostReducedPrecisionFragment") && _job.Stage == "ps");

    // The runtime reaches raw global memory through a window binding (nvn_dk.c raw_stage): GLSL has no pointers.
    public bool QueryHostRawWindow() => true;

    // Off until a run on the console shows the Switch 1 GPU draws the result right:

    // A pass-through geometry shader written for uam's own pass-through mode ("#pragma o2n_gs_passthrough":
    // the hardware forwards each primitive, the shader writes only viewport mask and layer).
    public bool QueryHostGeometryShaderPassthroughPragma() => Answer(false);

    // Three 16-bit stores at c, c + 2 and c + 4 from one offset become a plain store and one atomic and/or
    // pair (GlobalToStorage), not three pairs.
    public bool QueryHostMergeU16Triples() => Answer(false);

    // Not in uam's GLSL front end

    // No NV_geometry_shader_passthrough: the library writes a plain geometry shader that copies every attribute
    // of each vertex, the same result when the draw sends the primitive the shader expects.
    public bool QueryHostSupportsGeometryShaderPassthrough() => Answer(false);

    // Image loads need a format qualifier, so every image gets one.
    public bool QueryHostSupportsImageLoadFormatted() => Answer(false);

    // textureGatherOffsets takes its four offsets as constants only (one offset may be a register).
    public bool QueryHostSupportsNonConstantTextureGatherOffsets() => Answer(false);

    public bool QueryHostSupportsShaderNonUniformIndexing() => Answer(false);

    // No EXT_texture_shadow_lod. The library then drops the LOD or bias of a 2D array or cube shadow lookup:
    // exact for an explicit LOD 0, outside pixel shaders, and for a shadow texture with one level.
    public bool QueryHostSupportsTextureShadowLod() => Answer(false);

    // Supported

    public bool QueryHostSupportsBgraFormat() => Answer(true);

    public bool QueryHostSupportsDepthClipControl() => Answer(true);

    public bool QueryHostSupportsFragmentShaderInterlock() => Answer(true);

    public bool QueryHostSupportsGeometryShader() => Answer(true);

    public bool QueryHostSupportsLayerVertexTessellation() => Answer(true);

    public bool QueryHostSupportsNonConstantTextureOffset() => Answer(true);

    public bool QueryHostSupportsScaledVertexFormats() => Answer(true);

    public bool QueryHostSupportsSeparateSampler() => Answer(true);

    public bool QueryHostSupportsShaderBallot() => Answer(true);

    public bool QueryHostSupportsShaderBarrierDivergence() => Answer(true);

    public bool QueryHostSupportsShaderFloat64() => Answer(true);

    public bool QueryHostSupportsSnormBufferTextureFormat() => Answer(true);

    public bool QueryHostSupportsTextureGatherOffsets() => Answer(true);

    public bool QueryHostSupportsTransformFeedback() => Answer(true);

    public bool QueryHostSupportsViewportIndexVertexTessellation() => Answer(true);

    public bool QueryHostSupportsViewportMask() => Answer(true);
}
