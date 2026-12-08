using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using Jar2PocketGo.Inspection;

namespace Jar2PocketGo.Pipeline;

internal static class JarStubSynthesizer
{
    private sealed class StubClassSpec
    {
        public Dictionary<(string Name, string Desc), bool> Fields { get; } = new();
        public Dictionary<(string Name, string Desc), bool> Methods { get; } = new();
    }

    public static void SynthesizeMissingStubClasses(
        List<(string EntryName, byte[] Bytes)> classEntries,
        IEnumerable<string> presentNames,
        ZipArchive outZip)
    {
        var present = new HashSet<string>(presentNames, StringComparer.Ordinal);
        var stubs = new Dictionary<string, StubClassSpec>(StringComparer.Ordinal);

        foreach (var (_, data) in classEntries)
        {
            CollectMissingRefs(data, present, stubs);
        }
        if (stubs.Count == 0) return;

        foreach (var kvp in stubs.OrderBy(k => k.Key, StringComparer.Ordinal))
        {
            byte[] clsBytes = EmitStubClass(kvp.Key, kvp.Value);
            var outEntry = outZip.CreateEntry($"{kvp.Key}.class", CompressionLevel.Fastest);
            using var os = outEntry.Open();
            os.Write(clsBytes, 0, clsBytes.Length);
        }
        Console.WriteLine($"[jar2pocketgo] Synthesized {stubs.Count} missing stub class(es): {string.Join(", ", stubs.Keys.OrderBy(k => k, StringComparer.Ordinal))}");
    }

    private static bool IsExternalOrRuntimeClass(string name)
    {
        return string.IsNullOrEmpty(name)
            || name[0] == '['
            || name.StartsWith("java/", StringComparison.Ordinal)
            || name.StartsWith("javax/", StringComparison.Ordinal)
            || name.StartsWith("com/", StringComparison.Ordinal)
            || name.StartsWith("org/", StringComparison.Ordinal)
            || name.StartsWith("net/", StringComparison.Ordinal)
            || name.StartsWith("sun/", StringComparison.Ordinal)
            || name.StartsWith("jar2pocketgo/", StringComparison.Ordinal);
    }

    private static void CollectMissingRefs(
        byte[] data,
        HashSet<string> present,
        Dictionary<string, StubClassSpec> stubs)
    {
        var cp = JvmClassReader.ConstantPool.TryRead(data);
        if (cp == null) return;

        // Detect static vs instance usage by scanning method bytecodes
        var staticRefs = new HashSet<int>();
        int pos = cp.EndPos;
        if (pos + 8 <= data.Length)
        {
            pos += 6; // access, this, super
            if (pos + 2 <= data.Length)
            {
                int ifCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                pos += 2 + ifCount * 2;
            }
            JvmClassReader.SkipMemberTable(data, ref pos);
            if (pos + 2 <= data.Length)
            {
                int mCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                pos += 2;
                for (int m = 0; m < mCount && pos + 8 <= data.Length; m++)
                {
                    int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 6, 2));
                    pos += 8;
                    for (int a = 0; a < ac && pos + 6 <= data.Length; a++)
                    {
                        int anIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                        int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                        int bodyPos = pos + 6;
                        if (cp.GetUtf8(anIdx) == "Code" && bodyPos + 8 <= data.Length)
                        {
                            int codeLen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(bodyPos + 4, 4));
                            int codeStart = bodyPos + 8;
                            int pc = 0;
                            while (pc < codeLen)
                            {
                                byte op = data[codeStart + pc];
                                if ((op == 0xB8 || op == 0xB2 || op == 0xB3) && pc + 2 < codeLen)
                                {
                                    staticRefs.Add(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2)));
                                }
                                int step = JarInspector.JvmOpcodeLength(data, codeStart, pc);
                                if (step <= 0) break;
                                pc += step;
                            }
                        }
                        pos = bodyPos + alen;
                    }
                }
            }
        }

        for (int i = 1; i < cp.Count; i++)
        {
            byte tag = cp.Tags[i];
            if (tag != 9 && tag != 10 && tag != 11) continue;
            if (!cp.TryGetMemberRef(i, out string? owner, out string? mName, out string? mDesc)) continue;
            if (present.Contains(owner!) || IsExternalOrRuntimeClass(owner!)) continue;

            if (!stubs.TryGetValue(owner!, out var spec))
            {
                spec = new StubClassSpec();
                stubs[owner!] = spec;
            }
            bool isStatic = staticRefs.Contains(i);
            if (tag == 9)
            {
                if (!spec.Fields.TryGetValue((mName!, mDesc!), out bool prev) || isStatic)
                    spec.Fields[(mName!, mDesc!)] = prev || isStatic;
            }
            else
            {
                if (mName == "<init>") isStatic = false;
                if (!spec.Methods.TryGetValue((mName!, mDesc!), out bool prev) || isStatic)
                    spec.Methods[(mName!, mDesc!)] = prev || isStatic;
            }
        }
    }

    private static int CountMethodArgSlots(string desc)
    {
        int slots = 0;
        int i = desc.IndexOf('(') + 1;
        while (i > 0 && i < desc.Length && desc[i] != ')')
        {
            char c = desc[i++];
            if (c == 'J' || c == 'D') slots += 2;
            else if (c == 'L')
            {
                slots++;
                int semi = desc.IndexOf(';', i);
                if (semi < 0) break;
                i = semi + 1;
            }
            else if (c == '[')
            {
                while (i < desc.Length && desc[i] == '[') i++;
                if (i < desc.Length && desc[i] == 'L')
                {
                    int semi = desc.IndexOf(';', i + 1);
                    if (semi < 0) break;
                    i = semi + 1;
                }
                else i++;
                slots++;
            }
            else slots++;
        }
        return slots;
    }

    private static byte[] EmitStubClass(string internalName, StubClassSpec spec)
    {
        var cpBytes = new List<byte[]>();
        var utf8Map = new Dictionary<string, ushort>(StringComparer.Ordinal);

        ushort AddCp(byte[] entry)
        {
            cpBytes.Add(entry);
            return (ushort)cpBytes.Count;
        }
        ushort AddUtf8(string s)
        {
            if (utf8Map.TryGetValue(s, out ushort existing)) return existing;
            byte[] raw = Encoding.UTF8.GetBytes(s);
            using var ms = new MemoryStream(3 + raw.Length);
            ms.WriteByte(1);
            JvmClassReader.WriteU16(ms, (ushort)raw.Length);
            ms.Write(raw, 0, raw.Length);
            ushort idx = AddCp(ms.ToArray());
            utf8Map[s] = idx;
            return idx;
        }
        ushort AddClass(string name)
        {
            ushort nIdx = AddUtf8(name);
            using var ms = new MemoryStream(3);
            ms.WriteByte(7);
            JvmClassReader.WriteU16(ms, nIdx);
            return AddCp(ms.ToArray());
        }
        ushort AddMethodRef(ushort clsIdx, string name, string desc)
        {
            ushort nIdx = AddUtf8(name);
            ushort dIdx = AddUtf8(desc);
            using var natMs = new MemoryStream(5);
            natMs.WriteByte(12);
            JvmClassReader.WriteU16(natMs, nIdx);
            JvmClassReader.WriteU16(natMs, dIdx);
            ushort natIdx = AddCp(natMs.ToArray());
            using var mrMs = new MemoryStream(5);
            mrMs.WriteByte(10);
            JvmClassReader.WriteU16(mrMs, clsIdx);
            JvmClassReader.WriteU16(mrMs, natIdx);
            return AddCp(mrMs.ToArray());
        }

        ushort thisCls = AddClass(internalName);
        ushort objCls = AddClass("java/lang/Object");
        ushort objInitRef = AddMethodRef(objCls, "<init>", "()V");
        ushort codeAttrName = AddUtf8("Code");

        var fieldEntries = new List<(ushort Flags, ushort NameIdx, ushort DescIdx)>();
        foreach (var kvp in spec.Fields)
        {
            ushort flags = (ushort)(0x0001 | (kvp.Value ? 0x0008 : 0));
            fieldEntries.Add((flags, AddUtf8(kvp.Key.Name), AddUtf8(kvp.Key.Desc)));
        }

        var methodEntries = new List<(ushort Flags, ushort NameIdx, ushort DescIdx, ushort MaxStack, ushort MaxLocals, byte[] Code)>();
        foreach (var kvp in spec.Methods)
        {
            string mName = kvp.Key.Name;
            string mDesc = kvp.Key.Desc;
            bool isStatic = kvp.Value;
            ushort flags = (ushort)(0x0001 | (isStatic ? 0x0008 : 0));
            ushort maxLocals = (ushort)((isStatic ? 0 : 1) + CountMethodArgSlots(mDesc));
            ushort maxStack;
            byte[] code;
            if (mName == "<init>")
            {
                maxStack = 1;
                code = new byte[] { 0x2A, 0xB7, (byte)(objInitRef >> 8), (byte)(objInitRef & 0xFF), 0xB1 };
            }
            else
            {
                int rp = mDesc.IndexOf(')');
                char ret = (rp >= 0 && rp + 1 < mDesc.Length) ? mDesc[rp + 1] : 'V';
                switch (ret)
                {
                    case 'V': maxStack = 0; code = new byte[] { 0xB1 }; break;
                    case 'J': maxStack = 2; code = new byte[] { 0x09, 0xAD }; break;
                    case 'F': maxStack = 1; code = new byte[] { 0x0B, 0xAE }; break;
                    case 'D': maxStack = 2; code = new byte[] { 0x0E, 0xAF }; break;
                    case 'L': case '[': maxStack = 1; code = new byte[] { 0x01, 0xB0 }; break;
                    default:  maxStack = 1; code = new byte[] { 0x03, 0xAC }; break;
                }
            }
            methodEntries.Add((flags, AddUtf8(mName), AddUtf8(mDesc), maxStack, maxLocals, code));
        }

        using var outMs = new MemoryStream();
        JvmClassReader.WriteU32(outMs, 0xCAFEBABEu);
        JvmClassReader.WriteU16(outMs, 0);
        JvmClassReader.WriteU16(outMs, 49); // Java 5 (no StackMapTable required)
        JvmClassReader.WriteU16(outMs, (ushort)(cpBytes.Count + 1));
        foreach (var entry in cpBytes) outMs.Write(entry, 0, entry.Length);

        JvmClassReader.WriteU16(outMs, 0x0021); // ACC_PUBLIC | ACC_SUPER
        JvmClassReader.WriteU16(outMs, thisCls);
        JvmClassReader.WriteU16(outMs, objCls);
        JvmClassReader.WriteU16(outMs, 0); // interfaces

        JvmClassReader.WriteU16(outMs, (ushort)fieldEntries.Count);
        foreach (var f in fieldEntries)
        {
            JvmClassReader.WriteU16(outMs, f.Flags);
            JvmClassReader.WriteU16(outMs, f.NameIdx);
            JvmClassReader.WriteU16(outMs, f.DescIdx);
            JvmClassReader.WriteU16(outMs, 0);
        }

        JvmClassReader.WriteU16(outMs, (ushort)methodEntries.Count);
        foreach (var m in methodEntries)
        {
            JvmClassReader.WriteU16(outMs, m.Flags);
            JvmClassReader.WriteU16(outMs, m.NameIdx);
            JvmClassReader.WriteU16(outMs, m.DescIdx);
            JvmClassReader.WriteU16(outMs, 1); // Code
            JvmClassReader.WriteU16(outMs, codeAttrName);
            JvmClassReader.WriteU32(outMs, (uint)(12 + m.Code.Length));
            JvmClassReader.WriteU16(outMs, m.MaxStack);
            JvmClassReader.WriteU16(outMs, m.MaxLocals);
            JvmClassReader.WriteU32(outMs, (uint)m.Code.Length);
            outMs.Write(m.Code, 0, m.Code.Length);
            JvmClassReader.WriteU16(outMs, 0);
            JvmClassReader.WriteU16(outMs, 0);
        }

        JvmClassReader.WriteU16(outMs, 0);
        return outMs.ToArray();
    }
}
