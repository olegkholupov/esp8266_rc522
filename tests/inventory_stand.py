"""Read-only, repeatable ISO-A inventory test through the Python SDK."""
import argparse
import json
import statistics
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/python"))
from reader import Reader


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def profile(reader):
    return (bytes(reader.config_get()), bytes(reader.config_status()),
            bytes(reader.factory_get()), bytes(reader.polling()), reader.led()[0])


def traced(reader, report, fn, *args):
    try:
        return fn(*args)
    finally:
        trace = reader.inventory_trace()
        report["last_trace"] = dict(operation=fn.__name__, flags=trace.flags, dropped=trace.dropped,
                                    phases=[bytes(p).hex() for p in trace.phases[:trace.count]])
        report["gain_retries"] += trace.flags & 1
        report["skipped"] += trace.skipped


def exercise(reader, args, report):
    info = reader.info()
    require((info.major, info.minor, info.patch) == (0, 16, 0), "Expected firmware 0.16.0")
    require(bool(info.simulated) == args.port.startswith("sim://"), "Unexpected transport")
    report.update(simulated=bool(info.simulated), chip=f"{reader.chip().id:06X}")
    if args.chip:
        require(report["chip"] == args.chip.upper(), "Unexpected reader")
    baseline = profile(reader)
    expected = {bytes.fromhex(v) for v in args.uid}
    require(len(expected) == len(args.uid) and all(len(v) in (4, 7, 10) for v in expected),
            "Invalid reference UIDs")
    if args.check_pair:
        require(sorted(map(len, expected)) == [4, 7], "Specify both registered UIDs")
    durations = []
    initial = None
    for i in range(args.rounds):
        start = time.monotonic()
        result = traced(reader, report, reader.inventory)
        durations.append(round(1000 * (time.monotonic() - start), 2))
        require(not result.truncated, "Too many cards")
        cards = {c.uid: c.sak for c in result.cards}
        require(len(cards) == result.count, "Duplicate UID")
        if initial is None:
            initial = cards
            report["uids"] = [uid.hex().upper() for uid in cards]
            print("Field", report["uids"], flush=True)
        if expected:
            require(set(cards) == expected, "Reference set mismatch")
        require(cards == initial, "Field changed")
        for uid, sak in cards.items():
            selected = traced(reader, report, reader.select_uid, uid)
            require(selected.uid == uid and selected.sak == sak, "Selection mismatch")
        report["collision_rounds"] += int(result.collisions > 0)
        report["uid_collisions"] += result.collisions
        report["atqa_collisions"] += result.atqa_collisions
        report["selections"] += len(cards)
        report["completed"] = i + 1
        if not (i+1) % 250:
            print("Completed", i+1, flush=True)
    report.update(median_ms=statistics.median(durations), max_ms=max(durations))
    if args.check_pair:
        # Only for the registered Classic 1K (transport key) and NTAG216 fixture.
        report["collision_verified"] = report["collision_rounds"] == args.rounds
        if not args.allow_fallback:
            require(report["collision_verified"], "UID collision not confirmed in every round")
        for uid in sorted(expected, key=len):
            card = traced(reader, report, reader.select_uid, uid)
            if len(uid) == 4:
                require(card.sak == 8, "Unexpected Classic SAK")
                reader.classic_auth(4, bytes([255]) * 6)
                require(len(reader.classic_read(4)) == 16, "Classic read failed")
                report["classic_read"] = True
            else:
                require(card.sak == 0 and reader.type2_info().last_page == 225, "Expected NTAG216")
                page = reader.type2_read(0, 4)
                require(page[:3] + page[4:8] == uid, "NTAG UID differs from the selected card")
                report["ntag_read"] = True
    reader.watch_multi()
    try:
        require(reader.wait_event().kind == 4, "Missing connection event")
        seen = set()
        for _ in initial:
            e = reader.wait_event(30000)
            require(e.kind == 1 and not e.overflow and e.current_uid not in seen,
                    f"Unexpected event {e.kind} / {e.error}")
            seen.add(e.current_uid)
        require(seen == set(initial), "Subscription set mismatch")
        require(reader.wait_event(1500).kind == 0, "Unstable field")
    finally:
        reader.watch_end()
    reader.ping()
    require(profile(reader) == baseline, "Device profile changed")
    report["profile_unchanged"] = True
    report["coverage"] = "multi" if len(initial) > 1 else "single" if initial else "empty"
    report["passed"] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--library", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--chip")
    parser.add_argument("--uid", action="append", default=[])
    parser.add_argument("--check-pair", action="store_true",
                        help="Check addressed reads on registered factory-key Classic 1K and NTAG216")
    parser.add_argument("--allow-fallback", action="store_true",
                        help="Accept sequential enumeration for addressed reads without proving collision")
    parser.add_argument("--rounds", type=int, default=20)
    args = parser.parse_args()
    require(1 <= args.rounds <= 50000, "Invalid number of rounds")
    report = dict(passed=False, port=args.port, requested=args.rounds, completed=0,
                  gain_retries=0, skipped=0, collision_rounds=0, uid_collisions=0, atqa_collisions=0, selections=0)
    with args.output.open("x", encoding="utf-8") as file:
        try:
            with Reader(args.port, str(args.library.resolve())) as reader:
                exercise(reader, args, report)
        except Exception as error:
            report["error"] = str(error)
            raise
        finally:
            json.dump(report, file, indent=2)
    print(report)


if __name__ == "__main__":
    main()
