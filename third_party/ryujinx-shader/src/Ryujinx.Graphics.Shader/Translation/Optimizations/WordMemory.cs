// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Translation.Optimizations
{
    // PKP2NX: one 32-bit word of memory, however the host reaches it. The helper functions of GlobalToStorage do the same
    // things to a word whether it is an element of a storage buffer or lies behind a pointer.
    abstract class WordMemory
    {
        protected EmitterContext Context { get; }

        protected WordMemory(EmitterContext context)
        {
            Context = context;
        }

        public abstract Operand Load();

        public abstract void Store(Operand value);

        // Gives the word from before. A compare-and-swap takes the expected word and the new one, the others one operand.
        public abstract Operand Atomic(Instruction inst, params Operand[] operands);

        // Loads this word and those after it. The first is returned, the others are left in the array in local memory.
        public abstract Operand LoadRun(int count, int restArray);

        // Stores the low bits of the value in a part of the word. Its other bits may be another invocation's, stored at
        // the same moment, so the word is never written back whole: one atomic takes the old bits out and a second puts
        // the new ones in. The usual loop around a compare-and-swap would do as well on paper, but it only ends
        // when a load sees what the atomics see. The Switch 1's GPU hung in such a loop, in Donkey Kong Bananza's
        // geometry shader that packs 16-bit indices. Between the two atomics the part reads as 0, and invocations that store
        // different values in the same part can leave a blend of them.
        public void StorePart(Operand value, Operand firstBit, int bits)
        {
            Operand part = Const((1 << bits) - 1);
            Operand others = Context.BitwiseNot(Context.ShiftLeft(part, firstBit));

            Atomic(Instruction.AtomicAnd, others);

            Operand moved = Context.ShiftLeft(Context.BitwiseAnd(value, part), firstBit);

            Atomic(Instruction.AtomicOr, moved);
        }
    }

    // PKP2NX: an element of a storage buffer's array of words.
    sealed class BufferWord : WordMemory
    {
        private readonly int _binding;
        private readonly Operand _index;

        public BufferWord(EmitterContext context, int binding, Operand index) : base(context)
        {
            _binding = binding;
            _index = index;
        }

        public override Operand Load()
        {
            return Load(_index);
        }

        public override void Store(Operand value)
        {
            Context.Store(StorageKind.StorageBuffer, _binding, Const(0), _index, value);
        }

        public override Operand Atomic(Instruction inst, params Operand[] operands)
        {
            return Context.Add(inst, StorageKind.StorageBuffer, Local(), [Const(_binding), Const(0), _index, .. operands]);
        }

        public override Operand LoadRun(int count, int restArray)
        {
            for (int place = 0; place < count - 1; place++)
            {
                Operand next = Load(Context.IAdd(_index, Const(place + 1)));

                Context.Store(StorageKind.LocalMemory, restArray, Const(place), next);
            }

            return Load();
        }

        private Operand Load(Operand index)
        {
            return Context.Load(StorageKind.StorageBuffer, _binding, Const(0), index);
        }
    }

    // A word behind a physical address, for hosts that have pointers. The operations are nxnative's.
    sealed class PointerWord : WordMemory
    {
        private readonly Operand _low;
        private readonly Operand _high;

        public PointerWord(EmitterContext context, Operand low, Operand high) : base(context)
        {
            _low = low;
            _high = high;
        }

        public override Operand Load()
        {
            return Context.Load(StorageKind.GlobalMemory, _low, _high);
        }

        public override void Store(Operand value)
        {
            Context.Store(StorageKind.GlobalMemory, _low, _high, value);
        }

        public override Operand Atomic(Instruction inst, params Operand[] operands)
        {
            return Context.Add(inst, StorageKind.GlobalMemory, Local(), [_low, _high, .. operands]);
        }

        // All the words in one vector load. Such a load is aligned to its size on the GPU, and every entry starts and ends on
        // a pool's 4 KiB boundary (nvn_mtl.m gmem_map), so the first word's entry holds them all. Ocarina of Time's foliage mesh
        // shaders read 464 of their 506 raw words as 116 such loads, which Metal's compiler kept as four word
        // loads each, every one through a pointer of its own: one vector load each took the frame's GPU time from 17.0 to
        // 13.9 ms on an M4 Pro (nxnative, docs/reference/shaders.md)
        public override Operand LoadRun(int count, int restArray)
        {
            return Context.Add(Instruction.Load, StorageKind.GlobalMemoryVector, Local(), _low, _high, Const(count), Const(restArray));
        }
    }
}
