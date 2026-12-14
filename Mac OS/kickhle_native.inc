/* Host half of the thunk, built into an existing CodeWarrior source unit. */
#include <Gestalt.h>
#include <Memory.h>
#include <QuickDraw.h>

static GrafPort kickhle_port;
static int kickhle_port_open;

void kickhle_mac_move (const uae_u8 *src, uae_u8 *dst, uae_u32 bytes)
{
    static int data_move = -1;

    if (data_move < 0) {
	long version = 0;
	data_move = Gestalt (gestaltSystemVersion, &version) == noErr
	    && (version & 0xffffL) >= 0x0750;
    }
    if (data_move)
	BlockMoveData ((Ptr)src, (Ptr)dst, (Size)bytes);
    else
	BlockMove ((Ptr)src, (Ptr)dst, (Size)bytes);
}

int kickhle_mac_blit (const struct kickhle_plane *src, const struct kickhle_plane *dst,
		     const struct kickhle_rect *sr, const struct kickhle_rect *dr)
{
    GrafPtr saved_port;
    BitMap source, dest;
    Rect from, to;

    GetPort (&saved_port);
    if (!kickhle_port_open) {
	OpenPort (&kickhle_port);
	if (!kickhle_port.visRgn || !kickhle_port.clipRgn) {
	    if (kickhle_port.visRgn)
		DisposeRgn (kickhle_port.visRgn);
	    if (kickhle_port.clipRgn)
		DisposeRgn (kickhle_port.clipRgn);
	    SetPort (saved_port);
	    return 0;
	}
	ForeColor (blackColor);
	BackColor (whiteColor);
	kickhle_port_open = 1;
    }

    source.baseAddr = (Ptr)src->pixels;
    source.rowBytes = src->stride;
    SetRect (&source.bounds, 0, 0, src->stride * 8, src->rows);
    dest.baseAddr = (Ptr)dst->pixels;
    dest.rowBytes = dst->stride;
    SetRect (&dest.bounds, 0, 0, dst->stride * 8, dst->rows);
    SetRect (&from, sr->x, sr->y, sr->x + sr->width, sr->y + sr->height);
    SetRect (&to, dr->x, dr->y, dr->x + dr->width, dr->y + dr->height);

    /* A private monochrome port keeps display palette, clip, and window
     * visibility out of the copy. Neither the port nor QuickDraw owns RAM. */
    SetPort (&kickhle_port);
    SetPortBits (&dest);
    kickhle_port.portRect = dest.bounds;
    RectRgn (kickhle_port.visRgn, &dest.bounds);
    RectRgn (kickhle_port.clipRgn, &dest.bounds);
    CopyBits (&source, &kickhle_port.portBits, &from, &to, srcCopy, NULL);
    SetPortBits (&qd.screenBits); /* Do not retain guest buffers across calls. */
    SetPort (saved_port);
    return 1;
}

void kickhle_shutdown (void)
{
    if (kickhle_port_open) {
	ClosePort (&kickhle_port);
	kickhle_port_open = 0;
    }
}
