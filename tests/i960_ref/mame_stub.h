/* The little of MAME that its i960 core (i960_core.cpp, i960.h; BSD-3-Clause, Farfetch'd and
 * R. Belmont) needs to run outside MAME: the device base classes as empty shells, the two
 * memory accessors, and a few helpers (util::sext, BIT, the bit casts of corefloat.h).
 * The memory accessors go to the same memory map as the recompiled program
 * (src/runtime/memory.h). Not a replacement for MAME: only what this CPU uses. */
#ifndef VCP2_I960_STUB_H
#define VCP2_I960_STUB_H

#include <cstdint>
#include <utility>
#include "../../src/runtime/memory.h"
#include "../../src/runtime/model2_burst.h"

#define ATTR_COLD

enum { ENDIANNESS_LITTLE = 0, ENDIANNESS_BIG = 1 };
enum { AS_PROGRAM = 0 };

/* MAME's integer type names */
using u8 = uint8_t;   using u16 = uint16_t;  using u32 = uint32_t;  using u64 = uint64_t;
using s8 = int8_t;    using s16 = int16_t;   using s32 = int32_t;   using s64 = int64_t;

/* interrupt lines */
enum { CLEAR_LINE = 0, ASSERT_LINE = 1, INPUT_LINE_NMI = 32 };
enum { INPUT_LINE_IRQ0 = 0, INPUT_LINE_IRQ1, INPUT_LINE_IRQ2, INPUT_LINE_IRQ3 };

/* generic state_add indices */
enum { STATE_GENPC = -1, STATE_GENPCBASE = -2, STATE_GENFLAGS = -3 };

/* ---- MAME helpers ---- */
/* The four of src/lib/util/corefloat.h: they reinterpret the bit pattern, they do not convert
 * the number, which is what makes the floating point opcodes match bit for bit. */
#include <bit>
inline float u2f(uint32_t v) noexcept { return std::bit_cast<float>(v); }
inline uint32_t f2u(float f) noexcept { return std::bit_cast<uint32_t>(f); }
inline double u2d(uint64_t v) noexcept { return std::bit_cast<double>(v); }
inline uint64_t d2u(double d) noexcept { return std::bit_cast<uint64_t>(d); }

/* the core picks between a direct access and a byte by byte one with these */
#define WORD_ALIGNED(x) (((x) & 0x01) == 0)
#define DWORD_ALIGNED(x) (((x) & 0x03) == 0)

/* BIT, from MAME's src/lib/util */
template <typename T>
inline T BIT(T value, int bit) noexcept { return (value >> bit) & T(1); }

/* 32x32 -> 64 multiplication */
inline uint64_t mulu_32x32(uint32_t a, uint32_t b) noexcept { return uint64_t(a) * uint64_t(b); }

/* rotate left: the source calls std::rotl on a type some compilers do not accept */
inline uint32_t rotl32(uint32_t v, unsigned n) noexcept { n &= 31u; return n ? uint32_t((v << n) | (v >> (32 - n))) : v; }

/* The core calls fatalerror() at an opcode MAME does not implement: the harness prints the
 * message and stops. */
void i960_fatalerror(const char *fmt, ...);
#define fatalerror i960_fatalerror
/* the core's log (IAC, MEMB...), silenced */
inline void logerror(const char *, ...) {}

/* MAME's util::sext: sign extension from bit `length`-1, on int32_t so every compiler shifts alike */
namespace util {
template <typename T>
inline T sext(T in, int length)
{
  const int d = 31 - (length - 1);
  return (T)((int32_t)(uint32_t)(in << d) >> d);
}
struct disasm_interface
{
};
}

/* ---- device shells ---- */
struct machine_config
{
};
using device_type = unsigned;

struct address_space_config
{
  template <typename... T>
  address_space_config(const char *, int, int, int, int, T...)
  {
  }
};

struct address_space_stub
{
  template <typename T> void cache(T &) {}
  template <typename T> void specific(T &) {}
};

struct device_state_entry
{
};

struct device_t
{
  device_t(const machine_config &, device_type, const char *, device_t *, uint32_t) {}
  virtual ~device_t() = default;
  virtual void device_start() {}
  virtual void device_reset() {}

  /* what device_start uses */
  address_space_stub &space(int) { static address_space_stub s; return s; }
  template <typename T> void save_item(T &&) {}
  struct state_entry_stub
  {
    /* chained in the source: state_add(...).noshow().formatstr("%2s") */
    state_entry_stub &formatstr(const char *) { return *this; }
    state_entry_stub &description(const char *) { return *this; }
    state_entry_stub &noshow() { return *this; }
    state_entry_stub &size(int) { return *this; }
  };
  template <typename T> state_entry_stub state_add(int, const char *, T &) { return state_entry_stub(); }

  /* MAME ties the core's interrupts to the device's lines here */
  int standard_irq_callback(int irqline, int) { return irqline; }
};

#define NAME(x) (x)

struct cpu_device : device_t
{
  cpu_device(const machine_config &m, device_type t, const char *tag, device_t *o, uint32_t c)
    : device_t(m, t, tag, o, c)
  {
  }
  virtual void execute_run() {}
  virtual void execute_set_input(int, int) {}
  virtual uint32_t execute_min_cycles() const noexcept { return 1; }
  virtual uint32_t execute_max_cycles() const noexcept { return 1; }

  /* no debugger here */
  void debugger_instruction_hook(uint32_t) {}
  void set_icountptr(int &p) { m_icount_ptr = &p; }
  int *m_icount_ptr = nullptr;
};

/* ---- the two memory accessors, on the shared memory map ---- */
template <int DataWidth, int AddrShift, int OpSize, int Endian>
struct memory_access
{
  struct specific
  {
    uint32_t read_byte(uint32_t a) { return bus_read(a, 1) & 0xff; }
    uint32_t read_word(uint32_t a) { return bus_read(a, 2) & 0xffff; }
    uint32_t read_dword(uint32_t a) { return bus_read(a, 4); }

    void write_byte(uint32_t a, uint32_t d) { bus_write(a, d & 0xff, 1); }
    void write_word(uint32_t a, uint32_t d) { bus_write(a, d & 0xffff, 2); }
    void write_dword(uint32_t a, uint32_t d) { bus_write(a, d, 4); }

    /* BURST flag as MAME's address map gives it (src/runtime/model2_burst.h) */
    std::pair<uint32_t, uint16_t> read_byte_flags(uint32_t a) { return { bus_read(a, 1) & 0xff, uint16_t(model2_burst(a)) }; }
    std::pair<uint32_t, uint16_t> read_dword_flags(uint32_t a) { return { bus_read(a, 4), uint16_t(model2_burst(a)) }; }
    uint16_t write_byte_flags(uint32_t a, uint32_t d) { bus_write(a, d & 0xff, 1); return uint16_t(model2_burst(a)); }
    uint16_t write_dword_flags(uint32_t a, uint32_t d) { bus_write(a, d, 4); return uint16_t(model2_burst(a)); }
  };

  struct cache
  {
    uint32_t read_byte(uint32_t a) { return bus_read(a, 1) & 0xff; }
    uint32_t read_word(uint32_t a) { return bus_read(a, 2) & 0xffff; }
    uint32_t read_dword(uint32_t a) { return bus_read(a, 4); }
  };
};

#endif /* VCP2_I960_STUB_H */
