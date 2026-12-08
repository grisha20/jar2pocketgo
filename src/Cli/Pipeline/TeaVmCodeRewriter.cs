using System.Text;
using System.Text.RegularExpressions;

namespace Jar2PocketGo.Pipeline;

internal static class TeaVmCodeRewriter
{
    // TeaVM 0.14.1 C backend emits raw C shifts `(lhs << rhs)` and `(lhs >> rhs)`.
    // On x86_64, CPU shift instructions mask counts by & 31 / & 63, matching JLS §15.19;
    // on ARMv5TE, shift counts >= 32 or < 0 zero the result instead of wrapping.
    private static readonly Regex SafeSmallShiftRx = new(@"^INT32_C\((\d+)\)$", RegexOptions.Compiled);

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
