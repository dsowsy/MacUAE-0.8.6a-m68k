/* Portable test adapters for the bank map, trap dispatcher and Toolbox. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t uae_u8;
typedef uint16_t uae_u16;
typedef int16_t uae_s16;
typedef uint32_t uae_u32, uaecptr;
typedef int32_t uae_s32;
#include "kickhle.h"

#define CHIP_SIZE (1024 * 1024)
static uae_u8 chip[CHIP_SIZE], fast[0x20000], rt[0x10000];
static uae_u32 allocated_chipmem = sizeof chip, allocated_fastmem = sizeof fast;
static uaecptr fastmem_start = 0x200000;
static int hole = -1;

typedef struct {
    int (*check)(uaecptr, uae_u32);
    uae_u8 *(*xlateaddr)(uaecptr);
    uae_u16 (*wget)(uaecptr);
} addrbank;

static int chip_check (uaecptr addr, uae_u32 size)
{
    return (addr & (CHIP_SIZE - 1)) + size <= CHIP_SIZE;
}
static uae_u8 *chip_xlate (uaecptr addr) { return chip + (addr & (CHIP_SIZE - 1)); }
static int fast_check (uaecptr addr, uae_u32 size)
{
    return addr - fastmem_start + size <= allocated_fastmem;
}
static uae_u8 *fast_xlate (uaecptr addr) { return fast + addr - fastmem_start; }
static uae_u16 rom_wget (uaecptr addr) { (void)addr; return 0; }
static const addrbank chipmem_bank = {chip_check, chip_xlate, NULL};
static const addrbank fastmem_bank = {fast_check, fast_xlate, NULL};
static const addrbank kickmem_bank = {NULL, NULL, rom_wget};
static const addrbank unmapped = {NULL, NULL, NULL};

static const addrbank *get_test_bank (uaecptr addr)
{
    if ((int)(addr >> 16) == hole)
	return &unmapped;
    if (addr < 2 * CHIP_SIZE) /* include a chip mirror */
	return &chipmem_bank;
    if (addr >= fastmem_start && addr - fastmem_start < sizeof fast)
	return &fastmem_bank;
    return addr >= 0xfc0000 && addr < 0x1000000 ? &kickmem_bank : &unmapped;
}

#define get_mem_bank(a) (*get_test_bank(a))
#include "../src/kickhle_ram.h"

static uaecptr test_pc;
static uae_u32 regs[16];
static int reference_rom = 1;
#define __mac__ 1
#define m68k_getpc() test_pc
#define m68k_setpc(target) (test_pc = (target))
#define m68k_dreg(r, n) ((r)[n])
#define m68k_areg(r, n) ((r)[8 + (n)])
#define kickhle_reference_rom() reference_rom
#define write_log(...) ((void)0)
#define TRAPFLAG_NO_RETVAL 2
#define RTS 0x4e75

static uae_u16 get_word (uaecptr addr) { return chip[addr] * 256U + chip[addr + 1]; }
static uae_u32 get_long (uaecptr addr) { return ((uae_u32)get_word (addr) << 16) | get_word (addr + 2); }
static void put_long (uaecptr a, uae_u32 v)
{
    chip[a] = v >> 24; chip[a + 1] = v >> 16; chip[a + 2] = v >> 8; chip[a + 3] = v;
}

static int rt_pos, rt_str, trap_count;
static uae_u32 (*traps[16])(void);
static int trap_flags[16];
static void dw (uae_u16 v) { rt[rt_pos++] = v >> 8; rt[rt_pos++] = v; }
static void dl (uae_u32 v) { dw (v >> 16); dw (v); }
static void org (uaecptr addr) { rt_pos = addr - 0xf00000; }
static uaecptr here (void) { return 0xf00000 + rt_pos; }
static void align (int n) { rt_pos = (rt_pos + n - 1) & ~(n - 1); }
static uaecptr ds (const char *s)
{
    rt_str -= strlen (s) + 1;
    strcpy ((char *)rt + rt_str, s);
    return 0xf00000 + rt_str;
}
static int deftrap2 (uae_u32 (*fn)(void), int flags, const char *name)
{
    (void)name;
    traps[trap_count] = fn;
    trap_flags[trap_count] = flags;
    return trap_count++;
}
static void calltrap (int n) { dw (0xa000 + n); }

static int mock_blit_available = 1;
void kickhle_mac_move (const uae_u8 *src, uae_u8 *dst, uae_u32 size) { memcpy (dst, src, size); }
int kickhle_mac_blit (const struct kickhle_plane *s, const struct kickhle_plane *d,
		     const struct kickhle_rect *sr, const struct kickhle_rect *dr)
{
    int y, x;
    if (!mock_blit_available)
	return 0;
    for (y = 0; y < sr->height; y++)
	for (x = 0; x < sr->width; x++) {
	    int sx = sr->x + x, dx = dr->x + x;
	    uae_u8 source = s->pixels[(sr->y + y) * s->stride + sx / 8];
	    uae_u8 *dest = &d->pixels[(dr->y + y) * d->stride + dx / 8];
	    unsigned int bit = 0x80 >> (dx & 7);
	    *dest = (source & (0x80 >> (sx & 7))) ? *dest | bit : *dest & ~bit;
	}
    return 1;
}
#include "../src/kickhle.inc"
enum blitter_states bltstate = BLT_done;

/* Accessors for the optional real-ROM CPU runner. */
uae_u8 *test_rt (void) { return rt; }
uae_u8 *test_chip (void) { return chip; }
uae_u32 *test_regs (void) { return regs; }
uaecptr test_trap (int n, uaecptr next)
{
    uae_u32 result;
    assert (n >= 0 && n < trap_count);
    test_pc = next;
    result = traps[n] ();
    if (!(trap_flags[n] & TRAPFLAG_NO_RETVAL))
	regs[0] = result;
    return test_pc;
}
unsigned long test_count (int index, int hits)
{
    return hits ? hle_patches[index].hits : hle_patches[index].misses;
}
uaecptr test_original (int index) { return hle_patches[index].original; }
uaecptr test_base (int index) { return hle_patches[index].base; }
void test_init (void)
{
    rt_pos = 0x10;
    rt_str = 0xff00;
    kickhle_install ();
}

static void test_bitmap (uaecptr a, uaecptr plane)
{
    put_long (a, 0x00040002); /* Four bytes per row, two rows. */
    put_long (a + 4, 0x00010000);
    put_long (a + 8, plane);
}

void test_portable (void)
{
    struct kickhle_rect sr = {3, 0, 5, 1}, dr = {5, 1, 5, 1};
    uae_u8 before[8];

    reference_rom = 0;
    test_init ();
    assert (trap_count == 0);
    reference_rom = 1;
    assert (kickhle_ram_span (0xffff, 2) == chip + 0xffff);
    assert (kickhle_ram_span (0x20ffff, 2) == fast + 0xffff);
    assert (!kickhle_ram_span (CHIP_SIZE - 1, 2));
    assert (!kickhle_ram_span (CHIP_SIZE, 1));
    assert (!kickhle_ram_span (0xf80000, 1));
    assert (!kickhle_ram_span (0x01000010, 1));
    assert (!kickhle_ram_span (8, UINT32_MAX));
    hole = 1;
    assert (!kickhle_ram_span (0xffff, 0x10002));
    hole = -1;
    chip[9] = 123;
    assert (kickhle_copy (9, fastmem_start + 1, 3) && fast[1] == 123);
    assert (!kickhle_copy (9, 10, 3));
    assert (!kickhle_copy (9, 20, 0));

    test_bitmap (0x20, 0x80);
    test_bitmap (0x40, 0xa0);
    chip[0x80] = 0x13;
    memset (chip + 0xa0, 0xff, 8);
    assert (kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0xc0, 1, 0));
    assert (chip[0xa4] == 0xfc && chip[0xa5] == 0xff);
    assert (chip[0xa0] == 0xff && chip[0xa7] == 0xff);
    memcpy (before, chip + 0xa0, sizeof before);
    assert (!kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0xc0, 0, 0));
    assert (!kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0x30, 1, 0));
    assert (!kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0xc0, 1, 0x100));
    assert (!kickhle_copy_bitmap (0x40, 0x40, &sr, &dr, 0xc0, 1, 0));
    dr.x = 28;
    assert (!kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0xc0, 1, 0));
    dr.x = 5;
    mock_blit_available = 0;
    assert (!kickhle_copy_bitmap (0x20, 0x40, &sr, &dr, 0xc0, 0xff, 0));
    mock_blit_available = 1;
    assert (!memcmp (before, chip + 0xa0, sizeof before));
}

int main (void)
{
    test_portable ();
    puts ("Kickstart HLE host tests passed (mock Toolbox).");
    return 0;
}
