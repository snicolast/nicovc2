// license:BSD-3-Clause
// copyright-holders:ElSemi, R. Belmont
/*
    SCSP (YMF292-F), from MAME (src/devices/sound/scsp.h, scsp.cpp) without the MAME device
    framework: the sound RAM is a plain array (big-endian, as the 68000 sees it), the
    interrupt lines go through a function pointer, the three timers count output samples
    and MIDI bytes arrive whole through midi_in().
*/
#pragma once
#include <algorithm>
#include "scspdsp.h"

#define SCSP_FM_DELAY    0    // delay in number of slots processed before samples are written to the FM ring buffer
				// driver code indicates should be 4, but sounds distorted then

struct Scsp
{
	enum { CLEAR_LINE = 0, ASSERT_LINE = 1 };
	static constexpr int SAMPLE_RATE = 44100;       /* clock 22.5792 MHz / 512 */

	/* interrupt line `level` (1-7) of the sound CPU asserted or cleared */
	void (*irq_cb)(void *ctx, int level, int state) = nullptr;
	void *irq_ctx = nullptr;
	unsigned long long midi_lost = 0;
	int master_volume() const { return m_gain; }   /* MVOL, 0-15 */

	Scsp() = default;
	void set_ram(u8 *ram, u32 size) { m_mem.ram = ram; m_mem.mask = size - 1; }

	void start();
	// SCSP register access (offset in words)
	u16 read(u32 offset, u16 mem_mask = 0xffff);
	void write(u32 offset, u16 data, u16 mem_mask = 0xffff);
	void midi_in(u8 byte);
	void generate(s16 *out, int samples);           /* interleaved stereo */

private:
	void m_irq_cb(u32 level, int state) { if (irq_cb) irq_cb(irq_ctx, int(level), state); }
	ScspMem m_mem;
	int m_gain = 0;                                 /* MVOL, MAME's output gain MVOL / 15 */
	bool m_no_side_effects = false;

	enum SCSP_STATE { SCSP_ATTACK, SCSP_DECAY1, SCSP_DECAY2, SCSP_RELEASE };

	struct SCSP_EG_t
	{
		int volume; //
		SCSP_STATE state;
		int step;
		//step vals
		int AR;     //Attack
		int D1R;    //Decay1
		int D2R;    //Decay2
		int RR;     //Release

		int DL;     //Decay level
		u8 EGHOLD;
		u8 LPLINK;
	};

	struct SCSP_LFO_t
	{
		u16 phase;
		u32 phase_step;
		int *table;
		int *scale;
	};

	struct SCSP_SLOT
	{
		union
		{
			u16 data[0x10];  //only 0x1a bytes used
			u8 datab[0x20];
		} udata;

		u8 Backwards;    //the wave is playing backwards
		u8 active;   //this slot is currently playing
		u32 cur_addr;    //current play address (24.8)
		u32 nxt_addr;    //next play address
		u32 step;        //pitch step (24.8)
		SCSP_EG_t EG;            //Envelope
		SCSP_LFO_t PLFO;     //Phase LFO
		SCSP_LFO_t ALFO;     //Amplitude LFO
		int slot;
		s16 Prev;  //Previous sample (for interpolation)
	};


	union
	{
		u16 data[0x30/2];
		u8 datab[0x30];
	} m_udata;

	SCSP_SLOT m_Slots[32];
	s16 m_RINGBUF[128];
	u8 m_BUFPTR;
#if SCSP_FM_DELAY
	s16 m_DELAYBUF[SCSP_FM_DELAY];
	u8 m_DELAYPTR;
#endif

	u32 m_IrqTimA;
	u32 m_IrqTimBC;
	u32 m_IrqMidi;
	u32 m_IrqCPU;
	u32 m_IrqDMA;

	u8 m_latched_MSLC;
	u16 m_latched_MSLC_data;
	u8 m_MidiOutStack[32];
	u8 m_MidiOutW, m_MidiOutR;
	bool m_MidiInOverflow;  // MIOVF: a byte arrived while the input FIFO was full
	u16 m_read_mask;        // mem_mask of the register read in progress
	u8 m_MidiStack[32];
	u8 m_MidiW, m_MidiR;

	s32 m_EG_TABLE[0x400];

	int m_LPANTABLE[0x10000];
	int m_RPANTABLE[0x10000];

	int m_TimPris[3];
	int m_TimCnt[3];

	// timers, in output samples left (0 = stopped)
	int m_timer_left[3] = {0, 0, 0};

	// DMA stuff
	struct
	{
		u32 dmea;
		u16 drga;
		u16 dtlg;
		u8 dgate;
		u8 ddir;
	} m_dma;

	u16 m_mcieb;
	u16 m_mcipd;

	int m_ARTABLE[64], m_DRTABLE[64];

	SCSPDSP m_DSP;

	s16 *m_RBUFDST;   //this points to where the sample will be stored in the RingBuf

	//LFO
	int m_PLFO_TRI[256], m_PLFO_SQR[256], m_PLFO_SAW[256], m_PLFO_NOI[256];
	int m_ALFO_TRI[256], m_ALFO_SQR[256], m_ALFO_SAW[256], m_ALFO_NOI[256];
	int m_PSCALES[8][256];
	int m_ASCALES[8][256];

	void exec_dma();       /*state DMA transfer function*/
	u8 DecodeSCI(u8 irq);
	void CheckPendingIRQ();
	void MainCheckPendingIRQ(u16 irq_type);
	void ResetInterrupts();
	void timerA_cb();
	void timerB_cb();
	void timerC_cb();
	int Get_AR(int base, int R);
	int Get_DR(int base, int R);
	void Compute_EG(SCSP_SLOT *slot);
	int EG_Update(SCSP_SLOT *slot);
	u32 Step(SCSP_SLOT *slot);
	void Compute_LFO(SCSP_SLOT *slot);
	void StartSlot(SCSP_SLOT *slot);
	void StopSlot(SCSP_SLOT *slot, int keyoff);
	void init();
	void UpdateSlotReg(int s, int r);
	void UpdateReg(int reg);
	void UpdateSlotRegR(int slot, int reg);
	void UpdateRegR(int reg);
	void w16(u32 addr, u16 val);
	u16 r16(u32 addr);
	inline s32 UpdateSlot(SCSP_SLOT *slot);
	void DoMasterSamples(s16 *out, int samples);

	//LFO
	void LFO_Init();
	s32 PLFO_Step(SCSP_LFO_t *LFO);
	s32 ALFO_Step(SCSP_LFO_t *LFO);
	void LFO_ComputeStep(SCSP_LFO_t *LFO, u32 LFOF, u32 LFOWS, u32 LFOS, int ALFO);
};
