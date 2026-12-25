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
    // The console's address for FTP, as ftpd shows it.
    public string Console { get; set; } = "";
    // The console has the game image already: never send it.
    public bool KeepImage { get; set; }
    public string Tools { get; set; } = "";
    public string BuilderFolder { get; set; } = "";
    public string Output { get; set; } = "";
    // A finished .3dsx to copy or send instead of the last build made here ("").
    public string Ready { get; set; } = "";
    public string Work { get; set; } = "";
    public int Jobs { get; set; }
    public bool CopyToSd { get; set; }
    // A fan translation of the Builder's catalog ("": the original) and its unpacked package.
    public string Translation { get; set; } = "";
    public string TranslationFolder { get; set; } = "";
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
    internal string Folder => BuilderFolder.Length > 0 ? BuilderFolder : Product.BuilderFolder;
    internal string Exe => Path.Combine(Folder, Product.BuilderExe);
    internal string Target => Output.Length > 0 ? Output : Path.Combine(Data, Product.Homebrew);
    // What goes to the card or the console. A chosen file is only read: builds write to Target.
    internal string Game => Ready.Length > 0 ? Ready : Target;
    internal bool HasGame => Path.IsPathFullyQualified(Game) && File.Exists(Game) &&
        Game.EndsWith(Product.HomebrewExtension, StringComparison.OrdinalIgnoreCase);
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

    // The end of the log, also while a task is writing it.
    internal static string ReadLog(int lines)
    {
        if (!File.Exists(Log)) return "";
        using var reader = new StreamReader(new FileStream(Log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete));
        var last = new Queue<string>();
        while (reader.ReadLine() is { } line)
        {
            if (last.Count == lines) last.Dequeue();
            last.Enqueue(line);
        }
        return string.Join("\n", last);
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

internal enum TaskKind { Build, Import, Export, Mod, Textures, Translations, Mods, Arrange }

// One entry of the Builder's --list-translations.
internal sealed record Translation(string Id, string Language, string Team, string Version, string Page)
{
    internal string Title => $"{Language} {Version} · {Team}";
}

// One entry of --list-mods, the lowest first. Without an id: mods/bind was not made by this Builder.
internal sealed record ModPackage(string Id, string Name);

// Arrange: Source holds the ids of the mods to keep, the lowest first, joined by commas.
internal sealed record Request(TaskKind Kind, string Source = "", string Destination = "",
    bool Replace = false, int Size = Product.DefaultTextureSize)
{
    // Lists run beside a task, which owns the log.
    internal bool Lists => Kind is TaskKind.Translations or TaskKind.Mods;

    static string Required(string path, string name) =>
        Path.IsPathFullyQualified(path) ? path : throw new ArgumentException(T("PathRequired", name));

    static int InRange(int value, int min, int max, string name) =>
        value >= min && value <= max ? value : throw new ArgumentOutOfRangeException(name, T("Range", name, min, max));

    // The Builder's command line, one argument per item: nothing is joined or quoted by hand.
    internal List<string> Arguments(Settings s)
    {
        List<string> args = ["--cli", "--progress-json", "--no-update-check"];
        if (Kind == TaskKind.Translations) return [.. args, "--list-translations"];
        if (Kind == TaskKind.Mods) return [.. args, "--list-mods", "--sd", Required(s.Sd, "SD")];
        if (Kind == TaskKind.Arrange)
            return [.. args, "--arrange-mods", Source, "--iso", Required(s.Iso, "ISO"), "--sd", Required(s.Sd, "SD"), "--work", Required(s.Cache, T("Cache"))];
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
            if (s.Translation.Length > 0)
            {
                // Its game files go to the card with the build: one without the other shows mixed text.
                args.AddRange(["--translation", s.Translation, "--translation-package", Required(s.TranslationFolder, T("TranslationFolder")),
                    "--sd", Required(s.Sd, "SD")]);
                if (Replace) args.Add("--replace");
            }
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
    internal readonly List<Translation> Translations = [];
    internal readonly List<ModPackage> Mods = [];

    // The Builder speaks English; its steps and the errors a user can fix are translated here.
    // A step of another Builder version is shown as it came. The launcher tests compare this
    // list with the texts in pipeline.cpp.
    internal static readonly Dictionary<string, string> Steps = new()
    {
        ["Reading the game image"] = "StepRead", ["Decrypting the game executable"] = "StepDecrypt",
        ["Applying the translation"] = "StepTranslation", ["Translating the game code to C++"] = "StepGenerate",
        ["Compiling the game code for the 3DS"] = "StepCompile", ["Linking"] = "StepLink",
        ["Packaging p3p3ds.3dsx"] = "StepPackage", ["Installing the translation's files"] = "StepFiles", ["Done"] = "StepDone"
    };
    internal static string Step(string step) => Steps.TryGetValue(step, out var key) ? T(key) : step;
    internal static string Eta(double seconds) => seconds < 90 ? T("ETA", seconds) : T("ETAMinutes", Math.Round(seconds / 60));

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
                    ? " · " + Eta(n) : "";
                var fraction = e.GetProperty("fraction").GetDouble();
                report(Step(Field("step") ?? "") + eta, double.IsFinite(fraction) ? Math.Clamp(fraction, 0, 1) : 0);
                break;
            case "translation":
                Translations.Add(new(Field("id") ?? throw new InvalidDataException(T("BadEvent")), Field("language") ?? "",
                    Field("team") ?? "", Field("version") ?? "", Field("page") ?? ""));
                break;
            case "mod":
                Mods.Add(new(Field("id") ?? throw new InvalidDataException(T("BadEvent")), Field("name") ?? ""));
                break;
            case "update": Latest = Field("version"); break;
            case "done":
                Complete = true;
                if (!e.GetProperty("ok").GetBoolean()) Error = Field("reason") switch
                {
                    "occupied" => T("Occupied"),
                    "devkitpro" => T("NeedDevkitPro", Field("error")),
                    _ => Field("error") ?? T("BuilderError")
                };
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
        using var log = request.Lists ? StreamWriter.Null : Settings.OpenLog();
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

    // Checks the card before a build or a copy. Returns where the image goes; null: the card already
    // holds this very image. The console starts the first .iso it finds, whatever its name
    // (platform/3ds/main.cpp, find_iso), so another image is replaced where it is, with the user's
    // permission. The homebrew is our own build output, so a new one always takes the place of the old.
    internal static async Task<string?> NeedsImage(Settings s, bool replace, Action<double> report, CancellationToken token)
    {
        if (!Path.IsPathFullyQualified(s.Sd) || !Directory.Exists(s.Sd)) throw new IOException(T("NeedCard"));
        if (!Path.IsPathFullyQualified(s.Iso) || !File.Exists(s.Iso) ||
            !s.Iso.EndsWith(Product.IsoExtension, StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("NeedIso"));
        var folder = Path.Combine(s.Sd, Product.SdGameFolder);
        var to = Path.Combine(folder, Path.GetFileName(s.Iso));
        if (!Directory.Exists(folder)) return to;
        var images = Directory.EnumerateFiles(folder).Where(f => !Path.GetFileName(f).StartsWith("._") &&
            f.EndsWith(Product.IsoExtension, StringComparison.OrdinalIgnoreCase)).Order(StringComparer.Ordinal).ToList();
        foreach (var image in images)
            if (await SameFile(s.Iso, image, report, token)) return null;
        if (images.Count == 0) return to;
        if (!File.Exists(to)) to = images[0];
        return replace ? to : throw new IOException(T("Conflict", to));
    }

    // Our copies keep the source's time, so a repeat needs no reading. A file with another time
    // is compared byte by byte (FAT has no time zone: its times may move by an hour).
    static async Task<bool> SameFile(string a, string b, Action<double> report, CancellationToken token)
    {
        if (Path.GetFullPath(a) == Path.GetFullPath(b)) return true;
        long size = new FileInfo(a).Length;
        if (size != new FileInfo(b).Length) return false;
        if ((File.GetLastWriteTimeUtc(a) - File.GetLastWriteTimeUtc(b)).Duration() <= TimeSpan.FromSeconds(2)) return true;
        await using var left = File.OpenRead(a);
        await using var right = File.OpenRead(b);
        byte[] one = new byte[Product.CopyBlock], two = new byte[Product.CopyBlock];
        for (long done = 0; done < size;)
        {
            int read = await left.ReadAtLeastAsync(one, one.Length, false, token);
            if (read == 0 || read != await right.ReadAtLeastAsync(two, two.Length, false, token) ||
                !one.AsSpan(0, read).SequenceEqual(two.AsSpan(0, read))) return false;
            report((double)(done += read) / size);
        }
        return true;
    }

    // Copies the image (to the path from NeedsImage, if any) and the homebrew through temporary files, then
    // moves both, so a cancelled or failed copy never leaves a half-written file under the real name.
    internal static async Task Install(Settings s, string? image, Action<double> report, CancellationToken token)
    {
        if (!s.HasGame) throw new IOException(T("NeedBuild"));
        var files = new List<(string From, string To)> { (s.Game, Path.Combine(s.Sd, Product.SdHomebrewFolder, Product.Homebrew)) };
        if (image != null) files.Insert(0, (s.Iso, image));
        files.RemoveAll(f => Path.GetFullPath(f.From) == Path.GetFullPath(f.To));
        long total = Math.Max(1, files.Sum(f => new FileInfo(f.From).Length)), done = 0;
        var pending = new List<(string Temp, string Target)>();
        try
        {
            var block = new byte[Product.CopyBlock];
            foreach (var (from, to) in files)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(to)!);
                var temp = to + "." + Guid.NewGuid().ToString("N") + ".partial";
                await using (var src = File.OpenRead(from))
                await using (var dst = new FileStream(temp, FileMode.CreateNew, FileAccess.Write))
                {
                    pending.Add((temp, to));
                    int read;
                    while ((read = await src.ReadAsync(block, token)) > 0)
                    {
                        await dst.WriteAsync(block.AsMemory(0, read), token);
                        report((double)(done += read) / total);
                    }
                }
                File.SetLastWriteTimeUtc(temp, File.GetLastWriteTimeUtc(from));
            }
            token.ThrowIfCancellationRequested();
            foreach (var (temp, to) in pending) File.Move(temp, to, true);
        }
        finally { foreach (var (temp, _) in pending) File.Delete(temp); }
    }
}
