import ctypes as c
import sys
from dataclasses import dataclass


_KINDS = ("raw", "text", "uri", "mime", "vcard", "wifi", "bluetooth", "poster")


class _NdefInput(c.Structure):
    _fields_ = [("size", c.c_uint16), ("extra_size", c.c_uint16), ("id_size", c.c_uint16),
                ("kind", c.c_uint8), ("data", c.c_uint8 * 888),
                ("extra", c.c_uint8 * 255), ("id", c.c_uint8 * 255)]


@dataclass(frozen=True, repr=False)
class NdefInput:
    kind: str
    data: bytes
    extra: bytes = b""
    id: bytes = b""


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



class Polling(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in ("interval_10ms", "insert_count", "remove_count")]


class ReaderEvent(c.Structure):
    _fields_ = [("kind", c.c_uint8), ("overflow", c.c_uint8), ("sequence", c.c_uint16),
                ("uptime_ms", c.c_uint32), ("error", c.c_uint16),
                ("previous_length", c.c_uint8), ("previous", c.c_uint8 * 10),
                ("length", c.c_uint8), ("uid", c.c_uint8 * 10)]
    names = ("None", "CardInserted", "CardRemoved", "CardChanged", "ReaderConnected",
             "ReaderDisconnected", "ReaderError")

    @property
    def name(self):
        return self.names[self.kind]

    @property
    def current_uid(self):
        return bytes(self.uid[:self.length])

    @property
    def previous_uid(self):
        return bytes(self.previous[:self.previous_length])


class Picc(c.Structure):
    _fields_ = [("sak", c.c_uint8), ("length", c.c_uint8), ("raw", c.c_uint8 * 10)]

    @property
    def uid(self):
        return bytes(self.raw[:self.length])


class InventoryPhase(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in "phase level nvb irq error coll fifo framing".split()]


class InventoryTrace(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in "count flags skipped dropped".split()] + [
        ("phases", InventoryPhase * 14)]


class Inventory(c.Structure):
    _fields_ = [("count", c.c_uint8), ("truncated", c.c_uint8), ("collisions", c.c_uint8),
                ("atqa_collisions", c.c_uint8), ("items", Picc * 8)]

    @property
    def cards(self):
        return self.items[:self.count]


class IsoPhase(c.Structure):
    _fields_ = [("observed", c.c_uint8), ("ms", c.c_uint8), ("data", c.c_uint8 * 5)]


class IsoSession(c.Structure):
    _fields_ = [("error", c.c_uint16), ("failed", c.c_uint8), ("version", c.c_uint8),
                ("phases", IsoPhase * 16)]


class Card(c.Structure):
    _fields_ = [("atqa", c.c_uint8 * 2), ("sak", c.c_uint8),
                ("length", c.c_uint8), ("_uid", c.c_uint8 * 10)]

    @property
    def uid(self):
        return bytes(self._uid[:self.length])


class TagIdentity(c.Structure):
    _fields_ = [("card", Card), ("probe", c.c_uint8), ("last_page", c.c_uint8),
                ("version", c.c_uint8 * 8), ("model", c.c_uint8), ("vendor_id", c.c_uint8),
                ("unit_bytes", c.c_uint16), ("units", c.c_uint16),
                ("user_bytes", c.c_uint16), ("capabilities", c.c_uint16)]

    @property
    def model_name(self):
        return ("Unknown", "Classic Mini", "Classic 1K", "Classic 4K", "Type 2 candidate",
                "Ultralight EV1 48", "Ultralight EV1 128", "NTAG213", "NTAG215", "NTAG216")[self.model]

    @property
    def operations(self):
        names = ("READ", "WRITE", "CLASSIC_AUTH", "VALUE", "GET_VERSION", "FAST_READ",
                 "PWD_AUTH", "READ_CNT", "READ_SIG", "NDEF")
        return tuple(name for bit, name in enumerate(names) if self.capabilities & (1 << bit))


class ClassicAccess(c.Structure):
    _fields_ = [("raw", c.c_uint8 * 4), ("codes", c.c_uint8 * 4)] + [
        (name, c.c_uint8) for name in (
            "sector trailer group read write increment decrement write_key_a read_access "
            "write_access read_key_b write_key_b").split()]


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


class Type2Security(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in (
        "last_page legacy auth0 access auth_limit read_protected config_locked "
        "counter_enabled counter_protected").split()] + [
        ("static_lock", c.c_uint8 * 2), ("dynamic_lock", c.c_uint8 * 3), ("locked", c.c_uint8 * 29)]

    def is_locked(self, page):
        if not 3 <= page <= self.last_page:
            raise ValueError("Invalid lock page")
        return bool(self.locked[page // 8] & (1 << (page % 8)))


class Type2Info(c.Structure):
    _fields_ = [("version", c.c_uint8 * 8), ("last_page", c.c_uint8)]

    @property
    def user_bytes(self):
        return (self.last_page - 3) * 4


class SelfTest(c.Structure):
    _fields_ = [("version", c.c_uint8), ("verdict", c.c_uint8), ("signature", c.c_uint8 * 64)]


class SpiStats(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in "samples errors min_us max_us total_us".split()]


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


class Control(c.Structure):
    STATUS, RF, START, REPEAT, STOP, ENABLE, CLEAR = range(7)
    _fields_ = [(name, c.c_uint8) for name in
                "tx mode prescaler reload_h reload_l count_h count_l com_enable div_enable com_irq div_irq status irq_active".split()]


class Access(c.Structure):
    _fields_ = [("us", c.c_uint32), ("address", c.c_uint8), ("value", c.c_uint8), ("reserved", c.c_uint16)]


class Trace(c.Structure):
    _fields_ = [("count", c.c_uint32), ("dropped", c.c_uint32), ("entries", Access * 60)]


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
        ptr = c.POINTER(c.c_uint8)
        lib.rfid_inventory_trace_get_v1.argtypes = [handle, c.POINTER(InventoryTrace)]
        lib.rfid_inventory_get_v1.argtypes = [handle, c.POINTER(Inventory)]
        lib.rfid_select_uid_v1.argtypes = [handle, ptr, c.c_uint8, c.POINTER(Picc)]
        lib.rfid_watch_multi.argtypes = [handle]
        lib.rfid_iso_session_v1.argtypes = [handle, c.POINTER(IsoSession)]
        lib.rfid_identify_v1.argtypes = [handle, c.POINTER(TagIdentity)]
        lib.rfid_scan_v1.argtypes = [handle, c.POINTER(Card)]
        lib.rfid_ndef_format_v1.argtypes = [handle, c.c_uint8]
        lib.rfid_ndef_write_v1.argtypes = [handle, ptr, c.c_uint32]
        lib.rfid_ndef_write_text_v1.argtypes = [handle, c.c_char_p, ptr, c.c_uint32]
        lib.rfid_ndef_write_uri_v1.argtypes = [handle, c.c_char_p]
        lib.rfid_ndef_read_v1.argtypes = [handle, ptr, c.c_uint32, c.POINTER(c.c_uint16)]
        lib.rfid_ndef_build_v1.argtypes = [c.POINTER(_NdefInput), c.c_uint16, ptr, c.c_uint32, c.POINTER(c.c_uint16)]
        lib.rfid_ndef_decode_v2.argtypes = [ptr, c.c_uint32, c.c_uint16, c.POINTER(_NdefRecord)]
        lib.rfid_type2_info.argtypes = [handle, c.c_uint8, c.POINTER(Type2Info)]
        lib.rfid_type2_read.argtypes = [handle, c.c_uint8, c.c_uint8, c.c_uint8, ptr, c.c_uint32]
        lib.rfid_type2_write.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_type2_security_get_v1.argtypes = [handle, c.POINTER(Type2Security)]
        lib.rfid_type2_password_v1.argtypes = [handle, ptr]
        lib.rfid_type2_pack_v1.argtypes = [handle, ptr]
        lib.rfid_type2_policy_v1.argtypes = [handle, c.c_uint8, c.c_uint8, c.c_uint8]
        lib.rfid_type2_lock_permanent_v1.argtypes = [handle, c.c_uint8, c.c_uint8]
        lib.rfid_type2_increment_v1.argtypes = [handle, c.c_uint8, c.c_uint32]
        lib.rfid_type2_tearing_v1.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_type2_auth.argtypes = [handle, ptr, ptr]
        lib.rfid_type2_counter.argtypes = [handle, c.c_uint8, c.POINTER(c.c_uint32)]
        lib.rfid_type2_signature.argtypes = [handle, ptr]
        lib.rfid_classic_decode_v1.argtypes = [c.c_uint8, ptr, c.POINTER(ClassicAccess)]
        lib.rfid_classic_access_get_v1.argtypes = [handle, c.c_uint8, c.POINTER(ClassicAccess)]
        lib.rfid_classic_rekey_v1.argtypes = [handle, c.c_uint8, ptr, ptr, ptr]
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
        for op in ("begin", "end", "keep", "flush"):
            getattr(lib, "rfid_diag_" + op).argtypes = [handle]
        lib.rfid_diag_control.argtypes = [handle, c.c_uint8, c.c_uint16, c.c_uint16, c.POINTER(Control)]
        lib.rfid_diag_trace_start.argtypes = [handle]
        lib.rfid_diag_trace_stop.argtypes = [handle, c.POINTER(Trace)]
        lib.rfid_diag_snapshot.argtypes = [handle, ptr]
        lib.rfid_diag_read.argtypes = [handle, c.c_uint8, ptr]
        lib.rfid_diag_modify.argtypes = [handle, c.c_uint8, c.c_uint8, c.c_uint8, ptr]
        lib.rfid_diag_fifo_read.argtypes = [handle, ptr, c.c_uint32]
        lib.rfid_diag_fifo_write.argtypes = [handle, ptr, c.c_uint32]
        lib.rfid_diag_crc.argtypes = [handle, ptr, c.c_uint32, c.POINTER(c.c_uint16)]
        lib.rfid_diag_selftest.argtypes = [handle, c.POINTER(SelfTest)]
        lib.rfid_diag_spi.argtypes = [handle, c.c_uint8, c.c_uint32, c.POINTER(SpiStats)]
        lib.rfid_factory_provision_v1.argtypes = [handle, c.c_uint32, c.POINTER(Identity)]
        lib.rfid_led_get.argtypes = [handle, c.POINTER(c.c_uint8), c.POINTER(c.c_uint8)]
        lib.rfid_config_apply_led_v1.argtypes = [handle, c.POINTER(Config), c.c_uint8]
        lib.rfid_config_get_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_config_validate_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_config_apply_v1.argtypes = [handle, c.POINTER(Config)]
        lib.rfid_factory_get_v1.argtypes = [handle, c.POINTER(Factory)]
        lib.rfid_config_status_v1.argtypes = [handle, c.POINTER(NpartStatus)]
        lib.rfid_poll_get_v1.argtypes = [handle, c.POINTER(Polling)]
        lib.rfid_poll_apply_v1.argtypes = [handle, c.POINTER(Polling)]
        lib.rfid_watch_begin.argtypes = [handle]
        lib.rfid_watch_end.argtypes = [handle]
        lib.rfid_wait_event_v1.argtypes = [handle, c.c_uint32, c.POINTER(ReaderEvent)]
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

    def led(self):
        mask, on = c.c_uint8(), c.c_uint8()
        check(self.lib.rfid_led_get(self.handle, c.byref(mask), c.byref(on)))
        return mask.value, bool(on.value)

    def config_apply(self, value, led_mask=None):
        if led_mask is not None:
            if not isinstance(led_mask, int) or not 0 <= led_mask <= 63:
                raise ValueError("Invalid LED mask")
            check(self.lib.rfid_config_apply_led_v1(self.handle, c.byref(value), led_mask))
            return
        check(self.lib.rfid_config_apply_v1(self.handle, c.byref(value)))

    def factory_get(self):
        value = Factory()
        check(self.lib.rfid_factory_get_v1(self.handle, c.byref(value)))
        return value

    def config_status(self):
        value = NpartStatus()
        check(self.lib.rfid_config_status_v1(self.handle, c.byref(value)))
        return value

    def polling(self):
        result = Polling()
        check(self.lib.rfid_poll_get_v1(self.handle, c.byref(result)))
        return result

    def apply_polling(self, interval_ms, insert_count, remove_count):
        if not (100 <= interval_ms <= 2000 and interval_ms % 10 == 0 and
                1 <= insert_count <= 10 and 1 <= remove_count <= 10):
            raise ValueError("Invalid polling parameters")
        check(self.lib.rfid_poll_apply_v1(self.handle, c.byref(Polling(interval_ms // 10, insert_count, remove_count))))

    def watch_begin(self):
        check(self.lib.rfid_watch_begin(self.handle))

    def watch_end(self):
        check(self.lib.rfid_watch_end(self.handle))

    def wait_event(self, wait_ms=1000):
        if not 0 <= wait_ms <= 0xffffffff:
            raise ValueError("Invalid wait")
        event = ReaderEvent()
        check(self.lib.rfid_wait_event_v1(self.handle, wait_ms, c.byref(event)))
        return event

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

    def build_ndef(self, items):
        if not 1 <= len(items) <= 222:
            raise ValueError("Invalid record count")
        inputs = (_NdefInput * len(items))()
        dst = (c.c_uint8 * 888)()
        length = c.c_uint16()
        try:
            for src, item in zip(items, inputs):
                item.kind = _KINDS.index(src.kind)
                for name, size in (("data", "size"), ("extra", "extra_size"), ("id", "id_size")):
                    value = bytes(getattr(src, name))
                    field = getattr(item, name)
                    if len(value) > len(field):
                        raise ValueError("Oversized NDEF field")
                    field[:len(value)] = value
                    setattr(item, size, len(value))
            check(self.lib.rfid_ndef_build_v1(inputs, len(items), dst, len(dst), c.byref(length)))
            return bytes(dst[:length.value])
        finally:
            c.memset(inputs, 0, c.sizeof(inputs))
            c.memset(dst, 0, c.sizeof(dst))

    def read_ndef(self):
        buf = (c.c_uint8 * 888)()
        size = c.c_uint16()
        check(self.lib.rfid_ndef_read_v1(self.handle, buf, len(buf), c.byref(size)))
        return self.decode_ndef(bytes(buf[:size.value]))

    def decode_ndef(self, raw):
        raw = bytes(raw)
        if not 1 <= len(raw) <= 888:
            raise ValueError("Invalid NDEF size")
        buf = (c.c_uint8 * len(raw)).from_buffer_copy(raw)
        records = []
        rec = _NdefRecord()
        while not records or len(records) < rec.count:
            check(self.lib.rfid_ndef_decode_v2(buf, len(raw), len(records), c.byref(rec)))
            records.append(NdefRecord(
                rec.tnf, _KINDS[rec.kind],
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
        self._type2_secret(self.lib.rfid_type2_auth, password, 4, pack)
        return bytes(pack)

    def _type2_secret(self, func, data, size, *args):
        if memoryview(data).nbytes != size:
            raise ValueError("Invalid credential length")
        buf = (c.c_uint8 * size).from_buffer_copy(data)
        try:
            check(func(self.handle, buf, *args))
        finally:
            c.memset(buf, 0, size)

    def type2_security(self):
        v = Type2Security()
        check(self.lib.rfid_type2_security_get_v1(self.handle, c.byref(v)))
        return v

    def type2_password(self, password):
        self._type2_secret(self.lib.rfid_type2_password_v1, password, 4)

    def type2_pack(self, pack):
        self._type2_secret(self.lib.rfid_type2_pack_v1, pack, 2)

    def type2_policy(self, field, expected, value):
        if field not in (0, 1) or not 0 <= expected <= 255 or not 0 <= value <= 255:
            raise ValueError("Invalid policy")
        check(self.lib.rfid_type2_policy_v1(self.handle, field, expected, value))

    def type2_lock_permanent(self, first, last):
        if not 4 <= first <= last <= 225:
            raise ValueError("Invalid page range")
        check(self.lib.rfid_type2_lock_permanent_v1(self.handle, first, last))

    def type2_increment(self, index, amount):
        if index not in (0, 1, 2) or not 1 <= amount <= 0xffffff:
            raise ValueError("Invalid counter or amount")
        check(self.lib.rfid_type2_increment_v1(self.handle, index, amount))

    def type2_tearing(self, index):
        if index not in (0, 1, 2):
            raise ValueError("Invalid counter")
        status = c.c_uint8()
        check(self.lib.rfid_type2_tearing_v1(self.handle, index, c.byref(status)))
        return status.value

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

    def classic_decode(self, block, raw):
        if not 0 <= block <= 255 or len(raw) != 4:
            raise ValueError("Invalid Classic access bytes or block")
        v = ClassicAccess()
        check(self.lib.rfid_classic_decode_v1(block, (c.c_uint8 * 4).from_buffer_copy(raw), c.byref(v)))
        return v

    def classic_access(self, block):
        if not 0 <= block <= 255:
            raise ValueError("Invalid block")
        v = ClassicAccess()
        check(self.lib.rfid_classic_access_get_v1(self.handle, block, c.byref(v)))
        return v

    def classic_rekey(self, block, expected, key_a, key_b):
        if not 0 <= block <= 255 or len(expected) != 4 or len(key_a) != 6 or len(key_b) != 6:
            raise ValueError("Invalid Classic arguments")
        raw = (c.c_uint8 * 4).from_buffer_copy(expected)
        a, b = key_bytes(key_a), key_bytes(key_b)
        try:
            check(self.lib.rfid_classic_rekey_v1(self.handle, block, raw, a, b))
        finally:
            c.memset(a, 0, 6)
            c.memset(b, 0, 6)

    def classic_auth(self, block, key, key_type=0x60):
        if not 0 <= block <= 255 or key_type not in (0x60, 0x61):
            raise ValueError("Invalid block or key type")
        buf = key_bytes(key)
        try:
            check(self.lib.rfid_classic_auth(self.handle, block, key_type, buf))
        finally:
            c.memset(buf, 0, 6)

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

    def inventory_trace(self):
        result = InventoryTrace()
        check(self.lib.rfid_inventory_trace_get_v1(self.handle, c.byref(result)))
        return result

    def inventory(self):
        result = Inventory()
        check(self.lib.rfid_inventory_get_v1(self.handle, c.byref(result)))
        return result

    def select_uid(self, uid):
        if len(uid) not in (4, 7, 10):
            raise ValueError("Invalid UID length")
        raw = (c.c_uint8 * len(uid))(*uid)
        card = Picc()
        check(self.lib.rfid_select_uid_v1(self.handle, raw, len(uid), c.byref(card)))
        return card

    def watch_multi(self):
        check(self.lib.rfid_watch_multi(self.handle))

    def iso_session(self):
        session = IsoSession()
        check(self.lib.rfid_iso_session_v1(self.handle, c.byref(session)))
        return session

    def identify(self):
        tag = TagIdentity()
        check(self.lib.rfid_identify_v1(self.handle, c.byref(tag)))
        return tag

    def scan(self):
        card = Card()
        check(self.lib.rfid_scan_v1(self.handle, c.byref(card)))
        return card

    def lab_begin(self):
        check(self.lib.rfid_diag_begin(self.handle))

    def lab_end(self):
        check(self.lib.rfid_diag_end(self.handle))

    def control(self, op=Control.STATUS, a=0, b=0):
        if not (0 <= op <= 6 and 0 <= a <= 65535 and 0 <= b <= 65535):
            raise ValueError("Invalid Lab arguments")
        result = Control()
        check(self.lib.rfid_diag_control(self.handle, op, a, b, c.byref(result)))
        return result

    def trace_start(self):
        check(self.lib.rfid_diag_trace_start(self.handle))

    def trace_stop(self):
        result = Trace()
        check(self.lib.rfid_diag_trace_stop(self.handle, c.byref(result)))
        return result

    def lab_keep(self):
        check(self.lib.rfid_diag_keep(self.handle))

    def registers(self):
        data = (c.c_uint8 * 64)()
        check(self.lib.rfid_diag_snapshot(self.handle, data))
        return bytes(data)

    def reg(self, addr):
        if not 0 <= addr < 64:
            raise ValueError("Invalid address")
        value = c.c_uint8()
        check(self.lib.rfid_diag_read(self.handle, addr, c.byref(value)))
        return value.value

    def modify(self, addr, mask, bits):
        if not all(0 <= n < 256 for n in (addr, mask, bits)):
            raise ValueError("Expected bytes")
        value = c.c_uint8()
        check(self.lib.rfid_diag_modify(self.handle, addr, mask, bits, c.byref(value)))
        return value.value

    def fifo_flush(self):
        check(self.lib.rfid_diag_flush(self.handle))

    def fifo_read(self, count):
        if not 1 <= count <= 64:
            raise ValueError("Invalid FIFO size")
        buf = (c.c_uint8 * count)()
        check(self.lib.rfid_diag_fifo_read(self.handle, buf, count))
        return bytes(buf)

    @staticmethod
    def _lab_bytes(data):
        raw = memoryview(data).tobytes()
        if not 1 <= len(raw) <= 64:
            raise ValueError("Expected 1..64 bytes")
        return (c.c_uint8 * len(raw)).from_buffer_copy(raw)

    def fifo_write(self, data):
        buf = self._lab_bytes(data)
        check(self.lib.rfid_diag_fifo_write(self.handle, buf, len(buf)))

    def crc_a(self, data):
        buf = self._lab_bytes(data)
        result = c.c_uint16()
        check(self.lib.rfid_diag_crc(self.handle, buf, len(buf), c.byref(result)))
        return result.value

    def self_test(self):
        result = SelfTest()
        check(self.lib.rfid_diag_selftest(self.handle, c.byref(result)))
        return result

    def spi_test(self, mhz=0, samples=1024):
        if mhz not in (0, 1, 2, 4, 8) or not 1 <= samples <= 10000:
            raise ValueError("Invalid SPI parameters")
        result = SpiStats()
        check(self.lib.rfid_diag_spi(self.handle, mhz, samples, c.byref(result)))
        return result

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
        reader.lab_begin()
        reader.trace_start()
        assert reader.control(Control.RF, 0).tx & 3 == 0
        assert reader.control(Control.RF, 1).tx & 3 == 3
        assert reader.trace_stop().count == 28
        assert reader.registers()[0x37] == reader.reg(0x37) == 0x92
        reader.fifo_write(b"abc")
        assert reader.fifo_read(3) == b"abc"
        assert reader.crc_a(b"0\x04") == 0xee26
        assert reader.self_test().verdict == 1 and reader.spi_test().errors == 0
        reader.lab_end()
        reader.apply_polling(150, 2, 3)
        assert reader.polling().interval_10ms == 15
        reader.watch_begin()
        assert reader.wait_event().name == "ReaderConnected"
        assert reader.wait_event().current_uid == bytes(range(1, 5))
        reader.watch_end()
        reader.provision(0, Identity(b"SIM", b"Model", b"A", b"LAB", b"2026-12-18"))
        assert reader.factory_get().identity.serial == b"SIM"
        cfg = reader.config_get()
        reader.config_apply(cfg, 21)
        assert reader.led()[0] == 21
        cfg.name = b"Temporary"
        reader.config_validate(cfg)
        reader.config_apply(cfg)
        reader.config_save()
        reader.reboot()
        assert reader.config_status().generation == 1 and reader.config_get().name == cfg.name
        assert len(reader.classic_dump(bytes([255])*6).to_bytes()) == 1024
        assert reader.reset() == 0x92
        cards = reader.inventory().cards
        assert len(cards) == 1 and reader.select_uid(cards[0].uid).uid == cards[0].uid
        session = reader.iso_session()
        assert not session.error and session.phases[9].observed
        assert reader.identify().model_name == "Classic 1K"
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

    with Reader("sim://classic-keys", sys.argv[1]) as tag:
        tag.scan()
        tag.classic_auth(4, bytes([255])*6)
        acl = tag.classic_access(4)
        assert acl.read == 1 and tag.classic_decode(7, acl.raw).group == 3
        tag.classic_rekey(4, acl.raw, bytes(range(6)), bytes([255])*6)
        tag.scan()
        tag.classic_auth(4, bytes(range(6)))
        assert bytes(tag.classic_access(4).raw) == bytes(acl.raw)
    with Reader("sim://ul21", sys.argv[1]) as tag:
        tag.identify()
        tag.type2_auth(bytes([1, 2, 3, 4]))
        tag.type2_policy(0, 255, 8)
        tag.type2_lock_permanent(16, 17)
        assert tag.type2_security().is_locked(17)
        tag.type2_increment(0, 2)
        assert tag.type2_tearing(0) == 0xbd and tag.type2_counter(0) == 0x123458
    with Reader("sim://ntag213-protected", sys.argv[1]) as tag:
        assert tag.identify().user_bytes == 144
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
