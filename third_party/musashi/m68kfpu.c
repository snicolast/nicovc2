/* Not part of Musashi: stand-in for its m68kfpu.c. This project only runs a plain 68000
 * (the Model 2 sound CPU), which has no FPU, so the 68040 FPU entry points do nothing. */
void m68040_fpu_op0(void) {}
void m68040_fpu_op1(void) {}
