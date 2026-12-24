// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System;
using System.Collections.Generic;
using System.Linq;

namespace Ryujinx.Graphics.Shader.StructuredIr
{
    // PKP2NX: memory a shader can write, by who sees it. All that lies in the game's memory is one kind: a
    // storage buffer, a pointer and an image may be different names for the same bytes.
    [Flags]
    enum MemoryKinds
    {
        None = 0,
        Game = 1 << 0,
        Shared = 1 << 1,
        Local = 1 << 2,
        Every = Game | Shared | Local,
    }

    // PKP2NX: which loads always give the same value, so that it does not matter when they run.
    static class MemoryEffects
    {
        // The kinds that a program writes anywhere, its helper functions included. The code of a program is also the code of
        // the invocations that run beside this one: a kind that is not here keeps its contents while the shader runs.
        public static MemoryKinds WrittenBy(IReadOnlyList<Function> functions)
        {
            return functions
                .SelectMany(function => function.Blocks)
                .SelectMany(block => block.Operations)
                .OfType<Operation>()
                .Aggregate(MemoryKinds.None, (kinds, operation) => kinds | WrittenBy(operation));
        }

        private static MemoryKinds WrittenBy(Operation operation)
        {
            return (operation.Inst & Instruction.Mask) switch
            {
                // Calls of the host with addresses of their own
                Instruction.MatrixLoad or Instruction.MatrixMultiplyAdd => MemoryKinds.Every,

                // It returns one word and leaves the others in an array in local memory
                Instruction.Load when operation.StorageKind == StorageKind.GlobalMemoryVector => MemoryKinds.Local,

                Instruction inst => WrittenBy(inst, operation.StorageKind),
            };
        }

        public static MemoryKinds WrittenBy(Instruction inst, StorageKind storageKind)
        {
            inst &= Instruction.Mask;

            if (inst.IsImageStore())
            {
                return MemoryKinds.Game;
            }

            return inst == Instruction.Store || inst.IsAtomic() ? KindOf(storageKind) : MemoryKinds.None;
        }

        // Whether a load has one value for the whole run, in a program that writes those kinds.
        public static bool IsConstantLoad(StorageKind storageKind, MemoryKinds written)
        {
            switch (storageKind)
            {
                case StorageKind.ConstantBuffer:
                case StorageKind.Input:
                case StorageKind.InputPerPatch:
                    return true;

                // Outputs are variables. The vector load does more than load.
                case StorageKind.Output:
                case StorageKind.OutputPerPatch:
                case StorageKind.GlobalMemoryVector:
                    return false;

                default:
                    return (KindOf(storageKind) & written) == MemoryKinds.None;
            }
        }

        private static MemoryKinds KindOf(StorageKind storageKind)
        {
            switch (storageKind)
            {
                case StorageKind.Output:
                case StorageKind.OutputPerPatch:
                    return MemoryKinds.None;

                case StorageKind.LocalMemory:
                    return MemoryKinds.Local;

                case StorageKind.SharedMemory:
                case StorageKind.SharedMemory8:
                case StorageKind.SharedMemory16:
                    return MemoryKinds.Shared;

                case StorageKind.StorageBuffer:
                case StorageKind.GlobalMemory:
                case StorageKind.GlobalMemoryS8:
                case StorageKind.GlobalMemoryS16:
                case StorageKind.GlobalMemoryU8:
                case StorageKind.GlobalMemoryU16:
                    return MemoryKinds.Game;

                default:
                    return MemoryKinds.Every;
            }
        }
    }
}
