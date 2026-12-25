using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace P3P3DS.Launcher;

// Progress as a waxing moon: new at 0, full at 1.
internal sealed class MoonPhase : Control
{
    public static readonly StyledProperty<double> ValueProperty = AvaloniaProperty.Register<MoonPhase, double>(nameof(Value));
    public double Value { get => GetValue(ValueProperty); set => SetValue(ValueProperty, value); }

    static MoonPhase() => AffectsRender<MoonPhase>(ValueProperty);

    public override void Render(DrawingContext dc)
    {
        double r = Math.Min(Bounds.Width, Bounds.Height) / 2 - 1, lit = Math.Clamp(Value, 0, 1);
        if (r <= 0) return;
        var c = new Point(Bounds.Width / 2, Bounds.Height / 2);
        dc.DrawEllipse(Look.Raised, new Pen(Look.Line, 1), c, r, r);
        if (lit <= 0) return;
        if (lit >= 1) { dc.DrawEllipse(Look.Moon, null, c, r, r); return; }
        // The right half of the disc, plus or minus the half-ellipse that is the edge of the light.
        Point top = new(c.X, c.Y - r), bottom = new(c.X, c.Y + r);
        var shape = new StreamGeometry();
        using (var g = shape.Open())
        {
            g.BeginFigure(top, true);
            g.ArcTo(bottom, new Size(r, r), 0, false, SweepDirection.Clockwise);
            g.ArcTo(top, new Size(Math.Max(.01, Math.Abs(1 - 2 * lit) * r), r), 0, false,
                lit < .5 ? SweepDirection.CounterClockwise : SweepDirection.Clockwise);
            g.EndFigure(true);
        }
        dc.DrawGeometry(Look.Moon, null, shape);
    }
}

// A page that may be longer than the window says so: the scroll bar is always drawn, and while
// something is hidden below, the lower edge fades under a button that goes there.
internal sealed class LongPage : Panel
{
    internal readonly ScrollViewer Scroll;
    internal readonly Button More = new();

    internal LongPage(Control content)
    {
        Scroll = new ScrollViewer { Content = content, AllowAutoHide = false };
        More.Content = Strings.T("MoreBelow") + "  ↓";
        More.Classes.Add("act");
        More.Classes.Add("more");
        More.Focusable = false; // the keyboard scrolls the page itself
        More.HorizontalAlignment = HorizontalAlignment.Center;
        More.VerticalAlignment = VerticalAlignment.Bottom;
        More.Margin = new(0, 0, 0, 10);
        More.Click += (_, _) => Scroll.Offset = Scroll.Offset.WithY(Scroll.Offset.Y + Scroll.Viewport.Height * .8);
        var fade = new Border { Height = 72, VerticalAlignment = VerticalAlignment.Bottom, Background = Look.Fade, IsHitTestVisible = false, Margin = new(0, 0, 18, 0) };
        void Refresh() => More.IsVisible = fade.IsVisible = Scroll.Offset.Y + Scroll.Viewport.Height < Scroll.Extent.Height - 12;
        Scroll.ScrollChanged += (_, _) => Refresh();
        Refresh();
        Children.AddRange([Scroll, fade, More]);
    }
}
