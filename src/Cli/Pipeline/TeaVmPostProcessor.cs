using System.Text.RegularExpressions;

namespace Jar2PocketGo.Pipeline;

internal static class TeaVmPostProcessor
{
    public static void Process(string cOutDir)
    {
        PatchRuntimeSupportFiles(cOutDir);
        TeaVmCodeRewriter.FixTeaVmInvalidUcnStrings(cOutDir);
        TeaVmCodeRewriter.StripDeadCallSites(cOutDir);
        FixTeaVmSleepPtrBug(cOutDir);
        FixTeaVmMonitorGcBug(cOutDir);
        FixTeaVmGcFixHeapBug(cOutDir);
        InstrumentTeaVmGcProfiler(cOutDir);
        HookNativeImageGc(cOutDir);
        FixTeaVmVolatileSpillPtrBug(cOutDir);
        FixTeaVmArm32AlignmentBug(cOutDir);
        TeaVmCodeRewriter.FixTeaVmJavaShiftSemantics(cOutDir);
        TeaVmCodeRewriter.FixTeaVmJavaDivSemantics(cOutDir);
    }

    private static void PatchRuntimeSupportFiles(string cOutDir)
    {
        string allC = Path.Combine(cOutDir, "all.c");
        if (File.Exists(allC))
        {
            string txt = File.ReadAllText(allC);
            txt = txt.Replace("#define _XOPEN_SOURCE\r\n", "#define _XOPEN_SOURCE 700\r\n")
                     .Replace("#define _XOPEN_SOURCE\n", "#define _XOPEN_SOURCE 700\n");
            File.WriteAllText(allC, txt);
        }

        string defsH = Path.Combine(cOutDir, "definitions.h");
        if (File.Exists(defsH))
        {
            string txt = File.ReadAllText(defsH);
            txt = txt.Replace(
                "#ifdef __GNUC__\r\n    #undef TEAVM_UNIX\r\n    #define TEAVM_UNIX 1\r\n    #include <stdalign.h>\r\n#endif",
                "#if defined(_WIN32)\r\n    #undef TEAVM_WINDOWS\r\n    #define TEAVM_WINDOWS 1\r\n    #undef TEAVM_UNIX\r\n    #define TEAVM_UNIX 0\r\n    #include <stdalign.h>\r\n#elif defined(__GNUC__)\r\n    #undef TEAVM_UNIX\r\n    #define TEAVM_UNIX 1\r\n    #include <stdalign.h>\r\n#endif");
            txt = txt.Replace(
                "#ifdef __GNUC__\n    #undef TEAVM_UNIX\n    #define TEAVM_UNIX 1\n    #include <stdalign.h>\n#endif",
                "#if defined(_WIN32)\n    #undef TEAVM_WINDOWS\n    #define TEAVM_WINDOWS 1\n    #undef TEAVM_UNIX\n    #define TEAVM_UNIX 0\n    #include <stdalign.h>\n#elif defined(__GNUC__)\n    #undef TEAVM_UNIX\n    #define TEAVM_UNIX 1\n    #include <stdalign.h>\n#endif");
            File.WriteAllText(defsH, txt);
        }

        string excH = Path.Combine(cOutDir, "exceptions.h");
        if (File.Exists(excH))
        {
            string txt = File.ReadAllText(excH);
            txt = txt.Replace("#if TEAVM_WINDOWS\r\n        #define TEAVM_UNREACHABLE __assume(0);",
                              "#if TEAVM_WINDOWS && !defined(__GNUC__) && !defined(__clang__)\r\n        #define TEAVM_UNREACHABLE __assume(0);")
                     .Replace("#if TEAVM_WINDOWS\n        #define TEAVM_UNREACHABLE __assume(0);",
                              "#if TEAVM_WINDOWS && !defined(__GNUC__) && !defined(__clang__)\n        #define TEAVM_UNREACHABLE __assume(0);")
                     .Replace("#if TEAVM_UNIX\r\n        #define TEAVM_UNREACHABLE __builtin_unreachable();",
                              "#if TEAVM_UNIX || defined(__GNUC__) || defined(__clang__)\r\n        #define TEAVM_UNREACHABLE __builtin_unreachable();")
                     .Replace("#if TEAVM_UNIX\n        #define TEAVM_UNREACHABLE __builtin_unreachable();",
                              "#if TEAVM_UNIX || defined(__GNUC__) || defined(__clang__)\n        #define TEAVM_UNREACHABLE __builtin_unreachable();");
            File.WriteAllText(excH, txt);
        }

        // UTF-16 <-> UTF-8 uchar.h safe across Windows and Miyoo uClibc (avoids header self-shadowing)
        File.WriteAllText(Path.Combine(cOutDir, "uchar.h"), """
            #pragma once
            #include <stdint.h>
            #include <stddef.h>
            #include <wchar.h>
            typedef uint16_t char16_t;
            typedef uint32_t char32_t;
            static inline size_t c16rtomb(char *s, char16_t c16, mbstate_t *ps) {
                (void)ps;
                if (c16 < 0x80u) {
                    if (s) s[0] = (char)c16;
                    return 1;
                } else if (c16 < 0x800u) {
                    if (s) { s[0] = (char)(0xC0u | (c16 >> 6)); s[1] = (char)(0x80u | (c16 & 0x3Fu)); }
                    return 2;
                } else {
                    if (s) {
                        s[0] = (char)(0xE0u | (c16 >> 12));
                        s[1] = (char)(0x80u | ((c16 >> 6) & 0x3Fu));
                        s[2] = (char)(0x80u | (c16 & 0x3Fu));
                    }
                    return 3;
                }
            }
            static inline size_t mbrtoc16(char16_t *pc16, const char *s, size_t n, mbstate_t *ps) {
                (void)ps;
                if (!s || n == 0) return 0;
                uint8_t c0 = (uint8_t)s[0];
                if (c0 < 0x80u) {
                    if (pc16) *pc16 = c0;
                    return c0 ? 1 : 0;
                } else if ((c0 & 0xE0u) == 0xC0u && n >= 2) {
                    if (pc16) *pc16 = (char16_t)(((c0 & 0x1Fu) << 6) | ((uint8_t)s[1] & 0x3Fu));
                    return 2;
                } else if ((c0 & 0xF0u) == 0xE0u && n >= 3) {
                    if (pc16) *pc16 = (char16_t)(((c0 & 0x0Fu) << 12) | (((uint8_t)s[1] & 0x3Fu) << 6) | ((uint8_t)s[2] & 0x3Fu));
                    return 3;
                }
                if (pc16) *pc16 = c0;
                return 1;
            }
            """);

        // Replace SIGRTMIN/timer_create on Linux with SDL-safe nanosleep
        string fiberC = Path.Combine(cOutDir, "fiber.c");
        if (File.Exists(fiberC))
        {
            File.WriteAllText(fiberC, """
                #include "fiber.h"
                #include "definitions.h"
                #include <stddef.h>
                #include <time.h>

                #if TEAVM_WINDOWS
                    #include <Windows.h>
                    #include <synchapi.h>
                    static HANDLE teavm_queueTimer;
                #endif

                void teavm_initFiber() {
                #if TEAVM_WINDOWS
                    LARGE_INTEGER perf = { .QuadPart = 0 };
                    QueryPerformanceFrequency(&perf);
                    teavm_perfFrequency = perf.QuadPart;
                    QueryPerformanceCounter(&perf);
                    teavm_perfInitTime = perf.QuadPart;
                    teavm_queueTimer = CreateEvent(NULL, TRUE, FALSE, NULL);
                    SYSTEMTIME unixEpochStart = { .wYear = 1970, .wMonth = 1, .wDayOfWeek = 3, .wDay = 1 };
                    FILETIME fileTimeStart;
                    SystemTimeToFileTime(&unixEpochStart, &fileTimeStart);
                    teavm_unixTimeOffset = fileTimeStart.dwLowDateTime | ((uint64_t)fileTimeStart.dwHighDateTime << 32);
                #endif
                }

                #if TEAVM_WINDOWS
                void teavm_waitFor(int64_t timeout) {
                    if (timeout <= 0) return;
                    if (timeout <= 2) { SwitchToThread(); return; }
                    if (timeout > 16) timeout = 16;
                    WaitForSingleObject(teavm_queueTimer, (DWORD)timeout);
                    ResetEvent(teavm_queueTimer);
                }
                void teavm_interrupt() { SetEvent(teavm_queueTimer); }
                #else
                #include <sched.h>
                void teavm_waitFor(int64_t timeout) {
                    if (timeout <= 0) return;
                    if (timeout <= 2) { sched_yield(); return; }
                    if (timeout > 16) timeout = 16;
                    struct timespec ts;
                    ts.tv_sec = timeout / 1000;
                    ts.tv_nsec = (long)((timeout % 1000) * 1000000L);
                    nanosleep(&ts, NULL);
                }
                void teavm_interrupt() {}
                #endif
                """);
        }

        // Safe Unix virtualAlloc + MADV_DONTNEED virtualUncommit in memory.c (fd = -1, PROT_READ|PROT_WRITE, calloc fallback)
        string memC = Path.Combine(cOutDir, "memory.c");
        if (File.Exists(memC))
        {
            string mtxt = File.ReadAllText(memC).Replace("\r\n", "\n");
            mtxt = mtxt
                .Replace(
                    "    static void* teavm_virtualAlloc(int64_t size) {\n        return mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, 0, 0);\n    }",
                    "    static int teavm_mmap_fallback = 0;\n    static void* teavm_virtualAlloc(int64_t size) {\n        void *p = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);\n        if (p == MAP_FAILED) { teavm_mmap_fallback = 1; p = calloc(1, (size_t)size); }\n        return p;\n    }")
                .Replace(
                    "    static void teavm_virtualUncommit(void* address, int64_t size) {\n        (void)address; (void)size;\n    }\n\n    static int64_t teavm_pageSize()",
                    "    static void teavm_virtualUncommit(void* address, int64_t size) {\n    #if defined(__linux__) && !defined(MADV_DONTNEED)\n    #define MADV_DONTNEED 4\n    #endif\n    #ifdef MADV_DONTNEED\n        if (!teavm_mmap_fallback && address != NULL && size > 0) {\n            madvise(address, (size_t)size, MADV_DONTNEED);\n        }\n    #else\n        (void)address; (void)size;\n    #endif\n    }\n\n    static int64_t teavm_pageSize()")
                .Replace("mprotect(address, size, PROT_READ | PROT_WRITE);", "(void)address; (void)size;")
                .Replace("mprotect(address, size, PROT_NONE);", "(void)address; (void)size;");
            File.WriteAllText(memC, mtxt);
        }

        // Move TeaVM callsite metadata tables (~625 KB in large apps) from dirty .data into read-only .rodata
        string callsitesC = Path.Combine(cOutDir, "callsites.c");
        if (File.Exists(callsitesC))
        {
            string ctxt = File.ReadAllText(callsitesC).Replace("\r\n", "\n");
            ctxt = ctxt
                .Replace("static TeaVM_MethodLocation methodLocations_teavm_callSites[", "static const TeaVM_MethodLocation methodLocations_teavm_callSites[")
                .Replace("static TeaVM_ExceptionHandler exceptionHandlers_teavm_callSites[", "static const TeaVM_ExceptionHandler exceptionHandlers_teavm_callSites[")
                .Replace("static TeaVM_CallSiteLocation callSiteLocations_teavm_callSites[", "static const TeaVM_CallSiteLocation callSiteLocations_teavm_callSites[")
                .Replace("\nTeaVM_CallSite teavm_callSites[", "\nconst TeaVM_CallSite teavm_callSites[");
            File.WriteAllText(callsitesC, ctxt);
        }

        // Enforce 8-byte alignment and 8-byte stride on teavm_dynamicClassPool (required by TEAVM_PACK_CLASS >> 3 on 32-bit ARM)
        string arrayClassC = Path.Combine(cOutDir, "arrayclass.c");
        if (File.Exists(arrayClassC))
        {
            string atxt = File.ReadAllText(arrayClassC);
            atxt = atxt.Replace(
                "static TEAVM_OBJECT_CLASS teavm_dynamicClassPool[TEAVM_DYNAMIC_CLASS_POOL_CAPACITY];",
                "typedef union { TEAVM_OBJECT_CLASS vt; uint64_t align8[(sizeof(TEAVM_OBJECT_CLASS) + 7) / 8]; } TeaVM_AlignedDynamicClass;\nstatic TeaVM_AlignedDynamicClass teavm_dynamicClassPool[TEAVM_DYNAMIC_CLASS_POOL_CAPACITY];")
                .Replace(
                    "TEAVM_OBJECT_CLASS* ptr = &teavm_dynamicClassPool[teavm_dynamicClassPoolSize++];",
                    "TEAVM_OBJECT_CLASS* ptr = &teavm_dynamicClassPool[teavm_dynamicClassPoolSize++].vt;")
                .Replace(
                    "return &teavm_dynamicClassPool[index].parent;",
                    "return &teavm_dynamicClassPool[index].vt.parent;");
            File.WriteAllText(arrayClassC, atxt);
        }

        // Initialize TeaVM_StackFrame.jmpTarget = NULL and callSiteId = -1 by default,
        // and mark callsite descriptors const (compacting sparse call sites when obfuscated/-m is active).
        string stackH = Path.Combine(cOutDir, "stack.h");
        if (File.Exists(stackH))
        {
            string stxt = File.ReadAllText(stackH).Replace("\r\n", "\n");
            stxt = stxt
                .Replace("    TeaVM_MethodLocation* method;", "    const TeaVM_MethodLocation* method;")
                .Replace("    struct TeaVM_CallSiteLocation* next;", "    const struct TeaVM_CallSiteLocation* next;")
                .Replace("    struct TeaVM_ExceptionHandler* next;", "    const struct TeaVM_ExceptionHandler* next;")
                .Replace("    TeaVM_ExceptionHandler* firstHandler;\n    TeaVM_CallSiteLocation* location;",
                         "    const TeaVM_ExceptionHandler* firstHandler;\n    const TeaVM_CallSiteLocation* location;")
                .Replace("    extern TeaVM_CallSite teavm_callSites[];", "    extern const TeaVM_CallSite teavm_callSites[];");
            if (!stxt.Contains("TEAVM_ZERO_JMP", StringComparison.Ordinal))
            {
                stxt = stxt
                    .Replace(
                        "#if TEAVM_USE_SETJMP\n#include <setjmp.h>\n#endif",
                        "#if TEAVM_USE_SETJMP\n#include <setjmp.h>\n#define TEAVM_ZERO_JMP(h) ((h).jmpTarget = NULL)\n#else\n#define TEAVM_ZERO_JMP(h) ((void)0)\n#endif")
                    .Replace(
                        "teavm_shadowStack.header.size = (sz); \\",
                        "teavm_shadowStack.header.size = (sz); \\\n        teavm_shadowStack.header.callSiteId = -1; \\\n        TEAVM_ZERO_JMP(teavm_shadowStack.header); \\");
            }
            if (TeaVmCodeRewriter.CompactCallSitesIfObfuscated(cOutDir))
            {
                stxt = stxt
                    .Replace("    extern const TeaVM_CallSite teavm_callSites[];",
                             "    extern const TeaVM_CallSite* teavm_find_callsite(int32_t id);")
                    .Replace("    #define TEAVM_FIND_CALLSITE(id, frame) (teavm_callSites + id)",
                             "    #define TEAVM_FIND_CALLSITE(id, frame) teavm_find_callsite(id)");
            }
            File.WriteAllText(stackH, stxt);
        }
    }

    // TeaVM 0.14.1 C backend 32-bit ARM alignment fix:
    // 1. TEAVM_ARRAY_DATA previously aligned (array + sizeof(TeaVM_Array)) rather than offsetting from array
    //    by TEAVM_ALIGN(sizeof(TeaVM_Array), sizeof(type)), shifting long[]/double[] elements by 4 bytes
    //    whenever GC compacted an array across (addr % 8 == 4) vs (addr % 8 == 0).
    // 2. Heap object/array allocation sizes were aligned to sizeof(void*) (4 on ARM32 instead of 8),
    //    producing addr % 8 == 4 allocations that violate ARM EABI 8-byte alignment for int64_t/double.
    private static void FixTeaVmArm32AlignmentBug(string cOutDir)
    {
        string coreH = Path.Combine(cOutDir, "core.h");
        if (File.Exists(coreH))
        {
            string txt = File.ReadAllText(coreH);
            string updated = txt.Replace(
                "#define TEAVM_ARRAY_DATA(array, type) ((type*) TEAVM_ALIGN((((TeaVM_Array*) (array)) + 1), sizeof(type)))",
                "#define TEAVM_ARRAY_DATA(array, type) ((type*) ((char*) (array) + (uintptr_t) TEAVM_ALIGN((void*) (uintptr_t) sizeof(TeaVM_Array), sizeof(type))))",
                StringComparison.Ordinal);
            if (updated != txt) File.WriteAllText(coreH, updated);
        }

        string reflectionC = Path.Combine(cOutDir, "reflection.c");
        if (File.Exists(reflectionC))
        {
            string txt = File.ReadAllText(reflectionC);
            string updated = txt.Replace(
                "TEAVM_ALIGN(((TeaVM_Array*) array) + 1, size)",
                "((char*) (array) + (uintptr_t) TEAVM_ALIGN((void*) (uintptr_t) sizeof(TeaVM_Array), size))",
                StringComparison.Ordinal);
            if (updated != txt) File.WriteAllText(reflectionC, updated);
        }

        string heapTraceC = Path.Combine(cOutDir, "heaptrace.c");
        if (File.Exists(heapTraceC))
        {
            string txt = File.ReadAllText(heapTraceC);
            string updated = txt.Replace(
                "size = TEAVM_ALIGN(size, sizeof(void*));",
                "size = TEAVM_ALIGN(size, 8);",
                StringComparison.Ordinal);
            if (updated != txt) File.WriteAllText(heapTraceC, updated);
        }

        var arrayTotalSizeRx = new Regex(
            @"(TEAVM_ALIGN\([^;\n]*\(void\*\)\s*\(intptr_t\)\s*sizeof\(TeaVM_Array\)[^;\n]*,\s*)sizeof\(void\*\)");

        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string allocatorC = ResolveRuntimeCFile(runtimeClassesDir, "@uallocator.c", "Allocator.c");
        if (File.Exists(allocatorC))
        {
            string txt = File.ReadAllText(allocatorC);
            string updated = arrayTotalSizeRx.Replace(txt, "${1}8");
            if (updated != txt) File.WriteAllText(allocatorC, updated);
        }

        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (File.Exists(gcC))
        {
            string txt = File.ReadAllText(gcC);
            string updated = arrayTotalSizeRx.Replace(txt, "${1}8");
            if (updated != txt) File.WriteAllText(gcC, updated);
        }

        string classesDir = Path.Combine(cOutDir, "classes");
        if (Directory.Exists(classesDir))
        {
            var clsSizeRx = new Regex(
                @"(\.size\s*=\s*\(int32_t\)\s*\(intptr_t\)\s*TEAVM_ALIGN\(sizeof\([^)]+\),\s*)sizeof\(void\*\)");
            foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
            {
                string txt = File.ReadAllText(file);
                if (!txt.Contains("sizeof(void*)", StringComparison.Ordinal)) continue;
                string updated = clsSizeRx.Replace(txt, "${1}8");
                if (updated != txt) File.WriteAllText(file, updated);
            }
        }
    }

    // TeaVM 0.14.1 C backend bug fix: exception spill variables for reference/pointer locals are emitted as
    // `volatile void* teavm_spill_N;` (pointer to volatile) instead of `void* volatile teavm_spill_N;` (volatile pointer).
    // Under Clang -O1/-O2 (both Windows x64 and ARM9), LLVM promotes non-volatile pointer spills to SSA across setjmp(),
    // producing `undef` on the catch edge and letting SimplifyCFG delete entire catch blocks!
    private static void FixTeaVmVolatileSpillPtrBug(string cOutDir)
    {
        string classesDir = Path.Combine(cOutDir, "classes");
        if (!Directory.Exists(classesDir)) return;
        var spillRx = new Regex(@"^([ \t]*)volatile\s+([A-Za-z_][A-Za-z0-9_]*\s*\*+)\s+(teavm_spill_\d+;)", RegexOptions.Multiline);
        foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
        {
            string txt = File.ReadAllText(file);
            if (!txt.Contains("teavm_spill_", StringComparison.Ordinal)) continue;
            string updated = spillRx.Replace(txt, "$1$2 volatile $3");
            if (!ReferenceEquals(updated, txt) && updated != txt)
            {
                File.WriteAllText(file, updated);
            }
        }
    }

    private static string ResolveRuntimeCFile(string runtimeClassesDir, string escapedName, string legacyName)
    {
        string escaped = Path.Combine(runtimeClassesDir, escapedName);
        return File.Exists(escaped) ? escaped : Path.Combine(runtimeClassesDir, legacyName);
    }

    // TeaVM 0.14.1 C backend GC bug fix: Object$Monitor pointers packed into TeaVM_Object.hash
    // (bit 0x80000000 set) were neither traced during GC marking nor updated during compaction.
    private static void FixTeaVmMonitorGcBug(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (!File.Exists(gcC)) return;

        string txt = File.ReadAllText(gcC);
        bool modified = false;

        var markRx = new Regex(
            @"int32_t meth_otr_GC_markObjectData\(void\* (\w+)\)\s*\{\r?\n" +
            @"(\s*)void\* (\w+);\r?\n" +
            @"\s*\3 = meth_otr_RuntimeClass_getClass\(\1\);\r?\n" +
            @"\s*if \(\(TEAVM_FIELD\(\3, TeaVM_Class, itemType\) == NULL\)\) \{\r?\n" +
            @"\s*return meth_otr_GC_markObject\(\3, \1\);\r?\n" +
            @"\s*\}\r?\n" +
            @"\s*return meth_otr_GC_markArray\(\3, \1\);\r?\n" +
            @"\}");
        if (markRx.IsMatch(txt))
        {
            txt = markRx.Replace(txt, m =>
            {
                string obj = m.Groups[1].Value;
                string ind = m.Groups[2].Value;
                string cls = m.Groups[3].Value;
                return
                    $"int32_t meth_otr_GC_markObjectData(void* {obj}) {{\n" +
                    $"{ind}void* {cls};\n" +
                    $"{ind}int32_t teavm_mon_hash = TEAVM_FIELD({obj}, TeaVM_Object, hash);\n" +
                    $"{ind}int32_t teavm_mon_res = INT32_C(0);\n" +
                    $"{ind}if ((teavm_mon_hash & (int32_t) INT32_C(0x80000000)) != INT32_C(0)) {{\n" +
                    $"{ind}    void* teavm_mon = TEAVM_UNPACK_MONITOR(teavm_mon_hash);\n" +
                    $"{ind}    if (teavm_mon != NULL) {{\n" +
                    $"{ind}        teavm_mon_res = meth_otr_GC_enqueueMark(teavm_mon);\n" +
                    $"{ind}    }}\n" +
                    $"{ind}}}\n" +
                    $"{ind}{cls} = meth_otr_RuntimeClass_getClass({obj});\n" +
                    $"{ind}if ((TEAVM_FIELD({cls}, TeaVM_Class, itemType) == NULL)) {{\n" +
                    $"{ind}    return teavm_mon_res | meth_otr_GC_markObject({cls}, {obj});\n" +
                    $"{ind}}}\n" +
                    $"{ind}return teavm_mon_res | meth_otr_GC_markArray({cls}, {obj});\n" +
                    $"}}";
            }, 1);
            modified = true;
        }

        // Update packed monitor references during both full-heap and per-region GC pointer-update passes.
        // Note: relocated objects temporarily store their TeaVM_Object.hash in Relocation.fld_sizeBackup.
        var updateRx = new Regex(
            @"(\s*)(\w+) = meth_otr_GC_getRelocation\((\w+)\);\r?\n" +
            @"(\s*if \(\(\2 != NULL\)\) \{\r?\n" +
            @"\s*\w+ = TEAVM_FIELD\(\2, cls_otr_Relocation, fld_classBackup\);\r?\n" +
            @"\s*\}\r?\n" +
            @"\s*\w+ = TEAVM_UNPACK_CLASS\(\w+\);\r?\n" +
            @"(?:\s*\w+ = \3;\r?\n)?)" +
            @"(\s*)meth_otr_GC_updatePointers\((\w+), (\w+)\);");
        if (updateRx.IsMatch(txt))
        {
            txt = updateRx.Replace(txt, m =>
            {
                string ind = m.Groups[1].Value;
                string reloc = m.Groups[2].Value;
                string mid = m.Groups[4].Value;
                string callInd = m.Groups[5].Value;
                string cls = m.Groups[6].Value;
                string target = m.Groups[7].Value;
                return
                    $"{ind}{reloc} = meth_otr_GC_getRelocation({m.Groups[3].Value});\n" +
                    $"{mid}" +
                    $"{callInd}{{\n" +
                    $"{callInd}    int32_t* teavm_hash_slot = ({reloc} != NULL)\n" +
                    $"{callInd}        ? &TEAVM_FIELD({reloc}, cls_otr_Relocation, fld_sizeBackup)\n" +
                    $"{callInd}        : &TEAVM_FIELD({target}, TeaVM_Object, hash);\n" +
                    $"{callInd}    if ((*teavm_hash_slot & (int32_t) INT32_C(0x80000000)) != INT32_C(0)) {{\n" +
                    $"{callInd}        void* teavm_mon = TEAVM_UNPACK_MONITOR(*teavm_hash_slot);\n" +
                    $"{callInd}        if (teavm_mon != NULL) {{\n" +
                    $"{callInd}            teavm_mon = meth_otr_GC_updatePointer(teavm_mon);\n" +
                    $"{callInd}            *teavm_hash_slot = TEAVM_PACK_MONITOR(teavm_mon);\n" +
                    $"{callInd}        }}\n" +
                    $"{callInd}    }}\n" +
                    $"{callInd}}}\n" +
                    $"{callInd}meth_otr_GC_updatePointers({cls}, {target});";
            });
            modified = true;
        }

        if (modified) File.WriteAllText(gcC, txt);
    }

    // TeaVM 0.14.1 C backend GC bug fix: teavm_gc_fixHeap() only checked sfld_otr_GC_freeChunks > 0
    // and omitted checking currentChunk against currentChunkLimit.
    private static void FixTeaVmGcFixHeapBug(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (!File.Exists(gcC)) return;

        string txt = File.ReadAllText(gcC).Replace("\r\n", "\n");
        int fnStart = txt.IndexOf("void teavm_gc_fixHeap()", StringComparison.Ordinal);
        if (fnStart < 0) return;
        int fnEnd = txt.IndexOf("\n}", fnStart, StringComparison.Ordinal);
        if (fnEnd <= fnStart) return;

        string body = txt.Substring(fnStart, fnEnd - fnStart);
        const string oldCond = "    if ((sfld_otr_GC_freeChunks > INT32_C(0))) {";
        if (body.Contains(oldCond, StringComparison.Ordinal))
        {
            string fixedBody = body.Replace(
                oldCond,
                "    if ((sfld_otr_GC_freeChunks > INT32_C(0)) && (((uintptr_t) sfld_otr_GC_currentChunk + sizeof(cls_otr_FreeChunk)) <= (uintptr_t) sfld_otr_GC_currentChunkLimit)) {");
            if (fixedBody != body)
            {
                txt = string.Concat(txt.AsSpan(0, fnStart), fixedBody, txt.AsSpan(fnEnd));
                File.WriteAllText(gcC, txt);
            }
        }
    }

    private static void InstrumentTeaVmGcProfiler(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (!File.Exists(gcC)) return;

        string txt = File.ReadAllText(gcC).Replace("\r\n", "\n");
        if (txt.Contains("midp_profile_add_gc", StringComparison.Ordinal)) return;

        string updated = txt.Replace(
            "    meth_otr_GC_doCollectGarbage();",
            "    if (midp_profile_enabled()) { uint32_t _gc_t0 = midp_ticks_ms(); int32_t _gc_full = sfld_otr_GC_isFullGC; meth_otr_GC_doCollectGarbage(); midp_profile_add_gc(midp_ticks_ms() - _gc_t0, _gc_full); } else { meth_otr_GC_doCollectGarbage(); }");
        if (updated != txt) File.WriteAllText(gcC, updated);
    }

    // Couples TeaVM full garbage collection with native off-heap MidpImage reclamation.
    private static void HookNativeImageGc(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (!File.Exists(gcC)) return;

        string lcduiDir = Path.Combine(cOutDir, "classes", "javax", "microedition", "lcdui");
        string imageH = Path.Combine(lcduiDir, "@uimage.h");
        if (!File.Exists(imageH)) imageH = Path.Combine(lcduiDir, "Image.h");
        if (!File.Exists(imageH)) return;

        string imgHeaderTxt = File.ReadAllText(imageH);
        var structMatch = Regex.Match(imgHeaderTxt, @"typedef\s+struct\s+(\w+)\s*\{");
        var handleMatch = Regex.Match(imgHeaderTxt, @"int32_t\s+(fld_\w*handle\w*)\s*;");
        var clsMatch = Regex.Match(imgHeaderTxt, @"extern\s+\w+\s+(\w+_Cls)\s*;");
        if (!structMatch.Success || !handleMatch.Success || !clsMatch.Success) return;

        string imgStruct = structMatch.Groups[1].Value;
        string imgHandleField = handleMatch.Groups[1].Value;
        string imgClsSymbol = clsMatch.Groups[1].Value;

        string txt = File.ReadAllText(gcC).Replace("\r\n", "\n");
        if (txt.Contains("midp_image_gc_sweep", StringComparison.Ordinal)) return;

        string headerName = Path.GetFileName(imageH);
        string incLine = $"#include \"../../../javax/microedition/lcdui/{headerName}\"\n";
        string updated = txt;
        if (updated.StartsWith("#include \"@ug@uc.h\"\n", StringComparison.Ordinal))
        {
            updated = "#include \"@ug@uc.h\"\n" + incLine + updated.Substring("#include \"@ug@uc.h\"\n".Length);
        }
        else if (updated.StartsWith("#include \"GC.h\"\n", StringComparison.Ordinal))
        {
            updated = "#include \"GC.h\"\n" + incLine + updated.Substring("#include \"GC.h\"\n".Length);
        }
        else
        {
            updated = incLine + updated;
        }

        updated = updated
            .Replace(
                "    meth_otr_GC_mark();\n",
                "    if (sfld_otr_GC_isFullGC) { midp_image_gc_begin(); }\n    meth_otr_GC_mark();\n")
            .Replace(
                "    meth_otr_GC_sweep();\n",
                "    if (sfld_otr_GC_isFullGC) { midp_image_gc_sweep(); }\n    meth_otr_GC_sweep();\n");

        int mdIdx = updated.IndexOf("int32_t meth_otr_GC_markObjectData(", StringComparison.Ordinal);
        if (mdIdx >= 0)
        {
            int mdEnd = updated.IndexOf("\n}", mdIdx, StringComparison.Ordinal);
            if (mdEnd > mdIdx)
            {
                string body = updated.Substring(mdIdx, mdEnd - mdIdx);
                var getClsRx = new Regex(@"(\n)([ \t]*)(\w+) = meth_otr_RuntimeClass_getClass\((\w+)\);");
                var m = getClsRx.Match(body);
                if (!m.Success) return;

                string ind = m.Groups[2].Value;
                string cls = m.Groups[3].Value;
                string obj = m.Groups[4].Value;
                string hookLine = $"\n{ind}if (sfld_otr_GC_isFullGC && {cls} == (void*) &{imgClsSymbol}) {{ midp_image_gc_mark(TEAVM_FIELD({obj}, {imgStruct}, {imgHandleField})); }}";
                body = body.Insert(m.Index + m.Length, hookLine);
                updated = string.Concat(updated.AsSpan(0, mdIdx), body, updated.AsSpan(mdEnd));
            }
        }

        if (updated != txt) File.WriteAllText(gcC, updated);
    }

    // Workaround for TeaVM 0.14.1 CoroutineTransformation bug where a void* local
    // is passed to Thread.sleep(int64_t) / Fiber.push_1(void*, int64_t) on old Java 1.1 try/phi bytecode.
    private static void FixTeaVmSleepPtrBug(string cOutDir)
    {
        string classesDir = Path.Combine(cOutDir, "classes");
        if (!Directory.Exists(classesDir)) return;
        foreach (var file in Directory.GetFiles(classesDir, "*.c", SearchOption.AllDirectories))
        {
            string txt = File.ReadAllText(file);
            if (!txt.Contains("meth_jl_Thread_sleep(teavm_local_", StringComparison.Ordinal)) continue;

            var lines = txt.Split('\n');
            var ptrLocals = new HashSet<string>(StringComparer.Ordinal);
            bool modified = false;

            for (int i = 0; i < lines.Length; i++)
            {
                string l = lines[i];
                if (!l.StartsWith(' ') && !l.StartsWith('\t') && l.Contains('(') && l.TrimEnd().EndsWith('{'))
                {
                    ptrLocals.Clear();
                    continue;
                }
                string trimmed = l.Trim();
                if (trimmed.StartsWith("void* teavm_local_", StringComparison.Ordinal) && trimmed.EndsWith(';'))
                {
                    string varName = trimmed.Substring("void* ".Length, trimmed.Length - "void* ".Length - 1);
                    ptrLocals.Add(varName);
                    continue;
                }
                if (ptrLocals.Count > 0 &&
                    (l.Contains("meth_jl_Thread_sleep(teavm_local_", StringComparison.Ordinal) ||
                     l.Contains("meth_otr_Fiber_push_1(", StringComparison.Ordinal)))
                {
                    foreach (var v in ptrLocals)
                    {
                        string sleepCall = $"meth_jl_Thread_sleep({v})";
                        if (l.Contains(sleepCall, StringComparison.Ordinal))
                        {
                            l = l.Replace(sleepCall, "meth_jl_Thread_sleep(INT64_C(16))", StringComparison.Ordinal);
                            modified = true;
                        }
                        string pushCall = $", {v})";
                        if (l.Contains("meth_otr_Fiber_push_1(", StringComparison.Ordinal) && l.Contains(pushCall, StringComparison.Ordinal))
                        {
                            l = l.Replace(pushCall, ", INT64_C(16))", StringComparison.Ordinal);
                            modified = true;
                        }
                    }
                    lines[i] = l;
                }
            }
            if (modified) File.WriteAllText(file, string.Join('\n', lines));
        }
    }
}
