// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System.Collections.Generic;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Translation.Optimizations
{
    // PKP2NX: constants read through an address that is only known when the shader runs.
    //
    // An LDC names its word by a byte address, and the emitter (EmitLoadConstant) spells that out for a bank of vec4:
    //
    //     word = ((address + a) >> 2) + b        value = bank[word >> 2][word & 3]
    //
    // Matrix palettes, the usual reason for such a read, step by whole vectors, so the address is a multiple of 16. Then
    // a and b together say which component it is, and only the vector depends on the address:
    //
    //     n = (a >> 2) + b                       value = bank[(address >> 4) + (n >> 2)][n & 3]
    //
    // uam fits the constant into the load, so all reads around one address share a single shift. Both forms wrap at 2^32
    // bytes alike, which makes them equal for every address, also one outside the bank.
    static class ConstantBufferIndex
    {
        private const int VectorBits = 4; // log2 of the 16 bytes of a vector
        private const int MaxAdditions = 4;
        private const int MaxDepth = 8;

        public static bool RunPass(LinkedListNode<INode> node, Operation read)
        {
            // Sources of an indexed read: bank, field, vector, component.
            if (read.Inst != Instruction.Load || read.StorageKind != StorageKind.ConstantBuffer || read.SourcesCount != 4)
            {
                return false;
            }

            if (WordOf(read.GetSource(2), read.GetSource(3)) is not Operand word)
            {
                return false;
            }

            uint n = 0;

            if (word.AsgOp is Operation { Inst: Instruction.Add } sum && sum.GetSource(1) is { Type: OperandType.Constant } b)
            {
                n = (uint)b.Value;
                word = sum.GetSource(0);
            }

            if (ShiftedBy(word, 2) is not Operand address)
            {
                return false;
            }

            address = WithoutConstants(address, out uint a);
            n += a >> 2;

            if (address.Type == OperandType.Constant || !IsMultipleOf(address, VectorBits, MaxDepth))
            {
                return false;
            }

            Operand vector = Insert(node, Instruction.ShiftRightU32, address, VectorBits);

            if (n >= 4)
            {
                vector = Insert(node, Instruction.Add, vector, (int)(n >> 2));
            }

            read.SetSource(2, vector);
            read.SetSource(3, Const((int)(n & 3)));

            return true;
        }

        // The word number that both indices are made of, or null. ConstantFolding may have found the component already.
        private static Operand WordOf(Operand vector, Operand component)
        {
            Operand word = ShiftedBy(vector, 2);

            if (word == null || component.Type == OperandType.Constant)
            {
                return word;
            }

            bool same = component.AsgOp is Operation { Inst: Instruction.BitwiseAnd } mask &&
                        mask.GetSource(0) == word &&
                        mask.GetSource(1) is { Type: OperandType.Constant, Value: 3 };

            return same ? word : null;
        }

        // x of "x >> bits", or null if the value is something else.
        private static Operand ShiftedBy(Operand value, int bits)
        {
            return value.AsgOp is Operation { Inst: Instruction.ShiftRightU32 } shift &&
                   shift.GetSource(1) is { Type: OperandType.Constant } count && count.Value == bits
                ? shift.GetSource(0)
                : null;
        }

        // Takes the constants off a chain of additions and gives their sum.
        private static Operand WithoutConstants(Operand value, out uint sum)
        {
            sum = 0;

            for (int left = MaxAdditions; left > 0 && value.AsgOp is Operation { Inst: Instruction.Add } add; left--)
            {
                // Which of the two operands is the constant one; the second if both are.
                int constant = add.GetSource(1).Type == OperandType.Constant ? 1 : 0;

                if (add.GetSource(constant).Type != OperandType.Constant)
                {
                    break;
                }

                sum += (uint)add.GetSource(constant).Value;
                value = add.GetSource(1 - constant);
            }

            return value;
        }

        // Whether the lowest bits of the value are certainly zero, asked from the result down to what it is made of.
        private static bool IsMultipleOf(Operand value, int bits, int depth)
        {
            if (bits <= 0)
            {
                return true;
            }

            if (value.Type == OperandType.Constant)
            {
                return (value.Value & ((1 << bits) - 1)) == 0;
            }

            if (depth == 0 || value.AsgOp is not Operation operation)
            {
                return false;
            }

            bool Source(int index, int needed) => IsMultipleOf(operation.GetSource(index), needed, depth - 1);

            switch (operation.Inst)
            {
                case Instruction.Copy:
                    return Source(0, bits);

                case Instruction.ShiftLeft:
                    return operation.GetSource(1) is { Type: OperandType.Constant } count && Source(0, bits - (count.Value & 31));

                case Instruction.BitwiseAnd:
                    return Source(0, bits) || Source(1, bits);

                case Instruction.Add:
                case Instruction.BitwiseExclusiveOr:
                case Instruction.BitwiseOr:
                    return Source(0, bits) && Source(1, bits);

                case Instruction.Multiply:
                    // Each factor may bring a part of the zeros.
                    for (int first = 0; first <= bits; first++)
                    {
                        if (Source(0, first) && Source(1, bits - first))
                        {
                            return true;
                        }
                    }

                    return false;

                default:
                    return false;
            }
        }

        private static Operand Insert(LinkedListNode<INode> before, Instruction inst, Operand value, int constant)
        {
            Operand result = Local();

            before.List.AddBefore(before, new Operation(inst, result, value, Const(constant)));

            return result;
        }
    }
}
