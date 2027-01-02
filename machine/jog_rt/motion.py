"""Discrete ticks between serviced events, with one ENC1 phase per edge."""

COMPARE = 0x7106  # Channel 2 compare in nominal 1.92 us ticks.


class Motion:
    def __init__(self):
        self.raw = self.elapsed = 0

    def advance(self, ticks, direction=0):
        # Deliver the first timeout before any later edge. After timeout the
        # next capture only rearms, so its wrapped period is not consumed.
        end = self.elapsed + ticks
        if ticks < 0 or direction not in (-1, 0, 1) or self.elapsed < COMPARE < end:
            raise ValueError("split steps at the first channel 2 compare")
        pending = self.elapsed < COMPARE == end
        self.elapsed = 0 if direction else end
        self.raw = (self.raw + direction * 4) & 0xFFFFFFFF
        return self.raw, (end & 0xFFFF) if direction else None, pending
