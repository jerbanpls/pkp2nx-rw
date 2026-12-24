// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System.Collections.Generic;
using System.Linq;

using static Ryujinx.Graphics.Shader.IntermediateRepresentation.OperandHelper;

namespace Ryujinx.Graphics.Shader.Translation.Optimizations
{
    // PKP2NX: IGpuAccessor.QueryHostMergeU16Triples, the three 16-bit indices of a triangle stored at once.
    //
    // A shader that culls triangles writes those it keeps to an index buffer, three half words in a row, and each alone costs
    // two atomics (WordMemory.StorePart). Six bytes from an even address always hold one whole word, though:
    //
    //     address & 2     words
    //     0               | first  second |  third  ....  |
    //     2               | ....   first  |  second third |
    //
    // Nobody else writes to the whole one, so a plain store does; only the half word that is left needs the atomics.
    static partial class GlobalToStorage
    {
        private const int HalfWordsOfTriangle = 3;
        private const int MaxOperationsBetween = 64;
        private const int MaxOffsetSteps = 16;

        // A 16-bit store to the buffer Target, Distance bytes from Base (null: from the buffer's start).
        private readonly record struct HalfWordStore(LinkedListNode<INode> Node, SearchResult Buffer, Operand Base, int Distance)
        {
            public uint Target => PackCbSlotAndOffset(Buffer.SbCbSlot, Buffer.SbCbOffset, Buffer.Handle);

            public Operand Value => Node.Value.GetSource(Node.Value.SourcesCount - 1);

            public bool IsNear(HalfWordStore other)
            {
                return Target == other.Target && Base == other.Base;
            }
        }

        // If the store at node and the two after it are the half words of one triangle, they become a call where the last one
        // was. Returns the call, or null when everything stays as it is.
        private static LinkedListNode<INode> MergeTriangle(
            GtsContext gtsContext,
            ResourceManager resourceManager,
            BasicBlock block,
            LinkedListNode<INode> node)
        {
            List<HalfWordStore> found = FindTriangle(gtsContext, block, node);

            if (found == null)
            {
                return null;
            }

            HalfWordStore[] inOrder = [.. found.OrderBy(store => store.Distance)];
            HalfWordStore first = inOrder[0];

            if (inOrder[1].Distance != first.Distance + 2 || inOrder[2].Distance != first.Distance + 4)
            {
                return null;
            }

            if (!gtsContext.TriangleFunctions.TryGetValue(first.Target, out int functionId))
            {
                if (!resourceManager.TryGetStorageBufferBinding(first.Buffer.SbCbSlot, first.Buffer.SbCbOffset, write: true, out int binding))
                {
                    return null;
                }

                functionId = gtsContext.AddTriangleFunction(first.Target, CreateTriangleFunction(binding, first.Buffer));
            }

            // All three values are known at the last store.
            LinkedListNode<INode> last = found[^1].Node;
            Operand offset;

            if (first.Base == null)
            {
                offset = Const(first.Distance);
            }
            else if (first.Distance == 0)
            {
                offset = first.Base;
            }
            else
            {
                offset = Local();
                last.List.AddBefore(last, new Operation(Instruction.Add, offset, first.Base, Const(first.Distance)));
            }

            Operand[] arguments = [Const(functionId), offset, .. inOrder.Select(store => store.Value)];
            LinkedListNode<INode> call = last.List.AddBefore(last, new Operation(Instruction.Call, null, arguments));

            foreach (HalfWordStore store in found)
            {
                Utils.DeleteNode(store.Node, (Operation)store.Node.Value);
            }

            return call;
        }

        // The store at node and the next two, in the order of the code; null if they do not go to one place, or if
        // something stands between them that a store may not trade places with.
        private static List<HalfWordStore> FindTriangle(GtsContext gtsContext, BasicBlock block, LinkedListNode<INode> node)
        {
            if (DescribeHalfWordStore(gtsContext, block, node) is not HalfWordStore first)
            {
                return null;
            }

            List<HalfWordStore> found = [first];
            LinkedListNode<INode> current = node.Next;

            for (int left = MaxOperationsBetween; left > 0 && current != null; left--, current = current.Next)
            {
                if (current.Value is not Operation operation)
                {
                    return null;
                }

                if (!IsHalfWordStore(operation))
                {
                    if (!CanTradePlacesWithStore(operation))
                    {
                        return null;
                    }

                    continue;
                }

                if (DescribeHalfWordStore(gtsContext, block, current) is not HalfWordStore store || !store.IsNear(first))
                {
                    return null;
                }

                found.Add(store);

                if (found.Count == HalfWordsOfTriangle)
                {
                    return found;
                }
            }

            return null;
        }

        private static bool IsHalfWordStore(Operation operation)
        {
            return operation is { Inst: Instruction.Store, StorageKind: StorageKind.GlobalMemoryS16 or StorageKind.GlobalMemoryU16 };
        }

        private static HalfWordStore? DescribeHalfWordStore(GtsContext gtsContext, BasicBlock block, LinkedListNode<INode> node)
        {
            SearchResult buffer = FindUniqueBaseAddressCb(gtsContext, block, node.Value.GetSource(0), needsOffset: true);

            if (!buffer.Found || buffer.Offset == null)
            {
                return null;
            }

            // The compiler of the Switch 2 computes one address and adds 2 and 4 to it in registers of their own. Walking back
            // over that leads all three stores to the same operand.
            Operand from = buffer.Offset;
            int distance = buffer.ConstOffset;

            for (int left = MaxOffsetSteps; left > 0; left--)
            {
                if (from.Type == OperandType.Constant)
                {
                    distance += from.Value;
                    from = null;
                    break;
                }

                (Operand source, int added) = StepBack(from);

                if (source == null)
                {
                    break;
                }

                from = source;
                distance += added;
            }

            return new HalfWordStore(node, buffer, from, distance);
        }

        // The operand a value is a copy of, or a sum of with a constant, and that constant; null for any other value.
        private static (Operand Source, int Added) StepBack(Operand value)
        {
            if (value.AsgOp is Operation { Inst: Instruction.Copy } copy)
            {
                return (copy.GetSource(0), 0);
            }

            if (value.AsgOp is Operation { Inst: Instruction.Add } sum)
            {
                (Operand a, Operand b) = (sum.GetSource(0), sum.GetSource(1));

                if (b.Type == OperandType.Constant)
                {
                    return (a, b.Value);
                }

                if (a.Type == OperandType.Constant)
                {
                    return (b, a.Value);
                }
            }

            return (null, 0);
        }

        // Whether nobody can tell if the operation ran before or after a store to global memory. What a shader reads as its
        // input, and what it writes as its output, is in registers.
        private static bool CanTradePlacesWithStore(Operation operation)
        {
            Instruction inst = operation.Inst & Instruction.Mask;

            switch (inst)
            {
                case Instruction.Load:
                case Instruction.Store:
                    return operation.StorageKind is
                        StorageKind.ConstantBuffer or
                        StorageKind.Input or
                        StorageKind.InputPerPatch or
                        StorageKind.Output or
                        StorageKind.OutputPerPatch;

                // Touches memory, or may
                case Instruction.Call:
                case Instruction.MatrixLoad:
                case Instruction.MatrixMultiplyAdd:
                case Instruction.TextureSample:

                // Puts memory accesses in an order
                case Instruction.Barrier:
                case Instruction.FSIBegin:
                case Instruction.FSIEnd:
                case Instruction.GroupMemoryBarrier:
                case Instruction.MemoryBarrier:
                case Instruction.SubgroupBarrier:

                // Leaves the block, the invocation or the vertex
                case Instruction.Branch:
                case Instruction.BranchIfFalse:
                case Instruction.BranchIfTrue:
                case Instruction.Discard:
                case Instruction.EmitVertex:
                case Instruction.EndPrimitive:
                case Instruction.LoopBreak:
                case Instruction.LoopContinue:
                case Instruction.MarkLabel:
                case Instruction.Return:
                    return false;
            }

            return !inst.IsAtomic() && !inst.IsImage() && !inst.IsTextureQuery();
        }

        // void StoreU16x3(offset, first, second, third), by the table at the top of this file. The GPU has no 16-bit stores at odd
        // addresses, so bit 1 of the offset is all there is to tell apart.
        private static Function CreateTriangleFunction(int binding, SearchResult buffer)
        {
            EmitterContext context = new();

            Operand HalfWord(int argument) => context.BitwiseAnd(Argument(argument), Const(ushort.MaxValue));
            Operand Join(Operand low, Operand high) => context.BitwiseOr(low, context.ShiftLeft(high, Const(16)));
            Operand WordAt(Operand address) => context.ShiftRightU32(address, Const(2));

            Operand offset = Argument(0);
            Operand first = HalfWord(1);
            Operand second = HalfWord(2);
            Operand third = HalfWord(3);

            Operand odd = context.BitwiseAnd(offset, Const(2));
            Operand startsInMiddle = context.ICompareNotEqual(odd, Const(0));

            Operand whole = context.ConditionalSelect(startsInMiddle, Join(second, third), Join(first, second));

            // The second half word is in the whole word either way.
            new BufferWord(context, binding, WordAt(context.IAdd(offset, Const(2)))).Store(whole);

            Operand restOffset = context.ConditionalSelect(startsInMiddle, offset, context.IAdd(offset, Const(4)));
            BufferWord rest = new(context, binding, WordAt(restOffset));
            Operand restValue = context.ConditionalSelect(startsInMiddle, first, third);

            // odd is 0 or 2, the first bit of the half word 0 or 16.
            rest.StorePart(restValue, context.ShiftLeft(odd, Const(3)), 16);

            context.Return();

            return new Function(
                ControlFlowGraph.Create(context.GetOperations()).Blocks,
                $"StoreU16x3_c{buffer.SbCbSlot}o{buffer.SbCbOffset}{(buffer.Handle ? "h" : "")}",
                returnsValue: false,
                inArgumentsCount: 1 + HalfWordsOfTriangle,
                outArgumentsCount: 0);
        }
    }
}
