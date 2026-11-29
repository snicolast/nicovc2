/* The Model 2A-CRX board around the CPU: interrupt controller, timers, the I/O chip
 * (315-5649) and the UART to the sound board. Shared by the reference harness and the
 * recompiled code so both see exactly the same devices.
 *
 * Time is counted in executed instructions. CYCLES_PER_INSN turns that into 25 MHz
 * cycles for the timers and the frame rate; it is an approximation of the i960KB
 * average, not a measured figure.
 *
 * Source for every register: MAME src/mame/sega/model2.cpp (timers_r/w, irq_*, screen_vblank)
 * and src/mame/sega/315_5649.cpp (read/write). */
#pragma once
#include <cstdint>
#include "eeprom93c46.h"
#include "model2_tgp.h"

struct Model2Board
{
  static constexpr uint64_t CPU_HZ = 25000000, CYCLES_PER_INSN = 2;
  static constexpr double FRAME_HZ = 57.52;   /* 496x384, 16 MHz pixel clock, 656x424 total */

  /* What the host connects to the board. It is not the board's state: power_on() keeps it */
  struct Wiring
  {
    /* the host's instruction counter, so timer reads and writes see the exact time, and where
     * the host keeps its next event point (lowered when a timer starts) */
    const uint64_t *clock = nullptr;
    uint64_t *notify = nullptr;
    uint8_t *bufferram = nullptr;              /* the geometrizer's buffer RAM, 0x20000 bytes (memory.cpp) */
    const uint8_t *tgp_tables = nullptr;       /* tgp_tables.bin, 0x40000 bytes */
    const struct TgpNative *tgp_native = nullptr;   /* the TGP program translated to C++, if any (tgp_native.h) */
    /* called at every vblank before the frame counter moves (MAME screen_vblank); hosts that
     * draw use it to run the geometrizer on the display list */
    void (*on_vblank)(Model2Board &, void *) = nullptr;
    void *on_vblank_ctx = nullptr;
    /* a byte leaves for the sound board */
    void (*on_sound_byte)(Model2Board &, uint8_t, void *) = nullptr;
    void *on_sound_ctx = nullptr;
  };
  Wiring wiring;

  uint64_t now = 0;                    /* instructions executed at the last event */
  uint64_t time() const { return wiring.clock ? *wiring.clock : now; }
  uint64_t next_vblank = 0;
  uint64_t frames = 0;
  uint32_t intreq = 0, intena = 0;
  uint32_t timerval[4] = {}, timerorig[4] = {};
  uint64_t timerstart[4] = {}, timerend[4] = {};
  bool timerrun[4] = {};
  uint8_t io_port[8] = {}, io_config = 0xff, io_analog = 0;   /* all ports are inputs after reset */
  uint8_t gun_mux = 0;
  Eeprom93c46 eeprom;                  /* on port A (outputs) and bit 5 of port B (MAME eeprom_w, in0_r) */
  /* Player inputs, set by the host (MAME INPUT_PORTS vcop2). Buttons are active low. */
  enum : uint8_t { COIN1 = 0x01, COIN2 = 0x02, TEST = 0x04, SERVICE = 0x08, START1 = 0x10, START2 = 0x20 };
  enum : uint8_t { TRIGGER1 = 0x01, TRIGGER2 = 0x02 };
  uint8_t in0 = 0xff;                  /* port B: coins, test, service, start */
  uint8_t in1 = 0xff;                  /* port C: triggers */
  uint8_t in2 = 0xff, sw = 0xff;       /* port D (unused), port G: board switches */
  /* gun board values in MAME's order: P1_Y, P1_X, P2_Y, P2_X (defaults = screen centre) */
  uint16_t gun[4] = {0x0e6, 0x17f, 0x0e6, 0x17c};
  static constexpr int GUN_X_MIN[2] = {137, 134}, GUN_X_MAX[2] = {630, 627}, GUN_Y_MIN = 36, GUN_Y_MAX = 425;
  /* Aims a gun at a screen position, 0..1 from the top left; outside means off screen (reload).
   * aim_side: a wide picture's sides, in screen widths: x from -aim_side to 1 + aim_side is on
   * the screen too (the gun board's 10 bits go on beyond the 4:3 screen's values) */
  float aim_side = 0.f;
  bool offscreen[2] = {false, false};
  /* lightgun_offscreen_r, what the game reads for it: bit 0 / 1 player 1 / 2 off the screen. MAME
   * counts a 5 % border as off too, as a light gun that misses the picture; here the guns are
   * aimed where they point (aim()), so off the screen is only off it (with the border, in 4:3 a
   * shot near the top or near the HUD at the bottom was a reload: issue #34) */
  uint8_t offscreen_bits() const { return uint8_t(0xfc | (offscreen[0] ? 1 : 0) | (offscreen[1] ? 2 : 0)); }
  void aim(int player, float x, float y)
  {
    const bool off = !(x >= -aim_side && x <= 1 + aim_side && y >= 0 && y <= 1);   /* NaN: off too */
    offscreen[player] = off;
    const float gx = float(GUN_X_MIN[player]) + x * float(GUN_X_MAX[player] - GUN_X_MIN[player]) + 0.5f;
    gun[player * 2 + 1] = off ? uint16_t(GUN_X_MIN[player]) : uint16_t(gx < 0.f ? 0.f : gx > 1023.f ? 1023.f : gx);   /* 10 bits */
    gun[player * 2] = off ? uint16_t(GUN_Y_MIN) : uint16_t(GUN_Y_MIN + y * (GUN_Y_MAX - GUN_Y_MIN) + 0.5f);
  }
  /* geometry: the TGP coprocessor and the geometrizer upload path (push_geo_data) */
  Model2Tgp tgp;
  uint32_t coproctl = 0, geoctl = 0, videocontrol = 0, geo_write_start = 0, geo_read_start = 0;
  uint64_t geo_writes = 0, geo_bad = 0;
  /* video registers kept for the renderer: System 24 tile chip sync offsets and the 3D Z clip */
  uint16_t xhout = 0, xvout = 0;
  uint32_t zclip = 0;

  /* i8251 UART to the sound board (MIDI, 31,250 baud). TxRDY raises interrupt 10, which is how
   * the game sends its queue of sound commands one byte at a time (MAME sound_ready_w). */
  static constexpr uint64_t UART_BYTE_INSNS = CPU_HZ / CYCLES_PER_INSN * 10 / 31250;
  uint8_t uart_command = 0;
  bool uart_mode_next = true;          /* the next control write is the mode byte */
  bool uart_tx_busy = false;
  uint64_t uart_tx_end = 0;
  uint64_t uart_sent = 0;
  bool uart_txrdy() const { return (uart_command & 1) && !uart_tx_busy; }
  void uart_ready_changed();
  uint64_t lines_changed = ~0ull;      /* time of a request raised outside advance() */
  void poll_lines();
  /* the parts of the board take the wiring: after power_on() and whenever the host changes it */
  void connect()
  { tgp.bufferram = wiring.bufferram; tgp.tables = wiring.tgp_tables; tgp.native = wiring.tgp_native; tgp.cpu.bus = &tgp; }
  /* everything as after switching on, the host's wiring kept (the EEPROM's contents too are the
   * board's, as the battery RAM is memory.cpp's: the host keeps them across a reset) */
  void power_on();

  Model2Board();
  /* true when the address belongs to a device here; v gets the value read */
  bool read(uint32_t a, int bytes, uint32_t &v);
  bool write(uint32_t a, uint32_t v, int bytes);
  /* moves time to `insns` and fires what is due */
  void advance(uint64_t insns);
  uint64_t next_event() const;
  /* level of the four i960 IRQ lines (MAME model2_state::irq_update) */
  int line(int n) const;
  /* lines that went low since the last event (an ack): the hosts lower them first, so the next
   * request is a rising edge again, as with MAME's immediate irq_update() */
  int dropped = 0;
  void note_drops(uint32_t before);
  /* one line of geometry statistics, printed by both hosts */
  void report() const;

private:
  void push_geo_data(uint32_t v);
  uint8_t io_read(int reg);
  void io_write(int reg, uint8_t v);
};
