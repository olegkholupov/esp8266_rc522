"""Reversible NDEF test on one registered NTAG216, with an exclusive dump file."""
import argparse
import hashlib
import json
import os
from pathlib import Path
from inventory_stand import Reader, profile, require
from reader import NdefInput


def sample(r):
    uri = NdefInput("uri", b"https://example.org/esp-rc")
    text = NdefInput("text", "Проверка".encode(), b"ru")
    nested = r.build_ndef([uri, text])
    raw = r.build_ndef([
        text, uri, NdefInput("mime", bytes(range(32)), b"application/octet-stream", b"sample"),
        NdefInput("vcard", b"BEGIN:VCARD\r\nVERSION:4.0\r\nFN:ESP-RC Lab\r\nEND:VCARD\r\n"),
        NdefInput("wifi", b"ESP-RC-EXAMPLE"),
        NdefInput("bluetooth", bytes.fromhex("020000000001"), b"Test"),
        NdefInput("poster", nested)])
    decoded = r.decode_ndef(raw)
    require([v.kind for v in decoded.records] ==
            ["text", "uri", "mime", "vcard", "wifi", "bluetooth", "poster"], "Wrong record types")
    require(decoded.records[2].id == b"sample" and decoded.records[4].text == "ESP-RC-EXAMPLE",
            "Wrong MIME ID or SSID")
    require(r.decode_ndef(decoded.records[-1].payload).records[1].text == "Проверка", "Bad poster")
    return decoded


def exercise(r, args, report):
    info = r.info()
    require((info.major, info.minor, info.patch) == (0, 16, 0), "Firmware mismatch")
    require(bool(info.simulated) == args.port.startswith("sim://"), "Transport mismatch")
    require(r.chip().id == int(args.chip, 16), "Reader mismatch")
    initial = profile(r)

    def select():
        card = r.identify()
        require(card.model == 9 and card.card.uid == bytes.fromhex(args.uid), "Wrong tag")

    def dump():
        return r.type2_read(0, 226, fast=True)

    select()
    security = r.type2_security()
    require(security.auth0 == 255 and not security.counter_enabled and not any(security.locked),
            "Fixture is protected, locked or counting")
    if args.sim_tail:
        require(info.simulated, "Synthetic tail requires simulator")
        r.write_ndef_text("12345678901")
        r.type2_write(10, bytes([42, 0, 0, 0]))
    before = dump()
    require(len(before) == 904 and before == dump(), "Unstable tag")
    require(before[12:16] == bytes.fromhex("e1106d00") and before[16] == 3, "Unsupported CC/TLV")
    with args.backup.open("xb") as file:
        file.write(before)
        file.flush()
        os.fsync(file.fileno())
    require(args.backup.read_bytes() == before, "Backup verification failed")
    report["before_sha256"] = hashlib.sha256(before).hexdigest()
    if args.short:
        message = r.decode_ndef(r.build_ndef([NdefInput("uri", b"tel:123"), NdefInput("text", b"A", b"en")]))
    else:
        message = sample(r)
    report.update(size=len(message.raw), kinds=[v.kind for v in message.records])
    select()
    require(dump() == before, "Fixture changed before test")
    try:
        if args.sim_tail or args.release_page10:
            require(before[17] == 18 and before[36] == 0xfe and before[40] and
                    not any(before[37:40] + before[41:888]), "Unexpected tail layout")
            if args.sim_tail:
                try:
                    r.write_ndef(message.raw)
                except OSError as exc:
                    require(exc.errno == 0x604 and dump() == before, "Tail guard failed")
                else:
                    raise RuntimeError("Tail guard missing")
            else:
                require(args.release_page10.read_bytes() == before, "Approved snapshot mismatch")
            r.type2_write(10, bytes(4))
            require(r.type2_read(10) == bytes(4), "Tail staging failed")
            report["staged_page"] = 10
        r.write_ndef(message.raw)
        received = r.read_ndef()
        require(received == message, "Readback mismatch")
        if not args.short:
            require(r.decode_ndef(received.records[-1].payload).records[0].text == received.records[1].text,
                    "Poster URL mismatch")
        report["verified"] = True
    finally:
        select()
        actual = dump()
        # Restore only changed user pages. Publish the original TLV header last.
        changed = [p for p in range(4, 222) if actual[4*p:4*p+4] != before[4*p:4*p+4]]
        report["changed_pages"] = len(changed)
        if changed:
            if len(changed) > 1 or changed[0] != 4:
                r.type2_write(4, b"\x03\x00\xfe\x00")
            for p in changed:
                if p != 4:
                    r.type2_write(p, before[4*p:4*p+4])
            r.type2_write(4, before[16:20])
        select()
        final = dump()
        report["after_sha256"] = hashlib.sha256(final).hexdigest()
        require(final == before and final == args.backup.read_bytes(), "RESTORE FAILED")
        report["restored"] = True
    require(initial == profile(r), "Device profile changed")
    report.update(passed=True, profile_unchanged=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("port", "chip", "uid"):
        parser.add_argument("--" + name, required=True)
    for name in ("library", "backup", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--write-and-restore", required=True, action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--sim-tail", action="store_true")
    mode.add_argument("--short", action="store_true")
    mode.add_argument("--release-page10", type=Path, help="Previously approved snapshot for this fixture")
    args = parser.parse_args()
    report = dict(port=args.port, passed=False)
    with args.output.open("x", encoding="utf8") as file:
        try:
            with Reader(args.port, str(args.library.resolve())) as r:
                exercise(r, args, report)
        except Exception as error:
            report["error"] = str(error)
            raise
        finally:
            json.dump(report, file, indent=2)
    print(report)
