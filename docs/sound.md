# Sound (`src/audio/sound_board`, `src/audio/scsp`, `third_party/musashi`)

Back to [the architecture](ARCHITECTURE.md). How the 68000 program is translated is in
[the recompilers](recompilers.md#the-68000-program-toolsrecomp_m68kpy-srcaudiom68k_nativeh).

## The sound board

The sound board is a 68000 at 11.2896 MHz and the SCSP (YMF292-F), sharing 512 KB of RAM. The
68000 is Musashi (MIT, see `third_party/musashi/README.md`); the SCSP and its effects DSP are
MAME's `scsp.cpp`/`scspdsp.cpp` (BSD-3) without the device framework: timers count output
samples and MIDI bytes arrive whole. CPU and chip advance together, 256 CPU cycles per sample
(44,100 Hz).

The game talks to it through the main board's i8251 UART into the SCSP's MIDI input, 31,250
baud. `Model2Board` models the transmitter: TxRDY raises interrupt 10 while it is enabled (also
when the enable mask is written, as MAME's `irq_mask_delayed_update`), and the game's handler
sends its queue one byte per interrupt. Nothing comes back from the sound board, so the i960
side does not depend on it and the reference harness runs without it.

`src/audio/sound_host.*` keeps the sound board at the main CPU's time (44,100 samples per
12,500,000 instructions), delivering each MIDI byte at the moment it was sent.
`vcop2_headless --wav FILE` writes the whole run to a WAV.

## Music and effects apart

Music and effects have their own volume (MUSIC and EFFECTS in the AUDIO menu). The game sends
three-byte commands `a0 XX YY`: XX 0x10 starts a tune, 0x11-0x13 play effects and voices. The
sound driver hands the SCSP's slots out in turn and streams samples into per-slot buffers, so
neither the slot nor the sample address says which is which.

In the window there are two sound boards instead: one gets the music commands, the other the
effect commands, every other byte goes to both, and the two outputs are mixed with a gain each.
A command's kind is only known at its second byte, so each command reaches its board two bytes
late but byte by byte, as far apart as the game sent them (`SoundHost::route`, `advance`): the
driver takes one byte per MIDI interrupt, and the three bytes at once put it out of step until
it took no more commands (a looping effect, such as the swinging chandelier in stage 1, left on
and every other effect gone). At the end of a run the effects board's report shows its MIDI
bytes lost (0 when well).

Musashi's CPU state is global, so each board keeps its own context and puts it in place before
it runs (`Model2Sound::activate`).

Without a window there is one board, as the arcade; `--sound-split MUSIC EFFECTS` (gains, 0..1)
tries the split headless; `--hold 0x502090 4` keeps player 1's lives (`vc2::P1_LIVES`), to get
far in a test run.
