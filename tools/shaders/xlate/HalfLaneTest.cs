// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Part of `o2n_xlate selftest`: the fold of one half of a 32-bit value (HalfFloats.FindOrigin). Random values are
// built from packed halves by masks, shifts, ORs, bitfield moves and copies, with their bits worked out here.
// A half the fold claims to know must be, rounded to a half, the half the value holds.

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.Translation.Optimizations;
using System;
using System.Collections.Generic;
using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

static class HalfLaneTest
{
    // A value of the random program and the bits it holds at run time
    readonly record struct Word(Operand Operand, uint Bits);

    sealed class Generator
    {
        // A fixed seed: the same values on every run
        readonly Random _random = new(20261130);
        readonly Dictionary<Operand, float> _floats = new();

        public float FloatOf(Operand o) => o.Type == OperandType.Constant ? o.AsFloat() : _floats[o];

        bool OneIn(int n) => _random.Next(n) == 0;

        uint AnyBits() => (uint)_random.Next() ^ ((uint)_random.Next() << 16);

        // Finite, and finite once rounded to a half: both zeros, tiny, large and ordinary
        float AnyFloat() => _random.Next(8) switch
        {
            0 => 0f,
            1 => -0f,
            2 => (float)(_random.NextDouble() * 1e-5),
            3 => (float)((_random.NextDouble() - 0.5) * 60000),
            _ => (float)((_random.NextDouble() - 0.5) * 8),
        };

        Operand FloatInput()
        {
            if (OneIn(3))
            {
                return ConstF(AnyFloat());
            }

            Operand o = Local();
            _floats[o] = AnyFloat();

            return o;
        }

        static Word Emit(Instruction instruction, uint bits, params Operand[] sources)
        {
            Operand dest = Local();
            _ = new Operation(instruction, dest, sources);

            return new Word(dest, bits);
        }

        static Word Constant(uint bits) => new(Const((int)bits), bits);

        Word Packed()
        {
            Operand low = FloatInput(), high = FloatInput();
            uint bits = HalfBits(FloatOf(low)) | (uint)HalfBits(FloatOf(high)) << 16;

            return Emit(Instruction.PackHalf2x16, bits, low, high);
        }

        Word Literal()
        {
            if (OneIn(2))
            {
                return Constant(AnyBits());
            }

            return Constant(HalfBits(AnyFloat()) | (uint)HalfBits(AnyFloat()) << 16);
        }

        uint AnyMask() => _random.Next(4) switch
        {
            0 => 0xffffu,
            1 => 0xffff0000u,
            2 => 0u,
            _ => AnyBits(),
        };

        Word Masked(int depth)
        {
            Word x = Any(depth);
            Word mask = Constant(AnyMask());
            bool maskFirst = OneIn(2);

            return Emit(Instruction.BitwiseAnd, x.Bits & mask.Bits,
                        maskFirst ? mask.Operand : x.Operand, maskFirst ? x.Operand : mask.Operand);
        }

        Word Joined(int depth)
        {
            Word x = Any(depth), y = Any(depth);

            return Emit(Instruction.BitwiseOr, x.Bits | y.Bits, x.Operand, y.Operand);
        }

        // Mostly by 16, now and then by any amount
        int Distance() => OneIn(3) ? _random.Next(32) : 16;

        Word ShiftedUp(int depth)
        {
            Word x = Any(depth);
            int by = Distance();

            return Emit(Instruction.ShiftLeft, x.Bits << by, x.Operand, Const(by));
        }

        Word ShiftedDown(int depth)
        {
            Word x = Any(depth);
            int by = Distance();

            return OneIn(2)
                ? Emit(Instruction.ShiftRightS32, (uint)((int)x.Bits >> by), x.Operand, Const(by))
                : Emit(Instruction.ShiftRightU32, x.Bits >> by, x.Operand, Const(by));
        }

        (int Offset, int Count) Field()
        {
            int offset = OneIn(4) ? _random.Next(17) : _random.Next(2) * 16;
            int count = OneIn(4) ? 1 + _random.Next(16) : 16;

            return (offset, count);
        }

        Word Extracted(int depth)
        {
            Word x = Any(depth);
            (int offset, int count) = Field();
            uint bits = (x.Bits >> offset) & ((1u << count) - 1);

            return Emit(Instruction.BitfieldExtractU32, bits, x.Operand, Const(offset), Const(count));
        }

        Word Inserted(int depth)
        {
            Word into = Any(depth), from = Any(depth);
            (int offset, int count) = Field();
            uint mask = ((1u << count) - 1) << offset;
            uint bits = (into.Bits & ~mask) | ((from.Bits << offset) & mask);

            return Emit(Instruction.BitfieldInsert, bits, into.Operand, from.Operand, Const(offset), Const(count));
        }

        Word Copied(int depth)
        {
            Word x = Any(depth);

            return Emit(Instruction.Copy, x.Bits, x.Operand);
        }

        // A random value at most depth operations deep
        public Word Any(int depth)
        {
            int choice = _random.Next(depth <= 0 ? 2 : 11);
            depth--;

            return choice switch
            {
                0 => Packed(),
                1 => Literal(),
                2 or 3 => Masked(depth),
                4 or 5 => Joined(depth),
                6 => ShiftedUp(depth),
                7 => ShiftedDown(depth),
                8 => Extracted(depth),
                9 => Inserted(depth),
                _ => Copied(depth),
            };
        }

        public int Depth() => 1 + _random.Next(5);
    }

    static ushort HalfBits(float f) => BitConverter.HalfToUInt16Bits((Half)f);

    static bool IsNaN(ushort half) => (half & 0x7c00) == 0x7c00 && (half & 0x3ff) != 0;

    public static int Run()
    {
        const int Values = 200000;

        var generator = new Generator();
        int known = 0;
        int wrong = 0;

        for (int i = 0; i < Values; i++)
        {
            Word word = generator.Any(generator.Depth());

            for (int lane = 0; lane < 2; lane++)
            {
                Operand fold = HalfFloats.FindOrigin(word.Operand, lane);

                if (fold == null)
                {
                    continue;
                }

                known++;
                ushort want = (ushort)(word.Bits >> (16 * lane));
                ushort got = HalfBits(generator.FloatOf(fold));

                // A NaN constant half may come back with another payload.
                if (got != want && !(IsNaN(want) && IsNaN(got)) && wrong++ < 10)
                {
                    Console.Error.WriteLine($"halflane: {(lane == 0 ? "low" : "high")} half of value {i}: {want:x4}, but folded to {got:x4}");
                }
            }
        }

        Console.WriteLine($"halflane: {Values} values, {known} halves known, {wrong} wrong");

        return wrong == 0 && known > Values / 4 ? 0 : 1;
    }
}
