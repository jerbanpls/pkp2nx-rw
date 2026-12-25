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

sealed class HalfLaneTest
{
    const int Values = 200000;

    readonly Generator _generator = new();
    int _known;  // halves that the fold named an origin of
    int _wrong;

    // A value of the random program and the bits it holds at run time
    readonly record struct Word(Operand Operand, uint Bits);

    sealed class Generator
    {
        // What a program masks with: the lower half, the upper half, nothing. The rest are random bits.
        static readonly uint[] _masks = [0xffff, 0xffff0000, 0];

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
                return OperandHelper.ConstF(AnyFloat());
            }

            Operand o = OperandHelper.Local();
            _floats[o] = AnyFloat();

            return o;
        }

        static Word Emit(Instruction instruction, uint bits, params Operand[] sources)
        {
            Operand dest = OperandHelper.Local();
            _ = new Operation(instruction, dest, sources);

            return new Word(dest, bits);
        }

        static Word Constant(uint bits) => new(OperandHelper.Const((int)bits), bits);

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

        uint AnyMask()
        {
            int choice = _random.Next(_masks.Length + 1);

            return choice < _masks.Length ? _masks[choice] : AnyBits();
        }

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

            return Emit(Instruction.ShiftLeft, x.Bits << by, x.Operand, OperandHelper.Const(by));
        }

        Word ShiftedDown(int depth)
        {
            Word x = Any(depth);
            int by = Distance();

            return OneIn(2)
                ? Emit(Instruction.ShiftRightS32, (uint)((int)x.Bits >> by), x.Operand, OperandHelper.Const(by))
                : Emit(Instruction.ShiftRightU32, x.Bits >> by, x.Operand, OperandHelper.Const(by));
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

            return Emit(Instruction.BitfieldExtractU32, bits, x.Operand,
                        OperandHelper.Const(offset), OperandHelper.Const(count));
        }

        Word Inserted(int depth)
        {
            Word into = Any(depth), from = Any(depth);
            (int offset, int count) = Field();
            uint mask = ((1u << count) - 1) << offset;
            uint bits = (into.Bits & ~mask) | ((from.Bits << offset) & mask);

            return Emit(Instruction.BitfieldInsert, bits, into.Operand, from.Operand,
                        OperandHelper.Const(offset), OperandHelper.Const(count));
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

    static ushort HalfBits(float value) => BitConverter.HalfToUInt16Bits((Half)value);

    static bool IsNaN(ushort half) => (half & 0x7c00) == 0x7c00 && (half & 0x3ff) != 0;

    public static int Run() => new HalfLaneTest().CheckAll();

    int CheckAll()
    {
        for (int i = 0; i < Values; i++)
        {
            Word word = _generator.Any(_generator.Depth());
            Check(word, 0, $"low half of value {i}");
            Check(word, 1, $"high half of value {i}");
        }

        Console.WriteLine($"halflane: {Values} values, {_known} halves known, {_wrong} wrong");

        return _wrong == 0 && _known > Values / 4 ? 0 : 1;
    }

    // Asks for the origin of a half. None is a fair answer.
    void Check(Word word, int lane, string name)
    {
        Operand origin = HalfFloats.FindOrigin(word.Operand, lane);

        if (origin == null)
        {
            return;
        }

        _known++;
        ushort want = (ushort)(word.Bits >> (16 * lane));
        ushort got = HalfBits(_generator.FloatOf(origin));

        // A NaN constant half may come back with another payload.
        if (got != want && !(IsNaN(want) && IsNaN(got)) && _wrong++ < 10)
        {
            Console.Error.WriteLine($"halflane: {name}: {want:x4}, but folded to {got:x4}");
        }
    }
}
