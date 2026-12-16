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

        // Pass 1b: disambiguate JVM fields overloaded by type or shadowing ancestors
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

        // Pass 2: rewrite overloaded fields + Class/ClassLoader/Timer calls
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
        JarStubSynthesizer.SynthesizeMissingStubClasses(classEntries, superOf.Keys, outZip);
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
        var cp = JvmClassReader.ConstantPool.TryRead(data);
        if (cp == null) return null;

        int pos = cp.EndPos;
        if (pos + 8 > data.Length) return null;
        ushort accessFlags = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        int thisIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
        int superIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 4, 2));
        string? thisName = cp.GetClassName(thisIdx);
        if (string.IsNullOrEmpty(thisName)) return null;
        string? superName = cp.GetClassName(superIdx);

        var stringLiterals = new List<string>();
        bool callsForName = false;
        for (int i = 1; i < cp.Count; i++)
        {
            if (cp.StrValIdx[i] > 0)
            {
                string? lit = cp.GetUtf8(cp.StrValIdx[i]);
                if (lit != null) stringLiterals.Add(lit);
            }
            else if (cp.Tags[i] == 10 &&
                     cp.TryGetMemberRef(i, out string? cName, out string? mName, out string? mDesc) &&
                     cName == "java/lang/Class" && mName == "forName" && mDesc == "(Ljava/lang/String;)Ljava/lang/Class;")
            {
                callsForName = true;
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
            string? iname = cp.GetClassName(ii);
            if (!string.IsNullOrEmpty(iname)) ifaces.Add(iname);
        }

        if (p + 2 > data.Length) return null;
        int fieldCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
        p += 2;
        var fields = new List<(string, string)>(fieldCount);
        for (int i = 0; i < fieldCount && p + 8 <= data.Length; i++)
        {
            string? fn = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2)));
            string? fd = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2)));
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
            p += 8;
            if (fn != null && fd != null) fields.Add((fn, fd));
            JvmClassReader.SkipAttributes(data, ref p, ac);
        }

        bool hasPublicDefaultCtor = false;
        if (p + 2 <= data.Length)
        {
            int methodCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
            p += 2;
            for (int i = 0; i < methodCount && p + 8 <= data.Length; i++)
            {
                ushort mFlags = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
                string? mn = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2)));
                string? md = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2)));
                int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
                p += 8;
                if ((mFlags & 0x0001) != 0 && mn == "<init>" && md == "()V")
                    hasPublicDefaultCtor = true;
                JvmClassReader.SkipAttributes(data, ref p, ac);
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
        var cp = JvmClassReader.ConstantPool.TryRead(data, recordUtf8Spans: true);
        if (cp == null) return data;

        int cpCount = cp.Count;
        int cpEnd = cp.EndPos;
        var utf8Rewrites = new List<(int Start, int OldLen, string NewVal)>();
        for (int i = 1; i < cpCount; i++)
        {
            if (cp.Tags[i] != 1) continue;
            string? s = cp.Utf8[i];
            if (s == null) continue;
            string rw = RewriteTimerUtf8(s);
            if (!ReferenceEquals(rw, s))
            {
                utf8Rewrites.Add((cp.Utf8EntryPos![i], cp.Utf8EntryLen![i], rw));
            }
        }

        int thisIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(cpEnd + 2, 2));
        string? thisClass = cp.GetClassName(thisIdx);

        var oldClassMrefs = new HashSet<int>();
        var oldLoaderMrefs = new HashSet<int>();
        var oldForNameMrefs = new HashSet<int>();
        var oldNewInstanceMrefs = new HashSet<int>();
        var oldTimeMrefs = new HashSet<int>();
        var fieldRefPatches = new List<(int NatPos, string NewName, ushort OldDescIdx)>();

        for (int i = 1; i < cpCount; i++)
        {
            byte tag = cp.Tags[i];
            if (tag == 10)
            {
                if (!cp.TryGetMemberRef(i, out string? cName, out string? mName, out string? mDesc)) continue;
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
                else if (cName == "java/lang/System" && mName == "currentTimeMillis" && mDesc == "()J")
                {
                    oldTimeMrefs.Add(i);
                }
            }
            else if (tag == 9 && fieldRenames.Count > 0)
            {
                if (!cp.TryGetMemberRef(i, out string? owner, out string? fName, out string? fDesc)) continue;
                string? renamed = ResolveFieldRename(owner, fName!, fDesc!, fieldRenames, declaredFields, superOf, ifacesOf);
                if (renamed != null)
                {
                    fieldRefPatches.Add((cp.FrefNatPos[i], renamed, (ushort)cp.NatDescIdx[cp.RefNat[i]]));
                }
            }
        }

        int p = cpEnd + 6;
        int ifaces = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
        p += 2 + ifaces * 2;
        var fieldDeclPatches = new List<(int NamePos, string NewName)>();
        if (thisClass != null && fieldRenames.Count > 0)
        {
            int fc = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p, 2));
            p += 2;
            for (int i = 0; i < fc; i++)
            {
                string? fn = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 2, 2)));
                string? fd = cp.GetUtf8(BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 4, 2)));
                int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(p + 6, 2));
                if (fn != null && fd != null && fieldRenames.TryGetValue((thisClass, fn, fd), out var newName))
                {
                    fieldDeclPatches.Add((p + 2, newName));
                }
                p += 8;
                JvmClassReader.SkipAttributes(data, ref p, ac);
            }
        }
        else
        {
            JvmClassReader.SkipMemberTable(data, ref p);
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
            JvmClassReader.WriteU16(extraCp, (ushort)b.Length);
            extraCp.Write(b);
            ushort idx = (ushort)nextIdx++;
            addedUtf8[s] = idx;
            return idx;
        }
        ushort AddU2Tag(byte tag, ushort a)
        {
            extraCp.WriteByte(tag);
            JvmClassReader.WriteU16(extraCp, a);
            return (ushort)nextIdx++;
        }
        ushort AddNat(ushort nameIdx, ushort descIdx)
        {
            if (addedNat.TryGetValue((nameIdx, descIdx), out var existing)) return existing;
            extraCp.WriteByte(12);
            JvmClassReader.WriteU16(extraCp, nameIdx);
            JvmClassReader.WriteU16(extraCp, descIdx);
            ushort idx = (ushort)nextIdx++;
            addedNat[(nameIdx, descIdx)] = idx;
            return idx;
        }
        ushort AddU4Tag(byte tag, ushort a, ushort b)
        {
            extraCp.WriteByte(tag);
            JvmClassReader.WriteU16(extraCp, a);
            JvmClassReader.WriteU16(extraCp, b);
            return (ushort)nextIdx++;
        }

        foreach (var (namePos, newName) in fieldDeclPatches)
        {
            BinaryPrimitives.WriteUInt16BigEndian(mutable.AsSpan(namePos, 2), AddUtf8(newName));
        }
        foreach (var (natPos, newName, oldDescIdx) in fieldRefPatches)
        {
            ushort newNatIdx = AddNat(AddUtf8(newName), oldDescIdx);
            BinaryPrimitives.WriteUInt16BigEndian(mutable.AsSpan(natPos, 2), newNatIdx);
        }

        ushort newClassMref = 0, newLoaderMref = 0, newForNameMref = 0, newNewInstanceMref = 0, newTimeMref = 0;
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
        if (oldTimeMrefs.Count > 0)
        {
            ushort rtClassIdx = AddU2Tag(7, AddUtf8("jar2pocketgo/MidpRuntime"));
            ushort tmName = AddUtf8("coopCurrentTimeMillis");
            ushort tmDesc = AddUtf8("()J");
            newTimeMref = AddU4Tag(10, rtClassIdx, AddNat(tmName, tmDesc));
        }

        int mp = methodsStart;
        bool patchedBranch = RewriteMethods(
            mutable, ref mp, cp, oldClassMrefs, newClassMref, oldLoaderMrefs, newLoaderMref,
            oldForNameMrefs, newForNameMref, oldNewInstanceMrefs, newNewInstanceMref,
            oldTimeMrefs, newTimeMref, ref rewrittenCount);

        if (extraCp.Length == 0 && utf8Rewrites.Count == 0 && !patchedBranch &&
            fieldRefPatches.Count == 0 && fieldDeclPatches.Count == 0)
            return data;

        using var outMs = new MemoryStream(mutable.Length + (int)extraCp.Length + 64);
        outMs.Write(mutable, 0, 8);
        JvmClassReader.WriteU16(outMs, (ushort)nextIdx);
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
                JvmClassReader.WriteU16(outMs, (ushort)nb.Length);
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

    private static bool RewriteMethods(byte[] data, ref int pos, JvmClassReader.ConstantPool cp,
                                       HashSet<int> oldCls, ushort newCls,
                                       HashSet<int> oldLdr, ushort newLdr,
                                       HashSet<int> oldForName, ushort newForName,
                                       HashSet<int> oldNewInst, ushort newNewInst,
                                       HashSet<int> oldTime, ushort newTime,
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
                if (cp.GetUtf8(nameIdx) == "Code" && bodyPos + 8 <= data.Length)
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
                            ushort replacement = 0;
                            if (oldCls.Contains(targetIdx) && newCls != 0) replacement = newCls;
                            else if (oldLdr.Contains(targetIdx) && newLdr != 0) replacement = newLdr;
                            else if (oldNewInst.Contains(targetIdx) && newNewInst != 0) replacement = newNewInst;
                            if (replacement != 0)
                            {
                                data[codeStart + pc] = 0xB8; // invokestatic
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), replacement);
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
                            else if (oldTime.Contains(targetIdx) && newTime != 0)
                            {
                                BinaryPrimitives.WriteUInt16BigEndian(data.AsSpan(codeStart + pc + 1, 2), newTime);
                                patchedAny = true;
                            }
                        }
                        else if ((op == 0xC6 || op == 0xC7) && pc + 2 < codeLen)
                        {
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
}
