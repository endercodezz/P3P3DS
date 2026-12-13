using System.Reflection;
using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Styling;
using Velopack;
using Velopack.Sources;
using Avalonia.Threading;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("Launcher.Tests")]
namespace P3P3DS.Launcher;

internal sealed class App : Application
{
    [STAThread]
    public static void Main(string[] args)
    {
        VelopackApp.Build().SetAutoApplyOnStartup(false).Run();
        try { Strings.Use(Settings.Load().Language); } catch { }
        AppBuilder.Configure<App>().UsePlatformDetect().WithInterFont().StartWithClassicDesktopLifetime(args);
    }

    public override void Initialize()
    {
        RequestedThemeVariant = ThemeVariant.Dark;
        Styles.Add(Look.Fluent());
        Styles.Add(Look.Styles());
        Look.Resources(Resources);
    }

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
            desktop.MainWindow = new LauncherWindow();
        base.OnFrameworkInitializationCompleted();
    }
}

internal sealed class Updates
{
    internal static readonly string Repository = typeof(App).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
        .Single(a => a.Key == "RepositoryUrl").Value!;
    internal static readonly string Version = typeof(App).Assembly
        .GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion;
    // The launcher and the Builder ship as one Velopack package attached to each GitHub release,
    // so replacing the launcher also replaces the Builder, sdk/ and tools/ next to it.
    // P3P3DS_UPDATE_FEED points at a local release folder instead, for testing an update end to end.
    internal static IUpdateSource Source()
    {
        var feed = Environment.GetEnvironmentVariable("P3P3DS_UPDATE_FEED");
        return string.IsNullOrEmpty(feed) ? new GithubSource(Repository, null, false) : new SimpleFileSource(new DirectoryInfo(feed));
    }

    internal enum State { Idle, Development, Checking, UpToDate, Downloading, Ready, Failed, Cancelled }
    UpdateManager? manager;
    VelopackAsset? pending;
    string error = "";
    internal State Now { get; private set; }
    internal string Latest { get; private set; } = "";
    internal int Percent { get; private set; }
    internal bool Ready => Now == State.Ready && pending != null;
    internal bool Busy => Now is State.Checking or State.Downloading;

    internal string Status => Now switch
    {
        State.Development => T("Portable"),
        State.Checking => T("Checking"),
        State.UpToDate => T("UpToDate"),
        State.Downloading => T("DownloadingVersion", Latest, Percent),
        State.Ready => T("Ready", Latest),
        State.Failed => T("UpdateFailed", error),
        State.Cancelled => T("DownloadCancelled"),
        _ => T("Startup")
    };

    // Look for a newer release and download it in the background; it is installed by Restart or on exit.
    // The window to repaint; a language switch hands the running download to the new window.
    internal Action Refresh { get; set; } = () => { };

    internal async Task Check(CancellationToken token)
    {
        void refresh() => Refresh();
        if (Busy || Ready) return;
        try
        {
            manager ??= new UpdateManager(Source());
            if (!manager.IsInstalled) { Now = State.Development; return; }
            if (manager.UpdatePendingRestart is { } waiting)
            {
                (pending, Latest, Now) = (waiting, waiting.Version.ToString(), State.Ready);
                return;
            }
            Now = State.Checking;
            refresh();
            var next = await manager.CheckForUpdatesAsync();
            if (next == null) { Now = State.UpToDate; return; }
            token.ThrowIfCancellationRequested();
            (Latest, Percent, Now) = (next.TargetFullRelease.Version.ToString(), 0, State.Downloading);
            refresh();
            await manager.DownloadUpdatesAsync(next, p => Dispatcher.UIThread.Post(() =>
            {
                if (Now != State.Downloading || p == Percent) return;
                Percent = p;
                refresh();
            }), token);
            (pending, Now) = (next.TargetFullRelease, State.Ready);
        }
        catch (OperationCanceledException) { Now = State.Cancelled; }
        catch (Exception ex) { (error, Now) = (ex.Message, State.Failed); }
        finally { refresh(); }
    }

    // Replaces the running launcher with the downloaded release and starts the new one.
    internal void Restart()
    {
        if (Ready) manager!.ApplyUpdatesAndRestart(pending);
    }

    internal void ApplyOnExit()
    {
        if (Ready) manager!.WaitExitThenApplyUpdates(pending, silent: true, restart: false);
    }
}
