/* The sound program's 68000 code recompiled to C (build/gen_m68k/m68k_gen.c, written by
 * tools/recomp_m68k.py). It works on Musashi's CPU state, so m68kgen_execute() and
 * m68k_execute() can be mixed freely. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define M68KGEN_MISSING 64

/* drop-in replacement for m68k_execute(): translated code where there is some, Musashi's
 * interpreter for any other address */
int m68kgen_execute(int num_cycles);

extern unsigned char *m68kgen_ram, *m68kgen_rom;        /* the board's RAM and program ROM; set before running */
extern const unsigned long long m68kgen_rom_hash;       /* FNV-1a 64 of the program it was made from */
extern const unsigned int m68kgen_instructions;         /* translated instructions */
extern unsigned long long m68kgen_fallbacks;            /* instructions that went to the interpreter */
extern unsigned int m68kgen_missing[M68KGEN_MISSING];   /* their addresses (the first distinct ones) */
extern int m68kgen_missing_count;

#ifdef __cplusplus
}
#endif
