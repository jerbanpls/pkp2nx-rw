using Ryujinx.Graphics.Shader.CodeGen;
using System;

namespace Ryujinx.Graphics.Shader
{
    /// <summary>
    /// GPU state access interface.
    /// </summary>
    public interface IGpuAccessor : ILogger
    {
        // Fixed VS capture ABI used by the offline Metal geometry path.
        bool QueryGeometryInputFixed() => false;

        // nxnative: whether a geometry shader's layer is relative to the viewport (NV_viewport_array2
        // viewport_relative): a primitive sent to viewport i goes to layer gl_Layer + i. The shader code does not
        // say it (the NVN2 control section does).
        bool QueryGeometryLayerViewportRelative() => false;

        // nxnative: the generic attributes (bit = location) a pass-through geometry shader translated without its next
        // stage forwards; -1: all of them. The hardware forwards what the program's stages link; offline that is not
        // known.
        int QueryGeometryPassthroughMask() => -1;

        /// <summary>
        /// Reads data from the constant buffer 1.
        /// </summary>
        /// <param name="offset">Offset in bytes to read from</param>
        /// <returns>Value at the given offset</returns>
        uint ConstantBuffer1Read(int offset)
        {
            return 0;
        }

        /// <summary>
        /// Size in bytes of the constant buffer 1 data the host knows (an Ampere jump table ends there at the latest).
        /// </summary>
        int QueryConstantBuffer1Size()
        {
            return 0;
        }

        /// <summary>
        /// NVN2 (Switch 2) compute shaders: the counts of the shader's own driver constant layout in c[0] (uniform buffer entries, storage buffer entries, texture
        /// handles), its size and the bytes of its push constants, from the control section; null for other shaders.
        /// </summary>
        int[] QueryAmpereComputeC0Layout()
        {
            return null;
        }

        /// <summary>
        /// PKP2NX: a compute shader finds its uniform buffers through a table of addresses in c[0], so each would become a storage buffer. A Switch
        /// 1 stage has few of those; when a shader asks for too many, its job says so, and what it loads through the table comes from constant
        /// buffers instead. They are numbered from NxFirstUniformSlot on.
        /// </summary>
        bool QueryComputeUniformTableAsConstant()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: what to do with an address that belongs to no known buffer. GLSL has no pointers, but the host can bind a large piece of the
        /// game's memory as a last storage buffer, the window. If it does, such loads and stores go there; the host's table of buffers then also
        /// has the distance from an address to its place in the window (GlobalToStorage).
        /// </summary>
        bool QueryHostRawWindow()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether the game binds a linear texture, which has a single layer, where the shader samples an array at this handle. A Switch 2
        /// never leaves the last layer there is. The Switch 1 would read the memory behind the texture, so the shader asks for layer 0.
        /// </summary>
        bool QueryTextureClampLayer(int handle)
        {
            return false;
        }

        /// <summary>
        /// NVN2 (Switch 2) graphics stages: the stage's own constant bank, c[25 + stage index], which holds the buffer entries the game pushes into graphics push block
        /// 1 + stage index; the translator maps it onto that block of c[24] (AStageBlock). -1 for other shaders.
        /// </summary>
        int QueryAmpereStageBank()
        {
            return -1;
        }

        /// <summary>
        /// NVN2 (Switch 2) task and mesh shaders, translated as compute: the byte offsets in shared memory of the stage memory the build reads back (dmsh_meshstage.py): the
        /// workgroup's number, the stage input (a task's payload), the outputs (a payload, or a mesh shader's attributes) and a mesh shader's primitive bytes; null for other shaders.
        /// </summary>
        int[] QueryAmpereStageMemory()
        {
            return null;
        }

        /// <summary>
        /// Gets a span of the specified memory location, containing shader code.
        /// </summary>
        /// <param name="address">GPU virtual address of the data</param>
        /// <param name="minimumSize">Minimum size that the returned span may have</param>
        /// <returns>Span of the memory location</returns>
        ReadOnlySpan<ulong> GetCode(ulong address, int minimumSize);

        /// <summary>
        /// Gets the binding number of a constant buffer.
        /// </summary>
        /// <param name="index">Constant buffer index</param>
        /// <returns>Binding number</returns>
        SetBindingPair CreateConstantBufferBinding(int index);

        /// <summary>
        /// Gets the binding number of an image.
        /// </summary>
        /// <param name="count">For array of images, the number of elements of the array, otherwise it should be 1</param>
        /// <param name="isBuffer">Indicates if the image is a buffer image</param>
        /// <returns>Binding number</returns>
        SetBindingPair CreateImageBinding(int count, bool isBuffer);

        /// <summary>
        /// Gets the binding number of a storage buffer.
        /// </summary>
        /// <param name="index">Storage buffer index</param>
        /// <returns>Binding number</returns>
        SetBindingPair CreateStorageBufferBinding(int index);

        /// <summary>
        /// Gets the binding number of a texture.
        /// </summary>
        /// <param name="count">For array of textures, the number of elements of the array, otherwise it should be 1</param>
        /// <param name="isBuffer">Indicates if the texture is a buffer texture</param>
        /// <returns>Binding number</returns>
        SetBindingPair CreateTextureBinding(int count, bool isBuffer);

        /// <summary>
        /// Gets the set index for an additional set, or -1 if there's no extra set available.
        /// </summary>
        /// <returns>Extra set index, or -1 if not available</returns>
        int CreateExtraSet()
        {
            return -1;
        }

        /// <summary>
        /// Queries Local Size X for compute shaders.
        /// </summary>
        /// <returns>Local Size X</returns>
        int QueryComputeLocalSizeX()
        {
            return 1;
        }

        /// <summary>
        /// Queries Local Size Y for compute shaders.
        /// </summary>
        /// <returns>Local Size Y</returns>
        int QueryComputeLocalSizeY()
        {
            return 1;
        }

        /// <summary>
        /// Queries Local Size Z for compute shaders.
        /// </summary>
        /// <returns>Local Size Z</returns>
        int QueryComputeLocalSizeZ()
        {
            return 1;
        }

        /// <summary>
        /// Queries Local Memory size in bytes for compute shaders.
        /// </summary>
        /// <returns>Local Memory size in bytes</returns>
        int QueryComputeLocalMemorySize()
        {
            return 0x1000;
        }

        /// <summary>
        /// Queries Shared Memory size in bytes for compute shaders.
        /// </summary>
        /// <returns>Shared Memory size in bytes</returns>
        int QueryComputeSharedMemorySize()
        {
            return 0xc000;
        }

        /// <summary>
        /// Queries Constant Buffer usage information.
        /// </summary>
        /// <returns>A mask where each bit set indicates a bound constant buffer</returns>
        uint QueryConstantBufferUse()
        {
            return 0;
        }

        /// <summary>
        /// Queries specialized GPU graphics state that the shader depends on.
        /// </summary>
        /// <returns>GPU graphics state</returns>
        GpuGraphicsState QueryGraphicsState()
        {
            return new GpuGraphicsState(
                false,
                InputTopology.Points,
                false,
                TessPatchType.Triangles,
                TessSpacing.EqualSpacing,
                false,
                false,
                false,
                false,
                false,
                1f,
                AlphaTestOp.Always,
                0f,
                default,
                true,
                default,
                false,
                false,
                false,
                false);
        }

        /// <summary>
        /// Queries whenever the current draw has written the base vertex and base instance into Constant Buffer 0.
        /// </summary>
        /// <returns>True if the shader translator can assume that the constant buffer contains the base IDs, false otherwise</returns>
        bool QueryHasConstantBufferDrawParameters()
        {
            return false;
        }

        /// <summary>
        /// Queries whenever the current draw uses unaligned storage buffer addresses.
        /// </summary>
        /// <returns>True if any storage buffer address is not aligned to 16 bytes, false otherwise</returns>
        bool QueryHasUnalignedStorageBuffer()
        {
            return false;
        }

        /// <summary>
        /// Queries host's gather operation precision bits for biasing their coordinates. Zero means no bias.
        /// </summary>
        /// <returns>Bits of gather operation precision to use for coordinate bias</returns>
        int QueryHostGatherBiasPrecision()
        {
            return 0;
        }

        /// <summary>
        /// PKP2NX: whether float comparisons outside compute shaders take tiny (denormal) numbers for zero without being told. In uam they do:
        /// Mesa's nvc0 code generator, in NVC0LegalizeSSA::handleFTZ, sets that bit on every 32-bit float instruction it knows of except in compute
        /// programs. The translator then writes no flush in front of them.
        /// </summary>
        /// <returns>True if such a comparison needs no flush in the source</returns>
        bool QueryHostFlushesGraphicsCompareDenormals()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether the GLSL compiler takes !(a &lt; b) at its word, true as soon as one side is not a number, and does the same with a !=
        /// b. "Greater, equal or not a number" is a single comparison then. Without that promise it is spelled out with isnan, and Mesa makes a
        /// branch of each. The plain uam rewrites the negation to a &gt;= b, which a NaN fails; o2n-uam.patch stops that.
        /// </summary>
        /// <returns>True if the short form means the same</returns>
        bool QueryHostNegatedFloatCompareIsUnordered()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether textures out of the game's pools are named by a handle, the texture's number in bits 0 to 19 and the sampler's above. It
        /// needs GL_ARB_bindless_texture, and a host that gives the game's own pools to the GPU, so that the numbers still fit. Otherwise the
        /// shader has an array of textures and one of samplers, which is Vulkan's GLSL and not uam's.
        /// </summary>
        /// <returns>True if the shader is to build handles</returns>
        bool QueryHostBindlessPoolHandles()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether the game is always drawn at its own size. Ryujinx can draw at a multiple, and its shaders look the factor up and correct
        /// pixel positions, texel positions and texture sizes with it. A compiler cannot see that the factor is always 1 and keeps all of it, so
        /// with this answer it is left out.
        /// </summary>
        /// <returns>True if there is no factor to correct for</returns>
        bool QueryHostNeverScalesRenderTargets()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether the ConditionalHoist pass runs, which does a few cheap instructions always instead of branching around them. A shader
        /// can come out worse for it. This is the switch to build it both ways and keep the better one.
        /// </summary>
        /// <returns>True to run it</returns>
        bool QueryHostConditionalHoist()
        {
            return true;
        }

        /// <summary>
        /// PKP2NX: whether loops count their rounds and leave after GlslGenerator's MaxLoopRounds. The end of a loop can hang on a value in memory;
        /// if the host has something else there, the loop might never end, and the GPU with it.
        /// </summary>
        /// <returns>True to count</returns>
        bool QueryHostLoopGuard()
        {
            return false;
        }

        /// <summary>
        /// Queries host about whether to reduce precision to improve performance.
        /// </summary>
        /// <returns>True if precision is limited to vertex position, false otherwise</returns>
        bool QueryHostReducedPrecision()
        {
            return false;
        }

        /// <summary>
        /// Queries host about the presence of the FrontFacing built-in variable bug.
        /// </summary>
        /// <returns>True if the bug is present on the host device used, false otherwise</returns>
        bool QueryHostHasFrontFacingBug()
        {
            return false;
        }

        /// <summary>
        /// Queries host about the presence of the vector indexing bug.
        /// </summary>
        /// <returns>True if the bug is present on the host device used, false otherwise</returns>
        bool QueryHostHasVectorIndexingBug()
        {
            return false;
        }

        /// <summary>
        /// Queries host storage buffer alignment required.
        /// </summary>
        /// <returns>Host storage buffer alignment in bytes</returns>
        int QueryHostStorageBufferOffsetAlignment()
        {
            return 16;
        }

        /// <summary>
        /// Queries host shader subgroup size.
        /// </summary>
        /// <returns>Host shader subgroup size in invocations</returns>
        int QueryHostSubgroupSize()
        {
            return 32;
        }

        /// <summary>
        /// Queries host support for texture formats with BGRA component order (such as BGRA8).
        /// </summary>
        /// <returns>True if BGRA formats are supported, false otherwise</returns>
        bool QueryHostSupportsBgraFormat()
        {
            return true;
        }

        /// <summary>
        /// Queries host support for fragment shader ordering critical sections on the shader code.
        /// </summary>
        /// <returns>True if fragment shader interlock is supported, false otherwise</returns>
        bool QueryHostSupportsFragmentShaderInterlock()
        {
            return true;
        }

        /// <summary>
        /// Queries host support for fragment shader ordering scoped critical sections on the shader code.
        /// </summary>
        /// <returns>True if fragment shader ordering is supported, false otherwise</returns>
        bool QueryHostSupportsFragmentShaderOrderingIntel()
        {
            return false;
        }

        /// <summary>
        /// Queries host GPU geometry shader support.
        /// </summary>
        /// <returns>True if the GPU and driver supports geometry shaders, false otherwise</returns>
        bool QueryHostSupportsGeometryShader()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU geometry shader passthrough support.
        /// </summary>
        /// <returns>True if the GPU and driver supports geometry shader passthrough, false otherwise</returns>
        bool QueryHostSupportsGeometryShaderPassthrough()
        {
            return true;
        }

        /// <summary>
        /// PKP2NX: whether the compiler knows "#pragma o2n_gs_passthrough", as uam does with our patch. A geometry shader with that line passes its
        /// primitive on as it came: it only writes what counts for the whole primitive, a layer or a viewport mask, and the GPU brings the vertices
        /// along by itself. If neither this nor NV_geometry_shader_passthrough is there, the shader has to copy every attribute of every vertex.
        /// </summary>
        /// <returns>True if the pragma may be used</returns>
        bool QueryHostGeometryShaderPassthroughPragma()
        {
            return false;
        }

        /// <summary>
        /// PKP2NX: whether three 16-bit stores next to each other become one call. That is how a shader that throws away hidden triangles writes
        /// the index list of those that stay. GLSL can only store whole words, so a half word costs two atomics, one to clear it and one to fill
        /// it. But three half words always hold one whole word: it is stored plainly, and only the half word before or behind it needs the atomics.
        /// </summary>
        /// <returns>True to look for them and join them</returns>
        bool QueryHostMergeU16Triples()
        {
            return false;
        }

        /// <summary>
        /// Queries host support for readable images without a explicit format declaration on the shader.
        /// </summary>
        /// <returns>True if formatted image load is supported, false otherwise</returns>
        bool QueryHostSupportsImageLoadFormatted()
        {
            return true;
        }

        /// <summary>
        /// Queries host support for writes to the layer from vertex or tessellation shader stages.
        /// </summary>
        /// <returns>True if writes to the layer from vertex or tessellation are supported, false otherwise</returns>
        bool QueryHostSupportsLayerVertexTessellation()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU non-constant texture offset support.
        /// </summary>
        /// <returns>True if the GPU and driver supports non-constant texture offsets, false otherwise</returns>
        bool QueryHostSupportsNonConstantTextureOffset()
        {
            return true;
        }

        /// <summary>
        /// Queries host support for per-texel gather offsets (four of them) that are not constants.
        /// </summary>
        /// <returns>True if the host takes them from registers, false if only constant ones (GLSL's textureGatherOffsets)</returns>
        bool QueryHostSupportsNonConstantTextureGatherOffsets()
        {
            return QueryHostSupportsNonConstantTextureOffset();
        }

        /// <summary>
        /// Queries host support scaled vertex formats, where a integer value is converted to floating-point.
        /// </summary>
        /// <returns>True if the host support scaled vertex formats, false otherwise</returns>
        bool QueryHostSupportsScaledVertexFormats()
        {
            return true;
        }

        /// <summary>
        /// Queries host API support for separate textures and samplers.
        /// </summary>
        /// <returns>True if the API supports samplers and textures to be combined on the shader, false otherwise</returns>
        bool QueryHostSupportsSeparateSampler()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU shader ballot support.
        /// </summary>
        /// <returns>True if the GPU and driver supports shader ballot, false otherwise</returns>
        bool QueryHostSupportsShaderBallot()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU shader support for barrier instructions on divergent control flow paths.
        /// </summary>
        /// <returns>True if the GPU supports barriers on divergent control flow paths, false otherwise</returns>
        bool QueryHostSupportsShaderBarrierDivergence()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU support for 64-bit floating point (double precision) operations on the shader.
        /// </summary>
        /// <returns>True if the GPU and driver supports double operations, false otherwise</returns>
        bool QueryHostSupportsShaderFloat64()
        {
            return true;
        }
        bool QueryHostSupportsShaderNonUniformIndexing()
        {
            return false;
        }

        /// <summary>
        /// Queries host GPU support for signed normalized buffer texture formats.
        /// </summary>
        /// <returns>True if the GPU and driver supports the formats, false otherwise</returns>
        bool QueryHostSupportsSnormBufferTextureFormat()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU texture gather with multiple offsets support.
        /// </summary>
        /// <returns>True if the GPU and driver supports texture gather offsets, false otherwise</returns>
        bool QueryHostSupportsTextureGatherOffsets()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU texture shadow LOD support.
        /// </summary>
        /// <returns>True if the GPU and driver supports texture shadow LOD, false otherwise</returns>
        bool QueryHostSupportsTextureShadowLod()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU transform feedback support.
        /// </summary>
        /// <returns>True if the GPU and driver supports transform feedback, false otherwise</returns>
        bool QueryHostSupportsTransformFeedback()
        {
            return true;
        }

        /// <summary>
        /// Queries host support for writes to the viewport index from vertex or tessellation shader stages.
        /// </summary>
        /// <returns>True if writes to the viewport index from vertex or tessellation are supported, false otherwise</returns>
        bool QueryHostSupportsViewportIndexVertexTessellation()
        {
            return true;
        }

        /// <summary>
        /// Queries host GPU shader viewport mask output support.
        /// </summary>
        /// <returns>True if the GPU and driver supports shader viewport mask output, false otherwise</returns>
        bool QueryHostSupportsViewportMask()
        {
            return true;
        }

        /// <summary>
        /// Queries whether the host supports depth clip control.
        /// </summary>
        /// <returns>True if the GPU and driver supports depth clip control, false otherwise</returns>
        bool QueryHostSupportsDepthClipControl()
        {
            return true;
        }

        /// <summary>
        /// Gets the maximum number of samplers that the bound texture pool may have.
        /// </summary>
        /// <returns>Maximum amount of samplers that the pool may have</returns>
        int QuerySamplerArrayLengthFromPool();

        /// <summary>
        /// Queries sampler type information.
        /// </summary>
        /// <param name="handle">Texture handle</param>
        /// <param name="cbufSlot">Constant buffer slot for the texture handle</param>
        /// <returns>The sampler type value for the given handle</returns>
        SamplerType QuerySamplerType(int handle, int cbufSlot = -1)
        {
            return SamplerType.Texture2D;
        }

        /// <summary>
        /// Gets the size in bytes of a bound constant buffer for the current shader stage.
        /// </summary>
        /// <param name="slot">The number of the constant buffer to get the size from</param>
        /// <returns>Size in bytes</returns>
        int QueryTextureArrayLengthFromBuffer(int slot);

        /// <summary>
        /// Gets the maximum number of textures that the bound texture pool may have.
        /// </summary>
        /// <returns>Maximum amount of textures that the pool may have</returns>
        int QueryTextureArrayLengthFromPool();

        /// <summary>
        /// Queries texture coordinate normalization information.
        /// </summary>
        /// <param name="handle">Texture handle</param>
        /// <param name="cbufSlot">Constant buffer slot for the texture handle</param>
        /// <returns>True if the coordinates are normalized, false otherwise</returns>
        bool QueryTextureCoordNormalized(int handle, int cbufSlot = -1)
        {
            return true;
        }

        /// <summary>
        /// Queries texture format information, for shaders using image load or store.
        /// </summary>
        /// <remarks>
        /// This only returns non-compressed color formats.
        /// If the format of the texture is a compressed, depth or unsupported format, then a default value is returned.
        /// </remarks>
        /// <param name="handle">Texture handle</param>
        /// <param name="cbufSlot">Constant buffer slot for the texture handle</param>
        /// <returns>Color format of the non-compressed texture</returns>
        TextureFormat QueryTextureFormat(int handle, int cbufSlot = -1)
        {
            return TextureFormat.R8G8B8A8Unorm;
        }

        /// <summary>
        /// Queries transform feedback enable state.
        /// </summary>
        /// <returns>True if the shader uses transform feedback, false otherwise</returns>
        bool QueryTransformFeedbackEnabled()
        {
            return false;
        }

        /// <summary>
        /// Queries the varying locations that should be written to the transform feedback buffer.
        /// </summary>
        /// <param name="bufferIndex">Index of the transform feedback buffer</param>
        /// <returns>Varying locations for the specified buffer</returns>
        ReadOnlySpan<byte> QueryTransformFeedbackVaryingLocations(int bufferIndex)
        {
            return ReadOnlySpan<byte>.Empty;
        }

        /// <summary>
        /// Queries the stride (in bytes) of the per vertex data written into the transform feedback buffer.
        /// </summary>
        /// <param name="bufferIndex">Index of the transform feedback buffer</param>
        /// <returns>Stride for the specified buffer</returns>
        int QueryTransformFeedbackStride(int bufferIndex)
        {
            return 0;
        }

        /// <summary>
        /// Registers a texture used by the shader.
        /// </summary>
        /// <param name="handle">Texture handle word offset</param>
        /// <param name="cbufSlot">Constant buffer slot where the texture handle is located</param>
        void RegisterTexture(int handle, int cbufSlot)
        {
            // Only useful when recording information for a disk shader cache.
        }
    }
}
