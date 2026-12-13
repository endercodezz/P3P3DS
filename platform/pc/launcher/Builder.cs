using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace P3P3DS.Launcher;

// The settings file, launcher.json. Property names are the file format: renaming one loses the
// value people saved.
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

    internal static string Data => Environment.GetEnvironmentVariable(Product.DataVariable) is { Length: > 0 } data
        ? data : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), Product.DataFolder);
    internal static string Config => Path.Combine(Data, Product.SettingsFile);
    internal static string Log => Path.Combine(Data, Product.LogFile);
    internal string Folder => BuilderFolder.Length > 0 ? BuilderFolder : AppContext.BaseDirectory;
    internal string Exe => Path.Combine(Folder, Product.BuilderExe);
    internal string Target => Output.Length > 0 ? Output : Path.Combine(Data, Product.Homebrew);
    internal string Cache => Work.Length > 0 ? Work : Path.Combine(Data, Product.WorkFolder);

    internal static Settings Load() => File.Exists(Config)
        ? JsonSerializer.Deserialize(File.ReadAllText(Config), SettingsJson.Default.Settings) ?? new() : new();

    // Written to a temporary file and moved, so a crash never leaves half a settings file.
    internal void Save()
    {
        Directory.CreateDirectory(Data);
        File.WriteAllText(Config + ".tmp", JsonSerializer.Serialize(this, SettingsJson.Default.Settings));
        File.Move(Config + ".tmp", Config, true);
    }

    // The log moves to launcher.log.1 once it passes the limit, so it never grows without bound.
    internal static StreamWriter OpenLog()
    {
        Directory.CreateDirectory(Data);
        var log = new FileInfo(Log);
        if (log.Exists && log.Length > Product.LogLimit) log.MoveTo(Log + ".1", true);
        return new StreamWriter(Log, append: true) { AutoFlush = true };
    }
}

// Source-generated, so the settings file still loads in a trimmed or Native AOT build.
[JsonSourceGenerationOptions(RespectNullableAnnotations = true)]
[JsonSerializable(typeof(Settings))]
internal sealed partial class SettingsJson : JsonSerializerContext;

internal enum TaskKind { Build, Import, Export, Mod, Textures }

internal sealed record Request(TaskKind Kind, string Source = "", string Destination = "",
    bool Replace = false, int Size = Product.DefaultTextureSize)
{
    static string Required(string path, string name) =>
        Path.IsPathFullyQualified(path) ? path : throw new ArgumentException(T("PathRequired", name));

    static int InRange(int value, int min, int max, string name) =>
        value >= min && value <= max ? value : throw new ArgumentOutOfRangeException(name, T("Range", name, min, max));

    // The Builder's command line, one argument per item: nothing is joined or quoted by hand.
    internal List<string> Arguments(Settings s)
    {
        List<string> args = ["--cli", "--progress-json", "--no-update-check"];
        if (Kind is TaskKind.Build or TaskKind.Mod)
            args.AddRange(["--iso", Required(s.Iso, "ISO")]);
        if (Kind == TaskKind.Build)
        {
            if (s.CopyToSd) Required(s.Sd, "SD");
            if (!s.Target.EndsWith(Product.HomebrewExtension, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException(T("NeedTarget"));
            args.AddRange(["--out", Required(s.Target, "3DSX"), "--work", Required(s.Cache, T("Cache"))]);
            if (s.Tools.Length > 0) args.AddRange(["--devkitpro", Required(s.Tools, "devkitPro")]);
            if (InRange(s.Jobs, 0, Product.MaxJobs, T("Jobs")) > 0) args.AddRange(["--jobs", s.Jobs.ToString()]);
            return args;
        }
        args.Add(Kind switch
        {
            TaskKind.Import => "--import-save",
            TaskKind.Export => "--export-save",
            TaskKind.Mod => "--install-mod",
            TaskKind.Textures => "--install-texture-pack",
            _ => throw new ArgumentOutOfRangeException(nameof(Kind))
        });
        args.Add(Required(Source, T("Source")));
        if (Kind == TaskKind.Export) args.AddRange(["--to", Required(Destination, "SAVEDATA")]);
        else args.AddRange(["--sd", Required(s.Sd, "SD")]);
        if (Kind == TaskKind.Textures)
            args.AddRange(["--max-size", InRange(Size, Product.MinTextureSize, Product.MaxTextureSize, T("Maximum")).ToString()]);
        if (Kind is TaskKind.Mod or TaskKind.Textures) args.AddRange(["--work", Required(s.Cache, T("Cache"))]);
        if (Replace) args.Add("--replace");
        return args;
    }
}

// The Builder's --progress-json events, one JSON object per line, protocol 1:
// start, then progress / log / update, then done. Anything else is a protocol error.
internal sealed class Protocol
{
    internal string? Version, Latest, Output, Error;
    internal bool Complete;

    internal void Read(string line, Action<string, double> report)
    {
        if (line.Length > Product.ProtocolLineLimit) throw new InvalidDataException(T("BadEvent"));
        try { Apply(line, report); }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or KeyNotFoundException or FormatException)
        {
            throw new InvalidDataException(T("BadEvent"), ex);
        }
    }

    void Apply(string line, Action<string, double> report)
    {
        using var doc = JsonDocument.Parse(line);
        var e = doc.RootElement;
        string? Field(string name) => e.TryGetProperty(name, out var f) && f.ValueKind == JsonValueKind.String ? f.GetString() : null;
        var kind = Field("event");
        if (Complete || (Version == null) != (kind == "start"))
            throw new InvalidDataException(T("OrderError"));
        switch (kind)
        {
            case "start":
                if (e.GetProperty("protocol").GetInt32() != 1)
                    throw new InvalidDataException(T("ProtocolError"));
                Version = Field("builder") ?? throw new InvalidDataException(T("BadEvent"));
                break;
            case "progress":
                var eta = e.TryGetProperty("eta_seconds", out var t) && t.TryGetDouble(out double n) && n >= 0
                    ? " · " + T("ETA", n) : "";
                var fraction = e.GetProperty("fraction").GetDouble();
                report(Field("step") + eta, double.IsFinite(fraction) ? Math.Clamp(fraction, 0, 1) : 0);
                break;
            case "update": Latest = Field("version"); break;
            case "done":
                Complete = true;
                if (!e.GetProperty("ok").GetBoolean()) Error = Field("error") ?? T("BuilderError");
                Output = Field("output") ?? Field("folder") ?? Field("slot");
                Latest ??= Field("latest");
                break;
            case "log": break;
            default: throw new InvalidDataException(T("BadEvent"));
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
        // A relative Builder folder would resolve against the working directory: refuse it.
        if (!Path.IsPathFullyQualified(s.Exe) || !File.Exists(s.Exe)) throw new FileNotFoundException(T("NeedBuilder"));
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
        using var log = Settings.OpenLog();
        await log.WriteLineAsync($"{DateTime.Now:g} • {request.Kind}");
        using var process = Process.Start(info) ?? throw new IOException(T("LaunchError"));
        void Kill()
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        }
        using var cancel = token.Register(Kill);
        var stderr = Tail(process.StandardError, Product.StderrLimit);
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

    // The last characters of a stream: the end of an error report, without keeping all of it.
    internal static async Task<string> Tail(TextReader reader, int limit)
    {
        var buffer = new char[8192];
        var tail = new StringBuilder();
        int read;
        while ((read = await reader.ReadAsync(buffer)) > 0)
        {
            tail.Append(buffer, 0, read);
            if (tail.Length > limit) tail.Remove(0, tail.Length - limit);
        }
        return tail.ToString();
    }

    // Copies the image and the homebrew to the card through temporary files, then moves both,
    // so a cancelled or failed copy never leaves a half-written file under the real name.
    internal static async Task Install(Settings s, bool replace, CancellationToken token)
    {
        if (!Path.IsPathFullyQualified(s.Sd) || !Directory.Exists(s.Sd)) throw new IOException(T("NeedCard"));
        if (!Path.IsPathFullyQualified(s.Iso) || !File.Exists(s.Iso) ||
            !s.Iso.EndsWith(Product.IsoExtension, StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("NeedIso"));
        if (!Path.IsPathFullyQualified(s.Target) || !File.Exists(s.Target) ||
            !s.Target.EndsWith(Product.HomebrewExtension, StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("NeedBuild"));
        var files = new[] {
            (s.Iso, Path.Combine(s.Sd, Product.SdGameFolder, Path.GetFileName(s.Iso))),
            (s.Target, Path.Combine(s.Sd, Product.SdHomebrewFolder, Product.Homebrew))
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
