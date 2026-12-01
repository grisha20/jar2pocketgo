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

public sealed class RepoPaths
{
    public string ProjectRoot { get; }
    public string ZigExe { get; }
    public string SysrootDir { get; }
    public string GccLibDir { get; }
    public string TeavmCliJar { get; }
    public string TeavmInteropJar { get; }
    public string TeavmSpiFixJar { get; }
    public string CommonsCliJar { get; }
    public string RuntimeDir { get; }
    public string MidpShimsDir { get; }
    public string BuildDir { get; }
    public string QuirksJsonPath { get; }

    private RepoPaths(string root)
    {
        ProjectRoot = root;
        var parent = Directory.GetParent(root)?.FullName ?? root;
        ZigExe = FindFirstExisting(
            Path.Combine(parent, "tools", "zig-windows-x86_64-0.13.0", "zig.exe"),
            Path.Combine(parent, "tools", "zig", "zig")) ?? "zig";
        SysrootDir = Path.Combine(parent, "toolchain", "miyoo", "arm-miyoo-linux-uclibcgnueabi", "sysroot");
        GccLibDir = Path.Combine(parent, "toolchain", "miyoo", "lib", "gcc", "arm-miyoo-linux-uclibcgnueabi", "7.3.0");
        TeavmCliJar = Path.Combine(root, "toolchains", "teavm", "teavm-cli.jar");
        TeavmInteropJar = Path.Combine(root, "toolchains", "teavm", "teavm-interop.jar");
        TeavmSpiFixJar = Path.Combine(root, "toolchains", "teavm", "teavm-spi-fix.jar");
        CommonsCliJar = Path.Combine(root, "toolchains", "teavm", "commons-cli.jar");
        RuntimeDir = Path.Combine(root, "src", "Runtime");
        MidpShimsDir = Path.Combine(root, "src", "MidpShims");
        BuildDir = Path.Combine(root, "build");
        QuirksJsonPath = Path.Combine(root, "toolchains", "quirks.json");
    }

    private static string? FindFirstExisting(params string[] candidates)
    {
        foreach (var c in candidates)
        {
            if (File.Exists(c)) return c;
        }
        return null;
    }

    public static RepoPaths Discover()
    {
        string[] starts = { Directory.GetCurrentDirectory(), AppContext.BaseDirectory };
        foreach (var s in starts)
        {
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
