#include "model2_board.h"
#include <cstdio>
#include <cstdlib>

static constexpr uint64_t insns_for_cycles(uint64_t cycles)
{
  return (cycles + Model2Board::CYCLES_PER_INSN - 1) / Model2Board::CYCLES_PER_INSN;
}

static const uint64_t FRAME_INSNS = uint64_t(Model2Board::CPU_HZ / Model2Board::FRAME_HZ) / Model2Board::CYCLES_PER_INSN;

Model2Board::Model2Board() { next_vblank = FRAME_INSNS; }

void Model2Board::power_on()
{
  const Wiring kept = wiring;
  *this = Model2Board();
  wiring = kept;
  connect();
}

uint64_t Model2Board::next_event() const
{
  uint64_t e = next_vblank;
  for (int t = 0; t < 4; t++)
    if (timerrun[t] && timerend[t] < e) e = timerend[t];
  if (uart_tx_busy && uart_tx_end < e) e = uart_tx_end;
  if (lines_changed < e) e = lines_changed;
  return e;
}

void Model2Board::advance(uint64_t insns)
{
  now = insns;
  lines_changed = ~0ull;
  for (int t = 0; t < 4; t++)
    if (timerrun[t] && now >= timerend[t])          /* model2_timer_cb */
    {
      uint32_t bit = 1u << (t + 2);
      if (intena & bit) intreq |= bit;
      timerval[t] = 0xfffff;
      timerrun[t] = false;
    }
  if (uart_tx_busy && now >= uart_tx_end) { uart_tx_busy = false; uart_ready_changed(); }
  while (now >= next_vblank)                          /* screen_vblank */
  {
    if (wiring.on_vblank) wiring.on_vblank(*this, wiring.on_vblank_ctx);
    frames++;
    if (intena & 1) intreq |= 1;
    next_vblank += FRAME_INSNS;
  }
}

/* an interrupt request raised by a write, outside advance(): the host must look at the lines
 * at its next poll point */
void Model2Board::poll_lines()
{
  lines_changed = time();
  if (wiring.notify && lines_changed < *wiring.notify) *wiring.notify = lines_changed;
}

/* the sound interrupt is asserted while TxRDY is active and enabled (model2.cpp sound_ready_w,
 * irq_mask_delayed_update): after TxRDY or the enable mask changed */
void Model2Board::uart_ready_changed()
{
  if (uart_txrdy() && (intena & 0x400))
  {
    intreq |= 0x400;
    poll_lines();
  }
}

/* the requests (intreq bits) behind each of the CPU's four interrupt lines */
static constexpr uint32_t LINE_MASK[4] = {0x001, 0x002, 0x3fc, 0xc00};

int Model2Board::line(int n) const
{
  return (intreq & LINE_MASK[n]) ? 1 : 0;
}

void Model2Board::note_drops(uint32_t before)
{
  for (int n = 0; n < 4; n++)
    if ((before & LINE_MASK[n]) && !(intreq & LINE_MASK[n])) dropped |= 1 << n;
}

void Model2Board::push_geo_data(uint32_t v)                    /* model2.cpp push_geo_data */
{
  uint32_t i = (geo_write_start / 4) & 0x7fff;                 /* MAME does not mask; buffer RAM is 0x8000 words */
  uint8_t *p = wiring.bufferram + i * 4;
  p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
  geo_write_start += 4;
  geo_writes++;
  static FILE *log = getenv("GEO_LOG") ? fopen(getenv("GEO_LOG"), "w") : nullptr;   /* debugging aid */
  if (log) fprintf(log, "%llu %05x %08x\n", (unsigned long long)time(), i * 4, v);
}

/* ---- 315-5649 I/O chip: registers on byte lanes 0 and 2 of each word (umask32 0x00ff00ff) ---- */
uint8_t Model2Board::io_read(int reg)
{
  switch (reg)
  {
  case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06:
    if (!((io_config >> reg) & 1)) return io_port[reg];
    switch (reg)
    {
    case 1:                                                  /* in0_r: with port A bit 0 set, bit 5 is the EEPROM's output */
      return (io_port[0] & 1) ? uint8_t(0xc0 | (eeprom.out() ? 0x20 : 0) | 0x10 | (in0 & 0x0f)) : in0;
    case 2: return in1;
    case 3: return in2;
    case 6: return sw;
    default: return 0xff;
    }
  case 0x0b: return 0;                                       /* RS-422 channel 1 */
  case 0x0c: {                                               /* channel 2: gun board (lightgun_mux_r) */
    if (gun_mux < 8) { uint16_t d = gun[gun_mux >> 1]; return (gun_mux & 1) ? d >> 8 : d & 0xff; }
    uint8_t data = 0xfc;                                     /* lightgun_offscreen_r: 5 % border */
    for (int p = 0; p < 2; p++)
    {
      const int bx = int((GUN_X_MAX[p] - GUN_X_MIN[p]) * 0.05f), by = int((GUN_Y_MAX - GUN_Y_MIN) * 0.05f);
      const int x = gun[p * 2 + 1], y = gun[p * 2];
      const bool edge = aim_side > 0 ? offscreen[p] : x <= GUN_X_MIN[p] + bx || x >= GUN_X_MAX[p] - bx || y <= GUN_Y_MIN + by || y >= GUN_Y_MAX - by;
      if (edge) data |= 1 << p;
    }
    return data;
  }
  case 0x0d: return 0x0c;                                    /* RS-422 status, MAME's value */
  case 0x0f: io_analog = (io_analog + 1) & 7; return 0;
  default: return 0xff;
  }
}

void Model2Board::io_write(int reg, uint8_t v)
{
  if (reg <= 6) io_port[reg] = v;
  if (reg == 0) eeprom.lines(v & 0x20, v & 0x80, v & 0x40);  /* eeprom_w: DI, CLK, CS */
  else if (reg == 0x08) io_config = v;
  else if (reg == 0x0a) gun_mux = v;                         /* lightgun_mux_w */
  else if (reg == 0x0f) io_analog = v & 7;
}

bool Model2Board::read(uint32_t a, int bytes, uint32_t &v)
{
  /* MAME model2_tgp_mem / model2_base_mem, geometry and copro control */
  if (a >= 0x00980000 && a < 0x00980004) { v = coproctl; return true; }                 /* copro_ctl1_r */
  if (a >= 0x00980004 && a < 0x00980008) { v = tgp.out_empty() ? 1 : 0; return true; } /* fifo_control_r */
  if (a >= 0x0098000c && a < 0x00980010)                                                /* videoctl_r */
  { v = uint32_t(((frames & 2) << 1) | (videocontrol & 3)); return true; }
  if (a >= 0x00980030 && a < 0x00980040)                                                /* tgpid_r */
  {
    static const char ID[] = {0,'T','A','H',0,'A','K','O',0,'Z','A','K',0,'M','T','K'};
    v = 0;
    for (int i = 0; i < bytes; i++) v |= uint32_t(uint8_t(ID[(a + i - 0x00980030) & 15])) << (8 * i);
    return true;
  }
  if (a >= 0x00884000 && a < 0x00888000) { v = tgp.fifo_read(); return true; }         /* copro_fifo_r */
  if (a >= 0x00804000 && a < 0x00808000) { v = 0xffffffff; return true; }              /* geo_prg_r */
  if (a >= 0x00800000 && a < 0x00804000)                                                /* geo_r */
  { uint32_t o = a - 0x00800000; v = o == 0x2008 ? geo_write_start : o == 0x3008 ? geo_read_start : 0; return true; }
  if (a >= 0x00e80000 && a < 0x00e80008) { v = a < 0x00e80004 ? intreq : intena; return true; }
  if (a >= 0x00f00000 && a < 0x00f00010)
  {
    int t = (a >> 2) & 3;
    if (timerrun[t])
    {
      uint64_t spent = (time() - timerstart[t]) * CYCLES_PER_INSN;
      timerval[t] = spent >= timerorig[t] ? 0 : timerorig[t] - uint32_t(spent);
    }
    v = timerval[t];
    return true;
  }
  if (a >= 0x01c00000 && a < 0x01c00020)
  {
    v = 0;
    for (int i = 0; i < bytes; i++)
    {
      uint32_t b = a + i, lane = b & 3;
      if (lane == 0 || lane == 2)
        v |= uint32_t(io_read(int(((b - 0x01c00000) >> 2) * 2 + (lane >> 1)))) << (8 * i);
    }
    return true;
  }
  if (a >= 0x01c80000 && a < 0x01c80004)                    /* i8251 UART to the sound board */
  {
    v = (a & 2) ? (uart_tx_busy ? 0x00 : 0x05) : 0x00;      /* status: TxRDY, TxEMPTY; nothing is ever received */
    return true;
  }
  return false;
}

bool Model2Board::write(uint32_t a, uint32_t v, int bytes)
{
  if (a >= 0x00980000 && a < 0x00980004)                                                /* copro_ctl1_w */
  { uint32_t old = coproctl; coproctl = v; tgp.ctl_write(old, v); return true; }
  if (a >= 0x00980008 && a < 0x0098000c)                                                /* geo_ctl1_w */
  { geoctl = v; return true; }
  if (a >= 0x0098000c && a < 0x00980010) { videocontrol = v; return true; }
  if (a >= 0x00880000 && a < 0x00884000)                                                /* copro_function_port_w */
  { tgp.function_port_write((a - 0x00880000) >> 2, v); return true; }
  if (a >= 0x00884000 && a < 0x00888000) { tgp.fifo_write(coproctl, v); return true; } /* copro_fifo_w */
  if (a >= 0x00804000 && a < 0x00808000)                                                /* geo_prg_w */
  {
    if (!(geoctl & 0x80000000)) push_geo_data(v);         /* else a program word, which MAME only counts */
    return true;
  }
  if (a >= 0x00800000 && a < 0x00804000)                                                /* geo_w */
  {
    uint32_t o = a - 0x00800000;
    if (o < 0x1000)
    {
      if (v & 0x80000000) push_geo_data((v & 0x800fffff) | (((o >> 4) & 0x3f) << 23));
      else if ((o & 0xf) == 0)
      {
        uint32_t r = (v & 0x000fffff) | (((o >> 4) & 0x3f) << 23);
        if (((o >> 4) & 0xc0) && ((o >> 4) & 0x3f) == 1) r |= ((o >> 10) & 3) << 29;   /* eye mode */
        push_geo_data(r);
      }
    }
    else if (o == 0x1008) geo_write_start = v & 0xfffff;
    else if (o == 0x3008) geo_read_start = v & 0xfffff;
    else geo_bad++;                                                                     /* MAME: fatalerror */
    return true;
  }
  if ((a & ~0x00100000u) >= 0x01040000 && (a & ~0x00100000u) < 0x01040004) { xhout = uint16_t(v); return true; }  /* xhout_w */
  if ((a & ~0x00100000u) >= 0x01060000 && (a & ~0x00100000u) < 0x01060004) { xvout = uint16_t(v); return true; }  /* xvout_w */
  if (a >= 0x0181c000 && a < 0x0181c004) { zclip = v; return true; }                    /* model2_3d_zclip_w */
  if (a >= 0x00e80000 && a < 0x00e80004) { uint32_t b = intreq; intreq &= v; note_drops(b); return true; }  /* irq_ack_w */
  if (a >= 0x00e80004 && a < 0x00e80008)                                      /* irq_enable_w */
  {
    intena = v;
    uart_ready_changed();
    return true;
  }
  if (a >= 0x00f00000 && a < 0x00f00010)
  {
    int t = (a >> 2) & 3;
    timerval[t] = timerorig[t] = v;
    timerstart[t] = time();
    timerend[t] = time() + insns_for_cycles(v);
    timerrun[t] = true;
    if (wiring.notify && next_event() < *wiring.notify) *wiring.notify = next_event();
    return true;
  }
  if (a >= 0x01c00000 && a < 0x01c00020)
  {
    for (int i = 0; i < bytes; i++)
    {
      uint32_t b = a + i, lane = b & 3;
      if (lane == 0 || lane == 2)
        io_write(int(((b - 0x01c00000) >> 2) * 2 + (lane >> 1)), uint8_t(v >> (8 * i)));
    }
    return true;
  }
  if (a >= 0x01c80000 && a < 0x01c80004)                    /* i8251 UART to the sound board */
  {
    const uint8_t d = uint8_t(v);
    if (a & 2)                                               /* control */
    {
      const bool before = uart_txrdy();
      if (uart_mode_next) uart_mode_next = false;            /* mode byte: asynchronous, 8N1, x16 */
      else if (d & 0x40) { uart_mode_next = true; uart_command = 0; }   /* internal reset */
      else uart_command = d;
      if (uart_txrdy() != before) uart_ready_changed();
    }
    else                                                     /* data */
    {
      uart_sent++;
      if (wiring.on_sound_byte) wiring.on_sound_byte(*this, d, wiring.on_sound_ctx);
      uart_tx_busy = true;
      uart_tx_end = time() + UART_BYTE_INSNS;
      if (wiring.notify && uart_tx_end < *wiring.notify) *wiring.notify = uart_tx_end;
    }
    return true;
  }
  return false;
}

void Model2Board::report() const
{
  printf("tgp: boots %llu, %llu program words, %llu insns, pc %03x, unimpl %llu, in %zu out %zu, empty pops %llu; "
         "geo: %llu words pushed, %llu bad writes\n",
         (unsigned long long)tgp.boots, (unsigned long long)tgp.coprocnt, (unsigned long long)tgp.cpu.executed,
         tgp.cpu.pc(), (unsigned long long)tgp.cpu.unimpl, tgp.fifo_in.size(), tgp.fifo_out.size(),
         (unsigned long long)tgp.empty_pops, (unsigned long long)geo_writes, (unsigned long long)geo_bad);
  printf("eeprom: %llu reads, %llu writes\n", (unsigned long long)eeprom.reads, (unsigned long long)eeprom.writes);
  if (tgp.native) printf("tgp: recompiled program %s, %llu runs, %llu handed back to the interpreter\n", tgp.native_ok ? "in use" : "not matching the upload",
                         (unsigned long long)tgp.native_runs, (unsigned long long)tgp.native_yields);
  printf("uart: %llu bytes sent to the sound board\n", (unsigned long long)uart_sent);
}
