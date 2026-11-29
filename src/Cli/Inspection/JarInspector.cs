using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;

namespace Jar2PocketGo.Inspection;

public sealed record JarInspectionResult(
    string MidletName,
    string MidletClass,
    string? IconPath,
    Dictionary<string, string> AppProperties,
    int ClassCount,
    int ResourceCount,
    int MinClassMajor,
    int MaxClassMajor,
    int JsrRetCount,
    int GetResourceCallSites,
    HashSet<string> DetectedApis,
    string SuggestedResolution,
    bool Requires3D,
    string Verdict);

public static class JarInspector
{
    public static JarInspectionResult Inspect(string jarPath, string? jadPath = null)
    {
        if (!File.Exists(jarPath))
            throw new FileNotFoundException("JAR not found", jarPath);

        var props = new Dictionary<string, string>(StringComparer.Ordinal);
        using var zip = ZipFile.OpenRead(jarPath);

        var manifestEntry = zip.GetEntry("META-INF/MANIFEST.MF");
        if (manifestEntry != null)
        {
            using var s = manifestEntry.Open();
            using var r = new StreamReader(s, Encoding.UTF8);
            ParseManifest(r.ReadToEnd(), props);
        }

        if (!string.IsNullOrEmpty(jadPath) && File.Exists(jadPath))
        {
            ParseManifest(File.ReadAllText(jadPath, Encoding.UTF8), props);
        }

        string midletName = props.TryGetValue("MIDlet-Name", out var mn) ? mn : Path.GetFileNameWithoutExtension(jarPath);
        string midletClass = "";
        string? iconPath = props.TryGetValue("MIDlet-Icon", out var ic) ? ic.Trim() : null;

        if (props.TryGetValue("MIDlet-1", out var m1))
        {
            var parts = m1.Split(',');
            if (parts.Length >= 1 && string.IsNullOrWhiteSpace(midletName)) midletName = parts[0].Trim();
            if (parts.Length >= 2 && string.IsNullOrWhiteSpace(iconPath))
            {
                var pIcon = parts[1].Trim();
                if (!string.IsNullOrEmpty(pIcon)) iconPath = pIcon;
            }
            if (parts.Length >= 3) midletClass = parts[2].Trim();
        }

        var apis = new HashSet<string>(StringComparer.Ordinal);
        int classCount = 0, resCount = 0;
        int minMajor = int.MaxValue, maxMajor = 0;
        int jsrRetCount = 0, getResCalls = 0;

        foreach (var entry in zip.Entries)
        {
            if (string.IsNullOrEmpty(entry.Name)) continue;
            if (entry.FullName.EndsWith(".class", StringComparison.Ordinal))
            {
                classCount++;
                using var es = entry.Open();
                using var ms = new MemoryStream();
                es.CopyTo(ms);
                ScanClassFile(ms.ToArray(), apis, ref minMajor, ref maxMajor, ref jsrRetCount, ref getResCalls);
            }
            else if (!entry.FullName.StartsWith("META-INF/", StringComparison.OrdinalIgnoreCase))
            {
                resCount++;
            }
        }

        if (minMajor == int.MaxValue) minMajor = 0;
        bool req3d = apis.Contains("M3G (JSR-184)") || apis.Contains("Mascot Capsule v3");
        string res = GuessResolution(jarPath, props);
        string verdict = string.IsNullOrEmpty(midletClass)
            ? "WARN: MIDlet-1 main class missing"
            : (req3d ? "READY (2D + 3D module)" : "READY (2D runtime)");

        return new JarInspectionResult(
            midletName, midletClass, iconPath, props,
            classCount, resCount, minMajor, maxMajor,
            jsrRetCount, getResCalls, apis, res, req3d, verdict);
    }

    private static void ParseManifest(string text, Dictionary<string, string> props)
    {
        var lines = text.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
        var unfolded = new List<string>();
        foreach (var raw in lines)
        {
            if (raw.StartsWith(" ") && unfolded.Count > 0)
            {
                unfolded[^1] += raw.Substring(1);
            }
            else if (!string.IsNullOrWhiteSpace(raw))
            {
                unfolded.Add(raw);
            }
        }
        foreach (var line in unfolded)
        {
            int colon = line.IndexOf(':');
            if (colon <= 0) continue;
            var k = line.Substring(0, colon).Trim();
            var v = line.Substring(colon + 1).Trim();
            props[k] = v;
        }
    }

    private static string GuessResolution(string jarPath, Dictionary<string, string> props)
    {
        foreach (var kv in props)
        {
            if (kv.Key.Contains("Screen", StringComparison.OrdinalIgnoreCase) ||
                kv.Key.Contains("Nokia-MIDlet-Original-Display-Size", StringComparison.OrdinalIgnoreCase))
            {
                var m = Regex.Match(kv.Value, @"(\d{2,3})\s*[xX,]\s*(\d{2,3})");
                if (m.Success) return $"{m.Groups[1].Value}x{m.Groups[2].Value}";
            }
        }
        var fnameMatch = Regex.Match(Path.GetFileName(jarPath), @"(\d{3})[xX](\d{3})");
        if (fnameMatch.Success) return $"{fnameMatch.Groups[1].Value}x{fnameMatch.Groups[2].Value}";
        return "240x320";
    }

    private static void ScanClassFile(byte[] data, HashSet<string> apis,
                                      ref int minMajor, ref int maxMajor,
                                      ref int jsrRetCount, ref int getResCalls)
    {
        if (data.Length < 10 || BinaryPrimitives.ReadUInt32BigEndian(data) != 0xCAFEBABEu)
            return;

        int major = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(6, 2));
        if (major < minMajor) minMajor = major;
        if (major > maxMajor) maxMajor = major;

        int cpCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(8, 2));
        int pos = 10;
        var utf8 = new string?[cpCount];

        for (int i = 1; i < cpCount && pos < data.Length; i++)
        {
            byte tag = data[pos++];
            switch (tag)
            {
                case 1: // Utf8
                    if (pos + 2 > data.Length) return;
                    int len = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                    pos += 2;
                    if (pos + len > data.Length) return;
                    string s = Encoding.UTF8.GetString(data, pos, len);
                    utf8[i] = s;
                    ClassifySymbol(s, apis);
                    if (s == "getResourceAsStream") getResCalls++;
                    pos += len;
                    break;
                case 3: case 4: case 9: case 10: case 11: case 12: case 17: case 18:
                    pos += 4;
                    break;
                case 5: case 6:
                    pos += 8;
                    i++; // 8-byte constants occupy two slots
                    break;
                case 7: case 8: case 16: case 19: case 20:
                    pos += 2;
                    break;
                case 15:
                    pos += 3;
                    break;
                default:
                    return;
            }
        }

        // Fast scan of Code attributes for jsr (0xA8), ret (0xA9), jsr_w (0xC9)
        if (pos + 6 > data.Length) return;
        pos += 6; // access_flags, this_class, super_class
        if (pos + 2 > data.Length) return;
        int ifaces = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2 + ifaces * 2;

        if (!SkipMembers(data, ref pos)) return; // fields
        ScanMethodsForJsr(data, ref pos, utf8, ref jsrRetCount);
    }

    private static bool SkipMembers(byte[] data, ref int pos)
    {
        if (pos + 2 > data.Length) return false;
        int count = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2;
        for (int i = 0; i < count; i++)
        {
            if (pos + 8 > data.Length) return false;
            pos += 6;
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
            pos += 2;
            for (int a = 0; a < ac; a++)
            {
                if (pos + 6 > data.Length) return false;
                int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                pos += 6 + alen;
            }
        }
        return true;
    }

    private static void ScanMethodsForJsr(byte[] data, ref int pos, string?[] utf8, ref int jsrRetCount)
    {
        if (pos + 2 > data.Length) return;
        int count = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2;
        for (int i = 0; i < count; i++)
        {
            if (pos + 8 > data.Length) return;
            pos += 6;
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
            pos += 2;
            for (int a = 0; a < ac; a++)
            {
                if (pos + 6 > data.Length) return;
                int nameIdx = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
                int bodyPos = pos + 6;
                if (nameIdx < utf8.Length && utf8[nameIdx] == "Code" && bodyPos + 8 <= data.Length)
                {
                    int codeLen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(bodyPos + 4, 4));
                    int codeStart = bodyPos + 8;
                    if (codeStart + codeLen <= data.Length)
                    {
                        CountJsrOpcodes(data, codeStart, codeLen, ref jsrRetCount);
                    }
                }
                pos = bodyPos + alen;
            }
        }
    }

    private static void CountJsrOpcodes(byte[] code, int start, int len, ref int jsrRetCount)
    {
        int pc = 0;
        while (pc < len)
        {
            byte op = code[start + pc];
            if (op == 0xA8 || op == 0xA9 || op == 0xC9) jsrRetCount++;
            int step = JvmOpcodeLength(code, start, pc);
            if (step <= 0) break;
            pc += step;
        }
    }

    public static int JvmOpcodeLength(byte[] code, int start, int pc)
    {
        byte op = code[start + pc];
        switch (op)
        {
            case 0xAA: // tableswitch
            {
                int pad = (4 - ((pc + 1) & 3)) & 3;
                int p = start + pc + 1 + pad;
                if (p + 12 > code.Length) return 1;
                int lo = BinaryPrimitives.ReadInt32BigEndian(code.AsSpan(p + 4, 4));
                int hi = BinaryPrimitives.ReadInt32BigEndian(code.AsSpan(p + 8, 4));
                int n = hi - lo + 1;
                return 1 + pad + 12 + Math.Max(0, n) * 4;
            }
            case 0xAB: // lookupswitch
            {
                int pad = (4 - ((pc + 1) & 3)) & 3;
                int p = start + pc + 1 + pad;
                if (p + 8 > code.Length) return 1;
                int npairs = BinaryPrimitives.ReadInt32BigEndian(code.AsSpan(p + 4, 4));
                return 1 + pad + 8 + Math.Max(0, npairs) * 8;
            }
            case 0xC4: // wide
                return (start + pc + 1 < code.Length && code[start + pc + 1] == 0x84) ? 6 : 4;
            case 0x10: case 0x12: case 0x15: case 0x16: case 0x17: case 0x18: case 0x19:
            case 0x36: case 0x37: case 0x38: case 0x39: case 0x3A: case 0xA9: case 0xBC:
                return 2;
            case 0x11: case 0x13: case 0x14: case 0x84: case 0x99: case 0x9A: case 0x9B:
            case 0x9C: case 0x9D: case 0x9E: case 0x9F: case 0xA0: case 0xA1: case 0xA2:
            case 0xA3: case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xA8:
            case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: case 0xB8:
            case 0xBB: case 0xBD: case 0xC0: case 0xC1: case 0xC6: case 0xC7:
                return 3;
            case 0xC5: // multianewarray
                return 4;
            case 0xB9: case 0xBA: case 0xC8: case 0xC9:
                return 5;
            default:
                return 1;
        }
    }

    private static void ClassifySymbol(string s, HashSet<string> apis)
    {
        if (s.StartsWith("javax/microedition/lcdui/game/", StringComparison.Ordinal)) apis.Add("MIDP 2.0 Game");
        else if (s.StartsWith("javax/microedition/lcdui/", StringComparison.Ordinal)) apis.Add("MIDP LCDUI");
        else if (s.StartsWith("javax/microedition/rms/", StringComparison.Ordinal)) apis.Add("RMS");
        else if (s.StartsWith("javax/microedition/media/", StringComparison.Ordinal)) apis.Add("MMAPI Audio");
        else if (s.StartsWith("javax/microedition/m3g/", StringComparison.Ordinal)) apis.Add("M3G (JSR-184)");
        else if (s.StartsWith("com/mascotcapsule/micro3d/v3/", StringComparison.Ordinal)) apis.Add("Mascot Capsule v3");
        else if (s.StartsWith("com/nokia/mid/", StringComparison.Ordinal)) apis.Add("Nokia UI");
        else if (s.StartsWith("com/siemens/mp/", StringComparison.Ordinal)) apis.Add("Siemens");
        else if (s.StartsWith("com/samsung/util/", StringComparison.Ordinal)) apis.Add("Samsung");
        else if (s.StartsWith("com/motorola/", StringComparison.Ordinal)) apis.Add("Motorola");
    }
}
