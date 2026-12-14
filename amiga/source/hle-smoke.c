/*
 * Kickstart HLE differential smoke test for the Amiga CLI (68000 or later).
 *
 * Build with a classic Amiga NDK and its library-call headers, for example:
 *     vc +kick13 -O2 -o hle-smoke hle-smoke.c
 * With VBCC, use +kick13 for Workbench 1.3, or +aos68k for 2.x/3.x.
 *
 * For each ROM (e.g. V34.5 or V40), boot the same guest twice with identical
 * MacUAE settings except for -Y: omit it first and add it for the second
 * boot. Keep a ROM-only baseline (no guest patches to the tested vectors).
 * In the Amiga Shell, save the output from each run to a writable volume:
 *     hle-smoke >DH0:hle-off.txt
 *     hle-smoke >DH0:hle-on.txt
 * Compare the two files for that ROM. Both should report PASS and return 0
 * (FAIL returns 20). This tests guest-visible behavior, not whether -Y
 * actually took the fast paths; check emulator-side diagnostics for hits.
 *
 * Optional: run "hle-smoke time" in each boot for batched timings in 50 Hz
 * guest DOS ticks. These extra lines are not part of the diff; a small
 * timing or a zero tick count is not evidence that HLE ran.
 */

#include <stdio.h>
#include <string.h>

#include <exec/memory.h>
#include <graphics/gfx.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>

struct GfxBase *GfxBase;

#define GUARD_BYTES 8
#define COPY_BYTES 512
#define BLOCK_BYTES (GUARD_BYTES + 4 + COPY_BYTES + GUARD_BYTES)
#define PLANE_SPACING 128
#define SRC_WIDTH 53
#define SRC_ROWS 6
#define DST_WIDTH 69
#define DST_ROWS 8

#define COPY_SOURCE 0xc0
#define INVERT_SOURCE 0x30

static UBYTE expected_src[BLOCK_BYTES];
static UBYTE expected_dst[BLOCK_BYTES];

struct BlitCase {
    const char *name;
    WORD sx, sy, dx, dy, width, height;
    BYTE depth;
    UBYTE minterm, mask;
    ULONG planes;
};

static const struct BlitCase blit_cases[] = {
    { "word-aligned", 0, 0, 0, 0, 32, 2, 1, COPY_SOURCE, 1, 1 },
    { "shift-right", 3, 1, 12, 2, 37, 3, 1, COPY_SOURCE, 1, 1 },
    { "shift-left", 13, 1, 4, 3, 35, 3, 1, COPY_SOURCE, 1, 1 },
    { "last-pixel", SRC_WIDTH - 1, SRC_ROWS - 1, DST_WIDTH - 1,
      DST_ROWS - 1, 1, 1, 1, COPY_SOURCE, 1, 1 },
    { "fallback-zero-mask", 3, 1, 12, 2, 37, 3, 1, COPY_SOURCE, 0, 0 },
    { "fallback-invert", 3, 1, 12, 2, 37, 3, 1, INVERT_SOURCE, 1, 1 },
    { "fallback-two-planes", 3, 1, 12, 2, 37, 3, 2, COPY_SOURCE, 3, 2 }
};

static void reset_buffers(UBYTE *src, UBYTE *dst)
{
    unsigned int i;

    for (i = 0; i < BLOCK_BYTES; ++i) {
        src[i] = expected_src[i] = (UBYTE)((i * 197 + (i >> 2) * 55) ^ (i * 13));
        dst[i] = expected_dst[i] = (UBYTE)((i * 37 + (i >> 1) * 9) ^ 0xad);
    }
}

static int check_block(const char *test, const char *side,
                       const UBYTE *actual, const UBYTE *want)
{
    unsigned int i;

    for (i = 0; i < BLOCK_BYTES; ++i) {
        if (actual[i] != want[i]) {
            printf("%s: %s byte %u is %02x, expected %02x\n", test, side, i,
                   (unsigned int)actual[i], (unsigned int)want[i]);
            return 0;
        }
    }
    return 1;
}

static int check_buffers(const char *name, const UBYTE *src, const UBYTE *dst)
{
    int ok = check_block(name, "source", src, expected_src);

    /* Check every byte, including untouched rows, row padding and guards. */
    return check_block(name, "destination", dst, expected_dst) && ok;
}

static int test_copy(const char *name, UBYTE *src, UBYTE *dst,
                     unsigned int soff, unsigned int doff, ULONG count)
{
    ULONG i;
    int ok;

    reset_buffers(src, dst);
    for (i = 0; i < count; ++i)
        expected_dst[doff + i] = expected_src[soff + i];
    CopyMem(src + soff, dst + doff, count);
    ok = check_buffers(name, src, dst);
    printf("CopyMem %s: %s\n", name, ok ? "ok" : "FAIL");
    return ok;
}

static void init_bitmap(struct BitMap *bm, BYTE depth, UWORD width,
                        UWORD rows, UBYTE *block)
{
    int p;

    memset(bm, 0, sizeof(*bm));
    InitBitMap(bm, depth, width, rows);
    for (p = 0; p < depth; ++p)
        bm->Planes[p] = block + GUARD_BYTES + p * PLANE_SPACING;
}

static void expect_blit(const struct BlitCase *c, UWORD sstride, UWORD dstride)
{
    const UBYTE *srow;
    UBYTE *drow;
    int p, x, y, sx, dx;
    unsigned int smask, dmask;
    int bit;

    for (p = 0; p < c->depth; ++p) {
        if (!(c->mask & (1U << p)))
            continue;
        for (y = 0; y < c->height; ++y) {
            srow = expected_src + GUARD_BYTES + p * PLANE_SPACING +
                   (c->sy + y) * sstride;
            drow = expected_dst + GUARD_BYTES + p * PLANE_SPACING +
                   (c->dy + y) * dstride;
            for (x = 0; x < c->width; ++x) {
                sx = c->sx + x;
                dx = c->dx + x;
                smask = 0x80U >> (sx & 7);
                dmask = 0x80U >> (dx & 7);
                bit = (srow[sx / 8] & smask) != 0;
                if (c->minterm == INVERT_SOURCE)
                    bit = !bit;
                if (bit)
                    drow[dx / 8] |= dmask;
                else
                    drow[dx / 8] &= ~dmask;
            }
        }
    }
}

static int test_blit(const struct BlitCase *c, UBYTE *src, UBYTE *dst)
{
    struct BitMap sbm, dbm;
    ULONG planes;
    int ok;

    reset_buffers(src, dst);
    init_bitmap(&sbm, c->depth, SRC_WIDTH, SRC_ROWS, src);
    init_bitmap(&dbm, c->depth, DST_WIDTH, DST_ROWS, dst);
    expect_blit(c, sbm.BytesPerRow, dbm.BytesPerRow);
    planes = BltBitMap(&sbm, c->sx, c->sy, &dbm, c->dx, c->dy, c->width,
                       c->height, c->minterm, c->mask, NULL);
    /* The real ROM may return while the blitter still owns these planes. */
    WaitBlit();
    ok = check_buffers(c->name, src, dst);
    ok = (planes == c->planes) && ok;
    printf("BltBitMap %s: %s (planes %lu, expected %lu)\n",
           c->name, ok ? "ok" : "FAIL", (unsigned long)planes,
           (unsigned long)c->planes);
    return ok;
}

static long ticks_elapsed(const struct DateStamp *start, const struct DateStamp *end)
{
    return ((end->ds_Days - start->ds_Days) * 1440L +
            end->ds_Minute - start->ds_Minute) * (60L * TICKS_PER_SECOND) +
           end->ds_Tick - start->ds_Tick;
}

static void time_calls(UBYTE *src, UBYTE *dst)
{
    const struct BlitCase *c = &blit_cases[1];
    struct DateStamp start, end;
    struct BitMap sbm, dbm;
    unsigned int i;

    DateStamp(&start);
    for (i = 0; i < 4096; ++i)
        CopyMem(src + GUARD_BYTES, dst + GUARD_BYTES, COPY_BYTES);
    DateStamp(&end);
    printf("Timing: 4096 x CopyMem (%u bytes): %ld ticks\n",
           (unsigned int)COPY_BYTES, ticks_elapsed(&start, &end));

    init_bitmap(&sbm, 1, SRC_WIDTH, SRC_ROWS, src);
    init_bitmap(&dbm, 1, DST_WIDTH, DST_ROWS, dst);
    DateStamp(&start);
    for (i = 0; i < 4096; ++i) {
        BltBitMap(&sbm, c->sx, c->sy, &dbm, c->dx, c->dy, c->width,
                  c->height, COPY_SOURCE, 1, NULL);
        WaitBlit();
    }
    DateStamp(&end);
    printf("Timing: 4096 x BltBitMap + WaitBlit (%d x %d): %ld ticks\n",
           (int)c->width, (int)c->height, ticks_elapsed(&start, &end));
}

int main(int argc, char **argv)
{
    UBYTE *src, *dst;
    unsigned int i;
    int ok = 0;

    if (argc > 2 || (argc == 2 && strcmp(argv[1], "time") != 0)) {
        puts("Usage: hle-smoke [time]");
        return 20;
    }
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 0);
    if (!GfxBase) {
        puts("FAIL: could not open graphics.library");
        return 20;
    }

    /* Both the CPU and the real-ROM blitter must be able to access these. */
    src = AllocMem(BLOCK_BYTES, MEMF_CHIP);
    dst = AllocMem(BLOCK_BYTES, MEMF_CHIP);
    if (src && dst) {
        ok = test_copy("aligned", src, dst, GUARD_BYTES, GUARD_BYTES, COPY_BYTES);
        ok = test_copy("misaligned", src, dst, GUARD_BYTES + 1,
                       GUARD_BYTES + 2, 127) && ok;
        ok = test_copy("zero-size", src, dst, GUARD_BYTES + 3,
                       GUARD_BYTES + 1, 0) && ok;

        for (i = 0; i < sizeof(blit_cases) / sizeof(blit_cases[0]); ++i)
            ok = test_blit(&blit_cases[i], src, dst) && ok;
        if (ok && argc == 2)
            time_calls(src, dst);
    } else {
        puts("Could not allocate chip RAM buffers");
    }

    if (dst)
        FreeMem(dst, BLOCK_BYTES);
    if (src)
        FreeMem(src, BLOCK_BYTES);
    CloseLibrary((struct Library *)GfxBase);
    puts(ok ? "PASS" : "FAIL");
    return ok ? 0 : 20;
}
