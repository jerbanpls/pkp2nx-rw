# The shader library

A Switch 2 game brings compiled shaders for a GPU the Switch 1 does not have.
The code in this folder turns such a shader back into source text. It runs on the
PC while a shader pack is made: `tools/shaders/xlate/` is the program around it,
and uam compiles the text it writes. No part of it goes to the console.

## Whose code it is

| Layer | Source | Licence |
|---|---|---|
| The library: `Ryujinx.Graphics.Shader`, `Ryujinx.Common`, `Spv.Generator` | Ryujinx 1.3.2 | MIT, `LICENSE.txt` and `src/Spv.Generator/LICENSE` |
| The Switch 2 instruction set (files with `Ampere` in the name) and many fixes | nxnative, `dm/third_party/ryujinx` at commit `4258c22a`, the state copied here | MIT, `LICENSE-nxnative.txt` |
| What uam and the Switch 1 need, marked `PKP2NX:` in the code, and the files listed below | PKP2NX | GPL-3.0-or-later, `LICENSE` at the top of the repository |
| The first form of those changes, and what is left of it | Ounce2NX, where PKP2NX began | MIT, `LICENSE.Ounce2NX` at the top of the repository |

PKP2NX's own files, each with its licence in the first line, are:

- `CodeGen/Glsl/IndexedFragmentInputs.cs`
- `Instructions/InstEmitAmpereBytes.cs`
- `StructuredIr/ExpressionMotion.cs` and `MemoryEffects.cs`
- `Translation/Optimizations/`: `ConditionalHoist.cs`, `ConstantBufferIndex.cs`,
  `GlobalToStorage.IndexTriples.cs`, `HalfFloats.cs` and `WordMemory.cs`

Some of what these places need was nxnative's idea or is its code, under its
licence, and says so where it stands:

- the shuffle helpers in `Translation/HelperFunctionManager.cs`, after its later
  commit `fb18e83a`
- the rule for the interpolation of indexed pixel shader inputs, after `a7df99f8`
- in `StructuredIr/`, which expressions may move to their use, that an assignment
  nobody reads keeps its side effects, and by-reference arguments (`AddressTaken`)
- the question to the host whether gather offsets may be variable

The project file spells out the resource names of the GLSL helper files, because
MSBuild shortens them when the repository is reached through a linked folder.
`scripts/build-shader-tools.sh` checks that the names are right.

## Differences from nxnative

nxnative writes SPIR-V and keeps the original meaning of each shader; here the output is
GLSL for uam. Paths are below `src/Ryujinx.Graphics.Shader/`. The comment at each
place has the details; this is a map to find it.

### Wrong results without it

| Where | Rule |
|---|---|
| `CodeGen/Glsl/Instructions/InstGen.cs` | Negations carry their own parentheses. A negated float is `-(x)`, so that zero gets its sign too. |
| `CodeGen/Glsl/Instructions/InstGenHelper.cs` | Float sums and products keep the order of the shader; only integer and logical chains lose parentheses. A warp barrier is a shared memory barrier, since GLSL for uam has no other. |
| `CodeGen/Glsl/Declarations.cs` | Indexed pixel shader inputs keep the interpolation of each location. Colour targets of which only some components are written say so to uam. |
| `StructuredIr/AstOptimizer.cs`, `MemoryEffects.cs` | Atomics stay even if nobody uses the result, and stay where they are. Reads of other lanes are never moved into a condition. |
| `StructuredIr/InstructionInfo.cs` | A texture size query may have three integer operands: with separate handles, texture and sampler come before the level. |
| `Instructions/InstEmitMemory.cs` | Compare-and-swap loops start from an atomic read. An ordinary one may be stale for ever and hang the GPU. |
| `Instructions/InstEmitAmpereMem.cs` | Where the job says so, an array sample of a texture with one layer reads layer 0. |
| `Translation/Optimizations/GlobalToStorage.cs`, `WordMemory.cs` | An access matched to a buffer at run time counts from the buffer's real address (shader packs from before this rule count from the address rounded down to 16 bytes). Stores of 8 and 16 bits are an atomic AND and OR, not a loop. Addresses that belong to no known buffer go through a "window" buffer. |

### Less work for the GPU

| Where | Saving |
|---|---|
| `Translation/Optimizations/ConditionalHoist.cs` | Up to four cheap instructions behind a predicate run always, when the skipped path leaves the result undefined. |
| `Translation/Optimizations/ConstantBufferIndex.cs` | Constants at a run-time address that is a multiple of 16 are read as whole vectors with a fixed component. |
| `Translation/Optimizations/Optimizer.cs`, `HalfFloats.cs` | Recognises the Switch 2 compiler's masks for derivatives, both operand orders of the perspective multiply, and half floats that are packed only to be unpacked. |
| `Translation/Optimizations/Simplification.cs` | A choice between two constants that is then compared with zero is the condition itself, or its opposite. |
| `Instructions/InstEmitAmpereAlu.cs`, `InstEmitAmpereBytes.cs` | `PRMT` with a fixed selector moves runs of bytes at once; `PLOP3` tables use the short forms that `LOP3` has. |
| `StructuredIr/ExpressionMotion.cs` | Texture reads that need no derivative stand where their value is used, unless a write or a loop lies between. |

### Questions to the host

`tools/shaders/xlate/Accessor.Host.cs` has the answers, and `IGpuAccessor.cs` a
longer explanation of each question.

| `QueryHost...` | If true |
|---|---|
| `FlushesGraphicsCompareDenormals` | Comparisons outside compute shaders leave the flush of tiny values to uam. |
| `NegatedFloatCompareIsUnordered` | "Less or not a number" is written as "not greater or equal", and `isnan(x)` as `x != x`. |
| `NeverScalesRenderTargets` | No code for other render scales than 1. |
| `BindlessPoolHandles` | Textures from the game's pools are named by one combined handle. |
| `GeometryShaderPassthroughPragma` | Pass-through geometry shaders are marked for uam instead of imitated. |
| `RawWindow` | The window buffer above is there. |
| `MergeU16Triples` | Three neighbouring 16-bit stores become one plain store and one half-word store (`GlobalToStorage.IndexTriples.cs`). |
| `ConditionalHoist` | The pass of that name runs. |
| `LoopGuard` | A loop ends after 2^20 rounds at the latest. |

`o2n_xlate selftest` checks the `PLOP3` tables, the half float folding and the
size query. How to build it is in [docs/building.md](../../docs/building.md).
