using Avalonia;
using Avalonia.Animation;
using Avalonia.Animation.Easings;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Transformation;
using Path = System.IO.Path;

namespace P3P3DS.Launcher;

// The title screen: the big menu over the classroom, the quick-start card and the key strip.
internal sealed partial class LauncherWindow
{
    (Control, Control, Control) BuildHome()
    {
        var canvas = new Canvas { Width = MenuWidth, Height = MenuHeight };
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
        var version = Text(T("Version", Product.Version), 16, Look.Night, true);
        var band = Pair(word, version);
        var stamp = Column(mark, new Border { Background = Look.Accent, Padding = new(12, 1, 12, 2), Margin = new(14, 0, 14, 0), Child = band });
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
            label.Margin = new(0, 0, 50, 0);
            label.RenderTransform = TransformOperations.Parse("translateX(0px)");
            label.Transitions =
            [
                new TransformOperationsTransition { Property = RenderTransformProperty, Duration = TimeSpan.FromMilliseconds(160), Easing = new CubicEaseOut() },
                new BrushTransition { Property = TextBlock.ForegroundProperty, Duration = TimeSpan.FromMilliseconds(120) }
            ];
            var item = new Border
            {
                Width = MenuWidth, Height = RowHeight, Child = label, Background = Brushes.Transparent,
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
            At(item, 0, MenuTop + (i - 1) * RowHeight);
        }

        At(QuickStart(), 0, CardTop);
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
            Background = Look.Strip, Padding = new(32, 0), Height = 48,
            BorderBrush = Look.Track, BorderThickness = new(0, 1, 0, 0), Child = Pair(hint, keys)
        };
        home.RowDefinitions = new("*,Auto");
        Grid.SetRow(strip, 1);
        home.Children.Add(view);
        home.Children.Add(strip);
        return (brand, cardBody.Parent as Control ?? cardBody, strip);
    }

    // The practical part of the title screen: what is selected and the next step.
    Control QuickStart()
    {
        var back = new Border
        {
            Background = Look.Panel, BorderBrush = Look.Line, BorderThickness = new(1), CornerRadius = new(3), Margin = new(10, 0, 40, 0)
        };
        var accent = new Border { Background = Look.Accent, Width = 3, HorizontalAlignment = HorizontalAlignment.Left, Margin = new(10, 0, 0, 0) };
        cardBody.Margin = new(32, 14, 60, 14);
        var host = new Panel { Width = MenuWidth, Height = CardHeight, Children = { back, accent, cardBody } };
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
            : ActionButton(T("ChooseIso") + "  →", () => _ = Choose(Pick.Iso, path => { config.Iso = path; SaveQuietly(); RefreshCard(); }), "primary");
        var side = ActionButton(T("ChooseSd"), () => _ = Choose(Pick.Folder, path => { config.Sd = path; SaveQuietly(); RefreshCard(); }));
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
        var y = MenuTop + (selected - 1) * RowHeight;
        bar.Width = span;
        barEcho.Width = span;
        // The bar ends past the right edge; its echo sits a little lower and further left.
        bar.RenderTransform = TransformOperations.Parse(FormattableString.Invariant($"translate({MenuWidth - span + 34}px, {y}px) skewX(-14deg)"));
        barEcho.RenderTransform = TransformOperations.Parse(FormattableString.Invariant($"translate({MenuWidth - span + 26}px, {y + 6}px) skewX(-14deg)"));
        hint.Text = T(Pages[index] + "Hint");
    }

}
