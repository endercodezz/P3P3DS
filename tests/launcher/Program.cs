using Avalonia;
using Avalonia.Input;
using Avalonia.Headless;
using Avalonia.Threading;
using Avalonia.LogicalTree;
using System.Globalization;
using P3P3DS.Launcher;

static string Placeholders(string text) =>
    string.Join(",", System.Text.RegularExpressions.Regex.Matches(text, @"\{\d[^}]*\}").Select(m => m.Value).Order());

static void Assert(bool ok)
{
    if (!ok) throw new Exception("Launcher regression");
}

if (args.Contains("--progress-json"))
{
    Console.WriteLine("""{"event":"start","protocol":1,"builder":"0.4.1","mode":"build"}""");
    Console.WriteLine("""{"event":"progress","fraction":0.5,"step":"Test","eta_seconds":10}""");
    if (args.Contains("--import-save")) Thread.Sleep(20000);
    if (args.Contains("--install-mod"))
    {
        Console.WriteLine("""{"event":"done","ok":false,"error":"occupied"}""");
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
foreach (var culture in new[] { "en", "ru" })
{
    // Every translation carries the same keys and the same format placeholders.
    var texts = Strings.Keys(new CultureInfo(culture));
    Assert(texts.Count == neutral.Count && texts.All(t => neutral.TryGetValue(t.Key, out var n) && Placeholders(n) == Placeholders(t.Value)));
    CultureInfo.CurrentUICulture = new CultureInfo(culture);
    foreach (var (width, height) in new[] { (1200, 720), (900, 590), (1600, 900) })
    {
        var window = new LauncherWindow(true) { Width = width, Height = height };
        window.Show();
        Assert(Updates.Repository.StartsWith("https://github.com/"));
        window.KeyPressQwerty(PhysicalKey.ArrowDown, RawInputModifiers.None);
        window.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
        Assert(window.CurrentPage == Screen.Mods);
        window.KeyPressQwerty(PhysicalKey.Escape, RawInputModifiers.None);
        Assert(window.CurrentPage == Screen.Home);
        window.KeyPressQwerty(PhysicalKey.ArrowUp, RawInputModifiers.None);
        foreach (var screen in Enum.GetValues<Screen>())
        {
            window.Navigate(screen);
            Dispatcher.UIThread.RunJobs();
            using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
            frame.Save(Path.Combine(output, $"{culture}-{width}x{height}-screen-{(int)screen}.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
        }
        window.Close();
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
    var doc = (Avalonia.Controls.StackPanel)Markdown.Render(notes, opened.Add, Updates.Repository);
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
    Assert(links[1].Url == Updates.Repository + "/issues/174");
    Assert(Plain((Avalonia.Controls.TextBlock)blocks[1]).Contains("snake_case_name"));
    Assert(!runs.OfType<Avalonia.Controls.Documents.Run>().Any(r => r.Text!.Contains("hidden") || r.Text.Contains("<b>") || r.Text.Contains("alert")));
    Assert(all.OfType<Avalonia.Controls.TextBlock>().Any(t => t.Text == "python tools/build.py"));
    // heading, paragraph, bullets, numbers, quote, code, table, rule, then the text of the dropped tag
    Assert(blocks.Count == 9 && Plain((Avalonia.Controls.TextBlock)blocks[8]) == "tag dropped");
    foreach (var culture in new[] { "en", "ru" })
    {
        CultureInfo.CurrentUICulture = new CultureInfo(culture);
        var window = new LauncherWindow(true) { Width = 1200, Height = 1100 };
        window.Show();
        window.Navigate(Screen.Versions);
        window.ShowNotes(Updates.Version, notes);
        Dispatcher.UIThread.RunJobs();
        using var frame = window.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
        frame.Save(Path.Combine(output, $"{culture}-notes.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
        window.Close();
    }
}
// Languages come from the shipped translations; switching rebuilds the window in place.
{
    var languages = Strings.Languages();
    Assert(languages.Select(c => c.Name).SequenceEqual(["en", "ru"]));
    Assert(languages.Select(Strings.Native).SequenceEqual(["English", "Русский"]));
    Strings.Use("en");
    var window = new LauncherWindow(true) { Width = 1200, Height = 720 };
    window.Show();
    window.Navigate(Screen.Settings);
    Dispatcher.UIThread.RunJobs();
    var picker = window.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single();
    Assert(picker.SelectedIndex == 0 && picker.ItemCount == 3);
    picker.SelectedIndex = 2;
    Dispatcher.UIThread.RunJobs();
    Assert(!window.IsVisible && CultureInfo.CurrentUICulture.Name == "ru");
    var next = window.SwitchLanguage("ru")!; // already Russian: reopening again must also work
    next.Width = 1200; next.Height = 720;
    Dispatcher.UIThread.RunJobs();
    Assert(next.CurrentPage == Screen.Settings);
    var texts = next.GetLogicalDescendants().OfType<Avalonia.Controls.TextBlock>().Select(t => t.Text).ToList();
    Assert(texts.Contains("Язык") && !texts.Contains("Language"));
    Assert(next.GetLogicalDescendants().OfType<Avalonia.Controls.ComboBox>().Single().SelectedIndex == 2);
    using var frame = next.CaptureRenderedFrame() ?? throw new Exception("Frame missing");
    frame.Save(Path.Combine(output, "ru-language.png"), new Avalonia.Media.Imaging.PngBitmapEncoderOptions());
    next.Close();
    Strings.Use("");
}
CultureInfo.CurrentUICulture = CultureInfo.InvariantCulture;
Console.WriteLine($"Scene layers built in {Classroom.LastBuild.TotalMilliseconds:0} ms");

// Motion on: entrances and the wipe must settle on the resting state, and repeated
// navigation must not keep pages, animations or scene bitmaps alive.
Motion.Enabled = true;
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
SynchronizationContext.SetSynchronizationContext(null);
var s = new Settings { Iso = Path.Combine(scratch, "test image.iso"), Sd = scratch, BuilderFolder = AppContext.BaseDirectory };
// Run this test executable as a stand-in for the Builder in an isolated directory.
var fake = Path.Combine(scratch, "fake");
Directory.CreateDirectory(fake);
foreach (var f in Directory.EnumerateFiles(AppContext.BaseDirectory))
    File.Copy(f, Path.Combine(fake, Path.GetFileName(f)));
s.BuilderFolder = fake;
File.Copy(Environment.ProcessPath!, s.Exe);
double fraction = 0;
var result = await Builder.Run(s, new(TaskKind.Build), (_, value) => fraction = value, CancellationToken.None);
Assert(result.Latest == "1.0.0" && result.Output == "ok.3dsx" && fraction == .5);
try { await Builder.Run(s, new(TaskKind.Mod, scratch), (_, _) => { }, default); Assert(false); }
catch (InvalidDataException ex) { Assert(ex.Message == "occupied"); }
using var cancel = new CancellationTokenSource(350);
try { await Builder.Run(s, new(TaskKind.Import, scratch), (_, _) => { }, cancel.Token); Assert(false); }
catch (OperationCanceledException) { }
var invalid = new Protocol();
try { invalid.Read("""{"event":"start","protocol":2}""", (_, _) => { }); Assert(false); }
catch (InvalidDataException) { }
File.WriteAllText(s.Iso, "test");
File.WriteAllText(s.Target, "build");
await Builder.Install(s, false, default);
Assert(File.ReadAllText(Path.Combine(s.Sd, "3ds", "p3p3ds.3dsx")) == "build");
try { await Builder.Install(s, false, default); Assert(false); }
catch (IOException) { }
if (args.Length > 1)
{
    s.BuilderFolder = Path.GetFullPath(args[1]);
    try { await Builder.Run(s, new(TaskKind.Build), (_, _) => { }, default); Assert(false); }
    catch (InvalidDataException ex) { Console.WriteLine("Real Builder rejected fixture: " + ex.Message); }
}
Console.WriteLine("PASS • 7 screens in 2 languages and 3 sizes, motion and memory, Builder events, cancellation, SD staging and conflict");
return 0;
