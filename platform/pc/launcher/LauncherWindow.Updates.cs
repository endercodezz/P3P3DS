using Avalonia.Controls;

namespace P3P3DS.Launcher;

// Self-update state on the screen and the release notes of the found or installed version.
internal sealed partial class LauncherWindow
{
    // Reflect the update state without rebuilding the page, so progress does not flicker.
    void RefreshUpdates()
    {
        if (updateNow != null)
        {
            updateNow.IsVisible = updates.Ready || fresh;
            updateNow.Content = updates.Ready ? T("UpdateTo", updates.Latest) : T("WhatsNew", Product.Version);
        }
        if (CurrentPage != Screen.Versions || updateText == null) return;
        updateText.Text = updates.Status;
        updateText.Foreground = updates.Now == Updates.State.Failed ? Look.Error : updates.Ready ? Look.Moon : Look.Ink;
        updateBar!.IsVisible = updates.Now == Updates.State.Downloading;
        updateBar.Value = updates.Percent;
        restartNow!.IsVisible = updates.Ready;
        if (!preview && !ClosedForUpdates && notesVersion != NotesVersion && !fetchingNotes) _ = GetNotes();
    }

    void RestartToUpdate()
    {
        if (job != null) { status.Text = T("Busy"); return; }
        try { config.Save(); updates.Restart(); }
        catch (Exception ex) { ShowError(ex); }
    }

    // The notes of the version found, or of the installed one, so they stay readable after updating.
    string NotesVersion => updates.Latest.Length > 0 ? updates.Latest : Product.Version;

    Control Notes() => notesVersion == NotesVersion && releaseNotes != null
        ? Markdown.Render(releaseNotes, link =>
        {
            try { Shell.OpenLink(link); }
            catch (Exception ex) { ShowError(ex); }
        }, Product.Repository)
        : Text(preview ? T("NoNotes", NotesVersion) : T("LoadingNotes"), 13, Look.Muted);

    // Tests show a version's notes without the network.
    internal void ShowNotes(string version, string markdown)
    {
        (notesVersion, releaseNotes) = (version, markdown);
        if (CurrentPage == Screen.Versions) Navigate(Screen.Versions);
    }

    async Task GetNotes()
    {
        fetchingNotes = true;
        var version = NotesVersion;
        string text;
        try { text = await ReleaseNotes.Fetch(version, lifetime.Token) ?? T("NoNotes", version); }
        catch (OperationCanceledException) when (lifetime.IsCancellationRequested) { return; }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or System.Text.Json.JsonException)
        {
            text = T("NotesFailed", ex.Message);
        }
        finally { fetchingNotes = false; }
        if (ClosedForUpdates) return;
        if (version != NotesVersion) { RefreshUpdates(); return; }
        (notesVersion, releaseNotes) = (version, text);
        if (CurrentPage == Screen.Versions && job == null) Navigate(Screen.Versions);
    }
}
