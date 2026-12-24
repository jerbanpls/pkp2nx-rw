// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.Translation;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Instructions
{
    static partial class InstEmit
    {
        // PKP2NX: PRMT with a selector known now. Compilers use it to move halves and to shift by whole bytes, so neighbours
        // in the result were mostly neighbours before. Such a group moves with one shift: 0x5432, which makes a word of
        // the high half of a and the low half of c, is (a >> 16) | (c << 16). uam does not find that by itself when each byte is
        // taken out and put in alone.
        private static Operand PermuteBytes(EmitterContext context, Operand a, Operand c, int selector)
        {
            // A digit of the selector: the byte in bits 0 and 1, bit 2 for c, bit 3 for eight copies of the byte's sign.
            int Digit(int index) => (selector >> (index * 4)) & 0xf;

            Operand result = Const(0);
            int to = 0;

            while (to < 4)
            {
                int digit = Digit(to);
                int from = digit & 3;
                bool sign = (digit & 8) != 0;
                Operand source = (digit & 4) != 0 ? c : a;
                int count = 1;

                // A group ends with its source: from byte 3 there is no next byte, as digit + 1 would be another source's.
                while (!sign && from + count < 4 && to + count < 4 && Digit(to + count) == digit + count)
                {
                    count++;
                }

                Operand moved = sign
                    ? CopyOfSign(context, source, from, to)
                    : MoveBytes(context, source, from, to, count);

                result = context.BitwiseOr(result, moved);
                to += count;
            }

            return result;
        }

        private static Operand CopyOfSign(EmitterContext context, Operand source, int from, int to)
        {
            Operand value = context.BitfieldExtractU32(source, Const(from * 8), Const(8));
            Operand spread = context.ShiftRightS32(context.ShiftLeft(value, Const(24)), Const(31));

            return context.ShiftLeft(context.BitwiseAnd(spread, Const(0xff)), Const(to * 8));
        }

        private static Operand MoveBytes(EmitterContext context, Operand source, int from, int to, int count)
        {
            int distance = (to - from) * 8;
            uint wanted = (uint)((1ul << (count * 8)) - 1) << (to * 8);
            uint arriving = uint.MaxValue;

            if (distance > 0)
            {
                source = context.ShiftLeft(source, Const(distance));
                arriving <<= distance;
            }
            else if (distance < 0)
            {
                source = context.ShiftRightU32(source, Const(-distance));
                arriving >>= -distance;
            }

            // At the ends of the word the shift has taken the other bytes away already.
            return arriving == wanted ? source : context.BitwiseAnd(source, Const((int)wanted));
        }
    }
}
