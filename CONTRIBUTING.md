# Contributing

## Registers

- Write no register number into the code. It gets a name in `src/xtensa/vcn_regs.h` first.
- Take AMD's name when a header of the kernel has one.
- A name of ours says what the register does, not what we guess. If we only know that it has to
  be written, it is `VCN_UNKNOWN_` and the number.
- The same goes for bits: name those that you understand and leave the rest as a number.
- What you find out about the hardware goes into `docs/engine.md`, with how you know it.

## Code

- `clang-format -i src/xtensa/*.[ch] emu/*.[ch]` gives the style: that of the kernel, but with 4 spaces.
- One function reads the bits of a header, another writes the registers.
- Every wait has an end. If the engine does not answer, do not go on as if it did.

## Tests

- `make emu-test` has to pass.
- If a change should not alter what the engine is told, show it with `scripts/compare_fw.sh`.
- Anything else needs a run on real hardware. Say which one.

## Commits

- The subject says which part it is about: `h264: split the slice code`.
- One change per commit, and every commit builds.
- Never add AMD firmware, disassembly or register recordings.
