using System.Diagnostics;

namespace P3P3DS.Launcher;

// Hands links to the browser and folders to the file manager, and nothing else. A path or link
// that comes from settings, release notes or the network never reaches the shell unchecked:
// ShellExecute on an arbitrary string can start a program instead of opening a page or folder.
internal static class Shell
{
    // Only absolute http(s) links: no file:, javascript: or custom protocol handlers.
    internal static Uri SafeLink(string link) =>
        Uri.TryCreate(link, UriKind.Absolute, out var uri) && (uri.Scheme == Uri.UriSchemeHttps || uri.Scheme == Uri.UriSchemeHttp)
            ? uri : throw new ArgumentException(T("UnsafeLink", link));

    // Only an existing folder given by its full path.
    internal static string ExistingFolder(string path) =>
        Path.IsPathFullyQualified(path) && Directory.Exists(path)
            ? Path.GetFullPath(path) : throw new DirectoryNotFoundException(T("NoFolder", path));

    internal static void OpenLink(string link)
    {
        var uri = SafeLink(link).AbsoluteUri;
        // A checked http(s) URI goes to the registered browser; it cannot name a program.
        if (OperatingSystem.IsWindows()) { using var _ = Process.Start(new ProcessStartInfo(uri) { UseShellExecute = true }); }
        else Launch(uri);
    }

    internal static void OpenFolder(string path) => Launch(ExistingFolder(path));

    // The portable folder shows one program to start: the updater beside it and its downloads are
    // Velopack's own and get the hidden attribute, also when the archive was unpacked without attributes (#289).
    internal static void HideUpdater(string current, bool hide = true)
    {
        var root = Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(current));
        if (!OperatingSystem.IsWindows() || root == null || !File.Exists(Path.Combine(root, ".portable"))) return;
        foreach (var name in new[] { "Update.exe", ".portable", "packages" })
            try
            {
                var path = Path.Combine(root, name);
                if (!Path.Exists(path)) continue;
                var attributes = File.GetAttributes(path);
                File.SetAttributes(path, hide ? attributes | FileAttributes.Hidden : attributes & ~FileAttributes.Hidden);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // only looks
    }

    // The target is one argument of a fixed program, never a command line or a shell verb.
    static void Launch(string target)
    {
        ProcessStartInfo info;
        if (OperatingSystem.IsWindows())
            info = new(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"));
        else if (OperatingSystem.IsMacOS())
            info = new("/usr/bin/open");
        else
            info = new("xdg-open");
        info.UseShellExecute = false;
        info.ArgumentList.Add(target);
        using var process = Process.Start(info);
    }
}
