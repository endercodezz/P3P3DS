using System.Diagnostics;
using System.Text.Json;
using Avalonia;
using Avalonia.Animation;
using Avalonia.Animation.Easings;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Controls.Shapes;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Immutable;
using Avalonia.Media.Transformation;
using Avalonia.Platform.Storage;
using Avalonia.Styling;
using Path = System.IO.Path;

namespace P3P3DS.Launcher;

internal enum Screen { Home, Build, Mods, Saves, Versions, Log, Settings }

internal sealed class LauncherWindow : Window
{
    static readonly string[] Pages = Enum.GetNames<Screen>();
    // Icons for the side navigation, 20 x 20.
    static readonly string[] Icons =
    [
        "M2 10 L10 3 L18 10 V18 H12 V13 H8 V18 H2 Z",
        "M10 1.5 L18.5 6 L10 10.5 L1.5 6 Z M1.5 9.5 L4 8.2 L10 11.4 L16 8.2 L18.5 9.5 L10 14 Z M1.5 13.5 L4 12.2 L10 15.4 L16 12.2 L18.5 13.5 L10 18 Z",
        "M2 2 H8.5 V8.5 H2 Z M11.5 2 H18 V8.5 H11.5 Z M2 11.5 H8.5 V18 H2 Z M13.8 11 H15.7 V13.8 H18.5 V15.7 H15.7 V18.5 H13.8 V15.7 H11 V13.8 H13.8 Z",
        "F0 M2 2 H15 L18 5 V18 H2 Z M5 2 V7.5 H13 V2 Z M5 11 V18 H15 V11 Z",
        "F0 M10.5 1 A9 9 0 1 0 19 12.5 A7 7 0 0 1 10.5 1 Z",
        "F0 M1 3 H19 V17 H1 Z M2.8 4.8 V15.2 H17.2 V4.8 Z M5 7.2 L6.2 6 L10.2 10 L6.2 14 L5 12.8 L7.8 10 Z M10.8 12.4 H15 V14 H10.8 Z",
        "M2 4 H18 V5.6 H2 Z M2 9.2 H18 V10.8 H2 Z M2 14.4 H18 V16 H2 Z M5 2 H8 V7.6 H5 Z M12 7.2 H15 V12.8 H12 Z M7 12.4 H10 V18 H7 Z"
    ];

    readonly Classroom scene = new();
    readonly Grid home = new(), inner = new();
    readonly TextBlock hint = new() { FontSize = 15, FontWeight = FontWeight.SemiBold, Foreground = Look.Ink, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
    readonly List<Border> choices = [];
    readonly List<TextBlock> labels = [];
    readonly Border bar = new() { Height = 54, Background = Look.Selection, RenderTransformOrigin = RelativePoint.TopLeft };
    readonly Border barEcho = new() { Height = 54, Background = Look.Accent, RenderTransformOrigin = RelativePoint.TopLeft };
    readonly List<Button> nav = [];
    readonly TextBlock number = Look.Heading("", 74), section = Look.Heading("", 46), subtitle = Text("", 15, Look.Muted);
    readonly StackPanel rail = new() { Spacing = 4 };
    readonly Control header, logo, card, keyBar, panel;
    readonly ContentControl cardBody = new();
    int selected = (int)Screen.Build;
    Button? updateNow;
    TextBlock? updateText;
    ProgressBar? updateBar;
    Button? restartNow;
    bool fresh;
    Task? notesTask;
    readonly ContentControl body = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Stretch };
    readonly TextBlock status = Text("", 14, Look.Muted);
    readonly ProgressBar progress = new() { Maximum = 1, Height = 3, Margin = new(40, 0, 36, 0) };
    readonly Button cancel;
    readonly Updates updates;
    bool swapping;
    readonly bool reopened;
    readonly CancellationTokenSource lifetime = new();
    readonly Settings config;
    readonly bool preview;
    CancellationTokenSource? job, motion;
    string mod = "", pack = "", save = "", exported = "", destination = "", builderVersion = "", latest = "";
    internal Screen CurrentPage { get; private set; } = (Screen)(-1);
    int maxSize = 512;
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
    LauncherWindow(bool preview, Updates? shared, Settings? settings)
    {
        this.preview = preview;
        updates = shared ?? new();
        updates.Refresh = RefreshUpdates;
        reopened = shared != null;
        Title = T("Title");
        Width = 1200; Height = 720; MinWidth = 900; MinHeight = 590;
        Background = Look.Night;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        try { config = settings ?? (preview ? new() : Settings.Load()); }
        catch (Exception ex) { config = new(); ShowError(ex); }
        Motion.Enabled = config.Motion && !preview;
        cancel = ActionButton(T("Cancel"), () => job?.Cancel(), "danger");
        cancel.IsVisible = false;
        (logo, card, keyBar) = BuildHome();
        (header, panel) = BuildInner();
        Content = new Grid { Children = { scene, home, inner } };
        Navigate(Screen.Home);
        // Tunnel: the title menu owns the arrows even when a card button has focus.
        AddHandler(KeyDownEvent, (_, e) =>
        {
            bool onButton = FocusManager?.GetFocusedElement() is Button;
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
            if (config.Seen != Updates.Version)
            {
                fresh = config.Seen.Length > 0;
                config.Seen = Updates.Version;
                try { config.Save(); } catch (Exception ex) { ShowError(ex); }
                if (fresh) Done(T("UpdatedTo", Updates.Version));
                RefreshUpdates();
            }
            if (config.AutoUpdate) _ = updates.Check(lifetime.Token);
        };
        Closing += (_, e) =>
        {
            if (preview || swapping) return;
            if (job != null) { e.Cancel = true; status.Text = T("Busy"); return; }
            lifetime.Cancel();
            motion?.Cancel();
            try { config.Save(); updates.ApplyOnExit(); }
            catch (Exception ex) { ShowError(ex); }
        };
    }

    // ------------------------------------------------------------------ title screen
    (Control, Control, Control) BuildHome()
    {
        const double width = 560;
        var canvas = new Canvas { Width = width, Height = 660 };
        void At(Control c, double x, double y)
        {
            Canvas.SetLeft(c, x); Canvas.SetTop(c, y);
            canvas.Children.Add(c);
        }
        var mark = Look.Heading(T("Product"), 96);
        mark.LetterSpacing = -7;
        var word = Text(T("Launcher").ToUpperInvariant(), 26, Look.Night, true);
        word.FontWeight = FontWeight.Black;
        word.LetterSpacing = 5;
        var version = Text(T("Version", Updates.Version), 16, Look.Night, true);
        var band = Pair(word, version);
        var stamp = Column(mark, new Border { Background = Look.Accent, Padding = new(12, 1, 12, 2), Margin = new(14, 0, 0, 0), Child = band });
        stamp.Spacing = -6;
        stamp.RenderTransform = new MatrixTransform(new Matrix(1, -.07, -.1, 1, 0, 0));
        var brand = new Border { Child = stamp };
        At(brand, 150, 20);

        bar.RenderTransform = Look.Skew(0, 1, -14);
        barEcho.RenderTransform = Look.Skew(0, 1, -14);
        foreach (var b in new[] { bar, barEcho })
            b.Transitions =
            [
                new TransformOperationsTransition { Property = RenderTransformProperty, Duration = TimeSpan.FromMilliseconds(170), Easing = new CubicEaseOut() },
                new DoubleTransition { Property = WidthProperty, Duration = TimeSpan.FromMilliseconds(170), Easing = new CubicEaseOut() }
            ];
        barEcho.Opacity = .9;
        At(barEcho, 0, 0);
        At(bar, 0, 0);
        bar.Child = new Avalonia.Controls.Shapes.Path
        {
            Data = Geometry.Parse("M0 0 L16 9 L0 18 Z"), Fill = Look.Accent,
            VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Left, Margin = new(26, 0, 0, 0)
        };
        for (int i = 1; i < Pages.Length; i++)
        {
            int id = i;
            var label = Look.Heading(T(Pages[i]).ToUpperInvariant(), 44);
            label.HorizontalAlignment = HorizontalAlignment.Right;
            label.Margin = new(0, 0, 56, 0);
            label.RenderTransform = TransformOperations.Parse("translateX(0px)");
            label.Transitions =
            [
                new TransformOperationsTransition { Property = RenderTransformProperty, Duration = TimeSpan.FromMilliseconds(160), Easing = new CubicEaseOut() },
                new BrushTransition { Property = TextBlock.ForegroundProperty, Duration = TimeSpan.FromMilliseconds(120) }
            ];
            var item = new Border
            {
                Width = width, Height = 54, Child = label, Background = Brushes.Transparent,
                Cursor = new Cursor(StandardCursorType.Hand)
            };
            Avalonia.Automation.AutomationProperties.SetName(item, T(Pages[i]));
            item.PointerEntered += (_, _) => Select(id);
            item.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(item).Properties.IsLeftButtonPressed) return;
                Navigate((Screen)id);
            };
            choices.Add(item);
            labels.Add(label);
            At(item, 0, 196 + (i - 1) * 54);
        }

        At(QuickStart(width), 0, 534);
        var view = new Viewbox { Stretch = Stretch.Uniform, Child = canvas, HorizontalAlignment = HorizontalAlignment.Right, Margin = new(0, 8, 0, 4) };

        Control KeyHint(string key, string instruction, Action? action = null)
        {
            var keycap = Text(T(key), 13, Look.Night, true);
            var result = Row(new Border { Background = Look.Ink, Child = keycap, Padding = new(7, 1), CornerRadius = new(3) },
                Text(T(instruction), 15, null, true));
            result.Spacing = 8;
            if (action != null)
            {
                result.Cursor = new Cursor(StandardCursorType.Hand);
                result.PointerPressed += (_, _) => action();
            }
            return result;
        }
        var keys = Row(KeyHint("SelectKey", "Select"), KeyHint("ConfirmKey", "Confirm", () => Navigate((Screen)selected)),
            KeyHint("BackKey", "Quit", Close));
        keys.Spacing = 26;
        updateNow = ActionButton("", () => { if (updates.Ready) RestartToUpdate(); else Navigate(Screen.Versions); }, "primary");
        updateNow.MinHeight = 32;
        updateNow.Padding = new(14, 4);
        updateNow.FontSize = 13;
        updateNow.IsVisible = false;
        keys.Children.Insert(0, updateNow);
        var strip = new Border
        {
            Background = Brush.Parse("#D8040A1E"), Padding = new(32, 0), Height = 48,
            BorderBrush = Brush.Parse("#401D3F8F"), BorderThickness = new(0, 1, 0, 0), Child = Pair(hint, keys)
        };
        home.RowDefinitions = new("*,Auto");
        Grid.SetRow(strip, 1);
        home.Children.Add(view);
        home.Children.Add(strip);
        return (brand, cardBody.Parent as Control ?? cardBody, strip);
    }

    // The practical part of the title screen: what is selected and the next step.
    Control QuickStart(double width)
    {
        var back = new Border
        {
            Background = Look.Panel, BorderBrush = Look.Line, BorderThickness = new(1), CornerRadius = new(3), Margin = new(10, 0, 40, 0)
        };
        var accent = new Border { Background = Look.Accent, Width = 3, HorizontalAlignment = HorizontalAlignment.Left, Margin = new(10, 0, 0, 0) };
        cardBody.Margin = new(32, 14, 60, 14);
        var host = new Panel { Width = width, Height = 120, Children = { back, accent, cardBody } };
        RefreshCard();
        return host;
    }

    void RefreshCard()
    {
        static Control Chip(string label, string value, bool ok)
        {
            var dot = new Ellipse { Width = 7, Height = 7, Fill = ok ? Look.Mint : Look.Faint, VerticalAlignment = VerticalAlignment.Center };
            var text = Text(label + "  ", 12.5, Look.Muted, true);
            var name = Text(value, 12.5, ok ? Look.Ink : Look.Faint);
            name.TextWrapping = TextWrapping.NoWrap;
            name.TextTrimming = TextTrimming.CharacterEllipsis;
            name.MaxWidth = 150;
            var row = Row(dot, text, name);
            row.Spacing = 6;
            return row;
        }
        bool iso = File.Exists(config.Iso), sd = Directory.Exists(config.Sd);
        var title = Look.Heading(T("Game"), 23);
        var details = Row(Chip(T("IsoShort"), iso ? Path.GetFileName(config.Iso) : T("NotSelected"), iso),
            Chip(T("SdShort"), sd ? config.Sd : T("NotSelected"), sd));
        details.Spacing = 16;
        var info = Column(Look.Caption(T("Region")), title, details);
        info.Spacing = 3;
        var main = iso
            ? ActionButton(T("BuildNow") + "  →", () => Navigate(Screen.Build), "primary")
            : ActionButton(T("ChooseIso") + "  →", () => _ = Pick("iso", path => { config.Iso = path; SaveQuietly(); RefreshCard(); }), "primary");
        var side = ActionButton(T("ChooseSd"), () => _ = Pick("folder", path => { config.Sd = path; SaveQuietly(); RefreshCard(); }));
        side.Padding = new(14, 6);
        side.MinHeight = 32;
        side.FontSize = 13;
        var buttons = new StackPanel { Spacing = 8, HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center, Children = { main, side } };
        main.HorizontalAlignment = side.HorizontalAlignment = HorizontalAlignment.Stretch;
        cardBody.Content = Pair(info, buttons);
    }

    void SaveQuietly()
    {
        if (preview) return;
        try { config.Save(); } catch (Exception ex) { ShowError(ex); }
    }

    // ------------------------------------------------------------------ inner screens
    (Control, Control) BuildInner()
    {
        var mark = Look.Heading(T("Product"), 34);
        mark.LetterSpacing = -2;
        var tag = new Border
        {
            Background = Look.Accent, Padding = new(8, 0, 8, 1), HorizontalAlignment = HorizontalAlignment.Left, Margin = new(6, -4, 0, 0),
            Child = new TextBlock { Text = T("Launcher").ToUpperInvariant(), FontSize = 11, FontWeight = FontWeight.Black, LetterSpacing = 3, Foreground = Look.Night }
        };
        var brand = new StackPanel { Children = { mark, tag }, Margin = new(24, 24, 0, 28) };
        brand.Cursor = new Cursor(StandardCursorType.Hand);
        brand.PointerPressed += (_, _) => Navigate(Screen.Home);
        for (int i = 0; i < Pages.Length; i++)
        {
            int id = i;
            var icon = new PathIcon { Data = Geometry.Parse(Icons[i]), Width = 18, Height = 18 };
            var label = new TextBlock { Text = T(Pages[i]), VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
            var button = new Button { Content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 14, Children = { icon, label } } };
            button.Classes.Add("nav");
            Avalonia.Automation.AutomationProperties.SetName(button, T(Pages[i]));
            button.Click += (_, _) => Navigate((Screen)id);
            nav.Add(button);
            rail.Children.Add(button);
            if (i == 0) rail.Children.Add(new Border { Height = 1, Background = Brush.Parse("#331D3F8F"), Margin = new(24, 8, 24, 8) });
        }
        var footer = Column(Text(T("Title"), 12.5, Look.Muted, true), Text(T("Version", Updates.Version), 12.5, Look.Faint));
        footer.Spacing = 2;
        footer.Margin = new(28, 0, 0, 24);
        footer.VerticalAlignment = VerticalAlignment.Bottom;
        var side = new Grid { RowDefinitions = new("Auto,*,Auto"), Width = 232, Background = Look.Night, Children = { brand, rail, footer } };
        Grid.SetRow(rail, 1); Grid.SetRow(footer, 2);

        number.Foreground = Brush.Parse("#2A4FA8");
        number.Margin = new(0, -10, 0, 0);
        number.VerticalAlignment = VerticalAlignment.Top;
        subtitle.Margin = new(4, 2, 0, 0);
        var titles = new StackPanel { Children = { section, subtitle }, VerticalAlignment = VerticalAlignment.Center };
        var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 18, Margin = new(40, 24, 36, 6), Children = { number, titles } };
        var strip = new Border { Padding = new(40, 12, 36, 14), MinHeight = 62, Child = Pair(status, cancel) };
        var content = new Grid { RowDefinitions = new("Auto,*,Auto,Auto") };
        Grid.SetRow(body, 1); Grid.SetRow(progress, 2); Grid.SetRow(strip, 3);
        content.Children.Add(head); content.Children.Add(body); content.Children.Add(progress); content.Children.Add(strip);
        var sheet = new Border { Background = Brush.Parse("#071535"), BorderBrush = Look.Line, BorderThickness = new(1, 0, 0, 0), Child = content };
        inner.ColumnDefinitions = new("Auto,*");
        Grid.SetColumn(sheet, 1);
        inner.Children.Add(side);
        inner.Children.Add(sheet);
        return (head, sheet);
    }

    internal void Navigate(Screen index)
    {
        if (job != null) return;
        var previous = CurrentPage;
        bool changed = index != previous;
        if (changed)
        {
            replace = false;
            status.Text = "";
            status.Foreground = Look.Muted;
            progress.Value = 0;
        }
        CurrentPage = index;
        bool atHome = CurrentPage == Screen.Home;
        home.IsVisible = atHome;
        inner.IsVisible = !atHome;
        scene.IsVisible = atHome;
        scene.Animated = atHome && Motion.Enabled;
        for (int i = 0; i < nav.Count; i++) nav[i].Classes.Set("selected", i == (int)CurrentPage);
        if (atHome)
        {
            body.Content = null;
            RefreshCard();
            Select(selected);
        }
        else
        {
            number.Text = ((int)CurrentPage).ToString("00");
            section.Text = T(CurrentPage.ToString()).ToUpperInvariant();
            subtitle.Text = T(CurrentPage + "Hint");
            body.Content = Page();
        }
        if (!changed) return;
        motion?.Cancel();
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

    void Select(int index)
    {
        selected = index;
        for (int i = 0; i < choices.Count; i++)
        {
            bool active = i == selected - 1;
            labels[i].Foreground = active ? Look.Accent : Look.Ink;
            labels[i].Opacity = active ? 1 : .9;
            labels[i].RenderTransform = TransformOperations.Parse(active ? "translateX(-16px)" : "translateX(0px)");
        }
        var label = labels[selected - 1];
        label.Measure(Size.Infinity);
        var span = label.DesiredSize.Width + 150;
        var y = 196 + (selected - 1) * 54;
        bar.Width = span;
        barEcho.Width = span;
        bar.RenderTransform = TransformOperations.Parse(FormattableString.Invariant($"translate({560 - span + 34}px, {y}px) skewX(-14deg)"));
        barEcho.RenderTransform = TransformOperations.Parse(FormattableString.Invariant($"translate({560 - span + 26}px, {y + 6}px) skewX(-14deg)"));
        hint.Text = T(Pages[index] + "Hint");
    }

    // ------------------------------------------------------------------ page content
    Control Field(string label, string value, Action<string> change, string kind = "folder", string hint = "")
    {
        var edit = new TextBox { Text = value, PlaceholderText = hint };
        edit.TextChanged += (_, _) => change(edit.Text?.Trim() ?? "");
        var browse = ActionButton(T("Browse"), () => _ = Pick(kind, path => edit.Text = path));
        Control buttons = kind == "mod" ? Row(browse, ActionButton(T("PackExtension"), () => _ = Pick("cpk", path => edit.Text = path))) : browse;
        var field = Column(Text(label, 13, Look.Muted, true), Pair(edit, buttons)); field.Spacing = 6;
        return field;
    }

    static Control Card(string caption, params Control[] children)
    {
        var stack = Column(children);
        stack.Spacing = 14;
        var content = Column(Look.Caption(caption), stack);
        content.Spacing = 12;
        return new Border
        {
            Background = Look.Card, BorderBrush = Look.Accent, BorderThickness = new(2, 0, 0, 0),
            Padding = new(22, 16, 22, 20), Child = content
        };
    }

    async Task Pick(string kind, Action<string> set)
    {
        try
        {
            IStorageItem? item;
            if (kind is "folder" or "mod")
                item = (await StorageProvider.OpenFolderPickerAsync(new())).FirstOrDefault();
            else if (kind == "3dsx")
                item = await StorageProvider.SaveFilePickerAsync(new() { SuggestedFileName = Path.GetFileName(config.Target), DefaultExtension = "3dsx" });
            else item = (await StorageProvider.OpenFilePickerAsync(new()
            {
                FileTypeFilter = [new FilePickerFileType(kind.ToUpperInvariant()) { Patterns = ["*." + kind, "*." + kind.ToUpperInvariant()] }]
            })).FirstOrDefault();
            if (item?.TryGetLocalPath() is { } path) set(path);
        }
        catch (Exception ex) { ShowError(ex); }
    }

    static CheckBox Toggle(string label, bool initial, Action<bool> change)
    {
        var box = new CheckBox { Content = label, IsChecked = initial };
        box.IsCheckedChanged += (_, _) => change(box.IsChecked == true);
        return box;
    }
    static NumericUpDown Number(int value, int min, int max, Action<int> change)
    {
        var input = new NumericUpDown { Minimum = min, Maximum = max, Value = value, Width = 132, FormatString = "0", MinHeight = 40 };
        input.ValueChanged += (_, _) => change((int)(input.Value ?? min));
        return input;
    }
    Control LanguagePicker()
    {
        var languages = Strings.Languages();
        var picker = new ComboBox { MinWidth = 220, MinHeight = 40 };
        picker.Items.Add(T("SystemLanguage"));
        foreach (var culture in languages) picker.Items.Add(Strings.Native(culture));
        picker.SelectedIndex = languages.ToList().FindIndex(c => c.Name == config.Language) + 1;
        picker.SelectionChanged += (_, _) =>
        {
            var language = picker.SelectedIndex <= 0 ? "" : languages[picker.SelectedIndex - 1].Name;
            if (language != config.Language) Avalonia.Threading.Dispatcher.UIThread.Post(() => SwitchLanguage(language));
        };
        return picker;
    }

    // Rebuilds the window in another language, keeping the settings and a running update download.
    internal LauncherWindow? SwitchLanguage(string language)
    {
        if (job != null) { status.Text = T("Busy"); return null; }
        config.Language = language;
        if (!preview) try { config.Save(); } catch (Exception ex) { ShowError(ex); }
        Strings.Use(language);
        var next = new LauncherWindow(preview, updates, config)
        {
            Width = Width, Height = Height, Position = Position, WindowStartupLocation = WindowStartupLocation.Manual, WindowState = WindowState
        };
        next.Navigate(Screen.Settings);
        if (Application.Current?.ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop) desktop.MainWindow = next;
        next.Show();
        swapping = true;
        motion?.Cancel();
        Close();
        return next;
    }

    static void Open(string path) => Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });
    Control SdField() => Field(T("TargetFolder"), config.Sd, v => config.Sd = v);
    Control IsoField() => Field(T("Image"), config.Iso, v => config.Iso = v, "iso");
    Control PermitReplace() => Toggle(T("Replace"), replace, v => replace = v);
    static Control Note(string text) => Text(text, 13, Look.Muted);

    Control Page()
    {
        var page = Column();
        page.Spacing = 18;
        page.Margin = new(40, 10, 36, 28);
        void Add(params Control[] items) { foreach (var item in items) page.Children.Add(item); }
        switch (CurrentPage)
        {
            case Screen.Build:
                Add(Card(T("GameSection"), IsoField(), Field(T("Output"), config.Output, v => config.Output = v, "3dsx", config.Target)),
                    Card(T("SdSection"), SdField(), Toggle(T("AlsoCopy"), config.CopyToSd, v => config.CopyToSd = v), PermitReplace()),
                    Row(ActionButton(T("StartBuild"), () => _ = Run(new(TaskKind.Build)), "primary"),
                        ActionButton(T("Install"), () => _ = Run(new(TaskKind.Build), true))),
                    Note(T("BuildHelp")));
                break;
            case Screen.Mods:
                Add(Card(T("ModSection"), SdField(), IsoField(), Field(T("ModSource"), mod, v => mod = v, "mod"),
                        ActionButton(T("AddMod"), () => _ = Run(new(TaskKind.Mod, mod, Replace: replace)), "primary")),
                    Card(T("TextureSection"), Field(T("PackFolder"), pack, v => pack = v),
                        Row(Number(maxSize, 1, 8192, v => maxSize = v), Text(T("Maximum"), 13, Look.Muted),
                            ActionButton(T("AddTextures"), () => _ = Run(new(TaskKind.Textures, pack, Replace: replace, Size: maxSize))))),
                    PermitReplace(), ActionButton(T("ToolsFolder"), () => Open(Path.Combine(config.Folder, "tools"))));
                break;
            case Screen.Saves:
                Add(Card(T("ImportSection"), SdField(), Field(T("ImportSource"), save, v => save = v),
                        ActionButton(T("Import"), () => _ = Run(new(TaskKind.Import, save, Replace: replace)), "primary")),
                    Card(T("ExportSection"), Field(T("ExportSource"), exported, v => exported = v),
                        Field(T("ExportFolder"), destination, v => destination = v),
                        ActionButton(T("Export"), () => _ = Run(new(TaskKind.Export, exported, destination, replace)))),
                    PermitReplace(), Note(T("Backup")));
                break;
            case Screen.Versions:
                updateText = Text(updates.Status, 14, Look.Ink);
                updateBar = new ProgressBar { Maximum = 100, Height = 3, MinHeight = 3 };
                restartNow = ActionButton(T("RestartUpdate"), RestartToUpdate, "primary");
                Add(Card(T("UpdateSection"), Text(T("Installed", Updates.Version), 20, Look.Ink, true), updateText, updateBar,
                        Row(restartNow, ActionButton(T("CheckUpdates"), () => _ = updates.Check(lifetime.Token)),
                            ActionButton(T("Releases"), () => Open(Updates.Repository + "/releases"))),
                        Toggle(T("AutoUpdate"), config.AutoUpdate, v =>
                        {
                            config.AutoUpdate = v;
                            if (v) _ = updates.Check(lifetime.Token);
                        })),
                    Card(T("NotesFor", NotesVersion), Notes()));
                fresh = false;
                RefreshUpdates();
                break;
            case Screen.Log:
                var log = new TextBox
                {
                    IsReadOnly = true,
                    AcceptsReturn = true,
                    TextWrapping = TextWrapping.Wrap,
                    Height = 360,
                    FontSize = 12.5,
                    FontFamily = new FontFamily("Cascadia Mono, Consolas, Menlo, DejaVu Sans Mono, monospace"),
                    Padding = new(14, 10),
                    VerticalContentAlignment = VerticalAlignment.Top,
                    Text = File.Exists(Settings.Log) ? string.Join("\n", File.ReadLines(Settings.Log).TakeLast(250)) : T("Empty")
                };
                Add(Card(T("LogFile"), Note(Settings.Log), log,
                    Row(ActionButton(T("Refresh"), () => Navigate(Screen.Log)), ActionButton(T("OpenFolder"), () => Open(Settings.Data)))));
                log.CaretIndex = log.Text?.Length ?? 0;
                break;
            case Screen.Settings:
                Add(Card(T("BuilderSection"), Field(T("BuilderPath"), config.BuilderFolder, v => config.BuilderFolder = v, "folder", AppContext.BaseDirectory),
                        Field(T("ToolsName"), config.Tools, v => config.Tools = v, "folder", T("Automatic")),
                        Field(T("Work"), config.Work, v => config.Work = v, "folder", config.Cache),
                        Pair(Text(T("Jobs"), 13, Look.Muted, true), Number(config.Jobs, 0, 256, v => config.Jobs = v))),
                    Card(T("Interface"), Pair(Text(T("LanguageSetting"), 13, Look.Muted, true), LanguagePicker()), Toggle(T("MotionSetting"), config.Motion, v =>
                    {
                        config.Motion = v;
                        Motion.Enabled = v && !preview;
                    })),
                    Row(ActionButton(T("Save"), () => { config.Save(); Done(T("Saved")); }, "primary"),
                        ActionButton(T("GetTools"), () => Open("https://devkitpro.org/wiki/Getting_Started"))));
                break;
        }
        page.IsEnabled = job == null || CurrentPage == Screen.Log;
        rail.IsEnabled = job == null;
        // Fill the width up to a readable maximum, anchored left.
        var column = new Grid { ColumnDefinitions = { new ColumnDefinition(GridLength.Star) { MaxWidth = 1036 }, new ColumnDefinition(GridLength.Auto) } };
        column.Children.Add(page);
        return new ScrollViewer { Content = column };
    }

    // Reflect the update state without rebuilding the page, so progress does not flicker.
    void RefreshUpdates()
    {
        if (updateNow != null)
        {
            updateNow.IsVisible = updates.Ready || fresh;
            updateNow.Content = updates.Ready ? T("UpdateTo", updates.Latest) : T("WhatsNew", Updates.Version);
        }
        if (CurrentPage != Screen.Versions || updateText == null) return;
        updateText.Text = updates.Status;
        updateText.Foreground = updates.Now == Updates.State.Failed ? Look.Error : updates.Ready ? Look.Mint : Look.Ink;
        updateBar!.IsVisible = updates.Now == Updates.State.Downloading;
        updateBar.Value = updates.Percent;
        restartNow!.IsVisible = updates.Ready;
        if (notesVersion != NotesVersion && notesTask == null) notesTask = GetNotes();
    }

    void RestartToUpdate()
    {
        if (job != null) { status.Text = T("Busy"); return; }
        try { config.Save(); updates.Restart(); }
        catch (Exception ex) { ShowError(ex); }
    }
    void ShowError(Exception ex) { status.Foreground = Look.Error; status.Text = ex.Message; }
    void Done(string text) { status.Foreground = Look.Mint; status.Text = text; }

    async Task Run(Request request, bool installOnly = false)
    {
        if (job != null) return;
        var overwrite = replace;
        replace = false;
        using var cts = new CancellationTokenSource();
        job = cts;
        status.Foreground = Look.Accent; progress.Value = 0;
        progress.IsIndeterminate = true;
        status.Text = T("Preparing");
        cancel.IsVisible = request.Kind == TaskKind.Build;
        body.IsEnabled = false;
        rail.IsEnabled = false;
        try
        {
            config.Save();
            if (!installOnly)
            {
                var result = await Builder.Run(config, request, (step, fraction) =>
                {
                    progress.IsIndeterminate = false;
                    progress.Value = fraction;
                    status.Text = T("Seconds", step, fraction);
                }, cts.Token);
                builderVersion = result.Version!;
                latest = result.Latest ?? T("Unavailable");
                Done(T("Finished", result.Output));
                if (request.Kind == TaskKind.Check)
                {
                    Done(result.Latest == null ? T("Offline") : T("Checked"));
                }
            }
            if (installOnly || (request.Kind == TaskKind.Build && config.CopyToSd))
            {
                status.Foreground = Look.Accent;
                status.Text = T("Copying");
                await Builder.Install(config, overwrite, cts.Token);
                Done(T("InstalledSD"));
            }
            progress.Value = 1;
        }
        catch (OperationCanceledException) { progress.Value = 0; status.Foreground = Look.Muted; status.Text = T("Cancelled"); }
        catch (Exception ex) { ShowError(ex); }
        finally
        {
            progress.IsIndeterminate = false;
            job = null; cancel.IsVisible = false; body.IsEnabled = true; rail.IsEnabled = true;
            Navigate(CurrentPage);
        }
    }

    // The notes of the version found, or of the installed one, so they stay readable after updating.
    string NotesVersion => updates.Latest.Length > 0 ? updates.Latest : Updates.Version;

    Control Notes() => notesVersion == NotesVersion && releaseNotes != null
        ? Markdown.Render(releaseNotes, Open, Updates.Repository)
        : Text(preview ? T("NoNotes", NotesVersion) : T("LoadingNotes"), 13, Look.Muted);

    // Tests show a version's notes without the network.
    internal void ShowNotes(string version, string markdown)
    {
        (notesVersion, releaseNotes) = (version, markdown);
        if (CurrentPage == Screen.Versions) Navigate(Screen.Versions);
    }

    async Task GetNotes()
    {
        if (preview) return;
        var version = NotesVersion;
        string text;
        try
        {
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(8) };
            http.DefaultRequestHeaders.UserAgent.ParseAdd($"P3P3DS-Launcher/{Updates.Version}");
            using var notes = JsonDocument.Parse(await http.GetStringAsync($"https://api.github.com/repos{new Uri(Updates.Repository).AbsolutePath}/releases/tags/v{version}", lifetime.Token));
            text = notes.RootElement.GetProperty("body").GetString() is { Length: > 0 } body ? body : T("NoNotes", version);
        }
        catch (HttpRequestException ex) when (ex.StatusCode == System.Net.HttpStatusCode.NotFound) { text = T("NoNotes", version); }
        catch (OperationCanceledException) when (lifetime.IsCancellationRequested) { return; }
        catch (Exception ex) { text = T("NotesFailed", ex.Message); }
        notesTask = null;
        if (version != NotesVersion) { RefreshUpdates(); return; }
        (notesVersion, releaseNotes) = (version, text);
        if (CurrentPage == Screen.Versions && job == null) Navigate(Screen.Versions);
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
