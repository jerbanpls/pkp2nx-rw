# deko3d 0.5.0: one patch and a few additions

The runtime links devkitPro's `deko3d` package, version 0.5.0. This folder
holds what it changes of it:

| File | Whose |
|---|---|
| `source/`, `LICENSE` | deko3d's `dk_cmdbuf.cpp` and the private headers that our file includes, unchanged, tag `v0.5.0` (commit `5cc144d`) of <https://github.com/devkitPro/deko3d>. Licence: zlib |
| `cmdbuf-clear.patch` | ours, GPL-3.0-or-later; the lines of deko3d in it are under the zlib licence |
| `o2n_dk_extra.cpp` | ours, GPL-3.0-or-later |

`app/Makefile` builds `dk_cmdbuf.cpp` with the patch and links it before the
library, which then has nothing left to add for it. Two functions of the
library are wrapped by the linker (`--wrap`): every call goes to ours in
`o2n_dk_extra.cpp`, and that calls the library's. The headers must be of the
same version as the installed package.

## What is wrong in 0.5.0

- **`CmdBuf::clear()` loses memory.** A command buffer keeps fences, compute
  calls and the like in blocks of 1 KiB, in a list. When the buffer is
  cleared, the list should go to the spare blocks, but only its newest block
  got there. The runtime clears a buffer at every submit, so a game with
  compute shaders filled the runtime's whole memory within minutes. The patch
  moves the blocks over one by one. At the start the runtime checks that a
  second round takes no new memory: "command buffer clear check passed" in
  the log.
- **A large depth target stops the GPU.** The register for the size of a
  layer in the depth cache (zcull) takes 16 bits. An 8192x8192 target needs
  0x10000, and the GPU answers that with an error. The console's own NVN
  writes the low 16 bits, and so does the wrapper of
  `Device::calcZcullStorageInfo`. In the log: "zcull size check passed".
- **Scaled copies mix in a dark edge.** deko3d tells the 2D engine an image's
  width rounded up to whole tiles. A filtered copy then reads past the edge of
  the picture. The wrapper of `Blit2DEngine` gives it the real width; the
  engine works out the tiles for itself.

## What is missing in 0.5.0

- **A slice of a 3D image as a target.** deko3d never writes the register for
  a target's first layer, so every draw went into slice 0.
  `o2nCmdBufSetColorTargetLayer` writes it.
- **Drawing on a condition.** `o2nCmdBufSetRenderCondition` sets the 3D
  engine's own condition, for NVN's `SetRenderEnableConditional`.
- **What a fence waits for.** `o2n_dk_fence_semaphore` gives the word in
  memory and the value, so that a game thread can look for itself and needs
  no call to the runtime's service thread.

Mesa's nouveau driver was the source for the register numbers of the first
two (`NVC0_3D_RT_BASE_LAYER`, `NVC0_3D_RT_ARRAY_MODE`, `NVC0_3D_COND_*`).
