using System.Net;
using System.Text.Json;
using Avalonia.Threading;
using Velopack;
using Velopack.Sources;

namespace P3P3DS.Launcher;

// The launcher and the Builder ship as one Velopack package attached to each GitHub release,
// so replacing the launcher also replaces the Builder, sdk/ and tools/ next to it.
internal sealed class Updates
{
    // P3P3DS_UPDATE_FEED may name a local release folder (tests/launcher/update_e2e.py); anything
    // but the full path of an existing folder is ignored and GitHub is used.
    internal static IUpdateSource Source()
    {
        var feed = Environment.GetEnvironmentVariable(Product.FeedVariable);
        return !string.IsNullOrEmpty(feed) && Path.IsPathFullyQualified(feed) && Directory.Exists(feed)
            ? new SimpleFileSource(new DirectoryInfo(feed))
            : new GithubSource(Product.Repository, null, false);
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
    // The window to repaint; a language switch hands a running download to the new window.
    readonly CancellationTokenSource shutdown = new();
    internal CancellationToken Shutdown { get; }

    internal Updates() => Shutdown = shutdown.Token;

    internal void Stop()
    {
        if (Shutdown.IsCancellationRequested) return;
        Refresh = static () => { };
        shutdown.Cancel();
        shutdown.Dispose();
    }

    internal Action Refresh { get; set; } = () => { };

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

    // Look for a newer release and download it in the background; Restart or quitting installs it.
    internal async Task Check()
    {
        var token = Shutdown;
        if (Busy || Ready || token.IsCancellationRequested) return;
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
            Refresh();
            var next = await manager.CheckForUpdatesAsync();
            token.ThrowIfCancellationRequested();
            if (next == null) { Now = State.UpToDate; return; }
            (Latest, Percent, Now) = (next.TargetFullRelease.Version.ToString(), 0, State.Downloading);
            Refresh();
            // The download also replaces Update.exe, and Windows refuses that while it is hidden.
            Shell.HideUpdater(AppContext.BaseDirectory, false);
            await manager.DownloadUpdatesAsync(next, p => Dispatcher.UIThread.Post(() =>
            {
                if (Now != State.Downloading || p == Percent) return;
                Percent = p;
                Refresh();
            }), token);
            (pending, Now) = (next.TargetFullRelease, State.Ready);
        }
        catch (OperationCanceledException) { Now = State.Cancelled; }
        catch (Exception ex) { (error, Now) = (ex.Message, State.Failed); }
        finally { Shell.HideUpdater(AppContext.BaseDirectory); Refresh(); }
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

// The Markdown body of a GitHub release, read with a size limit and a timeout.
internal static class ReleaseNotes
{
    static readonly HttpClient Http = Client();

    static HttpClient Client()
    {
        // The API answer carries more than the body (assets, author); allow it, but not without bound.
        var http = new HttpClient { Timeout = Product.NotesTimeout, MaxResponseContentBufferSize = 4L * Product.NotesLimit };
        http.DefaultRequestHeaders.UserAgent.ParseAdd(Product.UserAgent);
        http.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
        return http;
    }

    internal static Uri Address(string version) =>
        new($"https://api.github.com/repos{new Uri(Product.Repository).AbsolutePath}/releases/tags/{Uri.EscapeDataString("v" + version)}");

    // The notes of the release tagged v<version>; null when it has none or does not exist.
    internal static async Task<string?> Fetch(string version, CancellationToken token)
    {
        using var response = await Http.GetAsync(Address(version), token);
        if (response.StatusCode == HttpStatusCode.NotFound) return null;
        response.EnsureSuccessStatusCode();
        using var json = JsonDocument.Parse(await response.Content.ReadAsStringAsync(token));
        return Body(json.RootElement);
    }

    internal static string? Body(JsonElement release)
    {
        if (release.ValueKind != JsonValueKind.Object || !release.TryGetProperty("body", out var body) || body.ValueKind != JsonValueKind.String) return null;
        var text = body.GetString();
        if (string.IsNullOrWhiteSpace(text)) return null;
        return text.Length > Product.NotesLimit ? text[..Product.NotesLimit] : text;
    }
}
