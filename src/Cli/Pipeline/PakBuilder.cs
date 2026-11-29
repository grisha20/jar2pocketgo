using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace Jar2PocketGo.Pipeline;

public static class PakBuilder
{
    private const uint PakMagic = 0x304B4150u; // "PAK0" LE

    private sealed class PakItem
    {
        public string Path = "";
        public byte[] PathUtf8 = Array.Empty<byte>();
        public ulong Hash;
        public byte[] Data = Array.Empty<byte>();
        public uint PathOffset;
        public uint DataOffset;
    }

    public static ulong Fnv1a64(byte[] bytes)
    {
        ulong h = 0xCBF29CE484222325UL;
        foreach (byte b in bytes)
        {
            h ^= b;
            h *= 0x100000001B3UL;
        }
        return h;
    }

    public static string NormalizeResourcePath(string raw)
    {
        string s = raw.Replace('\\', '/').TrimStart('/');
        while (s.StartsWith("./", StringComparison.Ordinal)) s = s[2..];
        while (s.Contains("//", StringComparison.Ordinal)) s = s.Replace("//", "/", StringComparison.Ordinal);
        return s.TrimEnd('/');
    }

    public static int BuildFromJar(string jarPath, string pakOutPath)
    {
        var items = new List<PakItem>();
        var seen = new HashSet<string>(StringComparer.Ordinal);

        using (var zip = ZipFile.OpenRead(jarPath))
        {
            foreach (var entry in zip.Entries)
            {
                if (string.IsNullOrEmpty(entry.Name)) continue;
                if (entry.FullName.EndsWith(".class", StringComparison.Ordinal)) continue;
                if (entry.FullName.StartsWith("META-INF/", StringComparison.OrdinalIgnoreCase)) continue;

                string norm = NormalizeResourcePath(entry.FullName);
                if (string.IsNullOrEmpty(norm) || !seen.Add(norm)) continue;

                using var es = entry.Open();
                using var ms = new MemoryStream();
                es.CopyTo(ms);
                byte[] utf8 = Encoding.UTF8.GetBytes(norm);
                items.Add(new PakItem
                {
                    Path = norm,
                    PathUtf8 = utf8,
                    Hash = Fnv1a64(utf8),
                    Data = ms.ToArray()
                });
            }
        }

        items.Sort((a, b) =>
        {
            int c = a.Hash.CompareTo(b.Hash);
            if (c != 0) return c;
            c = a.PathUtf8.Length.CompareTo(b.PathUtf8.Length);
            if (c != 0) return c;
            return string.CompareOrdinal(a.Path, b.Path);
        });

        uint tableStart = 16u;
        uint tableSize = (uint)(items.Count * 24);
        uint stringStart = tableStart + tableSize;
        uint stringCursor = stringStart;

        foreach (var it in items)
        {
            it.PathOffset = stringCursor;
            stringCursor += (uint)it.PathUtf8.Length + 1u;
        }

        uint stringPoolSize = stringCursor - stringStart;
        uint alignedPad = (4u - (stringCursor & 3u)) & 3u;
        stringPoolSize += alignedPad;
        uint dataCursor = stringStart + stringPoolSize;

        foreach (var it in items)
        {
            it.DataOffset = dataCursor;
            uint len = (uint)it.Data.Length;
            uint pad = (4u - (len & 3u)) & 3u;
            dataCursor += len + pad;
        }

        Directory.CreateDirectory(Path.GetDirectoryName(pakOutPath)!);
        using var fs = new FileStream(pakOutPath, FileMode.Create, FileAccess.Write);
        using var bw = new BinaryWriter(fs);

        bw.Write(PakMagic);
        bw.Write(1u);
        bw.Write((uint)items.Count);
        bw.Write(stringPoolSize);

        foreach (var it in items)
        {
            bw.Write(it.Hash);
            bw.Write(it.DataOffset);
            bw.Write((uint)it.Data.Length);
            bw.Write(it.PathOffset);
            bw.Write((ushort)it.PathUtf8.Length);
            bw.Write((ushort)0);
        }

        foreach (var it in items)
        {
            bw.Write(it.PathUtf8);
            bw.Write((byte)0);
        }
        for (uint i = 0; i < alignedPad; i++) bw.Write((byte)0);

        foreach (var it in items)
        {
            bw.Write(it.Data);
            uint pad = (4u - ((uint)it.Data.Length & 3u)) & 3u;
            for (uint i = 0; i < pad; i++) bw.Write((byte)0);
        }

        return items.Count;
    }

    public static void ExtractOrGenerateIcon(string jarPath, string? iconPath, string iconOutPath)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(iconOutPath)!);
        if (!string.IsNullOrWhiteSpace(iconPath))
        {
            string norm = NormalizeResourcePath(iconPath);
            using var zip = ZipFile.OpenRead(jarPath);
            var match = zip.Entries.FirstOrDefault(e =>
                NormalizeResourcePath(e.FullName).Equals(norm, StringComparison.Ordinal));
            if (match != null)
            {
                using var es = match.Open();
                using var ms = new MemoryStream();
                es.CopyTo(ms);
                byte[] bytes = ms.ToArray();
                if (IsPng(bytes))
                {
                    File.WriteAllBytes(iconOutPath, bytes);
                    return;
                }
            }
        }
        File.WriteAllBytes(iconOutPath, CreateDefaultIcon32x32Png());
    }

    private static bool IsPng(byte[] b) =>
        b.Length >= 24 && b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47;

    private static byte[] CreateDefaultIcon32x32Png()
    {
        const int w = 32, h = 32;
        byte[] raw = new byte[h * (1 + w * 4)];
        for (int y = 0; y < h; y++)
        {
            int row = y * (1 + w * 4);
            raw[row] = 0;
            for (int x = 0; x < w; x++)
            {
                int p = row + 1 + x * 4;
                bool border = x < 2 || x >= w - 2 || y < 2 || y >= h - 2;
                bool jGlyph = (x >= 18 && x <= 21 && y >= 7 && y <= 22) ||
                              (y >= 21 && y <= 24 && x >= 11 && x <= 20) ||
                              (x >= 10 && x <= 13 && y >= 18 && y <= 22);
                if (border) { raw[p] = 80; raw[p + 1] = 170; raw[p + 2] = 255; raw[p + 3] = 255; }
                else if (jGlyph) { raw[p] = 255; raw[p + 1] = 220; raw[p + 2] = 70; raw[p + 3] = 255; }
                else { raw[p] = 24; raw[p + 1] = 36; raw[p + 2] = 56; raw[p + 3] = 255; }
            }
        }

        using var ms = new MemoryStream();
        ms.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });

        byte[] ihdr = new byte[13];
        BinaryPrimitives.WriteInt32BigEndian(ihdr.AsSpan(0, 4), w);
        BinaryPrimitives.WriteInt32BigEndian(ihdr.AsSpan(4, 4), h);
        ihdr[8] = 8; ihdr[9] = 6; // RGBA8
        WritePngChunk(ms, "IHDR", ihdr);

        using var zms = new MemoryStream();
        zms.WriteByte(0x78);
        zms.WriteByte(0x9C);
        using (var def = new DeflateStream(zms, CompressionLevel.Optimal, leaveOpen: true))
        {
            def.Write(raw, 0, raw.Length);
        }
        uint adler = Adler32(raw);
        byte[] ad = new byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(ad, adler);
        zms.Write(ad);
        WritePngChunk(ms, "IDAT", zms.ToArray());
        WritePngChunk(ms, "IEND", Array.Empty<byte>());
        return ms.ToArray();
    }

    private static void WritePngChunk(Stream s, string type, byte[] data)
    {
        byte[] len = new byte[4];
        BinaryPrimitives.WriteInt32BigEndian(len, data.Length);
        s.Write(len);
        byte[] t = Encoding.ASCII.GetBytes(type);
        s.Write(t);
        s.Write(data);
        uint crc = Crc32(t, data);
        byte[] c = new byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(c, crc);
        s.Write(c);
    }

    private static uint Adler32(byte[] data)
    {
        uint a = 1, b = 0;
        foreach (byte x in data) { a = (a + x) % 65521u; b = (b + a) % 65521u; }
        return (b << 16) | a;
    }

    private static uint Crc32(byte[] a, byte[] b)
    {
        uint crc = 0xFFFFFFFFu;
        foreach (byte x in a) crc = UpdateCrc(crc, x);
        foreach (byte x in b) crc = UpdateCrc(crc, x);
        return ~crc;
    }

    private static uint UpdateCrc(uint crc, byte v)
    {
        crc ^= v;
        for (int i = 0; i < 8; i++)
            crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        return crc;
    }
}
