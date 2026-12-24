// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using System.Collections.Generic;
using System.Linq;

using static Ryujinx.Graphics.Shader.StructuredIr.AstHelper;

namespace Ryujinx.Graphics.Shader.StructuredIr
{
    // PKP2NX: may the value of a variable be written where the variable is read?
    //
    // That makes the text short and uam's register use low, but the value is then computed later, and maybe more often
    // or not at all. AstOptimizer.CanPropagateExpression says for which expressions the time makes no difference. Two
    // questions are left that depend on the places, and need the tree around them:
    // - A load of memory that the program does write can still move, if nothing on the way there writes it.
    // - A texture read should not end up inside a loop when it was in front of it.
    sealed class ExpressionMotion
    {
        // How much code is looked at for one variable. The largest shaders have variables by the ten thousand, with
        // as much code between definition and use; past this the value stays where it is.
        private const int MaxNodes = 4096;

        private readonly MemoryKinds _written;

        // Expressions do not know the statement they belong to, only statements know their block.
        private readonly Dictionary<IAstNode, IAstNode> _statementOf = [];

        private readonly Stack<IAstNode> _toCheck = new();
        private int _nodesLeft;

        public ExpressionMotion(AstBlock mainBlock, MemoryKinds written)
        {
            _written = written;

            Register(mainBlock);
        }

        public bool MayMove(AstAssignment definition, AstOperand variable)
        {
            IAstNode value = definition.Source;

            if (!AstOptimizer.CanPropagateExpression(value, _written) &&
                !(AstOptimizer.CanPropagateExpression(value, MemoryKinds.None) && IsUndisturbedUntilRead(definition, variable)))
            {
                return false;
            }

            return !ReadsTexture(value) || !EntersLoop(definition, variable);
        }

        // To be told of each value that has moved, and of the nodes that read the variable before.
        public void Moved(IAstNode value, IAstNode[] readers)
        {
            foreach (IAstNode reader in readers)
            {
                if (StatementOf(reader) is IAstNode statement)
                {
                    Register(value, statement);
                }
            }
        }

        private void Register(AstBlock block)
        {
            foreach (IAstNode statement in block)
            {
                if (statement is AstBlock inner)
                {
                    Register(inner.Condition, inner);
                    Register(inner);
                }
                else
                {
                    Register(statement, statement);
                }
            }
        }

        // Operands are left out: there is one object for a variable, however many statements read it.
        private void Register(IAstNode node, IAstNode statement)
        {
            switch (node)
            {
                case AstAssignment assignment:
                    _statementOf[assignment] = statement;
                    Register(assignment.Source, statement);
                    break;

                case AstOperation operation:
                    _statementOf[operation] = statement;

                    foreach (IAstNode source in Sources(operation))
                    {
                        Register(source, statement);
                    }

                    break;
            }
        }

        // A block that reads a variable reads it in its condition and is itself the statement.
        private AstNode StatementOf(IAstNode reader)
        {
            return (reader as AstBlock ?? _statementOf.GetValueOrDefault(reader)) as AstNode;
        }

        private static IEnumerable<IAstNode> Sources(AstOperation operation)
        {
            return Enumerable.Range(0, operation.SourcesCount).Select(operation.GetSource);
        }

        private static bool IsLoop(AstBlock block)
        {
            return block.Type is AstBlockType.While or AstBlockType.DoWhile;
        }

        private static bool ReadsTexture(IAstNode value)
        {
            return value is AstOperation operation &&
                   ((operation.Inst & Instruction.Mask) is
                        Instruction.TextureSample or Instruction.TextureQuerySamples or Instruction.TextureQuerySize ||
                    Sources(operation).Any(ReadsTexture));
        }

        // Whether some reader is in a loop that the definition is not in. A loop's condition counts as in it.
        private bool EntersLoop(AstAssignment definition, AstOperand variable)
        {
            HashSet<AstBlock> common = [.. BlocksFrom(definition.Parent)];

            foreach (IAstNode reader in variable.Uses)
            {
                AstNode statement = StatementOf(reader);

                // Where an unknown statement is cannot be said, so it might be in one.
                if (statement == null ||
                    BlocksFrom(statement as AstBlock ?? statement.Parent).TakeWhile(block => !common.Contains(block)).Any(IsLoop))
                {
                    return true;
                }
            }

            return false;
        }

        private static IEnumerable<AstBlock> BlocksFrom(AstBlock block)
        {
            for (; block != null; block = block.Parent)
            {
                yield return block;
            }
        }

        // Whether all readers would load what the definition loads now.
        private bool IsUndisturbedUntilRead(AstAssignment definition, AstOperand variable)
        {
            _nodesLeft = MaxNodes;

            foreach (IAstNode reader in variable.Uses)
            {
                _toCheck.Clear();

                if (StatementOf(reader) is not AstNode statement || !CollectBetween(definition, statement) || !IsHarmless())
                {
                    return false;
                }
            }

            return true;
        }

        // Puts on the stack what runs after the definition and before the reading statement's own effect. False if there is
        // no single way from one to the other, or if there is too much on it.
        private bool CollectBetween(AstAssignment definition, AstNode statement)
        {
            switch (statement)
            {
                // The condition of a loop is read again after the body has run.
                case AstBlock block when IsLoop(block):
                    return false;

                case AstBlock block:
                    _toCheck.Push(block.Condition);
                    break;

                // Say, a store that stores the value: by the time it writes, all its operands have been read.
                case AstOperation operation:
                    _nodesLeft--;

                    foreach (IAstNode source in Sources(operation))
                    {
                        _toCheck.Push(source);
                    }

                    break;

                default:
                    _toCheck.Push(statement);
                    break;
            }

            // Outwards from the reader, block by block, to the one the definition is in.
            AstNode place = statement;

            while (place.Parent != definition.Parent)
            {
                AstBlock around = place.Parent;

                if (around == null || around.Type == AstBlockType.Main || IsLoop(around) || !CollectStatements(around.First, place))
                {
                    return false;
                }

                _toCheck.Push(around.Condition);
                place = around;
            }

            return CollectStatements(Next(definition), place);
        }

        private bool CollectStatements(IAstNode from, IAstNode end)
        {
            for (IAstNode statement = from; statement != end; statement = Next(statement))
            {
                if (statement == null || _toCheck.Count > _nodesLeft)
                {
                    return false;
                }

                _toCheck.Push(statement);
            }

            return true;
        }

        // Works off the stack with everything inside; false at the first thing that may change a load's result.
        private bool IsHarmless()
        {
            while (_toCheck.TryPop(out IAstNode node))
            {
                if (--_nodesLeft < 0)
                {
                    return false;
                }

                switch (node)
                {
                    case AstBlock block:
                        _toCheck.Push(block.Condition);

                        foreach (IAstNode statement in block)
                        {
                            _toCheck.Push(statement);
                        }

                        break;

                    case AstAssignment assignment:
                        _toCheck.Push(assignment.Source);
                        break;

                    case AstOperation operation:
                        if (IsObstacle(operation))
                        {
                            return false;
                        }

                        foreach (IAstNode source in Sources(operation))
                        {
                            _toCheck.Push(source);
                        }

                        break;
                }
            }

            return _nodesLeft >= 0;
        }

        private bool IsObstacle(AstOperation operation)
        {
            switch (operation.Inst & Instruction.Mask)
            {
                // What a function does is not looked up. After a barrier, other invocations' writes are to be seen.
                case Instruction.Call:
                case Instruction.Barrier:
                case Instruction.GroupMemoryBarrier:
                case Instruction.MemoryBarrier:
                case Instruction.SubgroupBarrier:
                    return true;

                default:
                    return (MemoryEffects.WrittenBy(operation.Inst, operation.StorageKind) & _written) != MemoryKinds.None;
            }
        }
    }
}
