# Recompilers

The board runs three programs, and all three run here as translated code: the i960's (the game),
the one it uploads to the geometry coprocessor, and the sound board's 68000 program. Back to
[the architecture](ARCHITECTURE.md).

The tools and the runtime are NicoEngine's ([its page](https://github.com/snicolast/NicoEngine/blob/main/docs/MODEL2_TOOLS.md)): the scripts in `tools/`
run them for this game, with what `tools/model2_game.py` says of its ROMs and its program. The
`model2/` files below are the engine's.

## What we already know about the program

- Reset (i960KB initial memory image at address 0): SAT = `0x00000000`, PRCB = `0x000000C0`,
  first instruction at `0x00000860`; initial frame pointer `0x005FF500` (PRCB+24), in work RAM
  (`0x00500000`-`0x005FFFFF`).
- The reset code sets the wait states, clears work RAM and buffer RAM, copies the interrupt table
  (`0x1A80`) and the PRCB to RAM (`0x5FF000`, `0x5FF410`) and restarts the CPU with an IAC
  "reinitialise" message (`0x93`, at `0xEA0`) whose first instruction is `0x97C`.
- Interrupt handlers: vector 8 `0x1130`, 12 `0xF60`, 13 `0x1030`, 14 `0x1050`, 15 `0x1110`.
- Text printing routines read data placed right after the call and return past it, so the code
  after such a call is not the next word: `balx 0x43D0, r14` and the entries that branch into its
  tail at `0x43D4` (words until one with a zero top byte), and `bal 0x79C0` / `0x7A70` / `0x7ADC`
  (a NUL-terminated byte string, then the next word boundary).
- Game objects keep their handler in RAM (task list at `0x510000`, called from `0x36BC`); the
  handlers come from tables in the data area or from `lda X, r15; st r15, 0xc(g13)` state changes.
- The TGP program is uploaded by `0x1160` from ROM `0x5D480`-`0x5F048` (1,778 words).
- The main state machine dispatches through pointer tables (`ld 0xD4750[g4*4], g4; callx (g4)`
  at `0x53130`); switches use tables right after the code (`bx` through a loaded entry).
- What the port reads of the game's state (the state byte, who plays, the guns' raw x) is in
  `src/runtime/game_state.h`, the one place that knows those addresses.

## Analysis (`tools/analyze.py`)

Recursive descent from the reset, the IAC restart, the interrupt vectors and the system procedure
table, following static branches, constants loaded into registers and pointer tables.

Code pointers kept in data are added as entries too: words in the data area or `lda` constants
that point into the code area (below `0x5D480`) at an address that follows a `ret`/`b`/`bx` or a
data table and decodes cleanly, or at an instruction already known (a resumable state). The words
of the code area that no instruction covers (tables between functions) are sources too, only for
targets that follow a `ret`/`b`/`bx`; a source that later turns out to be the operand of an
instruction is banned and the search starts again.

Entries the static pass still misses are found by running the game (`tools/discover_run.sh` adds
them to `tools/seeds.txt`; a game played in the window writes them to `missing_code.txt`).
Current result: 2,001 functions.

## Recompiler (`tools/recomp.py`)

One C++ function `fn_XXXXXXXX(Ctx& c)` per i960 function, one file per 8 KB of program, in
`build/gen` (derived from the ROM, never committed; files that did not change are not rewritten,
so only what changed is compiled again). Entries that only come from data pointers do not split
the functions they fall inside: they get their own copy of the code from that point.

Registers, AC, the four FP registers and the local register cache live in `Ctx`
(`model2/board/i960_rt.h`); calls and returns reproduce MAME's `do_call`/`do_ret` including the
4-entry register cache, so the stack memory matches the reference byte for byte. Every generated
function leaves in `c.ip` where execution continues and every call site checks it. Back branches
call `POLL`, where the runtime handles events (interrupts, stopping).

Multi-word loads and stores (`ldq`, `stq`...) only advance the address inside burst regions
(`model2/board/model2_burst.h`, from MAME's address map), which matters for the geometry FIFO.

`BEFORE` in `tools/model2_game.py` puts host code (`src/runtime/game_hooks.h`) before an instruction: the wide-screen guns use them (see
[wide screen](video.md#wide-screen)), and STEADY TURNS (`src/runtime/steady_turns.cpp`), which
fixes a slip of the game's own: where a vehicle's route changes stretch (the van at the far end
of the street of stage 1, area 2), 0x44b9c gives it a heading a quarter of a turn off for one
frame, and the two big changes then lean it to one side and the other. The cabinet does it too
(MAME's interpreter gives the same memory). The window turns it on in both editions:
a heading that jumps more than 22.5 degrees in a frame keeps the one before for that frame
(a second jump in a row is taken), and no such jump goes into the lean. It changes the game's
memory, so the tests that compare the program with the interpreter run without it
(`vcop2_headless --steady-turns` turns it on).

## Geometry coprocessor (`model2/board/model2_tgp`, `model2/board/mb86233`)

MAME's MB86233 interpreter (BSD-3) with Model 2's wiring: program upload through the FIFO port
while `copro_ctl1` bit 31 is set, input and output FIFOs, the memory bank into buffer RAM, and the
sin/cos, atan, 1/x and 1/sqrt(x) lookups on `tgp_tables.bin`. The TGP runs until it waits on
an empty input FIFO each time the i960 gives it data, so results match MAME while timing is
idealised (and the same for both hosts). The geometrizer side (`geo_w`, `geo_prg_w`) writes the
display lists into buffer RAM.

The uploaded program is also recompiled statically: `tools/recomp_tgp.py` reads its 1,778
words from the program ROM and writes `build/gen_tgp/tgp_gen.cpp`, one function with a label
per address in which every instruction has its fields resolved (ALU operation, addressing
modes, registers, branch targets); indirect jumps and returns go through a `switch` on the
address.

`Model2Tgp` uses it only if the program the game uploads matches word for word, and the
interpreter remains for anything else: another program, an address outside it, or a run of a
million backward jumps without waiting on the FIFO. `vcop2_headless` and the playable program
use the recompiled TGP and the harness the interpreter, so `tools/check_boot.sh` compares them;
with `TGP_INTERPRETER=1` `vcop2_headless` interprets too, which gives the same comparison for
scripted games (identical machine state and sound after 3,000 million instructions on each
of the three stages, never handing back to the interpreter).

## The 68000 program (`tools/recomp_m68k.py`, `model2/sound/m68k_native.h`)

The sound program is small (about 3,700 instructions in 14 KB of the ROM) and it is translated
to one C function, `m68kgen_execute()`, a drop-in replacement for Musashi's `m68k_execute()`.
The translator does not have a 68000 of its own: the CPU state stays in Musashi's structure
and each translated instruction is the body of Musashi's handler for that opcode, taken from
the generated `m68kops.c` and compiled inline with the opcode word as a constant. What goes
away is the fetch, the decoding and the dispatch; register numbers and addressing modes are
fixed at compile time, RAM and ROM are read directly, and branches to known places are gotos.
Two small helpers built with Musashi give the translator what it needs, both in the engine's
`tools/model2/`: `m68k_dasm.c` (instruction lengths, from Musashi's disassembler) and `m68k_ops.c`
(handler and cycle count of every opcode, from Musashi's own tables).

- Code is found from the reset and exception vectors, following branches. The program's jump
  tables are rows of `jmp (d16,PC)` reached through `lea (d8,PC,Dn),An` / `jmp (An)`; the rows
  after such a `lea` are entry points. More can be listed in `tools/seeds_m68k.txt`.
- The code can stop and resume at any instruction, as the interpreter does when the cycles of
  a call (256 per sample) run out; subroutine calls and returns use the 68000's own stack, and
  a return or any other computed jump goes through a `switch` on the program counter.
- After every instruction the program counter is compared with the expected one: Musashi
  takes an interrupt inside the instruction that changes the interrupt lines or the mask, and
  any write to the SCSP can do that.
- An address that was not translated runs in Musashi's interpreter, one instruction at a
  time, and is reported at the end of the run. The translation is used only if the program
  ROM has the hash it was made from; `M68K_INTERPRETER=1` makes `vcop2_headless` interpret
  everything, which is how the two are compared: same WAV and same RAM and registers after
  the attract mode and four minutes of each stage, with nothing handed to the interpreter.
  The 68000 takes about half the time it took interpreted (it was already a small part).
