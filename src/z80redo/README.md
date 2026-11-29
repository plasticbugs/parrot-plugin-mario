# src/z80redo

The kit's `lib/z80` (MAME 0.288's Z80, BSD-3-Clause, by Juergen
Buchmueller and Andrei I. Holub; see `LICENSE`), with one change: MAME's
access redo. In MAME, when a CPU's timeslice ends at a memory or I/O
access (a `!!` step in `z80.lst`) and the access was marked to be redone
(`cpu_device::retry_access()`), the Z80 gives the access's cycles back and
does it again at the start of its next slice. Mario Bros.' sound handler
`tune_r` calls `m_maincpu->retry_access()` on every second read the sound
CPU makes, so MAME's Z80 ends some of its slices a few cycles early, and
some writes happen twice.

`z80gen.py` here puts a label before each `!!` access and asks the board
(`Z80_REDO(cpu)`, default 0) when a slice ends there. `z80_ops.h` is its
output from MAME 0.288's `z80.lst`:

```sh
python3 -I z80gen.py z80.lst z80_ops.h
```

`z80.c` and `z80.h` are the kit's, with `Z80_REDO`'s default added.
