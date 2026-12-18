"""Read-only identification of registered Classic 1K and NTAG216 fixtures."""
import argparse
import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/python"))
from reader import Reader
from inventory_stand import profile, require

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--port", required=True)
parser.add_argument("--library", type=Path, required=True)
parser.add_argument("--chip", required=True)
parser.add_argument("--uid", required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
uid = bytes.fromhex(args.uid)
require(len(uid) in (4, 7), "Invalid fixture")
classic = len(uid) == 4
report = dict(port=args.port, completed=0, passed=False)
with args.output.open("x", encoding="utf8") as file:
    try:
        with Reader(args.port, str(args.library.resolve())) as r:
            info = r.info()
            require((info.major, info.minor, info.patch) == (0, 16, 0), "Firmware mismatch")
            require(bool(info.simulated) == args.port.startswith("sim://"), "Transport mismatch")
            require(r.chip().id == int(args.chip, 16), "Reader mismatch")
            initial = profile(r)
            first = None
            times = []
            for i in range(20):
                start = time.monotonic()
                tag = r.identify()
                times.append(round(1000 * (time.monotonic() - start), 2))
                require(tag.card.uid == uid, "Unexpected UID")
                require(first is None or bytes(tag) == first, "Identity changed")
                first = bytes(tag)
                report.update(model=tag.model_name, vendor=tag.vendor_id, user_bytes=tag.user_bytes,
                              operations=tag.operations, probe=tag.probe, sak=tag.card.sak,
                              atqa=bytes(tag.card.atqa).hex(), version=bytes(tag.version).hex())
                if classic:
                    require((tag.model, tag.user_bytes, tag.capabilities, tag.probe) == (2, 752, 15, 0),
                            "Unexpected Classic profile")
                    r.classic_auth(4, bytes([255]) * 6)
                    require(len(r.classic_read(4)) == 16, "Classic read failed")
                else:
                    require((tag.model, tag.user_bytes, tag.vendor_id, tag.last_page, tag.probe)
                            == (9, 888, 4, 225, 1), "Unexpected NTAG profile")
                    data = r.type2_read(0, 4)
                    require(data[:3] + data[4:8] == uid, "NTAG UID mismatch")
                report["completed"] += 1
            require(profile(r) == initial, "Device profile changed")
            report.update(passed=True, profile_unchanged=True, max_ms=max(times))
    except Exception as exc:
        report["error"] = str(exc)
        raise
    finally:
        json.dump(report, file, indent=2)
print(report)
