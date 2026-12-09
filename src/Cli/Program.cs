using Jar2PocketGo.Config;
using Jar2PocketGo.Inspection;
using Jar2PocketGo.Pipeline;

namespace Jar2PocketGo;

public static class Program
{
    public static int Main(string[] args)
    {
        if (args.Length == 0 || args[0] is "-h" or "--help")
        {
            PrintUsage();
            return 0;
        }

        try
        {
            var paths = RepoPaths.Discover();
            return args[0] switch
            {
                "doctor"     => RunDoctor(paths),
                "inspect"    => RunInspect(args),
                "build"      => RunBuild(paths, args),
                "test-suite" => RunTestSuite(paths, args),
                _ => UnknownCommand(args[0])
            };
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"[ERROR] {ex.Message}");
            return 1;
        }
    }

    private static int UnknownCommand(string cmd)
    {
        Console.Error.WriteLine($"Unknown command: {cmd}");
        PrintUsage();
        return 1;
    }

    private static void PrintUsage()
    {
        Console.WriteLine("""
            jar2pocketgo — J2ME (.jar/.jad) -> AOT ELF/EXE converter for PocketGo / MiyooCFW

            Usage:
              jar2pocketgo doctor
              jar2pocketgo inspect <game.jar> [--jad <game.jad>]
              jar2pocketgo build <game.jar> -o <outDir> [options]
              jar2pocketgo test-suite [--target host|miyoo]

            Options:
              --jad <file.jad>        Optional JAD descriptor
              -o, --out <dir>         Output directory (default: ./out/<slug>)
              --target host|miyoo     Build target (default: host)
              --screen WxH            Virtual screen size (e.g. 240x320, 176x220)
              --scale fit|center|rotate90|stretch
              --heap-mb <N>           TeaVM max heap in MB (default: 6)
              --softkeys nokia|siemens|motorola
              --no-audio              Disable audio mixer
              --no-midi               Disable MIDI synth
              --debug-hud             Enable FPS/heap/native pool HUD
            """);
    }

    private static int RunDoctor(RepoPaths paths)
    {
        Console.WriteLine($"Project root: {paths.ProjectRoot}");
        Console.WriteLine($"Local SDK:    {paths.SdkDir}");
        Console.WriteLine();
        var items = paths.CheckEnvironment();
        foreach (var item in items)
        {
            string tag = item.Ok ? "[OK]     " : "[MISSING]";
            Console.WriteLine($"  {tag} {item.Name,-16} {item.Detail}");
        }
        bool miyooReady = items.Where(i => i.RequiredForMiyoo).All(i => i.Ok);
        bool hostSupported = OperatingSystem.IsWindows() || OperatingSystem.IsLinux();
        bool hostReady = hostSupported && items.Where(i => i.RequiredForHost).All(i => i.Ok);
        Console.WriteLine();
        Console.WriteLine($"Ready for --target miyoo: {(miyooReady ? "YES" : "NO")}");
        Console.WriteLine($"Ready for --target host:  {(hostReady ? "YES" : (hostSupported ? "NO" : "Windows/Linux only"))}");
        if (!miyooReady)
        {
            string hint = OperatingSystem.IsWindows() ? "py scripts/setup_sdk.py" : "python3 scripts/setup_sdk.py";
            Console.WriteLine($"Tip: run `{hint}` to auto-download missing SDK components.");
            return 1;
        }
        return 0;
    }

    private static int RunInspect(string[] args)
    {
        if (args.Length < 2) throw new ArgumentException("Missing <game.jar>");
        string jar = args[1];
        string? jad = null;
        for (int i = 2; i + 1 < args.Length; i++)
        {
            if (args[i] == "--jad") jad = args[++i];
        }

        var info = JarInspector.Inspect(jar, jad);
        Console.WriteLine($"MIDlet-Name:   {info.MidletName}");
        Console.WriteLine($"MIDlet-1:      {info.MidletClass}");
        Console.WriteLine($"MIDlet-Icon:   {info.IconPath ?? "(none -> default 32x32)"}");
        Console.WriteLine($"Classes:       {info.ClassCount} (major {info.MinClassMajor}..{info.MaxClassMajor})");
        Console.WriteLine($"Resources:     {info.ResourceCount}");
        Console.WriteLine($"JSR/RET ops:   {info.JsrRetCount}");
        Console.WriteLine($"getResource:   {info.GetResourceCallSites} sites");
        Console.WriteLine($"Screen guess:  {info.SuggestedResolution}");
        Console.WriteLine($"Detected APIs: {(info.DetectedApis.Count > 0 ? string.Join(", ", info.DetectedApis.OrderBy(s => s)) : "CLDC only")}");
        Console.WriteLine($"Requires 3D:   {info.Requires3D}");
        Console.WriteLine($"Verdict:       {info.Verdict}");
        return 0;
    }

    private static int RunBuild(RepoPaths paths, string[] args)
    {
        if (args.Length < 2) throw new ArgumentException("Missing <game.jar>");
        string jar = args[1];
        string? jad = null;
        string? outDir = null;
        string target = "host";
        int width = 240, height = 320;
        bool screenExplicit = false;
        string scale = "fit";
        bool scaleExplicit = false;
        int heapMb = 6;
        bool heapExplicit = false;
        string softkeys = "nokia";
        bool softkeysExplicit = false;
        bool audio = true, midi = true, debugHud = false;

        for (int i = 2; i < args.Length; i++)
        {
            string a = args[i];
            if ((a == "-o" || a == "--out") && i + 1 < args.Length) outDir = args[++i];
            else if (a == "--jad" && i + 1 < args.Length) jad = args[++i];
            else if (a == "--target" && i + 1 < args.Length) target = args[++i].ToLowerInvariant();
            else if (a == "--screen" && i + 1 < args.Length)
            {
                if (!BuildPipeline.TryParseResolution(args[++i], out width, out height))
                    throw new ArgumentException("Invalid --screen format, expected WxH");
                screenExplicit = true;
            }
            else if (a == "--scale" && i + 1 < args.Length) { scale = args[++i].ToLowerInvariant(); scaleExplicit = true; }
            else if (a == "--heap-mb" && i + 1 < args.Length) { heapMb = int.Parse(args[++i]); heapExplicit = true; }
            else if (a == "--softkeys" && i + 1 < args.Length) { softkeys = args[++i].ToLowerInvariant(); softkeysExplicit = true; }
            else if (a == "--no-audio") audio = false;
            else if (a == "--no-midi") midi = false;
            else if (a == "--debug-hud") debugHud = true;
            else throw new ArgumentException($"Unknown option: {a}");
        }

        if (target != "host" && target != "miyoo")
            throw new ArgumentException("--target must be host or miyoo");

        var previewInfo = JarInspector.Inspect(jar, jad);
        if (!screenExplicit && BuildPipeline.TryParseResolution(previewInfo.SuggestedResolution, out int gw, out int gh))
        {
            width = gw;
            height = gh;
        }
        outDir = Path.GetFullPath(outDir ?? Path.Combine(Directory.GetCurrentDirectory(), "out", ConfigTemplates.Slugify(previewInfo.MidletName)));
        jar = Path.GetFullPath(jar);
        if (jad != null) jad = Path.GetFullPath(jad);

        var opts = new BuildOptions(
            jar, jad, outDir, target,
            width, height, screenExplicit,
            scale, scaleExplicit,
            heapMb, heapExplicit,
            softkeys, softkeysExplicit,
            audio, midi, debugHud, false);

        BuildPipeline.Build(paths, opts);
        return 0;
    }

    private static int RunTestSuite(RepoPaths paths, string[] args)
    {
        string target = "host";
        for (int i = 1; i + 1 < args.Length; i++)
        {
            if (args[i] == "--target") target = args[++i].ToLowerInvariant();
        }
        paths.ValidateForTarget(target);

        string testsRoot = Path.Combine(paths.ProjectRoot, "tests", "synthetic-midlets");
        if (!Directory.Exists(testsRoot))
            throw new DirectoryNotFoundException(testsRoot);

        string shimsJar = BuildPipeline.EnsureMidpShims(paths, include3D: false);
        string shims3DJar = BuildPipeline.EnsureMidpShims(paths, include3D: true);
        var testDirs = Directory.GetDirectories(testsRoot).OrderBy(d => d, StringComparer.Ordinal).ToArray();
        int passed = 0;

        foreach (var td in testDirs)
        {
            string name = Path.GetFileName(td);
            var javaFiles = Directory.GetFiles(td, "*.java", SearchOption.AllDirectories);
            if (javaFiles.Length == 0) continue;

            Console.WriteLine($"=== Test MIDlet: {name} ({target}) ===");
            string jarWork = Path.Combine(paths.BuildDir, "test_jars", name);
            string clsDir = Path.Combine(jarWork, "classes");
            if (Directory.Exists(jarWork)) Directory.Delete(jarWork, recursive: true);
            Directory.CreateDirectory(clsDir);

            string cp = File.Exists(shims3DJar) ? $"{shimsJar}{Path.PathSeparator}{shims3DJar}" : shimsJar;
            BuildPipeline.RunProcess(paths.JavacExe, new[]
            {
                "--release", "8", "-encoding", "UTF-8", "-Xlint:-options",
                "-cp", cp, "-d", clsDir
            }.Concat(javaFiles), paths.ProjectRoot);

            string resDir = Path.Combine(td, "res");
            if (Directory.Exists(resDir))
            {
                foreach (var rf in Directory.GetFiles(resDir, "*", SearchOption.AllDirectories))
                {
                    string rel = Path.GetRelativePath(resDir, rf);
                    string dst = Path.Combine(clsDir, rel);
                    Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                    File.Copy(rf, dst, overwrite: true);
                }
            }

            string manifestPath = Path.Combine(td, "MANIFEST.MF");
            string jarPath = Path.Combine(jarWork, $"{name}.jar");
            BuildPipeline.RunProcess(paths.JarExe, new[] { "cfm", jarPath, manifestPath, "-C", clsDir, "." }, paths.ProjectRoot);

            string outDir = Path.Combine(paths.BuildDir, "test_out", $"{name}_{target}");
            var opts = new BuildOptions(
                jarPath, null, outDir, target,
                240, 320, false,
                "fit", false,
                6, false,
                "nokia", false,
                true, true, true, true);

            var res = BuildPipeline.Build(paths, opts);
            if (target == "host")
            {
                string bmpOut = Path.Combine(res.GameDir, "frame.bmp");
                var env = new Dictionary<string, string>
                {
                    ["MIDP_HEADLESS"] = "1",
                    ["MIDP_HEADLESS_FRAMES"] = "12",
                    ["MIDP_DUMP_BMP"] = bmpOut
                };
                var run = BuildPipeline.RunProcess(res.BinaryPath, Array.Empty<string>(), res.GameDir, env, throwOnError: false);
                Console.WriteLine(run.Stdout.TrimEnd());
                if (!string.IsNullOrWhiteSpace(run.Stderr)) Console.WriteLine(run.Stderr.TrimEnd());
                if (run.ExitCode != 0)
                    throw new InvalidOperationException($"Host test {name} exited with {run.ExitCode}");
                if (!File.Exists(bmpOut))
                    throw new InvalidOperationException($"Missing screenshot dump {bmpOut}");
                Console.WriteLine($"[PASS] {name} -> {bmpOut}");
            }
            else
            {
                if (!File.Exists(res.BinaryPath))
                    throw new InvalidOperationException($"Missing ELF {res.BinaryPath}");
                Console.WriteLine($"[PASS] {name} ELF -> {res.BinaryPath} ({new FileInfo(res.BinaryPath).Length} bytes)");
            }
            passed++;
        }

        Console.WriteLine($"Test suite complete: {passed} MIDlet(s) passed for target={target}.");
        return 0;
    }
}
