"""Count rising edges using the simulator's one millisecond LED status step."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/python"))
from reader import Reader


def pulses(reader, duration):
    samples = [reader.led()[1] for _ in range(duration)]
    return sum(on and not prev for on, prev in zip(samples, [False] + samples))


for port, mask, count in [
    ("", 1, 2), ("", 2, 1), ("blank-ntag216", 4, 2),
    ("collision", 8, 3), ("empty", 8, 0), ("missing", 32, 5), ("", 16, 2)
]:
    with Reader("sim://" + port, sys.argv[1]) as r:
        r.config_apply(r.config_get(), mask)
        if mask == 16:
            r.lab_begin()
        elif mask != 1:
            try:
                r.scan()
            except OSError as exc:
                assert exc.errno == {"empty": 0x201, "missing": 0x101, "collision": 0x203}[port]
            if mask == 4:
                r.type2_info()
                r.type2_write(8, b"1234")
        duration = {1: 3100, 32: 900, 16: 1450}.get(mask, 800)
        assert pulses(r, duration) == count, (port, mask)
        if mask == 16:
            r.lab_end()
