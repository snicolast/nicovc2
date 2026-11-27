// license:BSD-3-Clause
// copyright-holders:ElSemi, R. Belmont
/* SCSP effects DSP, from MAME (src/devices/sound/scspdsp.h). The MAME address space is
 * replaced by ScspMem, the sound RAM as the 68000 sees it (big-endian). The program is taken
 * apart once (Decode) instead of at every sample, with the same results. */
#pragma once
#include <cstdint>

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t;
using s8 = int8_t; using s16 = int16_t; using s32 = int32_t;

struct ScspMem
{
	u8 *ram = nullptr;
	u32 mask = 0;
	u8 read_byte(u32 a) const { return ram[a & mask]; }
	u16 read_word(u32 a) const { a &= mask & ~1u; return u16(ram[a] << 8 | ram[a + 1]); }
	void write_word(u32 a, u16 v) { a &= mask & ~1u; ram[a] = u8(v >> 8); ram[a + 1] = u8(v); }
};

//the DSP Context
struct SCSPDSP
{
//Config
	ScspMem *space;
	u32 RBP; //Ring buf pointer
	u32 RBL; //Delay ram (Ring buffer) size in words

//context

	s16 COEF[64];     //16 bit signed
	u16 MADRS[32];   //offsets (in words), 16 bit
	u16 MPRO[128*4]; //128 steps 64 bit
	s32 TEMP[128];    //TEMP regs,24 bit signed
	s32 MEMS[32]; //MEMS regs,24 bit signed
	u32 DEC;

//input
	s32 MIXS[16]; //MIXS, 24 bit signed
	s16 EXTS[2];  //External inputs (CDDA)    16 bit signed

//output
	s16 EFREG[16];    //EFREG, 16 bit signed

	bool Stopped;
	int LastStep;

	// MPRO taken apart once, not at every sample (Decode, after MPRO changes): each step's
	// fields, and the indexes its writes go to, a spare slot when the step does not write
	struct Op
	{
		u8 IRA, IWX, TRA, TWA, COEF, MASA, EWX, SHIFT, YSEL;
		bool IWSAME, TWT, XSEL, BSEL, YRL, ADRL, MRD, MWT, NOFL, TABLE, NXADR, FRCL;
		s32 NEG, KEEPB, ADREB;   // masks: 0 or ~0
	};
	Op Ops[128];
	int BadStep;    // the first step whose input does not exist: Step stops there
	bool Decoded;   // Ops and BadStep match MPRO
	void Decode();

	void Init();
	void SetSample(s32 sample, s32 SEL, s32 MXL);
	void Step();
	void Start();
};
