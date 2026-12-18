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
    private static extern int rfid_ndef_decode_v1(byte[] data, uint size, ushort index, out NativeNdef record);

    public enum NdefKind : byte { Raw, Text, Uri }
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
        var records = new System.Collections.Generic.List<NdefRecord>();
        NativeNdef r;
        do
        {
            Check(rfid_ndef_decode_v1(buf, length, (ushort)records.Count, out r));
            records.Add(new NdefRecord(r.Tnf, (NdefKind)r.Kind,
                buf.AsSpan(r.TypeOffset, r.TypeLength).ToArray(),
                buf.AsSpan(r.IdOffset, r.IdLength).ToArray(),
                buf.AsSpan(r.PayloadOffset, r.PayloadLength).ToArray(),
                System.Text.Encoding.ASCII.GetString(r.Language).TrimEnd((char)0),
                System.Text.Encoding.UTF8.GetString(r.Text, 0, r.TextLength)));
        } while (records.Count < r.Count);
        return new NdefMessage(buf[..length], records.ToArray());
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
