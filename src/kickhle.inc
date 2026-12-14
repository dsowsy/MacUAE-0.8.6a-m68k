/*
 * Classic Mac Kickstart HLE. Included by gfxlib.c so the existing binary
 * CodeWarrior projects don't need another translation unit.
 */
#ifdef __mac__
#include "blitter.h"
#include "kickhle.h"
#include "kickhle_ops.h"

enum {
    HLE_COPYMEM,
    HLE_BLTBITMAP,
    HLE_PATCH_COUNT
};

struct hle_patch {
    const char *name;
    int lvo;
    uaecptr stub, prepare_pc, confirm_pc;
    uaecptr base, original;
    int active;
    unsigned long hits, misses;
};

static struct hle_patch hle_patches[HLE_PATCH_COUNT] = {
    { "CopyMem", -624, 0, 0, 0, 0, 0, 0, 0, 0 },
    { "BltBitMap", -30, 0, 0, 0, 0, 0, 0, 0, 0 }
};

static const int hle_exec_vectors[] = {
    -120, -126, -420, -552, -414 /* Disable, Enable, SetFunction, Open/CloseLibrary */
};
static uaecptr hle_init_pc;

static uaecptr hle_vector (uaecptr base, int lvo)
{
    unsigned int negsize = -lvo;
    uaecptr entry = base - negsize;

    if ((base & 1) || base < negsize || !kickhle_ram_span (entry, 6)
	|| !kickhle_ram_span (base, 24)
	|| get_word (base + 16) < negsize || get_word (base + 20) != 34
	|| get_word (entry) != 0x4ef9) /* JMP abs.l */
	return 0;
    return get_long (entry + 2);
}

static int hle_kick_entry (uaecptr pc)
{
    /* This reference ROM is linked at FC0000, not its F80000 mirror. */
    return pc >= 0xfc0000 && pc <= 0xfffffe && !(pc & 1)
	&& get_mem_bank (pc).wget == kickmem_bank.wget;
}

static uae_u32 hle_check_exec (void)
{
    uaecptr base = m68k_areg (regs, 6);
    unsigned int i;

    if (m68k_getpc () != hle_init_pc || !base)
	return 0;
    for (i = 0; i < sizeof hle_exec_vectors / sizeof hle_exec_vectors[0]; i++)
	if (!hle_kick_entry (hle_vector (base, hle_exec_vectors[i])))
	    return 0;
    return 1;
}

/* The guest calls Disable/Enable around preparation and SetFunction. Publish
 * the fallback before patching so even a call made by SetFunction can chain. */
static uae_u32 hle_prepare (void)
{
    uaecptr pc = m68k_getpc (), base = m68k_areg (regs, 1);
    int i;

    for (i = 0; i < HLE_PATCH_COUNT; i++) {
	struct hle_patch *p = &hle_patches[i];
	uaecptr original;

	if (pc != p->prepare_pc)
	    continue;
	original = hle_vector (base, p->lvo);
	if (original == p->stub && p->base == base && p->original)
	    return 0; /* The resident can be invoked again on a warm boot. */
	if (!hle_kick_entry (original)) {
	    write_log ("Kickstart HLE: skipped %s (unsupported vector).\n", p->name);
	    return 0;
	}
	p->active = 0;
	p->base = base;
	p->original = original;
	m68k_areg (regs, 0) = (uae_s32)p->lvo;
	return p->stub;
    }
    return 0;
}

static uae_u32 hle_confirm (void)
{
    int i;

    for (i = 0; i < HLE_PATCH_COUNT; i++) {
	struct hle_patch *p = &hle_patches[i];

	if (m68k_getpc () == p->confirm_pc) {
	    p->active = p->original && p->original == m68k_dreg (regs, 0)
		&& hle_vector (p->base, p->lvo) == p->stub;
	    write_log ("Kickstart HLE: %s %s.\n", p->name,
		       p->active ? "installed" : "not enabled (SetFunction verification failed)");
	    break;
	}
    }
    return 0;
}

static int kickhle_blit (void)
{
    struct kickhle_rect src, dst;

    src.x = (uae_s16)m68k_dreg (regs, 0);
    src.y = (uae_s16)m68k_dreg (regs, 1);
    dst.x = (uae_s16)m68k_dreg (regs, 2);
    dst.y = (uae_s16)m68k_dreg (regs, 3);
    src.width = dst.width = (uae_s16)m68k_dreg (regs, 4);
    src.height = dst.height = (uae_s16)m68k_dreg (regs, 5);
    return kickhle_copy_bitmap (m68k_areg (regs, 0), m68k_areg (regs, 1),
				&src, &dst, (uae_u8)m68k_dreg (regs, 6),
				(uae_u8)m68k_dreg (regs, 7), m68k_areg (regs, 2));
}

/* Synchronous traps don't touch the guest stack or flags. In particular a
 * decline must branch to the original with all input registers unchanged. */
static uae_u32 hle_dispatch (int id)
{
    struct hle_patch *p = &hle_patches[id];

    if (m68k_getpc () != p->stub + 2 || !p->original)
	return 0;
    if (p->active && m68k_areg (regs, 6) == p->base && bltstate == BLT_done) {
	if (id == HLE_COPYMEM
	    ? kickhle_copy (m68k_areg (regs, 0), m68k_areg (regs, 1), m68k_dreg (regs, 0))
	    : kickhle_blit ()) {
	    p->hits++;
	    if (id == HLE_BLTBITMAP)
		m68k_dreg (regs, 0) = 1; /* One plane participated. */
	    return 0; /* Execute the stub's guest RTS. */
	}
    }
    p->misses++;
    m68k_setpc (p->original);
    return 0;
}

static uae_u32 hle_copymem_trap (void) { return hle_dispatch (HLE_COPYMEM); }
static uae_u32 hle_bltbitmap_trap (void) { return hle_dispatch (HLE_BLTBITMAP); }

/* Emit 68000 code rather than calling back into the guest from a host trap.
 * The resident runs after graphics.library (priority 65 in this ROM) and
 * before Intuition. Registers saved here are the resident caller's registers,
 * not those of callers of the installed vectors. */
#include "kickhle_guest.h"

void kickhle_install (void)
{
    uaecptr first, end, name, ident, gfx_name;
    int prep_trap, confirm_trap, init_trap, i;

    if (!kickhle_reference_rom ()) {
	write_log ("Kickstart HLE: unsupported ROM; using original vectors.\n");
	return;
    }
    align (2);
    for (i = 0; i < HLE_PATCH_COUNT; i++) {
	hle_patches[i].stub = here ();
	calltrap (deftrap2 (i == HLE_COPYMEM ? hle_copymem_trap : hle_bltbitmap_trap,
			    TRAPFLAG_NO_RETVAL, ""));
	dw (RTS);
    }
    prep_trap = deftrap2 (hle_prepare, 0, "");
    confirm_trap = deftrap2 (hle_confirm, TRAPFLAG_NO_RETVAL, "");
    init_trap = deftrap2 (hle_check_exec, 0, "");
    name = ds ("UAEkickhle.resource");
    ident = ds ("UAE Kickstart HLE 0.1");
    gfx_name = ds ("graphics.library");

    first = here ();
    dw (0x4afc); dl (first); dl (0);	/* RTC_MATCH, self, end (backpatched) */
    dw (0x0101); dw (0x0840);		/* RTF_COLDSTART, v1, NT_RESOURCE, pri 64 */
    dl (name); dl (ident); dl (here () + 4);
    hle_emit_init (gfx_name, init_trap, prep_trap, confirm_trap);
    end = here ();
    org (first + 6); dl (end); org (end);
}

void kickhle_report (void)
{
    int i;
    for (i = 0; i < HLE_PATCH_COUNT; i++) {
	struct hle_patch *p = &hle_patches[i];
	if (p->hits || p->misses)
	    write_log ("Kickstart HLE %s: %lu native, %lu fallback.\n",
		       p->name, p->hits, p->misses);
	p->hits = p->misses = 0;
    }
}
#else
void kickhle_install (void) { write_log ("Kickstart HLE requires classic Macintosh Toolbox APIs.\n"); }
void kickhle_report (void) {}
void kickhle_shutdown (void) {}
#endif
