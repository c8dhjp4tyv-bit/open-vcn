# open-vcn

Open source firmware for VCN 2, the video engine in AMD graphics chips.

<p align="center">
  <img src="docs/media/demo.webp" width="640" alt="Animated night drive toward a setting sun with the title open-vcn">
</p>

<p align="center"><sub>HEVC video, decoded by open-vcn on a PlayStation 5 running Linux.<br>All 120 frames match FFmpeg bit for bit.</sub></p>

### Status

[![build](https://github.com/c8dhjp4tyv-bit/open-vcn/actions/workflows/build.yml/badge.svg)](https://github.com/c8dhjp4tyv-bit/open-vcn/actions/workflows/build.yml)
[![License: GPL-2.0-only](https://img.shields.io/badge/license-GPL--2.0--only-blue)](LICENSE)

Experimental. It works on the PlayStation 5 Slim, the only device it has been tested on.

### Documentation

- [How the engine works](docs/engine.md): registers, decoding, encoding, differences between cards
- [Registers](src/xtensa/vcn_regs.h): their numbers and names
- [Encoding results](docs/encoding.md): comparison with AMD's firmware on the PS5

## What is it?

When you play a video, a separate engine on the GPU does the work. That engine, VCN, has a
small processor of its own, which normally runs a closed file from AMD. open-vcn is a
replacement that you can read, change and build yourself.

![A video goes from the app through the Linux driver to the VCN chip, where open-vcn controls the decoding hardware](docs/media/how-it-works.svg)

## Supported formats

| Format | Decode | Encode |
| --- | --- | --- |
| **H.264** | ✅ 8-bit, progressive and interlaced | ✅ 8-bit, up to 4K |
| **HEVC** | ✅ 8-bit and 10-bit | ✅ 8-bit and 10-bit, up to 4K |
| **VP9** | ✅ 8-bit and 10-bit, up to 4K | – |

Not supported or not perfect yet:

- VP9 pictures that refer to pictures of another size.
- Damaged H.264 and HEVC pictures are reported as failed, but not repaired.
- The engine has a fault that loses detail in some HEVC blocks when it encodes. open-vcn
  avoids nearly all of them, see [the notes](docs/engine.md#encoding-hevc).
- If the engine stops, the driver has to reset VCN. That ends all running video jobs.

## Supported hardware

| Hardware | Status |
| --- | --- |
| **PlayStation 5** | ✅ Works |
| **RX 5000**, **Renoir** APUs | ❔ Never tried. These cards normally accept only firmware signed by AMD. |
| **Arcturus**, **Aldebaran** | ❌ Different engine layout, needs a port |

## Quickstart

Install the tools on Fedora:

```bash
sudo dnf install git gcc make python3 glibc-static binutils-xtensa-linux-gnu gcc-xtensa-linux-gnu
```

Get the code and build it:

```bash
git clone https://github.com/c8dhjp4tyv-bit/open-vcn && cd open-vcn
make && make fw
```

The firmware is `out/open_vcn.bin`. GCC 16.2 with binutils 2.47 always makes the same file,
wherever you build it. Other build systems can set the paths in the environment, see
[`build_fw.py`](scripts/build_fw.py).

## Running the tests

This boots the firmware in an emulator. You do not need a console or an AMD card:

```bash
make emu-test
```

A change that should not alter what the firmware does can be checked the same way. This runs two
builds over test streams, with a stand-in for the engine, and compares every register they write:

```bash
scripts/compare_fw.sh old.bin out/open_vcn.bin *.job
```

## Running it on a PS5

> [!WARNING]
> A bad build can freeze the GPU until you reboot. Save your work first. The test tools
> only change the firmware in memory, so a reboot always brings the installed one back.

You need Linux on the console, root access over `adb`, FFmpeg on your computer and the build
directory of the kernel that runs on the console.

```bash
export PS5_ADB=192.168.1.50:5555 KERNEL_OUT=path/to/kernel/out CLANG_BIN=path/to/clang/bin
make build/run_jobs && kmod/hil/build.sh && scripts/mkstreams_hevc.sh
scripts/jobs.sh out/open_vcn.bin own h_i640 h_b640
```

This decodes two test videos and checks every picture against the checksums in the file.

## Source tree

| Folder | Content |
| --- | --- |
| [`src/xtensa`](src/xtensa) | The firmware. Start with [`main.c`](src/xtensa/main.c). |
| [`src`](src) | Tool that reads and writes firmware files |
| [`emu`](emu) | Emulator and test programs |
| [`kmod`](kmod) | Kernel modules for tests on the console |
| [`scripts`](scripts) | Build, test streams, console tests |
| [`docs`](docs) | What we learned about the chip |

## Contributing

Issues and pull requests are welcome. The most useful thing right now is a report from
another VCN 2 card, even if it does not work.

- Run `make emu-test` before you send a change, and say which hardware you tried it on.
- Never add AMD firmware, disassembly or register recordings to the repository.
- [CONTRIBUTING.md](CONTRIBUTING.md) has the rules for names, style and commits.

## Where it comes from

We learned how the chip works from the Linux driver, Mesa, AMD's firmware in a disassembler
and recordings of what that firmware does on a real PS5. Many register values come from those
recordings. So this is not a clean-room project. The code is our own, and there are no AMD
files in this repository.

## License

GPL-2.0-only, see [LICENSE](LICENSE). open-vcn is not affiliated with AMD or Sony.
