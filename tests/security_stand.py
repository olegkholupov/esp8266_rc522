"""One RF session, no authentication or writes. READ may advance the NTAG NFC counter."""
import argparse
import json
from pathlib import Path
from inventory_stand import Reader, profile, require

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--port", required=True)
parser.add_argument("--chip", required=True)
parser.add_argument("--uid", required=True)
parser.add_argument("--library", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
report = dict(port=args.port, passed=False, snapshots=0)
with args.output.open("x", encoding="utf8") as file:
    try:
        with Reader(args.port, str(args.library.resolve())) as r:
            info = r.info()
            require((info.major, info.minor, info.patch) == (0, 16, 0), "Firmware mismatch")
            require(bool(info.simulated) == args.port.startswith("sim://"), "Transport mismatch")
            require(r.chip().id == int(args.chip, 16), "Reader mismatch")
            initial = profile(r)
            card = r.identify()
            require(card.model == 9 and card.card.uid == bytes.fromhex(args.uid), "Wrong fixture")
            baseline = None
            for _ in range(20):
                v = r.type2_security()
                require(v.last_page == 225 and not v.legacy, "Wrong geometry")
                require(baseline is None or bytes(v) == baseline, "Protection changed")
                baseline = bytes(v)
                report["snapshots"] += 1
            report.update(auth0=v.auth0, access=v.access, auth_limit=v.auth_limit,
                          read_protected=bool(v.read_protected), config_locked=bool(v.config_locked),
                          locked_pages=[p for p in range(4, 226) if v.is_locked(p)],
                          cc_locked=v.is_locked(3), static_lock=bytes(v.static_lock).hex(),
                          dynamic_lock=bytes(v.dynamic_lock).hex(),
                          counter_enabled=bool(v.counter_enabled), counter_protected=bool(v.counter_protected))
            if v.counter_enabled and not v.counter_protected:
                report["counter"] = r.type2_counter(2)
            require(initial == profile(r), "Device profile changed")
            report.update(passed=True, profile_unchanged=True)
    except Exception as error:
        report["error"] = str(error)
        raise
    finally:
        json.dump(report, file, indent=2)
print(report)
