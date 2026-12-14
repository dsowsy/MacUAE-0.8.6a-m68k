# Kickstart HLE on classic Macintosh

Add `-Y` to `uaerc` to try the native library thunks. The default is off.
This first pass recognizes only the bundled 256 KiB Kickstart 34.5 image
(CRC32 `a348261e` before mirroring). Other ROMs, the ersatz ROM, and
configurations with `-g` keep the existing paths. No guest program or
Workbench patch is needed to install the thunks.

## What goes native

The CPU, chipset, memory map, guest supervisor state and interrupt delivery
remain in UAE. A coldstart resident in the guest runtime ROM area uses Exec
`SetFunction` to install two library vectors. A call reaches a UAE A-line stub
while still in the interpreter. UAE reads the Amiga ABI registers and only
hands checked host pointers and decoded arguments to the Macintosh routines.
On a hit, the guest stub returns with `RTS`. On a miss, the interpreter
continues at the saved vector with the original registers, flags and stack.
The installer does not use UAE's old `CallLib` stack-switching path.

| Guest call | Native operation | When the original is used |
|---|---|---|
| `exec.library/CopyMem` | Memory Manager `BlockMoveData` on System 7.5 or later; `BlockMove` on earlier systems | Zero size, overlap, a non-contiguous or noncanonical span, or anything other than chip or Zorro II fast RAM |
| `graphics.library/BltBitMap` | Basic QuickDraw `CopyBits` in a private monochrome port, directly on guest bitplanes | Anything other than a validated, non-overlapping, in-bounds single-plane `srcCopy` with the full plane enabled; also unsupported flags, strides, masks, and temporary buffers |

Both operations fall back while the emulated Blitter is busy. The blit does
not mirror pixels into a second surface or change the display path: the
emulated chipset still reads guest bitplanes, and the normal renderer still
converts them for the display. HLE is atomic at this boundary and does not
reproduce the instruction-by-instruction timing or DMA side effects of the
original calls.

Check `winuaelogs.txt` for `installed` for each vector. At guest reset or
emulator exit, `native` and `fallback` totals indicate whether the thunks
handled a workload. A fallback is not an error. On a ROM other than the
reference image, expect an `unsupported ROM` message and no native hits.

## Verification

Run the portable checks with a host C compiler:

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude tests/kickhle_host.c -o /tmp/kickhle-host
/tmp/kickhle-host
```

For interpreter-level coldstart and vector tests on Linux, additionally install
`machine68k` in a Python environment, then run:

```sh
cc -std=c99 -Iinclude -shared -fPIC tests/kickhle_host.c -o /tmp/kickhle-host.so
python tests/kickhle_rom.py /tmp/kickhle-host.so
```

This second test runs the actual 68000 guest installer and Kickstart routines
with stubbed peripherals. It checks the original `CopyMem` result against the
installed vector, tests original-vector fallback (including unchanged
registers and flags), and tests reinstall both with intact and rebuilt guest
vectors. Native operations are mocked in both tests; neither test validates
Macintosh QuickDraw or measures its performance.

For the native comparison, build `newm68k/newm68k.mcp` in CodeWarrior on a
classic Macintosh 68k system. Boot the same ROM and disk with RTG off, first
without `-Y`, then with it. Run `amiga/source/hle-smoke.c` as described in its
header and compare the results, including the guard bytes and plane counts.
Check both vectors have nonzero native and fallback counts. Repeat after a
warm reset, and try a different ROM to confirm that the original path remains
available. Use the same host display mode, guest settings, and workload for
both timing runs; compare wall time as well as guest timing and hit rates.

## What to try next

- **Feasible with bounded semantics:** Prove a matching chunky format and
  stride through Picasso96, then render directly into an owned, lockable
  Color QuickDraw PixMap. Compare against the current RTG buffer path. Only an
  RTG surface with matching storage and ownership can bypass conversion or
  copying. Expand QuickDraw fills and raster operations one verified case at
  a time. Copper, sprite, planar, and register-driven DMA workloads still
  need the chipset path.
- **Conditional:** Native math must match each Amiga format, rounding rule,
  and exception behavior. Reuse Macintosh sound, file, and device APIs as
  backends while retaining guest DMA, completion, timing, and interrupt
  semantics. Use documented host APIs and availability checks, not fixed
  Macintosh ROM entry addresses. Profile before replacing hardware paths.
- **Research only:** Shared 68k instructions do not make guest pointers,
  vectors, stacks, or operating-system ABIs interchangeable. Native guest
  instruction execution would need validated or translated user-mode
  blocks, address isolation, MMIO interception, exception ownership, and
  precise guest interrupts. MMU mapping alone cannot provide these. Do not
  run guest code in host supervisor mode or change the Macintosh MMU,
  exception vectors, or interrupt configuration for these thunks.
