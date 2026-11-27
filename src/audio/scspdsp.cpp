// license:BSD-3-Clause
// copyright-holders:ElSemi, R. Belmont
#include "scspdsp.h"

#include <cstring>
#include <algorithm>
#include <iterator>
#include <bit>

#define BIT(x, n) (((x) >> (n)) & 1)

using s64 = int64_t;
static inline s32 sext(s32 v, int bits) { return s32(u32(v) << (32 - bits)) >> (32 - bits); }


namespace {

u16 PACK(s32 val)
{
	int const sign = BIT(val, 23);
	u32 temp = (val ^ (val << 1)) & 0xFFFFFF;
	// the leading zeros of the 24-bit temp, at most 12
	int const exponent = std::min(12, std::countl_zero(temp << 8));
	if (exponent < 12)
		val = (val << exponent) & 0x3FFFFF;
	else
		val <<= 11;
	val >>= 11;
	val &= 0x7FF;
	val |= sign << 15;
	val |= exponent << 11;

	return u16(val);
}

static s32 UNPACK(u16 val)
{
	int const sign = BIT(val, 15);
	int exponent = (val >> 11) & 0xF;
	int const mantissa = val & 0x7FF;
	s32 uval = mantissa << 11;
	if (exponent > 11)
	{
		exponent = 11;
		uval |= sign << 22;
	}
	else
	{
		uval |= (sign ^ 1) << 22;
	}
	uval |= sign << 23;
	uval <<= 8;
	uval >>= 8;
	uval >>= exponent;

	return uval;
}

} // anonymous namespace


void SCSPDSP::Init()
{
	std::memset(this, 0, sizeof(*this));
	RBL = (8*1024); // Initial RBL is 0
	Stopped = true;
}

void SCSPDSP::Step()
{
	if (Stopped)
		return;
	if (!Decoded)
		Decode();

	std::fill(std::begin(EFREG), std::end(EFREG), 0);

	s32 ACC = 0;    //26 bit
	s32 MEMVAL = 0;
	s32 FRC_REG = 0;    //13 bit
	s32 Y_REG = 0;      //24 bit
	u32 ADRS_REG = 0;  //13 bit
	// kept in locals: the sound RAM written below could be any of these as far as the compiler knows
	u32 const dec = DEC;
	u32 const ring = RBL - 1, base = RBP << 12;
	s32 *const temp = TEMP, *const mems = MEMS;
	s32 const *const mixs = MIXS;
	s16 const *const coef = this->COEF;
	u16 const *const madrs = MADRS;
	s16 *const efreg = EFREG;
	u8 *const ram = space->ram;
	u32 const mask = space->mask & ~1u;
	s32 const exts0 = EXTS[0] << 8, exts1 = EXTS[1] << 8;

	int const steps = std::min(LastStep, BadStep);
	Op const *op = Ops;
	for (int step = 0; step < steps; ++step, ++op)
	{
		//INPUTS RW
		u32 const IRA = op->IRA;
		s32 INPUTS; // 24-bit
		if (IRA <= 0x1f)
			INPUTS = mems[IRA];
		else if (IRA <= 0x2F)
			INPUTS = mixs[IRA - 0x20] << 4;  //MIXS is 20 bit
		else
			INPUTS = IRA == 0x30 ? exts0 : exts1;  //EXTS is 16 bit
		INPUTS = sext(INPUTS, 24);

		if (op->IWX != 0x3f)
		{
			mems[op->IWX] = MEMVAL;  // MEMVAL was selected in previous MRD
			if (op->IWSAME)
				INPUTS = MEMVAL;
		}

		//Operand sel
		s32 const TR = sext(temp[(op->TRA + dec) & 0x7f], 24);
		s32 B = op->BSEL ? ACC : TR; // 26-bit
		B = ((B ^ op->NEG) - op->NEG) & op->KEEPB;
		s32 const X = op->XSEL ? INPUTS : TR; // 24-bit

		s32 Y;  //13 bit
		switch (op->YSEL)
		{
			case 0: Y = FRC_REG; break;
			case 1: Y = coef[op->COEF] >> 3; break;   //COEF is 16 bits
			case 2: Y = (Y_REG >> 11) & 0x1fff; break;
			default: Y = (Y_REG >> 4) & 0x0fff; break;
		}
		if (op->YRL)
			Y_REG = INPUTS;

		//Shifter
		s32 SHIFTED;    //24 bit
		switch (op->SHIFT)
		{
			case 0: SHIFTED = std::clamp<s32>(ACC, -0x00800000, 0x007fffff); break;
			case 1: SHIFTED = std::clamp<s32>(ACC * 2, -0x00800000, 0x007fffff); break;
			case 2: SHIFTED = sext(ACC * 2, 24); break;
			default: SHIFTED = sext(ACC, 24); break;
		}

		//ACCUM
		Y = sext(Y, 13);
		s64 const v = (s64(X) * s64(Y)) >> 12;
		ACC = int(v + B);

		if (op->TWT)
			temp[(op->TWA + dec) & 0x7f] = SHIFTED;

		if (op->FRCL)
			FRC_REG = op->SHIFT == 3 ? SHIFTED & 0x0fff : (SHIFTED >> 11) & 0x1fff;

		if (op->MRD || op->MWT) // memory only allowed on odd? DoA inserts NOPs on even
		{
			u32 ADDR = madrs[op->MASA];
			if (!op->TABLE)
				ADDR += dec;
			ADDR += ADRS_REG & 0x0FFF & op->ADREB;
			ADDR += op->NXADR;
			ADDR &= op->TABLE ? 0xffff : ring;
			ADDR = ((ADDR + base) << 1) & mask;
			if (op->MRD)
			{
				u16 const w = u16(ram[ADDR] << 8 | ram[ADDR + 1]);
				MEMVAL = op->NOFL ? w << 8 : UNPACK(w);
			}
			if (op->MWT)
			{
				u16 const w = op->NOFL ? u16(SHIFTED >> 8) : PACK(SHIFTED);
				ram[ADDR] = u8(w >> 8);
				ram[ADDR + 1] = u8(w);
			}
		}

		if (op->ADRL)
			ADRS_REG = op->SHIFT == 3 ? (SHIFTED >> 12) & 0xfff : INPUTS >> 16;

		if (op->EWX != 16)
			efreg[op->EWX] += SHIFTED >> 8;
	}

	if (steps < LastStep)  // an input that does not exist: MAME returns there
		return;
	--DEC;
	std::fill(std::begin(MIXS), std::end(MIXS), 0);
}

void SCSPDSP::Decode()
{
	BadStep = 128;
	for (int step = 0; step < 128; ++step)
	{
		u16 const *const IPtr = MPRO + (step * 4);
		Op &op = Ops[step];

		u32 const TRA   = (IPtr[0] >>  8) & 0x7f;
		u32 const TWT   = (IPtr[0] >>  7) & 0x01;
		u32 const TWA   = (IPtr[0] >>  0) & 0x7f;

		u32 const XSEL  = (IPtr[1] >> 15) & 0x01;
		u32 const YSEL  = (IPtr[1] >> 13) & 0x03;
		u32 const IRA   = (IPtr[1] >>  6) & 0x3f;
		u32 const IWT   = (IPtr[1] >>  5) & 0x01;
		u32 const IWA   = (IPtr[1] >>  0) & 0x1f;

		u32 const TABLE = (IPtr[2] >> 15) & 0x01;
		u32 const MWT   = (IPtr[2] >> 14) & 0x01;
		u32 const MRD   = (IPtr[2] >> 13) & 0x01;
		u32 const EWT   = (IPtr[2] >> 12) & 0x01;
		u32 const EWA   = (IPtr[2] >>  8) & 0x0f;
		u32 const ADRL  = (IPtr[2] >>  7) & 0x01;
		u32 const FRCL  = (IPtr[2] >>  6) & 0x01;
		u32 const SHIFT = (IPtr[2] >>  4) & 0x03;
		u32 const YRL   = (IPtr[2] >>  3) & 0x01;
		u32 const NEGB  = (IPtr[2] >>  2) & 0x01;
		u32 const ZERO  = (IPtr[2] >>  1) & 0x01;
		u32 const BSEL  = (IPtr[2] >>  0) & 0x01;

		u32 const NOFL  = (IPtr[3] >> 15) & 0x01;  //????
		u32 const COEF  = (IPtr[3] >>  9) & 0x3f;

		u32 const MASA  = (IPtr[3] >>  2) & 0x1f;  //???
		u32 const ADREB = (IPtr[3] >>  1) & 0x01;
		u32 const NXADR = (IPtr[3] >>  0) & 0x01;

		// colmns97 hits this
		if (IRA > 0x31 && BadStep == 128)
			BadStep = step;

		op.IRA = u8(IRA);
		op.IWX = u8(IWT ? IWA : 0x3f);
		op.IWSAME = IWT && IRA == IWA;
		op.TRA = u8(TRA);
		op.TWT = TWT;
		op.TWA = u8(TWA);
		op.XSEL = XSEL;
		op.BSEL = BSEL;
		op.NEG = NEGB ? ~0 : 0;
		op.KEEPB = ZERO ? 0 : ~0;
		op.YSEL = u8(YSEL);
		op.COEF = u8(COEF);
		op.YRL = YRL;
		op.SHIFT = u8(SHIFT);
		op.FRCL = FRCL;
		op.ADRL = ADRL;
		op.EWX = u8(EWT ? EWA : 16);
		op.MRD = MRD && (step & 1);
		op.MWT = MWT && (step & 1);
		op.NOFL = NOFL;
		op.TABLE = TABLE;
		op.MASA = u8(MASA);
		op.ADREB = ADREB ? ~0 : 0;
		op.NXADR = NXADR;
	}
	Decoded = true;
}

void SCSPDSP::SetSample(s32 sample, int SEL, int MXL)
{
	//MIXS[SEL] += sample << (MXL + 1)/*7*/;
	MIXS[SEL] += sample;
	//if (MXL)
		//int a = 1;
}

void SCSPDSP::Start()
{
	Stopped = false;
	int i;
	for (i = 127; i >= 0; --i)
	{
		u16 const *const IPtr = MPRO + (i * 4);
		if (IPtr[0] || IPtr[1] || IPtr[2] || IPtr[3])
			break;
	}
	LastStep = i + 1;
}
