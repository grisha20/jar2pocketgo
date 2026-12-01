using System.Text;
using Jar2PocketGo.Config;
using Jar2PocketGo.Inspection;

namespace Jar2PocketGo.Codegen;

public static class BootstrapCodegen
{
    public static string GenerateBootstrapJava(JarInspectionResult info, BuildOptions opts, IReadOnlyList<string>? dynamicClasses = null)
    {
        var sb = new StringBuilder();
        sb.AppendLine("import jar2pocketgo.MidpRuntime;");
        sb.AppendLine("import jar2pocketgo.PakResources;");
        sb.AppendLine("import javax.microedition.midlet.MIDlet;");
        sb.AppendLine();
        sb.AppendLine("public final class BootstrapMain {");
        sb.AppendLine("    public static void main(String[] args) {");

        foreach (var kv in info.AppProperties)
        {
            sb.Append("        MidpRuntime.setAppProperty(\"");
            sb.Append(EscapeJava(kv.Key));
            sb.Append("\", \"");
            sb.Append(EscapeJava(kv.Value));
            sb.AppendLine("\");");
        }

        int scaleId = opts.ScaleMode switch
        {
            "center"   => 1,
            "rotate90" => 2,
            "stretch"  => 3,
            _          => 0
        };
        int softkeyId = opts.Softkeys switch
        {
            "siemens"  => 1,
            "motorola" => 2,
            _          => 0
        };

        sb.Append("        if (!MidpRuntime.initNative(\"");
        sb.Append(EscapeJava(info.MidletName));
        sb.Append($"\", {opts.Width}, {opts.Height}, {scaleId}, {softkeyId}, ");
        sb.Append($"{(opts.AudioEnabled ? 1 : 0)}, {(opts.MidiEnabled ? 1 : 0)}, {(opts.DebugHud ? 1 : 0)})) return;");
        sb.AppendLine();
        if (dynamicClasses != null)
        {
            foreach (string clsName in dynamicClasses)
            {
                if (string.IsNullOrWhiteSpace(clsName)) continue;
                sb.Append("        PakResources.registerClass(\"");
                sb.Append(EscapeJava(clsName));
                sb.Append("\", ");
                sb.Append(clsName);
                sb.Append(".class, new PakResources.ClassFactory() { public Object create() { return new ");
                sb.Append(clsName);
                sb.AppendLine("(); } });");
            }
        }
        if (info.Requires3D)
        {
            sb.AppendLine("        PakResources.registerClass(\"javax.microedition.m3g.Graphics3D\", javax.microedition.m3g.Graphics3D.class, null);");
        }
        sb.AppendLine("        MIDlet midlet = null;");
        sb.AppendLine("        try {");
        sb.Append("            midlet = new ");
        sb.Append(info.MidletClass);
        sb.AppendLine("();");
        sb.AppendLine("        } catch (Throwable ex) {");
        sb.AppendLine("            jar2pocketgo.NativeBridge.logOnce(2, \"MIDlet ctor failed: \" + ex.getClass().getName());");
        sb.AppendLine("            return;");
        sb.AppendLine("        }");
        sb.Append("        MidpRuntime.runMainLoop(\"");
        sb.Append(EscapeJava(info.MidletName));
        sb.Append($"\", {opts.Width}, {opts.Height}, {scaleId}, {softkeyId}, ");
        sb.Append($"{(opts.AudioEnabled ? 1 : 0)}, {(opts.MidiEnabled ? 1 : 0)}, {(opts.DebugHud ? 1 : 0)}, midlet);");
        sb.AppendLine();
        sb.AppendLine("    }");
        sb.AppendLine("}");
        return sb.ToString();
    }

    public static string GenerateConfigHeader(JarInspectionResult info, BuildOptions opts)
    {
        return $"""
            #ifndef GAME_CONFIG_GEN_H
            #define GAME_CONFIG_GEN_H

            #define GAME_TITLE "{EscapeC(info.MidletName)}"
            #define GAME_WIDTH {opts.Width}
            #define GAME_HEIGHT {opts.Height}
            #define GAME_HEAP_MB {opts.HeapMb}
            #define GAME_HAS_3D {(info.Requires3D ? 1 : 0)}

            #endif
            """;
    }

    private static string EscapeJava(string s) =>
        s.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\r", "").Replace("\n", "\\n");

    private static string EscapeC(string s) =>
        s.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\r", "").Replace("\n", " ");
}
