<p align="center">
  <img src="docs/media/demo.webp" width="640" alt="Animated night drive toward a setting sun with the title open-vcn">
</p>

<p align="center"><b>Open source firmware for the video engine in AMD graphics chips.</b></p>

This clip is HEVC video, and every frame you see was decoded by open-vcn on a
PlayStation 5 running Linux. All 120 frames match FFmpeg bit for bit.

When you play a video, your processor hardly does any work. A separate engine on
the GPU, called VCN, does it instead. That engine has a small processor of its own,
and it normally runs a closed file from AMD.

open-vcn is a replacement you can read, change and build yourself.

![A video goes from the app through the Linux driver to the VCN chip, where open-vcn controls the decoding hardware](docs/media/how-it-works.svg)

## One block at a time

<img src="docs/media/blocks.webp" width="400" align="right" hspace="16" alt="A dark picture lights up in 64 by 64 pixel blocks, row by row">

An HEVC picture is a grid of blocks. The hardware can decode a block, but it does
not know which one is next or what surrounds it.

open-vcn reads the header of the picture, finds the older pictures it builds on and
then starts every block by hand. A 1080p video at 30 frames per second takes more
than 15,000 of these steps each second.

<br clear="right">

## What plays today

| Format | Status |
| --- | --- |
| ✅ **H.264** | 8-bit video, progressive and interlaced |
| ✅ **HEVC** | 8-bit and 10-bit video |
| ✅ **VP9** | 8-bit and 10-bit video, up to 4K |
| ✅ **H.264 encoding** | up to 4K |
| 🟡 **HEVC encoding** | 8-bit and 10-bit, from 192x128 up to 4K, also from RGB; text and other hard edges can show marks |

Android apps on the PS5 can use it too. The 14 clips we tried through Android's own
player interface gave exactly the same pictures as with AMD's firmware.

## Encoding on the PS5

The PS5 calls its engine VCN 2.0, but the encoder works like the one of VCN 2.2. AMD's
firmware does not know that. With the right settings the same hardware does better at
the same bitrate:

| 640x480 test clip, 1 to 3 Mbit/s | H.264 | HEVC |
| --- | --- | --- |
| Panning over a photo | +5 to +8 dB | +7 to +8 dB |
| Cut between two scenes | +6 dB | +7 dB |
| Fast zoom | +2 to +3 dB | +2 to +3 dB |
| Still picture | about the same | +9 to +12 dB |
| Noisy colour bars | up to +1 dB | -0.4 to +1.8 dB |

HEVC from AMD's firmware also has wrong colours there. To compare it at all we let it
code every picture on its own.

**Known problem:** HEVC leaves some marks at hard edges such as text. For screen recordings
H.264 is the better choice for now.

![Firmware size: open-vcn 58 KB, AMD 404 KB](docs/media/size.svg)

It is small partly because it does less: AMD's file can look at a picture twice before it
encodes it, and its rate control has more modes.

## Will it run on my card?

| Card | Does it work? |
| --- | --- |
| **PlayStation 5** | Yes. This is where all testing happens. |
| **RX 5000** and **Renoir** APUs | Not yet. The code sets up the chip the way AMD's does, but these cards normally load only firmware signed by AMD (`amdgpu.fw_load_type=0` may get around that), and nobody has run open-vcn on one. |
| **Arcturus** and **Aldebaran** | No. Their engine is laid out differently and needs a port. |

> [!WARNING]
> This is an experiment. A bad build can freeze the GPU until you reboot. The test
> tools only change the firmware in memory, so a reboot always brings AMD's back.

## Build it

On Fedora:

```bash
sudo dnf install gcc make python3 glibc-static binutils-xtensa-linux-gnu gcc-xtensa-linux-gnu
```

```bash
make && make fw && make emu-test
```

You get `out/open_vcn.bin`. The last step boots it in an emulator, so you can work on
the firmware without a console.

<details>
<summary><b>Run it on a PS5</b></summary>

<br>

You need root access over `adb` and the build directory of the kernel that is running
on the console. Save your work first and keep the console awake.

```bash
export PS5_ADB=192.168.1.50:5555 KERNEL_OUT=path/to/kernel/out CLANG_BIN=path/to/clang/bin
```

```bash
make build/run_jobs && kmod/hil/build.sh && scripts/mkstreams_hevc.sh
```

```bash
scripts/jobs.sh out/open_vcn.bin own h_i640 h_b640
```

This decodes two test videos and checks every picture against the checksums that the
encoder put into the file.

</details>

## Look inside

- [`src/xtensa`](src/xtensa) is the firmware. Start with [`main.c`](src/xtensa/main.c),
  then [`hevc.c`](src/xtensa/hevc.c) or [`vp9.c`](src/xtensa/vp9.c).
- [`emu`](emu) is the emulator.
- [`kmod`](kmod) and [`scripts`](scripts) test it on real hardware.
- [`docs/engine.md`](docs/engine.md) explains what we learned about the chip.

## Where it comes from

We learned how the chip works from the Linux driver, Mesa, AMD's firmware in a
disassembler and recordings of what that firmware does on a real PS5. So this is
not a clean-room project. The code is our own, and there are no AMD files in this
repository.

open-vcn is free software under the [GPL 2.0](LICENSE). It is not affiliated with AMD
or Sony.
