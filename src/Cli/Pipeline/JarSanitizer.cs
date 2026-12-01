using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using Jar2PocketGo.Inspection;

namespace Jar2PocketGo.Pipeline;

public static class JarSanitizer
{
    private sealed record ClassMeta(
        string Name,
        string? SuperName,
        List<string> Interfaces,
        List<(string Name, string Desc)> Fields,
        bool IsPublicConcreteWithDefaultCtor,
        bool CallsClassForName,
        List<string> StringLiterals);

    public static int CreateSanitizedJar(string srcJarPath, string dstJarPath) =>
        CreateSanitizedJar(srcJarPath, dstJarPath, out _);

    public static int CreateSanitizedJar(string srcJarPath, string dstJarPath, out List<string> dynamicClasses)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(dstJarPath)!);
        if (File.Exists(dstJarPath)) File.Delete(dstJarPath);

        var classEntries = new List<(string EntryName, byte[] Bytes)>();
        var writtenNames = new HashSet<string>(StringComparer.Ordinal);
        using (var inZip = ZipFile.OpenRead(srcJarPath))
        {
            foreach (var entry in inZip.Entries)
            {
                if (string.IsNullOrEmpty(entry.Name)) continue;
                if (!entry.FullName.EndsWith(".class", StringComparison.Ordinal)) continue;
                if (!writtenNames.Add(entry.FullName)) continue;

                using var es = entry.Open();
                using var ms = new MemoryStream();
                es.CopyTo(ms);
                classEntries.Add((entry.FullName, ms.ToArray()));
            }
        }

        // Pass 1a: collect full class hierarchy & declared fields
        var metas = new List<ClassMeta>();
        var superOf = new Dictionary<string, string?>(StringComparer.Ordinal);
        var ifacesOf = new Dictionary<string, List<string>>(StringComparer.Ordinal);
        var declaredFields = new Dictionary<string, HashSet<(string Name, string Desc)>>(StringComparer.Ordinal);
        var declaredFieldNames = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);
        var fieldRenames = new Dictionary<(string Owner, string Name, string Desc), string>();

        foreach (var (_, bytes) in classEntries)
        {
            var meta = ParseClassMeta(bytes);
            if (meta == null) continue;
            metas.Add(meta);
            superOf[meta.Name] = meta.SuperName;
            ifacesOf[meta.Name] = meta.Interfaces;
            declaredFields[meta.Name] = new HashSet<(string Name, string Desc)>(meta.Fields);
            declaredFieldNames[meta.Name] = new HashSet<string>(meta.Fields.Select(f => f.Name), StringComparer.Ordinal);
        }

        var instantiableByInternal = new HashSet<string>(StringComparer.Ordinal);
        foreach (var meta in metas)
        {
            if (meta.IsPublicConcreteWithDefaultCtor && !meta.Name.Contains('$'))
                instantiableByInternal.Add(meta.Name);
        }
        var dynamicSet = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var meta in metas)
        {
            if (!meta.CallsClassForName) continue;
            foreach (var lit in meta.StringLiterals)
            {
                if (string.IsNullOrEmpty(lit)) continue;
                string internalCand = lit.Replace('.', '/');
                if (instantiableByInternal.Contains(internalCand))
                    dynamicSet.Add(internalCand.Replace('/', '.'));
            }
        }
        dynamicClasses = dynamicSet.ToList();

        // Pass 1b: disambiguate JVM fields overloaded by type within the same class
        // OR shadowing a field with the same name in any superclass/interface (TeaVM C-backend resolves fields by name only)
        int globalFieldSuffix = 1;
        foreach (var meta in metas)
        {
            var ancestorNames = new HashSet<string>(StringComparer.Ordinal);
            var visited = new HashSet<string>(StringComparer.Ordinal) { meta.Name };
            var q = new Queue<string>();
            if (!string.IsNullOrEmpty(meta.SuperName)) q.Enqueue(meta.SuperName);
            foreach (var iface in meta.Interfaces)
                if (!string.IsNullOrEmpty(iface)) q.Enqueue(iface);
            while (q.Count > 0)
            {
                string anc = q.Dequeue();
                if (!visited.Add(anc)) continue;
                if (declaredFieldNames.TryGetValue(anc, out var ancFields))
                {
                    foreach (var fn in ancFields) ancestorNames.Add(fn);
                }
                if (superOf.TryGetValue(anc, out var sup) && !string.IsNullOrEmpty(sup)) q.Enqueue(sup);
                if (ifacesOf.TryGetValue(anc, out var ifcs))
                {
                    foreach (var iface in ifcs)
                        if (!string.IsNullOrEmpty(iface)) q.Enqueue(iface);
                }
            }

            var existingNames = new HashSet<string>(meta.Fields.Select(f => f.Name), StringComparer.Ordinal);
            foreach (var fn in ancestorNames) existingNames.Add(fn);

            var byName = meta.Fields.GroupBy(f => f.Name, StringComparer.Ordinal);
            foreach (var grp in byName)
            {
                var list = grp.ToList();
                bool shadowsAncestor = ancestorNames.Contains(grp.Key);
                if (list.Count <= 1 && !shadowsAncestor) continue;
                int startIdx = shadowsAncestor ? 0 : 1;
                for (int i = startIdx; i < list.Count; i++)
                {
                    string candidate;
                    do { candidate = $"{list[i].Name}__f{globalFieldSuffix++}"; } while (!existingNames.Add(candidate));
                    fieldRenames[(meta.Name, list[i].Name, list[i].Desc)] = candidate;
                }
            }
        }

        // Pass 2: rewrite overloaded fields + Class/ClassLoader.getResourceAsStream
        int rewrittenCalls = 0;
        using var outZip = ZipFile.Open(dstJarPath, ZipArchiveMode.Create);
        foreach (var (entryName, bytes) in classEntries)
        {
            byte[] patched = SanitizeClass(bytes, fieldRenames, declaredFields, superOf, ifacesOf, ref rewrittenCalls);
            var outEntry = outZip.CreateEntry(entryName, CompressionLevel.Fastest);
            using var os = outEntry.Open();
            os.Write(patched, 0, patched.Length);
        }

        // Pass 3: synthesize minimal stub classes for stripped optional/online game classes
        SynthesizeMissingStubClasses(classEntries, superOf.Keys, outZip);
        return rewrittenCalls;
    }

    private static string? ResolveFieldRename(
        string? owner, string name, string desc,
        Dictionary<(string Owner, string Name, string Desc), string> renames,
        Dictionary<string, HashSet<(string Name, string Desc)>> declaredFields,
        Dictionary<string, string?> superOf,
        Dictionary<string, List<string>> ifacesOf)
    {
        if (renames.Count == 0 || string.IsNullOrEmpty(owner)) return null;
        var visited = new HashSet<string>(StringComparer.Ordinal);
        var queue = new Queue<string>();
        queue.Enqueue(owner);

        while (queue.Count > 0)
        {
            string cur = queue.Dequeue();
            if (!visited.Add(cur)) continue;
            if (renames.TryGetValue((cur, name, desc), out var renamed))
                return renamed;
            // JVM §5.4.3.2: if the class declares (name, desc) unrenamed, stop before walking to superclass
            if (declaredFields.TryGetValue(cur, out var dec) && dec.Contains((name, desc)))
                return null;
            if (superOf.TryGetValue(cur, out var sup) && !string.IsNullOrEmpty(sup))
                queue.Enqueue(sup);
            if (ifacesOf.TryGetValue(cur, out var ifcs))
            {
                foreach (var iface in ifcs)
                    if (!string.IsNullOrEmpty(iface)) queue.Enqueue(iface);
            }
        }
        return null;
    }

    private static ClassMeta? ParseClassMeta(byte[] data)
    {
        if (data.Length < 10 || BinaryPrimitives.ReadUInt32BigEndian(data) != 0xCAFEBABEu)
            return null;

        int cpCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(8, 2));
        var utf8 = new string?[cpCount];
        var clsNameIdx = new int[cpCount];
        var strValIdx = new int[cpCount];
        var mrefTag = new byte[cpCount];
        var mrefCls = new int[cpCount];
        var mrefNat = new int[cpCount];
        var natNameIdx = new int[cpCount];
        var natDescIdx = new int[cpCount];
        int pos = 10;

        for (int i = 1; i < cpCount && pos < data.Length; i++)
        {
            byte tag = data[pos++];
            switch (tag)
            {
                case 1:
                {
                    int len = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    utf8[i] = Encoding.UTF8.GetString(data, pos + 2, len);
                    pos += 2 + len;
                    break;
                }
                case 7:
                    clsNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    pos += 2;
                    break;
                case 8:
                    strValIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    pos += 2;
                    break;
                case 9: case 10: case 11:
                    mrefTag[i] = tag;
                    mrefCls[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    mrefNat[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    pos += 4;
                    break;
                case 12:
                    natNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    natDescIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    pos += 4;
                    break;
                case 3: case 4: case 17: case 18:
                    pos += 4;
                    break;
                case 5: case 6:
                    pos += 8;
                    i++;
                    break;
                case 16: case 19: case 20:
                    pos += 2;
                    break;
                case 15:
                    pos += 3;
                    break;
                default:
                    return null;
            }
        }

        if (pos + 8 > data.Length) return null;
        ushort accessFlags = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        int thisIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
        int superIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 4, 2));
        string? thisName = (thisIdx > 0 && thisIdx < cpCount && clsNameIdx[thisIdx] < cpCount) ? utf8[clsNameIdx[thisIdx]] : null;
        if (string.IsNullOrEmpty(thisName)) return null;
        string? superName = (superIdx > 0 && superIdx < cpCount && clsNameIdx[superIdx] < cpCount) ? utf8[clsNameIdx[superIdx]] : null;

        var stringLiterals = new List<string>();
        bool callsForName = false;
        for (int i = 1; i < cpCount; i++)
        {
            if (strValIdx[i] > 0 && strValIdx[i] < cpCount && utf8[strValIdx[i]] != null)
            {
                stringLiterals.Add(utf8[strValIdx[i]]!);
            }
            else if (mrefTag[i] == 10)
            {
                int ci = mrefCls[i];
                int ni = mrefNat[i];
                if (ci > 0 && ci < cpCount && ni > 0 && ni < cpCount)
                {
                    string? cName = clsNameIdx[ci] < cpCount ? utf8[clsNameIdx[ci]] : null;
                    string? mName = natNameIdx[ni] < cpCount ? utf8[natNameIdx[ni]] : null;
                    string? mDesc = natDescIdx[ni] < cpCount ? utf8[natDescIdx[ni]] : null;
                    if (cName == "java/lang/Class" && mName == "forName" && mDesc == "(Ljava/lang/String;)Ljava/lang/Class;")
                        callsForName = true;
                }
            }
        }

        int p = pos + 6;
        int ifaceCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
        p += 2;
        var ifaces = new List<string>(ifaceCount);
        for (int i = 0; i < ifaceCount && p + 2 <= data.Length; i++)
        {
            int ii = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
            p += 2;
            if (ii > 0 && ii < cpCount && clsNameIdx[ii] < cpCount && !string.IsNullOrEmpty(utf8[clsNameIdx[ii]]))
                ifaces.Add(utf8[clsNameIdx[ii]]!);
        }

        if (p + 2 > data.Length) return null;
        int fieldCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
        p += 2;
        var fields = new List<(string, string)>(fieldCount);
        for (int i = 0; i < fieldCount && p + 8 <= data.Length; i++)
        {
            int nIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2));
            int dIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2));
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
            p += 8;
            if (nIdx < cpCount && dIdx < cpCount && utf8[nIdx] != null && utf8[dIdx] != null)
                fields.Add((utf8[nIdx]!, utf8[dIdx]!));
            for (int a = 0; a < ac && p + 6 <= data.Length; a++)
            {
                int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(p + 2, 4));
                p += 6 + alen;
            }
        }

        bool hasPublicDefaultCtor = false;
        if (p + 2 <= data.Length)
        {
            int methodCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
            p += 2;
            for (int i = 0; i < methodCount && p + 8 <= data.Length; i++)
            {
                ushort mFlags = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
                int mnIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2));
                int mdIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2));
                int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
                p += 8;
                if ((mFlags & 0x0001) != 0 && mnIdx < cpCount && mdIdx < cpCount &&
                    utf8[mnIdx] == "<init>" && utf8[mdIdx] == "()V")
                {
                    hasPublicDefaultCtor = true;
                }
                for (int a = 0; a < ac && p + 6 <= data.Length; a++)
                {
                    int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(p + 2, 4));
                    p += 6 + alen;
                }
            }
        }

        bool isPublicConcreteWithDefaultCtor = (accessFlags & 0x0001) != 0 && (accessFlags & 0x0600) == 0 && hasPublicDefaultCtor;
        return new ClassMeta(thisName, superName, ifaces, fields, isPublicConcreteWithDefaultCtor, callsForName, stringLiterals);
    }

    private static byte[] SanitizeClass(
        byte[] data,
        Dictionary<(string Owner, string Name, string Desc), string> fieldRenames,
        Dictionary<string, HashSet<(string Name, string Desc)>> declaredFields,
        Dictionary<string, string?> superOf,
        Dictionary<string, List<string>> ifacesOf,
        ref int rewrittenCount)
    {
        if (data.Length < 10 || BinaryPrimitives.ReadUInt32BigEndian(data) != 0xCAFEBABEu)
            return data;

        int cpCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(8, 2));
        var utf8 = new string?[cpCount];
        var clsNameIdx = new int[cpCount];
        var natNameIdx = new int[cpCount];
        var natDescIdx = new int[cpCount];
        var mrefCls = new int[cpCount];
        var mrefNat = new int[cpCount];
        var frefNatPos = new int[cpCount];
        var tags = new byte[cpCount];
        var utf8Rewrites = new List<(int Start, int OldLen, string NewVal)>();

        int pos = 10;
        for (int i = 1; i < cpCount && pos < data.Length; i++)
        {
            byte tag = data[pos++];
            tags[i] = tag;
            switch (tag)
            {
                case 1:
                {
                    int entryStart = pos - 1;
                    int len = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    string s = Encoding.UTF8.GetString(data, pos + 2, len);
                    utf8[i] = s;
                    string rw = RewriteTimerUtf8(s);
                    if (!ReferenceEquals(rw, s))
                    {
                        utf8Rewrites.Add((entryStart, 3 + len, rw));
                    }
                    pos += 2 + len;
                    break;
                }
                case 7:
                    clsNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    pos += 2;
                    break;
                case 9: case 10: case 11:
                    mrefCls[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    mrefNat[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    if (tag == 9) frefNatPos[i] = pos + 2;
                    pos += 4;
                    break;
                case 12:
                    natNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    natDescIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    pos += 4;
                    break;
                case 3: case 4: case 17: case 18:
                    pos += 4;
                    break;
                case 5: case 6:
                    pos += 8;
                    i++;
                    break;
                case 8: case 16: case 19: case 20:
                    pos += 2;
                    break;
                case 15:
                    pos += 3;
                    break;
                default:
                    return data;
            }
        }

        int cpEnd = pos;
        int thisIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(cpEnd + 2, 2));
        string? thisClass = (thisIdx > 0 && thisIdx < cpCount && clsNameIdx[thisIdx] < cpCount) ? utf8[clsNameIdx[thisIdx]] : null;

        var oldClassMrefs = new HashSet<int>();
        var oldLoaderMrefs = new HashSet<int>();
        var oldForNameMrefs = new HashSet<int>();
        var oldNewInstanceMrefs = new HashSet<int>();
        var fieldRefPatches = new List<(int NatPos, string NewName, ushort OldDescIdx)>();

        for (int i = 1; i < cpCount; i++)
        {
            if (tags[i] == 10)
            {
                int clsIdx = mrefCls[i];
                int nat = mrefNat[i];
                if (clsIdx <= 0 || clsIdx >= cpCount || nat <= 0 || nat >= cpCount) continue;
                string? cName = clsNameIdx[clsIdx] < cpCount ? utf8[clsNameIdx[clsIdx]] : null;
                string? mName = natNameIdx[nat] < cpCount ? utf8[natNameIdx[nat]] : null;
                string? mDesc = natDescIdx[nat] < cpCount ? utf8[natDescIdx[nat]] : null;
                if (mName == "getResourceAsStream" && mDesc == "(Ljava/lang/String;)Ljava/io/InputStream;")
                {
                    if (cName == "java/lang/Class") oldClassMrefs.Add(i);
                    else if (cName == "java/lang/ClassLoader") oldLoaderMrefs.Add(i);
                }
                else if (cName == "java/lang/Class" && mName == "forName" && mDesc == "(Ljava/lang/String;)Ljava/lang/Class;")
                {
                    oldForNameMrefs.Add(i);
                }
                else if (cName == "java/lang/Class" && mName == "newInstance" && mDesc == "()Ljava/lang/Object;")
                {
                    oldNewInstanceMrefs.Add(i);
                }
            }
            else if (tags[i] == 9 && fieldRenames.Count > 0)
            {
                int clsIdx = mrefCls[i];
                int nat = mrefNat[i];
                if (clsIdx <= 0 || clsIdx >= cpCount || nat <= 0 || nat >= cpCount) continue;
                string? owner = clsNameIdx[clsIdx] < cpCount ? utf8[clsNameIdx[clsIdx]] : null;
                string? fName = natNameIdx[nat] < cpCount ? utf8[natNameIdx[nat]] : null;
                string? fDesc = natDescIdx[nat] < cpCount ? utf8[natDescIdx[nat]] : null;
                if (owner != null && fName != null && fDesc != null)
                {
                    string? renamed = ResolveFieldRename(owner, fName, fDesc, fieldRenames, declaredFields, superOf, ifacesOf);
                    if (renamed != null)
                    {
                        fieldRefPatches.Add((frefNatPos[i], renamed, (ushort)natDescIdx[nat]));
                    }
                }
            }
        }

        // Check if this class declares any renamed fields
        int p = cpEnd + 6;
        int ifaces = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
        p += 2 + ifaces * 2;
        int fieldsStart = p;
        var fieldDeclPatches = new List<(int NamePos, string NewName)>();
        if (thisClass != null && fieldRenames.Count > 0)
        {
            int fc = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
            p += 2;
            for (int i = 0; i < fc; i++)
            {
                int nIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2));
                int dIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2));
                int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
                if (nIdx < cpCount && dIdx < cpCount && utf8[nIdx] != null && utf8[dIdx] != null &&
                    fieldRenames.TryGetValue((thisClass, utf8[nIdx]!, utf8[dIdx]!), out var newName))
                {
                    fieldDeclPatches.Add((p + 2, newName));
                }
                p += 8;
                for (int a = 0; a < ac; a++)
                {
                    int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(p + 2, 4));
                    p += 6 + alen;
                }
            }
        }
        else
        {
            SkipTable(data, ref p);
        }
        int methodsStart = p;

        byte[] mutable = (byte[])data.Clone();
        var extraCp = new MemoryStream();
        int nextIdx = cpCount;
        var addedUtf8 = new Dictionary<string, ushort>(StringComparer.Ordinal);
        var addedNat = new Dictionary<(ushort NameIdx, ushort DescIdx), ushort>();

        ushort AddUtf8(string s)
        {
            if (addedUtf8.TryGetValue(s, out var existing)) return existing;
            byte[] b = Encoding.UTF8.GetBytes(s);
            extraCp.WriteByte(1);
            WriteU16(extraCp, (ushort)b.Length);
            extraCp.Write(b);
            ushort idx = (ushort)nextIdx++;
            addedUtf8[s] = idx;
            return idx;
        }
        ushort AddU2Tag(byte tag, ushort a)
        {
            extraCp.WriteByte(tag);
            WriteU16(extraCp, a);
            return (ushort)nextIdx++;
        }
        ushort AddNat(ushort nameIdx, ushort descIdx)
        {
            if (addedNat.TryGetValue((nameIdx, descIdx), out var existing)) return existing;
            extraCp.WriteByte(12);
            WriteU16(extraCp, nameIdx);
            WriteU16(extraCp, descIdx);
            ushort idx = (ushort)nextIdx++;
            addedNat[(nameIdx, descIdx)] = idx;
            return idx;
        }
        ushort AddU4Tag(byte tag, ushort a, ushort b)
        {
            extraCp.WriteByte(tag);
            WriteU16(extraCp, a);
            WriteU16(extraCp, b);
            return (ushort)nextIdx++;
        }

        foreach (var (namePos, newName) in fieldDeclPatches)
        {
            ushort newNameIdx = AddUtf8(newName);
            BinaryPrimitives.WriteUInt16BigEndian(mutable.AsSpan(namePos, 2), newNameIdx);
        }
        foreach (var (natPos, newName, oldDescIdx) in fieldRefPatches)
        {
            ushort newNameIdx = AddUtf8(newName);
            ushort newNatIdx = AddNat(newNameIdx, oldDescIdx);
            BinaryPrimitives.WriteUInt16BigEndian(mutable.AsSpan(natPos, 2), newNatIdx);
        }

        ushort newClassMref = 0;
        ushort newLoaderMref = 0;
        ushort newForNameMref = 0;
        ushort newNewInstanceMref = 0;
        if (oldClassMrefs.Count > 0 || oldLoaderMrefs.Count > 0 || oldForNameMrefs.Count > 0 || oldNewInstanceMrefs.Count > 0)
        {
            ushort pakClassIdx = AddU2Tag(7, AddUtf8("jar2pocketgo/PakResources"));
            ushort pakNameIdx = AddUtf8("getResourceAsStream");

            if (oldClassMrefs.Count > 0)
            {
                ushort d = AddUtf8("(Ljava/lang/Class;Ljava/lang/String;)Ljava/io/InputStream;");
                newClassMref = AddU4Tag(10, pakClassIdx, AddNat(pakNameIdx, d));
            }
            if (oldLoaderMrefs.Count > 0)
            {
                ushort d = AddUtf8("(Ljava/lang/ClassLoader;Ljava/lang/String;)Ljava/io/InputStream;");
                newLoaderMref = AddU4Tag(10, pakClassIdx, AddNat(pakNameIdx, d));
            }
            if (oldForNameMrefs.Count > 0)
            {
                ushort fnName = AddUtf8("forName");
                ushort fnDesc = AddUtf8("(Ljava/lang/String;)Ljava/lang/Class;");
                newForNameMref = AddU4Tag(10, pakClassIdx, AddNat(fnName, fnDesc));
            }
            if (oldNewInstanceMrefs.Count > 0)
            {
                ushort niName = AddUtf8("newInstance");
                ushort niDesc = AddUtf8("(Ljava/lang/Class;)Ljava/lang/Object;");
                newNewInstanceMref = AddU4Tag(10, pakClassIdx, AddNat(niName, niDesc));
            }
        }

        int mp = methodsStart;
        bool patchedBranch = RewriteMethods(mutable, ref mp, utf8, oldClassMrefs, newClassMref, oldLoaderMrefs, newLoaderMref, oldForNameMrefs, newForNameMref, oldNewInstanceMrefs, newNewInstanceMref, ref rewrittenCount);

        if (extraCp.Length == 0 && utf8Rewrites.Count == 0 && !patchedBranch &&
            fieldRefPatches.Count == 0 && fieldDeclPatches.Count == 0)
            return data;

        using var outMs = new MemoryStream(mutable.Length + (int)extraCp.Length + 64);
        outMs.Write(mutable, 0, 8);
        WriteU16(outMs, (ushort)nextIdx);
        if (utf8Rewrites.Count == 0)
        {
            outMs.Write(mutable, 10, cpEnd - 10);
        }
        else
        {
            int cur = 10;
            foreach (var (start, oldLen, newVal) in utf8Rewrites)
            {
                if (start > cur) outMs.Write(mutable, cur, start - cur);
                byte[] nb = Encoding.UTF8.GetBytes(newVal);
                outMs.WriteByte(1);
                WriteU16(outMs, (ushort)nb.Length);
                outMs.Write(nb, 0, nb.Length);
                cur = start + oldLen;
            }
            if (cpEnd > cur) outMs.Write(mutable, cur, cpEnd - cur);
        }
        byte[] extraBytes = extraCp.ToArray();
        outMs.Write(extraBytes, 0, extraBytes.Length);
        outMs.Write(mutable, cpEnd, mutable.Length - cpEnd);
        return outMs.ToArray();
    }

    private static string RewriteTimerUtf8(string s)
    {
        if (s == "java/util/Timer") return "jar2pocketgo/MidpTimer";
        if (s == "java/util/TimerTask") return "jar2pocketgo/MidpTimerTask";
        if (s.Contains("Ljava/util/Timer;", StringComparison.Ordinal) ||
            s.Contains("Ljava/util/TimerTask;", StringComparison.Ordinal))
        {
            return s.Replace("Ljava/util/Timer;", "Ljar2pocketgo/MidpTimer;", StringComparison.Ordinal)
                    .Replace("Ljava/util/TimerTask;", "Ljar2pocketgo/MidpTimerTask;", StringComparison.Ordinal);
        }
        return s;
    }

    private static void SkipTable(byte[] data, ref int pos)
    {
        int count = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2;
        for (int i = 0; i < count; i++)
        {
            pos += 6;
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
            pos += 2;
            for (int a = 0; a < ac; a++)
            {
                int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                pos += 6 + alen;
            }
        }
    }

    private static bool RewriteMethods(byte[] data, ref int pos, string?[] utf8,
                                       HashSet<int> oldCls, ushort newCls,
                                       HashSet<int> oldLdr, ushort newLdr,
                                       HashSet<int> oldForName, ushort newForName,
                                       HashSet<int> oldNewInst, ushort newNewInst,
                                       ref int rewrittenCount)
    {
        bool patchedAny = false;
        int count = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2;
        for (int i = 0; i < count; i++)
        {
            pos += 6;
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
            pos += 2;
            for (int a = 0; a < ac; a++)
            {
                int nameIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                int bodyPos = pos + 6;
                if (nameIdx < utf8.Length && utf8[nameIdx] == "Code" && bodyPos + 8 <= data.Length)
                {
                    int codeLen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(bodyPos + 4, 4));
                    int codeStart = bodyPos + 8;
                    int pc = 0;
                    while (pc < codeLen)
                    {
                        byte op = data[codeStart + pc];
                        int step = JarInspector.JvmOpcodeLength(data, codeStart, pc);
                        if (op == 0xB6 && pc + 2 < codeLen)
                        {
                            int targetIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2));
                            if (oldCls.Contains(targetIdx) && newCls != 0)
                            {
                                data[codeStart + pc] = 0xB8; // invokestatic
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), newCls);
                                rewrittenCount++;
                                patchedAny = true;
                            }
                            else if (oldLdr.Contains(targetIdx) && newLdr != 0)
                            {
                                data[codeStart + pc] = 0xB8; // invokestatic
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), newLdr);
                                rewrittenCount++;
                                patchedAny = true;
                            }
                            else if (oldNewInst.Contains(targetIdx) && newNewInst != 0)
                            {
                                data[codeStart + pc] = 0xB8; // invokestatic
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), newNewInst);
                                rewrittenCount++;
                                patchedAny = true;
                            }
                        }
                        else if (op == 0xB8 && pc + 2 < codeLen)
                        {
                            int targetIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2));
                            if (oldForName.Contains(targetIdx) && newForName != 0)
                            {
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), newForName);
                                rewrittenCount++;
                                patchedAny = true;
                            }
                        }
                        else if ((op == 0xC6 || op == 0xC7) && pc + 2 < codeLen)
                        {
                            // Degenerate ifnull/ifnonnull jumping to next instruction (+3):
                            // ProGuard leaves this when stripping debug logs, and TeaVM's null-check
                            // optimizer miscompiles consequent==alternative into unconditional throw NPE!
                            short rel = BinaryPrimitives.ReadInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2));
                            if (rel == 3)
                            {
                                data[codeStart + pc] = 0x57;     // pop
                                data[codeStart + pc + 1] = 0x00; // nop
                                data[codeStart + pc + 2] = 0x00; // nop
                                patchedAny = true;
                            }
                        }
                        if (step <= 0) break;
                        pc += step;
                    }
                }
                pos = bodyPos + alen;
            }
        }
        return patchedAny;
    }

    private static void WriteU16(Stream s, ushort val)
    {
        s.WriteByte((byte)(val >> 8));
        s.WriteByte((byte)(val & 0xFF));
    }

    private static void WriteU32(Stream s, uint val)
    {
        s.WriteByte((byte)(val >> 24));
        s.WriteByte((byte)((val >> 16) & 0xFF));
        s.WriteByte((byte)((val >> 8) & 0xFF));
        s.WriteByte((byte)(val & 0xFF));
    }

    private sealed class StubClassSpec
    {
        public Dictionary<(string Name, string Desc), bool> Fields { get; } = new();
        public Dictionary<(string Name, string Desc), bool> Methods { get; } = new();
    }

    private static void SynthesizeMissingStubClasses(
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
        if (data.Length < 10 || BinaryPrimitives.ReadUInt32BigEndian(data) != 0xCAFEBABEu) return;
        int cpCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(8, 2));
        var utf8 = new string?[cpCount];
        var clsNameIdx = new int[cpCount];
        var refTag = new byte[cpCount];
        var refCls = new int[cpCount];
        var refNat = new int[cpCount];
        var natName = new int[cpCount];
        var natDesc = new int[cpCount];

        int pos = 10;
        for (int i = 1; i < cpCount && pos < data.Length; i++)
        {
            byte tag = data[pos++];
            switch (tag)
            {
                case 1:
                {
                    int len = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    utf8[i] = Encoding.UTF8.GetString(data, pos + 2, len);
                    pos += 2 + len;
                    break;
                }
                case 7:
                    clsNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    pos += 2;
                    break;
                case 9: case 10: case 11:
                    refTag[i] = tag;
                    refCls[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    refNat[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    pos += 4;
                    break;
                case 12:
                    natName[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    natDesc[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                    pos += 4;
                    break;
                case 3: case 4: case 17: case 18:
                    pos += 4;
                    break;
                case 5: case 6:
                    pos += 8;
                    i++;
                    break;
                case 8: case 16: case 19: case 20:
                    pos += 2;
                    break;
                case 15:
                    pos += 3;
                    break;
                default:
                    return;
            }
        }

        // Detect static vs instance usage by scanning method bytecodes
        var staticRefs = new HashSet<int>();
        if (pos + 8 <= data.Length)
        {
            pos += 6; // access, this, super
            int ifCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
            pos += 2 + ifCount * 2;
            if (pos + 2 <= data.Length)
            {
                int fCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                pos += 2;
                for (int f = 0; f < fCount && pos + 8 <= data.Length; f++)
                {
                    int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 6, 2));
                    pos += 8;
                    for (int a = 0; a < ac && pos + 6 <= data.Length; a++)
                    {
                        int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                        pos += 6 + alen;
                    }
                }
            }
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
                        if (anIdx < cpCount && utf8[anIdx] == "Code" && bodyPos + 8 <= data.Length)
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

        for (int i = 1; i < cpCount; i++)
        {
            if (refTag[i] != 9 && refTag[i] != 10 && refTag[i] != 11) continue;
            int ci = refCls[i];
            int ni = refNat[i];
            if (ci <= 0 || ci >= cpCount || ni <= 0 || ni >= cpCount) continue;
            string? owner = clsNameIdx[ci] < cpCount ? utf8[clsNameIdx[ci]] : null;
            string? mName = natName[ni] < cpCount ? utf8[natName[ni]] : null;
            string? mDesc = natDesc[ni] < cpCount ? utf8[natDesc[ni]] : null;
            if (owner == null || mName == null || mDesc == null) continue;
            if (present.Contains(owner) || IsExternalOrRuntimeClass(owner)) continue;

            if (!stubs.TryGetValue(owner, out var spec))
            {
                spec = new StubClassSpec();
                stubs[owner] = spec;
            }
            bool isStatic = staticRefs.Contains(i);
            if (refTag[i] == 9)
            {
                if (!spec.Fields.TryGetValue((mName, mDesc), out bool prev) || isStatic)
                    spec.Fields[(mName, mDesc)] = prev || isStatic;
            }
            else
            {
                if (mName == "<init>") isStatic = false;
                if (!spec.Methods.TryGetValue((mName, mDesc), out bool prev) || isStatic)
                    spec.Methods[(mName, mDesc)] = prev || isStatic;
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
            WriteU16(ms, (ushort)raw.Length);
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
            WriteU16(ms, nIdx);
            return AddCp(ms.ToArray());
        }
        ushort AddMethodRef(ushort clsIdx, string name, string desc)
        {
            ushort nIdx = AddUtf8(name);
            ushort dIdx = AddUtf8(desc);
            using var natMs = new MemoryStream(5);
            natMs.WriteByte(12);
            WriteU16(natMs, nIdx);
            WriteU16(natMs, dIdx);
            ushort natIdx = AddCp(natMs.ToArray());
            using var mrMs = new MemoryStream(5);
            mrMs.WriteByte(10);
            WriteU16(mrMs, clsIdx);
            WriteU16(mrMs, natIdx);
            return AddCp(mrMs.ToArray());
        }

        ushort thisCls = AddClass(internalName);
        ushort objCls = AddClass("java/lang/Object");
        ushort objInitRef = AddMethodRef(objCls, "<init>", "()V");
        ushort codeAttrName = AddUtf8("Code");

        // Ensure all field/method names & descriptors are in CP first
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
        WriteU32(outMs, 0xCAFEBABEu);
        WriteU16(outMs, 0);
        WriteU16(outMs, 49); // Java 5 (no StackMapTable required)
        WriteU16(outMs, (ushort)(cpBytes.Count + 1));
        foreach (var entry in cpBytes) outMs.Write(entry, 0, entry.Length);

        WriteU16(outMs, 0x0021); // ACC_PUBLIC | ACC_SUPER
        WriteU16(outMs, thisCls);
        WriteU16(outMs, objCls);
        WriteU16(outMs, 0); // interfaces

        WriteU16(outMs, (ushort)fieldEntries.Count);
        foreach (var f in fieldEntries)
        {
            WriteU16(outMs, f.Flags);
            WriteU16(outMs, f.NameIdx);
            WriteU16(outMs, f.DescIdx);
            WriteU16(outMs, 0); // attributes
        }

        WriteU16(outMs, (ushort)methodEntries.Count);
        foreach (var m in methodEntries)
        {
            WriteU16(outMs, m.Flags);
            WriteU16(outMs, m.NameIdx);
            WriteU16(outMs, m.DescIdx);
            WriteU16(outMs, 1); // 1 attribute: Code
            WriteU16(outMs, codeAttrName);
            WriteU32(outMs, (uint)(12 + m.Code.Length));
            WriteU16(outMs, m.MaxStack);
            WriteU16(outMs, m.MaxLocals);
            WriteU32(outMs, (uint)m.Code.Length);
            outMs.Write(m.Code, 0, m.Code.Length);
            WriteU16(outMs, 0); // exception_table_length
            WriteU16(outMs, 0); // code attributes_count
        }

        WriteU16(outMs, 0); // class attributes_count
        return outMs.ToArray();
    }
}
