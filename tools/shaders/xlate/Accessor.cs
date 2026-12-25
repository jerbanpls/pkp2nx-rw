// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the library asks about the shader being translated: its code, its constants, the state it will be drawn
// with and where its resources are bound. The member names are those of the library's IGpuAccessor.

using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;

sealed partial class Accessor : IGpuAccessor
{
    // The input primitives as jobs and descriptions spell them: GLSL's names, in InputTopology's order.
    public static readonly string[] GsInputNames =
        Enum.GetValues<InputTopology>().Select(topology => topology.GlslString).ToArray();

    readonly byte[] _code;
    readonly byte[] _constants;
    readonly Job _job;

    // Binding numbers in OpenGL style, one range per kind of resource. Uniform buffers start at 1: the library
    // keeps binding 0 for its support buffer, and a game buffer there would replace it.
    int _nextUniform = 1;
    int _nextStorage;
    int _nextTexture;
    int _nextImage;
    // A whole texture or sampler pool read through a computed handle is not declared when the host has
    // bindless pool handles. Its length (2^20) must not push the other textures past uam's 32 bindings.
    int _nextPool = 1 << 24;

    public readonly List<string> Notes = new();

    // The output is GLSL, so uam compiles it (see Accessor.Host.cs).
    public bool Glsl;

    public Accessor(byte[] code, JsonObject job, JsonObject host)
    {
        _code = code;
        _job = new Job(job);
        _host = host;
        _constants = _job.Bytes("c1");
    }

    // The library's own remarks go into the shader's description.
    public void Log(string message) => Notes.Add(message);

    public ReadOnlySpan<ulong> GetCode(ulong address, int minimumSize)
    {
        if (address >= (ulong)_code.Length)
        {
            return default;
        }

        return MemoryMarshal.Cast<byte, ulong>(_code.AsSpan((int)address));
    }

    // The c1 segment and the compute layout of c0

    public int QueryConstantBuffer1Size() => _constants.Length;

    public uint ConstantBuffer1Read(int offset)
    {
        if (offset < 0 || offset + 4 > _constants.Length)
        {
            Notes.Add($"c1 read out of bounds +{offset:X} (length {_constants.Length})");
            return 0;
        }

        return BitConverter.ToUInt32(_constants, offset);
    }

    public int[] QueryAmpereComputeC0Layout() => _job.Numbers("nvn2_cs");

    public int QueryAmpereStageBank() => _job.Number("stage_bank") ?? -1;

    public bool QueryComputeUniformTableAsConstant() => _job.Flag("ubo_table_cbuf");

    // Compute state

    public int QueryComputeLocalSizeX() => _job.Element("local", 0, 1);

    public int QueryComputeLocalSizeY() => _job.Element("local", 1, 1);

    public int QueryComputeLocalSizeZ() => _job.Element("local", 2, 1);

    public int QueryComputeSharedMemorySize() => _job.Number("shared") ?? 0;

    // Per thread, from the NVN2 compute control section (+0x68). Unknown: 4 KiB, which uam lays out as 16 KiB,
    // a vec4 slot per word.
    public int QueryComputeLocalMemorySize() =>
        _job.Number("lmem") is int bytes ? Math.Max(16, (bytes + 15) & ~15) : 0x1000;

    // Geometry. The code does not name the input primitive, the draw does. The library assumes points, so a
    // shader reading triangles would see one vertex of each, and a pass-through shader (header bit 24: each
    // primitive goes on unchanged to the viewports or layer it picks) would draw a point per triangle. Without
    // "gs_input" a pass-through shader therefore takes triangles.

    public bool GsPassthrough =>
        _job.Stage == "gs" && _code.Length >= 4 && (BitConverter.ToUInt32(_code, 0) & (1u << 24)) != 0;

    public InputTopology GsInput()
    {
        if (_job.Stage != "gs")
        {
            return InputTopology.Points;
        }

        if (_job.Text("gs_input") is string name)
        {
            int index = Array.IndexOf(GsInputNames, name);

            return index >= 0 ? (InputTopology)index : throw new ArgumentException($"gs_input {name}");
        }

        return GsPassthrough ? InputTopology.Triangles : InputTopology.Points;
    }

    public int QueryGeometryPassthroughMask()
    {
        int[] locations = _job.Numbers("gs_attributes");

        if (locations == null)
        {
            return -1;
        }

        int mask = 0;

        foreach (int location in locations)
        {
            mask |= 1 << location;
        }

        return mask;
    }

    // NVN2 control section byte 0x5a. uam sets the matching DKSH flag and deko3d the 3D engine's method 0x47c.
    public bool QueryGeometryLayerViewportRelative() => _job.Flag("gs_viewport_relative");

    // Everything about the draw but the input primitive is fixed.
    public GpuGraphicsState QueryGraphicsState() => new(
        earlyZForce: false,
        topology: GsInput(),
        tessCw: false,
        tessPatchType: TessPatchType.Triangles,
        tessSpacing: TessSpacing.EqualSpacing,
        alphaToCoverageEnable: false,
        alphaToCoverageDitherEnable: false,
        viewportTransformDisable: false,
        depthMode: false,
        programPointSizeEnable: false,
        pointSize: 1f,
        alphaTestCompare: AlphaTestOp.Always,
        alphaTestReference: 0f,
        attributeTypes: default,
        hasConstantBufferDrawParameters: true,
        fragmentOutputTypes: default,
        dualSourceBlendEnable: false,
        yNegateEnabled: false,
        originUpperLeft: false,
        halvePrimitiveId: false);

    // Textures and images, by handle

    public bool QueryTextureClampLayer(int handle) => _job.Lists("layer_clamp", handle);

    public SamplerType QuerySamplerType(int handle, int cbufSlot = -1) =>
        _job.ByHandle("sampler_types", handle, SamplerType.Texture2D);

    // Only the declared type: uam keeps image loads formatted, so the hardware converts by the bound format.
    public TextureFormat QueryTextureFormat(int handle, int cbufSlot = -1) =>
        cbufSlot < 0 ? _job.ByHandle("image_formats", handle, TextureFormat.R8G8B8A8Unorm) : TextureFormat.R8G8B8A8Unorm;

    // A combined handle has 20 bits for the texture and 12 for the sampler: the pools are as long as those reach.
    public int QueryTextureArrayLengthFromPool() => 1 << 20;

    public int QuerySamplerArrayLengthFromPool() => 1 << 12;

    // An indexed run of handles in a constant buffer: as many as uam binds for one stage.
    public int QueryTextureArrayLengthFromBuffer(int slot) => 32;

    // Bindings: descriptor set 0 everywhere

    static SetBindingPair Take(ref int next, int count)
    {
        int binding = next;
        next += count;

        return new SetBindingPair(0, binding);
    }

    public SetBindingPair CreateConstantBufferBinding(int index) => Take(ref _nextUniform, 1);

    public SetBindingPair CreateStorageBufferBinding(int index) => Take(ref _nextStorage, 1);

    public SetBindingPair CreateTextureBinding(int count, bool isBuffer)
    {
        bool pool = count >= QuerySamplerArrayLengthFromPool() && QueryHostBindlessPoolHandles();

        return pool ? Take(ref _nextPool, count) : Take(ref _nextTexture, count);
    }

    public SetBindingPair CreateImageBinding(int count, bool isBuffer) => Take(ref _nextImage, count);
}
