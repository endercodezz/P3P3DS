using Avalonia;
using Avalonia.Input;
using Avalonia.Headless;
using Avalonia.Threading;
using Avalonia.LogicalTree;
using System.Globalization;
using P3P3DS.Launcher;

static string Placeholders(string text) =>
    string.Join(",", System.Text.RegularExpressions.Regex.Matches(text, @"\{\d[^}]*\}").Select(m => m.Value).Order());

static void Assert(bool ok, [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
{
    if (!ok) throw new Exception($"Launcher regression at line {line}");
}

static List<Avalonia.Controls.Button> Buttons(LauncherWindow w, string kind) =>
    [.. w.GetLogicalDescendants().OfType<Avalonia.Controls.Button>().Where(b => b.Classes.Contains(kind))];

static Rect Place(Avalonia.Controls.Control c, Avalonia.Visual window) =>
    new(c.TranslatePoint(default, window) ?? throw new Exception("Not in the window"), c.Bounds.Size);

if (args.Contains("--progress-json"))
{
    Console.WriteLine("""{"event":"start","protocol":1,"builder":"0.4.1","mode":"build"}""");
    if (args.Contains("--list-translations"))
    {
        foreach (var (id, language) in new[] { ("ru-test", "Русский"), ("es-test", "Español") })
            Console.WriteLine($$"""{"event":"translation","id":"{{id}}","language":"{{language}}","team":"Team","version":"1.0","page":"https://example.com/{{id}}"}""");
        Console.WriteLine("""{"event":"done","ok":true,"output":""}""");
        return 0;
    }
    // The mods of the stand-in are the lines "<id> <name>" of a file on the card.
    var mods = args.Contains("--sd") ? Path.Combine(args[Array.IndexOf(args, "--sd") + 1], "stand-in mods.txt") : "";
    if (args.Contains("--list-mods") || args.Contains("--arrange-mods"))
    {
        var known = File.Exists(mods) ? File.ReadAllLines(mods).Select(l => l.Split(' ', 2)).ToList() : [];
        if (args.Contains("--arrange-mods"))
            File.WriteAllLines(mods, args[Array.IndexOf(args, "--arrange-mods") + 1].Split(',').Select(id => string.Join(' ', known.Single(m => m[0] == id))));
        else foreach (var m in known) Console.WriteLine($$"""{"event":"mod","id":"{{m[0]}}","name":"{{m[1]}}","translation":""}""");
        Console.WriteLine("""{"event":"done","ok":true,"output":""}""");
        return 0;
    }
    Console.WriteLine("""{"event":"progress","fraction":0.5,"step":"Test","eta_seconds":10}""");
    if (args.Contains("--import-save")) Thread.Sleep(20000);
    if (args.Contains("--install-mod"))
    {
        Console.WriteLine("""{"event":"done","ok":false,"error":"exists","reason":"occupied"}""");
        return 1;
    }
    Console.WriteLine("""{"event":"update","version":"1.0.0"}""");
    Console.WriteLine("""{"event":"done","ok":true,"output":"ok.3dsx"}""");
    return 0;
}

var output = Path.GetFullPath(args[0]);
Directory.CreateDirectory(output);
var scratch = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
Environment.SetEnvironmentVariable("P3P3DS_LAUNCHER_DATA", scratch);
AppBuilder.Configure<App>().UseSkia().WithInterFont()
    .UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false }).SetupWithoutStarting();
var neutral = Strings.Keys(CultureInfo.InvariantCulture);
foreach (var culture in new[] { "en", "es", "ru" })
{
    // Every translation carries the same keys and the same format placeholders.
    var texts = Strings.Keys(new CultureInfo(culture));
    Assert(texts.Count == neutral.Count && texts.All(t => neutral.TryGetValue(t.Key, out var n) && Placeholders(n) == Placeholders(t.Value)));
    CultureInfo.CurrentUICulture = new CultureInfo(culture);
    foreach (var (width, height) in new[] { (1200, 720), (900, 590), (1600, 900) })
    {
        var window = new LauncherWindow(true) { Width = width, Height = height };
        window.Show();
        Assert(Product.Repository.StartsWith("https://github.com/") && window.Icon != null);
        window.KeyPressQwerty(PhysicalKey.ArrowDown, RawInputModifiers.None);
        window.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
        Assert(window.CurrentPage == Screen.Mods);
        window.KeyPressQwerty(PhysicalKey.Escape, RawInputModifiers.None);
        Assert(window.CurrentPage == Screen.Home);
        window.KeyPressQwerty(PhysicalKey.ArrowUp, RawInputModifiers.None);
        foreach (var screen in Enum.GetValues<Screen>())
        {
            window.Navigate(screen);
            for (int tab = 0; tab == 0 || tab < Buttons(window, "tab").Count; tab++)
            {
                if (tab > 0) window.OpenTab(tab);
                Dispatcher.UIThread.RunJobs();
                using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
                frame.Save(Path.Combine(output, $"{culture}-{width}x{height}-screen-{(int)screen}{(tab > 0 ? "-" + tab : "")}.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
                if (screen == Screen.Home) continue;
                // Nothing to press may hide below the window's edge (#289), and an empty form needs no scrolling.
                var inside = new Rect(0, 0, width, height);
                foreach (var button in Buttons(window, "act").Concat(Buttons(window, "tab")))
                    if (button.IsEffectivelyVisible && !inside.Contains(Place(button, window)))
                        throw new Exception($"Out of sight: {button.Content}, {screen} {tab}, {culture} {width}x{height}");
                Assert(screen == Screen.Log || Buttons(window, "primary").Count(b => b.IsEffectivelyVisible) == (screen == Screen.Versions || (screen, tab) is (Screen.Mods, 2) or (Screen.Settings, 2) ? 0 : 1));
                // The About tab names the author and the licence (#327).
                if ((screen, tab) == (Screen.Settings, 2))
                {
                    var about = string.Join('\n', window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Select(t => t.Text));
                    Assert(about.Contains("enderlit") && about.Contains("GPL-3.0-or-later") && about.Contains("Jessica Natalia") && about.Contains(Product.Version));
                }
                if (window.GetLogicalDescendants().OfType<LongPage>().SingleOrDefault() is { More.IsVisible: true })
                    throw new Exception($"Does not fit: {screen} {tab}, {culture} {width}x{height}");
            }
        }
        window.Close();
    }
}
// Italic headings keep the whole of their last letter: more room on the right shows nothing more.
{
    int RightEdge(string text, double size, bool room)
    {
        var heading = Look.Heading(text, size);
        if (room) { heading.Padding = new(0, 0, size * 2, 0); heading.Background = Avalonia.Media.Brushes.Transparent; }
        heading.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
        var window = new Avalonia.Controls.Window { Width = 900, Height = 140, Background = Avalonia.Media.Brushes.Black, Content = heading };
        window.Show();
        Dispatcher.UIThread.RunJobs();
        using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
        using var pixels = frame.Lock();
        int right = 0;
        for (int y = 0; y < pixels.Size.Height; y++)
            for (int x = 0; x < pixels.Size.Width; x++)
                if (System.Runtime.InteropServices.Marshal.ReadByte(pixels.Address, y * pixels.RowBytes + x * 4 + 1) > 60) right = Math.Max(right, x);
        window.Close();
        return right;
    }
    foreach (var text in new[] { "P3P3DS", "МОДЫ", "НАСТРОЙКИ", "BUILD" })
        foreach (var size in new[] { 44.0, 96 })
        {
            int edge = RightEdge(text, size, false), whole = RightEdge(text, size, true);
            if (whole < 50 || edge != whole) throw new Exception($"Heading cut at {edge} of {whole}: {text}, {size}");
        }
}
// Release notes are GitHub Markdown: blocks become controls, links open only http(s).
{
    const string notes = """
        ## What's new
        The **launcher** replaces the *Builder* wizard; see [the guide](https://example.com/guide) and #174.
        A `code span`, ~~old~~ text, snake_case_name and <https://example.com/a>.

        - First item
        - Second item with **bold**
          - Nested item
        1. Numbered
        2. [ ] Task box
        > Quoted [bad link](javascript:alert(1))

        ```
        python tools/build.py
        ```

        | Asset | System |
        |---|---|
        | Setup.exe | Windows |

        ---
        <!-- hidden --><b>tag dropped</b>
        """;
    var opened = new List<string>();
    var doc = (Avalonia.Controls.StackPanel)Markdown.Render(notes, opened.Add, Product.Repository);
    var blocks = doc.Children;
    var all = doc.GetLogicalDescendants().ToList();
    static IEnumerable<Avalonia.Controls.Documents.Inline> Flat(IEnumerable<Avalonia.Controls.Documents.Inline> inlines) =>
        inlines.SelectMany(i => i is Avalonia.Controls.Documents.Span s ? Flat(s.Inlines) : [i]);
    var runs = all.OfType<Avalonia.Controls.TextBlock>().SelectMany(t => Flat(t.Inlines ?? [])).ToList();
    string Plain(Avalonia.Controls.TextBlock t) => string.Concat(Flat(t.Inlines!).OfType<Avalonia.Controls.Documents.Run>().Select(r => r.Text));
    var heading = (Avalonia.Controls.TextBlock)blocks[0];
    Assert(Plain(heading) == "What's new" && heading.FontWeight == Avalonia.Media.FontWeight.Bold);
    var links = runs.OfType<Markdown.LinkRun>().ToList();
    Assert(links.Select(l => l.Text).SequenceEqual(["the guide", "#174", "https://example.com/a"]));
    Assert(links[1].Url == Product.Repository + "/issues/174");
    Assert(Plain((Avalonia.Controls.TextBlock)blocks[1]).Contains("snake_case_name"));
    Assert(!runs.OfType<Avalonia.Controls.Documents.Run>().Any(r => r.Text!.Contains("hidden") || r.Text.Contains("<b>") || r.Text.Contains("alert")));
    Assert(all.OfType<Avalonia.Controls.TextBlock>().Any(t => t.Text == "python tools/build.py"));
    // heading, paragraph, bullets, numbers, quote, code, table, rule, then the text of the dropped tag
    Assert(blocks.Count == 9 && Plain((Avalonia.Controls.TextBlock)blocks[8]) == "tag dropped");
    foreach (var culture in new[] { "en", "es", "ru" })
    {
        CultureInfo.CurrentUICulture = new CultureInfo(culture);
        var window = new LauncherWindow(true) { Width = 1200, Height = 1100 };
        window.Show();
        window.Navigate(Screen.Versions);
        window.ShowNotes(Product.Version, notes);
        Dispatcher.UIThread.RunJobs();
        using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
        frame.Save(Path.Combine(output, $"{culture}-notes.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
        // Longer than the window: a button says so, goes down, and leaves at the end (#289).
        window.Height = 590;
        Dispatcher.UIThread.RunJobs();
        var page = window.GetLogicalDescendants().OfType<LongPage>().Single();
        Assert(page.More.IsVisible);
        using var cut = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
        cut.Save(Path.Combine(output, $"{culture}-notes-cut.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
        for (int i = 0; i < 20 && page.More.IsVisible; i++)
        {
            var from = page.Scroll.Offset.Y;
            page.More.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Avalonia.Controls.Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Assert(page.Scroll.Offset.Y > from);
        }
        Assert(!page.More.IsVisible);
        window.Close();
    }
}
// Languages come from the shipped translations; switching rebuilds the window in place.
{
    var languages = Strings.Languages();
    Assert(languages.Select(c => c.Name).SequenceEqual(["en", "es", "ru"]));
    Assert(languages.Select(Strings.Native).SequenceEqual(["English", "Español", "Русский"]));
    Strings.Use("en");
    var window = new LauncherWindow(true) { Width = 1200, Height = 720 };
    window.Show();
    window.Navigate(Screen.Settings);
    Dispatcher.UIThread.RunJobs();
    var picker = window.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single();
    Assert(picker.SelectedIndex == 0 && picker.ItemCount == 4);
    LauncherWindow? opened = null;
    using var subscription = Avalonia.Controls.Window.WindowOpenedEvent.AddClassHandler<LauncherWindow>(
        (sender, _) => opened = sender);
    picker.SelectedIndex = 3;
    Dispatcher.UIThread.RunJobs();
    Assert(window.ClosedForUpdates && !window.IsVisible && CultureInfo.CurrentUICulture.Name == "ru");
    var next = opened ?? throw new Exception("Language picker did not reopen the window");
    Assert(window.SwitchLanguage("en") == null && !next.ClosedForUpdates);
    next.Width = 1200; next.Height = 720;
    Dispatcher.UIThread.RunJobs();
    Assert(next.CurrentPage == Screen.Settings);
    var texts = next.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Select(t => t.Text).ToList();
    Assert(texts.Contains("Язык") && !texts.Contains("Language"));
    Assert(next.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single().SelectedIndex == 3);
    using var frame = next.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
    frame.Save(Path.Combine(output, "ru-language.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    next.Close();
    Assert(next.ClosedForUpdates);
    // The language button is in sight on the title screen and beside every page, and keeps the place (#289).
    var third = new LauncherWindow(true) { Width = 900, Height = 590 };
    third.Show();
    foreach (var screen in Enum.GetValues<Screen>())
    {
        third.Navigate(screen);
        Dispatcher.UIThread.RunJobs();
        var button = Buttons(third, "language").Single(b => b.IsEffectivelyVisible);
        Assert(new Rect(0, 0, 900, 590).Contains(Place(button, third)));
        Assert(((Avalonia.Controls.MenuFlyout)button.Flyout!).Items.OfType<Avalonia.Controls.MenuItem>().Select(i => i.Header).SequenceEqual(["English", "Español", "Русский"]));
    }
    // What was typed into the pages without a setting stays too.
    third.Navigate(Screen.Saves);
    Dispatcher.UIThread.RunJobs();
    third.GetLogicalDescendants().OfType<Avalonia.Controls.TextBox>().First().Text = "typed source";
    Dispatcher.UIThread.RunJobs();
    third.Navigate(Screen.Build);
    third.OpenTab(2);
    var english = (Avalonia.Controls.MenuItem)((Avalonia.Controls.MenuFlyout)Buttons(third, "language").First(b => b.IsEffectivelyVisible).Flyout!).Items[0]!;
    opened = null;
    english.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Avalonia.Controls.MenuItem.ClickEvent));
    Dispatcher.UIThread.RunJobs();
    Assert(opened is { CurrentPage: Screen.Build } && Buttons(opened, "tab")[2].Classes.Contains("selected") && CultureInfo.CurrentUICulture.Name == "en");
    opened!.Navigate(Screen.Saves);
    Dispatcher.UIThread.RunJobs();
    Assert(opened.GetLogicalDescendants().OfType<Avalonia.Controls.TextBox>().First().Text == "typed source");
    // Escape in an open list closes the list, not the page.
    opened.Navigate(Screen.Settings);
    Dispatcher.UIThread.RunJobs();
    var list = opened.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single();
    list.Focus();
    list.IsDropDownOpen = true;
    Dispatcher.UIThread.RunJobs();
    opened.KeyPressQwerty(PhysicalKey.Escape, RawInputModifiers.None);
    Assert(!list.IsDropDownOpen && opened.CurrentPage == Screen.Settings);
    // A tab opened from the keyboard keeps the focus.
    Buttons(opened, "tab")[1].Focus();
    opened.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
    Dispatcher.UIThread.RunJobs();
    Assert(Buttons(opened, "tab")[1] is { IsFocused: true } reached && reached.Classes.Contains("selected"));
    opened.Close();
    Strings.Use("");
}
CultureInfo.CurrentUICulture = CultureInfo.InvariantCulture;
Console.WriteLine($"Scene layers built in {Classroom.LastBuild.TotalMilliseconds:0} ms");

// Motion on: entrances and the wipe must settle on the resting state, and repeated
// navigation must not keep pages, animations or scene bitmaps alive.
Motion.Enabled = true;
// The bar of the title menu slides from row to row and always ends at the same right edge (#289).
{
    var window = new LauncherWindow(true) { Width = 1200, Height = 720 };
    window.Show();
    Dispatcher.UIThread.RunJobs();
    var plate = window.GetLogicalDescendants().OfType<Avalonia.Controls.Border>().Single(b => b.Name == "selection");
    double Edge() => plate.TranslatePoint(new Point(plate.Bounds.Width, 0), window)!.Value.X;
    void Tick(int milliseconds)
    {
        for (var time = System.Diagnostics.Stopwatch.StartNew(); time.ElapsedMilliseconds < milliseconds; Thread.Sleep(5))
        {
            AvaloniaHeadlessPlatform.ForceRenderTimerTick();
            Dispatcher.UIThread.RunJobs();
            if (Math.Abs(Edge() - 1200 - 34) > 3) throw new Exception($"The menu's bar is off by {Edge() - 1234:0} px at {time.ElapsedMilliseconds} ms");
        }
    }
    Tick(250);
    foreach (var (key, wait) in new[] { (PhysicalKey.ArrowUp, 60), (PhysicalKey.ArrowDown, 40), (PhysicalKey.ArrowUp, 250), (PhysicalKey.ArrowUp, 90), (PhysicalKey.ArrowUp, 250) })
    {
        window.KeyPressQwerty(key, RawInputModifiers.None);
        Tick(wait);
    }
    using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
    frame.Save(Path.Combine(output, "menu.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    window.Close();
}
{
    var window = new LauncherWindow(true);
    Motion.Enabled = true;
    window.Show();
    long Settle()
    {
        for (int i = 0; i < 40; i++) { AvaloniaHeadlessPlatform.ForceRenderTimerTick(); Dispatcher.UIThread.RunJobs(); }
        GC.Collect(); GC.WaitForPendingFinalizers(); GC.Collect();
        return GC.GetTotalMemory(true);
    }
    void Cycle() { foreach (var screen in Enum.GetValues<Screen>()) { window.Navigate(screen); Dispatcher.UIThread.RunJobs(); } window.Navigate(Screen.Home); }
    for (int i = 0; i < 5; i++) Cycle();
    var before = Settle();
    for (int i = 0; i < 60; i++) Cycle();
    var after = Settle();
    Console.WriteLine($"Memory after 60 navigation cycles: {(after - before) / 1024.0:0} KiB");
    Assert(after - before < 4 << 20);
    window.Close();
}
Motion.Enabled = false;
var s = new Settings { Iso = Path.Combine(scratch, "test image.iso"), Sd = scratch, BuilderFolder = AppContext.BaseDirectory };
// Run this test executable as a stand-in for the Builder in an isolated directory.
var fake = Path.Combine(scratch, "fake");
Directory.CreateDirectory(fake);
foreach (var f in Directory.EnumerateFiles(AppContext.BaseDirectory))
    File.Copy(f, Path.Combine(fake, Path.GetFileName(f)));
s.BuilderFolder = fake;
File.Copy(Environment.ProcessPath!, s.Exe);
// A running task (#241): pages stay readable, the log follows it, any kind can be cancelled.
{
    var window = new LauncherWindow(true, new Updates(), s) { Width = 1200, Height = 720 };
    window.Show();
    window.Navigate(Screen.Saves);
    Assert(Settings.ReadLog(5) == "");
    var task = window.Run(new(TaskKind.Import, scratch));
    var clock = System.Diagnostics.Stopwatch.StartNew();
    void Until(Func<bool> done)
    {
        while (!done())
        {
            Assert(clock.Elapsed < TimeSpan.FromSeconds(15));
            // A real loop: RunJobs alone does not fire dispatcher timers.
            using var slice = new CancellationTokenSource(20);
            Dispatcher.UIThread.MainLoop(slice.Token);
        }
    }
    window.Navigate(Screen.Home);
    Assert(window.CurrentPage == Screen.Saves);
    window.Navigate(Screen.Log);
    Until(() => window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBox>().Any(t => t.Text!.Contains("eta_seconds")));
    window.Navigate(Screen.Saves);
    Assert(window.CurrentPage == Screen.Saves && !task.IsCompleted);
    var stop = window.GetLogicalDescendants().OfType<Avalonia.Controls.Button>().Single(b => b.Content as string == Strings.T("Cancel"));
    Assert(stop.IsEffectivelyVisible && stop.IsEffectivelyEnabled);
    // While a task runs the dock shows it instead of the page's actions.
    Assert(!Buttons(window, "primary").Any(b => b.IsEffectivelyVisible) && window.GetLogicalDescendants().OfType<MoonPhase>().Single().IsEffectivelyVisible);
    using (var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing"))
        frame.Save(Path.Combine(output, "busy.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    stop.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Avalonia.Controls.Button.ClickEvent));
    Until(() => task.IsCompleted);
    Assert(!stop.IsVisible && Buttons(window, "primary").Count(b => b.IsEffectivelyVisible) == 1);
    window.Navigate(Screen.Home);
    Assert(window.CurrentPage == Screen.Home);

    static bool Says(LauncherWindow w, string text) => w.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Any(t => t.Text == text && t.IsEffectivelyVisible);
    // Installed mods (#242): listed with name and size, removed on the second click, nothing else touched.
    var game = Path.Combine(scratch, "p3p3ds");
    var bind = Path.Combine(game, "mods", "bind");
    Directory.CreateDirectory(Path.Combine(bind, "data"));
    Directory.CreateDirectory(Path.Combine(game, "mods", "bind.old"));
    File.WriteAllText(Path.Combine(bind, "data", "a.bin"), "12345");
    File.WriteAllText(Path.Combine(game, "mods", "mod2.cpk"), "cpk");
    File.WriteAllText(Path.Combine(game, "mods", "other.txt"), "mine");
    Directory.CreateDirectory(Path.Combine(game, "textures")); // empty: not a pack
    Installed.Remember(scratch, "mods/bind", Path.Combine(scratch, "Good Mod") + Path.DirectorySeparatorChar);
    var listed = Installed.Read(scratch, default);
    Assert(listed.Select(i => (i.Part, i.Name, i.Files, i.Bytes)).SequenceEqual([("mods/bind", "Good Mod", 1, 5L), ("mods/mod2.cpk", "", 1, 3L)]));
    Directory.SetLastWriteTimeUtc(bind, DateTime.UtcNow.AddMinutes(1)); // replaced by hand: not that mod any more
    Assert(Installed.Read(scratch, default)[0].Name == "");
    Assert(Installed.Read("relative", default).Count == 0);
    foreach (var part in new[] { "mods", "mods/../..", "mods/bind.old", "" })
    {
        try { Installed.Remove(scratch, part); Assert(false); }
        catch (ArgumentException) { }
    }
    List<Avalonia.Controls.Button> Removers() => [.. window.GetLogicalDescendants().OfType<Avalonia.Controls.Button>()
        .Where(b => b.Content as string is { } text && (text == Strings.T("Remove") || text == Strings.T("RemoveSure")))];
    void Click(Avalonia.Controls.Button b) => b.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Avalonia.Controls.Button.ClickEvent));
    clock.Restart();
    window.Height = 1000; // the whole page in the picture
    window.Navigate(Screen.Mods);
    window.OpenTab(2);
    Until(() => Removers().Count == 2);
    using (var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing"))
        frame.Save(Path.Combine(output, "installed.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    var first = Removers()[0];
    Click(first);
    Assert(Directory.Exists(bind) && first.Content as string == Strings.T("RemoveSure"));
    Click(first);
    Until(() => Removers().Count == 1);
    Assert(!Directory.Exists(bind) && !File.Exists(bind + ".name"));
    Assert(Directory.Exists(bind + ".old") && File.Exists(Path.Combine(game, "mods", "mod2.cpk")) && File.Exists(Path.Combine(game, "mods", "other.txt")));

    // Several mods in mods/bind (#274): one row each, the top one first; the Builder removes one
    // and changes the order; the last one goes without it.
    {
        var order = Path.Combine(scratch, "stand-in mods.txt");
        var packages = Path.Combine(game, "mods", "packages");
        File.WriteAllLines(order, ["a1 Lower mod", "b2 Upper mod"]);
        Directory.CreateDirectory(bind);
        File.WriteAllText(Path.Combine(bind, "x.bin"), "x");
        foreach (var id in new[] { "a1", "b2" })
        {
            Directory.CreateDirectory(Path.Combine(packages, id, "files"));
            File.WriteAllText(Path.Combine(packages, id, "files", "x.bin"), id);
        }
        File.Delete(Path.Combine(game, "mods", "mod2.cpk"));
        List<string> Names() => [.. window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Select(t => t.Text ?? "").Where(t => t.EndsWith(" mod") && t.Contains("er "))];
        bool Idle() => !stop.IsVisible;
        List<Avalonia.Controls.Button> Raisers() => [.. window.GetLogicalDescendants().OfType<Avalonia.Controls.Button>().Where(b => b.Content as string == Strings.T("Raise"))];
        window.Navigate(Screen.Saves);
        window.Navigate(Screen.Mods);
        clock.Restart();
        Until(() => Removers().Count == 2);
        Assert(Names().SequenceEqual(["Upper mod", "Lower mod"]) && Raisers().Count == 1 && Says(window, Strings.T("ModOrder")));
        using (var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing"))
            frame.Save(Path.Combine(output, "mods.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
        Click(Raisers()[0]);
        Until(() => Idle() && Names().SequenceEqual(["Lower mod", "Upper mod"]));
        Assert(File.ReadAllLines(order).SequenceEqual(["b2 Upper mod", "a1 Lower mod"]));
        var last = Removers()[1];
        Click(last);
        Assert(Names().Count == 2);
        Click(last);
        Until(() => Idle() && Names().SequenceEqual(["Lower mod"]) && Removers().Count == 1);
        Assert(File.ReadAllLines(order).SequenceEqual(["a1 Lower mod"]) && Directory.Exists(bind) && Raisers().Count == 0);
        // A folder the Builder cannot describe is one entry.
        File.WriteAllLines(order, [" mods/bind"]);
        window.Navigate(Screen.Saves);
        window.Navigate(Screen.Mods);
        Until(() => Removers().Count == 1 && Names().Count == 0);
        var only = Removers()[0];
        Click(only);
        Click(only);
        Until(() => Says(window, Strings.T("Removed")) && Removers().Count == 0);
        Assert(!Directory.Exists(bind) && !Directory.Exists(packages) && File.Exists(Path.Combine(game, "mods", "other.txt")));
        File.Delete(order);
    }

    // Translations (#180): the list comes from the Builder; a choice asks for the package and
    // changes the build; back to the original, files left on the card are pointed out.
    Avalonia.Controls.ComboBox Picker() => window.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single();
    bool Shown(string key) => window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Single(t => t.Text == Strings.T(key)).IsEffectivelyVisible;
    s.Translation = "gone"; // of an older Builder
    clock.Restart();
    window.Navigate(Screen.Build);
    Assert(Picker().ItemCount == 2 && Picker().SelectedIndex == 1); // stays until a list says otherwise
    Until(() => Picker().ItemCount == 3);
    Assert(s.Translation == "" && Picker().SelectedIndex == 0 && !Shown("TranslationHelp") && !Shown("TranslationLeft"));
    Assert(Says(window, Strings.T("TranslationGone", "gone")));
    Picker().SelectedIndex = 2;
    Assert(s.Translation == "es-test" && Shown("TranslationHelp"));
    using (var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing"))
        frame.Save(Path.Combine(output, "translation.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    window.Navigate(Screen.Saves);
    window.Navigate(Screen.Build);
    Assert(Picker().SelectedIndex == 2 && s.Translation == "es-test");
    try { new Request(TaskKind.Build).Arguments(s); Assert(false); } // no package yet
    catch (ArgumentException) { }
    s.TranslationFolder = Path.Combine(scratch, "package");
    var line = string.Join('|', new Request(TaskKind.Build, Replace: true).Arguments(s));
    Assert(line.Contains($"--translation|es-test|--translation-package|{s.TranslationFolder}|--sd|{scratch}|--replace"));
    Picker().SelectedIndex = 0;
    Directory.CreateDirectory(bind);
    File.WriteAllText(Path.Combine(bind, "translation.txt"), "es-test");
    window.Navigate(Screen.Saves);
    window.Navigate(Screen.Build);
    Assert(s.Translation == "" && Shown("TranslationLeft"));
    Assert(!new Request(TaskKind.Build).Arguments(s).Contains("--translation"));
    // The note follows the card field (#271), which is on the next tab.
    window.OpenTab(1);
    var sdField = window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBox>().Single(t => t.Text == scratch);
    sdField.Text = Path.Combine(scratch, "fake");
    Dispatcher.UIThread.RunJobs(); // the text event is queued
    window.OpenTab(0);
    Assert(!Shown("TranslationLeft"));
    window.OpenTab(1);
    window.GetLogicalDescendants().OfType<Avalonia.Controls.TextBox>().Single(t => t.Text == s.Sd).Text = scratch;
    Dispatcher.UIThread.RunJobs(); // the text event is queued
    window.OpenTab(0);
    Assert(Shown("TranslationLeft") && s.Sd == scratch);
    Directory.Delete(bind, true);
    // The Builder does not start (#271): the choice stays and the reason is shown; the original can
    // still be chosen; another Builder folder brings its own list.
    var bare = new Settings { BuilderFolder = Path.Combine(scratch, "missing"), Translation = "ru-test" };
    var other = new LauncherWindow(true, new Updates(), bare);
    Avalonia.Controls.ComboBox Choice() => other.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single();
    other.Show();
    clock.Restart();
    other.Navigate(Screen.Build);
    Until(() => Says(other, Strings.T("NoTranslations", Strings.T("NeedBuilder"))));
    Assert(bare.Translation == "ru-test" && Choice().SelectedIndex == 1 && Choice().ItemCount == 2);
    bare.BuilderFolder = fake;
    other.Navigate(Screen.Saves);
    other.Navigate(Screen.Build);
    Until(() => Choice().ItemCount == 3);
    Assert(bare.Translation == "ru-test" && Choice().SelectedIndex == 1);
    bare.BuilderFolder = Path.Combine(scratch, "missing");
    other.Navigate(Screen.Saves);
    other.Navigate(Screen.Build);
    Assert(bare.Translation == "ru-test" && Choice().ItemCount == 2);
    Choice().SelectedIndex = 0;
    Assert(bare.Translation == "");
    other.Close();
    window.Close();
}
Assert(Protocol.Step("Linking") == Strings.T("StepLink") && Protocol.Step("new step") == "new step");
// The steps repeat the Builder's texts: a reworded one would appear in English (#271).
{
    var folder = new DirectoryInfo(AppContext.BaseDirectory);
    while (folder != null && !File.Exists(Path.Combine(folder.FullName, "platform", "pc", "builder", "pipeline.cpp"))) folder = folder.Parent;
    var pipeline = File.ReadAllText(Path.Combine((folder ?? throw new Exception("Repository not found")).FullName, "platform", "pc", "builder", "pipeline.cpp"));
    var steps = System.Text.RegularExpressions.Regex.Matches(pipeline, "\\bprogress\\(\"([^\"]+)\"").Select(m => m.Groups[1].Value).ToHashSet();
    Assert(steps.SetEquals(Protocol.Steps.Keys));
    foreach (var key in Protocol.Steps.Values) Strings.T(key);
}
Assert(Protocol.Eta(30) == Strings.T("ETA", 30) && Protocol.Eta(600) == Strings.T("ETAMinutes", 10));
SynchronizationContext.SetSynchronizationContext(null);
double fraction = 0;
var result = await Builder.Run(s, new(TaskKind.Build), (_, value) => fraction = value, CancellationToken.None);
Assert(result.Latest == "1.0.0" && result.Output == "ok.3dsx" && fraction == .5);
try { await Builder.Run(s, new(TaskKind.Mod, scratch), (_, _) => { }, default); Assert(false); }
catch (InvalidDataException ex) { Assert(ex.Message == Strings.T("Occupied")); }
using var cancel = new CancellationTokenSource(350);
try { await Builder.Run(s, new(TaskKind.Import, scratch), (_, _) => { }, cancel.Token); Assert(false); }
catch (OperationCanceledException) { }
var invalid = new Protocol();
try { invalid.Read("""{"event":"start","protocol":2}""", (_, _) => { }); Assert(false); }
catch (InvalidDataException) { }
File.WriteAllText(s.Iso, "test");
File.WriteAllText(s.Target, "build");
// The SD card (#240): the same image is kept, another one needs permission before anything is
// copied, the homebrew is always replaced, progress reaches the end, no partial file stays.
{
    var homebrew = Path.Combine(s.Sd, "3ds", "p3p3ds.3dsx");
    var image = Path.Combine(s.Sd, "p3p3ds", "test image.iso");
    var steps = new List<double>();
    Assert(await Builder.NeedsImage(s, false, _ => { }, default) == image);
    await Builder.Install(s, image, steps.Add, default);
    Assert(File.ReadAllText(homebrew) == "build" && File.ReadAllText(image) == "test");
    Assert(steps.Count == 2 && steps[^1] == 1 && steps.SequenceEqual(steps.Order()));
    Assert(await Builder.NeedsImage(s, false, _ => Assert(false), default) == null); // same time: not read
    File.SetLastWriteTimeUtc(image, DateTime.UtcNow.AddDays(-1));
    steps.Clear();
    Assert(await Builder.NeedsImage(s, false, steps.Add, default) == null && steps.SequenceEqual([1.0])); // compared
    File.WriteAllText(s.Target, "rebuild");
    await Builder.Install(s, null, _ => { }, default);
    Assert(File.ReadAllText(homebrew) == "rebuild");
    foreach (var other in new[] { "tEst", "longer" })
    {
        File.WriteAllText(image, other);
        File.SetLastWriteTimeUtc(image, DateTime.UtcNow.AddDays(-1));
        try { await Builder.NeedsImage(s, false, _ => { }, default); Assert(false); }
        catch (IOException) { }
        Assert(await Builder.NeedsImage(s, true, _ => { }, default) == image);
    }
    // The console starts any .iso: another name on the card is the same image, or the one to replace.
    var renamed = Path.Combine(s.Sd, "p3p3ds", "renamed.iso");
    File.Move(image, renamed);
    try { await Builder.NeedsImage(s, false, _ => { }, default); Assert(false); }
    catch (IOException ex) { Assert(ex.Message == Strings.T("Conflict", renamed)); }
    await Builder.Install(s, await Builder.NeedsImage(s, true, _ => { }, default), _ => { }, default);
    Assert(File.ReadAllText(renamed) == "test" && !File.Exists(image));
    Assert(await Builder.NeedsImage(s, false, _ => { }, default) == null);
    File.Delete(renamed);
    File.WriteAllText(image, "longer");
    // A finished build chosen by hand is what is copied (#291); one that is gone is refused.
    s.Ready = Path.Combine(scratch, "older.3dsx");
    try { await Builder.Install(s, null, _ => { }, default); Assert(false); }
    catch (IOException ex) { Assert(ex.Message == Strings.T("NeedBuild")); }
    File.WriteAllText(s.Ready, "chosen");
    await Builder.Install(s, null, _ => { }, default);
    Assert(File.ReadAllText(homebrew) == "chosen" && File.ReadAllText(s.Target) == "rebuild");
    Assert(!string.Join('|', new Request(TaskKind.Build).Arguments(s)).Contains("older.3dsx")); // never the output of a build
    s.Ready = "";
    using var stop = new CancellationTokenSource();
    try { await Builder.Install(s, image, _ => stop.Cancel(), stop.Token); Assert(false); }
    catch (OperationCanceledException) { }
    Assert(File.ReadAllText(image) == "longer" && Directory.GetFiles(s.Sd, "*.partial", SearchOption.AllDirectories).Length == 0);
    await Builder.Install(s, image, _ => { }, default);
    Assert(File.ReadAllText(image) == "test");
}
// The console over FTP (#245), against a stand-in that answers like ftpd.
{
    foreach (var (text, host, port) in new[] { ("192.168.1.5", "192.168.1.5", 5000), (" ftp://10.0.0.2:21/ ", "10.0.0.2", 21), ("n3ds.local:5001", "n3ds.local", 5001) })
        Assert(Ftp.Parse(text) == (host, port));
    foreach (var text in new[] { "", ":5000", "10.0.0.2:", "10.0.0.2:0", "10.0.0.2:70000", "10.0.0.2\r\nDELE /x", "http://10.0.0.2" })
        Throws<ArgumentException>(() => Ftp.Parse(text));
    File.WriteAllText(s.Iso, "the image");
    File.WriteAllText(s.Target, "first");
    const string game = "/3ds/p3p3ds.3dsx", disc = "/p3p3ds/test image.iso";
    File.Delete(Path.Combine(s.Sd, "p3p3ds", "mods", "mod2.cpk")); // of the tests above
    using var console = new FakeFtpd();
    s.Console = console.Address;
    var steps = new List<double>();
    await Ftp.SendGame(s, false, steps.Add, default);
    Assert(console.Text(game) == "first" && console.Text(disc) == "the image" && console.Files.Count == 2);
    Assert(steps[^1] == 1 && steps.SequenceEqual(steps.Order()) && console.Folders.SetEquals(["/3ds", "/p3p3ds"]));
    File.WriteAllText(s.Target, "second");
    await Ftp.SendGame(s, false, _ => { }, default);
    Assert(console.Text(game) == "second" && console.Uploads(disc) == 1); // the image stays
    s.Ready = Path.Combine(scratch, "older.3dsx");
    await Ftp.SendGame(s, false, _ => { }, default);
    Assert(console.Text(game) == "chosen" && File.ReadAllText(s.Target) == "second");
    s.Ready = "";
    File.WriteAllText(s.Iso, "another image");
    try { await Ftp.SendGame(s, false, _ => { }, default); Assert(false); }
    catch (IOException) { }
    Assert(console.Text(disc) == "the image" && console.Uploads(game) == 3); // refused before anything is sent
    // The image on the console stays when the user says so, or has none here (#291).
    int games = console.Uploads(game);
    s.KeepImage = true;
    await Ftp.SendGame(s, true, _ => { }, default);
    s.KeepImage = false;
    var iso = s.Iso;
    s.Iso = "";
    await Ftp.SendGame(s, false, _ => { }, default);
    Assert(console.Text(disc) == "the image" && console.Uploads(disc) == 1 && console.Uploads(game) == games + 2);
    // The console starts any .iso: the same image under another name is not sent again, and
    // another one takes its place instead of lying beside it.
    s.Iso = Path.Combine(scratch, "renamed.iso");
    File.WriteAllText(s.Iso, "the image");
    await Ftp.SendGame(s, false, _ => { }, default);
    File.WriteAllText(s.Iso, "another");
    try { await Ftp.SendGame(s, false, _ => { }, default); Assert(false); }
    catch (IOException ex) { Assert(ex.Message == Strings.T("OtherImage", disc)); }
    Assert(console.Files.Count == 2 && console.Uploads(disc) == 1);
    await Ftp.SendGame(s, true, _ => { }, default);
    Assert(console.Text(disc) == "another" && console.Files.Count == 2);
    using (var empty = new FakeFtpd())
    {
        (s.Console, s.KeepImage) = (empty.Address, true);
        try { await Ftp.SendGame(s, false, _ => { }, default); Assert(false); }
        catch (IOException ex) { Assert(ex.Message == Strings.T("NoConsoleImage") && empty.Files.Count == 0); }
        (s.Console, s.KeepImage) = (console.Address, false);
    }
    console.Files[disc] = "the image"u8.ToArray();
    s.Iso = iso;
    using (var stop = new CancellationTokenSource())
        try { await Ftp.SendGame(s, true, _ => stop.Cancel(), stop.Token); Assert(false); }
        catch (OperationCanceledException) { }
    Assert(console.Text(disc) == "the image" && console.Files.Count == 2 && !console.Interrupted); // no partial file left
    // Cancelled while the old image goes: the new one still takes its place.
    using (var stop = new CancellationTokenSource())
    {
        console.Renamed = path => { if (path == disc + ".replaced") stop.Cancel(); };
        try { await Ftp.SendGame(s, true, _ => { }, stop.Token); Assert(false); }
        catch (OperationCanceledException) { }
        console.Renamed = null;
    }
    Assert(console.Files.TryGetValue(disc, out var whole) && whole.SequenceEqual("another image"u8.ToArray()) && console.Files.Count == 2);
    console.Files[disc] = "the image"u8.ToArray();
    console.Lose = 1; // a full card: the file arrives short
    try { await Ftp.SendGame(s, true, _ => { }, default); Assert(false); }
    catch (IOException) { }
    Assert(console.Text(disc) == "the image" && console.Files.Count == 2);
    console.Lose = 0;
    await Ftp.SendGame(s, true, _ => { }, default);
    Assert(console.Text(disc) == "another image");
    // The new file does not get its place (#299): the old one is never lost, and the next try cleans up.
    {
        const string old = disc + ".replaced";
        async Task Fails()
        {
            console.Files[disc] = "the image"u8.ToArray();
            try { await Ftp.SendGame(s, true, _ => { }, default); Assert(false); }
            catch (IOException) { }
            (console.Refuse, console.Cut, console.LoseReply) = (null, null, null);
        }
        async Task Recovers()
        {
            await Ftp.SendGame(s, true, _ => { }, default);
            Assert(console.Text(disc) == "another image" && console.Files.Count == 2);
        }
        // Refused: the old file is back at once.
        foreach (var refused in new[] { "RNFR " + disc + ".partial", "RNFR " + disc, "RNTO " + old })
        {
            console.Refuse = line => line == refused;
            await Fails();
            Assert(console.Text(disc) == "the image" && console.Files.Count == 2);
            await Recovers();
        }
        // The way back is refused too: it waits under the other name.
        console.Refuse = line => line == "RNTO " + disc;
        await Fails();
        Assert(!console.Files.ContainsKey(disc) && console.Text(old) == "the image");
        await Recovers();
        // The connection ends between the two steps. Without a new image the old one simply returns.
        foreach (var keep in new[] { false, true })
        {
            console.Cut = line => line == "RNTO " + disc;
            await Fails();
            Assert(!console.Files.ContainsKey(disc) && console.Text(old) == "the image");
            s.KeepImage = keep;
            if (!keep) { await Recovers(); continue; }
            await Ftp.SendGame(s, true, _ => { }, default);
            Assert(console.Text(disc) == "the image" && !console.Files.ContainsKey(old));
            s.KeepImage = false;
            console.Files.Remove(disc + ".partial");
        }
        // Only the reply is lost: the new image is there and is not sent again.
        console.LoseReply = line => line == "RNTO " + disc;
        await Fails();
        Assert(console.Text(disc) == "another image" && console.Text(old) == "the image");
        int stored = console.Stored;
        await Recovers();
        Assert(console.Stored == stored + 1);
        // The old file cannot be deleted: the transfer has worked all the same.
        console.Files[disc] = "the image"u8.ToArray();
        console.Refuse = line => line == "DELE " + old;
        await Ftp.SendGame(s, true, _ => { }, default);
        Assert(console.Text(disc) == "another image" && console.Files.ContainsKey(old));
        console.Refuse = null;
        await Recovers();
    }
    // Mod layers and textures go along (#272): the same files as the folder, only when they differ,
    // and whatever breaks, the console keeps a whole folder.
    {
        const string bind = "/p3p3ds/mods/bind";
        var local = Path.Combine(s.Sd, "p3p3ds", "mods", "bind");
        var layer = Path.Combine(s.Sd, "p3p3ds", "mods", "mod2.cpk");
        var textures = Path.Combine(s.Sd, "p3p3ds", "textures");
        void Put(string name, string text)
        {
            var path = Path.Combine(local, name);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, text);
        }
        bool Holds(params string[] files) => console.Under(bind).Where(f => !f.Contains("/.sent-")).Select(f => f[(bind.Length + 1)..] + "=" + console.Text(f)).SequenceEqual(files)
            && console.Under(bind).Count(f => f.Contains("/.sent-")) == 1;
        bool Clean() => !console.Folders.Concat(console.Files.Keys).Any(f => f.Contains(".new-") || f.Contains(".partial") || f.Contains(".previous"));
        Task Send(bool replace = false, CancellationToken token = default) => Ftp.SendGame(s, replace, steps.Add, token);
        Put("data/deep/er/b.bin", "bbb");
        Put("data/a.bin", "aa");
        Put("empty.bin", "");
        Put("translation.txt", "ru");
        Directory.CreateDirectory(textures);
        File.WriteAllText(Path.Combine(textures, "index.bin"), "index");
        steps.Clear();
        await Send();
        Assert(Holds("data/a.bin=aa", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru") && Clean());
        Assert(console.Text("/p3p3ds/textures/index.bin") == "index" && Math.Abs(steps[^1] - 1) < 1e-9);
        // Unchanged: only the homebrew is sent.
        int before = console.Stored;
        await Send();
        Assert(console.Stored == before + 1);
        // The connection breaks in the middle: the old folder stays whole, the next try goes on.
        Put("data/a.bin", "AA");
        Put("data/c.bin", "c");
        console.BreakAfter = 3;
        try { await Send(); Assert(false); }
        catch (IOException) { }
        Assert(Holds("data/a.bin=aa", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru") && !Clean());
        before = console.Stored;
        await Send();
        Assert(Holds("data/a.bin=AA", "data/c.bin=c", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru") && Clean());
        Assert(console.Stored == before + 5); // three files, the marker, the homebrew
        // Cancelled, then other content: what was left of the first is not mixed in.
        Put("data/c.bin", "d");
        using (var stop = new CancellationTokenSource())
            try { await Ftp.SendGame(s, false, _ => stop.Cancel(), stop.Token); Assert(false); }
            catch (OperationCanceledException) { }
        Assert(Holds("data/a.bin=AA", "data/c.bin=c", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru"));
        File.Delete(Path.Combine(local, "data", "a.bin"));
        await Send();
        Assert(Holds("data/c.bin=d", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru") && Clean());
        // A folder the launcher did not send needs permission and stays as .old.
        console.Files.Remove(console.Under(bind).Single(f => f.Contains("/.sent-")));
        console.Files[bind + "/mine.bin"] = [1];
        before = console.Stored;
        try { await Send(); Assert(false); }
        catch (IOException ex) { Assert(ex.Message == Strings.T("Conflict", bind)); }
        Assert(console.Stored == before && console.Files.ContainsKey(bind + "/mine.bin"));
        await Send(true);
        Assert(Holds("data/c.bin=d", "data/deep/er/b.bin=bbb", "empty.bin=", "translation.txt=ru") && console.Files.ContainsKey(bind + ".old/mine.bin"));
        // A .cpk layer: by size when it was copied by hand, by content once the launcher sent it.
        File.WriteAllText(layer, "one");
        console.Files["/p3p3ds/mods/mod2.cpk"] = "two"u8.ToArray();
        await Send();
        Assert(console.Text("/p3p3ds/mods/mod2.cpk") == "two");
        File.WriteAllText(layer, "three");
        try { await Send(); Assert(false); }
        catch (IOException) { }
        await Send(true);
        File.WriteAllText(layer, "THREE");
        await Send();
        Assert(console.Text("/p3p3ds/mods/mod2.cpk") == "THREE" && console.Under("/p3p3ds/mods").Count(f => f.Contains("mod2.cpk.sent-")) == 1);
        // Nothing on the card: the console keeps what it has.
        Directory.Delete(local, true);
        Directory.Delete(textures, true);
        File.Delete(layer);
        await Send();
        Assert(console.Files.ContainsKey(bind + "/translation.txt") && console.Files.ContainsKey("/p3p3ds/textures/index.bin") && !console.Interrupted);
    }
    console.Password = true;
    try { await Ftp.SendGame(s, true, _ => { }, default); Assert(false); }
    catch (IOException ex) { Assert(ex.Message == Strings.T("ConsolePassword")); }
    console.Dispose();
    try { await Ftp.SendGame(s, true, _ => { }, default); Assert(false); }
    catch (IOException ex) { Assert(ex.Message == Strings.T("ConsoleSilent", s.Console)); }
}
// Hardening (#230): what reaches the shell, the Builder protocol, argument ranges and size limits.
static void Throws<TException>(Action action) where TException : Exception
{
    try { action(); }
    catch (TException) { return; }
    throw new Exception("Launcher regression: expected " + typeof(TException).Name);
}
var program = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "calc.exe");
foreach (var link in new[] { "javascript:alert(1)", new Uri(program).AbsoluteUri, program, "calc", "ms-settings:", "//example.com", "" })
    Throws<ArgumentException>(() => Shell.SafeLink(link));
Assert(Shell.SafeLink("https://github.com/endercodezz").Scheme == "https");
foreach (var folder in new[] { Product.ToolsFolder, Path.Combine(scratch, "missing"), s.Iso })
    Throws<DirectoryNotFoundException>(() => Shell.ExistingFolder(folder));
Assert(Shell.ExistingFolder(scratch) == Path.GetFullPath(scratch));
// The updater is hidden in a portable folder only (#289).
{
    var root = Directory.CreateDirectory(Path.Combine(scratch, "portable")).FullName;
    var updater = Path.Combine(root, "Update.exe");
    var current = Path.Combine(root, "current") + Path.DirectorySeparatorChar;
    File.WriteAllText(updater, "");
    Shell.HideUpdater(current);
    if (OperatingSystem.IsWindows()) Assert(!File.GetAttributes(updater).HasFlag(FileAttributes.Hidden));
    File.WriteAllText(Path.Combine(root, ".portable"), "");
    Shell.HideUpdater(current);
    if (OperatingSystem.IsWindows()) Assert(File.GetAttributes(updater).HasFlag(FileAttributes.Hidden));
    Shell.HideUpdater(current, false); // while an update replaces it
    Assert(!File.GetAttributes(updater).HasFlag(FileAttributes.Hidden));
}
Assert(new Settings().Exe == Path.Combine(AppContext.BaseDirectory, "builder", Product.BuilderExe));
foreach (var line in new[] { "not json", "[1,2]", "{\"event\":\"start\",\"protocol\":\"one\"}",
             "{\"event\":\"start\",\"protocol\":1}", new string('x', Product.ProtocolLineLimit + 1) })
    Throws<InvalidDataException>(() => new Protocol().Read(line, (_, _) => { }));
var events = new Protocol();
events.Read("{\"event\":\"start\",\"protocol\":1,\"builder\":\"0.4.2\"}", (_, _) => { });
var clamped = new List<double>();
events.Read("{\"event\":\"progress\",\"fraction\":7,\"step\":\"a\"}", (_, f) => clamped.Add(f));
events.Read("{\"event\":\"progress\",\"fraction\":-3,\"step\":\"b\"}", (_, f) => clamped.Add(f));
Assert(clamped.SequenceEqual([1.0, 0.0]));
Throws<InvalidDataException>(() => events.Read("{\"event\":\"surprise\"}", (_, _) => { }));
Throws<ArgumentOutOfRangeException>(() => new Request(TaskKind.Textures, scratch, Size: Product.MinTextureSize - 1).Arguments(s));
Throws<ArgumentOutOfRangeException>(() => new Request(TaskKind.Textures, scratch, Size: Product.MaxTextureSize + 1).Arguments(s));
Throws<ArgumentOutOfRangeException>(() => new Request(TaskKind.Build).Arguments(new Settings { Iso = s.Iso, Jobs = Product.MaxJobs + 1 }));
Throws<ArgumentException>(() => new Request(TaskKind.Import, Path.Combine("relative", "save")).Arguments(s));
try { await Builder.Run(new Settings { BuilderFolder = "relative", Sd = scratch }, new(TaskKind.Import, scratch), (_, _) => { }, default); Assert(false); }
catch (FileNotFoundException) { }
var tail = await Builder.Tail(new StringReader(new string('a', 200_000) + "END"), 1000);
Assert(tail.Length == 1000 && tail.EndsWith("END"));
File.WriteAllText(Settings.Log, new string('l', (int)Product.LogLimit + 1));
Settings.OpenLog().Dispose();
Assert(new FileInfo(Settings.Log + ".1").Length > Product.LogLimit && new FileInfo(Settings.Log).Length == 0);
using (var release = System.Text.Json.JsonDocument.Parse("{\"body\":null}")) Assert(ReleaseNotes.Body(release.RootElement) == null);
using (var release = System.Text.Json.JsonDocument.Parse("{\"body\":\"" + new string('n', Product.NotesLimit + 10) + "\"}"))
    Assert(ReleaseNotes.Body(release.RootElement)!.Length == Product.NotesLimit);
using (var release = System.Text.Json.JsonDocument.Parse("[]")) Assert(ReleaseNotes.Body(release.RootElement) == null);
File.WriteAllText(Settings.Config, "{\"Language\":null}");
Throws<System.Text.Json.JsonException>(() => Settings.Load());
File.Delete(Settings.Config);
var updates = new Updates();
var shutdown = updates.Shutdown;
updates.Stop();
Assert(shutdown.IsCancellationRequested);
await updates.Check();
Assert(updates.Now == Updates.State.Idle);
Assert(ReleaseNotes.Address("0.4.2/../../x").AbsoluteUri.EndsWith("/releases/tags/v0.4.2%2F..%2F..%2Fx"));
Environment.SetEnvironmentVariable(Product.FeedVariable, "relative-feed");
Assert(Updates.Source() is Velopack.Sources.GithubSource);
Environment.SetEnvironmentVariable(Product.FeedVariable, scratch);
Assert(Updates.Source() is Velopack.Sources.SimpleFileSource);
Environment.SetEnvironmentVariable(Product.FeedVariable, null);
// Hostile nesting renders as text instead of overflowing the stack.
Markdown.Render(new string('>', 20_000) + " deep", _ => { });
Markdown.Render(string.Join("\n", Enumerable.Range(0, 3000).Select(i => new string(' ', i * 2) + "- item")), _ => { });
Markdown.Render(string.Concat(Enumerable.Repeat("**a *b ~~c ", 3000)) + string.Concat(Enumerable.Repeat(" c~~ b* a**", 3000)), _ => { });
foreach (var screen in Enum.GetValues<Screen>())
{
    Strings.T(screen.ToString());
    if (screen != Screen.Home) Strings.T(screen + "Hint");
}

if (args.Length > 1)
{
    s.BuilderFolder = Path.GetFullPath(args[1]);
    try { await Builder.Run(s, new(TaskKind.Build), (_, _) => { }, default); Assert(false); }
    catch (InvalidDataException ex) { Console.WriteLine("Real Builder rejected fixture: " + ex.Message); }
}
Console.WriteLine("PASS • 7 screens with their tabs in 3 languages and 3 sizes, actions in sight, motion and memory, Builder events, cancellation, SD staging and conflict, hardening");
return 0;
