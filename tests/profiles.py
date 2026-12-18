"""Check valid and rejected wiring with the configured host C compiler."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1] / "firmware"
with tempfile.TemporaryDirectory() as tmp:
    header = Path(tmp) / "configurations" / "test.h"
    header.parent.mkdir()
    source = Path(tmp) / "test.c"
    source.write_text('#include "boards/board_select.h"\n')
    for pin, value, diagnostic in [
        ("CS", "4", ""),
        ("CS", "5", "bsp_pin_conflict"),
        ("IRQ", "16", "GPIO16"),
        ("MOSI", "14", "HSPI"),
        *[("CS", str(i), "reserved GPIO") for i in (-1, 0, 1, 2, 3, 6, 11, 15, 17)],
    ]:
        header.write_text('#include "configurations/default.h"\n'
                          f'#undef RFID_PIN_{pin}\n#define RFID_PIN_{pin} {value}\n')
        p = subprocess.run([sys.argv[1], "-std=c99", "-fsyntax-only", "-DBSP_CONFIG=test",
                            "-I", tmp, "-I", root, "-I", root / "boards/d1_mini", source],
                           capture_output=True, text=True)
        if bool(p.returncode) != bool(diagnostic) or diagnostic not in p.stderr:
            raise RuntimeError(f"{pin}={value}: {p.stderr}")
