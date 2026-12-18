import ctypes as c
import sys
from dataclasses import dataclass


class _NdefRecord(c.Structure):
    _fields_ = [(name, c.c_uint16) for name in
                ("count", "type_offset", "type_len", "id_offset", "id_len",
                 "payload_offset", "payload_len", "text_len")] + [
        ("tnf", c.c_uint8), ("kind", c.c_uint8),
        ("language", c.c_char * 64), ("text", c.c_uint8 * 1332)]


@dataclass(frozen=True)
class NdefRecord:
    tnf: int
    kind: str
    type: bytes
    id: bytes
    payload: bytes
    language: str
    text: str


@dataclass(frozen=True)
class NdefMessage:
    raw: bytes
    records: tuple



class Card(c.Structure):
    _fields_ = [("atqa", c.c_uint8 * 2), ("sak", c.c_uint8),
                ("length", c.c_uint8), ("_uid", c.c_uint8 * 10)]

    @property
    def uid(self):
        return bytes(self._uid[:self.length])


class ClassicDump(c.Structure):
    _fields_ = [("card", Card), ("count", c.c_uint16),
                ("status", c.c_uint16 * 256), ("data", (c.c_uint8 * 16) * 256)]

    def to_bytes(self):
        if not self.count or any(self.status[:self.count]):
            raise ValueError("Incomplete Classic dump")
        return bytes(self.data)[:16*self.count]


def key_bytes(key):
    if len(key) != 6:
        raise ValueError("Expected six key bytes")
    return (c.c_uint8 * 6).from_buffer_copy(key)


class Type2Info(c.Structure):
    _fields_ = [("version", c.c_uint8 * 8), ("last_page", c.c_uint8)]

    @property
    def user_bytes(self):
        return (self.last_page - 3) * 4


class Config(c.Structure):
    _fields_ = [("name", c.c_char * 16)] + [(n, c.c_uint8) for n in
        "gain timeout_ms spi_mhz cpu_mhz cs reset irq".split()]


class Identity(c.Structure):
    _fields_ = [("serial", c.c_char * 20), ("model", c.c_char * 16),
                ("revision", c.c_char * 8), ("batch", c.c_char * 12), ("date", c.c_char * 11)]


class Factory(c.Structure):
    _fields_ = [("identity", Identity), ("profile", c.c_char * 16),
                ("board_lo", c.c_uint8), ("board_hi", c.c_uint8), ("defaults", Config)]


class NpartStatus(c.Structure):
    _fields_ = [("generation", c.c_uint32)] + [(n, c.c_uint8) for n in
        "schema slot valid_mask flags".split()]


class Info(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in
                ("protocol", "simulated", "major", "minor", "patch")]


class BoardInfo(c.Structure):
    _fields_ = [("id", c.c_uint16), ("name", c.c_char * 16)]

class HardwareInfo(c.Structure):
    _fields_ = [(n, c.c_uint8) for n in "cs reset irq sck miso mosi led buzzer button".split()]

class ChipInfo(c.Structure):
    _fields_ = [("id", c.c_uint32)]

class FlashInfo(c.Structure):
    _fields_ = [("id", c.c_uint32), ("megabytes", c.c_uint8), ("map", c.c_uint8)]

def check(code):
    if code:
        raise OSError(code, "RFID request failed")


class Reader:
    def __init__(self, port, library):
        self.lib = lib = c.CDLL(library)
        handle = c.c_void_p
        lib.rfid_open.argtypes = [c.c_char_p, c.POINTER(handle)]
        lib.rfid_close.argtypes = [handle]
        lib.rfid_close.restype = None
        lib.rfid_reset.argtypes = [handle, c.POINTER(c.c_uint8)]
        lib.rfid_scan_v1.argtypes = [handle, c.POINTER(Card)]
        ptr = c.POINTER(c.c_uint8)
        lib.rfid_ndef_format_v1.argtypes = [handle, c.c_uint8]
        lib.rfid_ndef_write_v1.argtypes = [handle, ptr, c.c_uint32]
        lib.rfid_ndef_write_text_v1.argtypes = [handle, c.c_char_p, ptr, c.c_uint32]
        lib.rfid_ndef_write_uri_v1.argtypes = [handle, c.c_char_p]
        lib.rfid_ndef_read_v1.argtypes = [handle, ptr, c.c_uint32, c.POINTER(c.c_uint16)]
        lib.rfid_ndef_decode_v1.argtypes = [ptr, c.c_uint32, c.c_uint16, c.POINTER(_NdefRecord)]
        lib.rfid_type2_info.argtypes = [handle, c.c_uint8, c.POINTER(Type2Info)]
        lib.rfid_type2_read.argtypes = [handle, c.c_uint8, c.c_uint8, c.c_uint8, ptr, c.c_uint32]
        lib.rfid_type2_write.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_type2_auth.argtypes = [handle, ptr, ptr]
        lib.rfid_type2_counter.argtypes = [handle, c.c_uint8, c.POINTER(c.c_uint32)]
        lib.rfid_type2_signature.argtypes = [handle, ptr]
        lib.rfid_classic_auth.argtypes = [handle, c.c_uint8, c.c_uint8, ptr]
        lib.rfid_classic_increment.argtypes = [handle, c.c_uint8, c.c_int32]
        lib.rfid_classic_decrement.argtypes = [handle, c.c_uint8, c.c_int32]
        lib.rfid_classic_restore.argtypes = [handle, c.c_uint8]
        lib.rfid_classic_transfer.argtypes = [handle, c.c_uint8]
        lib.rfid_classic_write.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_classic_read.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_classic_dump_v1.argtypes = [handle, c.c_uint8, ptr, c.POINTER(ClassicDump)]
        lib.rfid_ping.argtypes = [handle]
        lib.rfid_get_info_v1.argtypes = [handle, c.POINTER(Info)]
        lib.rfid_get_board_v1.argtypes = [handle, c.POINTER(BoardInfo)]
        lib.rfid_get_hardware_v1.argtypes = [handle, c.POINTER(HardwareInfo)]
        lib.rfid_get_chip_v1.argtypes = [handle, c.POINTER(ChipInfo)]
        lib.rfid_get_flash_v1.argtypes = [handle, c.POINTER(FlashInfo)]
        lib.rfid_factory_provision_v1.argtypes = [handle, c.c_uint32, c.POINTER(Identity)]
        lib.rfid_config_get_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_config_validate_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_config_apply_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_factory_get_v1.argtypes = [handle, c.POINTER(Factory)]
        lib.rfid_config_status_v1.argtypes = [handle, c.POINTER(NpartStatus)]
        lib.rfid_config_save.argtypes = [handle]
        lib.rfid_config_reload.argtypes = [handle]
        lib.rfid_config_reset.argtypes = [handle]
        lib.rfid_reboot.argtypes = [handle]
        self.handle = handle()
        check(lib.rfid_open(port.encode(), c.byref(self.handle)))

    def provision(self, chip, identity):
        check(self.lib.rfid_factory_provision_v1(self.handle, chip, c.byref(identity)))

    def config_get(self):
        value = Config()
        check(self.lib.rfid_config_get_v1(self.handle, c.byref(value)))
        return value

    def config_validate(self, value):
        check(self.lib.rfid_config_validate_v1(self.handle, c.byref(value)))

    def config_apply(self, value):
        check(self.lib.rfid_config_apply_v1(self.handle, c.byref(value)))

    def factory_get(self):
        value = Factory()
        check(self.lib.rfid_factory_get_v1(self.handle, c.byref(value)))
        return value

    def config_status(self):
        value = NpartStatus()
        check(self.lib.rfid_config_status_v1(self.handle, c.byref(value)))
        return value

    def config_save(self):
        check(self.lib.rfid_config_save(self.handle))

    def config_reload(self):
        check(self.lib.rfid_config_reload(self.handle))

    def config_reset(self):
        check(self.lib.rfid_config_reset(self.handle))

    def reboot(self):
        check(self.lib.rfid_reboot(self.handle))

    def format_ndef(self, *, allow_init_cc=False):
        if not isinstance(allow_init_cc, bool):
            raise TypeError("Expected bool")
        check(self.lib.rfid_ndef_format_v1(self.handle, allow_init_cc))

    def write_ndef(self, raw):
        raw = memoryview(raw).tobytes()
        if not 0 < len(raw) <= 888:
            raise ValueError("Invalid NDEF size")
        buf = (c.c_uint8 * len(raw)).from_buffer_copy(raw)
        check(self.lib.rfid_ndef_write_v1(self.handle, buf, len(raw)))

    def write_ndef_text(self, text, language="en"):
        data = text.encode("utf-8")
        if len(data) > 888 or "\0" in language:
            raise ValueError("Invalid NDEF arguments")
        buf = (c.c_uint8 * (len(data) + 1)).from_buffer_copy(data + b"\0")
        check(self.lib.rfid_ndef_write_text_v1(self.handle, language.encode("ascii"), buf, len(data)))

    def write_ndef_uri(self, uri):
        if "\0" in uri:
            raise ValueError("Embedded NUL")
        check(self.lib.rfid_ndef_write_uri_v1(self.handle, uri.encode("utf-8")))

    def read_ndef(self):
        buf = (c.c_uint8 * 888)()
        size = c.c_uint16()
        check(self.lib.rfid_ndef_read_v1(self.handle, buf, len(buf), c.byref(size)))
        raw = bytes(buf[:size.value])
        records = []
        rec = _NdefRecord()
        while not records or len(records) < rec.count:
            check(self.lib.rfid_ndef_decode_v1(buf, len(raw), len(records), c.byref(rec)))
            records.append(NdefRecord(
                rec.tnf, ("raw", "text", "uri")[rec.kind],
                raw[rec.type_offset:rec.type_offset + rec.type_len],
                raw[rec.id_offset:rec.id_offset + rec.id_len],
                raw[rec.payload_offset:rec.payload_offset + rec.payload_len],
                rec.language.decode("ascii"), bytes(rec.text[:rec.text_len]).decode("utf-8")))
        return NdefMessage(raw, tuple(records))

    def type2_info(self, legacy=False):
        info = Type2Info()
        check(self.lib.rfid_type2_info(self.handle, int(bool(legacy)), c.byref(info)))
        return info

    def type2_read(self, first, count=1, fast=False):
        if not 0 <= first <= 225 or not 1 <= count <= 226 - first:
            raise ValueError("Invalid page range")
        data = (c.c_uint8 * (count * 4))()
        check(self.lib.rfid_type2_read(self.handle, first, count, int(bool(fast)), data, len(data)))
        return bytes(data)

    def type2_write(self, page, data):
        if not 4 <= page <= 225 or memoryview(data).nbytes != 4:
            raise ValueError("Expected user page and four bytes")
        check(self.lib.rfid_type2_write(self.handle, page, (c.c_uint8 * 4).from_buffer_copy(data)))

    def type2_auth(self, password):
        if memoryview(password).nbytes != 4:
            raise ValueError("Expected four password bytes")
        pack = (c.c_uint8 * 2)()
        check(self.lib.rfid_type2_auth(self.handle, (c.c_uint8 * 4).from_buffer_copy(password), pack))
        return bytes(pack)

    def type2_counter(self, index=2):
        if index not in (0, 1, 2):
            raise ValueError("Invalid counter index")
        value = c.c_uint32()
        check(self.lib.rfid_type2_counter(self.handle, index, c.byref(value)))
        return value.value

    def type2_signature(self):
        data = (c.c_uint8 * 32)()
        check(self.lib.rfid_type2_signature(self.handle, data))
        return bytes(data)

    def classic_auth(self, block, key, key_type=0x60):
        if not 0 <= block <= 255 or key_type not in (0x60, 0x61):
            raise ValueError("Invalid block or key type")
        check(self.lib.rfid_classic_auth(self.handle, block, key_type, key_bytes(key)))

    def classic_increment(self, block, amount):
        if not 0 <= block <= 255 or not -(1 << 31) <= amount < (1 << 31):
            raise ValueError("Invalid Classic argument")
        check(self.lib.rfid_classic_increment(self.handle, block, amount))

    def classic_decrement(self, block, amount):
        if not 0 <= block <= 255 or not -(1 << 31) <= amount < (1 << 31):
            raise ValueError("Invalid Classic argument")
        check(self.lib.rfid_classic_decrement(self.handle, block, amount))

    def classic_restore(self, block):
        if not 0 <= block <= 255:
            raise ValueError("Invalid Classic argument")
        check(self.lib.rfid_classic_restore(self.handle, block))

    def classic_transfer(self, block):
        if not 0 <= block <= 255:
            raise ValueError("Invalid Classic argument")
        check(self.lib.rfid_classic_transfer(self.handle, block))

    def classic_write(self, block, data):
        if not 0 <= block <= 255 or memoryview(data).nbytes != 16:
            raise ValueError("Expected a valid block and exactly 16 bytes")
        buf = (c.c_uint8 * 16).from_buffer_copy(data)
        check(self.lib.rfid_classic_write(self.handle, block, buf))

    def classic_read(self, block):
        if not 0 <= block <= 255:
            raise ValueError("Invalid block")
        data = (c.c_uint8 * 16)()
        check(self.lib.rfid_classic_read(self.handle, block, data))
        return bytes(data)

    def classic_dump(self, key, key_type=0x60):
        if key_type not in (0x60, 0x61):
            raise ValueError("Invalid key type")
        dump = ClassicDump()
        status = self.lib.rfid_classic_dump_v1(self.handle, key_type, key_bytes(key), c.byref(dump))
        if status != 0x306:
            check(status)
        return dump

    def reset(self):
        version = c.c_uint8()
        check(self.lib.rfid_reset(self.handle, c.byref(version)))
        return version.value

    def scan(self):
        card = Card()
        check(self.lib.rfid_scan_v1(self.handle, c.byref(card)))
        return card

    def ping(self):
        check(self.lib.rfid_ping(self.handle))

    def info(self):
        value = Info()
        check(self.lib.rfid_get_info_v1(self.handle, c.byref(value)))
        return value

    def board(self):
        value = BoardInfo()
        check(self.lib.rfid_get_board_v1(self.handle, c.byref(value)))
        return value

    def hardware(self):
        value = HardwareInfo()
        check(self.lib.rfid_get_hardware_v1(self.handle, c.byref(value)))
        return value

    def chip(self):
        value = ChipInfo()
        check(self.lib.rfid_get_chip_v1(self.handle, c.byref(value)))
        return value

    def flash(self):
        value = FlashInfo()
        check(self.lib.rfid_get_flash_v1(self.handle, c.byref(value)))
        return value

    def close(self):
        if self.handle:
            self.lib.rfid_close(self.handle)
            self.handle = None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


if __name__ == "__main__":
    with Reader("sim://", sys.argv[1]) as reader:
        reader.ping()
        reader.provision(0, Identity(b"SIM", b"Model", b"A", b"LAB", b"2026-12-18"))
        assert reader.factory_get().identity.serial == b"SIM"
        cfg = reader.config_get()
        cfg.name = b"Temporary"
        reader.config_validate(cfg)
        reader.config_apply(cfg)
        reader.config_save()
        reader.reboot()
        assert reader.config_status().generation == 1 and reader.config_get().name == cfg.name
        assert len(reader.classic_dump(bytes([255])*6).to_bytes()) == 1024
        assert reader.reset() == 0x92
        assert reader.scan().uid == bytes(range(1, 5))
        reader.classic_auth(4, bytes([255])*6)
        reader.classic_write(4, bytes(range(16)))
        assert reader.classic_read(4) == bytes(range(16))
        reader.classic_write(4, bytes.fromhex("01000000 feffffff 01000000 04fb04fb"))
        reader.classic_increment(4, 3)
        reader.classic_transfer(4)
        reader.classic_decrement(4, 2)
        reader.classic_transfer(4)
        reader.classic_restore(4)
        reader.classic_transfer(4)
        assert reader.classic_read(4) == bytes.fromhex("02000000 fdffffff 02000000 04fb04fb")
        assert reader.board().name and reader.hardware().sck == 14
        assert reader.flash().map == 4 and reader.chip().id == 0
        info = reader.info()
        assert info.protocol == 1 and info.simulated == 1

    with Reader("sim://ntag213-protected", sys.argv[1]) as tag:
        tag.scan()
        assert tag.type2_info().user_bytes == 144
        assert tag.type2_auth(bytes([1, 2, 3, 4])) == bytes.fromhex("abcd")
        assert tag.read_ndef().records[0].text == "Hello"
        original = tag.read_ndef().raw
        tag.write_ndef_text("Привет", "ru")
        assert tag.read_ndef().records[0].text == "Привет"
        tag.write_ndef_uri("https://example.org")
        assert tag.read_ndef().records[0].text == "https://example.org"
        tag.write_ndef(original)
        assert tag.read_ndef().raw == original
        tag.type2_write(39, b"test")
        assert tag.type2_read(4, 36, fast=True)[-4:] == b"test"
        assert tag.type2_counter() == 0x123456
        assert tag.type2_signature() == bytes(range(32))

    with Reader("sim://blank-ntag216", sys.argv[1]) as blank:
        blank.scan()
        blank.type2_info()
        blank.format_ndef(allow_init_cc=True)
        blank.write_ndef_text("OK")
        assert blank.read_ndef().records[0].text == "OK"
