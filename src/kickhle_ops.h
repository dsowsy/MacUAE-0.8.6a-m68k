/* Validation and marshalling shared by the runtime and the portable tests. */
static int hle_overlap (uaecptr a, uae_u32 asize, uaecptr b, uae_u32 bsize)
{
    return a <= b ? b - a < asize : a - b < bsize;
}

static int kickhle_copy (uaecptr src, uaecptr dst, uae_u32 size)
{
    uae_u8 *source, *dest;

    if (!size || hle_overlap (src, size, dst, size))
	return 0;
    source = kickhle_ram_span (src, size);
    dest = kickhle_ram_span (dst, size);
    if (!source || !dest)
	return 0;
    kickhle_mac_move (source, dest, size);
    return 1;
}

/* Amiga struct BitMap: UWORD BytesPerRow, UWORD Rows, UBYTE Flags,
 * UBYTE Depth, UWORD pad, and the Plane pointer array. Read only Plane[0]. */
#define HLE_BITMAP_USED 12

static int hle_plane (uaecptr bitmap, struct kickhle_plane *plane)
{
    const uae_u8 *p;

    if (!bitmap || (bitmap & 1))
	return 0;
    p = kickhle_ram_span (bitmap, HLE_BITMAP_USED);
    if (!p || p[4] != 0 || p[5] != 1 || p[6] || p[7])
	return 0;
    plane->stride = p[0] * 256U + p[1];
    plane->rows = p[2] * 256U + p[3];
    plane->addr = ((uae_u32)p[8] << 24) | ((uae_u32)p[9] << 16)
	| ((uae_u32)p[10] << 8) | p[11];
    if (!plane->stride || (plane->stride & 1) || plane->stride > 4094
	|| !plane->rows || plane->rows > 32767 || !plane->addr || (plane->addr & 1))
	return 0;
    plane->size = (uae_u32)plane->stride * plane->rows;
    plane->pixels = kickhle_ram_span (plane->addr, plane->size);
    return plane->pixels != NULL;
}

static int hle_in_plane (const struct kickhle_plane *plane, const struct kickhle_rect *r)
{
    unsigned long right, bottom;

    if (r->x < 0 || r->y < 0 || r->width < 1 || r->height < 1
	|| r->width > 976 || r->height > 1023)
	return 0;
    right = (unsigned long)r->x + r->width;
    bottom = (unsigned long)r->y + r->height;
    return right <= plane->stride * 8UL && bottom <= plane->rows
	&& (bottom - 1) * plane->stride + ((right - 1) / 16) * 2 <= 32767;
}

static int kickhle_copy_bitmap (uaecptr src, uaecptr dst, const struct kickhle_rect *sr,
			       const struct kickhle_rect *dr, uae_u8 minterm,
			       uae_u8 mask, uaecptr temp)
{
    struct kickhle_plane source, dest;

    if (minterm != 0xc0 || (mask != 1 && mask != 0xff) || temp
	|| sr->width != dr->width || sr->height != dr->height
	|| !hle_plane (src, &source) || !hle_plane (dst, &dest)
	|| !hle_in_plane (&source, sr) || !hle_in_plane (&dest, dr)
	|| hle_overlap (source.addr, source.size, dest.addr, dest.size)
	|| hle_overlap (dst, HLE_BITMAP_USED, dest.addr, dest.size)
	|| hle_overlap (src, HLE_BITMAP_USED, dest.addr, dest.size))
	return 0;
    return kickhle_mac_blit (&source, &dest, sr, dr);
}
