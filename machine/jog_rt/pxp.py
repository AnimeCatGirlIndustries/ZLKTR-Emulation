"""Synchronous subset of RT1050 RM rev 4 ch. 36 for stock GUI probes."""

from bitmap import HEIGHT, WIDTH

BASE = 0x402B4000
CTRL, STAT, OUT, DST, DST2, PITCH, LRC, PS_UL, PS_LR, AS_UL, AS_LR = range(0, 0xB0, 16)
BACKGROUND, AS_CTRL, SRC, AS_PITCH = 0x100, 0x150, 0x160, 0x170
DISABLED = (0x10001, 0)
RGB565 = 14


def pixel(rgb):
    return ((rgb >> 8 & 0xF800) | (rgb >> 5 & 0x7E0) | (rgb >> 3 & 31)).to_bytes(
        2, "little"
    )


class Pxp:
    def __init__(self, fetch, store, window):
        self.fetch, self.store, self.window = fetch, store, window
        self.reg = {
            key: 0 for key in (*range(0, 0xB0, 16), BACKGROUND, AS_CTRL, SRC, AS_PITCH)
        }

    def read(self, offset, size=4):
        if size != 4 or offset not in self.reg:
            raise ValueError(f"unsupported PxP read {offset:#x}/{size}")
        return self.reg[offset]

    def write(self, offset, value, size=4):
        if size != 4:
            raise ValueError("expected word write")
        if offset in (PITCH, AS_PITCH) and not 0 <= value <= 0xFFFF:
            raise ValueError("pitch exceeds 16-bit field")
        if offset == BACKGROUND and not 0 <= value <= 0xFFFFFF:
            raise ValueError("background exceeds 24-bit field")
        if offset == STAT + 8 and value == 1:
            self.reg[STAT] = 0
        elif offset == CTRL + 4 and value in (1, 2, 3):
            if value & 1:
                if self.reg[STAT]:
                    raise ValueError("completion pending")
                self.draw()
                self.reg[STAT] = 1
            self.reg[CTRL] |= value & 2
        elif offset in self.reg and offset not in (CTRL, STAT):
            self.reg[offset] = value
        else:
            raise ValueError(f"unsupported PxP write {offset:#x}={value:#x}")

    def extent(self, addr, pitch, row, height):
        limit = addr + (height - 1) * pitch + row
        if pitch < row or not self.window[0] <= addr < limit <= self.window[1]:
            raise ValueError("invalid DMA span")
        return limit

    def draw(self):
        r = self.reg
        w, h = (r[LRC] >> 16) + 1, (r[LRC] & 65535) + 1
        if (
            w > WIDTH
            or h > HEIGHT
            or r[OUT] != RGB565
            or r[DST2]
            or (r[PS_UL], r[PS_LR]) != DISABLED
        ):
            raise ValueError("unsupported output or process surface")
        end = self.extent(r[DST], r[PITCH], 2 * w, h)
        bounds = r[AS_UL], r[AS_LR]
        if bounds == DISABLED:
            rows = [pixel(r[BACKGROUND]) * w] * h
        else:
            if bounds != (0, w << 16 | h) or r[AS_CTRL] != 0xFF00:
                raise ValueError("expected stock full opaque ARGB8888 surface")
            src_end = self.extent(r[SRC], r[AS_PITCH], 4 * w, h)
            if not (src_end <= r[DST] or end <= r[SRC]):
                raise ValueError("overlapping DMA")
            rows = []
            for y in range(h):
                data = self.fetch(r[SRC] + y * r[AS_PITCH], 4 * w)
                if len(data) != 4 * w or data[3::4] != b"\xff" * w:
                    raise ValueError("short or translucent row")
                rows.append(
                    b"".join(
                        pixel(int.from_bytes(data[i : i + 3], "little"))
                        for i in range(0, len(data), 4)
                    )
                )
        for y, row in enumerate(rows):
            self.store(r[DST] + y * r[PITCH], row)
