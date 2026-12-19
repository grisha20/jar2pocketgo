using System.Text;
using System.Text.RegularExpressions;

namespace Jar2PocketGo.Pipeline;

internal static class TeaVmCodeRewriter
{
    // TeaVM 0.14.1 C backend emits raw C shifts `(lhs << rhs)` and `(lhs >> rhs)`.
    // On x86_64, CPU shift instructions mask counts by & 31 / & 63, matching JLS §15.19;
    // on ARMv5TE, shift counts >= 32 or < 0 zero the result instead of wrapping.
    private static readonly Regex SafeSmallShiftRx = new(@"^INT32_C\((\d+)\)$", RegexOptions.Compiled);
    private static readonly Regex SafeNonZeroConstRx = new(@"^(?:INT32_C|INT64_C)\((-?[1-9]\d*)\)$", RegexOptions.Compiled);
    private static readonly Regex TeavmStringLineRx = new(
        @"^([ \t]*)TEAVM_STRING\((\d+),\s*(-?\d+),\s*u""((?:[^""\\]|\\.)*)""\)(.*)$",
        RegexOptions.Compiled);

    // ISO C11 §6.4.3 / Clang forbids \u0000..\u009F (except $ 0x24, @ 0x40, ` 0x60) and surrogates in u"..." literals.
    // Rewrite any TEAVM_STRING(...) containing an illegal UCN to TEAVM_STRING_FROM_CODES(len, hash, 0x...., ..., 0).
    public static void FixTeaVmInvalidUcnStrings(string cOutDir)
    {
        string stringsC = Path.Combine(cOutDir, "strings.c");
        if (!File.Exists(stringsC)) return;

        string raw = File.ReadAllText(stringsC);
        if (!raw.Contains("TEAVM_STRING(", StringComparison.Ordinal) ||
            (!raw.Contains(@"\u", StringComparison.Ordinal) && !raw.Contains(@"\U", StringComparison.Ordinal)))
        {
            return;
        }

        string newline = raw.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
        string[] lines = raw.Replace("\r\n", "\n").Split('\n');
        bool modified = false;

        for (int idx = 0; idx < lines.Length; idx++)
        {
            string line = lines[idx];
            if (!line.Contains("TEAVM_STRING(", StringComparison.Ordinal) ||
                (!line.Contains(@"\u", StringComparison.Ordinal) && !line.Contains(@"\U", StringComparison.Ordinal)))
            {
                continue;
            }

            var m = TeavmStringLineRx.Match(line);
            if (!m.Success) continue;

            string body = m.Groups[4].Value;
            if (!HasIllegalC11Ucn(body)) continue;

            if (!int.TryParse(m.Groups[2].Value, out int expectedLen)) continue;

            if (!TryDecodeC11Literal(body, out var codes) || codes.Count != expectedLen)
            {
                Console.Error.WriteLine($"[teavm-fix] Warning: skipped UCN rewrite in strings.c line {idx + 1} (expected len {expectedLen}, decoded {codes?.Count ?? -1}).");
                continue;
            }

            var sb = new StringBuilder(m.Groups[1].Value.Length + 48 + codes.Count * 8 + m.Groups[5].Value.Length);
            sb.Append(m.Groups[1].Value)
              .Append("TEAVM_STRING_FROM_CODES(")
              .Append(m.Groups[2].Value)
              .Append(", ")
              .Append(m.Groups[3].Value);
            foreach (ushort code in codes)
            {
                sb.Append(", 0x").Append(code.ToString("x4"));
            }
            sb.Append(", 0)").Append(m.Groups[5].Value);
            lines[idx] = sb.ToString();
            modified = true;
        }

        if (modified)
        {
            File.WriteAllText(stringsC, string.Join(newline, lines));
        }
    }

    private static bool IsIllegalC11Ucn(uint cp)
    {
        if (cp < 0x00A0u && cp != 0x0024u && cp != 0x0040u && cp != 0x0060u) return true;
        if (cp >= 0xD800u && cp <= 0xDFFFu) return true;
        return cp > 0x10FFFFu;
    }

    private static bool TryParseHex(string s, int start, int digits, out uint value)
    {
        value = 0;
        if (start + digits > s.Length) return false;
        for (int i = 0; i < digits; i++)
        {
            char c = s[start + i];
            uint d;
            if (c >= '0' && c <= '9') d = (uint)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (uint)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (uint)(c - 'A' + 10);
            else return false;
            value = (value << 4) | d;
        }
        return true;
    }

    private static bool IsOctalDigit(char c) => c >= '0' && c <= '7';

    private static bool IsHexDigit(char c) =>
        (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');

    private static bool HasIllegalC11Ucn(string body)
    {
        for (int i = 0; i < body.Length; i++)
        {
            if (body[i] != '\\') continue;
            if (i + 1 >= body.Length) break;
            char esc = body[i + 1];
            if (esc == 'u' && TryParseHex(body, i + 2, 4, out uint cp4))
            {
                if (IsIllegalC11Ucn(cp4)) return true;
                i += 5;
                continue;
            }
            if (esc == 'U' && TryParseHex(body, i + 2, 8, out uint cp8))
            {
                if (IsIllegalC11Ucn(cp8)) return true;
                i += 9;
                continue;
            }
            i++; // skip escaped character (including '\\')
        }
        return false;
    }

    private static bool TryDecodeC11Literal(string body, out List<ushort> codes)
    {
        codes = new List<ushort>(body.Length);
        for (int i = 0; i < body.Length; i++)
        {
            char c = body[i];
            if (c != '\\')
            {
                codes.Add(c);
                continue;
            }
            if (i + 1 >= body.Length) return false;
            char esc = body[i + 1];
            switch (esc)
            {
                case '\'': codes.Add(0x27); i++; break;
                case '"': codes.Add(0x22); i++; break;
                case '?': codes.Add(0x3F); i++; break;
                case '\\': codes.Add(0x5C); i++; break;
                case 'a': codes.Add(0x07); i++; break;
                case 'b': codes.Add(0x08); i++; break;
                case 'f': codes.Add(0x0C); i++; break;
                case 'n': codes.Add(0x0A); i++; break;
                case 'r': codes.Add(0x0D); i++; break;
                case 't': codes.Add(0x09); i++; break;
                case 'v': codes.Add(0x0B); i++; break;
                case 'u':
                    if (!TryParseHex(body, i + 2, 4, out uint cp4)) return false;
                    codes.Add((ushort)cp4);
                    i += 5;
                    break;
                case 'U':
                    if (!TryParseHex(body, i + 2, 8, out uint cp8)) return false;
                    if (cp8 <= 0xFFFFu)
                    {
                        codes.Add((ushort)cp8);
                    }
                    else
                    {
                        uint v = cp8 - 0x10000u;
                        codes.Add((ushort)(0xD800u + (v >> 10)));
                        codes.Add((ushort)(0xDC00u + (v & 0x3FFu)));
                    }
                    i += 9;
                    break;
                case 'x':
                    int j = i + 2;
                    if (j >= body.Length || !IsHexDigit(body[j])) return false;
                    uint hv = 0;
                    while (j < body.Length && IsHexDigit(body[j]))
                    {
                        char h = body[j++];
                        uint d = (uint)(h <= '9' ? h - '0' : (h >= 'a' ? h - 'a' + 10 : h - 'A' + 10));
                        hv = (hv << 4) | d;
                    }
                    codes.Add((ushort)hv);
                    i = j - 1;
                    break;
                default:
                    if (IsOctalDigit(esc))
                    {
                        uint ov = (uint)(esc - '0');
                        int k = i + 2;
                        for (int n = 1; n < 3 && k < body.Length && IsOctalDigit(body[k]); n++, k++)
                        {
                            ov = (ov << 3) | (uint)(body[k] - '0');
                        }
                        codes.Add((ushort)ov);
                        i = k - 1;
                    }
                    else
                    {
                        codes.Add(esc);
                        i++;
                    }
                    break;
            }
        }
        return true;
    }

    public static void FixTeaVmJavaShiftSemantics(string cOutDir)
    {
        string coreH = Path.Combine(cOutDir, "core.h");
        if (File.Exists(coreH))
        {
            string ctxt = File.ReadAllText(coreH);
            if (!ctxt.Contains("TEAVM_SHL", StringComparison.Ordinal))
            {
                ctxt += """

                    #ifndef TEAVM_SHL
                    static inline int32_t teavm_shl32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a << (b & 31)); }
                    static inline uint32_t teavm_ushl32(uint32_t a, int32_t b) { return a << (b & 31); }
                    static inline int32_t teavm_shr32(int32_t a, int32_t b) { return a >> (b & 31); }
                    static inline uint32_t teavm_ushr32(uint32_t a, int32_t b) { return a >> (b & 31); }
                    static inline int64_t teavm_shl64(int64_t a, int32_t b) { return (int64_t)((uint64_t)a << (b & 63)); }
                    static inline uint64_t teavm_ushl64(uint64_t a, int32_t b) { return a << (b & 63); }
                    static inline int64_t teavm_shr64(int64_t a, int32_t b) { return a >> (b & 63); }
                    static inline uint64_t teavm_ushr64(uint64_t a, int32_t b) { return a >> (b & 63); }
                    #define TEAVM_SHL(a, b) _Generic((a), \
                        int64_t: teavm_shl64, \
                        uint64_t: teavm_ushl64, \
                        uint32_t: teavm_ushl32, \
                        default: teavm_shl32)((a), (int32_t)(b))
                    #define TEAVM_SHR(a, b) _Generic((a), \
                        int64_t: teavm_shr64, \
                        uint64_t: teavm_ushr64, \
                        uint32_t: teavm_ushr32, \
                        default: teavm_shr32)((a), (int32_t)(b))
                    #endif
                    """;
                File.WriteAllText(coreH, ctxt);
            }
        }

        string classesDir = Path.Combine(cOutDir, "classes");
        if (!Directory.Exists(classesDir)) return;
        foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
        {
            string txt = File.ReadAllText(file);
            if (!txt.Contains("<<", StringComparison.Ordinal) && !txt.Contains(">>", StringComparison.Ordinal)) continue;
            string updated = RewriteShiftRange(txt, 0, txt.Length);
            if (!string.Equals(updated, txt, StringComparison.Ordinal))
            {
                File.WriteAllText(file, updated);
            }
        }
    }

    // TeaVM 0.14.1 C backend emits bare C integer `/` and `%` without checking for divisor 0.
    // On x86_64/Linux/ARM, dividing by 0 inside a Java try/catch traps (SIGFPE / 0xC0000094)
    // instead of throwing ArithmeticException. Guard non-constant divisions inside TEAVM_TRY blocks.
    public static void FixTeaVmJavaDivSemantics(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string excC = Path.Combine(runtimeClassesDir, "@uexception@uhandling.c");
        if (!File.Exists(excC)) excC = Path.Combine(runtimeClassesDir, "ExceptionHandling.c");
        string excH = Path.Combine(runtimeClassesDir, "@uexception@uhandling.h");
        if (!File.Exists(excH)) excH = Path.Combine(runtimeClassesDir, "ExceptionHandling.h");

        string arithH = Path.Combine(cOutDir, "classes", "java", "lang", "@uarithmetic@uexception.h");
        string arithHTxt = File.Exists(arithH) ? File.ReadAllText(arithH) : string.Empty;
        bool hasArithCls = arithHTxt.Contains("jl_ArithmeticException_Cls", StringComparison.Ordinal);
        bool hasArithInit = hasArithCls && arithHTxt.Contains("meth_jl_ArithmeticException__init_(", StringComparison.Ordinal);

        if (File.Exists(excC) && File.Exists(excH))
        {
            string ctxt = File.ReadAllText(excC);
            if (!ctxt.Contains("teavm_throwArithmeticException", StringComparison.Ordinal))
            {
                string helper;
                if (hasArithInit)
                {
                    ctxt = "#include \"../../../java/lang/@uarithmetic@uexception.h\"\n" + ctxt;
                    helper = "\nvoid teavm_throwArithmeticException() {\n" +
                             "    void* teavm_tmp_ptr_0;\n" +
                             "    meth_otr_ExceptionHandling_throwException((teavm_tmp_ptr_0 = meth_otr_Allocator_allocate(&jl_ArithmeticException_Cls), meth_jl_ArithmeticException__init_(teavm_tmp_ptr_0), teavm_tmp_ptr_0));\n" +
                             "}\n";
                }
                else if (hasArithCls)
                {
                    ctxt = "#include \"../../../java/lang/@uarithmetic@uexception.h\"\n" + ctxt;
                    helper = "\nvoid teavm_throwArithmeticException() {\n" +
                             "    meth_otr_ExceptionHandling_throwException(meth_otr_Allocator_allocate(&jl_ArithmeticException_Cls));\n" +
                             "}\n";
                }
                else
                {
                    helper = "\nvoid teavm_throwArithmeticException() {\n" +
                             "    teavm_throwNullPointerException();\n" +
                             "}\n";
                }
                File.WriteAllText(excC, ctxt + helper);
            }

            string htxt = File.ReadAllText(excH);
            if (!htxt.Contains("teavm_throwArithmeticException", StringComparison.Ordinal))
            {
                File.WriteAllText(excH, htxt + "\nextern void teavm_throwArithmeticException();\n");
            }
        }

        string coreH = Path.Combine(cOutDir, "core.h");
        if (File.Exists(coreH))
        {
            string ctxt = File.ReadAllText(coreH);
            if (!ctxt.Contains("TEAVM_DIV", StringComparison.Ordinal))
            {
                ctxt += """

                    #ifndef TEAVM_DIV
                    extern void teavm_throwArithmeticException();
                    static inline int32_t teavm_idiv32(int32_t a, int32_t b) {
                        if (b == 0) teavm_throwArithmeticException();
                        if (a == INT32_MIN && b == -1) return INT32_MIN;
                        return a / b;
                    }
                    static inline int32_t teavm_irem32(int32_t a, int32_t b) {
                        if (b == 0) teavm_throwArithmeticException();
                        if (a == INT32_MIN && b == -1) return 0;
                        return a % b;
                    }
                    static inline int64_t teavm_idiv64(int64_t a, int64_t b) {
                        if (b == 0) teavm_throwArithmeticException();
                        if (a == INT64_MIN && b == -1) return INT64_MIN;
                        return a / b;
                    }
                    static inline int64_t teavm_irem64(int64_t a, int64_t b) {
                        if (b == 0) teavm_throwArithmeticException();
                        if (a == INT64_MIN && b == -1) return 0;
                        return a % b;
                    }
                    static inline float teavm_fdiv(float a, float b) { return a / b; }
                    static inline double teavm_ddiv(double a, double b) { return a / b; }
                    #define TEAVM_DIV(a, b) _Generic((a) + (b), \
                        double: teavm_ddiv, \
                        float: teavm_fdiv, \
                        int64_t: teavm_idiv64, \
                        default: teavm_idiv32)((a), (b))
                    #define TEAVM_REM(a, b) _Generic((a) + (b), \
                        int64_t: teavm_irem64, \
                        default: teavm_irem32)((a), (b))
                    #endif
                    """;
                File.WriteAllText(coreH, ctxt);
            }
        }

        string classesDir = Path.Combine(cOutDir, "classes");
        if (!Directory.Exists(classesDir)) return;
        foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
        {
            string txt = File.ReadAllText(file);
            if (!txt.Contains("TEAVM_TRY", StringComparison.Ordinal)) continue;
            if (!txt.Contains(" / ", StringComparison.Ordinal) && !txt.Contains(" % ", StringComparison.Ordinal)) continue;

            var sb = new StringBuilder(txt.Length + 128);
            int pos = 0;
            bool changed = false;
            while (pos < txt.Length)
            {
                int tryIdx = txt.IndexOf("TEAVM_TRY", pos, StringComparison.Ordinal);
                if (tryIdx < 0)
                {
                    sb.Append(txt, pos, txt.Length - pos);
                    break;
                }
                int blockStart = tryIdx + "TEAVM_TRY".Length;
                int catchIdx = txt.IndexOf("TEAVM_CATCH", blockStart, StringComparison.Ordinal);
                if (catchIdx < 0)
                {
                    sb.Append(txt, pos, txt.Length - pos);
                    break;
                }
                sb.Append(txt, pos, blockStart - pos);
                string orig = txt.Substring(blockStart, catchIdx - blockStart);
                string rewritten = RewriteDivRange(txt, blockStart, catchIdx);
                if (!string.Equals(orig, rewritten, StringComparison.Ordinal))
                {
                    changed = true;
                    int firstDiv = Math.Min(
                        rewritten.IndexOf("TEAVM_DIV(", StringComparison.Ordinal) is >= 0 and int fd ? fd : int.MaxValue,
                        rewritten.IndexOf("TEAVM_REM(", StringComparison.Ordinal) is >= 0 and int fr ? fr : int.MaxValue);
                    int firstCs = rewritten.IndexOf("TEAVM_WITH_CALL_SITE_ID(", StringComparison.Ordinal);
                    if (firstCs >= 0 && firstDiv < firstCs)
                    {
                        int idStart = firstCs + "TEAVM_WITH_CALL_SITE_ID(".Length;
                        int idEnd = rewritten.IndexOf(',', idStart);
                        if (idEnd > idStart)
                        {
                            string csId = rewritten.Substring(idStart, idEnd - idStart).Trim();
                            rewritten = "\n        TEAVM_CALL_SITE(" + csId + ");" + rewritten;
                        }
                    }
                }
                sb.Append(rewritten);
                pos = catchIdx;
            }
            if (changed)
            {
                File.WriteAllText(file, sb.ToString());
            }
        }
    }

    private static string RewriteDivRange(string src, int start, int end)
    {
        if (start >= end) return string.Empty;
        ReadOnlySpan<char> span = src.AsSpan(start, end - start);
        if (span.IndexOf(" / ") < 0 && span.IndexOf(" % ") < 0)
        {
            return src.Substring(start, end - start);
        }

        var sb = new StringBuilder(end - start + 64);
        int lastCopy = start;
        for (int i = start; i < end; i++)
        {
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            if (src[i] != '(') continue;

            int closeIdx = FindMatchingParen(src, i, end);
            if (closeIdx < 0) continue;

            int prev = i - 1;
            while (prev >= 0 && char.IsWhiteSpace(src[prev])) prev--;
            bool canWrap = prev < 0 || (!char.IsLetterOrDigit(src[prev]) && src[prev] != '_');

            sb.Append(src, lastCopy, i - lastCopy);
            if (canWrap && TryInspectDivGroup(src, i + 1, closeIdx, out int opIdx, out char op))
            {
                string lhsRaw = src.Substring(i + 1, opIdx - (i + 1));
                string rhsRaw = src.Substring(opIdx + 3, closeIdx - (opIdx + 3));
                string lhs = RewriteDivRange(src, i + 1, opIdx).Trim();
                string rhs = RewriteDivRange(src, opIdx + 3, closeIdx).Trim();
                if (SafeNonZeroConstRx.IsMatch(rhs))
                {
                    if (lhs == lhsRaw.Trim() && rhs == rhsRaw.Trim())
                    {
                        sb.Append(src, i, closeIdx - i + 1);
                    }
                    else
                    {
                        sb.Append('(').Append(lhs).Append(' ').Append(op).Append(' ').Append(rhs).Append(')');
                    }
                }
                else
                {
                    sb.Append(op == '/' ? "(TEAVM_DIV(" : "(TEAVM_REM(")
                      .Append(lhs).Append(", ").Append(rhs).Append("))");
                }
            }
            else
            {
                sb.Append('(').Append(RewriteDivRange(src, i + 1, closeIdx)).Append(')');
            }
            i = closeIdx;
            lastCopy = closeIdx + 1;
        }
        if (lastCopy < end)
        {
            sb.Append(src, lastCopy, end - lastCopy);
        }
        return sb.ToString();
    }

    private static bool TryInspectDivGroup(string src, int start, int end, out int opIdx, out char op)
    {
        int depth = 0;
        for (int i = start; i + 2 < end; i++)
        {
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            char c = src[i];
            if (c == '(' || c == '[' || c == '{') depth++;
            else if (c == ')' || c == ']' || c == '}') depth--;
            else if (depth == 0 && c == ' ' && (src[i + 1] == '/' || src[i + 1] == '%') && src[i + 2] == ' ')
            {
                opIdx = i;
                op = src[i + 1];
                return true;
            }
        }
        opIdx = -1;
        op = '\0';
        return false;
    }

    private static string RewriteShiftRange(string src, int start, int end)
    {
        if (start >= end) return string.Empty;
        ReadOnlySpan<char> span = src.AsSpan(start, end - start);
        if (span.IndexOf("<<") < 0 && span.IndexOf(">>") < 0)
        {
            return src.Substring(start, end - start);
        }

        var sb = new StringBuilder(end - start + 64);
        int lastCopy = start;
        for (int i = start; i < end; i++)
        {
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            if (src[i] != '(') continue;

            int closeIdx = FindMatchingParen(src, i, end);
            if (closeIdx < 0) continue;

            int prev = i - 1;
            while (prev >= 0 && char.IsWhiteSpace(src[prev])) prev--;
            bool canWrap = prev < 0 || (!char.IsLetterOrDigit(src[prev]) && src[prev] != '_');

            sb.Append(src, lastCopy, i - lastCopy);
            if (canWrap && TryInspectShiftGroup(src, i + 1, closeIdx, out int opIdx, out string op))
            {
                string lhsRaw = src.Substring(i + 1, opIdx - (i + 1));
                string rhsRaw = src.Substring(opIdx + 2, closeIdx - (opIdx + 2));
                string lhs = RewriteShiftRange(src, i + 1, opIdx).Trim();
                string rhs = RewriteShiftRange(src, opIdx + 2, closeIdx).Trim();
                var m = SafeSmallShiftRx.Match(rhs);
                if (m.Success && int.TryParse(m.Groups[1].Value, out int sh) && sh >= 0 && sh <= 31)
                {
                    if (lhs == lhsRaw.Trim() && rhs == rhsRaw.Trim())
                    {
                        sb.Append(src, i, closeIdx - i + 1);
                    }
                    else
                    {
                        sb.Append('(').Append(lhs).Append(' ').Append(op).Append(' ').Append(rhs).Append(')');
                    }
                }
                else
                {
                    sb.Append(op == "<<" ? "(TEAVM_SHL(" : "(TEAVM_SHR(")
                      .Append(lhs).Append(", ").Append(rhs).Append("))");
                }
            }
            else
            {
                sb.Append('(').Append(RewriteShiftRange(src, i + 1, closeIdx)).Append(')');
            }
            i = closeIdx;
            lastCopy = closeIdx + 1;
        }
        if (lastCopy < end)
        {
            sb.Append(src, lastCopy, end - lastCopy);
        }
        return sb.ToString();
    }

    private static bool TrySkipLiteralOrComment(string src, int i, int end, out int nextIdx)
    {
        char c = src[i];
        if (c == '"' || c == '\'')
        {
            int j = i + 1;
            while (j < end)
            {
                if (src[j] == '\\') { j += 2; continue; }
                if (src[j] == c) { j++; break; }
                j++;
            }
            nextIdx = Math.Min(j, end);
            return true;
        }
        if (c == '/' && i + 1 < end)
        {
            if (src[i + 1] == '/')
            {
                int j = src.IndexOf('\n', i + 2);
                nextIdx = (j < 0 || j >= end) ? end : j + 1;
                return true;
            }
            if (src[i + 1] == '*')
            {
                int j = src.IndexOf("*/", i + 2, StringComparison.Ordinal);
                nextIdx = (j < 0 || j + 2 > end) ? end : j + 2;
                return true;
            }
        }
        nextIdx = i;
        return false;
    }

    private static int FindMatchingParen(string src, int openIdx, int end)
    {
        int depth = 1;
        for (int i = openIdx + 1; i < end; i++)
        {
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            char c = src[i];
            if (c == '(') depth++;
            else if (c == ')')
            {
                depth--;
                if (depth == 0) return i;
            }
        }
        return -1;
    }

    private static bool TryInspectShiftGroup(string src, int innerStart, int innerEnd, out int opIdx, out string op)
    {
        opIdx = -1;
        op = string.Empty;
        int depth = 0;
        for (int i = innerStart; i < innerEnd; i++)
        {
            if (TrySkipLiteralOrComment(src, i, innerEnd, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            char c = src[i];
            if (c == '(' || c == '[' || c == '{') { depth++; continue; }
            if (c == ')' || c == ']' || c == '}')
            {
                depth--;
                if (depth < 0) return false;
                continue;
            }
            if (depth != 0) continue;

            char next = (i + 1 < innerEnd) ? src[i + 1] : '\0';
            if ((c == '<' && next == '<') || (c == '>' && next == '>'))
            {
                char after = (i + 2 < innerEnd) ? src[i + 2] : '\0';
                if (after == '=') return false;
                if (opIdx >= 0) return false;
                opIdx = i;
                op = (c == '<') ? "<<" : ">>";
                i++;
                continue;
            }
            if (c == ';' || c == ',' || c == '?' || c == ':' || c == '=' ||
                c == '|' || c == '&' || c == '^' || c == '<')
            {
                return false;
            }
            if (c == '>' && (i == innerStart || src[i - 1] != '-'))
            {
                return false;
            }
            if (c == '!' && next == '=')
            {
                return false;
            }
        }
        return opIdx >= 0;
    }

    public static bool CompactCallSitesIfObfuscated(string cOutDir)
    {
        string callsitesC = Path.Combine(cOutDir, "callsites.c");
        if (!File.Exists(callsitesC)) return false;
        string txt = File.ReadAllText(callsitesC).Replace("\r\n", "\n");
        if (txt.Contains("callSiteLocations_teavm_callSites", StringComparison.Ordinal)) return false;

        int arrDecl = txt.IndexOf("\nconst TeaVM_CallSite teavm_callSites[", StringComparison.Ordinal);
        if (arrDecl < 0) return false;
        int braceOpen = txt.IndexOf("= {", arrDecl, StringComparison.Ordinal);
        if (braceOpen < 0) return false;
        int braceClose = txt.IndexOf("\n};", braceOpen, StringComparison.Ordinal);
        if (braceClose < 0) return false;

        var sparse = new List<(int Id, string HandlerExpr)>();
        int idx = 0;
        int pos = braceOpen + 3;
        while (pos < braceClose)
        {
            int nl = txt.IndexOf('\n', pos);
            if (nl < 0 || nl > braceClose) nl = braceClose;
            string line = txt.Substring(pos, nl - pos).Trim();
            pos = nl + 1;
            if (line.Length == 0) continue;
            if (line.Contains(".firstHandler = ", StringComparison.Ordinal))
            {
                int fh = line.IndexOf(".firstHandler = ", StringComparison.Ordinal) + ".firstHandler = ".Length;
                int comma = line.IndexOf(',', fh);
                if (comma > fh)
                {
                    string hExpr = line.Substring(fh, comma - fh).Trim();
                    if (hExpr != "NULL")
                    {
                        sparse.Add((idx, hExpr));
                    }
                }
                idx++;
            }
        }

        var sb = new StringBuilder(txt.Length - (braceClose - arrDecl) + sparse.Count * 96 + 512);
        sb.Append(txt, 0, arrDecl);
        sb.Append("\nstatic const TeaVM_CallSite teavm_empty_callsite = { .firstHandler = NULL, .location = NULL };\n");
        if (sparse.Count > 0)
        {
            sb.Append("typedef struct { int32_t id; const TeaVM_CallSite site; } TeaVM_SparseCallSite;\n");
            sb.Append("static const TeaVM_SparseCallSite teavm_sparse_callsites[] = {\n");
            foreach (var item in sparse)
            {
                sb.Append("    { ").Append(item.Id)
                  .Append(", { .firstHandler = ").Append(item.HandlerExpr)
                  .Append(", .location = NULL } },\n");
            }
            sb.Append("};\n");
            sb.Append(
                "const TeaVM_CallSite* teavm_find_callsite(int32_t id) {\n" +
                "    int32_t lo = 0;\n" +
                "    int32_t hi = (int32_t)(sizeof(teavm_sparse_callsites) / sizeof(teavm_sparse_callsites[0])) - 1;\n" +
                "    while (lo <= hi) {\n" +
                "        int32_t mid = lo + ((hi - lo) >> 1);\n" +
                "        int32_t mid_id = teavm_sparse_callsites[mid].id;\n" +
                "        if (mid_id == id) return &teavm_sparse_callsites[mid].site;\n" +
                "        if (mid_id < id) lo = mid + 1; else hi = mid - 1;\n" +
                "    }\n" +
                "    return &teavm_empty_callsite;\n" +
                "}\n");
        }
        else
        {
            sb.Append(
                "const TeaVM_CallSite* teavm_find_callsite(int32_t id) {\n" +
                "    (void)id;\n" +
                "    return &teavm_empty_callsite;\n" +
                "}\n");
        }
        sb.Append(txt, braceClose + 3, txt.Length - (braceClose + 3));
        File.WriteAllText(callsitesC, sb.ToString());
        return true;
    }

    private static bool IsIdentChar(char c) => char.IsLetterOrDigit(c) || c == '_';

    public static void StripDeadCallSites(string cOutDir)
    {
        string classesDir = Path.Combine(cOutDir, "classes");
        if (!Directory.Exists(classesDir)) return;

        foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
        {
            string txt = File.ReadAllText(file);
            if (!txt.Contains("TEAVM_WITH_CALL_SITE_ID", StringComparison.Ordinal) &&
                !txt.Contains("TEAVM_CALL_SITE(", StringComparison.Ordinal))
                continue;

            txt = txt.Replace("\r\n", "\n");
            var outSb = new StringBuilder(txt.Length);
            int copyFrom = 0;
            int n = txt.Length;
            int braceDepth = 0;
            bool inFunc = false;
            int funcBodyStart = 0;

            for (int i = 0; i < n; i++)
            {
                if (TrySkipLiteralOrComment(txt, i, n, out int skipEnd))
                {
                    i = skipEnd - 1;
                    continue;
                }
                char c = txt[i];
                if (c == '{')
                {
                    if (braceDepth == 0)
                    {
                        int back = i - 1;
                        while (back >= 0 && char.IsWhiteSpace(txt[back])) back--;
                        if (back >= 0 && txt[back] == ')')
                        {
                            inFunc = true;
                            funcBodyStart = i + 1;
                        }
                    }
                    braceDepth++;
                }
                else if (c == '}')
                {
                    braceDepth--;
                    if (braceDepth == 0 && inFunc)
                    {
                        inFunc = false;
                        int funcBodyEnd = i;
                        if (txt.IndexOf("TEAVM_TRY", funcBodyStart, funcBodyEnd - funcBodyStart, StringComparison.Ordinal) < 0 &&
                            (txt.IndexOf("TEAVM_WITH_CALL_SITE_ID", funcBodyStart, funcBodyEnd - funcBodyStart, StringComparison.Ordinal) >= 0 ||
                             txt.IndexOf("TEAVM_CALL_SITE(", funcBodyStart, funcBodyEnd - funcBodyStart, StringComparison.Ordinal) >= 0))
                        {
                            outSb.Append(txt, copyFrom, funcBodyStart - copyFrom);
                            outSb.Append(StripCallSitesInBody(txt, funcBodyStart, funcBodyEnd));
                            copyFrom = funcBodyEnd;
                        }
                    }
                }
            }

            if (copyFrom > 0)
            {
                outSb.Append(txt, copyFrom, n - copyFrom);
                File.WriteAllText(file, outSb.ToString());
            }
        }
    }

    private static int ScanCallSiteMacroArgs(string src, int p, int end, bool stopAtComma)
    {
        int argDepth = 1;
        while (p < end && argDepth > 0)
        {
            if (TrySkipLiteralOrComment(src, p, end, out int skipEnd))
            {
                p = skipEnd;
                continue;
            }
            char pc = src[p];
            if (pc == '(') argDepth++;
            else if (pc == ')') argDepth--;
            else if (stopAtComma && pc == ',' && argDepth == 1) break;
            p++;
        }
        return p;
    }

    private static string StripCallSitesInBody(string src, int start, int end)
    {
        const string withMacro = "TEAVM_WITH_CALL_SITE_ID(";
        const string stmtMacro = "TEAVM_CALL_SITE(";
        var sb = new StringBuilder(end - start);
        var closeDepths = new Stack<int>();
        int parenDepth = 0;

        for (int i = start; i < end; i++)
        {
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                sb.Append(src, i, skipEnd - i);
                i = skipEnd - 1;
                continue;
            }

            char c = src[i];
            if (c == 'T' && (i == start || !IsIdentChar(src[i - 1])))
            {
                if (i + withMacro.Length <= end && string.CompareOrdinal(src, i, withMacro, 0, withMacro.Length) == 0)
                {
                    int p = ScanCallSiteMacroArgs(src, i + withMacro.Length, end, stopAtComma: true);
                    if (p < end && src[p] == ',')
                    {
                        p++;
                        while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
                        closeDepths.Push(parenDepth);
                        sb.Append('(');
                        parenDepth++;
                        i = p - 1;
                        continue;
                    }
                }
                else if (i + stmtMacro.Length <= end && string.CompareOrdinal(src, i, stmtMacro, 0, stmtMacro.Length) == 0)
                {
                    int p = ScanCallSiteMacroArgs(src, i + stmtMacro.Length, end, stopAtComma: false);
                    int after = p;
                    while (after < end && (src[after] == ' ' || src[after] == '\t')) after++;
                    if (after < end && src[after] == ';')
                    {
                        i = after;
                        continue;
                    }
                    sb.Append("(void)0");
                    i = p - 1;
                    continue;
                }
            }

            if (c == '(') parenDepth++;
            else if (c == ')')
            {
                parenDepth--;
                if (closeDepths.Count > 0 && closeDepths.Peek() == parenDepth)
                {
                    closeDepths.Pop();
                }
            }
            sb.Append(c);
        }

        return sb.ToString();
    }
}
