// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Part of `o2n_xlate selftest`: the width of a texture that is named by a handle in a register. The library splits
// the handle into a texture and a sampler number, so the query's level is its third operand
// (InstructionInfo.GetSrcVarType). Small pixel shaders go through the whole translator, and the GLSL must ask for the
// right texture, sampler and level.

using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;
using System;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;

static class TextureQuerySizeTest
{
    // Texture number, sampler number, mip level
    static readonly (uint Texture, uint Sampler, uint Level)[] _cases = [(17, 2, 3), (1, 1, 0), (200, 45, 14)];

    public static int Run()
    {
        int wrong = _cases.Count(c => !Holds(c.Texture, c.Sampler, c.Level));

        Console.WriteLine($"texture-query-size: {_cases.Length} queries by handle, {wrong} wrong");

        return Math.Min(wrong, 1);
    }

    static bool Holds(uint texture, uint sampler, uint level)
    {
        string query = $"textureSize(sampler2D(uvec2(uint({texture}) | (uint({sampler}) << 20), 0u)), {level}).r";
        string glsl;

        try
        {
            glsl = Translate(Move(2, texture | sampler << 20), Move(3, level), QueryWidth(0, 2), Exit());
        }
        catch (Exception e)
        {
            glsl = e.ToString();
        }

        bool found = glsl.Contains(query);

        if (!found)
        {
            Console.Error.WriteLine($"texture-query-size: no {query} in\n{glsl}");
        }

        return found;
    }

    static string Translate(params UInt128[] instructions)
    {
        // The program header: the stage from bit 10 of word 0, and in word 18 the parts of the colour targets that the
        // shader writes, here red of the first, which is R0.
        uint[] header = new uint[32];
        header[0] = (uint)ShaderStage.Fragment << 10;
        header[18] = 1;

        byte[] shader = [.. MemoryMarshal.AsBytes(header.AsSpan()), .. MemoryMarshal.AsBytes(instructions.AsSpan())];
        var accessor = new Accessor(shader, new JsonObject { ["stage"] = "ps" }, null) { Glsl = true };
        var glsl = new TranslationOptions(TargetLanguage.Glsl, TargetApi.OpenGL, TranslationFlags.Ampere);

        return Translator.CreateContext(0, accessor, glsl).Translate().Code;
    }

    // An Ampere instruction: the opcode is in bits 0..11, the predicate in 12..14 (7: always). The barrier that it sets
    // when its result is there is in bits 110..112 (7: none).
    static UInt128 Encode(uint opcode, uint barrier, params (int Bit, ulong Value)[] fields)
    {
        UInt128 word = opcode | 7u << 12 | (UInt128)barrier << 110;

        foreach ((int bit, ulong value) in fields)
        {
            word |= (UInt128)value << bit;
        }

        return word;
    }

    static UInt128 Move(uint to, uint value) => Encode(0x802, 7, (16, to), (32, value), (72, 0xf));

    // TXQ: the handle is in a register, the level in the next one; only the width is written. Sets barrier 0.
    static UInt128 QueryWidth(uint to, uint handle) => Encode(0x370, 0, (16, to), (24, handle), (64, 0xff), (72, 1));

    // Waits for barrier 0 (bits 116..121 are the barriers to wait for).
    static UInt128 Exit() => Encode(0x94d, 7, (87, 7), (116, 1));
}
