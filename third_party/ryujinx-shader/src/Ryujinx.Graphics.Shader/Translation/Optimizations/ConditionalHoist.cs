// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System.Collections.Generic;
using System.Linq;

namespace Ryujinx.Graphics.Shader.Translation.Optimizations
{
    // PKP2NX: takes the branch away from a few cheap instructions that a predicate guards.
    //
    // The decoder turns "@P0 IADD R4, ..." into a branch around a block with one addition. If nothing gave R4 a value
    // before, the program does not care what is in it when P0 is false, and the merge says so: its other value is
    // Undefined. Written as GLSL that is a variable, an if and an assignment, for which uam makes a zero, a predicated
    // addition and predicated moves. Any value will do where the program does not care, so why not the sum: the addition
    // is done always, its result replaces the merge, and the branch has nothing left to go around.
    //
    // This must not cost time in the warps that would have skipped the block. uam does not branch around a block either
    // when it has up to 4 instructions (12, unless the condition compares constants) but predicates each of them, and a
    // predicated instruction takes its slot all the same. So blocks above that size stay as they are, and Price says what
    // an operation counts. Nothing moves that another lane or another shader could notice, or that reads memory they write.
    static class ConditionalHoist
    {
        private const int Budget = 4;
        private const int MaxEarlierBlocks = 8;

        // A block that is skipped when Branch is taken, and where both ways meet again.
        private readonly record struct Detour(Operation Branch, BasicBlock Block, BasicBlock Merge)
        {
            public static Detour? From(BasicBlock head)
            {
                BasicBlock block = head.Next;
                BasicBlock merge = head.Branch;

                bool found = head.GetLastOp() is Operation { Inst: Instruction.BranchIfFalse or Instruction.BranchIfTrue } &&
                             block != null &&
                             merge != null &&
                             merge != head &&
                             block.Next == merge &&
                             !block.HasBranch &&
                             block.Predecessors.Count == 1 &&
                             merge.Predecessors.Count == 2;

                return found ? new Detour((Operation)head.GetLastOp(), block, merge) : null;
            }

            // Whether the other detour is taken exactly when this one is. The condition is one value that never changes.
            public bool SameConditionAs(Detour other)
            {
                return Branch.Inst == other.Branch.Inst && Branch.GetSource(0) == other.Branch.GetSource(0);
            }
        }

        public static bool RunPass(BasicBlock head)
        {
            if (Detour.From(head) is not Detour detour || !IsCheap(detour.Block))
            {
                return false;
            }

            List<(PhiNode Phi, Operand Value)> merged = [];

            foreach (PhiNode phi in detour.Merge.Operations.OfType<PhiNode>())
            {
                if (ValueWithoutBranch(phi, detour) is not Operand value)
                {
                    return false;
                }

                merged.Add((phi, value));
            }

            // Code further on may read a result only through the merge: anything else means that the value is
            // needed in a place this pass does not understand.
            HashSet<INode> readers = [.. detour.Block.Operations, .. merged.Select(m => m.Phi)];

            if (!detour.Block.Operations.All(node => StaysAmong(node, readers)))
            {
                return false;
            }

            while (detour.Block.Operations.First is LinkedListNode<INode> first)
            {
                detour.Block.Operations.Remove(first);
                head.Operations.AddBefore(head.Operations.Last, first);
            }

            foreach ((PhiNode phi, Operand value) in merged)
            {
                Replace(phi.Dest, value);
                Optimizer.RemoveNode(detour.Merge, detour.Merge.Operations.Find(phi));
            }

            Optimizer.RemoveNode(head, head.Operations.Last);

            // From here on there is one way: head, the block that is empty now, merge.
            head.Branch = null;
            detour.Merge.ImmediateDominator = detour.Block;

            return true;
        }

        private static bool IsCheap(BasicBlock block)
        {
            int left = Budget;

            foreach (INode node in block.Operations)
            {
                if (node is not Operation operation || Price(operation) is not int price || price > left)
                {
                    return false;
                }

                left -= price;
            }

            return true;
        }

        private static bool StaysAmong(INode node, HashSet<INode> readers)
        {
            for (int index = 0; index < node.DestsCount; index++)
            {
                if (node.GetDest(index) is Operand result &&
                    (result.Type != OperandType.LocalVariable || !readers.IsSupersetOf(result.UseOps)))
                {
                    return false;
                }
            }

            return true;
        }

        private static void Replace(Operand old, Operand value)
        {
            foreach (INode reader in old.UseOps.ToArray())
            {
                for (int index = 0; index < reader.SourcesCount; index++)
                {
                    if (reader.GetSource(index) == old)
                    {
                        reader.SetSource(index, value);
                    }
                }
            }
        }

        // What a phi of the merge is once its block always runs; null if the skipping way has a value of its own.
        private static Operand ValueWithoutBranch(PhiNode phi, Detour detour)
        {
            // One source: the value comes from above the branch and is the same both ways.
            if (phi.SourcesCount == 1)
            {
                return phi.GetSource(0);
            }

            int side = SourceFrom(phi, detour.Block);

            if (side < 0)
            {
                return null;
            }

            Operand value = phi.GetSource(side);
            Operand skipped = phi.GetSource(1 - side);

            return skipped == value || IsUndefinedIfSkipped(skipped, detour) ? value : null;
        }

        // The index of the source that belongs to the block, of two; -1 without one. Ssa.FindDefinition labels a source with
        // the block that defines the value, not with the predecessor it comes in from. For the skipped block the
        // two are the same, as also a value that nothing defines gets the predecessor's label.
        private static int SourceFrom(PhiNode phi, BasicBlock block)
        {
            if (phi.SourcesCount != 2)
            {
                return -1;
            }

            return phi.GetBlock(0) == block ? 0 : phi.GetBlock(1) == block ? 1 : -1;
        }

        // Several instructions in a row under one predicate make several detours in a row. A value from an earlier one is
        // still Undefined if this one is skipped, because that one was too. It stays provable only as long as the
        // earlier merges exist, which is why the caller goes from the last block to the first.
        private static bool IsUndefinedIfSkipped(Operand value, Detour detour)
        {
            for (int left = MaxEarlierBlocks; value.Type != OperandType.Undefined; left--)
            {
                if (left == 0 || value.Type != OperandType.LocalVariable || value.AsgOp is not PhiNode { SourcesCount: 2 } phi)
                {
                    return false;
                }

                int side = IsEarlier(phi.GetBlock(0), detour) ? 0 : IsEarlier(phi.GetBlock(1), detour) ? 1 : -1;

                if (side < 0)
                {
                    return false;
                }

                value = phi.GetSource(1 - side);
            }

            return true;
        }

        private static bool IsEarlier(BasicBlock block, Detour detour)
        {
            return block.Predecessors.Count == 1 &&
                   Detour.From(block.Predecessors[0]) is Detour earlier &&
                   earlier.Block == block &&
                   earlier.SameConditionAs(detour);
        }

        // About how many Maxwell instructions uam makes of an operation; null for one that may not move at all. That is
        // everything with an effect, reads of textures, buffers and other lanes, and what becomes a long
        // sequence: 64-bit arithmetic, integer division and the high half of a product.
        private static int? Price(Operation operation)
        {
            if ((operation.Inst & Instruction.FP64) != 0)
            {
                return null;
            }

            return (operation.Inst & Instruction.Mask) switch
            {
                Instruction.Copy => 0,

                Instruction.Load => operation.StorageKind switch
                {
                    StorageKind.ConstantBuffer or StorageKind.Input or StorageKind.InputPerPatch => 1,
                    _ => null,
                },

                // Arithmetic
                Instruction.Add or Instruction.Subtract or Instruction.Multiply or Instruction.FusedMultiplyAdd or
                Instruction.Negate or Instruction.Absolute or
                Instruction.Minimum or Instruction.MinimumU32 or Instruction.Maximum or Instruction.MaximumU32 or
                Instruction.LogarithmB2 or Instruction.ReciprocalSquareRoot => 1,

                Instruction.Clamp or Instruction.ClampU32 or
                Instruction.SquareRoot or Instruction.ExponentB2 or Instruction.Sine or Instruction.Cosine => 2,

                Instruction.Divide => (operation.Inst & Instruction.FP32) != 0 ? 2 : null,

                // Conversions
                Instruction.Floor or Instruction.Ceiling or Instruction.Round or Instruction.Truncate or
                Instruction.ConvertFP32ToS32 or Instruction.ConvertFP32ToU32 or
                Instruction.ConvertS32ToFP32 or Instruction.ConvertU32ToFP32 or
                Instruction.PackDouble2x32 or Instruction.UnpackDouble2x32 or Instruction.VectorExtract => 1,

                Instruction.UnpackHalf2x16 => 2,
                Instruction.PackHalf2x16 => 3,

                // Bits
                Instruction.BitwiseAnd or Instruction.BitwiseOr or Instruction.BitwiseExclusiveOr or Instruction.BitwiseNot or
                Instruction.ShiftLeft or Instruction.ShiftRightS32 or Instruction.ShiftRightU32 or
                Instruction.BitfieldExtractS32 or Instruction.BitfieldExtractU32 or Instruction.BitfieldInsert or
                Instruction.BitfieldReverse or Instruction.BitCount => 1,

                Instruction.FindLSB or Instruction.FindMSBS32 or Instruction.FindMSBU32 => 2,

                // Conditions
                Instruction.CompareEqual or Instruction.CompareNotEqual or
                Instruction.CompareLess or Instruction.CompareLessU32 or
                Instruction.CompareLessOrEqual or Instruction.CompareLessOrEqualU32 or
                Instruction.CompareGreater or Instruction.CompareGreaterU32 or
                Instruction.CompareGreaterOrEqual or Instruction.CompareGreaterOrEqualU32 or
                Instruction.IsNan or Instruction.ConditionalSelect or
                Instruction.LogicalAnd or Instruction.LogicalOr or Instruction.LogicalExclusiveOr or Instruction.LogicalNot => 1,

                _ => null,
            };
        }
    }
}
