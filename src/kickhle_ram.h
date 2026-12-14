/* Deliberately narrower than valid_address(): canonical chip and Zorro II
 * fast RAM only, never mirrors, ROM, devices, RTG, or overlaid pages. */
uae_u8 *kickhle_ram_span (uaecptr addr, uae_u32 size)
{
    const addrbank *bank;
    uaecptr end, page;

    if (!size || addr >= 0x1000000 || size > 0x1000000 - addr)
	return NULL;
    end = addr + size - 1;
    bank = &get_mem_bank (addr);
    if (bank->check == chipmem_bank.check) {
	if (end >= allocated_chipmem)
	    return NULL;
    } else if (bank->check == fastmem_bank.check) {
	if (addr < fastmem_start || end - fastmem_start >= allocated_fastmem)
	    return NULL;
    } else
	return NULL;

    /* A bank's check() validates the backing store but not the live map. */
    for (page = (addr & ~0xffffUL) + 0x10000; page <= end; page += 0x10000)
	if (get_mem_bank (page).check != bank->check)
	    return NULL;
    if (!bank->check (addr, size))
	return NULL;
    return bank->xlateaddr (addr);
}
