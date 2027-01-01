# Notes on the VCN 2 engine

What we know about the hardware, in the order in which the firmware needs it. The numbers of
all registers are in [`vcn_regs.h`](../src/xtensa/vcn_regs.h).

## Registers

The VCPU, the small processor that runs the firmware, sees register R at `0x9feffe00 + R * 4`.
R is the number in the kernel's `vcn_2_0_0_offset.h`. The name tells how sure we are:

| Name | Meaning |
| --- | --- |
| `UVD_...`, `MDM_...` | AMD's name, from the headers of the kernel. Seven of them are only in the header of VCN 2.5, each 0x5c further up. |
| `VCN_...` | Our name for what the register does in our experiments |
| `VCN_..._4B7` | We know what it is for, but not how it differs from its neighbours |
| `VCN_UNKNOWN_...` | It has to be written, and we do not know why |

Each unit of the decoder has a block of registers. In all of them the second register shows and
clears events, the third switches the unit on, and the fourth shows what is still going on.

| From | Unit |
| --- | --- |
| 0x400 | reader and parser |
| 0x480 | residual data, intra prediction |
| 0x4c0 | prediction from other pictures |
| 0x500 | motion vectors |
| 0x540 | deblocking, SAO |

`CLOCKS` in the file of each codec lists the units that AMD's firmware turns on for it. The
encoder needs `IME` and `SMP` only for P pictures, so these two should be the motion search. The
kernel does not say which clock belongs to which block of registers.

## The processor

It is a little-endian Tensilica Xtensa. The code starts at `0x60000000` and the reset vector is
`0x60000180`. The default of the free Xtensa tools is a big-endian processor with the same
instructions. [`xtensa_config.c`](../scripts/xtensa_config.c) tells the compiler about ours.

| Address | Memory |
| --- | --- |
| `0x60000000` | firmware |
| `0x61000000` | stack |
| `0x62000000` | session data |
| `0x63000000` to `0x67000000` | five windows to GPU memory |
| `0x88000000` | memory shared with the driver |
| `0xc9000000` | window for fences |

The caches have 24 KB (instructions) and 16 KB (data) in lines of 64 bytes. After power-up they
hold anything, also lines that look locked, and those cannot be dropped. Unlock everything
first.

`UVD_LMI_VCPU_CACHE_VMID` (0x1fc) must stay 0. It holds the VMID of the firmware's own memory,
survives a reset of the VCPU, and nobody else clears it.

## Talking to the driver

- Fence addresses use VMID 0. Wait for bit 5 of `UVD_LMI_STATUS` after the write.
- Writing 1 to `UVD_ENGINE_CNTL` at the end of an indirect buffer starts a decode job.
- `UVD_STATUS` is 2 when idle, 0x26 during decoding and 0x46 during encoding. The driver looks
  at bit 2 before it switches VCN off. It must stay set as long as the engine works.
- If the engine stops, AMD's firmware waits forever: no fence, still busy. The driver's
  timeout then resets VCN. open-vcn does the same when the encoder stops. We tried it on the
  PS5: with a build that stops in the middle of a picture, the driver reset VCN and the next
  jobs ran. After a broken
  picture in the decoder it resets the units itself and goes on.
- If an encoded picture does not fit, both report success and the size it would have had.
- While the driver sets up a ring, it sets bit 0 of byte 57, 58 or 59 in the shared
  memory. Leave the ring alone then, or old jobs run again.

## Reading the video

The bits of the stream come through core ports. Two instructions that the assembler
does not know drive them: `00 s3 a6` selects port `a[s]` and `t0 10 a6` moves `a[t]`
through it.

| Port | Result |
| --- | --- |
| 0, 1 | unsigned and signed Exp-Golomb value |
| `n << 8 \| 2` | n bits |
| 4 | 1 when a slice is ready; first wait for a bit of 0x3fc00000 in `VCN_READER_STATUS`, or the VCPU hangs |
| 6 | start of the CABAC data |

## Memory protection

Context registers go through `UVD_CTX_INDEX` (index) and `UVD_CTX_DATA` (data).

- 0x99, 0x9a and 0x162 hold a VMID for each memory client.
- 0x11f to 0x153 hold the first and last 256-byte block of each surface. Bits 40 to 55
  of the addresses are in separate registers.

## H.264

The engine decodes a whole slice after one command.

Interlaced video needs little more: a bit for MBAFF or for the top or bottom field in a
dozen registers. A field is a picture of half the height. Its references are fields, with
bit 5 (top) or 6 (bottom) in the slot number. `find_motion()` shows where direct blocks
find the motion of a frame that was decoded as two fields, and the other way round. For
this open-vcn notes in the session buffer which slots hold field pairs.

The motion of a picture is kept for later B pictures, 128 bytes for each macroblock and 64 from
level 3.1 on. That of the bottom field comes behind that of the top field, at a multiple of 256
bytes: `VCN_MOTION_WRITE_OFFSET` and `VCN_MOTION_READ_OFFSET` ignore the low 8 bits. Without the
padding, a 720x480 picture has the bottom field one macroblock too early. Then the end of the top
field is lost, and direct blocks of bottom fields take the motion of a neighbour. Sizes like
640x480 fit by chance.

In the lists of references (`VCN_REF_LIST0` and `VCN_REF_LIST1`, a byte for each entry), bit 7
marks a long-term picture. Temporal direct blocks need it: they take the motion to such a picture as it is, and
scale all other motion by the distance in time (8.4.1.2.3 in the H.264 standard).

`scripts/mkstreams_interlaced.sh` makes streams for both.

- Port `mb_y << 16 | mb_x << 8 | 0x1d` starts a slice.
- Port `0x1000c | type << 8 | tag << 12` waits for its end. `type` is 0 for I, 2 for P and 4
  for B. `tag` is bits 8 to 12 of the previous result; a wrong tag ends the wait too early.
- Before the registers change for the next slice, these must be 0: `VCN_PARSER_STATUS` &
  0x13ff, `VCN_RESIDUAL_STATUS` & 0x8001, `VCN_MV_STATUS` & 2, `VCN_DEBLOCK_STATUS` and
  `VCN_INTER_STATUS` & 0xf.

Applications can number their pictures higher than the store is large, FFmpeg up to 17. AMD's
firmware gives them places of its own. See `find_places()`.

## HEVC

<img src="media/blocks.webp" width="400" align="right" hspace="16" alt="A dark picture lights up in 64 by 64 pixel blocks, row by row">

An HEVC picture is a grid of blocks. The hardware can decode a block, but it does
not know which one is next or what surrounds it.

open-vcn reads the header of the picture, finds the older pictures it builds on and
then starts every block by hand. A 1080p video at 30 frames per second takes more
than 15,000 of these steps each second.

<br clear="right">

The firmware starts every coding tree block. For block (x, y):

1. Wait until `VCN_PARSER_PENDING`, `VCN_RESIDUAL_EVENT`, `VCN_INTER_EVENT` and `VCN_MV_EVENT`
   are 0.
2. Move through port `next_x << 24 | y << 16 | x << 8 | 9`. `next_x` is 0 in the last column.
3. Wait again and use the port that names the neighbours of the block, `...0a`. Selecting it
   starts the work, moving a word through it waits for the end. For the last block, only select
   it.

The word that comes back in step 3 is 1 at the end of a slice. Read the next header, use port
`0xe`, wait for bit 24 of `VCN_EVENT_STATUS` and for the units, then write the slice registers.
A dependent slice needs none of that: port `0x10b` saves the CABAC contexts at the end of the
one before and `0x20b` loads them.

The neighbours are bits of the port: left 20, above 21, above right 22, above left 23.
They count only inside the same slice. Bits 8 and up hold a block counter that starts at
0 with every slice. See `block_port()` in `hevc.c`.

Port `0xe` also ends the last slice. With WPP, port `0x80b` saves the CABAC contexts after the
second block of a row. At the end of the row, ports `0xc`, `6` and `0x100b` restart
CABAC with them.

Reference pictures go into tables. `VCN_REF_TABLE` selects the table, `VCN_REF_TABLE_INDEX` the
index, and `VCN_REF_TABLE_DATA` takes the values.

| Table | Content |
| --- | --- |
| 0x45 | offset of every picture slot |
| 0x43 | order counts, list 1 from index 0x10 |
| 0x41 | weights and offsets, list 1 from index 0x20 |

10-bit reference pictures take 12 bits per sample. The registers that change are in
`set_sample_size()` and `begin_picture()`. The width of the reference pictures comes from the
driver.

The driver may use more slots than the stream asks for, so the tables follow the
highest slot in the message. PCM, long-term references, reordered lists and a few
header flags are checked only against the register values of AMD's firmware, because
no encoder we have makes such streams.

## VP9

The firmware reads the compressed header and starts every 64x64 block. The engine counts
symbols and adapts the probabilities itself.

- Port `n << 6 | 4` opens the next n bytes of the frame. Port `p << 8 | 0xc` reads one bool
  with probability p.
- The new probabilities go into the driver's table (`rvcn_dec_vp9_probs_t`). A field holds the
  coded difference, `inv_map_table[x] - 1`, or 255 for no change. Motion vector fields hold the
  new value, and a mask at the start says which ones are new.
- `VCN_TABLE_COPY_340` and the two after it copy tables between memory and the engine: the
  saved context before the frame, the new one after it. Port 9 adapts the probabilities at the
  end.
- A block starts with port `next_x << 24 | y << 16 | x << 8 | 8`, then the `...0a` port. Port
  `end << 20 | start << 8 | 0xe` opens a tile, in units of 8 pixels.
- Motion vectors and segment numbers of the last frame are needed again. Two buffers each take
  turns. Which one is next is kept in the session buffer, because the frames of several videos
  can be mixed.

When the data of a picture is damaged, the engine stops in the middle, and what it has written
by then is different each time. open-vcn then lets it decode another picture in its place, which
shows the last one again, or grey. That needs only zeros as data and a segment with the features
"use the last picture" and "nothing left over". See `replace_picture()`.

## Finishing a picture

Wait for `CTX 0xa5 & 0x4cf0000 == 0x4cf0000`: only then is the picture in memory. Then
reset the reader. Otherwise it goes on with the old address the next time VCN is
powered up, and causes a page fault.

## Pictures larger than 4096

HEVC and VP9 go up to 8192x4352. Above 4096 in width or height some line buffers double, and
the top bits of `VCN_DEBLOCK_SIZE` move to bits 8 and 10. See `set_filter_size()` and `wide` in
the line buffer setup. Both are bit-exact on the PS5 up to 5120x2880; 8K does not fit into the
memory of the test helper.

## Encoding H.264

The driver sends a list of packets. `encode.c` reads them, `h264_enc.c` runs the engine.
There is one step for each 16x16 block, and up to three blocks are under way at once.

- HEVC decoding and the encoder share a unit (bit 17 of the soft reset, `UVD_SOFT_RESET`). The
  encoder has to reset it at the end. HEVC decoding cannot do it later, because the encoder's
  part has no clock then, and it hangs at its first block.
- The encoder has a core port of its own: `00 7s a6` selects it, and `t0 50 a6` waits for the
  oldest block. The first word is the number of bits so far, bit 0 of the second marks the last
  block of a slice. If the engine stops, this blocks the VCPU for good. We know of no register
  yet that tells beforehand.
- `VCN_H264_ENC_START` starts a block. Bit 29 marks the last one of a slice.
  `VCN_H264_ENC_BLOCK_QP` is `qp << 6`. Read `VCN_H264_ENC_START` back before the port is used:
  ports do not wait for register writes.
- Every 4 blocks `VCN_H264_ENC_FETCH` fetches the next part of the source. Every 8 blocks it
  also fetches the reference picture, up to 15 blocks ahead. Pictures must be at least 128
  wide.
- The slice header goes through a bit writer: value in `VCN_WRITER_DATA`, length in
  `VCN_WRITER_BITS`, start in `VCN_WRITER_CMD`. It has to be complete (bit 1 of
  `VCN_WRITER_STATUS`) before the third block starts.
- `MDM_ENC_PIPE_BUSY` has the busy bits: 0x180 for the fetches, 0x3d for the blocks, 0x38 for
  the writer. At full speed these waits matter. Through the emulator it works without them.
- `VCN_WRITER_TOTAL` is the length of the stream in bits.
- In P pictures the engine of the PS5 stops at the second block of the next slice, also with
  AMD's firmware. The slice before has to be pushed out like the end of a picture, with three
  writes to `VCN_ENC_FLUSH`, and the new header has to be there before the first block. See
  `end_slice()`.

## Encoding HEVC

`hevc_enc.c` works in steps of one 64x64 block. The stages of the engine sit on different
blocks: while one is searched for motion, the one before gets its modes and the one before
that is written and filtered. `encode_blocks()` moves all of them on by one block.

- Each stage has one register that starts it: `VCN_SEARCH_START` search, `VCN_PREDICTION_START`
  prediction, `VCN_MODES_START` modes, `VCN_FILTER_START` filter, `VCN_OUTPUT_START` and
  `VCN_BITS_START` output. The others only prepare values.
- `MDM_ENC_PIPE_BUSY` has the busy bits: 0x1181 for the search, 0x10bc for the modes, 0x11bd
  for all.
- `VCN_DMA_SLOT` and `MDM_DMA_CMD` load the source and the older picture. Each row of blocks
  sees 48 lines more above and below. The window moves in pieces 64 wide.
- The slice header must be ready before the second block is written.
- Pictures two blocks wide stop the engine of the PS5, so open-vcn refuses anything below 192
  (after rounding up to 64) in width.

**The PS5 is not what it says.** It reports a version of its own (0x2001b), and AMD's firmware
treats it like VCN 2.0. Its encoder is of the kind of VCN 2.2, which keeps more of the older
picture: other line buffers, bit 19 of `VCN_BUFFER_CTRL`, bit 12 in the last word of the loads.
With the settings of VCN 2.0 HEVC takes the colours of the older picture from the wrong places,
and H.264 finds much worse motion. `encoder_is_22()` picks the right ones. The values of the
motion search are our own.

**A fault in the engine.** In 16x16 and 32x32 blocks that take their motion from a neighbour
("merge"), it never codes the luma that is left over, only the chroma. New detail in such a
block gets lost, whatever the QP. AMD's firmware has the same marks. Bits 16 and 8 of
`VCN_SEARCH_MERGE` turn these blocks off, for 16x16 and 32x32. `VCN_SEARCH_MERGE` can change
from block to block, `VCN_SEARCH_LIMIT_DATA` keeps its value. A still background then takes 18
more bits for each 64x64 block, so open-vcn turns them off only around blocks that took many
bits in the last picture, after a key picture and in every 16th picture. See `plan_merge()`. In
60 pictures of scrolling text 1233 bad 8x8 blocks became 40, and none stays longer than two
pictures. The longer motion search takes up to four times as long, so 4K uses it only with the
quality preset.

## More encoder input

- 10 bit needs P010 input or RGB with 10 bits. The blocks get a different weight in the last
  stage, see `weight_10bit()`.
- SAO keeps a fifth block in the engine. The CABAC state of its flags is in `VCN_SAO_STATE_OUT`
  after a block and goes into `VCN_SAO_STATE_IN` before the next one.
- For "VBAQ" the engine measures how busy each block is. In H.264 it changes the QP by itself;
  in HEVC the firmware adds `VCN_ACTIVITY_QP` >> 22 to the QP of the block.
- HEVC slices can start at any block. Neighbours in other slices do not count, see `around()`.
- An application can send a quality for each block (packet 0x14). The slice header has the QP
  of the first block.
- RGB passes through the EFC unit, see `enc_color.c`. It reads 8 pixels and 2 lines around each
  block. `VCN_EFC_UNITS` names a unit for each colour. In H.264 AMD uses 0x40, 0x41 and 0x42,
  but the PS5 has no 0x42: red is lost and blue takes its place, also with AMD's firmware.
  open-vcn uses 0x2a there.

## Differences between cards

We ran AMD's firmware for other cards in the emulator, with the answers of the PS5's
engine. None of this has been tried on the cards.

- AMD uses the same code for Navi12, Navi14, Renoir and Green Sardine. The Navi10 file is older
  but drove the engine the same way in 232 pictures.
- The memory layout differs. The driver leaves it in `UVD_GFX10_ADDR_CONFIG`.
  `VCN_ADDR_CONFIG_977` takes the whole value; `UVD_MIF_RECON1_ADDR_CONFIG`,
  `UVD_MIF_RECON1_UV_ADDR_CONFIG` and entries 4 and 14 behind `VCN_SURFACE_INDEX` take `value &
  0x18703f`.
- Version 0x20002 in `UVD_VERSION`, which should be VCN 2.2, needs two more line buffers and
  the picture size. See `setup_vcn22()` in `engine.c`.
- The kernel lists MPEG-2, MPEG-4 and VC-1 for these cards. None of AMD's five files we looked
  at decodes them: they read the message and report success without a picture.
- On PC cards the driver uses dynamic power gating (bit 8 of `UVD_POWER_STATUS`) and leaves it
  to the firmware which blocks have power. `UVD_PGFSM_CONFIG` has 2 bits for each block, 1 for
  on and 2 for off: 0x2aaaa0 at the start, 0x2a5550 for decoding, 0x155560 for encoding. See
  `power()`.
- `amdgpu.fw_load_type=0` asks the driver to load firmware without the PSP, which checks
  signatures. We have not seen it work on a card.
- During a job bit 31 of `PCTL_MMHUB_DEEPSLEEP` keeps the memory hub awake.
- In VCN 2.5, more than half of the registers have other numbers.