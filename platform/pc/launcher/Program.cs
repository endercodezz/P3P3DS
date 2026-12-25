using System.Text.Json;
using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Styling;
using Velopack;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("Launcher.Tests")]
namespace P3P3DS.Launcher;

internal sealed class App : Application
{
    [STAThread]
    public static void Main(string[] args)
    {
        VelopackApp.Build().SetAutoApplyOnStartup(false).Run();
        Shell.HideUpdater(AppContext.BaseDirectory);
        // The language must be set before the first window; a missing or broken settings file
        // means the system language here, and the window reports the error itself.
        try { Strings.Use(Settings.Load().Language); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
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
