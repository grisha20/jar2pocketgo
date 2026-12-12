using System.Text.Json;

namespace Jar2PocketGo.Config;

public sealed record QuirkRule(
    string Name,
    string? MatchMidletClass,
    string? MatchNameContains,
    string? MatchApi,
    string? Screen,
    string? Scale,
    string? Softkeys,
    int? HeapMb,
    Dictionary<string, int>? Keys = null);

public sealed record BuildOptions(
    string JarPath,
    string? JadPath,
    string OutputDir,
    string Target,
    int Width,
    int Height,
    bool ScreenExplicit,
    string ScaleMode,
    bool ScaleExplicit,
    int HeapMb,
    bool HeapExplicit,
    string Softkeys,
    bool SoftkeysExplicit,
    bool AudioEnabled,
    bool MidiEnabled,
    bool DebugHud,
    bool Headless);

public sealed record EnvCheckItem(string Name, bool Ok, string Detail, bool RequiredForMiyoo, bool RequiredForHost);

public sealed class RepoPaths
{
    public string ProjectRoot { get; }
    public string SdkDir { get; }
    public string JavaExe { get; }
    public string JavacExe { get; }
    public string JarExe { get; }
    public string ZigExe { get; }
    public string MiyooToolchainRoot { get; }
    public string SysrootDir { get; }
    public string GccLibDir { get; }
    public string DynamicLinker { get; }
    public string TeavmCliJar { get; }
    public string TeavmInteropJar { get; }
    public string TeavmSpiFixJar { get; }
    public string CommonsCliJar { get; }
    public string RuntimeDir { get; }
    public string MidpShimsDir { get; }
    public string BuildDir { get; }
    public string QuirksJsonPath { get; }
    public string ProfilesJsonPath { get; }

    private RepoPaths(string root)
    {
        ProjectRoot = root;
        SdkDir = Path.Combine(root, ".sdk");
        ProfilesJsonPath = Path.Combine(root, "toolchains", "profiles.json");
        var parent = Directory.GetParent(root)?.FullName ?? root;

        string? profileJdkHome = ReadProfileString(ProfilesJsonPath, "java", "jdkHome");
        string? javaHome = ResolveJavaHome(SdkDir, profileJdkHome);
        JavaExe = ResolveJavaTool(javaHome, "java");
        JavacExe = ResolveJavaTool(javaHome, "javac");
        JarExe = ResolveJavaTool(javaHome, "jar");

        ZigExe = ResolveZig(SdkDir, parent);

        (MiyooToolchainRoot, SysrootDir, GccLibDir, DynamicLinker) = ResolveMiyooToolchain(SdkDir, parent);

        TeavmCliJar = Path.Combine(root, "toolchains", "teavm", "teavm-cli.jar");
        TeavmInteropJar = Path.Combine(root, "toolchains", "teavm", "teavm-interop.jar");
        TeavmSpiFixJar = Path.Combine(root, "toolchains", "teavm", "teavm-spi-fix.jar");
        CommonsCliJar = Path.Combine(root, "toolchains", "teavm", "commons-cli.jar");
        RuntimeDir = Path.Combine(root, "src", "Runtime");
        MidpShimsDir = Path.Combine(root, "src", "MidpShims");
        BuildDir = Path.Combine(root, "build");
        QuirksJsonPath = Path.Combine(root, "toolchains", "quirks.json");
    }

    public List<EnvCheckItem> CheckEnvironment()
    {
        bool sysrootValid = HasValidSysroot(SysrootDir);
        string? sysrootIssue = !string.IsNullOrEmpty(SysrootDir) && Directory.Exists(SysrootDir)
            ? DiagnoseSysrootIssue(SysrootDir)
            : null;
        string sysrootDetail = string.IsNullOrEmpty(SysrootDir)
            ? "(not found)"
            : (sysrootIssue != null ? $"{SysrootDir} ({sysrootIssue})" : SysrootDir);

        var items = new List<EnvCheckItem>
        {
            new("JDK (java)", IsExecutableAvailable(JavaExe), JavaExe, true, true),
            new("JDK (javac)", IsExecutableAvailable(JavacExe), JavacExe, true, true),
            new("JDK (jar)", IsExecutableAvailable(JarExe), JarExe, true, true),
            new("Zig 0.13", IsExecutableAvailable(ZigExe), ZigExe, true, true),
            new("TeaVM 0.14.1", File.Exists(TeavmCliJar) && File.Exists(TeavmSpiFixJar), TeavmCliJar, true, true),
            new("Miyoo Sysroot", sysrootValid && sysrootIssue == null, sysrootDetail, true, false),
            new("Miyoo GCC Lib", HasValidGccLib(GccLibDir), string.IsNullOrEmpty(GccLibDir) ? "(not found)" : GccLibDir, true, false),
            new("Miyoo DynLinker", !string.IsNullOrEmpty(DynamicLinker), DynamicLinker, true, false),
        };
        return items;
    }

    public void ValidateForTarget(string target)
    {
        if (target == "host" && !OperatingSystem.IsWindows() && !OperatingSystem.IsLinux())
        {
            throw new InvalidOperationException(
                "--target host is supported on Windows and Linux. On macOS, build with --target miyoo.");
        }

        var missing = CheckEnvironment()
            .Where(i => (target == "miyoo" ? i.RequiredForMiyoo : i.RequiredForHost) && !i.Ok)
            .ToList();

        if (missing.Count > 0)
        {
            string setupHint = OperatingSystem.IsWindows()
                ? "py scripts/setup_sdk.py"
                : "python3 scripts/setup_sdk.py";
            string details = string.Join(Environment.NewLine, missing.Select(m => $"  - {m.Name}: {m.Detail}"));
            throw new InvalidOperationException(
                $"Missing or broken SDK component(s) for --target {target}:{Environment.NewLine}{details}{Environment.NewLine}" +
                $"Run `{setupHint}` (or `{setupHint} --repair` for Windows symlinks), or set JAR2POCKETGO_ZIG / JAR2POCKETGO_MIYOO_TOOLCHAIN / JAVA_HOME.");
        }
    }

    private static string ExeName(string baseName) => OperatingSystem.IsWindows() ? baseName + ".exe" : baseName;

    private static string? ReadProfileString(string jsonPath, string section, string key)
    {
        try
        {
            if (!File.Exists(jsonPath)) return null;
            using var doc = JsonDocument.Parse(File.ReadAllText(jsonPath));
            if (doc.RootElement.TryGetProperty(section, out var sec) &&
                sec.TryGetProperty(key, out var val) &&
                val.ValueKind == JsonValueKind.String)
            {
                string? s = val.GetString();
                return string.IsNullOrWhiteSpace(s) ? null : s.Trim();
            }
        }
        catch { }
        return null;
    }

    private static string? ResolveJavaHome(string sdkDir, string? profileJdkHome)
    {
        var candidates = new List<string?>
        {
            Environment.GetEnvironmentVariable("JAR2POCKETGO_JAVA_HOME"),
            Environment.GetEnvironmentVariable("JAVA_HOME"),
            Path.Combine(sdkDir, "jdk"),
        };

        string sdkJdk = Path.Combine(sdkDir, "jdk");
        if (Directory.Exists(sdkJdk))
        {
            foreach (var sub in Directory.GetDirectories(sdkJdk).OrderBy(d => d, StringComparer.OrdinalIgnoreCase))
            {
                candidates.Add(sub);
                candidates.Add(Path.Combine(sub, "Contents", "Home"));
            }
        }

        if (!string.IsNullOrWhiteSpace(profileJdkHome))
            candidates.Add(profileJdkHome);

        foreach (var cand in candidates)
        {
            if (string.IsNullOrWhiteSpace(cand)) continue;
            string javacPath = Path.Combine(cand, "bin", ExeName("javac"));
            string javaPath = Path.Combine(cand, "bin", ExeName("java"));
            if (File.Exists(javacPath) && File.Exists(javaPath))
                return cand;
        }
        return null;
    }

    private static string ResolveJavaTool(string? javaHome, string toolName)
    {
        string exe = ExeName(toolName);
        if (!string.IsNullOrWhiteSpace(javaHome))
        {
            string full = Path.Combine(javaHome, "bin", exe);
            if (File.Exists(full)) return full;
        }
        return FindOnPath(exe) ?? toolName;
    }

    private static string ResolveZig(string sdkDir, string parentDir)
    {
        string exe = ExeName("zig");
        var candidates = new List<string?>
        {
            Environment.GetEnvironmentVariable("JAR2POCKETGO_ZIG"),
            Environment.GetEnvironmentVariable("ZIG_EXE"),
            Path.Combine(sdkDir, "zig", exe),
        };

        string sdkZig = Path.Combine(sdkDir, "zig");
        if (Directory.Exists(sdkZig))
        {
            foreach (var sub in Directory.GetDirectories(sdkZig).OrderBy(d => d, StringComparer.OrdinalIgnoreCase))
                candidates.Add(Path.Combine(sub, exe));
        }

        candidates.Add(Path.Combine(parentDir, "tools", "zig-windows-x86_64-0.13.0", "zig.exe"));
        candidates.Add(Path.Combine(parentDir, "tools", "zig", exe));
        string parentTools = Path.Combine(parentDir, "tools");
        if (Directory.Exists(parentTools))
        {
            foreach (var sub in Directory.GetDirectories(parentTools, "zig*").OrderBy(d => d, StringComparer.OrdinalIgnoreCase))
                candidates.Add(Path.Combine(sub, exe));
        }

        foreach (var c in candidates)
        {
            if (!string.IsNullOrWhiteSpace(c) && File.Exists(c))
                return c;
        }
        return FindOnPath(exe) ?? "zig";
    }

    private static (string Root, string Sysroot, string GccLib, string DynLinker) ResolveMiyooToolchain(string sdkDir, string parentDir)
    {
        string? envSysroot = Environment.GetEnvironmentVariable("JAR2POCKETGO_SYSROOT");
        string? envGccLib = Environment.GetEnvironmentVariable("JAR2POCKETGO_GCC_LIB");
        string? envLinker = Environment.GetEnvironmentVariable("JAR2POCKETGO_DYNAMIC_LINKER");

        if (!string.IsNullOrWhiteSpace(envSysroot) && HasValidSysroot(envSysroot))
        {
            string gcc = !string.IsNullOrWhiteSpace(envGccLib) ? envGccLib : "";
            string dl = !string.IsNullOrWhiteSpace(envLinker) ? envLinker : DetectDynamicLinker(envSysroot);
            return (Directory.GetParent(envSysroot)?.FullName ?? envSysroot, envSysroot, gcc, dl);
        }

        var rootCandidates = new List<string?>
        {
            Environment.GetEnvironmentVariable("JAR2POCKETGO_MIYOO_TOOLCHAIN"),
            Environment.GetEnvironmentVariable("MIYOO_TOOLCHAIN"),
            Path.Combine(sdkDir, "miyoo"),
            Path.Combine(parentDir, "toolchain", "miyoo"),
            "/opt/miyoo"
        };

        foreach (var rawRoot in rootCandidates)
        {
            if (string.IsNullOrWhiteSpace(rawRoot) || !Directory.Exists(rawRoot)) continue;

            // Check root directly, <root>/usr, and 1 nested wrapper directory (e.g. .sdk/miyoo/miyoo or /opt/miyoo/usr)
            var probeRoots = new List<string> { rawRoot, Path.Combine(rawRoot, "usr") };
            foreach (var sub in Directory.GetDirectories(rawRoot).OrderBy(d => d, StringComparer.OrdinalIgnoreCase))
            {
                string name = Path.GetFileName(sub);
                if (name.Contains("miyoo", StringComparison.OrdinalIgnoreCase) ||
                    name.Contains("sdk", StringComparison.OrdinalIgnoreCase) ||
                    name.Contains("toolchain", StringComparison.OrdinalIgnoreCase))
                {
                    probeRoots.Add(sub);
                    probeRoots.Add(Path.Combine(sub, "usr"));
                }
            }

            foreach (var root in probeRoots)
            {
                var found = ProbeMiyooRoot(root);
                if (found != null)
                {
                    string dl = !string.IsNullOrWhiteSpace(envLinker) ? envLinker : found.Value.DynLinker;
                    return (root, found.Value.Sysroot, found.Value.GccLib, dl);
                }
            }
        }

        string fallbackRoot = Path.Combine(parentDir, "toolchain", "miyoo");
        return (
            fallbackRoot,
            Path.Combine(fallbackRoot, "arm-miyoo-linux-uclibcgnueabi", "sysroot"),
            Path.Combine(fallbackRoot, "lib", "gcc", "arm-miyoo-linux-uclibcgnueabi", "7.3.0"),
            envLinker ?? "/lib/ld-uClibc.so.0"
        );
    }

    private static (string Sysroot, string GccLib, string DynLinker)? ProbeMiyooRoot(string root)
    {
        if (string.IsNullOrWhiteSpace(root) || !Directory.Exists(root)) return null;

        string[] preferredTriples =
        {
            "arm-miyoo-linux-uclibcgnueabi",
            "arm-miyoo-linux-musleabi",
            "arm-buildroot-linux-uclibcgnueabi",
            "arm-buildroot-linux-musleabi"
        };

        var triples = new List<string>(preferredTriples);
        try
        {
            foreach (var dir in Directory.GetDirectories(root))
            {
                string name = Path.GetFileName(dir);
                if (name.StartsWith("arm-", StringComparison.OrdinalIgnoreCase) && !triples.Contains(name, StringComparer.OrdinalIgnoreCase))
                    triples.Add(name);
            }
        }
        catch { }

        foreach (var triple in triples)
        {
            string sysroot = Path.Combine(root, triple, "sysroot");
            if (!HasValidSysroot(sysroot)) continue;

            string gccLib = FindGccLibDir(root, triple);
            if (!HasValidGccLib(gccLib)) continue;

            return (sysroot, gccLib, DetectDynamicLinker(sysroot));
        }

        return null;
    }

    private static string FindGccLibDir(string root, string triple)
    {
        string gccBase = Path.Combine(root, "lib", "gcc", triple);
        if (!Directory.Exists(gccBase)) return "";
        foreach (var verDir in Directory.GetDirectories(gccBase).OrderByDescending(d => d, StringComparer.OrdinalIgnoreCase))
        {
            if (HasValidGccLib(verDir)) return verDir;
        }
        return "";
    }

    private static bool HasValidSysroot(string sysroot) =>
        !string.IsNullOrWhiteSpace(sysroot) &&
        Directory.Exists(Path.Combine(sysroot, "usr", "include")) &&
        (File.Exists(Path.Combine(sysroot, "usr", "lib", "crt1.o")) ||
         File.Exists(Path.Combine(sysroot, "lib", "crt1.o")));

    private static bool IsValidElfFile(string path)
    {
        try
        {
            if (!File.Exists(path)) return false;
            using var fs = File.OpenRead(path);
            if (fs.Length <= 240) return false;
            Span<byte> hdr = stackalloc byte[4];
            return fs.Read(hdr) == 4 && hdr[0] == 0x7F && hdr[1] == (byte)'E' && hdr[2] == (byte)'L' && hdr[3] == (byte)'F';
        }
        catch
        {
            return false;
        }
    }

    private static string? DiagnoseSysrootIssue(string sysroot)
    {
        if (!HasValidSysroot(sysroot)) return null;
        string libDir = Path.Combine(sysroot, "lib");
        string usrLib = Path.Combine(sysroot, "usr", "lib");
        bool isMusl = sysroot.Contains("musl", StringComparison.OrdinalIgnoreCase);

        bool hasMuslSo = Directory.Exists(libDir) &&
            (Directory.GetFiles(libDir, "ld-musl-arm*.so*").Any(IsValidElfFile) ||
             (isMusl && IsValidElfFile(Path.Combine(libDir, "libc.so"))));
        bool hasSdlSo = IsValidElfFile(Path.Combine(usrLib, "libSDL.so"));
        bool hasVersionedSdl = Directory.Exists(usrLib) &&
            Directory.GetFiles(usrLib, "libSDL-1.2.so.*").Any(IsValidElfFile);

        if (isMusl && !hasMuslSo && !hasSdlSo &&
            (File.Exists(Path.Combine(usrLib, "libSDL.a")) || File.Exists(Path.Combine(usrLib, "libc.a"))))
        {
            return "static-only musl toolchain lacks shared .so libs; use default uclibc or dynamic buildroot musl";
        }

        if (!isMusl && !hasMuslSo && File.Exists(Path.Combine(usrLib, "libc.so")))
        {
            bool hasLibcSo1 = IsValidElfFile(Path.Combine(libDir, "libc.so.1")) ||
                              IsValidElfFile(Path.Combine(libDir, "libc.so.0"));
            if (!hasLibcSo1)
            {
                return "broken Windows symlink: lib/libc.so.1 is 0 bytes or missing; run `py scripts/setup_sdk.py --repair`";
            }
        }

        if (hasVersionedSdl && !hasSdlSo)
        {
            return "broken Windows symlink: usr/lib/libSDL.so is 0 bytes or missing; run `py scripts/setup_sdk.py --repair`";
        }

        return null;
    }

    private static bool HasValidGccLib(string gccLib) =>
        !string.IsNullOrWhiteSpace(gccLib) &&
        File.Exists(Path.Combine(gccLib, "crtbegin.o")) &&
        File.Exists(Path.Combine(gccLib, "libgcc.a"));

    private static string DetectDynamicLinker(string sysroot)
    {
        string libDir = Path.Combine(sysroot, "lib");
        if (Directory.Exists(libDir))
        {
            var muslLds = Directory.GetFiles(libDir, "ld-musl-arm*.so*").Where(IsValidElfFile).OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray();
            if (muslLds.Length > 0)
            {
                if (File.Exists(Path.Combine(libDir, "ld-musl-arm.so.1")))
                    return "/lib/ld-musl-arm.so.1";
                return "/lib/" + Path.GetFileName(muslLds[0]);
            }

            var uclibcLds = Directory.GetFiles(libDir, "ld-uClibc*.so*").Where(IsValidElfFile).OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray();
            if (uclibcLds.Length > 0)
            {
                if (File.Exists(Path.Combine(libDir, "ld-uClibc.so.1")))
                    return "/lib/ld-uClibc.so.1";
                if (File.Exists(Path.Combine(libDir, "ld-uClibc.so.0")))
                    return "/lib/ld-uClibc.so.0";
                return "/lib/" + Path.GetFileName(uclibcLds[0]);
            }
        }
        return sysroot.Contains("musl", StringComparison.OrdinalIgnoreCase)
            ? "/lib/ld-musl-arm.so.1"
            : "/lib/ld-uClibc.so.1";
    }

    private static string? FindOnPath(string exeName)
    {
        string? pathEnv = Environment.GetEnvironmentVariable("PATH");
        if (string.IsNullOrEmpty(pathEnv)) return null;
        foreach (var dir in pathEnv.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            try
            {
                string cand = Path.Combine(dir.Trim(), exeName);
                if (File.Exists(cand)) return cand;
            }
            catch { }
        }
        return null;
    }

    private static bool IsExecutableAvailable(string exePathOrName)
    {
        if (string.IsNullOrWhiteSpace(exePathOrName)) return false;
        if (Path.IsPathRooted(exePathOrName) || exePathOrName.Contains(Path.DirectorySeparatorChar) || exePathOrName.Contains('/'))
            return File.Exists(exePathOrName);
        return FindOnPath(ExeName(exePathOrName)) != null || FindOnPath(exePathOrName) != null;
    }

    public static RepoPaths Discover()
    {
        var starts = new List<string>();
        string? procDir = Path.GetDirectoryName(Environment.ProcessPath);
        if (!string.IsNullOrEmpty(procDir)) starts.Add(procDir);
        starts.Add(Directory.GetCurrentDirectory());
        if (!string.IsNullOrEmpty(AppContext.BaseDirectory)) starts.Add(AppContext.BaseDirectory);
        foreach (var s in starts)
        {
            if (string.IsNullOrWhiteSpace(s)) continue;
            var cur = new DirectoryInfo(s);
            while (cur != null)
            {
                if (File.Exists(Path.Combine(cur.FullName, "toolchains", "profiles.json")))
                    return new RepoPaths(cur.FullName);
                var sub = Path.Combine(cur.FullName, "jar2pocketgo");
                if (File.Exists(Path.Combine(sub, "toolchains", "profiles.json")))
                    return new RepoPaths(sub);
                cur = cur.Parent;
            }
        }
        throw new InvalidOperationException("Cannot locate jar2pocketgo root directory.");
    }

    public List<QuirkRule> LoadQuirks()
    {
        var list = new List<QuirkRule>();
        if (!File.Exists(QuirksJsonPath)) return list;
        using var doc = JsonDocument.Parse(File.ReadAllText(QuirksJsonPath));
        if (!doc.RootElement.TryGetProperty("profiles", out var arr)) return list;
        foreach (var el in arr.EnumerateArray())
        {
            Dictionary<string, int>? keys = null;
            if (el.TryGetProperty("keys", out var kObj) && kObj.ValueKind == JsonValueKind.Object)
            {
                keys = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
                foreach (var prop in kObj.EnumerateObject())
                {
                    if (prop.Value.ValueKind == JsonValueKind.Number && prop.Value.TryGetInt32(out int code))
                    {
                        keys[prop.Name] = code;
                    }
                }
            }
            list.Add(new QuirkRule(
                el.TryGetProperty("name", out var n) ? n.GetString() ?? "" : "",
                el.TryGetProperty("matchMidletClass", out var mc) ? mc.GetString() : null,
                el.TryGetProperty("matchNameContains", out var mn) ? mn.GetString() : null,
                el.TryGetProperty("matchApi", out var ma) ? ma.GetString() : null,
                el.TryGetProperty("screen", out var sc) ? sc.GetString() : null,
                el.TryGetProperty("scale", out var sl) ? sl.GetString() : null,
                el.TryGetProperty("softkeys", out var sk) ? sk.GetString() : null,
                el.TryGetProperty("heapMb", out var hp) ? hp.GetInt32() : null,
                keys));
        }
        return list;
    }
}

public static class ConfigTemplates
{
    public static string Slugify(string name)
    {
        var sb = new System.Text.StringBuilder();
        bool lastUnderscore = false;
        foreach (char c in name.ToLowerInvariant())
        {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            {
                sb.Append(c);
                lastUnderscore = false;
            }
            else if (!lastUnderscore && sb.Length > 0)
            {
                sb.Append('_');
                lastUnderscore = true;
            }
        }
        var res = sb.ToString().Trim('_');
        return string.IsNullOrEmpty(res) ? "j2me_game" : res;
    }

    public static string GenerateGameCfg(BuildOptions opts, Dictionary<string, int>? keyOverrides = null)
    {
        var sb = new System.Text.StringBuilder($"""
            # Generated by jar2pocketgo
            width={opts.Width}
            height={opts.Height}
            scale={opts.ScaleMode}
            softkeys={opts.Softkeys}
            audio={(opts.AudioEnabled ? "on" : "off")}
            midi={(opts.MidiEnabled ? "on" : "off")}
            debug_hud={(opts.DebugHud ? 1 : 0)}
            """);
        if (keyOverrides != null && keyOverrides.Count > 0)
        {
            foreach (var kv in keyOverrides)
            {
                sb.AppendLine().Append(kv.Key).Append('=').Append(kv.Value);
            }
        }
        return sb.ToString();
    }

    public static string GenerateGMenu2x(string title, string slug, bool requires3D = false)
    {
        int clockMhz = requires3D ? 702 : 600;
        return $"""
            title={title}
            description=J2ME game (jar2pocketgo)
            exec=/mnt/games/{slug}/{slug}.elf
            workdir=/mnt/games/{slug}
            icon=/mnt/games/{slug}/icon.png
            clock={clockMhz}
            """;
    }
}
