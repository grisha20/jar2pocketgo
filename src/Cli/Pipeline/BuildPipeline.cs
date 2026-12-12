using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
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

        Console.WriteLine("[1/6] Preparing MIDP shims...");
        string shimsJar = EnsureMidpShims(paths, include3D: false);
        string? shims3DJar = info.Requires3D ? EnsureMidpShims(paths, include3D: true) : null;
        Console.WriteLine("[2/6] Preparing native runtime...");
        string runtimeLib = EnsureRuntimeLib(paths, opts.Target);
        string amrLib = EnsureAmrLib(paths, opts.Target);
        string? runtime3DLib = info.Requires3D ? Ensure3DLib(paths, opts.Target) : null;

        string workDir = Path.Combine(paths.BuildDir, "work", $"{slug}_{opts.Target}");
        if (Directory.Exists(workDir)) Directory.Delete(workDir, recursive: true);
        Directory.CreateDirectory(workDir);

        string gameDir = Path.Combine(opts.OutputDir, "games", slug);
        Directory.CreateDirectory(gameDir);
        Directory.CreateDirectory(Path.Combine(gameDir, "rms"));

        var utf8NoBom = new UTF8Encoding(false);
        // 1. Pack data.pak + icon.png + game.cfg
        Console.WriteLine("[3/6] Packing data.pak & sanitizing JAR...");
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
        Console.WriteLine("[4/6] Running TeaVM AOT -> C99...");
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

        TeaVmPostProcessor.Process(cOutDir);

        // 5. Compile TeaVM all.c and link with libmidp_sdl.a + libmidp_amr.a (+ libmidp_3d.a if 3D)
        Console.WriteLine(opts.Target == "miyoo" ? "[5/6] Compiling ARM binary..." : "[5/6] Compiling host binary...");
        string outBin = CompileAndLinkTarget(
            paths, opts.Target, info.Requires3D,
            cOutDir, workDir, cfgHeader,
            runtimeLib, amrLib, runtime3DLib, gameDir, slug);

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

        Console.WriteLine($"  compiling {jarName}...");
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

    private static void CleanStaleArchive(string objDir, string libOut)
    {
        if (File.Exists(libOut)) File.Delete(libOut);
        foreach (var staleObj in Directory.GetFiles(objDir, "*.o"))
        {
            File.Delete(staleObj);
        }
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
        string platFile = target == "miyoo"
            ? "platform_miyoo.c"
            : (OperatingSystem.IsWindows() ? "platform_host.c" : "platform_host_linux.c");
        cFiles.Add(Path.Combine(paths.RuntimeDir, "platform", platFile));

        if (!NeedsRebuild(libOut, cFiles.Concat(headers))) return libOut;

        CleanStaleArchive(objDir, libOut);
        Console.WriteLine($"  compiling libmidp_sdl.a ({cFiles.Count} files)...");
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
        var headers = Directory.GetFiles(paths.RuntimeDir, "*.h", SearchOption.AllDirectories);
        if (cppFiles.Length == 0) return libOut;
        if (!NeedsRebuild(libOut, cppFiles.Concat(headers))) return libOut;

        CleanStaleArchive(objDir, libOut);
        Console.WriteLine($"  compiling libmidp_3d.a ({cppFiles.Length} files)...");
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
                    "-Wno-bitwise-op-parentheses", "-Wno-shift-op-parentheses"
                });
            }
            else
            {
                args.AddRange(new[] { "-target", GetHostZigTarget(), "-std=c++17", "-O3", "-fno-exceptions", "-fno-rtti" });
            }
            args.AddRange(new[] { "-Wall", "-Wextra", "-Werror", "-I", paths.RuntimeDir });
            if (target == "miyoo")
            {
                string sr = paths.SysrootDir.Replace('\\', '/');
                args.AddRange(new[] { "-I", $"{sr}/usr/include" });
            }
            args.AddRange(new[] { "-c", cpp, "-o", obj });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
        }

        var arArgs = new List<string> { "ar", "rcs", libOut };
        arArgs.AddRange(objs);
        RunProcess(paths.ZigExe, arArgs, paths.ProjectRoot);
        return libOut;
    }

    public static string EnsureAmrLib(RepoPaths paths, string target)
    {
        string objDir = Path.Combine(paths.BuildDir, $"runtime_amr_{target}");
        Directory.CreateDirectory(objDir);
        string libOut = Path.Combine(objDir, "libmidp_amr.a");

        string amrRoot = Path.Combine(paths.RuntimeDir, "third_party", "opencore-amr");
        if (!Directory.Exists(amrRoot)) return libOut;

        var cppFiles = Directory.GetFiles(amrRoot, "*.cpp", SearchOption.AllDirectories)
            .OrderBy(p => p, StringComparer.Ordinal)
            .ToArray();
        var headers = Directory.GetFiles(amrRoot, "*.h", SearchOption.AllDirectories);
        if (cppFiles.Length == 0) return libOut;
        if (!NeedsRebuild(libOut, cppFiles.Concat(headers))) return libOut;

        CleanStaleArchive(objDir, libOut);
        Console.WriteLine($"  compiling libmidp_amr.a ({cppFiles.Length} files)...");

        string osclDir = Path.Combine(amrRoot, "oscl");
        string gsmBase = Path.Combine(amrRoot, "opencore", "codecs_v2", "audio", "gsm_amr");
        string decSrc = Path.Combine(gsmBase, "amr_nb", "dec", "src");
        string decInc = Path.Combine(gsmBase, "amr_nb", "dec", "include");
        string comInc = Path.Combine(gsmBase, "amr_nb", "common", "include");
        string comSrc = Path.Combine(gsmBase, "amr_nb", "common", "src");
        string comDecInc = Path.Combine(gsmBase, "common", "dec", "include");

        var objs = new List<string>();
        for (int i = 0; i < cppFiles.Length; i++)
        {
            string cpp = cppFiles[i];
            string obj = Path.Combine(objDir, Path.GetFileNameWithoutExtension(cpp) + ".o");
            objs.Add(obj);
            var args = new List<string> { "c++" };
            if (target == "miyoo")
            {
                args.AddRange(new[]
                {
                    "-target", "arm-linux-musleabi", "-mcpu=arm926ej_s", "-marm", "-mfloat-abi=soft",
                    "-DPV_CPU_ARCH_VERSION=5", "-DPV_COMPILER=1",
                    "-std=c++11", "-O2", "-fomit-frame-pointer", "-fno-exceptions", "-fno-rtti", "-fno-common", "-fno-PIC",
                    "-ffunction-sections", "-fdata-sections"
                });
            }
            else
            {
                args.AddRange(new[] { "-target", GetHostZigTarget(), "-std=c++11", "-O2", "-fno-exceptions", "-fno-rtti" });
            }
            args.AddRange(new[]
            {
                "-w",
                "-I", Path.Combine(amrRoot, "amrnb"),
                "-I", osclDir,
                "-I", decSrc,
                "-I", comInc,
                "-I", decInc,
                "-I", comDecInc,
                "-I", comSrc
            });
            if (target == "miyoo")
            {
                string sr = paths.SysrootDir.Replace('\\', '/');
                args.AddRange(new[] { "-I", $"{sr}/usr/include" });
            }
            args.AddRange(new[] { "-c", cpp, "-o", obj });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
            if ((i + 1) % 10 == 0 || i + 1 == cppFiles.Length)
                Console.WriteLine($"  ... AMR {i + 1}/{cppFiles.Length}");
        }

        var arArgs = new List<string> { "ar", "rcs", libOut };
        arArgs.AddRange(objs);
        RunProcess(paths.ZigExe, arArgs, paths.ProjectRoot);
        return libOut;
    }

    private static string GetHostZigTarget()
    {
        bool arm64 = RuntimeInformation.ProcessArchitecture == Architecture.Arm64;
        if (OperatingSystem.IsWindows())
            return arm64 ? "aarch64-windows" : "x86_64-windows";
        return arm64 ? "aarch64-linux-gnu" : "x86_64-linux-gnu";
    }

    private static List<string> BuildCFlags(RepoPaths paths, string target, bool isImageFile)
    {
        var args = new List<string> { "cc" };
        if (target == "miyoo")
        {
            args.AddRange(new[]
            {
                "-target", "arm-linux-musleabi", "-mcpu=arm926ej_s", "-marm", "-mfloat-abi=soft",
                "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-fomit-frame-pointer", "-fno-common", "-fno-PIC",
                "-ffunction-sections", "-fdata-sections",
                "-D_POSIX_C_SOURCE=200809L", "-D_GNU_SOURCE=1", "-D_REENTRANT",
                "-Wno-bitwise-op-parentheses", "-Wno-shift-op-parentheses"
            });
            if (isImageFile) args.Add("-Wno-macro-redefined");
        }
        else
        {
            args.AddRange(new[]
            {
                "-target", GetHostZigTarget(), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-D_POSIX_C_SOURCE=200809L"
            });
            if (!OperatingSystem.IsWindows())
            {
                args.AddRange(new[] { "-D_GNU_SOURCE=1", "-D_REENTRANT" });
            }
        }
        args.AddRange(new[] { "-I", paths.RuntimeDir });
        if (target == "miyoo")
        {
            string sr = paths.SysrootDir.Replace('\\', '/');
            args.AddRange(new[] { "-I", $"{sr}/usr/include", "-I", $"{sr}/usr/include/SDL" });
        }
        return args;
    }

    private static string ResolveSysrootLibFile(string sysrootDir, string fileName)
    {
        string usrLib = Path.Combine(sysrootDir, "usr", "lib", fileName);
        if (File.Exists(usrLib)) return usrLib.Replace('\\', '/');
        string rootLib = Path.Combine(sysrootDir, "lib", fileName);
        if (File.Exists(rootLib)) return rootLib.Replace('\\', '/');
        return usrLib.Replace('\\', '/');
    }

    private static string CompileAndLinkTarget(
        RepoPaths paths, string target, bool requires3D,
        string cOutDir, string workDir, string cfgHeader,
        string runtimeLib, string amrLib, string? runtime3DLib, string gameDir, string slug)
    {
        string allC = Path.Combine(cOutDir, "all.c");
        string impH = Path.Combine(paths.RuntimeDir, "core", "midp_teavm_imports.h");
        string imp3dH = Path.Combine(paths.RuntimeDir, "m3g", "midp_m3g_imports.h");

        if (target == "host")
        {
            string outExe = Path.Combine(gameDir, OperatingSystem.IsWindows() ? $"{slug}.exe" : slug);
            var args = new List<string>
            {
                "cc", "-target", GetHostZigTarget(), "-std=c11", "-O2", "-fwrapv", "-fno-strict-aliasing", "-ftrivial-auto-var-init=zero", "-fno-lto",
                "-Wno-parentheses-equality", "-Wno-incompatible-pointer-types-discards-qualifiers",
                "-include", impH, "-include", cfgHeader
            };
            if (!OperatingSystem.IsWindows())
            {
                args.Add("-D_GNU_SOURCE=1");
            }
            if (requires3D && File.Exists(imp3dH))
            {
                args.Add("-include");
                args.Add(imp3dH);
            }
            args.AddRange(new[] { allC, runtimeLib });
            if (File.Exists(amrLib)) args.Add(amrLib);
            if (requires3D && runtime3DLib != null && File.Exists(runtime3DLib)) args.Add(runtime3DLib);
            if (OperatingSystem.IsWindows())
                args.AddRange(new[] { "-luser32", "-lgdi32", "-lwinmm", "-lkernel32" });
            else
                args.AddRange(new[] { "-ldl", "-lpthread", "-lm" });
            args.AddRange(new[] { "-o", outExe });
            RunProcess(paths.ZigExe, args, paths.ProjectRoot);
            Console.WriteLine("[6/6] Finalizing host binary...");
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
                ResolveSysrootLibFile(paths.SysrootDir, "crt1.o"),
                ResolveSysrootLibFile(paths.SysrootDir, "crti.o"),
                $"{gl}/crtbegin.o",
                allObj.Replace('\\', '/'), runtimeLib.Replace('\\', '/')
            };
            if (File.Exists(amrLib))
                ldArgs.Add(amrLib.Replace('\\', '/'));
            if (requires3D && runtime3DLib != null && File.Exists(runtime3DLib))
                ldArgs.Add(runtime3DLib.Replace('\\', '/'));
            ldArgs.AddRange(new[]
            {
                "-L", $"{sr}/usr/lib", "-L", $"{sr}/lib", "-L", gl,
                "-lSDL", "-lpthread", "-lm", "-lc", "-lgcc",
                $"{gl}/crtend.o",
                ResolveSysrootLibFile(paths.SysrootDir, "crtn.o"),
                "-dynamic-linker", paths.DynamicLinker, "-s",
                "-o", outElf.Replace('\\', '/')
            });
            Console.WriteLine("[6/6] Linking Miyoo ELF...");
            RunProcess(paths.ZigExe, ldArgs, paths.ProjectRoot);
            return outElf;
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
