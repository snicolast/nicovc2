/* Not part of Musashi: stand-in for its m68kmmu.h (68851/68030 PMMU). This project only
 * runs a plain 68000, which has no MMU. */
uint pmmu_translate_addr(uint addr_in) { return addr_in; }
void m68881_mmu_ops(void) {}
