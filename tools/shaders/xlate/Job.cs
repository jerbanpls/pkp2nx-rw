// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The fields of one job of jobs.json. Only key, stage and code are always there.
//
//   key                  the shader's name; it names the shader in the output
//   stage                "vs", "ps", "cs", "gs", "hs" or "ds"
//   code                 [file, offset, size] of the code area: for graphics the 0x80-byte program header,
//                        then 128-bit instructions; for compute the instructions alone
//   c1                   [file, offset, size] of the shader's c1 constant segment
//   stage_bank           the constant bank of the stage
//   nvn2_cs              NVN2's layout of c0 in a compute shader
//   local                compute: [x, y, z] of the thread group
//   shared, lmem         compute: bytes of shared memory, and of local memory per thread
//   ubo_table_cbuf       compute: read the uniform buffer table from constant buffers (o2n_shbuild.py sets it
//                        when a shader has too many storage buffers)
//   layer_clamp          texture handles whose array samples read layer 0 (pitch-linear textures)
//   sampler_types        {handle: SamplerType name} where a size query needs it; Texture2D otherwise
//   image_formats        {handle: TextureFormat name} as the game binds them (logs/shader-images.txt);
//                        image slot r is handle 72 + 2r
//   gs_input             the geometry shader's input primitive
//   gs_viewport_relative each viewport's copy of a primitive goes to the layer of that index
//   gs_attributes        the locations a pass-through geometry shader forwards (from programs.tsv)

using Microsoft.Win32.SafeHandles;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;

readonly struct Job
{
    // Many jobs' bytes are in one file. Closed when the program ends.
    static readonly Dictionary<string, SafeFileHandle> Files = new();

    readonly JsonObject _json;

    public Job(JsonObject json) => _json = json;

    public string Stage => (string)_json["stage"];

    public string Text(string field) => _json[field] is JsonNode n ? (string)n : null;

    // What a [file, offset, size] stands for, as far as the file goes; nothing without the field.
    public byte[] Bytes(string field)
    {
        if (_json[field] is not JsonArray place)
        {
            return Array.Empty<byte>();
        }

        string path = (string)place[0];

        if (!Files.TryGetValue(path, out SafeFileHandle file))
        {
            Files[path] = file = File.OpenHandle(path);
        }

        long offset = (long)place[1];
        byte[] bytes = new byte[(int)place[2]];
        int count = 0, more;

        while ((more = RandomAccess.Read(file, bytes.AsSpan(count), offset + count)) > 0)
        {
            count += more;
        }

        return count == bytes.Length ? bytes : bytes[..count];
    }

    public bool Flag(string field) => _json[field] is JsonNode n && (bool)n;

    public int? Number(string field) => _json[field] is JsonNode n ? (int)n : null;

    public int[] Numbers(string field) =>
        _json[field] is JsonArray a ? a.Select(v => (int)v).ToArray() : null;

    public bool Lists(string field, int value) => _json[field] is JsonArray a && a.Any(v => (int)v == value);

    public int Element(string field, int index, int otherwise) =>
        _json[field] is JsonArray a && a.Count > index ? (int)a[index] : otherwise;

    // field is {"<handle>": "<name of a T>"}
    public T ByHandle<T>(string field, int handle, T otherwise) where T : struct =>
        _json[field] is JsonObject o && o[handle.ToString()] is JsonNode n ? Enum.Parse<T>((string)n) : otherwise;
}
