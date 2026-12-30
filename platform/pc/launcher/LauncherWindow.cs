using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;

namespace P3P3DS.Launcher;

internal enum Screen { Home, Build, Mods, Saves, Versions, Log, Settings }

// What a Browse button asks for: a folder, a file to open by extension, or where to save the build.
internal enum Pick { Folder, Iso, Cpk, Built, Homebrew }

// The launcher window: its state, navigation and the Builder jobs. Home, Pages and Updates
// hold the rest of the class.
internal sealed partial class LauncherWindow : Window
{
    static readonly string[] Pages = Enum.GetNames<Screen>();
    // The title screen is drawn on a fixed canvas that a Viewbox scales: menu rows, the selection
    // bar and the quick-start card share these coordinates.
    const double MenuWidth = 560, MenuHeight = 660, MenuTop = 196, RowHeight = 54, CardTop = 534, CardHeight = 120;
    // Icons for the side navigation, 20 x 20.
    static readonly string[] Icons =
    [
        "M2 10 L10 3 L18 10 V18 H12 V13 H8 V18 H2 Z",
        "M10 1.5 L18.5 6 L10 10.5 L1.5 6 Z M1.5 9.5 L4 8.2 L10 11.4 L16 8.2 L18.5 9.5 L10 14 Z M1.5 13.5 L4 12.2 L10 15.4 L16 12.2 L18.5 13.5 L10 18 Z",
        "M2 2 H8.5 V8.5 H2 Z M11.5 2 H18 V8.5 H11.5 Z M2 11.5 H8.5 V18 H2 Z M13.8 11 H15.7 V13.8 H18.5 V15.7 H15.7 V18.5 H13.8 V15.7 H11 V13.8 H13.8 Z",
        "F0 M2 2 H15 L18 5 V18 H2 Z M5 2 V7.5 H13 V2 Z M5 11 V18 H15 V11 Z",
        "M8.4 2 H11.6 V8.5 H15.5 L10 14 L4.5 8.5 H8.4 Z M2 12.5 H4.2 V15.8 H15.8 V12.5 H18 V18 H2 Z",
        "F0 M1 3 H19 V17 H1 Z M2.8 4.8 V15.2 H17.2 V4.8 Z M5 7.2 L6.2 6 L10.2 10 L6.2 14 L5 12.8 L7.8 10 Z M10.8 12.4 H15 V14 H10.8 Z",
        "M2 4 H18 V5.6 H2 Z M2 9.2 H18 V10.8 H2 Z M2 14.4 H18 V16 H2 Z M5 2 H8 V7.6 H5 Z M12 7.2 H15 V12.8 H12 Z M7 12.4 H10 V18 H7 Z"
    ];

    readonly Classroom scene = new();
    readonly Grid home = new(), inner = new();
    readonly TextBlock hint = new() { FontSize = 15, FontWeight = FontWeight.SemiBold, Foreground = Look.Ink, VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap, MaxLines = 2, TextTrimming = TextTrimming.CharacterEllipsis };
    readonly List<Border> choices = [];
    readonly List<TextBlock> labels = [];
    // The holder slides and the plate inside it leans. In one transform an animation may lean first,
    // which throws the plate aside by its distance from the top (#289).
    readonly Border bar = Leaning(Look.Accent, "selection"), barEcho = Leaning(Look.Moon, "echo");
    static Border Leaning(IBrush color, string name) => new()
    {
        Height = RowHeight, RenderTransformOrigin = RelativePoint.TopLeft,
        Child = new Border { Name = name, Background = color, RenderTransformOrigin = RelativePoint.TopLeft, RenderTransform = Look.Skew(0, 1, -14) }
    };
    readonly List<Button> nav = [];
    readonly TextBlock section = Look.Heading("", 38), subtitle = Text("", 14.5, Look.Muted);
    readonly StackPanel rail = new() { Spacing = 4 };
    // The tabs of a page, by their text; a page without them is not listed.
    static readonly Dictionary<Screen, string[]> Tabs = new()
    {
        [Screen.Build] = ["BuildTab", "SdTab", "ConsoleTab"],
        [Screen.Mods] = ["ModSection", "TextureSection", "InstalledTab"],
        [Screen.Saves] = ["ImportSection", "ExportSection"],
        [Screen.Settings] = ["Interface", "BuilderSection", "About"]
    };
    readonly int[] open = new int[Pages.Length];
    readonly StackPanel tabRow = new() { Orientation = Orientation.Horizontal, Spacing = 28 };
    readonly Control logo, card;
    readonly ContentControl cardBody = new();
    int selected = (int)Screen.Build;
    Button? updateNow;
    TextBlock? updateText;
    ProgressBar? updateBar;
    Button? restartNow;
    bool fresh;
    bool fetchingNotes;
    readonly ContentControl body = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Stretch };
    readonly TextBlock status = Text("", 14, Look.Muted);
    readonly ProgressBar progress = new() { Maximum = 1, Height = 4 };
    // The dock under every page: a task and its moon, or the page's own actions.
    readonly MoonPhase moon = new() { Width = 34, Height = 34, IsVisible = false };
    readonly ContentControl choice = new() { VerticalAlignment = VerticalAlignment.Center };
    readonly StackPanel actions = new() { Orientation = Orientation.Horizontal, Spacing = 12 };
    readonly Grid told = new() { ColumnDefinitions = new("Auto,*,Auto"), IsVisible = false }, offered;
    readonly Button cancel;
    // The log page follows a running task.
    readonly Avalonia.Threading.DispatcherTimer follow = new() { Interval = TimeSpan.FromSeconds(1) };
    TextBox? logText;
    StackPanel? installed;
    // The Builder's translations and the folder of the Builder that listed them.
    IReadOnlyList<Translation>? translations;
    string translationsFrom = "";
    CancellationTokenSource? reading;
    Task listing = Task.CompletedTask;
    readonly Updates updates;
    bool swapping;
    readonly bool reopened;
    readonly CancellationTokenSource lifetime = new();
    readonly Settings config;
    readonly bool preview;
    CancellationTokenSource? job, motion;
    string mod = "", pack = "", save = "", exported = "", destination = "";
    internal Screen CurrentPage { get; private set; } = (Screen)(-1);
    int maxSize = Product.DefaultTextureSize;
    bool replace;
    string? releaseNotes, notesVersion;

    static TextBlock Text(string text, double size = 15, IBrush? color = null, bool strong = false) => new()
    {
        Text = text,
        FontSize = size,
        Foreground = color ?? Look.Ink,
        TextWrapping = TextWrapping.Wrap,
        FontWeight = strong ? FontWeight.Bold : FontWeight.Normal,
        VerticalAlignment = VerticalAlignment.Center
    };
    static StackPanel Row(params Control[] children) => new StackPanel
    { Orientation = Orientation.Horizontal, Spacing = 12 }.With(children);
    static StackPanel Column(params Control[] children) => new StackPanel { Spacing = 12 }.With(children);
    static Grid Pair(Control left, Control right)
    {
        Grid.SetColumn(right, 1);
        return new Grid { ColumnDefinitions = new("*,Auto"), ColumnSpacing = 14, Children = { left, right } };
    }

    Button ActionButton(string label, Action click, string kind = "")
    {
        var button = new Button { Content = label };
        button.Classes.Add("act");
        if (kind.Length > 0) button.Classes.Add(kind);
        button.Click += (_, _) => { try { click(); } catch (Exception ex) { ShowError(ex); } };
        return button;
    }

    public LauncherWindow(bool preview = false) : this(preview, null, null) { }

    // A language switch reopens the window with the same settings and update state.
    internal LauncherWindow(bool preview, Updates? shared, Settings? settings)
    {
        this.preview = preview;
        updates = shared ?? new();
        updates.Refresh = RefreshUpdates;
        reopened = shared != null;
        Title = T("Title");
        using (var icon = Avalonia.Platform.AssetLoader.Open(new Uri("avares://P3P3DS.Launcher/icon.ico"))) Icon = new WindowIcon(icon);
        Width = 1200; Height = 720; MinWidth = 900; MinHeight = 590;
        Background = Look.Night;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        try { config = settings ?? (preview ? new() : Settings.Load()); }
        catch (Exception ex) { config = new(); ShowError(ex); }
        Motion.Enabled = config.Motion && !preview;
        cancel = ActionButton(T("Cancel"), () => job?.Cancel(), "danger");
        cancel.IsVisible = false;
        follow.Tick += (_, _) => ShowLog();
        offered = Pair(choice, actions);
        (logo, card) = BuildHome();
        BuildInner();
        Content = new Grid { Children = { scene, home, inner } };
        Navigate(Screen.Home);
        // Tunnel: the title menu owns the arrows even when a card button has focus.
        AddHandler(KeyDownEvent, (_, e) =>
        {
            var focused = FocusManager?.GetFocusedElement();
            bool onButton = focused is Button;
            // An open list has the keys: Escape closes it, not the page.
            if (focused is ComboBoxItem or ComboBox { IsDropDownOpen: true }) return;
            if (e.Key == Key.Escape && job == null)
            {
                if (CurrentPage == Screen.Home) Close(); else Navigate(Screen.Home);
                e.Handled = true;
            }
            else if (CurrentPage == Screen.Home && (e.Key is Key.Down or Key.Up || (e.Key == Key.Enter && !onButton)))
            {
                if (e.Key == Key.Enter) Navigate((Screen)selected);
                else Select(1 + (selected - 1 + choices.Count + (e.Key == Key.Down ? 1 : -1)) % choices.Count);
                e.Handled = true;
            }
            else if (CurrentPage != Screen.Home && e.Key == Key.Tab && e.KeyModifiers.HasFlag(KeyModifiers.Control))
            {
                var step = e.KeyModifiers.HasFlag(KeyModifiers.Shift) ? -1 : 1;
                Navigate((Screen)(1 + ((int)CurrentPage - 1 + step + Pages.Length - 1) % (Pages.Length - 1)));
                e.Handled = true;
            }
        }, Avalonia.Interactivity.RoutingStrategies.Tunnel);
        Opened += (_, _) =>
        {
            if (preview || reopened) return;
            // First start after an update: offer its release notes once.
            if (config.Seen != Product.Version)
            {
                fresh = config.Seen.Length > 0;
                config.Seen = Product.Version;
                try { config.Save(); } catch (Exception ex) { ShowError(ex); }
                if (fresh) Done(T("UpdatedTo", Product.Version));
                RefreshUpdates();
            }
            if (config.AutoUpdate) _ = updates.Check();
        };
        Closing += (_, e) =>
        {
            if (preview || swapping) return;
            if (job != null) { e.Cancel = true; status.Text = T("Busy"); return; }
            try { config.Save(); }
            catch (Exception ex) { ShowError(ex); }
        };
        Closed += (_, _) =>
        {
            lifetime.Cancel();
            lifetime.Dispose();
            StopMotion();
            follow.Stop();
            if (swapping) return;
            updates.Stop();
            if (!preview)
                try { updates.ApplyOnExit(); }
                catch (Exception ex) { ShowError(ex); }
        };
    }

    // Nobody sees the title scene of a minimized window.
    void Animate() => scene.Animated = CurrentPage == Screen.Home && Motion.Enabled && WindowState != WindowState.Minimized;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == WindowStateProperty) Animate();
    }

    void StopMotion()
    {
        motion?.Cancel();
        motion?.Dispose();
        motion = null;
    }

    internal bool ClosedForUpdates => lifetime.IsCancellationRequested;

    internal void Navigate(Screen index)
    {
        // A running task leaves the pages readable; the title screen has no status strip.
        if (job != null && index == Screen.Home) return;
        var previous = CurrentPage;
        bool changed = index != previous;
        if (changed && job == null)
        {
            replace = false;
            ClearStatus();
        }
        CurrentPage = index;
        bool atHome = CurrentPage == Screen.Home;
        home.IsVisible = atHome;
        inner.IsVisible = !atHome;
        scene.IsVisible = atHome;
        Animate();
        for (int i = 0; i < nav.Count; i++) nav[i].Classes.Set("selected", i == (int)CurrentPage);
        if (atHome)
        {
            body.Content = null;
            RefreshCard();
            Select(selected);
        }
        else
        {
            section.Text = T(CurrentPage.ToString());
            subtitle.Text = T(CurrentPage + "Hint");
            ShowPage();
        }
        if (!changed) return;
        StopMotion();
        motion = new CancellationTokenSource();
        var token = motion.Token;
        if (atHome)
        {
            Motion.Enter(logo, token, y: -10, duration: 200);
            for (int i = 0; i < choices.Count; i++) Motion.Enter(choices[i], token, x: 16, duration: 180, delay: i * 20);
            Motion.Enter(card, token, y: 10, duration: 200, delay: 80);
        }
        else Motion.Enter(body, token, y: 10, duration: 160);
    }

    int OpenedTab => open[(int)CurrentPage];

    internal void OpenTab(int index)
    {
        if (index == OpenedTab) return;
        open[(int)CurrentPage] = index;
        if (job == null) { replace = false; ClearStatus(); }
        bool focused = tabRow.IsKeyboardFocusWithin;
        ShowPage();
        if (focused) tabRow.Children[index].Focus(NavigationMethod.Tab); // the row was made again
        if (motion != null) Motion.Enter(body, motion.Token, x: 12, duration: 140);
    }

    void ClearStatus()
    {
        status.Text = "";
        status.Foreground = Look.Muted;
        progress.Value = 0;
    }

    void ShowLog()
    {
        if (CurrentPage != Screen.Log || logText is not { } box || box.SelectionStart != box.SelectionEnd) return;
        try { box.Text = Settings.ReadLog(250) is { Length: > 0 } text ? text : T("Empty"); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return; }
        box.CaretIndex = box.Text.Length;
    }

    void ShowError(Exception ex) { progress.Value = 0; status.Foreground = Look.Error; status.Text = ex.Message; }
    void Done(string text) { status.Foreground = Look.Moon; status.Text = text; }

    internal Task Run(Request request, bool installOnly = false)
    {
        var overwrite = replace;
        return Work(token => Perform(request, installOnly, overwrite, token));
    }

    // Starts a step of a task and returns its progress report.
    Action<double> Step(string text)
    {
        status.Foreground = Look.Ink;
        status.Text = T(text);
        progress.Value = 0;
        progress.IsIndeterminate = true;
        double shown = 0;
        return fraction =>
        {
            if (fraction - shown < .005 && fraction < 1) return;
            shown = fraction;
            progress.IsIndeterminate = false;
            progress.Value = fraction;
            status.Text = T("Seconds", T(text), fraction);
        };
    }

    async Task Perform(Request request, bool installOnly, bool overwrite, CancellationToken token)
    {
        config.Save();
        bool install = installOnly || (request.Kind == TaskKind.Build && config.CopyToSd);
        string? image = null;
        // The card is checked first: a conflict must not wait for the end of a long build.
        if (install) image = await Builder.NeedsImage(config, overwrite, Step("CheckingCard"), token);
        if (!installOnly)
        {
            Step("Preparing");
            var result = await Builder.Run(config, request, (step, fraction) =>
            {
                progress.IsIndeterminate = false;
                progress.Value = fraction;
                status.Text = T("Seconds", step, fraction);
            }, token);
            // The new build is the one to copy or send, not a file chosen before.
            if (request.Kind == TaskKind.Build) config.Ready = "";
            // Mods and translations are named by the Builder.
            if (request.Kind == TaskKind.Textures)
                try { Installed.Remember(config.Sd, "textures", request.Source); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // only its name is lost
            Done(T("Finished", result.Output));
        }
        if (install)
        {
            await Builder.Install(config, image, Step("Copying"), token);
            Done(T("InstalledSD"));
        }
    }

    internal Task SendToConsole()
    {
        var overwrite = replace;
        return Work(async token =>
        {
            config.Save();
            await Ftp.SendGame(config, overwrite, Step("Sending"), token);
            Done(T("Sent"));
        });
    }

    internal Task Remove(string part) => Work(async token =>
    {
        Step("Removing");
        var sd = config.Sd;
        await Task.Run(() => Installed.Remove(sd, part), CancellationToken.None);
        Done(T("Removed"));
    }, cancellable: false);

    // One task at a time: the status strip, Cancel and the log follow it.
    async Task Work(Func<CancellationToken, Task> action, bool cancellable = true)
    {
        if (job != null) return;
        replace = false;
        using var cts = new CancellationTokenSource();
        job = cts;
        status.Foreground = Look.Ink; progress.Value = 0;
        progress.IsIndeterminate = true;
        status.Text = T("Preparing");
        cancel.IsVisible = cancellable;
        nav[(int)Screen.Home].IsEnabled = false;
        follow.Start();
        try
        {
            Navigate(CurrentPage);
            reading?.Cancel();
            await listing;
            await action(cts.Token);
            progress.Value = 1;
        }
        catch (OperationCanceledException) { ClearStatus(); status.Text = T("Cancelled"); }
        catch (Exception ex) { ShowError(ex); }
        finally
        {
            progress.IsIndeterminate = false;
            follow.Stop();
            job = null; cancel.IsVisible = false; nav[(int)Screen.Home].IsEnabled = true;
            Navigate(CurrentPage);
        }
    }

}

internal static class Layout
{
    internal static StackPanel With(this StackPanel panel, Control[] children)
    {
        foreach (var control in children) panel.Children.Add(control);
        return panel;
    }
}