# SPDX-License-Identifier: GPL-2.0-only
"""Bits of H.264, HEVC and VP9 headers."""


def align(value, size):
    return (value + size - 1) // size * size


def nal_units(data):
    """The NAL units of an Annex B stream, without start codes."""
    start = data.find(b"\0\0\1")
    while start >= 0:
        end = data.find(b"\0\0\1", start + 3)
        yield data[start + 3:end if end >= 0 else len(data)].rstrip(b"\0")
        start = end


def unescape(data):
    return data.replace(b"\0\0\3", b"\0\0")


def escape(data):
    """Add the bytes that keep start codes out of a NAL unit."""
    out, zeros = bytearray(), 0
    for byte in data:
        if zeros >= 2 and byte <= 3:
            out.append(3)
            zeros = 0
        out.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    return bytes(out)


class BitReader:
    def __init__(self, data):
        self.data = data + bytes(8)
        self.pos = 0

    def u(self, count=1):
        value = 0
        for _ in range(count):
            value = value << 1 | self.data[self.pos >> 3] >> (7 - (self.pos & 7)) & 1
            self.pos += 1
        return value

    def su(self, count):
        """VP9: the sign comes last."""
        value = self.u(count)
        return -value if self.u() else value

    def ue(self):
        zeros = 0
        while not self.u():
            zeros += 1
        return (1 << zeros) - 1 + self.u(zeros)

    def se(self):
        k = self.ue()
        return (k + 1) // 2 if k & 1 else -(k // 2)

    def rest(self):
        """What is left, up to and with the stop bit, as a list."""
        bits = "".join(f"{byte:08b}" for byte in self.data).rstrip("0")
        return [int(bit) for bit in bits[self.pos:]]


class BitWriter:
    def __init__(self):
        self.bits = []

    def u(self, count, value):
        self.bits += [value >> i & 1 for i in range(count - 1, -1, -1)]

    def ue(self, value):
        self.u(2 * (value + 1).bit_length() - 1, value + 1)

    def se(self, value):
        self.ue(2 * value - 1 if value > 0 else -2 * value)

    def align(self):
        self.bits += [0] * (-len(self.bits) % 8)

    def end(self):
        self.bits.append(1)
        self.align()

    def bytes(self):
        self.align()
        text = "".join(map(str, self.bits))
        return bytes(int(text[i:i + 8], 2) for i in range(0, len(text), 8))
