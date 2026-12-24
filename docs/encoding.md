# Encoding results

The PS5 calls its engine VCN 2.0, but the encoder works like the one of VCN 2.2. AMD's
firmware does not know that. With the right settings the same hardware does better at
the same bitrate:

| 640x480 test clip, 1 to 3 Mbit/s | H.264 | HEVC |
| --- | --- | --- |
| Panning over a photo | +6 to +8 dB | +7 to +9 dB |
| Cut between two scenes | +7 dB | +7 to +8 dB |
| Fast zoom | +3 to +4 dB | +3 to +4 dB |
| Still picture | -0.4 to +0.6 dB | +10 to +13 dB |
| Noisy colour bars | up to +1 dB | -0.1 to +2 dB |

HEVC from AMD's firmware also has wrong colours there. To compare it at all we let it
code every picture on its own.

The engine loses detail in some HEVC blocks. open-vcn avoids nearly all of them, see
[the notes](engine.md#encoding-hevc).

## Size

![Firmware size: open-vcn 59 KB, AMD 404 KB](media/size.svg)

It is small partly because it does less: AMD's file can look at a picture twice before it
encodes it, and its rate control has more modes.
