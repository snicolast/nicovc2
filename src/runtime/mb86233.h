// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
/* Fujitsu MB86233/MB86234 (TGP) interpreter, ported from MAME src/devices/cpu/mb86233
 * (mb86233.cpp/.h, BSD-3-Clause, Olivier Galibert) without the MAME device framework.
 *
 * The execution code in mb86233.cpp is MAME's, with these changes only:
 *  - the address spaces become the internal RAM arrays below plus the Mb86233Bus calls
 *    (external "io" space and the register file "rf");
 *  - run() stops as soon as an access stalls, instead of spinning on the retry, so the host
 *    can decide when to try again (MAME restarts the same instruction on the next cycle);
 *  - logerror() counts unimplemented cases in `unimpl` instead of logging.
 *
 * Model 2 maps (model2.cpp copro_tgp_*_map): program 0x000-0xfff RAM, data 0x000-0x0ff and
 * 0x200-0x3ff RAM, everything else reads 0. */
#pragma once
#include <cstdint>

struct Mb86233Bus
{
  virtual uint32_t io_r(uint16_t a) = 0;
  virtual void io_w(uint16_t a, uint32_t v) = 0;
  virtual uint32_t rf_r(uint8_t a) = 0;
  virtual void rf_w(uint8_t a, uint32_t v) = 0;
  virtual ~Mb86233Bus() = default;
};

class Mb86233
{
public:
  using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using s32 = int32_t;

  enum st_flags : u32 {
    F_ZRC  = 0x00000001, F_ZRD  = 0x00000002, F_SGC  = 0x00000004, F_SGD  = 0x00000008,
    F_CPC  = 0x00000010, F_CPD  = 0x00000020, F_OVC  = 0x00000040, F_OVD  = 0x00000080,
    F_UNC  = 0x00000100, F_UND  = 0x00000200, F_DVZC = 0x00000400, F_DVZD = 0x00000800,
    F_CA   = 0x00001000, F_CPP  = 0x00002000, F_OVM  = 0x00004000, F_UNM  = 0x00008000,
    F_SIF0 = 0x00010000, F_SIF1 = 0x00020000, F_SOF0 = 0x00040000,
    F_PIF  = 0x00100000, F_POF  = 0x00200000, F_PAIF = 0x00400000, F_PAOF = 0x00800000,
    F_F0S  = 0x01000000, F_F1S  = 0x02000000, F_IT   = 0x04000000, F_ZX0  = 0x08000000,
    F_ZX1  = 0x10000000, F_ZX2  = 0x20000000, F_ZC0  = 0x40000000, F_ZC1  = 0x80000000
  };

  Mb86233Bus *bus = nullptr;
  u32 prog[0x1000] = {};
  u32 ram0[0x100] = {}, ram1[0x200] = {};
  uint64_t executed = 0, unimpl = 0;

  void reset();                    /* device_reset */
  /* runs up to `cycles` cycles; returns false if it stopped on a stall (empty FIFO) */
  bool run(int cycles);
  void stall() { m_stall = true; }
  void gpio0_w(int state) { m_gpio0 = state; }   /* Model 2 wires only GPIO0; 1 to 3 stay low */
  u16 pc() const { return m_pc; }

  /* the state is public for the statically recompiled program (tools/recomp_tgp.py) */
  int m_icount = 0;
  u32 m_st = 0, m_a = 0, m_b = 0, m_d = 0, m_p = 0;
  u32 m_alu_stmask = 0, m_alu_stset = 0, m_alu_r1 = 0, m_alu_r2 = 0;
  u16 m_ppc = 0, m_pc = 0, m_sp = 0, m_b0 = 0, m_b1 = 0, m_x0 = 0, m_x1 = 0, m_i0 = 0, m_i1 = 0, m_vsmr = 0, m_pcs[4] = {}, m_mask = 0, m_m = 0;
  u8 m_r = 0, m_rpc = 0, m_c0 = 0, m_c1 = 0, m_sft = 0, m_vsm = 0;
  bool m_gpio0 = false, m_gpio1 = false, m_gpio2 = false, m_gpio3 = false;
  bool m_stall = false;
  bool m_stalled_out = false;

  u32 prog_r(u16 a) const { return a < 0x1000 ? prog[a] : 0; }
  u32 data_r(u16 a) const { return a < 0x100 ? ram0[a] : (a >= 0x200 && a < 0x400) ? ram1[a - 0x200] : 0; }
  void data_w(u16 a, u32 v) { if (a < 0x100) ram0[a] = v; else if (a >= 0x200 && a < 0x400) ram1[a - 0x200] = v; }

  static u32 set_exp(u32 val, u32 exp);
  static u32 set_mant(u32 val, u32 mant);
  static u32 get_exp(u32 val);
  static u32 get_mant(u32 val);

  void alu_update_st();
  void alu_pre(u32 alu);
  void alu_post_1(u32 alu);
  void alu_post_2(u32 alu);
  u16 ea_pre_0(u32 r);
  void ea_post_0(u32 r);
  u16 ea_pre_1(u32 r);
  void ea_post_1(u32 r);
  void pcs_push();
  void pcs_pop();
  inline void stset_set_sz_int(u32 val);
  inline void stset_set_sz_fp(u32 val);

private:
  u32 read_reg(u32 r);
  void write_reg(u32 r, u32 v);
  void write_mem_internal_1(u32 r, u32 v, bool bank);
  void write_mem_io_1(u32 r, u32 v);
};
