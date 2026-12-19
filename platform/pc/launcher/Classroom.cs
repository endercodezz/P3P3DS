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
// windows, desks, light and shadows share a single vanishing point. Moonlight comes from the moon's
// place in the window; lit patches and shadows follow its rays (Classroom.Props.cs).
// The static scene is drawn once into two bitmaps (sky, room); only the small moving parts are
// redrawn per frame.
internal sealed partial class Classroom : Control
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
    sealed partial class Painter(DrawingContext dc)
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

        // Window panes: lower and upper sash of every bay.
        static IEnumerable<(double Y0, double Y1, double Z0, double Z1)> Panes()
        {
            for (int i = 0; i + 1 < Posts.Length; i++)
            {
                yield return (Sill + .05, Transom - .02, Posts[i] + .05, Posts[i + 1] - .05);
                yield return (Transom + .02, Top - .02, Posts[i] + .05, Posts[i + 1] - .05);
            }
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
            Fill(Falloff("#6CAAF4", "#3C70C4"), Points("M0 236 Q40 206 92 220 Q128 186 180 206 Q228 182 270 214 Q318 196 352 226 Q410 214 446 240 Q500 206 560 226 Q620 214 660 242 L760 262 V300 H0 Z"));
            Fill(Falloff("#B4E2FF", "#5F97DC"), Points("M0 236 Q40 206 92 220 Q128 186 180 206 Q228 182 270 214 Q318 196 352 226 Q410 214 446 240 Q500 206 560 226 Q620 214 660 242 L760 262 V250 Q700 236 650 248 Q612 222 560 236 Q500 216 448 250 Q410 224 350 236 Q318 206 270 224 Q230 194 182 216 Q130 198 94 230 Q40 216 0 246 Z"));
            Fill(Falloff("#4480DE", "#2A57AC"), Points("M0 270 Q50 240 110 258 Q160 236 214 256 Q270 236 320 262 Q380 244 430 266 Q490 248 540 270 Q600 256 650 276 L760 286 V320 H0 Z"));
            Fill(Falloff("#2C60C6", "#1E4797"), Points("M0 296 Q70 276 140 292 Q210 276 280 296 Q350 280 420 298 Q500 284 580 302 L760 306 V330 H0 Z"));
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

        // Cloud colour under the moon and far from it.
        static LinearGradientBrush Falloff(string near, string far) => new()
        {
            StartPoint = new RelativePoint(.3, 0, RelativeUnit.Relative), EndPoint = new RelativePoint(1, 0, RelativeUnit.Relative),
            GradientStops = { new(Color.Parse(near), 0), new(Color.Parse(far), 1) }
        };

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
            Box(WallX, WallX + .2, Sill - .05, Sill, NearZ, FarZ, "#0E2458", "#1B3E88", "#0F2760");
            Moonlight(Shape(Project([(WallX, Sill, NearZ), (WallX + .2, Sill, NearZ), (WallX + .2, Sill, FarZ), (WallX, Sill, FarZ)])), Lit(Sill), "#A8DAFF", .7);
            // The frames stand against the light: the faces we see are the dark ones.
            Box(WallX, WallX + .06, Sill, Sill + .05, NearZ, FarZ, "#081536", "#1B3F8A", "#0D2152");
            Box(WallX, WallX + .07, Transom - .02, Transom + .02, NearZ, FarZ, "#081536", "#0B1C48", "#0D2152");
            Box(WallX, WallX + .1, Top - .02, Top + .06, NearZ, FarZ, "#081536", "#0B1C48", "#0D2152");
            foreach (var z in Posts) Box(WallX, WallX + .08, Sill, Top, z - .05, z + .05, "#081536", "#081536", "#0E2356");
            Box(WallX + .12, WallX + .14, 2.88, 2.9, NearZ, FarZ, "#1A3570", "#1A3570", "#1A3570");

            // Moonlight on the floor, with the furniture's shadows cut out; then the furniture from back to front.
            Moonlight(Shape(floor), Lit(0, FurnitureShadows), "#78B8F0", .34);
            // Glare of the moon over the frames around it.
            dc.DrawEllipse(new RadialGradientBrush
            {
                GradientStops = { new(Color.Parse("#1CEAF8FF"), 0), new(Color.Parse("#1CEAF8FF"), .37), new(Color.Parse("#285CB0FF"), .44), new(Color.Parse("#0C3C90F0"), .75), new(Color.Parse("#003C90F0"), 1) }
            }, null, Moon, 560, 560);
            var deskLight = Lit(.72);
            var units = new List<(double Z, Action Draw)>();
            foreach (var z in new[] { 2.6, 3.7, 4.8, 5.9, 7.0, 8.1, 9.2 })
                foreach (var x in new[] { -1.65, -.55, .55, 1.65 })
                {
                    double cx = x, cz = z;
                    units.Add((cz, (Action)(() => Desk(cx, cz, deskLight))));
                    units.Add((cz - .5, (Action)(() => Chair(cx, cz - .48))));
                }
            units.Add((3.6, Student));
            units.Add((5.75, Curtain));
            foreach (var (_, draw) in units.OrderByDescending(u => u.Z)) draw();
            Foreground();
        }

        static IEnumerable<List<Point>> FurnitureShadows((double X, double Y, double Z) ray)
        {
            List<Point> Cut(params (double, double, double)[] poly) => Project([.. poly.Select(p => Cast(p, 0, ray))]);
            foreach (var z in new[] { 2.6, 3.7, 4.8, 5.9, 7.0, 8.1, 9.2 })
                foreach (var x in new[] { -1.65, -.55, .55, 1.65 })
                {
                    yield return Cut((x - .33, .72, z), (x + .33, .72, z), (x + .33, .72, z + .45), (x - .33, .72, z + .45));
                    yield return Cut((x - .2, .44, z - .48), (x + .2, .44, z - .48), (x + .2, .44, z - .08), (x - .2, .44, z - .08));
                    yield return Cut((x - .2, .6, z - .48), (x + .2, .6, z - .48), (x + .2, .82, z - .48), (x - .2, .82, z - .48));
                }
        }

        void Desk(double x, double z, Geometry[] light)
        {
            double x0 = x - .33, x1 = x + .33, z1 = z + .45;
            const string leg = "#0B1B44", legSide = "#142E66";
            Box(x0 + .02, x0 + .05, 0, .7, z1 - .05, z1 - .02, leg, leg, legSide);
            Box(x1 - .05, x1 - .02, 0, .7, z1 - .05, z1 - .02, leg, leg, legSide);
            Box(x0 + .03, x1 - .03, .55, .69, z + .06, z1 - .03, "#050E2A", "#0E2152", "#0C1C46");
            Box(x0 + .02, x0 + .05, 0, .7, z + .02, z + .05, leg, leg, legSide);
            Box(x1 - .05, x1 - .02, 0, .7, z + .02, z + .05, leg, leg, legSide);
            Box(x0, x1, .69, .72, z, z1, "#16316E", "#2A4F9A", "#10275C");
            Moonlight(Shape(Project([(x0, .72, z), (x1, .72, z), (x1, .72, z1), (x0, .72, z1)])), light, "#A8DAFF", .42);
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

        // Back turned, facing the window, hands in his pockets. The moon is in front of him and to the
        // left: we see his dark side, with light only where the outline turns toward the moon.
        void Student()
        {
            var foot = P(StudentX, 0, StudentZ);
            var s = Px(StudentZ) / 100;
            // Outlines in centimetres from the point between his feet, y down.
            Geometry Part(string path)
            {
                var g = StreamGeometry.Parse(path);
                g.Transform = new MatrixTransform(Matrix.CreateScale(s, s) * Matrix.CreateTranslation(foot.X, foot.Y));
                return g;
            }
            (string Color, Geometry Shape, double Light)[] parts =
            [
                ("#050D26", Part("M-11.2 -6 C-11.8 -3 -12.6 -1.4 -12.2 0 L-4 0 L-3.8 -6 Z M4.4 -6 L4.6 0 L12.6 0 C12.9 -1.6 12 -3.4 11.4 -6 Z"), 0),
                ("#0A1233", Part("M-12.4 -90 C-13 -70 -12.2 -50 -11.6 -34 C-11.2 -22 -11 -12 -11 -4 L-4 -4 C-3.8 -16 -3.2 -30 -2.4 -46 C-1.8 -58 -.8 -68 .2 -76 C1.2 -66 2.2 -54 2.8 -44 C3.6 -30 4.2 -16 4.6 -4 L11.2 -4 C11.6 -20 12.2 -40 12.6 -56 C12.8 -68 12.8 -78 12.4 -90 Z"), 0),
                ("#0B1B46", Part("M-4.4 -152 L-4.6 -143 L4.4 -143 L4.2 -152 Z"), 0),
                // Arms first: the jacket's sides overlap them at the shoulder.
                ("#081640", Part("M-13 -142.6 C-18.8 -141.6 -20.8 -136 -21.2 -128.5 C-21.8 -120.5 -24 -115.6 -24 -110.5 C-23.8 -104.8 -20.4 -97.4 -17 -90 L-12.4 -91 C-13.8 -97 -18 -104.6 -18 -110 C-17.6 -114.4 -15.6 -120 -14 -127 Z"), 1),
                ("#081640", Part("M13 -142.4 C18.4 -141.4 20.4 -136 20.8 -128.5 C21.4 -120.5 23.4 -115.4 23.4 -110.2 C23.2 -104.4 19.8 -97 16.6 -90 L12.2 -91 C13.4 -97 17.6 -104.4 17.6 -109.8 C17.2 -114.2 15.2 -120 13.8 -127 Z"), .5),
                ("#0A1A45", Part("M-4.8 -145.4 C-8 -144 -12.6 -143.6 -15.4 -142.2 C-17.4 -140 -17.4 -133.6 -16.4 -127.4 C-14.6 -118.6 -12.4 -111.6 -12.2 -105 C-12.4 -98 -13.8 -90.6 -14.4 -83 C-6 -81 6 -81 14.2 -83 C13.6 -90.6 12.2 -98 11.8 -105 C12.2 -111.6 14.4 -118.6 16 -127.4 C17 -133.6 17 -140 15 -142.2 C12.2 -143.6 7.8 -144 4.6 -145.4 C2 -144.2 -2 -144.2 -4.8 -145.4 Z"), .45),
                ("#0C2052", Part("M-1.4 -172 C-4 -173.4 -7 -172.2 -8.6 -170 C-11.2 -168 -12.2 -164 -12 -160.6 C-12.2 -157 -11.6 -154 -12.8 -150.6 C-11.2 -151 -10.2 -152 -9.6 -153.2 C-9.8 -150.8 -9.4 -148.8 -8.6 -147 C-7.4 -148 -6.8 -149.4 -6.2 -150.8 C-5.6 -148.6 -4.4 -146.8 -2.8 -145.4 C-2.2 -147 -1.6 -148.2 -.8 -149.4 C.2 -147.4 1.6 -146 3.4 -144.8 C3.6 -146.6 4 -148.2 4.6 -149.8 C5.6 -148.4 6.8 -147.4 8.4 -146.8 C8.2 -149 8.6 -151 9 -152.8 C9.8 -151.8 10.8 -151.2 12 -151 C11 -154 11.6 -157 11.2 -160.4 C11.4 -164.6 9.6 -168.4 6.8 -170.2 C4.6 -172.4 1 -173.2 -1.4 -172 Z"), 1)
            ];
            var fold = new Pen(B("#061233"), 1.1) { LineCap = PenLineCap.Round };
            var strand = new Pen(B("#15306C"), 1) { LineCap = PenLineCap.Round };
            // Light grazes the edges turned to the moon: what a copy moved away from it leaves
            // uncovered, fading toward his right half, which stands in his own shadow.
            void Graze(Geometry shape, string color, double strength)
            {
                var moved = shape.Clone();
                moved.Transform = new MatrixTransform(shape.Transform!.Value * Matrix.CreateTranslation(1.5, 1.2));
                using (dc.PushOpacity(strength))
                    dc.DrawGeometry(new LinearGradientBrush
                    {
                        StartPoint = new RelativePoint(foot.X - 26 * s, 0, RelativeUnit.Absolute), EndPoint = new RelativePoint(foot.X + 12 * s, 0, RelativeUnit.Absolute),
                        GradientStops = { new(Color.Parse(color), .3), new(Color.Parse(color.Replace("#", "#00")), 1) }
                    }, null, new CombinedGeometry(GeometryCombineMode.Exclude, shape, moved));
            }
            foreach (var (color, shape, light) in parts)
            {
                dc.DrawGeometry(B(color), null, shape);
                if (light > 0) Graze(shape, "#9CD4FF", light);
            }
            foreach (var path in new[] { "M0 -101 C.4 -94 .2 -88 .2 -82", "M-9 -133 C-7.4 -127 -8 -122 -9.6 -117", "M8.6 -133 C7.2 -127 7.8 -122 9.2 -117",
                "M-23 -111 C-21.4 -111.6 -20 -111.4 -18.6 -110.4", "M22.4 -110.8 C21 -111.4 19.6 -111.2 18.2 -110.2" })
                dc.DrawGeometry(null, fold, Part(path));
            foreach (var path in new[] { "M-1.4 -170.6 C-6.4 -166 -8.6 -160 -8.2 -153", "M0 -170.6 C-3 -164 -3.8 -157 -2.6 -150", "M2 -170 C5.6 -164 6.4 -158 5.2 -150.6" })
                dc.DrawGeometry(null, strand, Part(path));
            // The armband on the left sleeve.
            var band = Part("M-22 -126 C-19.4 -124.8 -17 -124.8 -14.5 -125.6 L-16 -118.6 C-18.4 -117.8 -20.8 -118 -23.2 -119 Z");
            dc.DrawGeometry(B("#8A1C38"), null, band);
            Graze(band, "#F0567A", 1);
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
        void Foreground()
        {
            const double y = .72, z0 = 1.05, z1 = 1.5;
            foreach (var (x0, x1) in new[] { (-1.95, -1.28), (-1.27, -.6) })
            {
                Box(x1 - .05, x1 - .02, 0, .7, z1 - .05, z1 - .02, "#0B1B44", "#0B1B44", "#142E66");
                Box(x0 + .03, x1 - .03, .55, .69, z0 + .06, z1 - .03, "#050E2A", "#0E2152", "#0C1C46");
                Box(x1 - .05, x1 - .02, 0, .7, z0 + .02, z0 + .05, "#0B1B44", "#0B1B44", "#142E66");
                Box(x0, x1, .69, y, z0, z1, "#16316E", "#2A4F9A", "#10275C");
            }
            var player = Player(new(-1.1, y, 1.31), -.4);
            var phones = Headphones(new(-.86, y, 1.2), .42);
            var rough = Headphones(new(-.86, y, 1.2), .42, true);
            var light = Lit(y, ray => ShadowOf(player, y, ray).Concat(ShadowOf(rough, y, ray)));
            foreach (var (x0, x1) in new[] { (-1.95, -1.28), (-1.27, -.6) })
                Moonlight(Shape(Project([(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)])), light, "#A8DAFF", .42);
            // Objects lie in the desk plane; (u, v) are metres along x and z around a centre, turned by an angle.
            (double, double, double) On(double cx, double cz, double angle, double u, double v, double h = 0)
            {
                double c = Math.Cos(angle), s = Math.Sin(angle);
                return (cx + u * c - v * s, y + h, cz + u * s + v * c);
            }
            List<Point> Rect3(double cx, double cz, double angle, double w, double d, double h = 0) =>
                Project([On(cx, cz, angle, -w / 2, -d / 2, h), On(cx, cz, angle, w / 2, -d / 2, h), On(cx, cz, angle, w / 2, d / 2, h), On(cx, cz, angle, -w / 2, d / 2, h)]);
            // Notebook, open.
            const double bx = -1.38, bz = 1.27, ba = .2;
            Fill("#5A040A24", Rect3(bx + .006, bz - .008, ba, .36, .25));
            Fill("#5F86C8", Rect3(bx, bz, ba, .36, .25, .004));
            Moonlight(Shape(Rect3(bx, bz, ba, .36, .25, .004)), light, "#E4F4FF", .72);
            var rule = new Pen(B("#5A7FC0"), .8);
            for (int i = 0; i < 7; i++)
            {
                var v = -.09 + i * .03;
                dc.DrawLine(rule, Project([On(bx, bz, ba, -.16, v, .005)])[0], Project([On(bx, bz, ba, -.02, v, .005)])[0]);
                dc.DrawLine(rule, Project([On(bx, bz, ba, .02, v, .005)])[0], Project([On(bx, bz, ba, .16, v, .005)])[0]);
            }
            dc.DrawLine(new Pen(B("#3E64A8"), 1.2), Project([On(bx, bz, ba, 0, -.125, .005)])[0], Project([On(bx, bz, ba, 0, .125, .005)])[0]);

            // The cable runs from the player over the desk to the left cup.
            List<Point> Cord(double h)
            {
                (double X, double Z)[] path = [(-1.118, 1.268), (-1.135, 1.215), (-1.09, 1.155), (-1.01, 1.15), (-.965, 1.185), (-.938, 1.172)];
                var cable = new List<(double, double, double)>();
                for (int i = 0; i + 1 < path.Length; i++)
                    for (int k = 0; k < 10; k++)
                    {
                        var u = k / 10.0;
                        var (q0, q1, q2, q3) = (path[Math.Max(0, i - 1)], path[i], path[i + 1], path[Math.Min(path.Length - 1, i + 2)]);
                        double C(double a0, double a1, double a2, double a3) =>
                            .5 * (2 * a1 + (-a0 + a2) * u + (2 * a0 - 5 * a1 + 4 * a2 - a3) * u * u + (-a0 + 3 * a1 - 3 * a2 + a3) * u * u * u);
                        cable.Add((C(q0.X, q1.X, q2.X, q3.X), y + h, C(q0.Z, q1.Z, q2.Z, q3.Z)));
                    }
                return Project(cable);
            }
            Line(new Pen(B("#80040A24"), 2) { LineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round }, [.. Cord(0).Select(q => new Point(q.X + 1.2, q.Y + 1))]);
            Line(new Pen(B("#A9BEDF"), 1.5) { LineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round }, Cord(.002));

            // Where a prop stands, the half-light of the room does not reach either.
            foreach (var mesh in new[] { player, phones })
            {
                var contact = new GeometryGroup { FillRule = FillRule.NonZero };
                foreach (var f in mesh.Where(f => f.Corners.All(c => c.Y < y + .02))) Add(contact, Project([.. f.Corners.Select(c => (c.X, y, c.Z))]));
                dc.DrawGeometry(B("#60040A24"), null, contact);
            }
            Draw(player);
            List<Point> OnPlayer(double w, double d, double v) => Project([.. new[] { (-1, -1), (1, -1), (1, 1), (-1, 1) }
                .Select(c => On(-1.1, 1.31, -.4, c.Item1 * w / 2, v + c.Item2 * d / 2, .0106))]);
            Fill("#071433", OnPlayer(.034, .036, .02));
            Fill("#4FB6E8", OnPlayer(.029, .030, .02));
            Fill("#0C3A70", OnPlayer(.022, .003, .026));
            Fill("#0C3A70", OnPlayer(.015, .003, .019));
            foreach (var (r, color) in new[] { (.0135, "#5F7BAA"), (.005, "#A9BEDF") })
                Fill(color, Project([.. Enumerable.Range(0, 24).Select(k => On(-1.1, 1.31, -.4, Math.Cos(k * Math.PI / 12) * r, -.021 + Math.Sin(k * Math.PI / 12) * r, .0106))]));
            Draw(phones);
        }
    }
}
