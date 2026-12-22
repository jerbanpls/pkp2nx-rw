// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// One run of the translator: a job in, the shader and its description out.

using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;
using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Nodes;

sealed class Translation
{
    static readonly JsonSerializerOptions Indented = new() { WriteIndented = true };

    readonly bool _glsl;
    readonly JsonObject _host;
    readonly string _folder;

    public Translation(bool glsl, JsonObject host, string folder)
    {
        _glsl = glsl;
        _host = host;
        _folder = folder;
        Directory.CreateDirectory(folder);
    }

    string Output(string key, string extension) => Path.Combine(_folder, key + extension);

    public void Translate(JsonObject job, string key, string stage)
    {
        byte[] code = File.ReadAllBytes((string)job["code"]);
        var accessor = new Accessor(code, job, _host) { Glsl = _glsl };

        TranslationFlags flags = TranslationFlags.Ampere;

        if (stage == "cs")
        {
            flags |= TranslationFlags.Compute;
        }

        if (Environment.GetEnvironmentVariable("O2N_DEBUGMODE") == "1")
        {
            flags |= TranslationFlags.DebugMode;
        }

        var options = _glsl
            ? new TranslationOptions(TargetLanguage.Glsl, TargetApi.OpenGL, flags)
            : new TranslationOptions(TargetLanguage.Spirv, TargetApi.Vulkan, flags);
        ShaderProgram program = Translator.CreateContext(0, accessor, options).Translate();

        if (_glsl)
        {
            File.WriteAllText(Output(key, ".glsl"), program.Code);
        }
        else
        {
            File.WriteAllBytes(Output(key, ".spv"), program.BinaryCode);
        }

        JsonObject description = Describe(key, stage, program.Info, accessor);
        File.WriteAllText(Output(key, ".json"), description.ToJsonString(Indented));
    }

    static JsonArray List<T>(System.Collections.Generic.IEnumerable<T> items, Func<T, JsonNode> node) =>
        new(items.Select(node).ToArray());

    // <key>.json: the bindings the library chose and its notes. o2n_shbuild.py and the pack read it, so the
    // names and their order stay.
    static JsonObject Describe(string key, string stage, ShaderProgramInfo info, Accessor accessor)
    {
        var result = new JsonObject
        {
            ["key"] = key,
            ["stage"] = stage,
            ["program_stage"] = info.Stage.ToString(),
            ["notes"] = List(accessor.Notes, note => (JsonNode)note),
        };

        result["cbufs"] = List(info.CBuffers, b => new JsonObject
        {
            ["binding"] = b.Binding,
            ["slot"] = b.Slot,
        });
        result["sbufs"] = List(info.SBuffers, b => new JsonObject
        {
            ["binding"] = b.Binding,
            ["slot"] = b.Slot,
            ["cb_slot"] = b.SbCbSlot,
            ["cb_offset"] = b.SbCbOffset,
        });
        result["textures"] = List(info.Textures, t => new JsonObject
        {
            ["binding"] = t.Binding,
            ["type"] = t.Type.ToString(),
            ["cbuf_slot"] = t.CbufSlot,
            ["handle"] = t.HandleIndex,
            ["array"] = t.ArrayLength,
        });
        result["images"] = List(info.Images, t => new JsonObject
        {
            ["binding"] = t.Binding,
            ["type"] = t.Type.ToString(),
            ["format"] = t.Format.ToString(),
            ["cbuf_slot"] = t.CbufSlot,
            ["handle"] = t.HandleIndex,
        });

        if (stage == "gs")
        {
            DescribeGeometry(result, accessor);
        }

        return result;
    }

    static void DescribeGeometry(JsonObject result, Accessor accessor)
    {
        result["gs_input"] = Accessor.GsInputNames[(int)accessor.GsInput()];
        result["gs_passthrough"] = accessor.GsPassthrough;
        result["gs_viewport_relative"] = accessor.QueryGeometryLayerViewportRelative();

        int mask = accessor.QueryGeometryPassthroughMask();
        result["gs_attributes"] = mask == -1
            ? null
            : List(Enumerable.Range(0, 32).Where(i => (mask >> i & 1) != 0), i => (JsonNode)i);
    }
}
