/* The Model 2A geometry coprocessor: an MB86234 (TGP) between two 32-bit FIFOs.
 *
 * Wiring from MAME src/mame/sega/model2.cpp (model2_tgp_state, BSD-3-Clause):
 *  - copro_ctl1 bit 31 rising: halt the TGP and upload its program through the FIFO port;
 *    falling: reset and start it (copro_ctl1_w, copro_halt, copro_boot).
 *  - 0x884000 write: program word during upload, else push to the input FIFO (copro_fifo_w);
 *    read: pop the output FIFO (copro_fifo_r). 0x880000: function port (copro_function_port_w).
 *  - TGP register file: 1 = pop input FIFO, 2 = push output FIFO, 3 = memory bank.
 *  - TGP io space: sin/cos, atan, 1/x and 1/sqrt(x) lookups on the table ROM at 0x20-0x2b,
 *    or with a bank selected, buffer RAM (0x400000) and copro data ROM (0x800000).
 *
 * Scheduling: MAME runs the TGP at 16 MHz alongside the i960 with 8-entry FIFOs that stall
 * whichever side is blocked. Here the TGP runs to completion (until it waits on an empty input
 * FIFO) each time the i960 gives it data, and the FIFOs never refuse a value (MAME's FIFO also
 * keeps overflow values, gen_fifo.cpp). Results are the same; only the timing is idealised,
 * and it is identical for the reference harness and the recompiled code. */
#pragma once
#include <cstdint>
#include <deque>
#include "mb86233.h"

struct Model2Tgp : Mb86233Bus
{
  /* the CPU's bus is the Model2Tgp around it: an assignment (g_board = Model2Board() in
   * bus_reset_ram) takes the other CPU's state and keeps its own bus, and no copy is made,
   * so no CPU is left calling the bus of a board that is gone */
  struct Cpu : Mb86233
  {
    Cpu() = default;
    Cpu(const Cpu &) = delete;
    Cpu &operator=(const Cpu &o) { Mb86233Bus *own = bus; Mb86233::operator=(o); bus = own; return *this; }
  };
  Cpu cpu;
  std::deque<uint32_t> fifo_in, fifo_out;
  bool halted = true;              /* machine_reset halts the TGP until the program is booted */
  uint32_t coprocnt = 0, bank_reg = 0;
  uint32_t sincos_base = 0, inv_base = 0, isqrt_base = 0, atan_base[4] = {};
  uint8_t *bufferram = nullptr;    /* 0x20000 bytes, little-endian words */
  const uint8_t *tables = nullptr; /* tgp_tables.bin, 0x40000 bytes */
  uint64_t empty_pops = 0;         /* i960 reads of an empty output FIFO (MAME stalls the i960) */
  uint64_t boots = 0;
  /* the uploaded program translated to C++, if the host has one (tgp_native.h); it is used
   * only when it matches the upload word for word */
  const struct TgpNative *native = nullptr;
  bool native_ok = false;
  uint64_t native_runs = 0, native_yields = 0;

  Model2Tgp() { cpu.bus = this; cpu.reset(); }
  void ctl_write(uint32_t old_ctl, uint32_t ctl);
  void fifo_write(uint32_t ctl, uint32_t v);
  void function_port_write(uint32_t offset_words, uint32_t v);
  uint32_t fifo_read();
  bool out_empty() const { return fifo_out.empty(); }
  void run();

  uint32_t io_r(uint16_t a) override;
  void io_w(uint16_t a, uint32_t v) override;
  uint32_t rf_r(uint8_t a) override;
  void rf_w(uint8_t a, uint32_t v) override;

private:
  uint32_t table(uint32_t i) const;
  uint32_t buf_r(uint32_t i) const;
  void buf_w(uint32_t i, uint32_t v);
};
