/* Guest-side code generator, using autoconf's runtime ROM emitter. */
static void hle_emit_exec_call (int lvo)
{
    dw (0x4eae); dw ((uae_u16)lvo);	/* jsr lvo(a6) */
}

static uaecptr hle_emit_beq (void)
{
    uaecptr displacement;

    dw (0x6700);			/* beq.w */
    displacement = here ();
    dw (0);
    return displacement;
}

static void hle_resolve_branch (uaecptr displacement, uaecptr target)
{
    uaecptr end = here ();

    org (displacement); dw ((uae_u16)(target - displacement)); org (end);
}

static void hle_emit_set_function (struct hle_patch *p, int prep_trap, int confirm_trap)
{
    uaecptr skip;

    calltrap (prep_trap); p->prepare_pc = here ();
    dw (0x4a80);			/* tst.l d0 (replacement or zero) */
    skip = hle_emit_beq ();
    hle_emit_exec_call (-420);		/* SetFunction(A1 library, A0 offset, D0 stub) */
    calltrap (confirm_trap); p->confirm_pc = here ();
    hle_resolve_branch (skip, here ());
}

static void hle_emit_init (uaecptr gfx_name, int init_trap, int prep_trap, int confirm_trap)
{
    uaecptr no_exec, no_graphics;

    dw (0x48e7); dw (0xc0c2);		/* movem.l d0-d1/a0-a1/a6,-(sp) */
    dw (0x2c78); dw (4);		/* movea.l $4.w,a6 */
    calltrap (init_trap); hle_init_pc = here ();
    dw (0x4a80);			/* tst.l d0 */
    no_exec = hle_emit_beq ();

    hle_emit_exec_call (-120);		/* Disable */
    dw (0x224e);			/* movea.l a6,a1 */
    hle_emit_set_function (&hle_patches[HLE_COPYMEM], prep_trap, confirm_trap);
    hle_emit_exec_call (-126);		/* Enable */

    dw (0x43f9); dl (gfx_name);		/* lea graphics_name.l,a1 */
    dw (0x7022);			/* moveq #34,d0 */
    hle_emit_exec_call (-552);		/* OpenLibrary */
    dw (0x4a80);
    no_graphics = hle_emit_beq ();
    dw (0x2f00);			/* move.l d0,-(sp) */
    hle_emit_exec_call (-120);
    dw (0x2257);			/* movea.l (sp),a1 */
    hle_emit_set_function (&hle_patches[HLE_BLTBITMAP], prep_trap, confirm_trap);
    hle_emit_exec_call (-126);
    dw (0x225f);			/* movea.l (sp)+,a1 */
    hle_emit_exec_call (-414);		/* CloseLibrary */

    hle_resolve_branch (no_exec, here ());
    hle_resolve_branch (no_graphics, here ());
    dw (0x4cdf); dw (0x4303);		/* movem.l (sp)+,d0-d1/a0-a1/a6 */
    dw (0x7000);			/* moveq #0,d0 (no library base to return) */
    dw (RTS);
}
