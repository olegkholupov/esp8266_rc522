"""Read-only check of all sectors on the registered Classic 1K fixture."""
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
uid = bytes.fromhex(args.uid)
report = dict(port=args.port, passed=False, sectors=[], reads=0, checked=0)
with args.output.open("x", encoding="utf8") as file:
    try:
        with Reader(args.port, str(args.library.resolve())) as r:
            info = r.info()
            require((info.major, info.minor, info.patch) == (0, 16, 0), "Firmware mismatch")
            require(bool(info.simulated) == args.port.startswith("sim://"), "Transport mismatch")
            require(r.chip().id == int(args.chip, 16), "Reader mismatch")
            initial = profile(r)
            for sector in range(16):
                first = 4 * sector
                tag = r.identify()
                require(tag.model == 2 and tag.card.uid == uid, "Wrong fixture")
                r.classic_auth(first, bytes([255]) * 6)
                acl = r.classic_access(first)
                require(acl.sector == sector and acl.trailer == first + 3, "Wrong geometry")
                report["sectors"].append(dict(sector=sector, codes=list(acl.codes)))
                for block in range(first, first + 4):
                    v = r.classic_decode(block, acl.raw)
                    require(v.group == block - first and v.sector == sector, "Wrong group")
                    require(bytes(r.classic_access(block)) == bytes(v), "ACL changed")
                    report["checked"] += 1
                    if v.read & 1:
                        require(len(r.classic_read(block)) == 16, "Read failed")
                        report["reads"] += 1
            require(initial == profile(r), "Device profile changed")
            report.update(passed=True, profile_unchanged=True)
    except Exception as error:
        report["error"] = str(error)
        raise
    finally:
        json.dump(report, file, indent=2)
print("Sectors", len(report["sectors"]), "checked", report["checked"], "read", report["reads"])
