// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Translation.Optimizations
{
    // PKP2NX: where a half float comes from that was packed into a word, moved about and unpacked again.
    //
    // The Switch 2 calculates with pairs of halves and moves them with bit instructions (PRMT most of all). Here the
    // calculations are done with ordinary floats, so without this pass each move costs a conversion to 16 bits and one back. In
    // a pixel shader full of them that was every third instruction. Taking the float as it was before the pack also
    // leaves out the rounding, as Ryujinx's PropagatePack does where pack and unpack meet directly.
    static class HalfFloats
    {
        private const int HalfBits = 16;
        private const int MaxSteps = 9;

        // Turns the unpack of a half with a known origin into a copy of that float.
        public static bool TryRemoveUnpack(Operation unpack)
        {
            Operand origin = FindOrigin(unpack.GetSource(0), unpack.Index);

            if (origin != null)
            {
                unpack.TurnIntoCopy(origin);
            }

            return origin != null;
        }

        // The float that is packed in a half of the word, 0 the low and 1 the high one; null if it cannot be told.
        internal static Operand FindOrigin(Operand word, int half, int steps = MaxSteps)
        {
            for (; steps > 0; steps--)
            {
                if (word.Type == OperandType.Constant)
                {
                    return ConstF((float)BitConverter.UInt16BitsToHalf(HalfOf(word.Value, half)));
                }

                if (word.AsgOp is not Operation operation)
                {
                    return null;
                }

                switch (operation.Inst)
                {
                    case Instruction.PackHalf2x16:
                        return operation.GetSource(half);

                    // One of the two sides has to be empty there.
                    case Instruction.BitwiseOr:
                        Operand left = FindOrigin(operation.GetSource(0), half, steps - 1);

                        if (!IsEmpty(left))
                        {
                            return IsEmpty(FindOrigin(operation.GetSource(1), half, steps - 1)) ? left : null;
                        }

                        word = operation.GetSource(1);
                        break;

                    default:
                        if (!TryStepBack(operation, half, out word, out half))
                        {
                            return null;
                        }

                        if (word == null)
                        {
                            return ConstF(0f);
                        }

                        break;
                }
            }

            return null;
        }

        // For an operation that moves whole halves: which half of which word its result has in this half. The word is null
        // if the operation puts zeros there.
        private static bool TryStepBack(Operation operation, int half, out Operand word, out int from)
        {
            word = null;
            from = half;

            switch (operation.Inst)
            {
                case Instruction.Copy:
                    word = operation.GetSource(0);
                    return true;

                case Instruction.ShiftLeft when IsHalfWidth(operation.GetSource(1)):
                    from = half - 1;
                    break;

                case Instruction.ShiftRightU32 when IsHalfWidth(operation.GetSource(1)):
                // The signed shift fills the high half with copies of a bit, which are no float.
                case Instruction.ShiftRightS32 when IsHalfWidth(operation.GetSource(1)) && half == 0:
                    from = half + 1;
                    break;

                // Word, first bit, number of bits
                case Instruction.BitfieldExtractU32 when IsHalfWidth(operation.GetSource(2)) && TryGetHalf(operation.GetSource(1), out int extracted):
                    from = half == 0 ? extracted : -1;
                    break;

                // Word, the bits to put in, first bit, number of bits
                case Instruction.BitfieldInsert when IsHalfWidth(operation.GetSource(3)) && TryGetHalf(operation.GetSource(2), out int inserted):
                    word = operation.GetSource(half == inserted ? 1 : 0);
                    from = half == inserted ? 0 : half;
                    return true;

                case Instruction.BitwiseAnd:
                    int constant = operation.GetSource(1).Type == OperandType.Constant ? 1 : 0;

                    if (operation.GetSource(constant).Type != OperandType.Constant)
                    {
                        return false;
                    }

                    ushort mask = HalfOf(operation.GetSource(constant).Value, half);
                    word = mask == 0 ? null : operation.GetSource(1 - constant);

                    return mask is 0 or ushort.MaxValue;

                default:
                    return false;
            }

            // Past either end of the word there are only zeros.
            word = from is 0 or 1 ? operation.GetSource(0) : null;

            return true;
        }

        private static ushort HalfOf(int word, int half)
        {
            return (ushort)(word >> (half * HalfBits));
        }

        private static bool IsHalfWidth(Operand operand)
        {
            return operand is { Type: OperandType.Constant, Value: HalfBits };
        }

        private static bool TryGetHalf(Operand firstBit, out int half)
        {
            half = firstBit.Value / HalfBits;

            return firstBit is { Type: OperandType.Constant, Value: 0 or HalfBits };
        }

        private static bool IsEmpty(Operand origin)
        {
            return origin is { Type: OperandType.Constant, Value: 0 };
        }
    }
}
