namespace Ryujinx.Graphics.Shader.Translation
{
    class HostCapabilities
    {
        public readonly bool MetalImageAtomics;
        public readonly bool ReducedPrecision;
        public readonly bool SupportsFragmentShaderInterlock;
        public readonly bool SupportsFragmentShaderOrderingIntel;
        public readonly bool SupportsGeometryShaderPassthrough;
        public readonly bool SupportsShaderBallot;
        public readonly bool SupportsShaderBarrierDivergence;
        public readonly bool SupportsShaderFloat64;
        public readonly bool SupportsShaderNonUniformIndexing;
        public readonly bool SupportsTextureShadowLod;
        public readonly bool SupportsViewportMask;

        // PKP2NX: what uam does not do as other compilers of GLSL. Each is explained at IGpuAccessor's question.
        public readonly bool NegatedFloatCompareIsUnordered;
        // The lengths by which the arrays for the game's pools are known; 0 if the host has separate textures and samplers.
        public readonly int BindlessPoolTextures;
        public readonly int BindlessPoolSamplers;
        public readonly bool LoopGuard;
        public readonly bool GeometryShaderPassthroughPragma;

        public HostCapabilities(
            bool reducedPrecision,
            bool supportsFragmentShaderInterlock,
            bool supportsFragmentShaderOrderingIntel,
            bool supportsGeometryShaderPassthrough,
            bool supportsShaderBallot,
            bool supportsShaderBarrierDivergence,
            bool supportsShaderFloat64,
            bool supportsShaderNonUniformIndexing,
            bool supportsTextureShadowLod,
            bool supportsViewportMask,
            bool metalImageAtomics,
            bool negatedFloatCompareIsUnordered = false,
            int bindlessPoolTextures = 0,
            int bindlessPoolSamplers = 0,
            bool loopGuard = false,
            bool geometryShaderPassthroughPragma = false)
        {
            LoopGuard = loopGuard;
            GeometryShaderPassthroughPragma = geometryShaderPassthroughPragma;
            BindlessPoolTextures = bindlessPoolTextures;
            BindlessPoolSamplers = bindlessPoolSamplers;
            NegatedFloatCompareIsUnordered = negatedFloatCompareIsUnordered;
            MetalImageAtomics = metalImageAtomics;
            ReducedPrecision = reducedPrecision;
            SupportsFragmentShaderInterlock = supportsFragmentShaderInterlock;
            SupportsFragmentShaderOrderingIntel = supportsFragmentShaderOrderingIntel;
            SupportsGeometryShaderPassthrough = supportsGeometryShaderPassthrough;
            SupportsShaderBallot = supportsShaderBallot;
            SupportsShaderBarrierDivergence = supportsShaderBarrierDivergence;
            SupportsShaderFloat64 = supportsShaderFloat64;
            SupportsShaderNonUniformIndexing = supportsShaderNonUniformIndexing;
            SupportsTextureShadowLod = supportsTextureShadowLod;
            SupportsViewportMask = supportsViewportMask;
        }
    }
}
