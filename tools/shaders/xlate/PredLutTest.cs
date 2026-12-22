// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Part of `o2n_xlate selftest`: the Ampere PLOP3 truth tables (InstEmit.APredLut). Each of the 256 tables built
// from three predicates must compute its own bits, with at most 4 operations besides NOTs.

using Ryujinx.Graphics.Shader.Instructions;
using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.Translation;
using System;
using System.Collections.Generic;
using System.Linq;
using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

static class PredLutTest
{
    // A predicate over all 8 inputs at once: bit m is its value for a b c = the bits of m.
    const int InputA = 0xf0, InputB = 0xcc, InputC = 0xaa, All = 0xff;

    public static int Run()
    {
        int wrong = 0;
        int longest = 0;

        for (int table = 0; table < 256; table++)
        {
            var context = new EmitterContext();
            Operand a = Local(), b = Local(), c = Local();
            Operand result = InstEmit.APredLut(context, a, b, c, table);
            var values = new Dictionary<Operand, int> { [a] = InputA, [b] = InputB, [c] = InputC };
            var written = new Dictionary<Operand, Operation>();

            int Value(Operand o) => o.Type == OperandType.Constant ? (o.Value != 0 ? All : 0) : values[o];

            foreach (Operation op in context.GetOperations())
            {
                int x = Value(op.GetSource(0));
                values[op.Dest] = op.Inst switch
                {
                    Instruction.BitwiseNot => ~x & All,
                    Instruction.BitwiseAnd => x & Value(op.GetSource(1)),
                    Instruction.BitwiseOr => x | Value(op.GetSource(1)),
                    Instruction.BitwiseExclusiveOr => x ^ Value(op.GetSource(1)),
                    _ => throw new InvalidOperationException($"predlut: table 0x{table:x2} uses {op.Inst}"),
                };
                written[op.Dest] = op;
            }

            longest = Math.Max(longest, Length(written, result));

            int differs = Value(result) ^ table;

            for (int m = 0; m < 8; m++)
            {
                if ((differs >> m & 1) != 0 && wrong++ < 10)
                {
                    bool want = (table >> m & 1) != 0;
                    Console.Error.WriteLine($"predlut: table 0x{table:x2} gives {!want} for a b c = {m >> 2} {m >> 1 & 1} {m & 1}");
                }
            }
        }

        Console.WriteLine($"predlut: 256 tables, {wrong} wrong, at most {longest} operations besides NOTs");

        return wrong == 0 && longest <= 4 ? 0 : 1;
    }

    // How many operations besides NOTs the result is computed with
    static int Length(Dictionary<Operand, Operation> written, Operand result)
    {
        var used = new HashSet<Operand>();
        var pending = new Stack<Operand>();
        pending.Push(result);

        while (pending.TryPop(out Operand o))
        {
            if (written.TryGetValue(o, out Operation op) && used.Add(o))
            {
                for (int i = 0; i < op.SourcesCount; i++)
                {
                    pending.Push(op.GetSource(i));
                }
            }
        }

        return used.Count(o => written[o].Inst != Instruction.BitwiseNot);
    }
}
