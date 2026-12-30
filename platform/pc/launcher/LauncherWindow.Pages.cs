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
    void BuildInner()
    {
        var mark = Look.Heading(T("Product"), 34);
        mark.LetterSpacing = -2;
        var tag = new Border
        {
            Background = Look.Moon, Padding = new(8, 0, 8, 1), HorizontalAlignment = HorizontalAlignment.Left, Margin = new(6, -4, 0, 0),
            Child = new TextBlock { Text = T("Launcher").ToUpperInvariant(), FontSize = 11, FontWeight = FontWeight.Black, LetterSpacing = 3, Foreground = Look.Night }
        };
        var brand = new StackPanel { Children = { mark, tag }, Margin = new(24, 24, 0, 26) };
        brand.Cursor = new Cursor(StandardCursorType.Hand);
        brand.PointerPressed += (_, _) => Navigate(Screen.Home);
        for (int i = 0; i < Pages.Length; i++)
        {
            int id = i;
            var icon = new PathIcon { Data = Geometry.Parse(Icons[i]), Width = 17, Height = 17 };
            var label = new TextBlock { Text = T(Pages[i]), VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
            var button = new Button { Content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 13, Children = { icon, label } } };
            button.Classes.Add("nav");
            Avalonia.Automation.AutomationProperties.SetName(button, T(Pages[i]));
            button.Click += (_, _) => Navigate((Screen)id);
            nav.Add(button);
            rail.Children.Add(button);
            if (i == 0) button.Margin = new(0, 0, 0, 14);
        }
        var footer = Column(LanguageButton(), Text(T("Version", Product.Version), 12.5, Look.Faint));
        footer.Margin = new(24, 0, 0, 22);
        footer.VerticalAlignment = VerticalAlignment.Bottom;
        var side = new Grid { RowDefinitions = new("Auto,*,Auto"), Width = 216, ClipToBounds = true, Background = Look.Night, Children = { brand, rail, footer } };
        Grid.SetRow(rail, 1); Grid.SetRow(footer, 2);

        section.LineHeight = 46; // room for the tails of small letters
        subtitle.Margin = new(3, 0, 0, 0);
        var head = new StackPanel { Margin = new(36, 16, 32, 0), Children = { section, subtitle } };
        var tabs = new Border { BorderBrush = Look.Line, BorderThickness = new(0, 0, 0, 1), Margin = new(36, 12, 32, 0), Child = tabRow };
        // The dock is outside the scrolled page: what a page can do is in sight at any window size.
        Grid.SetColumn(status, 1); Grid.SetColumn(cancel, 2);
        status.Margin = new(0, 0, 14, 0);
        moon.Margin = new(0, 0, 14, 0);
        moon.Bind(MoonPhase.ValueProperty, progress.GetObservable(ProgressBar.ValueProperty));
        told.Children.AddRange([moon, status, cancel]);
        status.PropertyChanged += (_, e) => { if (e.Property == TextBlock.TextProperty) RefreshDock(); };
        progress.PropertyChanged += (_, e) => { if (e.Property == ProgressBar.ValueProperty) RefreshDock(); };
        var dock = new Border { Background = Look.Dock, Padding = new(36, 14, 32, 16), MinHeight = 70, Child = Column(told, offered) };
        var content = new Grid { RowDefinitions = new("Auto,Auto,*,Auto,Auto") };
        Grid.SetRow(tabs, 1); Grid.SetRow(body, 2); Grid.SetRow(progress, 3); Grid.SetRow(dock, 4);
        content.Children.AddRange([head, tabs, body, progress, dock]);
        var sheet = new Border { Background = Look.Sheet, Child = content };
        inner.ColumnDefinitions = new("Auto,*");
        Grid.SetColumn(sheet, 1);
        inner.Children.Add(side);
        inner.Children.Add(sheet);
    }

    void RefreshDock()
    {
        told.IsVisible = job != null || status.Text?.Length > 0;
        moon.IsVisible = job != null || progress.Value >= 1;
        offered.IsVisible = job == null;
    }

    // Shows the open tab of the current page and its actions.
    void ShowPage()
    {
        tabRow.Children.Clear();
        var tabs = Tabs.GetValueOrDefault(CurrentPage, []);
        for (int i = 0; i < tabs.Length; i++)
        {
            int id = i;
            var tab = new Button { Content = T(tabs[i]) };
            tab.Classes.Add("tab");
            tab.Classes.Set("selected", i == OpenedTab);
            tab.Click += (_, _) => OpenTab(id);
            tabRow.Children.Add(tab);
        }
        choice.Content = null;
        actions.Children.Clear();
        body.Content = Page();
        RefreshDock();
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
        var content = Column(Text(caption, 17, null, true), stack);
        content.Spacing = 12;
        return content;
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
                    SuggestedStartLocation = start, FileTypeFilter = [Type(kind switch { Pick.Iso => Product.IsoExtension, Pick.Built => Product.HomebrewExtension, _ => ".cpk" })]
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
        var input = new NumericUpDown { Minimum = min, Maximum = max, Value = value, Width = 132, FormatString = "0", MinHeight = 40, VerticalContentAlignment = VerticalAlignment.Center };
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

    // The language in use, in its own name; a click lists the others. On the title screen and under
    // the navigation, so somebody who cannot read this language finds it too (#289).
    Button LanguageButton()
    {
        var globe = new PathIcon
        {
            Width = 15, Height = 15,
            Data = Geometry.Parse("F0 M10 1 A9 9 0 1 0 10 19 A9 9 0 1 0 10 1 Z M10 2.6 C11.6 4.4 12.6 6.6 12.9 9.2 H7.1 C7.4 6.6 8.4 4.4 10 2.6 Z M7.3 3.1 C6.2 4.9 5.6 6.9 5.5 9.2 H2.7 A7.4 7.4 0 0 1 7.3 3.1 Z M12.7 3.1 A7.4 7.4 0 0 1 17.3 9.2 H14.5 C14.4 6.9 13.8 4.9 12.7 3.1 Z M2.7 10.8 H5.5 C5.6 13.1 6.2 15.1 7.3 16.9 A7.4 7.4 0 0 1 2.7 10.8 Z M7.1 10.8 H12.9 C12.6 13.4 11.6 15.6 10 17.4 C8.4 15.6 7.4 13.4 7.1 10.8 Z M14.5 10.8 H17.3 A7.4 7.4 0 0 1 12.7 16.9 C13.8 15.1 14.4 13.1 14.5 10.8 Z")
        };
        var languages = Strings.Languages();
        var current = languages.FirstOrDefault(c => c.TwoLetterISOLanguageName == System.Globalization.CultureInfo.CurrentUICulture.TwoLetterISOLanguageName) ?? languages[0];
        var menu = new MenuFlyout { Placement = PlacementMode.TopEdgeAlignedLeft };
        foreach (var culture in languages)
        {
            var item = new MenuItem { Header = Strings.Native(culture), FontWeight = culture == current ? FontWeight.Bold : FontWeight.Normal };
            item.Click += (_, _) => { if (culture != current) Avalonia.Threading.Dispatcher.UIThread.Post(() => SwitchLanguage(culture.Name)); };
            menu.Items.Add(item);
        }
        var button = ActionButton("", () => { }, "language");
        var row = Row(globe, new TextBlock { Text = Strings.Native(current), VerticalAlignment = VerticalAlignment.Center });
        row.Spacing = 8;
        button.Content = row;
        button.Flyout = menu;
        button.HorizontalAlignment = HorizontalAlignment.Left;
        Avalonia.Automation.AutomationProperties.SetName(button, T("LanguageSetting") + ": " + Strings.Native(current));
        return button;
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
        open.CopyTo(next.open, 0);
        (next.mod, next.pack, next.save, next.exported, next.destination, next.maxSize) = (mod, pack, save, exported, destination, maxSize);
        next.Navigate(CurrentPage);
        if (Application.Current?.ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop) desktop.MainWindow = next;
        next.Show();
        swapping = true;
        Close();
        return next;
    }

    // The game's language: the original or a fan translation the Builder knows. The list comes
    // from the Builder, so a new translation needs no launcher change.
    Control TranslationField()
    {
        var picker = new ComboBox { MinHeight = 40, HorizontalAlignment = HorizontalAlignment.Stretch };
        var folder = Field(T("TranslationFolder"), config.TranslationFolder, v => config.TranslationFolder = v);
        var page = ActionButton(T("TranslationPage"), () =>
        {
            if (Chosen() is { } t) Shell.OpenLink(t.Page);
        });
        var help = Note(T("TranslationHelp"));
        var left = Note(T("TranslationLeft"));
        var trouble = Text("", 13, Look.Muted);
        trouble.IsVisible = false;
        var details = Column(folder, help);
        var choose = Pair(picker, page);
        choose.ColumnSpacing = 0; // the button is not always there
        page.Margin = new(14, 0, 0, 0);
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
        if (translations == null) _ = Load();
        var field = Column(Text(T("TranslationSection"), 13, Look.Muted, true), choose, trouble, details, left);
        field.Spacing = 8;
        return field;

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

    Control SdField(string label = "TargetFolder") => Field(T(label), config.Sd, v => config.Sd = v);

    // What is copied or sent: the last build or a finished one chosen here, and its ISO.
    Control GameFiles(bool console = false)
    {
        var state = Text("", 13);
        void Show()
        {
            bool ready = config.HasGame;
            state.Text = ready ? T("Built", File.GetLastWriteTime(config.Game)) : T(config.Ready.Length > 0 ? "NoSuchBuild" : "NotBuilt");
            state.Foreground = ready ? Look.Moon : Look.Muted;
        }
        Show();
        var build = Field(T("ReadyBuild"), config.Ready, v => { config.Ready = v; Show(); }, Pick.Built, config.Target);
        var iso = IsoField();
        Grid.SetColumn(iso, 1);
        var files = Column(new Grid { ColumnDefinitions = new("*,*"), ColumnSpacing = 18, Children = { build, iso } }, state);
        if (console)
        {
            iso.IsEnabled = !config.KeepImage;
            files.Children.Add(Toggle(T("KeepImage"), config.KeepImage, v => { config.KeepImage = v; iso.IsEnabled = !v; }));
        }
        files.Spacing = 8;
        return files;
    }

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

    // The form of the open tab. Its actions go to the dock; `overwrites` adds the permission to replace.
    Control Page()
    {
        var page = Column();
        page.Spacing = 18;
        page.Margin = new(36, 20, 32, 24);
        void Form(params Control[] items) => page.Children.AddRange(items);
        void Offer(bool overwrites, params Control[] buttons)
        {
            choice.Content = overwrites ? PermitReplace() : null;
            actions.Children.AddRange(buttons);
        }
        switch (CurrentPage, OpenedTab)
        {
            case (Screen.Build, 0):
                Form(IsoField(), TranslationField(), Field(T("Output"), config.Output, v => config.Output = v, Pick.Homebrew, config.Target));
                Offer(true, ActionButton(T("OpenFolder"), () => Shell.OpenFolder(Path.GetDirectoryName(config.Target) ?? "")),
                    ActionButton(T("StartBuild"), () => _ = Run(new(TaskKind.Build, Replace: replace)), "primary"));
                break;
            case (Screen.Build, 1):
                Form(GameFiles(), SdField(), Note(T("SdHelp")), Toggle(T("AlsoCopy"), config.CopyToSd, v => config.CopyToSd = v));
                Offer(true, ActionButton(T("Install"), () => _ = Run(new(TaskKind.Build), true), "primary"));
                break;
            case (Screen.Build, _):
                Form(GameFiles(true), ConsoleField(), Note(T("ConsoleHelp")), SdField("ConsoleFolder"));
                Offer(true, ActionButton(T("GetFtpd"), () => Shell.OpenLink(Product.FtpdReleases)),
                    ActionButton(T("SendGame"), () => _ = SendToConsole(), "primary"));
                break;
            case (Screen.Mods, 0):
                Form(Field(T("ModSource"), mod, v => mod = v, orPack: true), IsoField(), SdField());
                Offer(true, ActionButton(T("AddMod"), () => _ = Run(new(TaskKind.Mod, mod, Replace: replace)), "primary"));
                break;
            case (Screen.Mods, 1):
                Form(Field(T("PackFolder"), pack, v => pack = v), SdField(),
                    Pair(Text(T("Maximum"), 13, Look.Muted, true), Number(maxSize, Product.MinTextureSize, Product.MaxTextureSize, v => maxSize = v)));
                Offer(true, ActionButton(T("ToolsFolder"), () => Shell.OpenFolder(Path.Combine(config.Folder, Product.ToolsFolder))),
                    ActionButton(T("AddTextures"), () => _ = Run(new(TaskKind.Textures, pack, Replace: replace, Size: maxSize)), "primary"));
                break;
            case (Screen.Mods, _):
                installed = new StackPanel { Spacing = 14 };
                listing = ShowInstalled(installed);
                Form(Field(T("TargetFolder"), config.Sd, v => { config.Sd = v; listing = ShowInstalled(installed!); }), installed);
                Offer(false, ActionButton(T("OpenFolder"), () => Shell.OpenFolder(config.Sd)));
                break;
            case (Screen.Saves, 0):
                Form(Field(T("ImportSource"), save, v => save = v), SdField(), Note(T("Backup")));
                Offer(true, ActionButton(T("Import"), () => _ = Run(new(TaskKind.Import, save, Replace: replace)), "primary"));
                break;
            case (Screen.Saves, _):
                Form(Field(T("ExportSource"), exported, v => exported = v), Field(T("ExportFolder"), destination, v => destination = v), Note(T("Backup")));
                Offer(true, ActionButton(T("Export"), () => _ = Run(new(TaskKind.Export, exported, destination, replace)), "primary"));
                break;
            case (Screen.Versions, _):
                updateText = Text(updates.Status, 14, Look.Ink);
                updateBar = new ProgressBar { Maximum = 100, Height = 4, MinHeight = 4 };
                restartNow = ActionButton(T("RestartUpdate"), RestartToUpdate, "primary");
                Form(Card(T("Installed", Product.Version), updateText, updateBar,
                        Toggle(T("AutoUpdate"), config.AutoUpdate, v =>
                        {
                            config.AutoUpdate = v;
                            if (v) _ = updates.Check();
                        })),
                    Card(T("NotesFor", NotesVersion), Notes()));
                Offer(false, ActionButton(T("Releases"), () => Shell.OpenLink(Product.Releases)),
                    ActionButton(T("CheckUpdates"), () => _ = updates.Check()), restartNow);
                fresh = false;
                RefreshUpdates();
                break;
            case (Screen.Log, _):
                var log = new TextBox
                {
                    IsReadOnly = true,
                    AcceptsReturn = true,
                    TextWrapping = TextWrapping.Wrap,
                    FontSize = 12.5,
                    FontFamily = Look.Mono,
                    Padding = new(14, 10),
                    VerticalContentAlignment = VerticalAlignment.Top
                };
                logText = log;
                var file = Note(Settings.Log);
                file.VerticalAlignment = VerticalAlignment.Top;
                Offer(false, ActionButton(T("OpenFolder"), () => Shell.OpenFolder(Settings.Data)), ActionButton(T("Refresh"), () => Navigate(Screen.Log)));
                ShowLog();
                // The text has its own scroll bar and takes the height there is.
                Grid.SetRow(log, 1);
                return new Grid { RowDefinitions = new("Auto,*"), RowSpacing = 10, Margin = new(36, 16, 32, 20), Children = { file, log } };
            case (Screen.Settings, 0):
                Form(Pair(Text(T("LanguageSetting"), 14, null, true), LanguagePicker()), Toggle(T("MotionSetting"), config.Motion, v =>
                {
                    config.Motion = v;
                    Motion.Enabled = v && !preview;
                }));
                Offer(false, SaveSettings());
                break;
            case (Screen.Settings, 1):
                Form(Field(T("BuilderPath"), config.BuilderFolder, v => config.BuilderFolder = v, hint: Product.BuilderFolder),
                    Field(T("ToolsName"), config.Tools, v => config.Tools = v, hint: T("Automatic")),
                    Field(T("Work"), config.Work, v => config.Work = v, hint: config.Cache),
                    Pair(Text(T("Jobs"), 13, Look.Muted, true), Number(config.Jobs, 0, Product.MaxJobs, v => config.Jobs = v)));
                Offer(false, ActionButton(T("GetTools"), () => Shell.OpenLink(Product.DevkitProGuide)), SaveSettings());
                break;
            case (Screen.Settings, _):
                Form(Card(T("Title") + "  " + Product.Version, Text(Product.Copyright, 14, Look.Ink), Note(T("AboutLicense"))),
                    Card(T("Thanks"), Note(T("AboutThanks"))), Note(T("AboutGame")));
                Offer(false, ActionButton(T("Licences"), () => Shell.OpenFolder(Product.LicencesFolder)),
                    ActionButton(T("SourceCode"), () => Shell.OpenLink(Product.Repository)));
                break;
        }
        page.IsEnabled = job == null;
        // Fill the width up to a readable maximum, anchored left.
        var column = new Grid { ColumnDefinitions = { new ColumnDefinition(GridLength.Star) { MaxWidth = 1036 }, new ColumnDefinition(GridLength.Auto) } };
        column.Children.Add(page);
        return new LongPage(column);
    }

    Button SaveSettings() => ActionButton(T("Save"), () => { config.Save(); Done(T("Saved")); }, "primary");
}
