using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Path = System.IO.Path;

namespace P3P3DS.Launcher;

// The inner screens: the side rail, the page header, and the content of each page.
internal sealed partial class LauncherWindow
{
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
            if (i == 0) rail.Children.Add(new Border { Height = 1, Background = Look.Rule, Margin = new(24, 8, 24, 8) });
        }
        var footer = Column(Text(T("Title"), 12.5, Look.Muted, true), Text(T("Version", Product.Version), 12.5, Look.Faint));
        footer.Spacing = 2;
        footer.Margin = new(28, 0, 0, 24);
        footer.VerticalAlignment = VerticalAlignment.Bottom;
        var side = new Grid { RowDefinitions = new("Auto,*,Auto"), Width = 232, Background = Look.Night, Children = { brand, rail, footer } };
        Grid.SetRow(rail, 1); Grid.SetRow(footer, 2);

        number.Foreground = Look.PageNumber;
        number.Margin = new(0, -10, -10, 0);
        number.VerticalAlignment = VerticalAlignment.Top;
        subtitle.Margin = new(4, 2, 0, 0);
        var titles = new StackPanel { Children = { section, subtitle }, VerticalAlignment = VerticalAlignment.Center };
        var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 18, Margin = new(40, 24, 36, 6), Children = { number, titles } };
        var strip = new Border { Padding = new(40, 12, 36, 14), MinHeight = 62, Child = Pair(status, cancel) };
        var content = new Grid { RowDefinitions = new("Auto,*,Auto,Auto") };
        Grid.SetRow(body, 1); Grid.SetRow(progress, 2); Grid.SetRow(strip, 3);
        content.Children.Add(head); content.Children.Add(body); content.Children.Add(progress); content.Children.Add(strip);
        var sheet = new Border { Background = Look.Navy, BorderBrush = Look.Line, BorderThickness = new(1, 0, 0, 0), Child = content };
        inner.ColumnDefinitions = new("Auto,*");
        Grid.SetColumn(sheet, 1);
        inner.Children.Add(side);
        inner.Children.Add(sheet);
        return (head, sheet);
    }


    // A path field with Browse; a mod can be a folder or a .cpk, so it gets both buttons.
    Control Field(string label, string value, Action<string> change, Pick kind = Pick.Folder, string hint = "", bool orPack = false)
    {
        var edit = new TextBox { Text = value, PlaceholderText = hint };
        edit.TextChanged += (_, _) => change(edit.Text?.Trim() ?? "");
        var browse = ActionButton(T("Browse"), () => _ = Choose(kind, path => edit.Text = path, edit.Text ?? ""));
        Control buttons = orPack ? Row(browse, ActionButton(T("PackExtension"), () => _ = Choose(Pick.Cpk, path => edit.Text = path, edit.Text ?? ""))) : browse;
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

    async Task Choose(Pick kind, Action<string> set, string current = "")
    {
        static FilePickerFileType Type(string extension) =>
            new(extension.TrimStart('.').ToUpperInvariant()) { Patterns = ["*" + extension, "*" + extension.ToUpperInvariant()] };
        try
        {
            // Open where the field points now.
            var near = Directory.Exists(current) ? current : Path.GetDirectoryName(current);
            using var start = Directory.Exists(near) ? await StorageProvider.TryGetFolderFromPathAsync(near) : null;
            using IStorageItem? item = kind switch
            {
                Pick.Folder => (await StorageProvider.OpenFolderPickerAsync(new() { SuggestedStartLocation = start })).FirstOrDefault(),
                Pick.Homebrew => await StorageProvider.SaveFilePickerAsync(new()
                {
                    SuggestedStartLocation = start, SuggestedFileName = Path.GetFileName(config.Target), DefaultExtension = Product.HomebrewExtension.TrimStart('.'),
                    FileTypeChoices = [Type(Product.HomebrewExtension)]
                }),
                _ => (await StorageProvider.OpenFilePickerAsync(new()
                {
                    SuggestedStartLocation = start, FileTypeFilter = [Type(kind == Pick.Iso ? Product.IsoExtension : ".cpk")]
                })).FirstOrDefault()
            };
            if (!ClosedForUpdates && item?.TryGetLocalPath() is { } path) set(path);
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
        if (ClosedForUpdates) return null;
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
        Close();
        return next;
    }

    // The game's language: the original or a fan translation the Builder knows. The list comes
    // from the Builder, so a new translation needs no launcher change.
    Control TranslationCard()
    {
        var picker = new ComboBox { MinWidth = 320, MinHeight = 40 };
        var folder = Field(T("TranslationFolder"), config.TranslationFolder, v => config.TranslationFolder = v);
        var page = ActionButton(T("TranslationPage"), () =>
        {
            if (Chosen() is { } t) Shell.OpenLink(t.Page);
        });
        var help = Note(T("TranslationHelp"));
        var left = Note(T("TranslationLeft"));
        var trouble = Text("", 13, Look.Muted);
        trouble.IsVisible = false;
        var details = Column(folder, help, page);
        // Another Builder has its own list.
        var builder = config.Folder;
        if (translationsFrom != builder) translations = null;
        // A choice the list does not have (it did not arrive yet) stays in sight under its id.
        List<(string Id, string Title)> choices = [];
        Translation? Chosen() => translations?.FirstOrDefault(t => t.Id == config.Translation);
        void Show()
        {
            details.IsVisible = config.Translation.Length > 0;
            page.IsVisible = Chosen() != null;
            left.IsVisible = config.Translation.Length == 0 && Installed.HasTranslation(config.Sd);
        }
        void Fill()
        {
            choices = [("", T("OriginalLanguage")), .. (translations ?? []).Select(t => (t.Id, t.Title))];
            if (choices.All(c => c.Id != config.Translation)) choices.Add((config.Translation, config.Translation));
            var chosen = choices.FindIndex(c => c.Id == config.Translation);
            picker.Items.Clear();
            foreach (var choice in choices) picker.Items.Add(choice.Title);
            picker.SelectedIndex = chosen;
        }
        void Explain(string text)
        {
            trouble.Text = text;
            trouble.IsVisible = true;
        }
        Fill();
        Show();
        picker.SelectionChanged += (_, _) =>
        {
            if (picker.SelectedIndex < 0) return;
            config.Translation = choices[picker.SelectedIndex].Id;
            Show();
        };
        cardChanged = Show;
        if (translations == null) _ = Load();
        return Card(T("TranslationSection"), picker, trouble, details, left);

        async Task Load()
        {
            try
            {
                var listed = await Builder.Run(config, new(TaskKind.Translations), (_, _) => { }, lifetime.Token);
                if (ClosedForUpdates || config.Folder != builder) return;
                // One that this Builder no longer has cannot be built.
                if (config.Translation.Length > 0 && listed.Translations.All(t => t.Id != config.Translation))
                {
                    Explain(T("TranslationGone", config.Translation));
                    config.Translation = "";
                }
                translations = listed.Translations;
                translationsFrom = builder;
                Fill();
                Show();
            }
            catch (OperationCanceledException) { }
            // No Builder, or one that would not start this time (#271): the choice stays, because
            // a build without it would be in English and nobody would say so.
            catch (Exception ex) when (ex is IOException or InvalidDataException or System.ComponentModel.Win32Exception)
            {
                if (!ClosedForUpdates && config.Folder == builder) Explain(T("NoTranslations", ex.Message));
            }
        }
    }

    // Lists what the card holds; a large folder is counted off the UI thread.
    async Task ShowInstalled(StackPanel list)
    {
        reading?.Cancel();
        // A task may be replacing these folders, and Windows does not rename a folder that is being read.
        if (job != null)
        {
            list.Children.Add(Note(T("ListLater")));
            return;
        }
        using var mine = reading = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        var sd = config.Sd;
        Control[] rows;
        try
        {
            var found = await Task.Run(() => Installed.Read(sd, mine.Token), mine.Token);
            var packages = found.Any(i => i.Part == "mods/bind") ? await ReadPackages(mine.Token) : [];
            var sizes = await Task.Run(() => packages.Select(p => Installed.Package(sd, p, mine.Token)).ToList(), mine.Token);
            // The upper row wins, so the list is shown from the top.
            var shown = Enumerable.Range(0, packages.Count).Reverse().Select(i => InstalledRow(sizes[i], packages, i)).ToList();
            if (packages.Count > 1) shown.Insert(0, Note(T("ModOrder")));
            shown.AddRange(found.Where(i => packages.Count == 0 || i.Part != "mods/bind").Select(i => InstalledRow(i)));
            rows = shown.Count > 0 ? [.. shown] : [Note(T("NothingInstalled"))];
        }
        catch (OperationCanceledException) { return; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException) { rows = [Note(ex.Message)]; }
        finally { if (reading == mine) reading = null; }
        if (ClosedForUpdates || mine.IsCancellationRequested) return;
        list.Children.Clear();
        list.Children.AddRange(rows);
    }

    // The mods that mods/bind is made of; empty when the Builder cannot tell them apart, then the
    // folder is one entry.
    async Task<List<ModPackage>> ReadPackages(CancellationToken token)
    {
        try
        {
            var mods = (await Builder.Run(config, new(TaskKind.Mods), (_, _) => { }, token)).Mods;
            return mods.All(m => m.Id.Length > 0) ? mods : [];
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or System.ComponentModel.Win32Exception) { return []; }
    }

    Task Arrange(IEnumerable<ModPackage> mods) => Run(new(TaskKind.Arrange, string.Join(',', mods.Select(m => m.Id))));

    // `packages` and `index`: the row is one of several mods in mods/bind.
    Control InstalledRow(Installed item, List<ModPackage>? packages = null, int index = 0)
    {
        var name = item.Name.Length > 0 ? item.Name : T(item.Part == "textures" ? "TextureSection" : "ModSection");
        var text = Column(Text(name, 15, null, true), Note(T("InstalledInfo", item.Part, item.Files, item.Bytes / 1048576.0)));
        text.Spacing = 2;
        // The second click deletes.
        bool asked = false;
        Button? remove = null;
        remove = ActionButton(T("Remove"), () =>
        {
            if (asked)
            {
                // The Builder makes the folder again from the mods that stay.
                _ = packages is { Count: > 1 } ? Arrange(packages.Where((_, i) => i != index)) : Remove(item.Part);
                return;
            }
            asked = true;
            remove!.Content = T("RemoveSure");
            remove.Classes.Add("danger");
        });
        if (packages == null || index + 1 >= packages.Count) return Pair(text, remove);
        var raise = ActionButton(T("Raise"), () =>
        {
            List<ModPackage> order = [.. packages];
            (order[index], order[index + 1]) = (order[index + 1], order[index]);
            _ = Arrange(order);
        });
        return Pair(text, Row(raise, remove));
    }

    Control SdField() => Field(T("TargetFolder"), config.Sd, v => { config.Sd = v; cardChanged?.Invoke(); });
    Control ConsoleField()
    {
        var edit = new TextBox { Text = config.Console, PlaceholderText = "192.168.1.5:" + Product.FtpPort };
        edit.TextChanged += (_, _) => config.Console = edit.Text?.Trim() ?? "";
        var field = Column(Text(T("ConsoleAddress"), 13, Look.Muted, true), edit);
        field.Spacing = 6;
        return field;
    }
    Control IsoField() => Field(T("Image"), config.Iso, v => config.Iso = v, Pick.Iso);
    Control PermitReplace() => Toggle(T("Replace"), replace, v => replace = v);
    static Control Note(string text) => Text(text, 13, Look.Muted);

    Control Page()
    {
        cardChanged = null;
        var page = Column();
        page.Spacing = 18;
        page.Margin = new(40, 10, 36, 28);
        void Add(params Control[] items) { foreach (var item in items) page.Children.Add(item); }
        switch (CurrentPage)
        {
            case Screen.Build:
                Add(Card(T("GameSection"), IsoField(), Field(T("Output"), config.Output, v => config.Output = v, Pick.Homebrew, config.Target)),
                    Card(T("SdSection"), SdField(), Toggle(T("AlsoCopy"), config.CopyToSd, v => config.CopyToSd = v), PermitReplace()),
                    TranslationCard(),
                    Row(ActionButton(T("StartBuild"), () => _ = Run(new(TaskKind.Build, Replace: replace)), "primary"),
                        ActionButton(T("Install"), () => _ = Run(new(TaskKind.Build), true)),
                        ActionButton(T("OpenFolder"), () => Shell.OpenFolder(Path.GetDirectoryName(config.Target) ?? ""))),
                    Note(T("BuildHelp")),
                    Card(T("ConsoleSection"), ConsoleField(), Note(T("ConsoleHelp")),
                        Row(ActionButton(T("SendGame"), () => _ = SendToConsole()),
                            ActionButton(T("GetFtpd"), () => Shell.OpenLink(Product.FtpdReleases)))));
                break;
            case Screen.Mods:
                installed = new StackPanel { Spacing = 12 };
                listing = ShowInstalled(installed);
                var card = Field(T("TargetFolder"), config.Sd, v => { config.Sd = v; listing = ShowInstalled(installed!); });
                Add(Card(T("ModSection"), card, IsoField(), Field(T("ModSource"), mod, v => mod = v, orPack: true),
                        ActionButton(T("AddMod"), () => _ = Run(new(TaskKind.Mod, mod, Replace: replace)), "primary")),
                    Card(T("TextureSection"), Field(T("PackFolder"), pack, v => pack = v),
                        Row(Number(maxSize, Product.MinTextureSize, Product.MaxTextureSize, v => maxSize = v), Text(T("Maximum"), 13, Look.Muted),
                            ActionButton(T("AddTextures"), () => _ = Run(new(TaskKind.Textures, pack, Replace: replace, Size: maxSize))))),
                    Card(T("InstalledSection"), installed),
                    PermitReplace(), ActionButton(T("ToolsFolder"), () => Shell.OpenFolder(Path.Combine(config.Folder, Product.ToolsFolder))));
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
                Add(Card(T("UpdateSection"), Text(T("Installed", Product.Version), 20, Look.Ink, true), updateText, updateBar,
                        Row(restartNow, ActionButton(T("CheckUpdates"), () => _ = updates.Check()),
                            ActionButton(T("Releases"), () => Shell.OpenLink(Product.Releases))),
                        Toggle(T("AutoUpdate"), config.AutoUpdate, v =>
                        {
                            config.AutoUpdate = v;
                            if (v) _ = updates.Check();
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
                    FontFamily = Look.Mono,
                    Padding = new(14, 10),
                    VerticalContentAlignment = VerticalAlignment.Top
                };
                logText = log;
                Add(Card(T("LogFile"), Note(Settings.Log), log,
                    Row(ActionButton(T("Refresh"), () => Navigate(Screen.Log)), ActionButton(T("OpenFolder"), () => Shell.OpenFolder(Settings.Data)))));
                ShowLog();
                break;
            case Screen.Settings:
                Add(Card(T("BuilderSection"), Field(T("BuilderPath"), config.BuilderFolder, v => config.BuilderFolder = v, hint: AppContext.BaseDirectory),
                        Field(T("ToolsName"), config.Tools, v => config.Tools = v, hint: T("Automatic")),
                        Field(T("Work"), config.Work, v => config.Work = v, hint: config.Cache),
                        Pair(Text(T("Jobs"), 13, Look.Muted, true), Number(config.Jobs, 0, Product.MaxJobs, v => config.Jobs = v))),
                    Card(T("Interface"), Pair(Text(T("LanguageSetting"), 13, Look.Muted, true), LanguagePicker()), Toggle(T("MotionSetting"), config.Motion, v =>
                    {
                        config.Motion = v;
                        Motion.Enabled = v && !preview;
                    })),
                    Row(ActionButton(T("Save"), () => { config.Save(); Done(T("Saved")); }, "primary"),
                        ActionButton(T("GetTools"), () => Shell.OpenLink(Product.DevkitProGuide))));
                break;
        }
        page.IsEnabled = job == null || CurrentPage == Screen.Log;
        // Fill the width up to a readable maximum, anchored left.
        var column = new Grid { ColumnDefinitions = { new ColumnDefinition(GridLength.Star) { MaxWidth = 1036 }, new ColumnDefinition(GridLength.Auto) } };
        column.Children.Add(page);
        return new ScrollViewer { Content = column };
    }

}
