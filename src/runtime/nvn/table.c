/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- calls that do nothing here -------------------------------------------------------------------
 *
 * NVN2 calls for things the Switch 1 GPU does not have, or of which not even
 * the prototype is known. Each writes one line and returns NVN's failure
 * (FALSE, NULL, 0, 0.0f): 0 in both x0 and v0. As none reads an argument, a
 * wrong guess at its prototype does no harm. For most of these features
 * nvnDeviceGetInteger tells the game that there is no support.
 *
 * The lists make both the functions and their lines in the table below:
 * X(NVN name, what the log says). */

#define NO_RT "this GPU cannot trace rays"
#define LIST_RT(X)                                                                                 \
    X(nvnCommandBufferBindAccelerationStructure, NO_RT)                                            \
    X(nvnCommandBufferBindAccelerationStructures, NO_RT)                                           \
    X(nvnCommandBufferBindAccelerationStructuresDeferred, NO_RT)                                   \
    X(nvnCommandBufferBuildAccelerationStructures, NO_RT)                                          \
    X(nvnCommandBufferCompactAccelerationStructure, NO_RT)                                         \
    X(nvnCommandBufferCopyAccelerationStructure, NO_RT) X(nvnCommandBufferDispatchRays, NO_RT)     \
    X(nvnCommandBufferDispatchRaysIndirect, NO_RT)                                                 \
    X(nvnCommandBufferGetAccelerationStructureVisualizationData, NO_RT)                            \
    X(nvnCommandBufferRelocateAccelerationStructure, NO_RT)                                        \
    X(nvnDeviceCalculateAccelerationStructureMemoryRequirements, NO_RT)                            \
    X(nvnDeviceCompactAccelerationStructure, NO_RT) X(nvnDeviceCopyAccelerationStructure, NO_RT)   \
    X(nvnDeviceRelocateAccelerationStructure, NO_RT)                                               \
    X(nvnProgramBuilderGetMaxCallableRecursionDepth, NO_RT)                                        \
    X(nvnProgramBuilderGetMaxTraceRecursionDepth, NO_RT)                                           \
    X(nvnProgramBuilderGetProgramRayTracingFlags, NO_RT)                                           \
    X(nvnProgramBuilderGetRayTracingModuleCount, NO_RT)                                            \
    X(nvnProgramBuilderGetRayTracingModuleData, NO_RT)                                             \
    X(nvnProgramBuilderSetMaxCallableRecursionDepth, NO_RT)                                        \
    X(nvnProgramBuilderSetMaxTraceRecursionDepth, NO_RT)                                           \
    X(nvnProgramBuilderSetProgramRayTracingFlags, NO_RT)                                           \
    X(nvnProgramBuilderSetRayTracingModules, NO_RT) X(nvnProgramGetShaderGroupHandle, NO_RT)       \
    X(nvnQueueGetTotalRayTracingMemoryUsed, NO_RT)
#define NO_MESH "this GPU cannot run mesh shaders"
#define LIST_MESH(X)                                                                               \
    X(nvnCommandBufferDrawMeshTasks, NO_MESH) X(nvnCommandBufferDrawMeshTasks3D, NO_MESH)          \
    X(nvnCommandBufferDrawMeshTasks3DIndirect, NO_MESH)                                            \
    X(nvnCommandBufferDrawMeshTasksIndirect, NO_MESH)                                              \
    X(nvnCommandBufferMultiDrawMeshTasks3DIndirect, NO_MESH)                                       \
    X(nvnCommandBufferMultiDrawMeshTasks3DIndirectCount, NO_MESH)                                  \
    X(nvnCommandBufferMultiDrawMeshTasksIndirect, NO_MESH)                                         \
    X(nvnCommandBufferMultiDrawMeshTasksIndirectCount, NO_MESH)
#define NO_DLSS "no DLSS on the Switch 1 GPU"
#define LIST_DLSS(X)                                                                               \
    X(nvnDlssNetworkBuilderGetDevice, NO_DLSS) X(nvnDlssNetworkBuilderGetFlags, NO_DLSS)           \
    X(nvnDlssNetworkBuilderGetMaxEvaluationEntries, NO_DLSS)                                       \
    X(nvnDlssNetworkBuilderGetMemory, NO_DLSS) X(nvnDlssNetworkBuilderGetMemorySize, NO_DLSS)      \
    X(nvnDlssNetworkBuilderGetMethod, NO_DLSS)                                                     \
    X(nvnDlssNetworkBuilderGetOutputResolution, NO_DLSS)                                           \
    X(nvnDlssNetworkBuilderGetPreset, NO_DLSS) X(nvnDlssNetworkBuilderGetTextureIDs, NO_DLSS)      \
    X(nvnDlssNetworkBuilderGetTexturePool, NO_DLSS)                                                \
    X(nvnDlssParametersGetBiasCurrentColorSubrectangleBase, NO_DLSS)                               \
    X(nvnDlssParametersGetDepthSubrectangleBase, NO_DLSS)                                          \
    X(nvnDlssParametersGetEvaluationIndex, NO_DLSS) X(nvnDlssParametersGetHistoryReset, NO_DLSS)   \
    X(nvnDlssParametersGetInputColorSubrectangleBase, NO_DLSS)                                     \
    X(nvnDlssParametersGetInputSubrectangleSize, NO_DLSS)                                          \
    X(nvnDlssParametersGetJitterOffset, NO_DLSS)                                                   \
    X(nvnDlssParametersGetMotionVectorScale, NO_DLSS)                                              \
    X(nvnDlssParametersGetMotionVectorSubrectangleBase, NO_DLSS)                                   \
    X(nvnDlssParametersGetOutputSubrectangleBase, NO_DLSS)                                         \
    X(nvnDlssParametersGetPreExposure, NO_DLSS)
#define NO_TILES "this GPU has neither dirty tile maps nor colour reduction"
#define LIST_TILES(X)                                                                              \
    X(nvnCommandBufferComputeDirtyTileMap, NO_TILES)                                               \
    X(nvnCommandBufferComputeDirtyTileMapEx, NO_TILES)                                             \
    X(nvnCommandBufferOverrideSubtileSize, NO_TILES)                                               \
    X(nvnCommandBufferSetColorReductionEnable, NO_TILES)                                           \
    X(nvnCommandBufferSetColorReductionThresholds, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersGetConstantColorTable, NO_TILES)                                    \
    X(nvnDirtyTileMapParametersGetDepthStencilMask, NO_TILES)                                      \
    X(nvnDirtyTileMapParametersGetExpandFootprint, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersGetInputs, NO_TILES)                                                \
    X(nvnDirtyTileMapParametersGetOutputs, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersGetTexture, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersSetConstantColorTable, NO_TILES)                                    \
    X(nvnDirtyTileMapParametersSetDefaults, NO_TILES)                                              \
    X(nvnDirtyTileMapParametersSetDepthStencilMask, NO_TILES)                                      \
    X(nvnDirtyTileMapParametersSetExpandFootprint, NO_TILES)                                       \
    X(nvnDirtyTileMapParametersSetInputs, NO_TILES)                                                \
    X(nvnDirtyTileMapParametersSetOutputs, NO_TILES)                                               \
    X(nvnDirtyTileMapParametersSetTexture, NO_TILES) X(nvnProgramGetSubtileSize, NO_TILES)
#define NO_RATE "this GPU shades at one rate only"
#define LIST_RATE(X)                                                                               \
    X(nvnCommandBufferBindShadingRateImage, NO_RATE)                                               \
    X(nvnCommandBufferSetShadingRatePaletteMode, NO_RATE)                                          \
    X(nvnCommandBufferShadingRateImagePalette, NO_RATE)
#define NO_HDR "the picture is SDR, there is no HDR to set"
#define LIST_HDR(X)                                                                                \
    X(nvnWindowBuilderGetHdrContentMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderGetHdrDisplayMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderSetHdrContentMetadata, NO_HDR)                                               \
    X(nvnWindowBuilderSetHdrDisplayMetadata, NO_HDR) X(nvnWindowGetHdrContentMetadata, NO_HDR)     \
    X(nvnWindowGetHdrDisplayMetadata, NO_HDR) X(nvnWindowSetHdrContentMetadata, NO_HDR)            \
    X(nvnWindowSetHdrDisplayMetadata, NO_HDR)
#define NO_GPUCMD "commands made by the GPU and device messages do not exist here"
#define LIST_GPUCMD(X)                                                                             \
    X(nvnCommandBufferBeginDeviceCommands, NO_GPUCMD)                                              \
    X(nvnCommandBufferBindDeviceMessageBuffer, NO_GPUCMD)                                          \
    X(nvnCommandBufferBindDeviceMessageBufferDeferred, NO_GPUCMD)                                  \
    X(nvnCommandBufferEndDeviceCommands, NO_GPUCMD)                                                \
    X(nvnCommandBufferResetDeviceMessageBuffer, NO_GPUCMD)                                         \
    X(nvnCommandBufferResetDeviceMessageBufferDeferred, NO_GPUCMD)                                 \
    X(nvnCommandBufferSubmitDeviceCommands, NO_GPUCMD)                                             \
    X(nvnDeviceCommandBufferGetHandle, NO_GPUCMD)                                                  \
    X(nvnDeviceCommandBufferSetCommandMemorySize, NO_GPUCMD)                                       \
    X(nvnDeviceCommandBufferSetComputeMemorySize, NO_GPUCMD)                                       \
    X(nvnDeviceCommandBufferSetDefaults, NO_GPUCMD) X(nvnDeviceCommandBufferSetDevice, NO_GPUCMD)  \
    X(nvnDeviceCommandBufferSetStorage, NO_GPUCMD)                                                 \
    X(nvnDeviceGetCommandHandleMemorySize, NO_GPUCMD)                                              \
    X(nvnDeviceMessageBufferBeginMessages, NO_GPUCMD)                                              \
    X(nvnDeviceMessageBufferEndMessages, NO_GPUCMD)                                                \
    X(nvnDeviceMessageBufferGetNextMessage, NO_GPUCMD) X(nvnDeviceMessageBufferReset, NO_GPUCMD)   \
    X(nvnDeviceMessageBufferSetDefaults, NO_GPUCMD) X(nvnDeviceMessageBufferSetDevice, NO_GPUCMD)  \
    X(nvnDeviceMessageBufferSetStorage, NO_GPUCMD)                                                 \
    X(nvnProgramGetDeviceComputeMemorySize, NO_GPUCMD)
#define NO_GL "no OpenGL interop here"
#define LIST_GL(X)                                                                                 \
    X(nvnSyncCreateGLSync, NO_GL) X(nvnSyncInitializeFromFencedGLSync, NO_GL)
#define NO_SUBR "shader subroutines do not exist here"
#define LIST_SUBR(X)                                                                               \
    X(nvnProgramBuilderGetSubroutineLinkage, NO_SUBR)                                              \
    X(nvnProgramBuilderGetSubroutineLinkageCount, NO_SUBR)                                         \
    X(nvnProgramBuilderSetSubroutineLinkage, NO_SUBR)
#define NO_UNKNOWN "a call of the Switch 2 with arguments nobody has worked out"
#define LIST_UNKNOWN(X)                                                                            \
    X(nvnCommandBufferEnableExclusiveScissor, NO_UNKNOWN)                                          \
    X(nvnCommandBufferSetConservativeRasterMode, NO_UNKNOWN)                                       \
    X(nvnCommandBufferSetExclusiveScissor, NO_UNKNOWN)                                             \
    X(nvnCommandBufferSetExclusiveScissors, NO_UNKNOWN)                                            \
    X(nvnCommandBufferSetFloatBlendClamp, NO_UNKNOWN)                                              \
    X(nvnCommandBufferSetRepresentativeFragmentTest, NO_UNKNOWN)                                   \
    X(nvnCommandBufferSetZCullZF32CompressionEnable, NO_UNKNOWN)                                   \
    X(nvnDeviceGetUniformBufferHandle, NO_UNKNOWN)                                                 \
    X(nvnDeviceRegisterFastClearColoriIndex, NO_UNKNOWN)                                           \
    X(nvnDeviceRegisterFastClearColorIndex, NO_UNKNOWN)                                            \
    X(nvnDeviceRegisterFastClearColoruiIndex, NO_UNKNOWN)                                          \
    X(nvnDeviceRegisterFastClearDepthIndex, NO_UNKNOWN)                                            \
    X(nvnDeviceRegisterFastClearStencilIndex, NO_UNKNOWN)                                          \
    X(nvnEventBuilderGetStorage, NO_UNKNOWN) X(nvnMultisampleStateGetSampleLocations, NO_UNKNOWN)  \
    X(nvnProgramBuilderGetDebugDataHashes, NO_UNKNOWN)
#define NOT_HERE(X)                                                                                \
    LIST_RT(X) LIST_MESH(X) LIST_DLSS(X) LIST_TILES(X) LIST_RATE(X) LIST_HDR(X) LIST_GPUCMD(X)     \
    LIST_GL(X) LIST_SUBR(X) LIST_UNKNOWN(X)

/* Others where nothing is just right: they only say how to schedule work,
   which the Switch 1 GPU does in order, give zcull a stencil test to cull by
   (command buffer, compare function, reference, mask), which would drop
   nothing that is visible, or switch the overlay of a DLSS that is not there.
   A note for these, and no result. */
#define IS_HINT "tells a Switch 2 how to schedule; here work runs in the order it comes"
#define IS_OVERLAY "switches an overlay that shows how DLSS works, and there is none here"
#define IS_ZCULL "helps zcull with stencil; without it the picture does not change"
#define NOT_NEEDED(X)                                                                              \
    X(nvnCommandBufferSetComputeOverlapMode, IS_HINT)                                              \
    X(nvnCommandBufferSetComputeWorkloadPriority, IS_HINT)                                         \
    X(nvnCommandBufferSetGraphicsWorkloadPriority, IS_HINT)                                        \
    X(nvnCommandBufferSetResourceOccupancy, IS_HINT)                                               \
    X(nvnCommandBufferSetStencilCullCriteria, IS_ZCULL)                                            \
    X(nvnDlssParametersSetOverlayDebugLayer, IS_OVERLAY)                                           \
    X(nvnDlssParametersSetOverlayFullScreen, IS_OVERLAY)                                           \
    X(nvnDlssParametersSetOverlayJitterDebug, IS_OVERLAY)                                          \
    X(nvnDlssParametersSetOverlayShowNans, IS_OVERLAY)

/* FALSE, NULL, 0 and 0.0f in one: the caller looks at x0 or at v0. */
static __attribute__((noinline)) uint64_t failure(void)
{
    __asm__ volatile("fmov d0, xzr" ::: "v0");
    return 0;
}

#define SAYS_FN(Ret, name, say, what, end)                                                         \
    static Ret name(void)                                                                          \
    {                                                                                              \
        say("NVN: " #name ": " what);                                                              \
        end;                                                                                       \
    }
#define NOT_HERE_FN(name, why)                                                                     \
    SAYS_FN(uint64_t, name, ONCE, why "; it does nothing here", return failure())
#define NOT_NEEDED_FN(name, why)                                                                   \
    SAYS_FN(void, name, NOTE_ONCE, why "; nothing to do here", return)
NOT_HERE(NOT_HERE_FN)
NOT_NEEDED(NOT_NEEDED_FN)

/* And those that need not even be mentioned: debug names, groups, markers and
   checkpoints; the tiled cache, which deko3d never turns on; zcull data to
   save, of which deko3d has none; scratch memory, which its queue owns; and
   what the stand-in for DLSS has no use for. */
static void quiet(void)
{
}

/* --- the table ------------------------------------------------------------------------------------- */

/* Every NVN function above by its name. FN: under its own. AS: one
   that does what several NVN functions should, as their arguments only differ
   in what a pointer is to, or do not matter. */
#define FN(name) {#name, (void *)&name}
#define AS(name, fn) {#name, (void *)&fn}
#define QUIET(name) AS(name, quiet)
#define LISTED(name, why) FN(name),

typedef struct {
    const char *name;
    void *fn;
} NvnEntry;

static const NvnEntry g_entries[] = {
    FN(nvnDeviceBuilderSetDefaults), FN(nvnDeviceBuilderSetFlags),
    FN(nvnDeviceInitialize), FN(nvnDeviceFinalize), FN(nvnDeviceGetInteger),
    FN(nvnDeviceSetWindowOriginMode), FN(nvnDeviceSetDepthMode), FN(nvnDeviceGetTextureHandle),
    FN(nvnDeviceGetImageHandle), FN(nvnDeviceFinalizeCommandHandle),
    FN(nvnDeviceGenerateDebugDomainId), FN(nvnDeviceGetCurrentTimestampInNanoseconds),
    FN(nvnDeviceGetSeparateSamplerHandle),
    FN(nvnDeviceGetTimestampInNanoseconds), FN(nvnDeviceInstallDebugCallback),
    FN(nvnDeviceIsExternalDebuggerAttached), FN(nvnDeviceWalkDebugDatabase),
    FN(nvnQueueBuilderSetDefaults), FN(nvnQueueBuilderSetDevice), FN(nvnQueueBuilderSetFlags),
    FN(nvnQueueBuilderSetCommandMemorySize), FN(nvnQueueBuilderSetComputeMemorySize),
    FN(nvnQueueBuilderSetControlMemorySize), FN(nvnQueueBuilderSetCommandFlushThreshold),
    FN(nvnQueueBuilderSetPrimaryQueue),
    FN(nvnQueueInitialize), FN(nvnQueueFinalize), FN(nvnQueueSubmitCommands), FN(nvnQueueFlush),
    FN(nvnQueueFinish), FN(nvnQueueFenceSync), FN(nvnQueueWaitSync), FN(nvnQueuePresentTexture),
    FN(nvnQueueGetError),
    FN(nvnSyncInitialize), FN(nvnSyncFinalize), FN(nvnSyncWait),
    AS(nvnEventFinalize, unmark), FN(nvnEventGetValue), FN(nvnEventInitialize), FN(nvnEventSignal),
    FN(nvnMemoryPoolBuilderSetDefaults), FN(nvnMemoryPoolBuilderSetDevice),
    FN(nvnMemoryPoolBuilderSetFlags), FN(nvnMemoryPoolBuilderSetStorage),
    FN(nvnMemoryPoolInitialize), FN(nvnMemoryPoolFinalize), FN(nvnMemoryPoolMap),
    FN(nvnMemoryPoolFlushMappedRange), FN(nvnMemoryPoolInvalidateMappedRange),
    FN(nvnMemoryPoolGetBufferAddress), FN(nvnMemoryPoolGetFlags), FN(nvnMemoryPoolMapVirtual),
    FN(nvnBufferBuilderSetDefaults), FN(nvnBufferBuilderSetDevice), FN(nvnBufferBuilderSetStorage),
    FN(nvnBufferInitialize), FN(nvnBufferFinalize), FN(nvnBufferGetAddress),
    FN(nvnBufferGetMemoryPool), FN(nvnBufferGetSize), FN(nvnBufferMap),
    FN(nvnBufferFlushMappedRange), FN(nvnBufferInvalidateMappedRange),
    FN(nvnTextureBuilderSetDefaults), FN(nvnTextureBuilderSetDevice), FN(nvnTextureBuilderSetFlags),
    FN(nvnTextureBuilderSetTarget), FN(nvnTextureBuilderSetFormat), FN(nvnTextureBuilderSetWidth),
    FN(nvnTextureBuilderSetHeight), FN(nvnTextureBuilderSetDepth), FN(nvnTextureBuilderSetSize1D),
    FN(nvnTextureBuilderSetSize2D), FN(nvnTextureBuilderSetSize3D), FN(nvnTextureBuilderSetLevels),
    FN(nvnTextureBuilderSetSamples), FN(nvnTextureBuilderSetStride),
    FN(nvnTextureBuilderSetStorage), FN(nvnTextureBuilderSetPackagedTextureLayout),
    FN(nvnTextureBuilderGetWidth), FN(nvnTextureBuilderGetHeight),
    FN(nvnTextureBuilderGetStorageSize), FN(nvnTextureBuilderGetStorageAlignment),
    FN(nvnTextureBuilderGetViewOffset),
    FN(nvnTextureViewSetDefaults), FN(nvnTextureViewSetLevels), FN(nvnTextureViewSetLayers),
    FN(nvnTextureViewSetFormat), FN(nvnTextureViewSetTarget), FN(nvnTextureViewSetSwizzle),
    FN(nvnTextureViewSetDepthStencilMode),
    FN(nvnTexturePoolInitialize), FN(nvnTexturePoolFinalize), FN(nvnTexturePoolGetMemoryPool),
    FN(nvnTexturePoolGetMemoryOffset), FN(nvnTexturePoolGetSize), FN(nvnTexturePoolRegisterTexture),
    FN(nvnTexturePoolRegisterImage),
    FN(nvnTextureInitialize), FN(nvnTextureFinalize), FN(nvnTextureGetWidth),
    FN(nvnTextureGetHeight), FN(nvnTextureGetFormat), FN(nvnTextureGetFlags),
    FN(nvnTextureGetTarget), FN(nvnTextureGetStorageSize), FN(nvnTextureWriteTexels),
    FN(nvnTextureReadTexels), FN(nvnTextureFlushTexels), FN(nvnTextureInvalidateTexels),
    FN(nvnTextureGetViewOffset), FN(nvnTextureReadTexelsStrided), FN(nvnTextureWriteTexelsStrided),
    FN(nvnSamplerPoolInitialize), FN(nvnSamplerPoolRegisterSampler),
    FN(nvnSamplerPoolRegisterSamplerBuilder),
    FN(nvnSamplerBuilderSetDevice), FN(nvnSamplerBuilderSetMinMagFilter),
    FN(nvnSamplerBuilderSetWrapMode), FN(nvnSamplerBuilderSetLodClamp),
    FN(nvnSamplerBuilderSetLodBias), FN(nvnSamplerBuilderSetCompare),
    FN(nvnSamplerBuilderSetBorderColor), FN(nvnSamplerBuilderSetMaxAnisotropy),
    FN(nvnSamplerBuilderSetReductionFilter),
    FN(nvnSamplerInitialize), AS(nvnSamplerFinalize, unmark),
    FN(nvnProgramBuilderGetDevice), FN(nvnProgramBuilderGetSampleShading),
    FN(nvnProgramBuilderGetShaderCount), FN(nvnProgramBuilderGetShaders),
    FN(nvnProgramBuilderSetDefaults), FN(nvnProgramBuilderSetDevice),
    FN(nvnProgramBuilderSetSampleShading), FN(nvnProgramBuilderSetShaders),
    FN(nvnProgramInitialize), FN(nvnProgramSetShaders), FN(nvnProgramFinalize),
    FN(nvnProgramGetScratchBytesPerWarp), FN(nvnProgramInitializeFromBuilder),
    FN(nvnProgramSetSampleShading), FN(nvnProgramSetShadersExt), FN(nvnProgramSetSubroutineLinkage),
    FN(nvnWindowBuilderSetDefaults), FN(nvnWindowBuilderSetDevice),
    FN(nvnWindowBuilderSetNativeWindow), FN(nvnWindowBuilderSetPresentInterval),
    FN(nvnWindowBuilderSetTextures),
    FN(nvnWindowInitialize), FN(nvnWindowFinalize), FN(nvnWindowAcquireTexture),
    FN(nvnWindowGetPresentInterval), FN(nvnWindowSetPresentInterval), FN(nvnWindowSetCrop),
    FN(nvnWindowSetNumActiveTextures),
    FN(nvnDlssNetworkBuilderGetOptimalSettings), FN(nvnDlssNetworkBuilderGetStorageSize),
    FN(nvnDlssNetworkBuilderSetDefaults), FN(nvnDlssNetworkBuilderSetFlags),
    FN(nvnDlssNetworkBuilderSetMethod), FN(nvnDlssNetworkBuilderSetOutputResolution),
    FN(nvnDlssNetworkBuilderSetPreset),
    FN(nvnDlssNetworkFinalize), FN(nvnDlssNetworkInitialize), FN(nvnDlssNetworkResize),
    FN(nvnDlssParametersSetBiasCurrentColorMask),
    FN(nvnDlssParametersSetBiasCurrentColorSubrectangleBase), FN(nvnDlssParametersSetDefaults),
    FN(nvnDlssParametersSetDepth), FN(nvnDlssParametersSetDepthSubrectangleBase),
    FN(nvnDlssParametersSetExposureTexture), FN(nvnDlssParametersSetHistoryReset),
    FN(nvnDlssParametersSetInputColor), FN(nvnDlssParametersSetInputColorSubrectangleBase),
    FN(nvnDlssParametersSetInputSubrectangleSize), FN(nvnDlssParametersSetJitterOffset),
    FN(nvnDlssParametersSetMotionVectors), FN(nvnDlssParametersSetMotionVectorScale),
    FN(nvnDlssParametersSetMotionVectorSubrectangleBase), FN(nvnDlssParametersSetOutputColor),
    FN(nvnDlssParametersSetOutputSubrectangleBase), FN(nvnDlssParametersSetPreExposure),
    FN(nvnCommandBufferInitialize), FN(nvnCommandBufferFinalize),
    FN(nvnCommandBufferSetMemoryCallback), FN(nvnCommandBufferSetMemoryCallbackData),
    FN(nvnCommandBufferAddCommandMemory), FN(nvnCommandBufferAddControlMemory),
    FN(nvnCommandBufferBeginRecording), FN(nvnCommandBufferEndRecording),
    FN(nvnCommandBufferGetCommandMemoryUsed), FN(nvnCommandBufferGetControlMemoryUsed),
    FN(nvnCommandBufferSetRecordingMode), FN(nvnCommandBufferSetCopyRowStride),
    FN(nvnCommandBufferSetCopyImageStride), FN(nvnCommandBufferSetRenderTargets),
    FN(nvnCommandBufferSetViewports), FN(nvnCommandBufferSetViewport),
    FN(nvnCommandBufferSetDepthRanges), FN(nvnCommandBufferSetDepthRange),
    FN(nvnCommandBufferSetScissors), FN(nvnCommandBufferSetScissor), FN(nvnCommandBufferClearColor),
    FN(nvnCommandBufferClearDepthStencil), FN(nvnCommandBufferBindProgram),
    FN(nvnCommandBufferBindUniformBuffer), FN(nvnCommandBufferBindStorageBuffer),
    FN(nvnCommandBufferBindVertexBuffer), FN(nvnCommandBufferBindTexture),
    FN(nvnCommandBufferBindImage), FN(nvnCommandBufferBindVertexAttribState),
    FN(nvnCommandBufferBindVertexStreamState), FN(nvnCommandBufferBindBlendState),
    FN(nvnCommandBufferBindColorState), FN(nvnCommandBufferBindChannelMaskState),
    FN(nvnCommandBufferBindDepthStencilState), FN(nvnCommandBufferBindPolygonState),
    FN(nvnCommandBufferBindMultisampleState), FN(nvnCommandBufferSetTexturePool),
    FN(nvnCommandBufferSetSamplerPool), FN(nvnCommandBufferDrawArrays),
    FN(nvnCommandBufferDrawArraysInstanced), FN(nvnCommandBufferDrawElements),
    FN(nvnCommandBufferDrawElementsBaseVertex), FN(nvnCommandBufferDrawElementsInstanced),
    FN(nvnCommandBufferDrawArraysIndirect), FN(nvnCommandBufferDrawElementsIndirect),
    FN(nvnCommandBufferDispatchCompute), FN(nvnCommandBufferBarrier), FN(nvnCommandBufferFenceSync),
    FN(nvnCommandBufferWaitSync), FN(nvnCommandBufferCopyBufferToBuffer),
    FN(nvnCommandBufferCopyBufferToTexture), FN(nvnCommandBufferCopyTextureToTexture),
    FN(nvnCommandBufferCopyTextureToBuffer), FN(nvnCommandBufferSetPrimitiveRestart),
    FN(nvnCommandBufferSetPatchSize), FN(nvnCommandBufferSetRasterizerDiscard),
    FN(nvnCommandBufferSetPolygonOffsetClamp), FN(nvnCommandBufferSetDepthBounds),
    FN(nvnCommandBufferSetStencilMask), FN(nvnCommandBufferSetStencilRef),
    FN(nvnCommandBufferSetStencilValueMask), FN(nvnCommandBufferReportCounter),
    FN(nvnCommandBufferResetCounter), FN(nvnCommandBufferBeginTransformFeedback),
    FN(nvnCommandBufferEndTransformFeedback), FN(nvnCommandBufferBindTransformFeedbackBuffer),
    FN(nvnCommandBufferDrawTransformFeedback), FN(nvnCommandBufferBindCoverageModulationTable),
    FN(nvnCommandBufferBindImages), FN(nvnCommandBufferBindSeparateSampler),
    FN(nvnCommandBufferBindSeparateSamplers), FN(nvnCommandBufferBindSeparateTexture),
    FN(nvnCommandBufferBindSeparateTextures), FN(nvnCommandBufferBindStorageBuffers),
    FN(nvnCommandBufferBindTextures), FN(nvnCommandBufferBindUniformBuffers),
    FN(nvnCommandBufferBindVertexBuffers), FN(nvnCommandBufferCallCommands),
    FN(nvnCommandBufferClearBuffer), FN(nvnCommandBufferClearTexture),
    FN(nvnCommandBufferCopyCommands), FN(nvnCommandBufferDiscardColor),
    FN(nvnCommandBufferDiscardDepthStencil), FN(nvnCommandBufferDispatchComputeIndirect),
    FN(nvnCommandBufferDownsample), FN(nvnCommandBufferDownsampleTextureView),
    FN(nvnCommandBufferDrawTexture), FN(nvnCommandBufferGetCommandMemoryFree),
    FN(nvnCommandBufferGetCommandMemorySize), FN(nvnCommandBufferGetControlMemoryFree),
    FN(nvnCommandBufferGetControlMemorySize), FN(nvnCommandBufferGetCopyImageStride),
    FN(nvnCommandBufferGetCopyRowStride), FN(nvnCommandBufferGetMemoryCallback),
    FN(nvnCommandBufferGetMemoryCallbackData), FN(nvnCommandBufferIsRecording),
    FN(nvnCommandBufferMultiDrawArraysIndirectCount),
    FN(nvnCommandBufferMultiDrawElementsIndirectCount), FN(nvnCommandBufferPauseTransformFeedback),
    FN(nvnCommandBufferReportValue), FN(nvnCommandBufferResolveDepthBuffer),
    FN(nvnCommandBufferResumeTransformFeedback), FN(nvnCommandBufferSetAlphaRef),
    FN(nvnCommandBufferSetBlendColor), FN(nvnCommandBufferSetCommandMemoryCallbackEnabled),
    FN(nvnCommandBufferSetComputeEnable), FN(nvnCommandBufferSetComputeEnableConditional),
    FN(nvnCommandBufferSetConservativeRasterDilate),
    FN(nvnCommandBufferSetConservativeRasterEnable),
    FN(nvnCommandBufferSetControlMemoryCallbackEnabled), FN(nvnCommandBufferSetCopyEnable),
    FN(nvnCommandBufferSetDepthClamp), FN(nvnCommandBufferSetInnerTessellationLevels),
    FN(nvnCommandBufferSetLineWidth), FN(nvnCommandBufferSetOuterTessellationLevels),
    FN(nvnCommandBufferSetPointSize), FN(nvnCommandBufferSetProgramSubroutines),
    FN(nvnCommandBufferSetRenderEnable), FN(nvnCommandBufferSetRenderEnableConditional),
    FN(nvnCommandBufferSetSampleMask), FN(nvnCommandBufferSetSubpixelPrecisionBias),
    FN(nvnCommandBufferSetViewportSwizzles), FN(nvnCommandBufferSignalEvent),
    FN(nvnCommandBufferUpdateUniformBuffer), FN(nvnCommandBufferWaitEvent),
    FN(nvnCommandBufferBindImagesDeferred), FN(nvnCommandBufferBindSeparateSamplersDeferred),
    FN(nvnCommandBufferBindSeparateTexturesDeferred),
    FN(nvnCommandBufferBindStorageBuffersDeferred), FN(nvnCommandBufferBindTexturesDeferred),
    FN(nvnCommandBufferBindUniformBuffersDeferred), FN(nvnCommandBufferEvaluateDlss),
    FN(nvnCommandBufferPushComputeConstants), FN(nvnCommandBufferPushComputeConstantsDeferred),
    FN(nvnCommandBufferPushGraphicsConstants), FN(nvnCommandBufferPushGraphicsConstantsDeferred),
    FN(nvnCommandBufferSetGeometryProcessingMode), FN(nvnCommandBufferSetProvokingVertexMode),

    AS(nvnSamplerPoolFinalize, nvnTexturePoolFinalize),
    AS(nvnSamplerPoolGetMemoryPool, nvnTexturePoolGetMemoryPool),
    AS(nvnSamplerPoolGetMemoryOffset, nvnTexturePoolGetMemoryOffset),
    AS(nvnSamplerPoolGetSize, nvnTexturePoolGetSize),
    AS(nvnCommandBufferBindTransformFeedbackBuffers, nvnCommandBufferBindTransformFeedbackBuffer),
    AS(nvnCommandBufferClearColori, nvnCommandBufferClearColor),
    AS(nvnCommandBufferClearColorui, nvnCommandBufferClearColor),
    AS(nvnCommandBufferClearTexturei, nvnCommandBufferClearTexture),
    AS(nvnCommandBufferClearTextureui, nvnCommandBufferClearTexture),
    AS(nvnCommandBufferSetCopyEnableConditional, nvnCommandBufferSetComputeEnableConditional),
    AS(nvnCommandBufferTiledDownsample, nvnCommandBufferDownsample),
    AS(nvnCommandBufferTiledDownsampleTextureView, nvnCommandBufferDownsampleTextureView),
    AS(nvnDeviceGetSeparateTextureHandle, nvnDeviceGetImageHandle),
    AS(nvnDeviceGetTexelFetchHandle, nvnDeviceGetImageHandle),
    AS(nvnDeviceRegisterFastClearColor, fast_clear_none),
    AS(nvnDeviceRegisterFastClearColori, fast_clear_none),
    AS(nvnDeviceRegisterFastClearColorui, fast_clear_none),
    AS(nvnDeviceRegisterFastClearDepth, fast_clear_none),
    AS(nvnDeviceRegisterFastClearStencil, fast_clear_none),
    AS(nvnQueueGetTotalCommandMemoryUsed, queue_memory_used),
    AS(nvnQueueGetTotalComputeMemoryUsed, queue_memory_used),
    AS(nvnQueueGetTotalControlMemoryUsed, queue_memory_used),

    QUIET(nvnCommandBufferSetTiledCacheAction), QUIET(nvnCommandBufferSetTiledCacheTileSize),
    QUIET(nvnCommandBufferSetShaderScratchMemory), QUIET(nvnCommandBufferPushDebugGroupGraphics),
    QUIET(nvnCommandBufferPopDebugGroupGraphics), QUIET(nvnCommandBufferPushDebugGroupCompute),
    QUIET(nvnCommandBufferPopDebugGroupCompute), QUIET(nvnCommandBufferInsertDebugMarker),
    QUIET(nvnTexturePoolSetDebugLabel), QUIET(nvnSamplerPoolSetDebugLabel),
    QUIET(nvnMemoryPoolSetDebugLabel), QUIET(nvnTextureSetDebugLabel),
    QUIET(nvnBufferSetDebugLabel), QUIET(nvnProgramSetDebugLabel), QUIET(nvnSyncSetDebugLabel),
    QUIET(nvnQueueSetDebugLabel), QUIET(nvnWindowSetDebugLabel),
    QUIET(nvnCommandBufferSetDebugLabel), QUIET(nvnSamplerSetDebugLabel),
    QUIET(nvnDeviceSetIntermediateShaderCache), QUIET(nvnQueueResetMemoryUsageCounts),
    QUIET(nvnCommandBufferInsertCheckpointDynamic), QUIET(nvnCommandBufferInsertCheckpointStatic),
    QUIET(nvnCommandBufferInsertDebugMarkerCompute),
    QUIET(nvnCommandBufferInsertDebugMarkerGraphics), QUIET(nvnCommandBufferPopDebugGroup),
    QUIET(nvnCommandBufferPushDebugGroup), QUIET(nvnCommandBufferRestoreZCullData),
    QUIET(nvnCommandBufferSaveZCullData), QUIET(nvnDeviceSetAutomaticCheckpointsByDebugGroup),
    QUIET(nvnDeviceSetAutomaticCheckpointsEnable), QUIET(nvnDeviceSetAutomaticCheckpointsMask),
    QUIET(nvnDeviceSetAutomaticCheckpointsSamplingInterval),
    QUIET(nvnDeviceSetCheckpointCallStacksEnable), QUIET(nvnDeviceSetCheckpointMaxCallStacksDepth),
    QUIET(nvnDeviceSetDebugLabel), QUIET(nvnProgramBuilderSetDebugDataHashes),
    QUIET(nvnDlssNetworkBuilderSetDevice), QUIET(nvnDlssNetworkBuilderSetMaxEvaluationEntries),
    QUIET(nvnDlssNetworkBuilderSetStorage), QUIET(nvnDlssNetworkBuilderSetTextureIDs),
    QUIET(nvnDlssParametersSetEvaluationIndex),

    NOT_HERE(LISTED) NOT_NEEDED(LISTED)
};
#define ENTRIES (sizeof(g_entries) / sizeof(g_entries[0]))

void *o2n_nvn_lookup(const char *name)
{
    for (unsigned i = 0; i < ENTRIES; i++) {
        if (!o2n_strcmp(g_entries[i].name, name)) {
            return g_entries[i].fn;
        }
    }
    return o2n_nvn_state_lookup(name);
}

unsigned o2n_nvn_implemented(void)
{
    return (unsigned)(ENTRIES + o2n_nvn_state_count);
}

/* --- for movie.c ------------------------------------------------------------------------------------- */

static const uint32_t k_bad_input = MAKERESULT(Module_Libnx, LibnxError_BadInput);

/* Whether p is an initialized texture, and which. */
bool o2n_nvn_movie_texture(const void *p, int *w, int *h, uint32_t *format)
{
    const NvnTex *const t = p;
    const bool ours = t && tex_slot(t);
    if (ours) {
        *format = t->format;
        *w = t->width;
        *h = t->height;
    }
    return ours;
}

/* Puts a picture of w x h texels of 4 bytes into the texture. */
uint32_t o2n_nvn_movie_write(const void *p, const void *rgba, int w, int h)
{
    const NvnTex *const t = p;
    const bool ready = tex_made(t) && rgba;
    if (!ready || w < 1 || h < 1 || w > t->width || h > t->height) {
        return k_bad_input;
    }
    const NvnCopyRegion picture = {.width = w, .height = h, .depth = 1};
    const size_t line = (size_t)w * 4;
    size_t row, all; /* bytes from one row of the texture to the next, and in the region's */
    uint8_t *cpu = texel_base(t, &picture, &row, &all);
    if (!cpu) { /* tiled: the GPU puts it in */
        NvnCall c = {.op = NC_TEXELS, .a = {0, t->slot, 0}, .p = {NULL, &picture, rgba}};
        return rpc(&c);
    }
    copy_rows(cpu, row, rgba, line, line, h);
    return 0;
}

uint32_t o2n_nvn_movie_signal(void *p)
{
    NvnCall c = {.op = NC_SYNC_SIGNAL, .a = {sync_slot(p)}};
    return c.a[0] ? rpc(&c) : k_bad_input;
}
