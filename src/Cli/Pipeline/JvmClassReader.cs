using System.Buffers.Binary;
using System.Text;

namespace Jar2PocketGo.Pipeline;

internal static class JvmClassReader
{
    internal sealed class ConstantPool
    {
        public int Count { get; init; }
        public int EndPos { get; init; }
        public byte[] Tags { get; init; } = Array.Empty<byte>();
        public string?[] Utf8 { get; init; } = Array.Empty<string?>();
        public int[] ClsNameIdx { get; init; } = Array.Empty<int>();
        public int[] StrValIdx { get; init; } = Array.Empty<int>();
        public int[] RefCls { get; init; } = Array.Empty<int>();
        public int[] RefNat { get; init; } = Array.Empty<int>();
        public int[] NatNameIdx { get; init; } = Array.Empty<int>();
        public int[] NatDescIdx { get; init; } = Array.Empty<int>();
        public int[] FrefNatPos { get; init; } = Array.Empty<int>();
        public int[]? Utf8EntryPos { get; init; }
        public int[]? Utf8EntryLen { get; init; }

        public string? GetUtf8(int idx) => (idx > 0 && idx < Count) ? Utf8[idx] : null;

        public string? GetClassName(int classIdx) =>
            (classIdx > 0 && classIdx < Count) ? GetUtf8(ClsNameIdx[classIdx]) : null;

        public bool TryGetMemberRef(int cpIdx, out string? owner, out string? name, out string? desc)
        {
            owner = null;
            name = null;
            desc = null;
            if (cpIdx <= 0 || cpIdx >= Count) return false;
            int ci = RefCls[cpIdx];
            int ni = RefNat[cpIdx];
            if (ci <= 0 || ci >= Count || ni <= 0 || ni >= Count) return false;
            owner = GetClassName(ci);
            name = GetUtf8(NatNameIdx[ni]);
            desc = GetUtf8(NatDescIdx[ni]);
            return owner != null && name != null && desc != null;
        }

        public static ConstantPool? TryRead(byte[] data, bool recordUtf8Spans = false)
        {
            if (data.Length < 10 || BinaryPrimitives.ReadUInt32BigEndian(data) != 0xCAFEBABEu)
                return null;

            int cpCount = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(8, 2));
            var tags = new byte[cpCount];
            var utf8 = new string?[cpCount];
            var clsNameIdx = new int[cpCount];
            var strValIdx = new int[cpCount];
            var refCls = new int[cpCount];
            var refNat = new int[cpCount];
            var natNameIdx = new int[cpCount];
            var natDescIdx = new int[cpCount];
            var frefNatPos = new int[cpCount];
            var utf8Pos = recordUtf8Spans ? new int[cpCount] : null;
            var utf8Len = recordUtf8Spans ? new int[cpCount] : null;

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
                        utf8[i] = Encoding.UTF8.GetString(data, pos + 2, len);
                        if (recordUtf8Spans)
                        {
                            utf8Pos![i] = entryStart;
                            utf8Len![i] = 3 + len;
                        }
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
                    case 9:
                    case 10:
                    case 11:
                        refCls[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                        refNat[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                        if (tag == 9) frefNatPos[i] = pos + 2;
                        pos += 4;
                        break;
                    case 12:
                        natNameIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
                        natDescIdx[i] = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 2, 2));
                        pos += 4;
                        break;
                    case 3:
                    case 4:
                    case 17:
                    case 18:
                        pos += 4;
                        break;
                    case 5:
                    case 6:
                        pos += 8;
                        i++;
                        break;
                    case 16:
                    case 19:
                    case 20:
                        pos += 2;
                        break;
                    case 15:
                        pos += 3;
                        break;
                    default:
                        return null;
                }
            }

            return new ConstantPool
            {
                Count = cpCount,
                EndPos = pos,
                Tags = tags,
                Utf8 = utf8,
                ClsNameIdx = clsNameIdx,
                StrValIdx = strValIdx,
                RefCls = refCls,
                RefNat = refNat,
                NatNameIdx = natNameIdx,
                NatDescIdx = natDescIdx,
                FrefNatPos = frefNatPos,
                Utf8EntryPos = utf8Pos,
                Utf8EntryLen = utf8Len
            };
        }
    }

    public static void SkipAttributes(byte[] data, ref int pos, int attrCount)
    {
        for (int a = 0; a < attrCount && pos + 6 <= data.Length; a++)
        {
            int alen = (int)BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(pos + 2, 4));
            pos += 6 + alen;
        }
    }

    public static void SkipMemberTable(byte[] data, ref int pos)
    {
        if (pos + 2 > data.Length) return;
        int count = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos, 2));
        pos += 2;
        for (int i = 0; i < count && pos + 8 <= data.Length; i++)
        {
            int ac = BinaryPrimitives.ReadUInt16BigEndian(data.AsSpan(pos + 6, 2));
            pos += 8;
            SkipAttributes(data, ref pos, ac);
        }
    }

    public static void WriteU16(Stream s, ushort val)
    {
        s.WriteByte((byte)(val >> 8));
        s.WriteByte((byte)(val & 0xFF));
    }

    public static void WriteU32(Stream s, uint val)
    {
        s.WriteByte((byte)(val >> 24));
        s.WriteByte((byte)((val >> 16) & 0xFF));
        s.WriteByte((byte)((val >> 8) & 0xFF));
        s.WriteByte((byte)(val & 0xFF));
    }
}
