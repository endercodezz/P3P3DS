using System.Reflection;

namespace P3P3DS.Launcher;

// Names, places and limits the launcher shares with the Builder, the release and the SD card.
// Keep them here: the rest of the code refers to these, never to the literal values.
internal static class Product
{
    // From the project file (RepositoryUrl, Version), so a fork or a release bump needs no code change.
    internal static readonly string Repository = typeof(Product).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
        .Single(a => a.Key == "RepositoryUrl").Value!;
    internal static readonly string Version = typeof(Product).Assembly
        .GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion;
    internal static readonly string Copyright = typeof(Product).Assembly.GetCustomAttribute<AssemblyCopyrightAttribute>()!.Copyright;
    internal static string Releases => Repository + "/releases";
    internal static readonly string UserAgent = $"P3P3DS-Launcher/{Version}";

    // The console Builder in its folder beside the launcher, and the folders inside its package.
    internal static readonly string BuilderFolder = Path.Combine(AppContext.BaseDirectory, "builder");
    internal static readonly string BuilderExe = OperatingSystem.IsWindows() ? "P3P3DS-Builder.exe" : "P3P3DS-Builder";
    internal const string ToolsFolder = "tools";
    // The licence texts of the package (package.py), beside the launcher.
    internal static readonly string LicencesFolder = Path.Combine(AppContext.BaseDirectory, "licenses");

    // Per-user data: settings, log, default build output and work folder.
    internal const string DataVariable = "P3P3DS_LAUNCHER_DATA";
    internal const string DataFolder = "P3P3DS";
    internal const string SettingsFile = "launcher.json";
    internal const string LogFile = "launcher.log";
    internal const string WorkFolder = "work";

    // What the game expects on the SD card (README, "On the SD card").
    internal const string Homebrew = "p3p3ds.3dsx";
    internal const string HomebrewExtension = ".3dsx";
    internal const string IsoExtension = ".iso";
    internal const string SdHomebrewFolder = "3ds";
    internal const string SdGameFolder = "p3p3ds";

    // A local release folder instead of GitHub, for testing an update end to end.
    internal const string FeedVariable = "P3P3DS_UPDATE_FEED";
    internal const string DevkitProGuide = "https://devkitpro.org/wiki/Getting_Started";

    // ftpd on the console (source/ftpConfig.cpp). Wi-Fi on the 3DS is slow, so blocks are small
    // enough for the progress to move.
    internal const int FtpPort = 5000, FtpBlock = 64 << 10;
    internal const int FtpListLimit = 100_000;            // files in one folder of the console
    internal static readonly TimeSpan FtpTimeout = TimeSpan.FromSeconds(30);
    internal const string FtpdReleases = "https://github.com/mtheall/ftpd/releases";

    // Limits that keep a broken or hostile input from exhausting memory or the stack.
    internal const int MaxJobs = 256, MinTextureSize = 1, MaxTextureSize = 8192, DefaultTextureSize = 512;
    internal const long LogLimit = 2 << 20;              // launcher.log moves to launcher.log.1 past this
    internal const int ProtocolLineLimit = 64 << 10;     // one Builder JSON event
    internal const int StderrLimit = 64 << 10;           // Builder stderr kept for the log
    internal const int CopyBlock = 1 << 20;              // SD card copy and compare
    internal const int NotesLimit = 256 << 10;           // release notes text
    internal static readonly TimeSpan NotesTimeout = TimeSpan.FromSeconds(8);
}
