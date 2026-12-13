using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace P3P3DS.Launcher;

internal sealed class Settings
{
    public string Iso { get; set; } = "";
    public string Sd { get; set; } = "";
    public string Tools { get; set; } = "";
    public string BuilderFolder { get; set; } = "";
    public string Output { get; set; } = "";
    public string Work { get; set; } = "";
    public int Jobs { get; set; }
    public bool CopyToSd { get; set; }
    public bool AutoUpdate { get; set; } = true;
    public bool Motion { get; set; } = true;
    // Interface language: "" follows the system, otherwise a culture name such as "ru".
    public string Language { get; set; } = "";
    // The version that last ran: a different one means the launcher was just updated.
    public string Seen { get; set; } = "";

    internal static string Data => Environment.GetEnvironmentVariable("P3P3DS_LAUNCHER_DATA")
        ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "P3P3DS");
    internal static string Config => Path.Combine(Data, "launcher.json");
    internal static string Log => Path.Combine(Data, "launcher.log");
    internal string Folder => BuilderFolder.Length > 0 ? BuilderFolder : AppContext.BaseDirectory;
    internal string Exe => Path.Combine(Folder, OperatingSystem.IsWindows() ? "P3P3DS-Builder.exe" : "P3P3DS-Builder");
    internal string Target => Output.Length > 0 ? Output : Path.Combine(Data, "p3p3ds.3dsx");
    internal string Cache => Work.Length > 0 ? Work : Path.Combine(Data, "work");

    internal static Settings Load() => File.Exists(Config)
        ? JsonSerializer.Deserialize(File.ReadAllText(Config), SettingsJson.Default.Settings) ?? new() : new();

    internal void Save()
    {
        Directory.CreateDirectory(Data);
        File.WriteAllText(Config + ".tmp", JsonSerializer.Serialize(this, SettingsJson.Default.Settings));
        File.Move(Config + ".tmp", Config, true);
    }
}

// Source-generated, so the settings file still loads in a trimmed or Native AOT build.
[System.Text.Json.Serialization.JsonSerializable(typeof(Settings))]
internal sealed partial class SettingsJson : System.Text.Json.Serialization.JsonSerializerContext;

internal enum TaskKind { Build, Import, Export, Mod, Textures, Check }

internal sealed record Request(TaskKind Kind, string Source = "", string Destination = "",
    bool Replace = false, int Size = 512)
{
    internal List<string> Arguments(Settings s)
    {
        static string Required(string path, string name) =>
            Path.IsPathFullyQualified(path) ? path : throw new ArgumentException(T("PathRequired", name));

        List<string> args = ["--cli", "--progress-json"];
        if (Kind == TaskKind.Check)
        {
            args.Add("--check-update");
            return args;
        }
        args.Add("--no-update-check");
        if (Kind is TaskKind.Build or TaskKind.Mod)
            args.AddRange(["--iso", Required(s.Iso, "ISO")]);
        if (Kind == TaskKind.Build)
        {
            if (s.CopyToSd) Required(s.Sd, "SD");
            if (!s.Target.EndsWith(".3dsx", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException(T("NeedTarget"));
            args.AddRange(["--out", Required(s.Target, "3DSX"), "--work", Required(s.Cache, T("Cache"))]);
            if (s.Tools.Length > 0) args.AddRange(["--devkitpro", Required(s.Tools, "devkitPro")]);
            if (s.Jobs > 0) args.AddRange(["--jobs", s.Jobs.ToString()]);
            return args;
        }
        args.Add(Kind switch
        {
            TaskKind.Import => "--import-save",
            TaskKind.Export => "--export-save",
            TaskKind.Mod => "--install-mod",
            TaskKind.Textures => "--install-texture-pack",
            _ => throw new ArgumentOutOfRangeException()
        });
        args.Add(Required(Source, T("Source")));
        if (Kind == TaskKind.Export) args.AddRange(["--to", Required(Destination, "SAVEDATA")]);
        else args.AddRange(["--sd", Required(s.Sd, "SD")]);
        if (Kind == TaskKind.Textures) args.AddRange(["--max-size", Size.ToString()]);
        if (Kind is TaskKind.Mod or TaskKind.Textures) args.AddRange(["--work", Required(s.Cache, T("Cache"))]);
        if (Replace) args.Add("--replace");
        return args;
    }
}

internal sealed class Protocol
{
    internal string? Version, Latest, Output, Error;
    internal bool Complete;
    internal void Read(string line, Action<string, double> report)
    {
        using var doc = JsonDocument.Parse(line);
        var e = doc.RootElement;
        string? Field(string name) => e.TryGetProperty(name, out var f) ? f.GetString() : null;
        var kind = Field("event");
        if (Complete || (Version == null) != (kind == "start"))
            throw new InvalidDataException(T("OrderError"));
        switch (kind)
        {
            case "start":
                if (e.GetProperty("protocol").GetInt32() != 1)
                    throw new InvalidDataException(T("ProtocolError"));
                Version = Field("builder") ?? throw new InvalidDataException();
                break;
            case "progress":
                var eta = e.TryGetProperty("eta_seconds", out var t) && t.TryGetDouble(out double n) && n >= 0
                    ? " · " + T("ETA", n) : "";
                report(Field("step") + eta, Math.Clamp(e.GetProperty("fraction").GetDouble(), 0, 1));
                break;
            case "update": Latest = Field("version"); break;
            case "done":
                Complete = true;
                if (!e.GetProperty("ok").GetBoolean()) Error = Field("error") ?? T("BuilderError");
                Output = Field("output") ?? Field("folder") ?? Field("slot");
                Latest ??= Field("latest");
                break;
            case "log": break;
        }
    }
    internal void Finish(int exit)
    {
        if (!Complete || exit != 0 || Error != null)
            throw new InvalidDataException(Error ?? T("ExitError", exit));
    }
}

internal static class Builder
{
    internal static async Task<Protocol> Run(Settings s, Request request, Action<string, double> report,
        CancellationToken token)
    {
        var args = request.Arguments(s);
        if (!File.Exists(s.Exe)) throw new FileNotFoundException(T("NeedBuilder"));
        Directory.CreateDirectory(Settings.Data);
        var info = new ProcessStartInfo(s.Exe)
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8,
            CreateNoWindow = true,
            WorkingDirectory = Settings.Data
        };
        foreach (var arg in args) info.ArgumentList.Add(arg);
        using var log = new StreamWriter(Settings.Log, append: true) { AutoFlush = true };
        await log.WriteLineAsync($"{DateTime.Now:g} • {request.Kind}");
        using var process = Process.Start(info) ?? throw new IOException(T("LaunchError"));
        void Kill()
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        }
        using var cancel = token.Register(Kill);
        var stderr = process.StandardError.ReadToEndAsync();
        var protocol = new Protocol();
        try
        {
            while (await process.StandardOutput.ReadLineAsync(token) is { } line)
            {
                await log.WriteLineAsync(line);
                protocol.Read(line, report);
            }
            await process.WaitForExitAsync(token);
            token.ThrowIfCancellationRequested();
            protocol.Finish(process.ExitCode);
            return protocol;
        }
        finally
        {
            Kill();
            await log.WriteAsync(await stderr);
        }
    }

    internal static async Task Install(Settings s, bool replace, CancellationToken token)
    {
        if (!Path.IsPathFullyQualified(s.Sd) || !Directory.Exists(s.Sd)) throw new IOException(T("NeedCard"));
        if (!Path.IsPathFullyQualified(s.Iso) || !File.Exists(s.Iso) ||
            !s.Iso.EndsWith(".iso", StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("NeedIso"));
        if (!Path.IsPathFullyQualified(s.Target) || !File.Exists(s.Target) ||
            !s.Target.EndsWith(".3dsx", StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("NeedBuild"));
        var files = new[] {
            (s.Iso, Path.Combine(s.Sd, "p3p3ds", Path.GetFileName(s.Iso))),
            (s.Target, Path.Combine(s.Sd, "3ds", "p3p3ds.3dsx"))
        };
        var pending = new List<(string Temp, string Target)>();
        try
        {
            foreach (var (from, to) in files)
            {
                if (Path.GetFullPath(from) == Path.GetFullPath(to)) continue;
                if (!replace && File.Exists(to))
                    throw new IOException(T("Conflict", to));
                Directory.CreateDirectory(Path.GetDirectoryName(to)!);
                var temp = to + "." + Guid.NewGuid().ToString("N") + ".partial";
                await using var src = File.OpenRead(from);
                await using var dst = new FileStream(temp, FileMode.CreateNew, FileAccess.Write);
                pending.Add((temp, to));
                await src.CopyToAsync(dst, token);
            }
            token.ThrowIfCancellationRequested();
            foreach (var (temp, to) in pending) File.Move(temp, to, replace);
        }
        finally { foreach (var (temp, _) in pending) File.Delete(temp); }
    }
}
