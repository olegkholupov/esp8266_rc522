using System.Runtime.InteropServices;
using Rfid;
using System;
using System.IO;
using System.Linq;

NativeLibrary.SetDllImportResolver(typeof(Reader).Assembly,
    (name, _, _) => name == "rfid" ? NativeLibrary.Load(args[0]) : 0);
if (args.Length == 4 && args[1] == "--ndef")
{
    using var ndefReader = new Reader(args[2]);
    ndefReader.Scan();
    ndefReader.Type2Info();
    var msg = ndefReader.ReadNdef();
    if (!msg.Raw.SequenceEqual(File.ReadAllBytes(args[3]))) return 11;
    Console.WriteLine($"NDEF: {msg.Raw.Length} bytes, {msg.Records.Length} records");
    foreach (var record in msg.Records)
        Console.WriteLine($"{record.Kind} {record.Language} {record.Text}");
    return 0;
}
using var reader = new Reader(args.Length == 3 ? args[1] : "sim://");
if (args.Length == 1) {
    var built = Reader.BuildNdef(new Reader.NdefInput(Reader.NdefKind.Mime,[0,1,2],"image/png"u8.ToArray(),[7]),
        new Reader.NdefInput(Reader.NdefKind.Uri,"https://example.org"u8.ToArray()));
    var decoded = Reader.DecodeNdef(built);
    if (decoded.Records.Length!=2 || decoded.Records[0].Id[0]!=7 || decoded.Records[1].Text!="https://example.org") return 94;
    using (var secure = new Reader("sim://ul21")) {
        secure.Identify();
        secure.Type2Auth([1,2,3,4]);
        secure.Type2Policy(0,255,8);
        secure.Type2LockPermanent(16,17);
        secure.Type2Increment(0,2);
        if (!secure.Type2Security().IsLocked(16) || secure.Type2Tearing(0)!=0xbd ||
            secure.Type2Counter(0)!=0x123458) return 93;
    }
    using (var keys = new Reader("sim://classic-keys")) {
        keys.Scan();
        keys.ClassicAuth(4, [255,255,255,255,255,255]);
        var acl = keys.ClassicAccess(4);
        if (acl.Write != Reader.KeyMask.A || Reader.ClassicDecode(7, acl.Raw).Group != 3) return 92;
        keys.ClassicRekey(4, acl.Raw, [1,2,3,4,5,6], [255,255,255,255,255,255]);
        keys.Scan();
        keys.ClassicAuth(4, [1,2,3,4,5,6]);
    }
    using (var identityReader = new Reader("sim://ntag216")) {
        var id = identityReader.Identify();
        if (id.Model != Reader.Model.Ntag216 || id.UserBytes != 888 || id.VendorId != 4) return 91;
    }
    using (var multi = new Reader("sim://multi")) {
        var field = multi.Inventory();
        if (field.Cards.Length != 6 || field.Truncated) return 47;
        foreach (var card in field.Cards)
            if (!multi.SelectUid(card.Uid).Uid.SequenceEqual(card.Uid)) return 48;
    }
    reader.ApplyPolling(150,2,3);
    if (reader.Polling().IntervalMs != 150) return 45;
    reader.WatchBegin();
    if (reader.WaitEvent().Kind != Reader.EventKind.ReaderConnected ||
        reader.WaitEvent().Kind != Reader.EventKind.CardInserted) return 46;
    reader.WatchEnd();
    reader.LabBegin();
    reader.TraceStart();
    if ((reader.Control().Tx & 3)!=3 || reader.TraceStop().Entries[0].Address!=0x94) return 42;
    reader.FifoWrite(new byte[]{1,2});
    if (reader.FifoRead(2)[1]!=2 || reader.Registers()[0x37]!=0x92 ||
        reader.CrcA(new byte[]{0x30,4})!=0xee26 || reader.SelfTest().Verdict!=1 ||
        reader.SpiTest().Errors!=0) return 22;
    reader.LabEnd();
    var cfg = reader.GetConfig();
    reader.ApplyConfig(cfg, 21);
    if (reader.GetLed().Mask != 21) return 41;
    cfg.Name = "SDK";
    reader.ValidateConfig(cfg);
    reader.ApplyConfig(cfg);
    reader.SaveConfig();
    reader.Reboot();
    if (reader.GetConfig().Name != "SDK" || reader.GetConfigStatus().Generation != 1) return 20;
    reader.Provision(0,new FactoryIdentity { Serial="SIM",Model="Model",Revision="1",Batch="LAB",Date="2026-12-18" });
    if (reader.GetFactory().Identity.Serial != "SIM") return 21;
}
var key = Enumerable.Repeat((byte)255, 6).ToArray();
var iso = reader.IsoSession();
if (iso.Error != 0 || !iso.Phases[9].Observed) return 44;
var selected = reader.Scan();
reader.ClassicAuth(0, key);
var block = reader.ClassicRead(0);
var image = reader.ClassicDump(key);
reader.Reset();
if (image.Status.Any(code => code != 0) || image.Data.Length != 1024 ||
    !image.Card.Uid.SequenceEqual(selected.Uid) || !block.SequenceEqual(image.Data.Take(16))) return 4;
if (args.Length == 3)
{
    if (!File.ReadAllBytes(args[2]).SequenceEqual(image.Data)) return 5;
    Console.WriteLine("C# Classic dump verified: 64 blocks");
    return 0;
}
if (args.Length != 1) return 7;
reader.Ping();
reader.Scan();
reader.ClassicAuth(4, key);
reader.ClassicWrite(4, new byte[16]);
if (reader.ClassicRead(4).Any(b => b != 0)) return 6;
if (reader.Reset() != 0x92 || reader.Scan().Uid is not [1,2,3,4]) return 3;
if (reader.GetBoardInfo().Name.Length == 0 || reader.GetHardwareInfo().Sck != 14 ||
    reader.GetFlashInfo().Map != 4 || reader.GetChipInfo().Id != 0) return 2;
reader.ClassicAuth(4, key);
reader.ClassicWrite(4, [1,0,0,0,254,255,255,255,1,0,0,0,4,251,4,251]);
reader.ClassicIncrement(4, 3);
reader.ClassicTransfer(4);
reader.ClassicDecrement(4, 1);
reader.ClassicTransfer(4);
reader.ClassicRestore(4);
reader.ClassicTransfer(4);
if (reader.ClassicRead(4)[0] != 3) return 8;
using var blank = new Reader("sim://blank-ntag213");
blank.Scan();
blank.Type2Info();
blank.FormatNdef(true);
blank.WriteNdefText("OK");
if (blank.ReadNdef().Records[0].Text != "OK") return 16;
using var tag = new Reader("sim://ntag216");
tag.Scan();
if (tag.Type2Info().UserBytes != 888 || tag.Type2Auth([1,2,3,4]) is not [0xab,0xcd]) return 9;
if (tag.ReadNdef().Records[0].Text != "Hello") return 12;
var original = tag.ReadNdef().Raw;
tag.WriteNdefText("Проверка", "ru");
if (tag.ReadNdef().Records[0].Text != "Проверка") return 13;
tag.WriteNdefUri("https://example.org");
if (tag.ReadNdef().Records[0].Text != "https://example.org") return 14;
tag.WriteNdef(original);
if (!tag.ReadNdef().Raw.SequenceEqual(original)) return 15;
tag.Type2Write(225, [0,1,2,3]);
if (tag.Type2Read(4, 222, true)[^4..] is not [0,1,2,3] ||
    tag.Type2Signature()[31] != 31 || tag.Type2Counter() != 0x123456) return 10;
return reader.Info() is { Protocol: 1, Simulated: 1 } ? 0 : 1;
