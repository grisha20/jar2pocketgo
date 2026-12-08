using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using Jar2PocketGo.Codegen;
using Jar2PocketGo.Config;
using Jar2PocketGo.Inspection;

namespace Jar2PocketGo.Pipeline;

public static class BuildPipeline
{
    public sealed record BuildResult(string BinaryPath, string GameDir, string Slug, JarInspectionResult Inspection);

    public static BuildResult Build(RepoPaths paths, BuildOptions opts)
    {
        paths.ValidateForTarget(opts.Target);
        opts = opts with
        {
            JarPath = Path.GetFullPath(opts.JarPath),
            JadPath = string.IsNullOrEmpty(opts.JadPath) ? null : Path.GetFullPath(opts.JadPath),
            OutputDir = Path.GetFullPath(opts.OutputDir)
        };
        var info = JarInspector.Inspect(opts.JarPath, opts.JadPath);
        if (string.IsNullOrWhiteSpace(info.MidletClass))
            throw new InvalidOperationException("MIDlet-1 main class not found in MANIFEST.MF or .jad");

        Dictionary<string, int>? keyOverrides;
        (opts, keyOverrides) = ApplyQuirks(paths, info, opts);
        string slug = ConfigTemplates.Slugify(info.MidletName);

        string shimsJar = EnsureMidpShims(paths, include3D: false);
        string? shims3DJar = info.Requires3D ? EnsureMidpShims(paths, include3D: true) : null;
        string runtimeLib = EnsureRuntimeLib(paths, opts.Target);
        string? runtime3DLib = info.Requires3D ? Ensure3DLib(paths, opts.Target) : null;

        string workDir = Path.Combine(paths.BuildDir, "work", $"{slug}_{opts.Target}");
        if (Directory.Exists(workDir)) Directory.Delete(workDir, recursive: true);
        Directory.CreateDirectory(workDir);

        string gameDir = Path.Combine(opts.OutputDir, "games", slug);
        Directory.CreateDirectory(gameDir);
        Directory.CreateDirectory(Path.Combine(gameDir, "rms"));

        var utf8NoBom = new UTF8Encoding(false);
        // 1. Pack data.pak + icon.png + game.cfg
        string pakPath = Path.Combine(gameDir, "data.pak");
        int pakCount = PakBuilder.BuildFromJar(opts.JarPath, pakPath);
        PakBuilder.ExtractOrGenerateIcon(opts.JarPath, info.IconPath, Path.Combine(gameDir, "icon.png"));
        File.WriteAllText(Path.Combine(gameDir, "game.cfg"), ConfigTemplates.GenerateGameCfg(opts, keyOverrides), utf8NoBom);

        // 2. Sanitize JAR in-memory (no .class extraction on Windows FS)
        string sanitizedJar = Path.Combine(workDir, "game_sanitized.jar");
        int rewritten = JarSanitizer.CreateSanitizedJar(opts.JarPath, sanitizedJar, out var dynamicClasses);

        // 3. Codegen BootstrapMain.java + game_config_gen.h
        string bootDir = Path.Combine(workDir, "boot");
        Directory.CreateDirectory(bootDir);
        string bootJava = Path.Combine(bootDir, "BootstrapMain.java");
        File.WriteAllText(bootJava, BootstrapCodegen.GenerateBootstrapJava(info, opts, dynamicClasses), utf8NoBom);
        string cfgHeader = Path.Combine(workDir, "game_config_gen.h");
        File.WriteAllText(cfgHeader, BootstrapCodegen.GenerateConfigHeader(info, opts), utf8NoBom);

        string javacCp = shims3DJar != null
            ? $"{sanitizedJar}{Path.PathSeparator}{shimsJar}{Path.PathSeparator}{shims3DJar}"
            : $"{sanitizedJar}{Path.PathSeparator}{shimsJar}";
        RunProcess(paths.JavacExe, new[]
        {
            "--release", "8", "-encoding", "UTF-8", "-Xlint:-options",
            "-cp", javacCp, "-d", bootDir, bootJava
        }, paths.ProjectRoot);

        // 4. TeaVM AOT -> C99
        string cOutDir = Path.Combine(workDir, "c_out");
        Directory.CreateDirectory(cOutDir);
        int minHeap = Math.Clamp(Math.Min(2, opts.HeapMb), 1, opts.HeapMb);
        var teavmArgs = new List<string>
        {
            "-cp", $"{paths.TeavmSpiFixJar}{Path.PathSeparator}{paths.TeavmCliJar}{Path.PathSeparator}{paths.CommonsCliJar}",
            "org.teavm.cli.TeaVMRunner",
            "-t", "c",
            "-d", cOutDir,
            "-p", bootDir,
            "-p", sanitizedJar,
            "-p", shimsJar,
        };
        if (shims3DJar != null) { teavmArgs.Add("-p"); teavmArgs.Add(shims3DJar); }
        teavmArgs.AddRange(new[]
        {
            "-p", paths.TeavmCliJar,
            "--min-heap", minHeap.ToString(),
            "--max-heap", opts.HeapMb.ToString(),
            "-O", "2",
            "-m",
            "BootstrapMain"
        });
        RunProcess(paths.JavaExe, teavmArgs, paths.ProjectRoot);

        PostProcessTeaVmC(cOutDir);

        // 5. Compile TeaVM all.c and link with libmidp_sdl.a (+ libmidp_3d.a if 3D)
        string outBin = CompileAndLinkTarget(
            paths, opts.Target, info.Requires3D,
            cOutDir, workDir, cfgHeader,
            runtimeLib, runtime3DLib, gameDir, slug);

        // 6. Generate gmenu2x shortcut for MiyooCFW
        if (opts.Target == "miyoo")
        {
            string gmenuDir = Path.Combine(opts.OutputDir, "gmenu2x", "sections", "games");
            Directory.CreateDirectory(gmenuDir);
            File.WriteAllText(
                Path.Combine(gmenuDir, slug),
                ConfigTemplates.GenerateGMenu2x(info.MidletName, slug, info.Requires3D),
                new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        }

        Console.WriteLine($"[jar2pocketgo] Built {opts.Target}: {outBin} (PAK resources: {pakCount}, getResourceAsStream patched: {rewritten})");
        return new BuildResult(outBin, gameDir, slug, info);
    }

    private static (BuildOptions Options, Dictionary<string, int>? KeyOverrides) ApplyQuirks(RepoPaths paths, JarInspectionResult info, BuildOptions opts)
    {
        Dictionary<string, int>? keyOverrides = null;
        var rules = paths.LoadQuirks();
        foreach (var r in rules)
        {
            bool match =
                (!string.IsNullOrEmpty(r.MatchMidletClass) && info.MidletClass.Contains(r.MatchMidletClass, StringComparison.OrdinalIgnoreCase)) ||
                (!string.IsNullOrEmpty(r.MatchNameContains) && info.MidletName.Contains(r.MatchNameContains, StringComparison.OrdinalIgnoreCase)) ||
                (!string.IsNullOrEmpty(r.MatchApi) && info.DetectedApis.Any(a => a.Contains(r.MatchApi, StringComparison.OrdinalIgnoreCase)));
            if (!match) continue;

            if (!opts.ScreenExplicit && !string.IsNullOrEmpty(r.Screen) && TryParseResolution(r.Screen, out int w, out int h))
                opts = opts with { Width = w, Height = h };
            if (!opts.ScaleExplicit && !string.IsNullOrEmpty(r.Scale))
                opts = opts with { ScaleMode = r.Scale };
            if (!opts.SoftkeysExplicit && !string.IsNullOrEmpty(r.Softkeys))
                opts = opts with { Softkeys = r.Softkeys };
            if (!opts.HeapExplicit && r.HeapMb.HasValue)
                opts = opts with { HeapMb = r.HeapMb.Value };
            if (r.Keys != null && r.Keys.Count > 0)
            {
                keyOverrides ??= new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
                foreach (var kv in r.Keys) keyOverrides[kv.Key] = kv.Value;
            }
        }
        return (opts, keyOverrides);
    }

    public static bool TryParseResolution(string text, out int w, out int h)
    {
        w = 240; h = 320;
        var parts = text.ToLowerInvariant().Split('x');
        return parts.Length == 2 && int.TryParse(parts[0], out w) && int.TryParse(parts[1], out h) && w >= 64 && h >= 64;
    }

    public static string EnsureMidpShims(RepoPaths paths, bool include3D)
    {
        string jarName = include3D ? "midp-3d-shims.jar" : "midp-shims.jar";
        string jarOut = Path.Combine(paths.BuildDir, jarName);
        string clsDir = Path.Combine(paths.BuildDir, include3D ? "shims3d_classes" : "shims_classes");

        var javaFiles = Directory.GetFiles(paths.MidpShimsDir, "*.java", SearchOption.AllDirectories)
            .Where(p => include3D
                ? p.Contains($"{Path.DirectorySeparatorChar}m3g{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase) ||
                  p.Contains($"{Path.DirectorySeparatorChar}mascotcapsule{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase)
                : !p.Contains($"{Path.DirectorySeparatorChar}m3g{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase) &&
                  !p.Contains($"{Path.DirectorySeparatorChar}mascotcapsule{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase))
            .OrderBy(p => p, StringComparer.Ordinal)
            .ToArray();

        if (javaFiles.Length == 0) return jarOut;
        if (!NeedsRebuild(jarOut, javaFiles)) return jarOut;

        if (Directory.Exists(clsDir)) Directory.Delete(clsDir, recursive: true);
        Directory.CreateDirectory(clsDir);

        string cp = include3D
            ? $"{paths.TeavmInteropJar}{Path.PathSeparator}{Path.Combine(paths.BuildDir, "midp-shims.jar")}"
            : paths.TeavmInteropJar;

        string argFile = Path.Combine(paths.BuildDir, include3D ? "shims3d_sources.rsp" : "shims_sources.rsp");
        File.WriteAllLines(argFile, javaFiles.Select(f => $"\"{f.Replace("\\", "\\\\")}\""));

        RunProcess(paths.JavacExe, new[]
        {
            "--release", "8", "-encoding", "UTF-8", "-Xlint:-options",
            "-cp", cp, "-d", clsDir, $"@{argFile}"
        }, paths.ProjectRoot);

        RunProcess(paths.JarExe, new[] { "cf", jarOut, "-C", clsDir, "." }, paths.ProjectRoot);
        return jarOut;
    }

    public static string EnsureRuntimeLib(RepoPaths paths, string target)
    {
        string objDir = Path.Combine(paths.BuildDir, $"runtime_{target}");
        Directory.CreateDirectory(objDir);
        string libOut = Path.Combine(objDir, "libmidp_sdl.a");

        var headers = Directory.GetFiles(paths.RuntimeDir, "*.h", SearchOption.AllDirectories)
            .Where(p => !p.Contains($"{Path.DirectorySeparatorChar}m3g{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase))
            .ToArray();
        var cFiles = new List<string>();
        foreach (var sub in new[] { "core", "gfx", "input", "storage", "audio" })
        {
            cFiles.AddRange(Directory.GetFiles(Path.Combine(paths.RuntimeDir, sub), "*.c"));
        }
        cFiles.Add(Path.Combine(paths.RuntimeDir, "platform", target == "miyoo" ? "platform_miyoo.c" : "platform_host.c"));

        if (!NeedsRebuild(libOut, cFiles.Concat(headers))) return libOut;

        var objs = new List<string>();
        foreach (var c in cFiles)
        {
            string obj = Path.Combine(objDir, Path.GetFileNameWithoutExtension(c) + ".o");
            objs.Add(obj);
            var args = BuildCFlags(paths, target, isImageFile: Path.GetFileName(c) == "midp_image.c");
            args.AddRange(new[] { "-c", c, "-o", obj });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
        }

        var arArgs = new List<string> { "ar", "rcs", libOut };
        arArgs.AddRange(objs);
        RunProcess(paths.ZigExe, arArgs, paths.ProjectRoot);
        return libOut;
    }

    public static string Ensure3DLib(RepoPaths paths, string target)
    {
        string objDir = Path.Combine(paths.BuildDir, $"runtime3d_{target}");
        Directory.CreateDirectory(objDir);
        string libOut = Path.Combine(objDir, "libmidp_3d.a");

        string m3gDir = Path.Combine(paths.RuntimeDir, "m3g");
        if (!Directory.Exists(m3gDir)) return libOut;
        var cppFiles = Directory.GetFiles(m3gDir, "*.cpp");
        var headers = Directory.GetFiles(m3gDir, "*.h");
        if (cppFiles.Length == 0) return libOut;
        if (!NeedsRebuild(libOut, cppFiles.Concat(headers))) return libOut;

        var objs = new List<string>();
        foreach (var cpp in cppFiles)
        {
            string obj = Path.Combine(objDir, Path.GetFileNameWithoutExtension(cpp) + ".o");
            objs.Add(obj);
            var args = new List<string> { "c++" };
            if (target == "miyoo")
            {
                string sr = paths.SysrootDir.Replace('\\', '/');
                args.AddRange(new[]
                {
                    "-target", "arm-linux-musleabi", "-mcpu=arm926ej_s", "-marm", "-mfloat-abi=soft",
                    "-std=c++17", "-O3", "-fomit-frame-pointer", "-fno-exceptions", "-fno-rtti", "-fno-common", "-fno-PIC",
                    "-ffunction-sections", "-fdata-sections",
                    "-I", $"{sr}/usr/include"
                });
            }
            else
            {
                args.AddRange(new[] { "-target", "x86_64-windows", "-std=c++17", "-O3", "-fno-exceptions", "-fno-rtti" });
            }
            args.AddRange(new[] { "-Wall", "-Wextra", "-Werror", "-I", paths.RuntimeDir, "-c", cpp, "-o", obj });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
        }

        var arArgs = new List<string> { "ar", "rcs", libOut };
        arArgs.AddRange(objs);
        RunProcess(paths.ZigExe, arArgs, paths.ProjectRoot);
        return libOut;
    }

    private static List<string> BuildCFlags(RepoPaths paths, string target, bool isImageFile)
    {
        var args = new List<string> { "cc" };
        if (target == "miyoo")
        {
            string sr = paths.SysrootDir.Replace('\\', '/');
            args.AddRange(new[]
            {
                "-target", "arm-linux-musleabi", "-mcpu=arm926ej_s", "-marm", "-mfloat-abi=soft",
                "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-fomit-frame-pointer", "-fno-common", "-fno-PIC",
                "-ffunction-sections", "-fdata-sections",
                "-D_POSIX_C_SOURCE=200809L", "-D_GNU_SOURCE=1", "-D_REENTRANT",
                "-I", $"{sr}/usr/include", "-I", $"{sr}/usr/include/SDL"
            });
            if (isImageFile) args.Add("-Wno-macro-redefined");
        }
        else
        {
            args.AddRange(new[]
            {
                "-target", "x86_64-windows", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-D_POSIX_C_SOURCE=200809L"
            });
        }
        args.AddRange(new[] { "-I", paths.RuntimeDir });
        return args;
    }

    private static string CompileAndLinkTarget(
        RepoPaths paths, string target, bool requires3D,
        string cOutDir, string workDir, string cfgHeader,
        string runtimeLib, string? runtime3DLib, string gameDir, string slug)
    {
        string allC = Path.Combine(cOutDir, "all.c");
        string impH = Path.Combine(paths.RuntimeDir, "core", "midp_teavm_imports.h");
        string imp3dH = Path.Combine(paths.RuntimeDir, "m3g", "midp_m3g_imports.h");

        if (target == "host")
        {
            string outExe = Path.Combine(gameDir, $"{slug}.exe");
            var args = new List<string>
            {
                "cc", "-target", "x86_64-windows", "-std=c11", "-O2", "-fwrapv", "-fno-strict-aliasing", "-ftrivial-auto-var-init=zero", "-fno-lto",
                "-Wno-parentheses-equality", "-Wno-incompatible-pointer-types-discards-qualifiers",
                "-include", impH, "-include", cfgHeader
            };
            if (requires3D && File.Exists(imp3dH))
            {
                args.Add("-include");
                args.Add(imp3dH);
            }
            args.AddRange(new[] { allC, runtimeLib });
            if (requires3D && runtime3DLib != null && File.Exists(runtime3DLib)) args.Add(runtime3DLib);
            args.AddRange(new[] { "-luser32", "-lgdi32", "-lwinmm", "-lkernel32", "-o", outExe });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
            return outExe;
        }
        else
        {
            string sr = paths.SysrootDir.Replace('\\', '/');
            string gl = paths.GccLibDir.Replace('\\', '/');
            string allObj = Path.Combine(workDir, "all_arm.o");
            string outElf = Path.Combine(gameDir, $"{slug}.elf");

            var ccArgs = new List<string>
            {
                "cc", "-target", "thumb-linux-musleabi", "-mcpu=arm926ej_s", "-mfloat-abi=soft",
                "-std=gnu11", "-O2", "-fwrapv", "-fno-strict-aliasing", "-ftrivial-auto-var-init=zero", "-fomit-frame-pointer", "-fno-common", "-fno-PIC",
                "-ffunction-sections", "-fdata-sections",
                "-Wno-parentheses-equality", "-Wno-incompatible-pointer-types-discards-qualifiers",
                "-I", $"{sr}/usr/include",
                "-include", impH, "-include", cfgHeader
            };
            if (requires3D && File.Exists(imp3dH))
            {
                ccArgs.Add("-include");
                ccArgs.Add(imp3dH);
            }
            ccArgs.AddRange(new[] { "-c", allC, "-o", allObj });
            RunProcess(paths.ZigExe, ccArgs, paths.ProjectRoot);

            var ldArgs = new List<string>
            {
                "ld.lld", $"--sysroot={sr}", "-m", "armelf_linux_eabi", "-O3", "--gc-sections",
                $"{sr}/usr/lib/crt1.o", $"{sr}/usr/lib/crti.o", $"{gl}/crtbegin.o",
                allObj.Replace('\\', '/'), runtimeLib.Replace('\\', '/')
            };
            if (requires3D && runtime3DLib != null && File.Exists(runtime3DLib))
                ldArgs.Add(runtime3DLib.Replace('\\', '/'));
            ldArgs.AddRange(new[]
            {
                "-L", $"{sr}/usr/lib", "-L", $"{sr}/lib", "-L", gl,
                "-lSDL", "-lpthread", "-lm", "-lc", "-lgcc",
                $"{gl}/crtend.o", $"{sr}/usr/lib/crtn.o",
                "-dynamic-linker", paths.DynamicLinker, "-s",
                "-o", outElf.Replace('\\', '/')
            });
            RunProcess(paths.ZigExe, ldArgs, paths.ProjectRoot);
            return outElf;
        }
    }

    private static void PostProcessTeaVmC(string cOutDir)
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
            if (CompactCallSitesIfObfuscated(cOutDir))
            {
                stxt = stxt
                    .Replace("    extern const TeaVM_CallSite teavm_callSites[];",
                             "    extern const TeaVM_CallSite* teavm_find_callsite(int32_t id);")
                    .Replace("    #define TEAVM_FIND_CALLSITE(id, frame) (teavm_callSites + id)",
                             "    #define TEAVM_FIND_CALLSITE(id, frame) teavm_find_callsite(id)");
            }
            File.WriteAllText(stackH, stxt);
        }

        StripDeadCallSites(cOutDir);
        FixTeaVmSleepPtrBug(cOutDir);
        FixTeaVmMonitorGcBug(cOutDir);
        FixTeaVmGcFixHeapBug(cOutDir);
        InstrumentTeaVmGcProfiler(cOutDir);
        HookNativeImageGc(cOutDir);
        FixTeaVmVolatileSpillPtrBug(cOutDir);
        FixTeaVmArm32AlignmentBug(cOutDir);
        FixTeaVmJavaShiftSemantics(cOutDir);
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
            if (updated != txt)
            {
                File.WriteAllText(coreH, updated);
            }
        }

        string reflectionC = Path.Combine(cOutDir, "reflection.c");
        if (File.Exists(reflectionC))
        {
            string txt = File.ReadAllText(reflectionC);
            string updated = txt.Replace(
                "TEAVM_ALIGN(((TeaVM_Array*) array) + 1, size)",
                "((char*) (array) + (uintptr_t) TEAVM_ALIGN((void*) (uintptr_t) sizeof(TeaVM_Array), size))",
                StringComparison.Ordinal);
            if (updated != txt)
            {
                File.WriteAllText(reflectionC, updated);
            }
        }

        string heapTraceC = Path.Combine(cOutDir, "heaptrace.c");
        if (File.Exists(heapTraceC))
        {
            string txt = File.ReadAllText(heapTraceC);
            string updated = txt.Replace(
                "size = TEAVM_ALIGN(size, sizeof(void*));",
                "size = TEAVM_ALIGN(size, 8);",
                StringComparison.Ordinal);
            if (updated != txt)
            {
                File.WriteAllText(heapTraceC, updated);
            }
        }

        var arrayTotalSizeRx = new Regex(
            @"(TEAVM_ALIGN\([^;\n]*\(void\*\)\s*\(intptr_t\)\s*sizeof\(TeaVM_Array\)[^;\n]*,\s*)sizeof\(void\*\)");

        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string allocatorC = ResolveRuntimeCFile(runtimeClassesDir, "@uallocator.c", "Allocator.c");
        if (File.Exists(allocatorC))
        {
            string txt = File.ReadAllText(allocatorC);
            string updated = arrayTotalSizeRx.Replace(txt, "${1}8");
            if (updated != txt)
            {
                File.WriteAllText(allocatorC, updated);
            }
        }

        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (File.Exists(gcC))
        {
            string txt = File.ReadAllText(gcC);
            string updated = arrayTotalSizeRx.Replace(txt, "${1}8");
            if (updated != txt)
            {
                File.WriteAllText(gcC, updated);
            }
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
                if (updated != txt)
                {
                    File.WriteAllText(file, updated);
                }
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

    // TeaVM 0.14.1 C backend emits raw C shifts `(lhs << rhs)` and `(lhs >> rhs)`.
    // On x86_64, CPU shift instructions mask counts by & 31 / & 63, matching JLS §15.19;
    // on ARMv5TE, shift counts >= 32 or < 0 zero the result instead of wrapping.
    private static readonly Regex SafeSmallShiftRx = new(@"^INT32_C\((\d+)\)$", RegexOptions.Compiled);

    private static void FixTeaVmJavaShiftSemantics(string cOutDir)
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
            string updated = RewriteJavaShifts(txt);
            if (!string.Equals(updated, txt, StringComparison.Ordinal))
            {
                File.WriteAllText(file, updated);
            }
        }
    }

    private static string RewriteJavaShifts(string code) => RewriteShiftRange(code, 0, code.Length);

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
            char c = src[i];
            if (TrySkipLiteralOrComment(src, i, end, out int skipEnd))
            {
                i = skipEnd - 1;
                continue;
            }
            if (c != '(') continue;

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

    private static string ResolveRuntimeCFile(string runtimeClassesDir, string escapedName, string legacyName)
    {
        string escaped = Path.Combine(runtimeClassesDir, escapedName);
        return File.Exists(escaped) ? escaped : Path.Combine(runtimeClassesDir, legacyName);
    }

    // TeaVM 0.14.1 C backend GC bug fix: Object$Monitor pointers packed into TeaVM_Object.hash
    // (bit 0x80000000 set) were neither traced during GC marking nor updated during compaction.
    // Without this, any GC after creating a monitor (e.g. audio worker Thread lock) leaves a dangling
    // packed pointer in obj->hash that crashes/throws IllegalStateException on subsequent monitorEnterSync.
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

        if (modified)
        {
            File.WriteAllText(gcC, txt);
        }
    }

    // TeaVM 0.14.1 C backend GC bug fix: teavm_gc_fixHeap() only checked sfld_otr_GC_freeChunks > 0
    // and omitted checking currentChunk against currentChunkLimit. When an allocation exact-fits a
    // free chunk, currentChunk == currentChunkLimit points at the next live object, so System.gc()
    // overwrites its TeaVM_Object header/hash with {0, 0} and SIGSEGVs in GC_markObjectData.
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
        if (updated != txt)
        {
            File.WriteAllText(gcC, updated);
        }
    }

    // Couples TeaVM full garbage collection with native off-heap MidpImage reclamation so dead
    // lcdui.Image / M3G Image2D / Mascot Texture handles release their native RGB565/alpha memory.
    private static void HookNativeImageGc(string cOutDir)
    {
        string runtimeClassesDir = Path.Combine(cOutDir, "classes", "org", "teavm", "runtime");
        string gcC = ResolveRuntimeCFile(runtimeClassesDir, "@ug@uc.c", "GC.c");
        if (!File.Exists(gcC)) return;

        string lcduiDir = Path.Combine(cOutDir, "classes", "javax", "microedition", "lcdui");
        string imageH = Path.Combine(lcduiDir, "@uimage.h");
        if (!File.Exists(imageH))
        {
            imageH = Path.Combine(lcduiDir, "Image.h");
        }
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

        if (updated != txt)
        {
            File.WriteAllText(gcC, updated);
        }
    }

    private static bool CompactCallSitesIfObfuscated(string cOutDir)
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

    private static void StripDeadCallSites(string cOutDir)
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
                char c = txt[i];
                if (c == '"' || c == '\'')
                {
                    char q = c;
                    i++;
                    while (i < n)
                    {
                        if (txt[i] == '\\') { i += 2; continue; }
                        if (txt[i] == q) break;
                        i++;
                    }
                    continue;
                }
                if (c == '/' && i + 1 < n)
                {
                    if (txt[i + 1] == '/')
                    {
                        while (i < n && txt[i] != '\n') i++;
                        continue;
                    }
                    if (txt[i + 1] == '*')
                    {
                        i += 2;
                        while (i + 1 < n && !(txt[i] == '*' && txt[i + 1] == '/')) i++;
                        i++;
                        continue;
                    }
                }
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

    private static string StripCallSitesInBody(string src, int start, int end)
    {
        const string withMacro = "TEAVM_WITH_CALL_SITE_ID(";
        const string stmtMacro = "TEAVM_CALL_SITE(";
        var sb = new StringBuilder(end - start);
        var closeDepths = new Stack<int>();
        int parenDepth = 0;

        for (int i = start; i < end; i++)
        {
            char c = src[i];
            if (c == '"' || c == '\'')
            {
                char q = c;
                sb.Append(q);
                i++;
                while (i < end)
                {
                    char sc = src[i];
                    sb.Append(sc);
                    if (sc == '\\' && i + 1 < end)
                    {
                        i++;
                        sb.Append(src[i]);
                    }
                    else if (sc == q)
                    {
                        break;
                    }
                    i++;
                }
                continue;
            }

            if (c == 'T' && (i == start || !IsIdentChar(src[i - 1])))
            {
                if (i + withMacro.Length <= end && string.CompareOrdinal(src, i, withMacro, 0, withMacro.Length) == 0)
                {
                    int p = i + withMacro.Length;
                    int argDepth = 1;
                    while (p < end && argDepth > 0)
                    {
                        char pc = src[p];
                        if (pc == '"' || pc == '\'')
                        {
                            char q = pc;
                            p++;
                            while (p < end)
                            {
                                if (src[p] == '\\') { p += 2; continue; }
                                if (src[p] == q) break;
                                p++;
                            }
                        }
                        else if (pc == '(') argDepth++;
                        else if (pc == ')') argDepth--;
                        else if (pc == ',' && argDepth == 1) break;
                        p++;
                    }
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
                    int p = i + stmtMacro.Length;
                    int argDepth = 1;
                    while (p < end && argDepth > 0)
                    {
                        char pc = src[p];
                        if (pc == '"' || pc == '\'')
                        {
                            char q = pc;
                            p++;
                            while (p < end)
                            {
                                if (src[p] == '\\') { p += 2; continue; }
                                if (src[p] == q) break;
                                p++;
                            }
                        }
                        else if (pc == '(') argDepth++;
                        else if (pc == ')') argDepth--;
                        p++;
                    }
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
            if (modified)
            {
                File.WriteAllText(file, string.Join('\n', lines));
            }
        }
    }

    private static bool NeedsRebuild(string targetPath, IEnumerable<string> inputs)
    {
        if (!File.Exists(targetPath)) return true;
        DateTime targetUtc = File.GetLastWriteTimeUtc(targetPath);
        return inputs.Any(f => File.Exists(f) && File.GetLastWriteTimeUtc(f) > targetUtc);
    }

    public static (int ExitCode, string Stdout, string Stderr) RunProcess(
        string exe, IEnumerable<string> args, string workingDir,
        Dictionary<string, string>? envVars = null, bool throwOnError = true)
    {
        var psi = new ProcessStartInfo
        {
            FileName = exe,
            WorkingDirectory = workingDir,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true
        };
        foreach (var a in args) psi.ArgumentList.Add(a);
        if (envVars != null)
        {
            foreach (var kv in envVars) psi.Environment[kv.Key] = kv.Value;
        }

        using var proc = Process.Start(psi) ?? throw new InvalidOperationException($"Failed to start {exe}");
        var outTask = proc.StandardOutput.ReadToEndAsync();
        var errTask = proc.StandardError.ReadToEndAsync();
        proc.WaitForExit();
        string stdout = outTask.GetAwaiter().GetResult();
        string stderr = errTask.GetAwaiter().GetResult();

        if (throwOnError && proc.ExitCode != 0)
        {
            throw new InvalidOperationException(
                $"Command failed ({proc.ExitCode}): {exe} {string.Join(' ', args)}\nSTDOUT:\n{stdout}\nSTDERR:\n{stderr}");
        }
        return (proc.ExitCode, stdout, stderr);
    }
}
