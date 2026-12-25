using Avalonia;
using Avalonia.Animation;
using Avalonia.Animation.Easings;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Transformation;
using Avalonia.Styling;
using Avalonia.Themes.Fluent;

namespace P3P3DS.Launcher;

// One palette, one type scale and one set of control states for every screen.
internal static class Look
{
    // The palette: every colour of the launcher lives here, named by its role. Rose is what you can
    // press and where you are, the moon's cream is what is ready, the rest is a blue night.
    internal static readonly Color NightColor = Color.Parse("#060B22"), SheetColor = Color.Parse("#0D1638"),
        AccentColor = Color.Parse("#FF6B97"), AccentHoverColor = Color.Parse("#FF93B3"), MoonColor = Color.Parse("#FFE8C4"),
        InkColor = Color.Parse("#F6F8FF"), MutedColor = Color.Parse("#B1C1E8"), ErrorColor = Color.Parse("#FFA05C");
    internal static readonly IBrush Night = new SolidColorBrush(NightColor), Sheet = new SolidColorBrush(SheetColor),
        Panel = Brush.Parse("#F0091029"), Raised = Brush.Parse("#18275C"), Line = Brush.Parse("#2C4289"),
        Accent = new SolidColorBrush(AccentColor), AccentHover = new SolidColorBrush(AccentHoverColor),
        AccentPressed = Brush.Parse("#E2507E"), Moon = new SolidColorBrush(MoonColor),
        Ink = new SolidColorBrush(InkColor), Muted = new SolidColorBrush(MutedColor), Faint = Brush.Parse("#8297C9"),
        Error = new SolidColorBrush(ErrorColor);
    // Chrome: input fields, button plates, navigation rows and rules.
    internal static readonly IBrush Field = Brush.Parse("#060B22"), FieldHover = Brush.Parse("#091029"),
        FieldBorderHover = Brush.Parse("#4C69C4"), TextHighlight = Brush.Parse("#80FF6B97"),
        Plate = Brush.Parse("#1D3276"), PlateHover = Brush.Parse("#294496"), PlatePressed = Brush.Parse("#162761"),
        PlateBorder = Brush.Parse("#345099"), PlateBorderHover = Brush.Parse("#5C7EDB"),
        Danger = Brush.Parse("#6B2B16"), DangerHover = Brush.Parse("#87391F"),
        NavHover = Brush.Parse("#18275C"), Track = Brush.Parse("#2C4289"), Strip = Brush.Parse("#E0060B22"), Dock = Brush.Parse("#091029");
    internal static readonly IBrush Fade = new LinearGradientBrush
    {
        StartPoint = new RelativePoint(0, 0, RelativeUnit.Relative), EndPoint = new RelativePoint(0, 1, RelativeUnit.Relative),
        GradientStops = { new(Color.FromArgb(0, SheetColor.R, SheetColor.G, SheetColor.B), 0), new(SheetColor, .85) }
    };
    internal static readonly FontFamily Mono = new("Cascadia Mono, Consolas, Menlo, DejaVu Sans Mono, monospace");

    internal static readonly TimeSpan Quick = TimeSpan.FromMilliseconds(120), Normal = TimeSpan.FromMilliseconds(180);
    static readonly Easing Out = new CubicEaseOut();

    internal static TransformOperations Skew(double x = 0, double scale = 1, double angle = -12) =>
        TransformOperations.Parse(FormattableString.Invariant($"translateX({x}px) skewX({angle}deg) scale({scale})"));

    internal const double Lean = .3;

    internal static TextBlock Heading(string text, double size)
    {
        return new TextBlock
        {
            Text = text,
            FontSize = size,
            FontWeight = FontWeight.Black,
            FontStyle = FontStyle.Italic,
            LetterSpacing = -size * .045,
            Foreground = Ink,
            LineHeight = size * 1.04,
            // Italic glyphs lean past their advance and drawing is cut to the reported bounds:
            // the padding makes the room, the empty background makes it part of those bounds.
            Padding = new Thickness(0, 0, size * Lean, 0),
            Background = Brushes.Transparent,
            VerticalAlignment = VerticalAlignment.Center
        };
    }

    internal static TextBlock Caption(string text, IBrush? color = null) => new()
    {
        Text = text.ToUpperInvariant(),
        FontSize = 12,
        FontWeight = FontWeight.Bold,
        LetterSpacing = 1.6,
        Foreground = color ?? Accent,
        TextWrapping = TextWrapping.Wrap
    };

    internal static FluentTheme Fluent() => new()
    {
        Palettes =
        {
            [ThemeVariant.Dark] = new ColorPaletteResources
            {
                Accent = AccentColor,
                RegionColor = SheetColor,
                AltHigh = NightColor,
                BaseHigh = InkColor,
                BaseMedium = MutedColor,
                ChromeMedium = Color.Parse("#18275C"),
                ChromeMediumLow = Color.Parse("#122050"),
                ChromeLow = Color.Parse("#091029"),
                ErrorText = ErrorColor
            }
        }
    };

    // Keys the Fluent theme reads for text boxes, check boxes and spinners.
    internal static void Resources(IResourceDictionary r)
    {
        r["ControlCornerRadius"] = new CornerRadius(6);
        r["TextControlBackground"] = Field;
        r["TextControlBackgroundPointerOver"] = FieldHover;
        r["TextControlBackgroundFocused"] = Field;
        r["TextControlBorderBrush"] = Line;
        r["TextControlBackgroundDisabled"] = Field;
        r["TextControlBorderBrushDisabled"] = Raised;
        r["TextControlForegroundDisabled"] = Faint;
        r["ComboBoxBackground"] = Field;
        r["ComboBoxBackgroundPointerOver"] = FieldHover;
        r["ComboBoxBackgroundPressed"] = Field;
        r["ComboBoxBackgroundDisabled"] = Field;
        r["ComboBoxBorderBrush"] = Line;
        r["ComboBoxBorderBrushPointerOver"] = FieldBorderHover;
        r["ComboBoxBorderBrushPressed"] = Accent;
        r["ComboBoxBorderBrushDisabled"] = Raised;
        r["TextControlBorderBrushPointerOver"] = FieldBorderHover;
        r["TextControlBorderBrushFocused"] = Accent;
        r["TextControlForeground"] = Ink;
        r["TextControlForegroundFocused"] = Ink;
        r["TextControlForegroundPointerOver"] = Ink;
        r["TextControlPlaceholderForeground"] = Muted;
        r["TextControlPlaceholderForegroundPointerOver"] = Muted;
        r["TextControlPlaceholderForegroundFocused"] = Muted;
        r["TextControlSelectionHighlightColor"] = TextHighlight;
        foreach (var (state, plate) in new[] { ("", Plate), ("PointerOver", PlateHover), ("Pressed", PlatePressed) })
        {
            r["RepeatButtonBackground" + state] = plate;
            r["ButtonBackground" + state] = plate;
            r["RepeatButtonForeground" + state] = Ink;
            r["ButtonForeground" + state] = Ink;
            r["RepeatButtonBorderBrush" + state] = Line;
            r["ButtonBorderBrush" + state] = Line;
        }
        foreach (var state in new[] { "", "PointerOver", "Pressed" })
        {
            r["CheckBoxCheckGlyphForegroundChecked" + state] = Night;
            r["CheckBoxCheckBackgroundFillChecked" + state] = state == "PointerOver" ? AccentHover : Accent;
            r["CheckBoxCheckBackgroundStrokeChecked" + state] = state == "PointerOver" ? AccentHover : Accent;
            r["CheckBoxCheckBackgroundStrokeUnchecked" + state] = state == "" ? Muted : Accent;
            r["CheckBoxForegroundChecked" + state] = Ink;
            r["CheckBoxForegroundUnchecked" + state] = Ink;
        }
    }

    internal static Styles Styles()
    {
        var styles = new Styles();
        void Add(Func<Selector?, Selector> selector, params (AvaloniaProperty Property, object? Value)[] setters)
        {
            var style = new Style(selector);
            foreach (var (property, value) in setters) style.Setters.Add(new Setter(property, value));
            styles.Add(style);
        }
        static Selector Act(Selector? x, string? state = null, string? kind = null)
        {
            var s = x.OfType<Button>().Class("act");
            if (kind != null) s = s.Class(kind);
            return state == null ? s : s.Class(state);
        }

        // Action buttons: straight plates; colour changes on hover, a slight press on click.
        Add(x => Act(x), (TemplatedControl.TemplateProperty, ActionTemplate()), (Button.ForegroundProperty, Ink),
            (Button.FontWeightProperty, FontWeight.SemiBold), (Button.FontSizeProperty, 14.0),
            (Button.PaddingProperty, new Thickness(18, 8)), (Button.MinHeightProperty, 40.0),
            (Button.HorizontalContentAlignmentProperty, HorizontalAlignment.Center), (Button.VerticalContentAlignmentProperty, VerticalAlignment.Center),
            (Button.CursorProperty, new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand)),
            (Button.VerticalAlignmentProperty, VerticalAlignment.Center));
        Add(x => Act(x).Template().Name("plate"), (Border.BackgroundProperty, Plate),
            (Border.BorderBrushProperty, PlateBorder));
        Add(x => Act(x, ":pointerover").Template().Name("plate"), (Border.BackgroundProperty, PlateHover),
            (Border.BorderBrushProperty, PlateBorderHover));
        Add(x => Act(x, ":pressed").Template().Name("plate"), (Border.BackgroundProperty, PlatePressed),
            (Visual.RenderTransformProperty, TransformOperations.Parse("scale(0.97)")));
        Add(x => Act(x, ":focus-visible").Template().Name("plate"), (Border.BorderBrushProperty, Brushes.White));
        Add(x => Act(x, ":disabled"), (Visual.OpacityProperty, .45));

        Add(x => Act(x, null, "primary"), (Button.ForegroundProperty, Night), (Button.FontWeightProperty, FontWeight.Bold),
            (Button.PaddingProperty, new Thickness(24, 8)));
        Add(x => Act(x, null, "primary").Template().Name("plate"), (Border.BackgroundProperty, Accent), (Border.BorderBrushProperty, Accent));
        Add(x => Act(x, ":pointerover", "primary").Template().Name("plate"), (Border.BackgroundProperty, AccentHover),
            (Border.BorderBrushProperty, AccentHover));
        Add(x => Act(x, ":pressed", "primary").Template().Name("plate"), (Border.BackgroundProperty, AccentPressed));
        Add(x => Act(x, ":focus-visible", "primary").Template().Name("plate"), (Border.BorderBrushProperty, Brushes.White));
        Add(x => Act(x, null, "danger").Template().Name("plate"), (Border.BackgroundProperty, Danger),
            (Border.BorderBrushProperty, Error));
        Add(x => Act(x, ":pointerover", "danger").Template().Name("plate"), (Border.BackgroundProperty, DangerHover));

        Add(x => Act(x, null, "language"), (Button.FontSizeProperty, 13.0), (Button.MinHeightProperty, 32.0),
            (Button.PaddingProperty, new Thickness(12, 4)));
        Add(x => Act(x, null, "more"), (Button.FontSizeProperty, 13.0), (Button.MinHeightProperty, 32.0),
            (Button.PaddingProperty, new Thickness(18, 4)));
        Add(x => Act(x, null, "more").Template().Name("plate"), (Border.CornerRadiusProperty, new CornerRadius(16)));

        // Tabs of a page: the open one is underlined.
        static Selector Tab(Selector? x) => x.OfType<Button>().Class("tab");
        Add(x => Tab(x), (TemplatedControl.TemplateProperty, TabTemplate()), (Button.ForegroundProperty, Muted),
            (Button.FontSizeProperty, 15.0), (Button.FontWeightProperty, FontWeight.SemiBold), (Button.PaddingProperty, new Thickness(2, 0)),
            (Button.HeightProperty, 40.0),
            (Button.VerticalContentAlignmentProperty, VerticalAlignment.Center), (Button.CursorProperty, new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand)));
        Add(x => Tab(x).Template().Name("plate"), (Border.BorderBrushProperty, Brushes.Transparent));
        Add(x => Tab(x).Class(":pointerover"), (Button.ForegroundProperty, Ink));
        Add(x => Tab(x).Class(":pointerover").Template().Name("plate"), (Border.BorderBrushProperty, Line));
        Add(x => Tab(x).Class("selected"), (Button.ForegroundProperty, Ink));
        Add(x => Tab(x).Class("selected").Template().Name("plate"), (Border.BorderBrushProperty, Accent));
        Add(x => Tab(x).Class(":focus-visible").Template().Name("plate"), (Border.BackgroundProperty, Raised));

        // Side navigation: the selected row is the leaning plate of the title menu.
        Add(x => x.OfType<Button>().Class("nav"), (TemplatedControl.TemplateProperty, NavTemplate()),
            (Button.ForegroundProperty, Muted), (Button.FontSizeProperty, 15.0), (Button.FontWeightProperty, FontWeight.SemiBold),
            (Button.HorizontalAlignmentProperty, HorizontalAlignment.Stretch), (Button.HeightProperty, 44.0),
            (Button.CursorProperty, new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand)));
        Add(x => x.OfType<Button>().Class("nav").Template().Name("plate"), (Border.BackgroundProperty, Brushes.Transparent));
        Add(x => x.OfType<Button>().Class("nav").Class(":pointerover"), (Button.ForegroundProperty, Ink));
        Add(x => x.OfType<Button>().Class("nav").Class(":pointerover").Template().Name("plate"), (Border.BackgroundProperty, NavHover));
        Add(x => x.OfType<Button>().Class("nav").Class("selected"), (Button.ForegroundProperty, Night), (Button.FontWeightProperty, FontWeight.Bold));
        Add(x => x.OfType<Button>().Class("nav").Class("selected").Template().Name("plate"), (Border.BackgroundProperty, Accent));
        Add(x => x.OfType<Button>().Class("nav").Class(":focus-visible").Template().Name("plate"), (Border.BorderBrushProperty, Brushes.White));
        Add(x => x.OfType<Button>().Class("nav").Class(":disabled"), (Visual.OpacityProperty, .45));

        Add(x => x.OfType<CheckBox>(), (CheckBox.ForegroundProperty, Ink), (CheckBox.FontSizeProperty, 14.0),
            (CheckBox.CursorProperty, new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand)));
        Add(x => x.OfType<TextBox>(), (TextBox.FontSizeProperty, 14.0), (TextBox.MinHeightProperty, 40.0),
            (TextBox.VerticalContentAlignmentProperty, VerticalAlignment.Center), (TextBox.PaddingProperty, new Thickness(12, 0)));
        Add(x => x.OfType<ProgressBar>(), (ProgressBar.ForegroundProperty, Accent),
            (ProgressBar.BackgroundProperty, Track), (ProgressBar.MinHeightProperty, 4.0),
            (ProgressBar.CornerRadiusProperty, new CornerRadius(0)));
        return styles;
    }

    static Transitions Moves(params AvaloniaProperty[] brushes)
    {
        var list = new Transitions
        {
            new TransformOperationsTransition { Property = Visual.RenderTransformProperty, Duration = Quick, Easing = Out },
            new DoubleTransition { Property = Visual.OpacityProperty, Duration = Quick, Easing = Out }
        };
        foreach (var p in brushes) list.Add(new BrushTransition { Property = p, Duration = Quick });
        return list;
    }

    static FuncControlTemplate<Button> ActionTemplate() => new((button, scope) =>
    {
        var plate = new Border
        {
            Name = "plate", BorderThickness = new(1), CornerRadius = new(6), RenderTransform = TransformOperations.Parse("scale(1)"),
            Transitions = Moves(Border.BackgroundProperty, Border.BorderBrushProperty)
        }.RegisterInNameScope(scope);
        plate.Child = Presenter(button, scope);
        return plate;
    });

    static FuncControlTemplate<Button> NavTemplate() => new((button, scope) =>
    {
        var plate = new Border
        {
            Name = "plate", BorderThickness = new(1.5), BorderBrush = Brushes.Transparent, Margin = new(-14, 0, 14, 0),
            RenderTransform = Skew(), Transitions = Moves(Border.BackgroundProperty)
        }.RegisterInNameScope(scope);
        var content = Presenter(button, scope);
        content.Padding = new(24, 0, 20, 0);
        content.HorizontalContentAlignment = HorizontalAlignment.Left;
        return new Panel { Background = Brushes.Transparent, Children = { plate, content } };
    });

    static FuncControlTemplate<Button> TabTemplate() => new((button, scope) => new Border
    {
        Name = "plate", BorderThickness = new(0, 0, 0, 3), Child = Presenter(button, scope),
        Transitions = Moves(Border.BorderBrushProperty)
    }.RegisterInNameScope(scope));

    static ContentPresenter Presenter(Button button, INameScope scope)
    {
        var presenter = new ContentPresenter
        {
            Name = "PART_ContentPresenter",
            Background = Brushes.Transparent, BorderThickness = new(0), CornerRadius = new(0),
            [!ContentPresenter.ContentProperty] = button[!ContentControl.ContentProperty],
            [!ContentPresenter.PaddingProperty] = button[!TemplatedControl.PaddingProperty],
            [!ContentPresenter.ForegroundProperty] = button[!TemplatedControl.ForegroundProperty],
            [!ContentPresenter.HorizontalContentAlignmentProperty] = button[!ContentControl.HorizontalContentAlignmentProperty],
            [!ContentPresenter.VerticalContentAlignmentProperty] = button[!ContentControl.VerticalContentAlignmentProperty],
        };
        return presenter.RegisterInNameScope(scope);
    }
}

// Entrance motion. Every animation ends on the control's resting values, so a cancelled one leaves no trace.
internal static class Motion
{
    internal static bool Enabled = true;

    internal static void Enter(Visual target, CancellationToken token, double x = 0, double y = 0,
        int duration = 240, int delay = 0, double opacity = 0)
    {
        if (!Enabled) return;
        if (target.RenderTransform is not TranslateTransform move)
            target.RenderTransform = move = new TranslateTransform();
        var ease = new CubicEaseOut();
        Animation Make(AvaloniaProperty property, double from, double to) => new()
        {
            Duration = TimeSpan.FromMilliseconds(duration),
            Delay = TimeSpan.FromMilliseconds(delay),
            Easing = ease,
            FillMode = FillMode.Backward,
            Children =
            {
                new KeyFrame { Cue = new Cue(0), Setters = { new Setter(property, from) } },
                new KeyFrame { Cue = new Cue(1), Setters = { new Setter(property, to) } }
            }
        };
        if (opacity < 1) _ = Make(Visual.OpacityProperty, opacity, target.Opacity).RunAsync(target, token);
        if (x != 0) _ = Make(TranslateTransform.XProperty, x, 0).RunAsync(target, token);
        if (y != 0) _ = Make(TranslateTransform.YProperty, y, 0).RunAsync(target, token);
    }
}
