using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace Rfid;

[StructLayout(LayoutKind.Sequential)]
public struct DeviceInfo
{
    public byte Protocol, Simulated, Major, Minor, Patch;
}

[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct BoardInfo { public ushort Id; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 16)] public string Name; }
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct HardwareInfo { public byte Cs, Reset, Irq, Sck, Miso, Mosi, Led, Buzzer, Button; }
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct ChipInfo { public uint Id; }
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct FlashInfo { public uint Id; public byte Megabytes, Map; }
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct DeviceConfig {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 16)] public string Name;
    public byte Gain, TimeoutMs, SpiMHz, CpuMHz, Cs, Reset, Irq;
}
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct FactoryIdentity {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 20)] public string Serial;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 16)] public string Model;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 8)] public string Revision;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 12)] public string Batch;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 11)] public string Date;
}
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
public struct FactoryInfo {
    public FactoryIdentity Identity;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 16)] public string Profile;
    public byte BoardLo, BoardHi;
    public DeviceConfig Defaults;
}
[StructLayout(LayoutKind.Sequential)]
public struct NpartStatus {
    public uint Generation;
    public byte Schema, Slot, ValidMask, Flags;
}
[StructLayout(LayoutKind.Sequential)]
public struct SelfTestResult {
    public byte Version, Verdict;
    [MarshalAs(UnmanagedType.ByValArray, SizeConst=64)] public byte[] Signature;
}
[StructLayout(LayoutKind.Sequential)]
public struct SpiStats {
    public uint Samples, Errors, MinUs, MaxUs, TotalUs;
}
public enum LabOp : byte { Status, RF, Start, Repeat, Stop, Enable, Clear }

[StructLayout(LayoutKind.Sequential)]
public struct LabControl {
    public byte Tx, Mode, Prescaler, ReloadH, ReloadL, CountH, CountL,
        ComEnable, DivEnable, ComIrq, DivIrq, Status, IrqActive;
}

[StructLayout(LayoutKind.Sequential)]
public struct LabAccess {
    public uint Us;
    public byte Address, Value;
    public ushort Reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct LabTrace {
    public uint Count, Dropped;
    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 60)] public LabAccess[] Entries;
}

public sealed class Reader : IDisposable
{
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_factory_provision_v1(Handle handle, uint chip, in FactoryIdentity value);
    private static void CheckField(string value, int width) {
        if (string.IsNullOrEmpty(value) || value.Length >= width || Array.Exists(value.ToCharArray(), ch => ch < 32 || ch > 126))
            throw new ArgumentException("Expected printable ASCII within field width");
    }
    public void Provision(uint chip, FactoryIdentity value) {
        CheckField(value.Serial,20);
        CheckField(value.Model,16);
        CheckField(value.Revision,8);
        CheckField(value.Batch,12);
        CheckField(value.Date,11);
        Check(rfid_factory_provision_v1(handle,chip,in value));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_get_v1(Handle handle, out DeviceConfig value);
    public DeviceConfig GetConfig() {
        Check(rfid_config_get_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_validate_v1(Handle handle, in DeviceConfig value);
    public void ValidateConfig(DeviceConfig value) {
        CheckField(value.Name,16);
        Check(rfid_config_validate_v1(handle, in value));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_apply_v1(Handle handle, in DeviceConfig value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_led_get(Handle handle, out byte mask, out byte on);
    public (byte Mask, bool On) GetLed() {
        Check(rfid_led_get(handle, out var mask, out var on));
        return (mask, on != 0);
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_apply_led_v1(Handle handle, in DeviceConfig value, byte mask);
    public void ApplyConfig(DeviceConfig value, byte ledMask) {
        CheckField(value.Name,16);
        Check(rfid_config_apply_led_v1(handle, in value, ledMask));
    }
    public void ApplyConfig(DeviceConfig value) {
        CheckField(value.Name,16);
        Check(rfid_config_apply_v1(handle, in value));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_factory_get_v1(Handle handle, out FactoryInfo value);
    public FactoryInfo GetFactory() {
        Check(rfid_factory_get_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_status_v1(Handle handle, out NpartStatus value);
    public NpartStatus GetConfigStatus() {
        Check(rfid_config_status_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_save(Handle handle);
    public enum EventKind : byte { None, CardInserted, CardRemoved, CardChanged, ReaderConnected, ReaderDisconnected, ReaderError }
    public record ReaderEvent(EventKind Kind, bool Overflow, ushort Sequence, uint UptimeMs,
                              ushort Error, byte[] PreviousUid, byte[] Uid);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_poll_get_v1(Handle handle, [Out] byte[] poll);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_poll_apply_v1(Handle handle, byte[] poll);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_watch_begin(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_watch_end(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_wait_event_v1(Handle handle, uint timeout, [Out] byte[] data);
    public (int IntervalMs, byte InsertCount, byte RemoveCount) Polling()
    {
        var p = new byte[3];
        Check(rfid_poll_get_v1(handle, p));
        return (10*p[0], p[1], p[2]);
    }
    public void ApplyPolling(int intervalMs, byte insertCount, byte removeCount)
    {
        if (intervalMs < 100 || intervalMs > 2000 || intervalMs % 10 != 0)
            throw new ArgumentOutOfRangeException(nameof(intervalMs));
        Check(rfid_poll_apply_v1(handle, new byte[] { (byte)(intervalMs / 10), insertCount, removeCount }));
    }
    public void WatchBegin() => Check(rfid_watch_begin(handle));
    public void WatchEnd() => Check(rfid_watch_end(handle));
    public ReaderEvent WaitEvent(uint waitMs = 1000)
    {
        var b = new byte[32];
        Check(rfid_wait_event_v1(handle, waitMs, b));
        return new((EventKind)b[0], b[1] != 0, BitConverter.ToUInt16(b,2), BitConverter.ToUInt32(b,4),
                   BitConverter.ToUInt16(b,8), b[11..(11+b[10])], b[22..(22+b[21])]);
    }
    public void SaveConfig() {
        Check(rfid_config_save(handle));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_reload(Handle handle);
    public void ReloadConfig() {
        Check(rfid_config_reload(handle));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_config_reset(Handle handle);
    public void ResetConfig() {
        Check(rfid_config_reset(handle));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_reboot(Handle handle);
    public void Reboot() {
        Check(rfid_reboot(handle));
    }
    private sealed class Handle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public Handle() : base(true) {}
        protected override bool ReleaseHandle()
        {
            rfid_close(handle);
            return true;
        }
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_open([MarshalAs(UnmanagedType.LPUTF8Str)] string port, out Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern void rfid_close(IntPtr handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ping(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_get_info_v1(Handle handle, out DeviceInfo info);

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_get_board_v1(Handle handle, out BoardInfo value);
    public BoardInfo GetBoardInfo()
    {
        Check(rfid_get_board_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_get_hardware_v1(Handle handle, out HardwareInfo value);
    public HardwareInfo GetHardwareInfo()
    {
        Check(rfid_get_hardware_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_get_chip_v1(Handle handle, out ChipInfo value);
    public ChipInfo GetChipInfo()
    {
        Check(rfid_get_chip_v1(handle, out var value));
        return value;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_get_flash_v1(Handle handle, out FlashInfo value);
    public FlashInfo GetFlashInfo()
    {
        Check(rfid_get_flash_v1(handle, out var value));
        return value;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeCard
    {
        public byte Atqa0, Atqa1, Sak, Length;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 10)]
        public byte[] Uid;
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_scan_v1(Handle handle, out NativeCard card);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_reset(Handle handle, out byte version);

    public record Card(byte[] Atqa, byte Sak, byte[] Uid);

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_iso_session_v1(Handle handle, [Out] byte[] result);
    public record IsoPhase(bool Observed, byte Milliseconds, byte[] Data);
    public record IsoResult(ushort Error, byte Failed, byte Version, IsoPhase[] Phases);
    public IsoResult IsoSession()
    {
        var bytes = new byte[116];
        Check(rfid_iso_session_v1(handle, bytes));
        var phases = new IsoPhase[16];
        for (int i = 0; i < phases.Length; i++)
        {
            int p = 4 + 7 * i;
            phases[i] = new(bytes[p] != 0, bytes[p+1], bytes[(p+2)..(p+7)]);
        }
        return new(BitConverter.ToUInt16(bytes, 0), bytes[2], bytes[3], phases);
    }

    public record Picc(byte Sak, byte[] Uid);
    public record Field(Picc[] Cards, bool Truncated, byte Collisions, byte AtqaCollisions);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_inventory_get_v1(Handle handle, [Out] byte[] data);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_select_uid_v1(Handle handle, byte[] uid, byte length, [Out] byte[] data);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_watch_multi(Handle handle);
    public void WatchMulti() => Check(rfid_watch_multi(handle));
    private static Picc DecodePicc(byte[] b, int p) => new(b[p], b[(p+2)..(p+2+b[p+1])]);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_inventory_trace_get_v1(Handle handle, [Out] byte[] data);
    public byte[] InventoryTrace()
    {
        var data = new byte[116];
        Check(rfid_inventory_trace_get_v1(handle, data));
        return data;
    }

    public Field Inventory()
    {
        var b = new byte[100];
        Check(rfid_inventory_get_v1(handle, b));
        var cards = new Picc[b[0]];
        for (int i = 0; i < cards.Length; i++) cards[i] = DecodePicc(b,4+12*i);
        return new(cards, b[1]!=0, b[2], b[3]);
    }
    public Picc SelectUid(byte[] uid)
    {
        if (uid is not {Length: 4 or 7 or 10}) throw new ArgumentException("Invalid UID");
        var b = new byte[12];
        Check(rfid_select_uid_v1(handle,uid,(byte)uid.Length,b));
        return DecodePicc(b,0);
    }

    public enum Model : byte { Unknown, ClassicMini, Classic1K, Classic4K, Type2Candidate,
        Ul11, Ul21, Ntag213, Ntag215, Ntag216 }
    [Flags]
    public enum Capability : ushort { Read=1, Write=2, ClassicAuth=4, Value=8, Version=16,
        FastRead=32, Password=64, Counter=128, Signature=256, Ndef=512 }
    public record Identity(Card Card, byte Probe, byte LastPage, byte[] Version, Model Model,
        byte VendorId, ushort UnitBytes, ushort Units, ushort UserBytes, Capability Capabilities);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_identify_v1(Handle handle, [Out] byte[] data);
    public Identity Identify()
    {
        var b = new byte[34];
        Check(rfid_identify_v1(handle, b));
        return new(new Card(b[..2], b[2], b[4..(4+b[3])]), b[14], b[15], b[16..24],
            (Model)b[24], b[25], BitConverter.ToUInt16(b,26), BitConverter.ToUInt16(b,28),
            BitConverter.ToUInt16(b,30), (Capability)BitConverter.ToUInt16(b,32));
    }

    public Card Scan()
    {
        Check(rfid_scan_v1(handle, out var card));
        return new Card([card.Atqa0, card.Atqa1], card.Sak, card.Uid[..card.Length]);
    }

    public byte Reset()
    {
        Check(rfid_reset(handle, out var version));
        return version;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeDump
    {
        public NativeCard Card;
        public ushort Count;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 256)]
        public ushort[] Status;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4096)]
        public byte[] Data;
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_auth(Handle h, byte block, byte type, byte[] key);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_read(Handle h, byte block, [Out] byte[] data);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_dump_v1(Handle h, byte type, byte[] key, out NativeDump dump);

    public record ClassicImage(Card Card, ushort[] Status, byte[] Data);
    public enum KeyType : byte { A = 0x60, B = 0x61 }

    private static void ValidateKey(byte[] key)
    {
        if (key is not { Length: 6 }) throw new ArgumentException("Expected six bytes", nameof(key));
    }

    [Flags]
    public enum KeyMask : byte { None=0, A=1, B=2, Both=3 }
    [StructLayout(LayoutKind.Sequential)]
    public struct ClassicAccessInfo
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=4)] public byte[] Raw;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=4)] public byte[] Codes;
        public byte Sector, Trailer, Group;
        public KeyMask Read, Write, Increment, Decrement, WriteKeyA, ReadAccess, WriteAccess, ReadKeyB, WriteKeyB;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_decode_v1(byte block, byte[] raw, out ClassicAccessInfo info);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_access_get_v1(Handle h, byte block, out ClassicAccessInfo info);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_rekey_v1(Handle h, byte block, byte[] raw, byte[] a, byte[] b);
    public static ClassicAccessInfo ClassicDecode(byte block, byte[] raw)
    {
        if (raw?.Length != 4) throw new ArgumentException(nameof(raw));
        Check(rfid_classic_decode_v1(block, raw, out var info));
        return info;
    }
    public ClassicAccessInfo ClassicAccess(byte block)
    {
        Check(rfid_classic_access_get_v1(handle, block, out var info));
        return info;
    }
    public void ClassicRekey(byte block, byte[] expected, byte[] keyA, byte[] keyB)
    {
        if (expected?.Length != 4 || keyA?.Length != 6 || keyB?.Length != 6)
            throw new ArgumentException("Invalid Classic arguments");
        Check(rfid_classic_rekey_v1(handle, block, expected, keyA, keyB));
    }

    public void ClassicAuth(byte block, byte[] key, KeyType type = KeyType.A)
    {
        ValidateKey(key);
        Check(rfid_classic_auth(handle, block, (byte)type, key));
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_write(Handle h, byte block, [In] byte[] data);

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_increment(Handle h, byte block, int amount);
    public void ClassicIncrement(byte block, int amount) =>
        Check(rfid_classic_increment(handle, block, amount));

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_decrement(Handle h, byte block, int amount);
    public void ClassicDecrement(byte block, int amount) =>
        Check(rfid_classic_decrement(handle, block, amount));

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_restore(Handle h, byte block);
    public void ClassicRestore(byte block) =>
        Check(rfid_classic_restore(handle, block));

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_classic_transfer(Handle h, byte block);
    public void ClassicTransfer(byte block) =>
        Check(rfid_classic_transfer(handle, block));

    public void ClassicWrite(byte block, byte[] data)
    {
        if (data is not { Length: 16 }) throw new ArgumentException("Expected 16 bytes", nameof(data));
        Check(rfid_classic_write(handle, block, data));
    }

    public byte[] ClassicRead(byte block)
    {
        var data = new byte[16];
        Check(rfid_classic_read(handle, block, data));
        return data;
    }

    public ClassicImage ClassicDump(byte[] key, KeyType type = KeyType.A)
    {
        ValidateKey(key);
        int status = rfid_classic_dump_v1(handle, (byte)type, key, out var dump);
        if (status != 0x306) Check(status);
        var c = dump.Card;
        return new ClassicImage(new Card([c.Atqa0, c.Atqa1], c.Sak, c.Uid[..c.Length]),
                                dump.Status[..dump.Count], dump.Data[..(dump.Count*16)]);
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_info(Handle h, byte legacy, [Out] byte[] info);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_read(Handle h, byte first, byte count, byte fast,
                                              [Out] byte[] data, uint capacity);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_write(Handle h, byte page, byte[] data);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_auth(Handle h, byte[] password, [Out] byte[] pack);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_counter(Handle h, byte index, out uint value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_signature(Handle h, [Out] byte[] signature);

    public record Type2Profile(byte[] Version, byte LastPage)
    {
        public int UserBytes => (LastPage - 3) * 4;
    }

    public Type2Profile Type2Info(bool legacy = false)
    {
        var info = new byte[9];
        Check(rfid_type2_info(handle, (byte)(legacy ? 1 : 0), info));
        return new Type2Profile(info[..8], info[8]);
    }

    public byte[] Type2Read(byte first, byte count = 1, bool fast = false)
    {
        var data = new byte[4 * count];
        Check(rfid_type2_read(handle, first, count, (byte)(fast ? 1 : 0), data, (uint)data.Length));
        return data;
    }

    public void Type2Write(byte page, byte[] data)
    {
        if (data is not { Length: 4 }) throw new ArgumentException("Expected four bytes", nameof(data));
        Check(rfid_type2_write(handle, page, data));
    }

    public byte[] Type2Auth(byte[] password)
    {
        if (password is not { Length: 4 }) throw new ArgumentException("Expected four bytes", nameof(password));
        var pack = new byte[2];
        Check(rfid_type2_auth(handle, password, pack));
        return pack;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Type2SecurityInfo
    {
        public byte LastPage, Legacy, Auth0, Access, AuthLimit, ReadProtected, ConfigLocked;
        public byte CounterEnabled, CounterProtected;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=2)] public byte[] StaticLock;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=3)] public byte[] DynamicLock;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=29)] public byte[] Locked;
        public bool IsLocked(byte page) => page >= 3 && page <= LastPage
            ? (Locked[page / 8] & (1 << (page % 8))) != 0 : throw new ArgumentOutOfRangeException(nameof(page));
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_security_get_v1(Handle h, out Type2SecurityInfo info);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_password_v1(Handle h, byte[] password);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_pack_v1(Handle h, byte[] pack);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_policy_v1(Handle h, byte field, byte expected, byte value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_lock_permanent_v1(Handle h, byte first, byte last);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_increment_v1(Handle h, byte index, uint amount);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_type2_tearing_v1(Handle h, byte index, out byte status);
    public Type2SecurityInfo Type2Security()
    {
        Check(rfid_type2_security_get_v1(handle, out var info));
        return info;
    }
    public void Type2Password(byte[] password)
    {
        if (password?.Length != 4) throw new ArgumentException(nameof(password));
        Check(rfid_type2_password_v1(handle, password));
    }
    public void Type2Pack(byte[] pack)
    {
        if (pack?.Length != 2) throw new ArgumentException(nameof(pack));
        Check(rfid_type2_pack_v1(handle, pack));
    }
    public void Type2Policy(byte field, byte expected, byte value) =>
        Check(rfid_type2_policy_v1(handle, field, expected, value));
    public void Type2LockPermanent(byte first, byte last) =>
        Check(rfid_type2_lock_permanent_v1(handle, first, last));
    public void Type2Increment(byte index, uint amount) =>
        Check(rfid_type2_increment_v1(handle, index, amount));
    public byte Type2Tearing(byte index)
    {
        Check(rfid_type2_tearing_v1(handle, index, out var status));
        return status;
    }

    public uint Type2Counter(byte index = 2)
    {
        Check(rfid_type2_counter(handle, index, out var value));
        return value;
    }

    public byte[] Type2Signature()
    {
        var signature = new byte[32];
        Check(rfid_type2_signature(handle, signature));
        return signature;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeNdef
    {
        public ushort Count, TypeOffset, TypeLength, IdOffset, IdLength;
        public ushort PayloadOffset, PayloadLength, TextLength;
        public byte Tnf, Kind;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 64)]
        public byte[] Language;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 1332)]
        public byte[] Text;
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_read_v1(Handle h, [Out] byte[] data, uint capacity, out ushort length);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_decode_v2(byte[] data, uint size, ushort index, out NativeNdef record);

    public enum NdefKind : byte { Raw, Text, Uri, Mime, VCard, Wifi, Bluetooth, Poster }
    public record NdefInput(NdefKind Kind, byte[] Data, byte[]? Extra = null, byte[]? Id = null);
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeInput
    {
        public ushort Size, ExtraSize, IdSize;
        public byte Kind;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=888)] public byte[] Data;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=255)] public byte[] Extra;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst=255)] public byte[] Id;
    }
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_build_v1([In] NativeInput[] items, ushort count,
        [Out] byte[] dst, uint capacity, out ushort length);
    public static byte[] BuildNdef(params NdefInput[] items)
    {
        if (items.Length is < 1 or > 222) throw new ArgumentException(nameof(items));
        var input = new NativeInput[items.Length];
        var dst = new byte[888];
        try {
            for (int i=0; i<items.Length; i++) {
                var s = items[i];
                if (s.Data.Length>888 || s.Extra?.Length>255 || s.Id?.Length>255)
                    throw new ArgumentException(nameof(items));
                input[i] = new NativeInput { Kind=(byte)s.Kind, Size=(ushort)s.Data.Length,
                    ExtraSize=(ushort)(s.Extra?.Length ?? 0), IdSize=(ushort)(s.Id?.Length ?? 0),
                    Data=new byte[888], Extra=new byte[255], Id=new byte[255] };
                s.Data.CopyTo(input[i].Data,0);
                s.Extra?.CopyTo(input[i].Extra,0);
                s.Id?.CopyTo(input[i].Id,0);
            }
            Check(rfid_ndef_build_v1(input,(ushort)input.Length,dst,888,out var length));
            return dst[..length];
        } finally {
            Array.Clear(dst);
            foreach (var v in input) {
                if (v.Data != null) Array.Clear(v.Data);
                if (v.Extra != null) Array.Clear(v.Extra);
            }
        }
    }
    public record NdefRecord(byte Tnf, NdefKind Kind, byte[] Type, byte[] Id, byte[] Payload,
                             string Language, string Text);
    public record NdefMessage(byte[] Raw, NdefRecord[] Records);

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_write_v1(Handle h, byte[] raw, uint length);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_write_text_v1(Handle h,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string language, byte[] text, uint length);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_write_uri_v1(Handle h,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string uri);

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_ndef_format_v1(Handle h, byte allowInitCc);
    public void FormatNdef(bool allowInitCc = false) =>
        Check(rfid_ndef_format_v1(handle, allowInitCc ? (byte)1 : (byte)0));

    public void WriteNdef(byte[] raw)
    {
        ArgumentNullException.ThrowIfNull(raw);
        Check(rfid_ndef_write_v1(handle, raw, (uint)raw.Length));
    }

    public void WriteNdefText(string text, string language = "en")
    {
        if (language.Contains('\0')) throw new ArgumentException("Embedded NUL", nameof(language));
        var data = System.Text.Encoding.UTF8.GetBytes(text);
        Check(rfid_ndef_write_text_v1(handle, language, data, (uint)data.Length));
    }

    public void WriteNdefUri(string uri)
    {
        if (uri.Contains('\0')) throw new ArgumentException("Embedded NUL", nameof(uri));
        Check(rfid_ndef_write_uri_v1(handle, uri));
    }

    public NdefMessage ReadNdef()
    {
        var buf = new byte[888];
        Check(rfid_ndef_read_v1(handle, buf, (uint)buf.Length, out var length));
        return DecodeNdef(buf[..length]);
    }

    public static NdefMessage DecodeNdef(byte[] buf)
    {
        if (buf.Length is < 1 or > 888) throw new ArgumentException(nameof(buf));
        var length = (ushort)buf.Length;
        var records = new System.Collections.Generic.List<NdefRecord>();
        NativeNdef r;
        do
        {
            Check(rfid_ndef_decode_v2(buf, length, (ushort)records.Count, out r));
            records.Add(new NdefRecord(r.Tnf, (NdefKind)r.Kind,
                buf.AsSpan(r.TypeOffset, r.TypeLength).ToArray(),
                buf.AsSpan(r.IdOffset, r.IdLength).ToArray(),
                buf.AsSpan(r.PayloadOffset, r.PayloadLength).ToArray(),
                System.Text.Encoding.ASCII.GetString(r.Language).TrimEnd((char)0),
                System.Text.Encoding.UTF8.GetString(r.Text, 0, r.TextLength)));
        } while (records.Count < r.Count);
        return new NdefMessage(buf[..length], records.ToArray());
    }

    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_begin(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_end(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_keep(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_flush(Handle handle);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_snapshot(Handle handle, [Out] byte[] values);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_read(Handle handle, byte reg, out byte value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_modify(Handle handle, byte reg, byte mask, byte bits, out byte value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_fifo_write(Handle handle, byte[] data, uint n);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_fifo_read(Handle handle, [Out] byte[] data, uint n);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_crc(Handle handle, byte[] data, uint n, out ushort value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_selftest(Handle handle, out SelfTestResult result);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_spi(Handle handle, byte mhz, uint n, out SpiStats result);
    public void LabBegin() => Check(rfid_diag_begin(handle));
    public void LabEnd() => Check(rfid_diag_end(handle));
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_control(Handle h, LabOp op, ushort a, ushort b, out LabControl value);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_trace_start(Handle h);
    [DllImport("rfid", CallingConvention = CallingConvention.Cdecl)]
    private static extern int rfid_diag_trace_stop(Handle h, out LabTrace trace);
    public LabControl Control(LabOp op = LabOp.Status, ushort a = 0, ushort b = 0) {
        Check(rfid_diag_control(handle, op, a, b, out var value));
        return value;
    }
    public void TraceStart() => Check(rfid_diag_trace_start(handle));
    public LabTrace TraceStop() {
        Check(rfid_diag_trace_stop(handle, out var trace));
        return trace;
    }
    public void LabKeep() => Check(rfid_diag_keep(handle));
    public void FifoFlush() => Check(rfid_diag_flush(handle));
    public byte[] Registers() {
        var data=new byte[64];
        Check(rfid_diag_snapshot(handle,data));
        return data;
    }
    public byte ReadRegister(byte reg) {
        Check(rfid_diag_read(handle,reg,out var value));
        return value;
    }
    public byte ModifyRegister(byte reg,byte mask,byte bits) {
        Check(rfid_diag_modify(handle,reg,mask,bits,out var value));
        return value;
    }
    public byte[] FifoRead(int count) {
        if (count<1 || count>64) throw new ArgumentOutOfRangeException(nameof(count));
        var data=new byte[count];
        Check(rfid_diag_fifo_read(handle,data,(uint)count));
        return data;
    }
    public void FifoWrite(byte[] data) => Check(rfid_diag_fifo_write(handle,data,(uint)data.Length));
    public ushort CrcA(byte[] data) {
        Check(rfid_diag_crc(handle,data,(uint)data.Length,out var value));
        return value;
    }
    public SelfTestResult SelfTest() {
        Check(rfid_diag_selftest(handle,out var result));
        return result;
    }
    public SpiStats SpiTest(byte mhz=0,uint samples=1024) {
        Check(rfid_diag_spi(handle,mhz,samples,out var result));
        return result;
    }
    private readonly Handle handle;
    private static void Check(int code)
    {
        if (code != 0) throw new InvalidOperationException($"RFID error {code}");
    }

    public Reader(string port) => Check(rfid_open(port, out handle));
    public void Ping() => Check(rfid_ping(handle));
    public DeviceInfo Info()
    {
        Check(rfid_get_info_v1(handle, out var info));
        return info;
    }
    public void Dispose() => handle.Dispose();
}
