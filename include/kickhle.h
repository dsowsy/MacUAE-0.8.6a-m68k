#ifndef UAE_KICKHLE_H
#define UAE_KICKHLE_H

/* Decoded host view of a single guest bitplane, not an Amiga struct cast. */
struct kickhle_plane {
    uae_u8 *pixels;
    uaecptr addr;
    uae_u32 size;
    unsigned int stride, rows;
};

struct kickhle_rect {
    int x, y, width, height;
};

extern void kickhle_mac_move (const uae_u8 *src, uae_u8 *dst, uae_u32 bytes);
extern int kickhle_mac_blit (const struct kickhle_plane *src,
			    const struct kickhle_plane *dst,
			    const struct kickhle_rect *sr, const struct kickhle_rect *dr);

#endif
