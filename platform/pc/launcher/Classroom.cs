using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Media.Immutable;
using Avalonia.Threading;

namespace P3P3DS.Launcher;

// Original title illustration: a classroom at night, seen from a seat near the back.
// Every piece of the room is a box in metres projected through one pinhole camera, so walls,
// windows, desks, light and shadows share a single vanishing point. Moonlight is a parallel beam
// from the moon's position in the window; the lit patches are the window panes projected along it.
// The static scene is drawn once into two bitmaps (sky, room); only the small moving parts are
// redrawn per frame.
internal sealed class Classroom : Control
{
    internal const double W = 1280, H = 720;
    const double F = 760, Cx = 930, Cy = 330, Eye = 1.15, NearZ = .35;
    const double WallX = -3, RightX = 3.2, FarZ = 11, Ceiling = 3, Sill = .92, Top = 2.74, Transom = 1.94;
    static readonly double[] Posts = [1.0, 2.2, 3.4, 4.6, 5.8, 7.0, 8.2, 9.4, 10.6];
    // Toward the moon at screen (250, -20); light travels the other way.
    static readonly (double X, double Y, double Z) Light = (-(250 - Cx) / F, -(Cy + 20) / F, -1);
    internal static readonly Point Moon = new(250, -20);
    const double MoonRadius = 210;

    public static readonly StyledProperty<bool> AnimatedProperty =
        AvaloniaProperty.Register<Classroom, bool>(nameof(Animated));
    public bool Animated { get => GetValue(AnimatedProperty); set => SetValue(AnimatedProperty, value); }

    RenderTargetBitmap? sky, room;
    PixelSize built;
    readonly DispatcherTimer frames = new(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(33) };
    readonly DispatcherTimer settle = new() { Interval = TimeSpan.FromMilliseconds(140) };
    readonly Stopwatch clock = Stopwatch.StartNew();
    internal static TimeSpan LastBuild { get; private set; }

    public Classroom()
    {
        ClipToBounds = true;
        frames.Tick += (_, _) => InvalidateVisual();
        settle.Tick += (_, _) => { settle.Stop(); Build(); InvalidateVisual(); };
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == AnimatedProperty || change.Property == IsVisibleProperty) UpdateTimer();
        if (change.Property == BoundsProperty && sky != null && Target() != built) { settle.Stop(); settle.Start(); }
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e) { base.OnAttachedToVisualTree(e); UpdateTimer(); }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnDetachedFromVisualTree(e);
        frames.Stop(); settle.Stop();
        sky?.Dispose(); room?.Dispose();
        sky = room = null;
    }

    void UpdateTimer()
    {
        if (Animated && IsVisible && VisualRoot != null) frames.Start(); else frames.Stop();
    }

    double Scaling => TopLevel.GetTopLevel(this)?.RenderScaling ?? 1;
    PixelSize Target() => new(Math.Max(1, (int)Math.Ceiling(Bounds.Width * Scaling)), Math.Max(1, (int)Math.Ceiling(Bounds.Height * Scaling)));

    // Design units to control units: fill the control, centred, cropping the longer side.
    Matrix Fit(Size size)
    {
        var scale = Math.Max(size.Width / W, size.Height / H);
        return Matrix.CreateScale(scale, scale) * Matrix.CreateTranslation((size.Width - W * scale) / 2, (size.Height - H * scale) / 2);
    }

    void Build()
    {
        if (Bounds.Width < 1 || Bounds.Height < 1) return;
        var timer = Stopwatch.StartNew();
        var pixels = Target();
        var dpi = new Vector(96 * Scaling, 96 * Scaling);
        RenderTargetBitmap Layer(Action<DrawingContext> draw)
        {
            var bitmap = new RenderTargetBitmap(pixels, dpi);
            using (var dc = bitmap.CreateDrawingContext(true))
            using (dc.PushTransform(Fit(Bounds.Size)))
                draw(dc);
            return bitmap;
        }
        var nextSky = Layer(dc => new Painter(dc).Sky());
        var nextRoom = Layer(dc => new Painter(dc).Room());
        sky?.Dispose(); room?.Dispose();
        (sky, room, built) = (nextSky, nextRoom, pixels);
        LastBuild = timer.Elapsed;
    }

    public override void Render(DrawingContext dc)
    {
        if (sky == null) Build();
        if (sky == null || room == null) return;
        var area = new Rect(Bounds.Size);
        var t = clock.Elapsed.TotalSeconds;
        dc.DrawImage(sky, area);
        using (dc.PushTransform(Fit(Bounds.Size))) new Painter(dc).Distance(Animated ? t : 9.5);
        dc.DrawImage(room, area);
        using (dc.PushTransform(Fit(Bounds.Size))) new Painter(dc).Motes(Animated ? t : 3);
    }

    // Draws in design units. Brushes are cached across instances: the palette is fixed.
    sealed class Painter(DrawingContext dc)
    {
        static readonly Dictionary<string, IBrush> Brushes = new();
        static IBrush B(string hex)
        {
            lock (Brushes) return Brushes.TryGetValue(hex, out var b) ? b : Brushes[hex] = new ImmutableSolidColorBrush(Color.Parse(hex));
        }
        static Point P(double x, double y, double z) => new(Cx + F * x / z, Cy - F * (y - Eye) / z);
        static double Px(double z) => F / z;

        static StreamGeometry Shape(IReadOnlyList<Point> points, bool close = true)
        {
            var g = new StreamGeometry();
            using var c = g.Open();
            c.BeginFigure(points[0], close);
            for (int i = 1; i < points.Count; i++) c.LineTo(points[i]);
            c.EndFigure(close);
            return g;
        }
        void Fill(string color, IReadOnlyList<Point> points) { if (points.Count > 2) dc.DrawGeometry(B(color), null, Shape(points)); }
        void Fill(IBrush brush, IReadOnlyList<Point> points) { if (points.Count > 2) dc.DrawGeometry(brush, null, Shape(points)); }

        // Clip a 3D polygon to the near plane, then project it.
        static List<Point> Project(IReadOnlyList<(double X, double Y, double Z)> poly)
        {
            var result = new List<Point>(poly.Count + 2);
            for (int i = 0; i < poly.Count; i++)
            {
                var a = poly[i];
                var b = poly[(i + 1) % poly.Count];
                if (a.Z >= NearZ) result.Add(P(a.X, a.Y, a.Z));
                if ((a.Z >= NearZ) != (b.Z >= NearZ))
                {
                    var k = (NearZ - a.Z) / (b.Z - a.Z);
                    result.Add(P(a.X + (b.X - a.X) * k, a.Y + (b.Y - a.Y) * k, NearZ));
                }
            }
            return result;
        }
        void Face(string color, params (double, double, double)[] poly) => Fill(color, Project(poly));

        // A box shows at most three faces to the camera; they never overlap, so order is free.
        void Box(double x0, double x1, double y0, double y1, double z0, double z1, string front, string top, string side)
        {
            if (z1 <= NearZ) return;
            if (x1 < 0) Face(side, (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1));
            else if (x0 > 0) Face(side, (x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1));
            if (y1 < Eye) Face(top, (x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1));
            else if (y0 > Eye) Face(top, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1));
            Face(front, (x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0));
        }

        // A point carried along the moonlight until it reaches the plane y = h.
        static (double X, double Y, double Z) Cast((double X, double Y, double Z) p, double h)
        {
            var t = (p.Y - h) / -Light.Y;
            return (p.X + Light.X * t, h, p.Z + Light.Z * t);
        }

        // Window panes: lower and upper sash of every bay.
        static IEnumerable<(double Y0, double Y1, double Z0, double Z1)> Panes()
        {
            for (int i = 0; i + 1 < Posts.Length; i++)
            {
                yield return (Sill + .05, Transom - .02, Posts[i] + .05, Posts[i + 1] - .05);
                yield return (Transom + .02, Top - .02, Posts[i] + .05, Posts[i + 1] - .05);
            }
        }

        static Geometry Beams(double h)
        {
            var group = new GeometryGroup { FillRule = FillRule.NonZero };
            foreach (var (y0, y1, z0, z1) in Panes())
            {
                var poly = Project([Cast((WallX, y0, z0), h), Cast((WallX, y0, z1), h), Cast((WallX, y1, z1), h), Cast((WallX, y1, z0), h)]);
                if (poly.Count > 2) group.Children.Add(Shape(poly));
            }
            return group;
        }

        // ------------------------------------------------------------------ sky
        internal void Sky()
        {
            dc.DrawRectangle(new LinearGradientBrush
            {
                StartPoint = new RelativePoint(0, 0, RelativeUnit.Relative),
                EndPoint = new RelativePoint(0, 1, RelativeUnit.Relative),
                GradientStops =
                {
                    new(Color.Parse("#071552"), 0), new(Color.Parse("#0E3FA6"), .26), new(Color.Parse("#2C86E6"), .44),
                    new(Color.Parse("#0A2A6E"), .47), new(Color.Parse("#061848"), .62)
                }
            }, null, new Rect(0, 0, W, H));
            var rnd = new Random(174);
            for (int i = 0; i < 170; i++)
            {
                var r = rnd.NextDouble();
                dc.DrawEllipse(B(r > .9 ? "#E8FBFF" : "#8FD4FF"), null, new Point(rnd.Next(0, 900), rnd.Next(0, 250)), r * 1.3 + .3, r * 1.3 + .3);
            }
            // The moon: halo, lit disc, soft maria. No texture noise.
            dc.DrawEllipse(new RadialGradientBrush
            {
                GradientStops = { new(Color.Parse("#7058D8FF"), .48), new(Color.Parse("#2A3FA8FF"), .7), new(Color.Parse("#003FA8FF"), 1) }
            }, null, Moon, MoonRadius * 1.9, MoonRadius * 1.9);
            dc.DrawEllipse(new RadialGradientBrush
            {
                Center = new RelativePoint(.42, .38, RelativeUnit.Relative),
                GradientOrigin = new RelativePoint(.42, .38, RelativeUnit.Relative),
                GradientStops = { new(Color.Parse("#F6FEFF"), 0), new(Color.Parse("#DDF6FF"), .6), new(Color.Parse("#A9E2FF"), 1) }
            }, null, Moon, MoonRadius, MoonRadius);
            using (dc.PushGeometryClip(new EllipseGeometry(new Rect(Moon.X - MoonRadius, Moon.Y - MoonRadius, MoonRadius * 2, MoonRadius * 2))))
            {
                foreach (var (x, y, rx, ry, a) in new[] {
                    (-70.0, 40.0, 62.0, 44.0, "1C7FB8E0"), (30, 95, 78, 50, "187FB8E0"), (95, 20, 40, 34, "1A7FB8E0"),
                    (-120, 120, 46, 30, "167FB8E0"), (-15, 150, 34, 22, "1C6FA8D8"), (120, 110, 30, 26, "146FA8D8") })
                    dc.DrawEllipse(B("#" + a), null, new Point(Moon.X + x, Moon.Y + y), rx, ry);
                dc.DrawEllipse(null, new Pen(B("#50FFFFFF"), 6), Moon, MoonRadius - 3, MoonRadius - 3);
            }
            // Cloud banks lit from above.
            Fill("#5C9DF0", Points("M0 236 Q40 206 92 220 Q128 186 180 206 Q228 182 270 214 Q318 196 352 226 Q410 214 446 240 Q500 206 560 226 Q620 214 660 242 L760 262 V300 H0 Z"));
            Fill("#93D3FF", Points("M0 236 Q40 206 92 220 Q128 186 180 206 Q228 182 270 214 Q318 196 352 226 Q410 214 446 240 Q500 206 560 226 Q620 214 660 242 L760 262 V250 Q700 236 650 248 Q612 222 560 236 Q500 216 448 250 Q410 224 350 236 Q318 206 270 224 Q230 194 182 216 Q130 198 94 230 Q40 216 0 246 Z"));
            Fill("#3C74D6", Points("M0 270 Q50 240 110 258 Q160 236 214 256 Q270 236 320 262 Q380 244 430 266 Q490 248 540 270 Q600 256 650 276 L760 286 V320 H0 Z"));
            Fill("#2A5BC0", Points("M0 296 Q70 276 140 292 Q210 276 280 296 Q350 280 420 298 Q500 284 580 302 L760 306 V330 H0 Z"));
            for (int i = 0; i < 70; i++)
            {
                double x = rnd.Next(0, 740), y = rnd.Next(214, 316);
                dc.DrawLine(new Pen(B("#2EC8F0FF"), rnd.Next(1, 3)), new Point(x, y), new Point(x + rnd.Next(10, 60), y));
            }
            // Sea under the horizon, with the moon's path on the water.
            for (int i = 0; i < 46; i++)
            {
                double y = 334 + i * 2.2, spread = 18 + i * 1.8;
                double x = Moon.X + (rnd.NextDouble() - .5) * spread * 2;
                dc.DrawLine(new Pen(B(i % 3 == 0 ? "#A0E8FFFF" : "#5C9FE0FF"), 1.2), new Point(x - 6 - i * .3, y), new Point(x + 6 + i * .3, y));
            }
            // Island skyline on the horizon, with a few lit windows.
            double bx = 0;
            while (bx < 760)
            {
                double w = rnd.Next(16, 44), h = rnd.Next(10, 46) + (bx > 560 && bx < 620 ? 40 : 0);
                dc.DrawRectangle(B("#0A2259"), null, new Rect(bx, 331 - h, w, h + 2));
                for (double wy = 331 - h + 4; wy < 328; wy += 5)
                    for (double wx = bx + 3; wx < bx + w - 3; wx += 5)
                        if (rnd.NextDouble() < .16) dc.DrawRectangle(B(rnd.NextDouble() < .7 ? "#7FD8FF" : "#FFD27A"), null, new Rect(wx, wy, 2, 1.6));
                bx += w + rnd.Next(0, 6);
            }
            // Viaduct of the island line.
            Fill("#081B4A", [new(0, 318), new(780, 304), new(780, 309), new(0, 324)]);
            Fill("#2B63C4", [new(0, 317), new(780, 303), new(780, 304.4), new(0, 318.4)]);
            for (double x = 20; x < 780; x += 58)
            {
                var y = 322 - x * 14 / 780;
                dc.DrawRectangle(B("#081B4A"), null, new Rect(x, y, 4, 332 - y));
            }
            // Two transmission towers and their sagging lines.
            Pylon(470, 300, 132);
            Pylon(668, 302, 76);
            var wire = new Pen(B("#5A0B2559"), 1);
            foreach (var dy in new[] { 0.0, 14 })
            {
                Curve(wire, new(-20, 196 + dy), new(220, 236 + dy), new(470 - 24, 186 + dy));
                Curve(wire, new(470 + 24, 186 + dy), new(570, 214 + dy), new(668 - 14, 240 + dy));
            }
        }

        void Pylon(double x, double baseY, double h)
        {
            var c = B("#0A1F55");
            var pen = new Pen(c, Math.Max(1.2, h / 60));
            double w = h * .28, top = baseY - h;
            dc.DrawLine(pen, new(x - w / 2, baseY), new(x - w * .08, top));
            dc.DrawLine(pen, new(x + w / 2, baseY), new(x + w * .08, top));
            for (double k = .12; k < .95; k += .16)
            {
                double y0 = baseY - h * k, y1 = baseY - h * (k + .16);
                double a = w / 2 * (1 - k) + w * .08 * k, b = w / 2 * (1 - k - .16) + w * .08 * (k + .16);
                dc.DrawLine(new Pen(c, 1), new(x - a, y0), new(x + b, y1));
                dc.DrawLine(new Pen(c, 1), new(x + a, y0), new(x - b, y1));
            }
            foreach (var (k, span) in new[] { (.78, .42), (.9, .32) })
                dc.DrawLine(pen, new(x - h * span / 2, baseY - h * k), new(x + h * span / 2, baseY - h * k));
        }

        void Curve(Pen pen, Point a, Point mid, Point b)
        {
            var g = new StreamGeometry();
            using (var c = g.Open()) { c.BeginFigure(a, false); c.QuadraticBezierTo(mid, b); c.EndFigure(false); }
            dc.DrawGeometry(null, pen, g);
        }

        // Convex hull, monotone chain.
        static List<(double X, double Z)> Hull(List<(double X, double Z)> pts)
        {
            pts = pts.OrderBy(p => p.X).ThenBy(p => p.Z).ToList();
            static double Cross((double X, double Z) o, (double X, double Z) a, (double X, double Z) b) =>
                (a.X - o.X) * (b.Z - o.Z) - (a.Z - o.Z) * (b.X - o.X);
            var hull = new List<(double X, double Z)>();
            for (int pass = 0; pass < 2; pass++)
            {
                int start = hull.Count;
                foreach (var p in pass == 0 ? pts : Enumerable.Reverse(pts))
                {
                    while (hull.Count >= start + 2 && Cross(hull[^2], hull[^1], p) <= 0) hull.RemoveAt(hull.Count - 1);
                    hull.Add(p);
                }
                hull.RemoveAt(hull.Count - 1);
            }
            return hull;
        }

        static List<Point> Points(string path)
        {
            // Flatten a simple M/L/Q/V/H path into a polygon for Fill.
            var pts = new List<Point>();
            var tokens = path.Replace(",", " ").Split(' ', StringSplitOptions.RemoveEmptyEntries);
            Point cur = default;
            char cmd = 'M';
            for (int i = 0; i < tokens.Length;)
            {
                if (char.IsLetter(tokens[i][0])) { cmd = tokens[i][0]; if (tokens[i].Length == 1) { i++; continue; } tokens[i] = tokens[i][1..]; }
                double N() => double.Parse(tokens[i++], System.Globalization.CultureInfo.InvariantCulture);
                switch (cmd)
                {
                    case 'M': case 'L': cur = new(N(), N()); pts.Add(cur); break;
                    case 'H': cur = new(N(), cur.Y); pts.Add(cur); break;
                    case 'V': cur = new(cur.X, N()); pts.Add(cur); break;
                    case 'Q':
                        var c = new Point(N(), N()); var e = new Point(N(), N());
                        for (int s = 1; s <= 6; s++)
                        {
                            double u = s / 6.0, v = 1 - u;
                            pts.Add(new(v * v * cur.X + 2 * v * u * c.X + u * u * e.X, v * v * cur.Y + 2 * v * u * c.Y + u * u * e.Y));
                        }
                        cur = e; break;
                    case 'Z': i++; break;
                    default: i++; break;
                }
            }
            return pts;
        }

        // ------------------------------------------------------------------ moving parts behind the glass
        internal void Distance(double t)
        {
            // A train crosses the island line every 24 s.
            var run = t % 24;
            if (run < 8)
            {
                var head = -360 + run / 8 * 1200;
                for (int car = 0; car < 6; car++)
                {
                    double x = head - car * 50;
                    if (x < -60 || x > 800) continue;
                    double y = 317 - x * 14 / 780;
                    Fill("#0C2A66", [new(x, y - 8), new(x + 46, y - 8.8), new(x + 46, y - 1), new(x, y)]);
                    Fill("#7FE6FF", [new(x + 3, y - 6), new(x + 43, y - 6.7), new(x + 43, y - 4.4), new(x + 3, y - 3.7)]);
                    if (car == 0) dc.DrawEllipse(B("#C0FFFFFF"), null, new Point(x + 47, y - 4.5), 2.2, 2.2);
                }
            }
            // Aviation lights on the towers.
            var on = (t % 1.6) < .5;
            var lamp = B(on ? "#FF3B64" : "#55FF3B64");
            dc.DrawEllipse(lamp, null, new Point(470, 300 - 132), 2.2, 2.2);
            dc.DrawEllipse(lamp, null, new Point(668, 302 - 76), 1.6, 1.6);
            dc.DrawEllipse(lamp, null, new Point(590, 245), 1.6, 1.6);
        }

        // Dust drifting through the moonbeams near the window.
        internal void Motes(double t)
        {
            var rnd = new Random(7);
            for (int i = 0; i < 26; i++)
            {
                double x0 = rnd.Next(60, 640), y0 = rnd.Next(120, 520), speed = .2 + rnd.NextDouble() * .5, phase = rnd.NextDouble() * 6.3;
                double x = x0 + Math.Sin(t * speed + phase) * 16 + t * 2 % 30, y = y0 + Math.Cos(t * speed * .7 + phase) * 10 - (t * 3 + i * 17) % 60;
                var a = (byte)(70 + 60 * Math.Sin(t * .9 + phase));
                dc.DrawEllipse(new ImmutableSolidColorBrush(Color.FromArgb(a, 200, 240, 255)), null, new Point(x, y), .9 + (i % 3) * .5, .9 + (i % 3) * .5);
            }
        }

        // ------------------------------------------------------------------ room
        internal void Room()
        {
            // Shell: ceiling, far wall, right wall, floor, then the window wall.
            Face("#081638", (WallX, Ceiling, 1), (RightX, Ceiling, 1), (RightX, Ceiling, FarZ), (WallX, Ceiling, FarZ));
            for (double z = 4; z < FarZ; z += 2.5)
                foreach (var x in new[] { -1.5, 1.1 })
                    Box(x, x + .4, 2.9, 2.97, z, z + 1.2, "#0C2052", "#13306E", "#0A1B46");
            Face("#0A1C4A", (WallX, 0, FarZ), (RightX, 0, FarZ), (RightX, Ceiling, FarZ), (WallX, Ceiling, FarZ));
            Face("#0B2047", (-1.9, .9, FarZ - .01), (1.9, .9, FarZ - .01), (1.9, 2.1, FarZ - .01), (-1.9, 2.1, FarZ - .01));
            Face("#0E2A52", (-1.8, .98, FarZ - .02), (1.8, .98, FarZ - .02), (1.8, 2.02, FarZ - .02), (-1.8, 2.02, FarZ - .02));
            Box(-1.9, 1.9, .86, .9, FarZ - .08, FarZ - .01, "#163466", "#21457E", "#0C2047");
            var clock = P(0, 2.46, FarZ - .01);
            dc.DrawEllipse(B("#14306A"), new Pen(B("#2B56A8"), 1.4), clock, Px(FarZ) * .17, Px(FarZ) * .17);
            dc.DrawLine(new Pen(B("#7FA8E8"), 1.2), clock, new Point(clock.X, clock.Y - Px(FarZ) * .12));
            Face("#0A1A44", (RightX, 0, 2), (RightX, Ceiling, 2), (RightX, Ceiling, FarZ), (RightX, 0, FarZ));
            Face("#0D2452", (RightX - .01, 1.1, 8), (RightX - .01, 2.0, 8), (RightX - .01, 2.0, 10), (RightX - .01, 1.1, 10));
            var floor = Project([(WallX, 0, 1), (RightX, 0, 1), (RightX, 0, FarZ), (WallX, 0, FarZ)]);
            Fill("#0B1D4C", floor);
            var boards = new Pen(B("#0E2558"), 1);
            for (double x = WallX + .3; x < RightX; x += .3) dc.DrawLine(boards, P(x, 0, 2.4), P(x, 0, FarZ));
            for (double z = 2.6; z < FarZ; z += .9) dc.DrawLine(boards, P(WallX, 0, z), P(RightX, 0, z));

            // Window wall.
            Face("#0A1A42", (WallX, 0, NearZ), (WallX, Sill, NearZ), (WallX, Sill, FarZ), (WallX, 0, FarZ));
            Face("#0B1E4F", (WallX, Top, NearZ), (WallX, Ceiling, NearZ), (WallX, Ceiling, FarZ), (WallX, Top, FarZ));
            Face("#22186BD9", (WallX + .01, Sill, NearZ), (WallX + .01, Top, NearZ), (WallX + .01, Top, FarZ), (WallX + .01, Sill, FarZ));
            // Faint reflections on the glass, parallel to the beam.
            foreach (var (z, w) in new[] { (2.6, .35), (3.05, .1), (5.1, .22), (6.3, .08) })
                Face("#1EBFEFFF", (WallX + .02, Top, z), (WallX + .02, Top, z + w), (WallX + .02, Sill, z + w + .9), (WallX + .02, Sill, z + .9));
            Box(WallX, WallX + .2, Sill - .05, Sill, NearZ, FarZ, "#16357A", "#3A6FD0", "#14306E");
            Box(WallX, WallX + .06, Sill, Sill + .05, NearZ, FarZ, "#0A1A40", "#1F4AA0", "#16357A");
            Box(WallX, WallX + .07, Transom - .02, Transom + .02, NearZ, FarZ, "#0A1A40", "#183C8C", "#16357A");
            Box(WallX, WallX + .1, Top - .02, Top + .06, NearZ, FarZ, "#0A1A40", "#183C8C", "#16357A");
            foreach (var z in Posts) Box(WallX, WallX + .08, Sill, Top, z - .05, z + .05, "#0A1A40", "#0A1A40", "#1A3F8C");
            Box(WallX + .12, WallX + .14, 2.88, 2.9, NearZ, FarZ, "#1A3570", "#1A3570", "#1A3570");

            // Moonlight on the floor, shadows inside it, then the furniture from back to front.
            var floorBeams = Beams(0);
            using (dc.PushGeometryClip(Shape(floor)))
            {
                dc.DrawGeometry(B("#2C78C8FF"), null, floorBeams);
                using (dc.PushGeometryClip(floorBeams))
                {
                    foreach (var shadow in Shadows()) Fill("#70040A24", shadow);
                }
            }
            var deskBeams = Beams(.72);
            var units = new List<(double Z, Action Draw)>();
            foreach (var z in new[] { 2.6, 3.7, 4.8, 5.9, 7.0, 8.1, 9.2 })
                foreach (var x in new[] { -1.65, -.55, .55, 1.65 })
                {
                    double cx = x, cz = z;
                    units.Add((cz, (Action)(() => Desk(cx, cz, deskBeams))));
                    units.Add((cz - .5, (Action)(() => Chair(cx, cz - .48))));
                }
            units.Add((3.6, Student));
            units.Add((5.75, Curtain));
            foreach (var (_, draw) in units.OrderByDescending(u => u.Z)) draw();
            Foreground(deskBeams);
        }

        IEnumerable<List<Point>> Shadows()
        {
            foreach (var z in new[] { 2.6, 3.7, 4.8, 5.9, 7.0, 8.1, 9.2 })
                foreach (var x in new[] { -1.65, -.55, .55, 1.65 })
                {
                    yield return Project([Cast((x - .33, .72, z), 0), Cast((x + .33, .72, z), 0), Cast((x + .33, .72, z + .45), 0), Cast((x - .33, .72, z + .45), 0)]);
                    yield return Project([Cast((x - .2, .44, z - .48), 0), Cast((x + .2, .44, z - .48), 0), Cast((x + .2, .82, z - .48), 0), Cast((x - .2, .82, z - .48), 0)]);
                }
            // Student (the part above the sill line receives light) and the gathered curtain.
            yield return Project([Cast((-2.62, Sill, 3.62), 0), Cast((-2.28, Sill, 3.62), 0), Cast((-2.36, 1.72, 3.7), 0), Cast((-2.54, 1.72, 3.7), 0)]);
            yield return Project([Cast((WallX + .05, 1.0, 5.8), 0), Cast((WallX + .05, 1.0, 6.18), 0), Cast((WallX + .05, 2.9, 6.18), 0), Cast((WallX + .05, 2.9, 5.8), 0)]);
        }

        void LitTop(Geometry beams, double x0, double x1, double y, double z0, double z1, string color)
        {
            var top = Project([(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)]);
            if (top.Count < 3) return;
            using (dc.PushGeometryClip(Shape(top))) dc.DrawGeometry(B(color), null, beams);
        }

        void Desk(double x, double z, Geometry beams)
        {
            double x0 = x - .33, x1 = x + .33, z1 = z + .45;
            const string leg = "#0B1B44", legSide = "#142E66";
            Box(x0 + .02, x0 + .05, 0, .7, z1 - .05, z1 - .02, leg, leg, legSide);
            Box(x1 - .05, x1 - .02, 0, .7, z1 - .05, z1 - .02, leg, leg, legSide);
            Box(x0 + .03, x1 - .03, .55, .69, z + .06, z1 - .03, "#050E2A", "#0E2152", "#0C1C46");
            Box(x0 + .02, x0 + .05, 0, .7, z + .02, z + .05, leg, leg, legSide);
            Box(x1 - .05, x1 - .02, 0, .7, z + .02, z + .05, leg, leg, legSide);
            Box(x0, x1, .69, .72, z, z1, "#16316E", "#2A4F9A", "#10275C");
            LitTop(beams, x0, x1, .72, z, z1, "#5EAEE0FF");
        }

        void Chair(double x, double z)
        {
            double x0 = x - .2, x1 = x + .2, z1 = z + .4;
            const string leg = "#0A1A40";
            Box(x0 + .02, x0 + .04, 0, .42, z1 - .04, z1 - .02, leg, leg, "#173470");
            Box(x1 - .04, x1 - .02, 0, .42, z1 - .04, z1 - .02, leg, leg, "#173470");
            Box(x0, x1, .41, .44, z, z1, "#0F2458", "#22468E", "#0D1F4C");
            Box(x0 + .02, x0 + .04, 0, .42, z + .02, z + .04, leg, leg, "#173470");
            Box(x1 - .04, x1 - .02, 0, .42, z + .02, z + .04, leg, leg, "#173470");
            Box(x0 + .02, x0 + .04, .44, .82, z, z + .02, leg, leg, "#173470");
            Box(x1 - .04, x1 - .02, .44, .82, z, z + .02, leg, leg, "#173470");
            Box(x0, x1, .6, .82, z - .01, z + .01, "#102660", "#2A4F9A", "#0D1F4C");
        }

        // Back turned, facing the window: lit from the front, so the side we see is in shadow
        // with a rim of moonlight along the edges that face the moon (upper left).
        void Student()
        {
            const double X = -2.45, Z = 3.7;
            var foot = P(X, 0, Z);
            var s = Px(Z);
            List<Point> M(params double[] uv)
            {
                var list = new List<Point>(uv.Length / 2);
                for (int i = 0; i < uv.Length; i += 2) list.Add(new(foot.X + uv[i] * s, foot.Y - uv[i + 1] * s));
                return list;
            }
            // Legs and trousers (7.3 heads tall in total; legs about half the height).
            Fill("#121A44", M(-.16, .84, -.15, .02, -.05, .02, -.01, .7, .03, .02, .13, .02, .16, .84));
            // Jacket, shoulders slightly turned toward the glass.
            Fill("#0A1C4A", M(-.22, 1.40, -.26, 1.33, -.25, 1.02, -.21, .86, -.18, .79, .19, .79, .22, .86, .26, 1.03, .25, 1.33, .2, 1.41, .05, 1.45, -.07, 1.45));
            // Arms with hands in the pockets.
            Fill("#08173E", M(-.26, 1.33, -.3, 1.1, -.27, .9, -.2, .86, -.22, 1.05, -.21, 1.3));
            Fill("#08173E", M(.25, 1.33, .29, 1.1, .26, .9, .2, .87, .21, 1.05, .2, 1.3));
            // Armband on the upper arm.
            Fill("#A01A3C", M(-.295, 1.22, -.215, 1.22, -.215, 1.15, -.3, 1.15));
            Fill("#FF3B64", M(-.3, 1.22, -.285, 1.22, -.29, 1.15, -.3, 1.15));
            // Collar, neck and head; hair falls over the nape.
            Fill("#0B1D4A", M(-.05, 1.44, .05, 1.44, .04, 1.5, -.04, 1.5));
            Fill("#091840", M(-.11, 1.5, -.12, 1.6, -.1, 1.68, -.04, 1.71, .03, 1.71, .09, 1.68, .11, 1.6, .1, 1.5));
            Fill("#0C2257", M(-.13, 1.52, -.15, 1.47, -.1, 1.49, -.08, 1.44, -.04, 1.48, 0, 1.43, .04, 1.48, .08, 1.44, .1, 1.5,
                .14, 1.48, .12, 1.56, .13, 1.64, .08, 1.71, .02, 1.74, -.06, 1.73, -.12, 1.68, -.14, 1.6));
            // Rim light: hair, shoulder line and the outer edge of the window-side arm.
            var rim = new Pen(B("#9AF2FF"), Math.Max(1.2, s * .012)) { LineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round };
            Line(rim, M(-.14, 1.6, -.12, 1.68, -.06, 1.73, .02, 1.74));
            Line(rim, M(-.07, 1.45, -.22, 1.40, -.26, 1.33, -.3, 1.1, -.29, .95));
            Line(new Pen(B("#5AC8F0"), Math.Max(1, s * .008)), M(-.25, 1.02, -.23, .93));
        }

        void Line(Pen pen, List<Point> points)
        {
            var g = Shape(points, false);
            dc.DrawGeometry(null, pen, g);
        }

        // Curtain gathered at a post: backlit folds with bright translucent edges.
        void Curtain()
        {
            const int folds = 7;
            for (int i = 0; i < folds; i++)
            {
                double z0 = 5.8 + i * .055, z1 = z0 + .055;
                double a = WallX + .1 + (i % 2) * .05, b = WallX + .1 + ((i + 1) % 2) * .05;
                var color = i % 2 == 0 ? "#0C2052" : "#14306E";
                Face(color, (a, 2.9, z0), (b, 2.9, z1), (b - .02, 1.0, z1 + .02), (a - .02, 1.0, z0 + .02));
            }
            Face("#5065C8FF", (WallX + .1, 2.9, 6.18), (WallX + .12, 2.9, 6.2), (WallX + .1, 1.0, 6.22), (WallX + .08, 1.0, 6.2));
            Box(WallX + .08, WallX + .18, 2.86, 2.92, 5.76, 5.82, "#1A3570", "#1A3570", "#22458A");
        }

        // The seat in front of the camera: two desks pushed together, a notebook, a music player and headphones.
        void Foreground(Geometry beams)
        {
            const double y = .72, z0 = 1.05, z1 = 1.5;
            foreach (var (x0, x1) in new[] { (-1.95, -1.28), (-1.27, -.6) })
            {
                Box(x1 - .05, x1 - .02, 0, .7, z1 - .05, z1 - .02, "#0B1B44", "#0B1B44", "#142E66");
                Box(x0 + .03, x1 - .03, .55, .69, z0 + .06, z1 - .03, "#050E2A", "#0E2152", "#0C1C46");
                Box(x1 - .05, x1 - .02, 0, .7, z0 + .02, z0 + .05, "#0B1B44", "#0B1B44", "#142E66");
                Box(x0, x1, .69, y, z0, z1, "#16316E", "#2A4F9A", "#10275C");
                LitTop(beams, x0, x1, y, z0, z1, "#5EAEE0FF");
            }
            // Objects lie in the desk plane; (u, v) are metres along x and z around a centre, turned by an angle.
            (double, double, double) On(double cx, double cz, double angle, double u, double v, double h = 0)
            {
                double c = Math.Cos(angle), s = Math.Sin(angle);
                return (cx + u * c - v * s, y + h, cz + u * s + v * c);
            }
            List<Point> Rect3(double cx, double cz, double angle, double w, double d, double h = 0) =>
                Project([On(cx, cz, angle, -w / 2, -d / 2, h), On(cx, cz, angle, w / 2, -d / 2, h), On(cx, cz, angle, w / 2, d / 2, h), On(cx, cz, angle, -w / 2, d / 2, h)]);
            List<Point> Ring(double cx, double cz, double r, double h, int n = 28)
            {
                var list = new List<(double, double, double)>(n);
                for (int i = 0; i < n; i++) list.Add((cx + r * Math.Cos(i * 2 * Math.PI / n), y + h, cz + r * Math.Sin(i * 2 * Math.PI / n)));
                return Project(list);
            }
            // Shadow offset on the desk for something h metres above it.
            (double X, double Z) Drop(double h) => (Light.X * h / -Light.Y, Light.Z * h / -Light.Y);

            // Notebook, open.
            const double bx = -1.38, bz = 1.27, ba = .2;
            Fill("#55040A24", Rect3(bx + .01, bz - .01, ba, .36, .25));
            Fill("#8FB4EA", Rect3(bx, bz, ba, .36, .25, .004));
            using (dc.PushGeometryClip(Shape(Rect3(bx, bz, ba, .36, .25, .004)))) dc.DrawGeometry(B("#6BE8F6FF"), null, beams);
            var rule = new Pen(B("#5A7FC0"), .8);
            for (int i = 0; i < 7; i++)
            {
                var v = -.09 + i * .03;
                dc.DrawLine(rule, Project([On(bx, bz, ba, -.16, v, .005)])[0], Project([On(bx, bz, ba, -.02, v, .005)])[0]);
                dc.DrawLine(rule, Project([On(bx, bz, ba, .02, v, .005)])[0], Project([On(bx, bz, ba, .16, v, .005)])[0]);
            }
            dc.DrawLine(new Pen(B("#3E64A8"), 1.2), Project([On(bx, bz, ba, 0, -.125, .005)])[0], Project([On(bx, bz, ba, 0, .125, .005)])[0]);

            // A shadow on the desk swept from an object's footprint to the footprint carried by the light.
            void Shadow(List<(double X, double Z)> footprint, double h, string color)
            {
                var (dx, dz) = Drop(h);
                var all = footprint.Concat(footprint.Select(p => (p.X + dx, p.Z + dz))).ToList();
                Fill(color, Project(Hull(all).Select(p => (p.X, y + .001, p.Z)).ToList()));
            }
            List<(double X, double Z)> Circle(double cx, double cz, double r, int n = 24) =>
                Enumerable.Range(0, n).Select(i => (cx + r * Math.Cos(i * 2 * Math.PI / n), cz + r * Math.Sin(i * 2 * Math.PI / n))).ToList();

            // Music player and its cable, lying flat.
            const double px = -1.1, pz = 1.33, pa = -.35, ph = .012;
            Shadow([(On(px, pz, pa, -.029, -.05).Item1, On(px, pz, pa, -.029, -.05).Item3), (On(px, pz, pa, .029, -.05).Item1, On(px, pz, pa, .029, -.05).Item3),
                (On(px, pz, pa, .029, .05).Item1, On(px, pz, pa, .029, .05).Item3), (On(px, pz, pa, -.029, .05).Item1, On(px, pz, pa, -.029, .05).Item3)], ph, "#70040A24");
            Fill("#0A3A80", Rect3(px, pz, pa, .058, .1, 0));
            Fill("#20C8F0", Rect3(px, pz, pa, .058, .1, ph));
            Fill("#06204A", Project([On(px, pz, pa, -.022, -.042, ph), On(px, pz, pa, .022, -.042, ph), On(px, pz, pa, .022, -.005, ph), On(px, pz, pa, -.022, -.005, ph)]));
            Fill("#5AD8FF", Project([On(px, pz, pa, -.018, -.036, ph), On(px, pz, pa, .004, -.036, ph), On(px, pz, pa, .004, -.032, ph), On(px, pz, pa, -.018, -.032, ph)]));
            var wheel = new List<(double, double, double)>();
            for (int i = 0; i < 20; i++) wheel.Add(On(px, pz, pa, Math.Cos(i * Math.PI / 10) * .016, .025 + Math.Sin(i * Math.PI / 10) * .016, ph + .001));
            Fill("#0B4C96", Project(wheel));

            // Closed-back headphones folded flat: both cups face down on the desk, the band lies between them.
            const double hx = -.82, hz = 1.24, cupR = .045, cupH = .035;
            (double X, double Z) c1 = (hx - .088, hz - .012), c2 = (hx + .088, hz + .012);
            foreach (var c in new[] { c1, c2 }) Shadow(Circle(c.X, c.Z, cupR), cupH, "#78040A24");

            // The cable leaves the player's jack and runs in front of the band to the left cup.
            var cable = new List<(double, double, double)>();
            var jack = On(px, pz, pa, 0, -.052, .006);
            (double X, double Z)[] path = [(jack.Item1, jack.Item3), (-1.07, 1.2), (-.99, 1.15), (-.94, 1.19), (-.905, 1.215)];
            for (int i = 0; i + 1 < path.Length; i++)
                for (int k = 0; k < 8; k++)
                {
                    var u = k / 8.0;
                    var q0 = i == 0 ? path[0] : path[i - 1];
                    var q1 = path[i]; var q2 = path[i + 1];
                    var q3 = i + 2 < path.Length ? path[i + 2] : path[i + 1];
                    double C(double a0, double a1, double a2, double a3) =>
                        .5 * (2 * a1 + (-a0 + a2) * u + (2 * a0 - 5 * a1 + 4 * a2 - a3) * u * u + (-a0 + 3 * a1 - 3 * a2 + a3) * u * u * u);
                    cable.Add((C(q0.X, q1.X, q2.X, q3.X), y + .003, C(q0.Z, q1.Z, q2.Z, q3.Z)));
                }
            cable.Add((path[^1].X, y + .003, path[^1].Z));
            var cord = Project(cable);
            Line(new Pen(B("#60040A24"), 2.6) { LineCap = PenLineCap.Round }, cord.Select(p => new Point(p.X + 2, p.Y + 1)).ToList());
            Line(new Pen(B("#F0285A"), 1.8) { LineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round }, cord);

            // Band: a flat arc from cup to cup, bulging away from the camera, 2 cm wide.
            var arc = new List<(double, double, double)>();
            var outer = new List<(double, double, double)>();
            for (int i = 0; i <= 24; i++)
            {
                double t = (double)i / 24, a = Math.PI * t;
                double ax = c1.X + (c2.X - c1.X) * t, az = c1.Z + (c2.Z - c1.Z) * t + Math.Sin(a) * .11;
                outer.Add((ax, y + .014, az + .012));
                arc.Add((ax, y + .014, az - .008));
            }
            var bandShape = outer.Concat(Enumerable.Reverse(arc)).ToList();
            Shadow(bandShape.Select(p => (p.Item1, p.Item3)).ToList(), .014, "#5A040A24");
            Fill("#1A3C8C", Project(bandShape));
            Line(new Pen(B("#7FE6FF"), 1.2) { LineCap = PenLineCap.Round }, Project(outer));
            foreach (var c in new[] { c1, c2 })
            {
                // Cup: a short cylinder; rings stacked from the desk up give its side.
                for (int k = 0; k <= 6; k++) Fill(k < 2 ? "#06306E" : "#00A8DC", Ring(c.X, c.Z, cupR, cupH * k / 7));
                Fill("#0A2A62", Ring(c.X, c.Z, cupR * .96, cupH));
                Fill("#123C86", Ring(c.X, c.Z, cupR * .55, cupH + .001));
                Line(new Pen(B("#9AF2FF"), 1.1) { LineCap = PenLineCap.Round },
                    Project([(c.X - cupR * .7, y + cupH + .002, c.Z + cupR * .55), (c.X - cupR * .1, y + cupH + .002, c.Z + cupR * .9)]));
            }
        }
    }
}
