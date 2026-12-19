using Avalonia;
using Avalonia.Media;
using Avalonia.Media.Immutable;

namespace P3P3DS.Launcher;

// The light and the small solid things of the title scene. One moon lights everything: what it
// reaches is found by following the same rays for the floor, the desks and every face of a prop.
internal sealed partial class Classroom
{
    readonly record struct V(double X, double Y, double Z)
    {
        public static V operator +(V a, V b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
        public static V operator -(V a, V b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
        public static V operator *(V a, double k) => new(a.X * k, a.Y * k, a.Z * k);
        public double Dot(V b) => X * b.X + Y * b.Y + Z * b.Z;
        public V Cross(V b) => new(Y * b.Z - Z * b.Y, Z * b.X - X * b.Z, X * b.Y - Y * b.X);
        public V Unit() => this * (1 / Math.Sqrt(Dot(this)));
    }

    // The moon is a disc, not a point: rays from several places on it give shadows that are sharp
    // where the object touches the surface and soften with distance.
    static readonly (double X, double Y, double Z)[] Rays = [.. Enumerable.Range(0, 8).Select(i =>
    {
        double a = i * 2.4, r = .008 * Math.Sqrt((i + .5) / 8);
        return (Light.X + r * Math.Cos(a), Light.Y + r * Math.Sin(a), Light.Z);
    })];

    // The student's outline in metres, for the shadow: x from the middle, y from the floor.
    const double StudentX = -2.45, StudentZ = 3.7;
    static readonly (double X, double Y)[] Outline =
    [
        (-.11, .02), (-.125, .6), (-.13, .86), (-.175, .91), (-.242, 1.1), (-.214, 1.27), (-.17, 1.39), (-.05, 1.445),
        (-.12, 1.5), (-.12, 1.64), (-.06, 1.715), (.05, 1.715), (.11, 1.64), (.11, 1.5), (.05, 1.445), (.165, 1.39),
        (.21, 1.27), (.238, 1.1), (.17, .91), (.13, .86), (.13, .6), (.11, .02)
    ];

    sealed partial class Painter
    {
        static (double X, double Y, double Z) Cast((double X, double Y, double Z) p, double h, (double X, double Y, double Z) ray)
        {
            var t = (p.Y - h) / -ray.Y;
            return (p.X + ray.X * t, h, p.Z + ray.Z * t);
        }

        // One winding for all, so overlapping shapes add up under NonZero.
        static void Add(GeometryGroup group, List<Point> poly)
        {
            if (poly.Count < 3) return;
            double area = 0;
            for (int i = 0; i < poly.Count; i++)
            {
                var (a, b) = (poly[i], poly[(i + 1) % poly.Count]);
                area += a.X * b.Y - b.X * a.Y;
            }
            if (area < 0) poly.Reverse();
            group.Children.Add(Shape(poly));
        }

        // What the moon lights on the plane y = h, one geometry per ray.
        static Geometry[] Lit(double h, Func<(double X, double Y, double Z), IEnumerable<List<Point>>>? more = null) => [.. Rays.Select(ray =>
        {
            var light = new GeometryGroup { FillRule = FillRule.NonZero };
            foreach (var (y0, y1, z0, z1) in Panes())
                Add(light, Project([Cast((WallX, y0, z0), h, ray), Cast((WallX, y0, z1), h, ray), Cast((WallX, y1, z1), h, ray), Cast((WallX, y1, z0), h, ray)]));
            var shade = new GeometryGroup { FillRule = FillRule.NonZero };
            Add(shade, Project([.. Above(h).Select(p => Cast((StudentX + p.X, p.Y, StudentZ), h, ray))]));
            Add(shade, Project([Cast((WallX + .1, 1, 5.8), h, ray), Cast((WallX + .1, 1, 6.2), h, ray), Cast((WallX + .1, 2.9, 6.2), h, ray), Cast((WallX + .1, 2.9, 5.8), h, ray)]));
            foreach (var poly in more?.Invoke(ray) ?? []) Add(shade, poly);
            return (Geometry)new CombinedGeometry(GeometryCombineMode.Exclude, light, shade);
        })];

        // The part of the student's outline above a plane.
        static List<(double X, double Y)> Above(double h)
        {
            var result = new List<(double X, double Y)>();
            for (int i = 0; i < Outline.Length; i++)
            {
                var (a, b) = (Outline[i], Outline[(i + 1) % Outline.Length]);
                if (a.Y >= h) result.Add(a);
                if ((a.Y >= h) != (b.Y >= h)) result.Add((a.X + (b.X - a.X) * (h - a.Y) / (b.Y - a.Y), h));
            }
            return result;
        }

        // Adds moonlight to a surface: every ray brings its share of the opacity.
        void Moonlight(Geometry clip, Geometry[] light, string color, double opacity)
        {
            var c = Color.Parse(color);
            var share = new ImmutableSolidColorBrush(c, 1 - Math.Pow(1 - opacity, 1.0 / light.Length));
            using (dc.PushGeometryClip(clip))
                foreach (var ray in light) dc.DrawGeometry(share, null, ray);
        }

        // How much of the moon a point sees: back along the rays to the window.
        static double Seen(V p)
        {
            int count = 0;
            foreach (var ray in Rays)
            {
                double t = (p.X - WallX) / ray.X, y = p.Y - ray.Y * t, z = p.Z - ray.Z * t;
                if (!Panes().Any(w => y > w.Y0 && y < w.Y1 && z > w.Z0 && z < w.Z1)) continue;
                double s = (p.Z - StudentZ) / ray.Z;
                if (s > 0 && Inside(p.X - ray.X * s - StudentX, p.Y - ray.Y * s)) continue;
                count++;
            }
            return (double)count / Rays.Length;
        }

        static bool Inside(double x, double y)
        {
            bool inside = false;
            for (int i = 0, j = Outline.Length - 1; i < Outline.Length; j = i++)
            {
                var (a, b) = (Outline[i], Outline[j]);
                if ((a.Y > y) != (b.Y > y) && x < (b.X - a.X) * (y - a.Y) / (b.Y - a.Y) + a.X) inside = !inside;
            }
            return inside;
        }

        // ------------------------------------------------------------------ solids
        // A face with its own colour; corners run counter-clockwise seen from outside.
        readonly record struct Facet(V[] Corners, Color Color, double Gloss);

        // A tube through rings of equal length, with caps.
        static void Skin(List<Facet> mesh, V[][] rings, Func<int, Color> color, double gloss, bool round = false)
        {
            var middle = rings.Select(r => r.Aggregate((a, b) => a + b) * (1.0 / r.Length)).ToArray();
            // A solid of revolution has one centre; a bent tube has one per piece.
            var centre = middle.Aggregate((a, b) => a + b) * (1.0 / middle.Length);
            void Face(V[] corners, V inside, Color c, double shine)
            {
                var normal = (corners[1] - corners[0]).Cross(corners[2] - corners[0]);
                if (normal.Dot(corners[0] - inside) < 0) Array.Reverse(corners);
                mesh.Add(new(corners, c, shine));
            }
            for (int i = 0; i + 1 < rings.Length; i++)
                for (int k = 0, n = rings[i].Length; k < n; k++)
                    Face([rings[i][k], rings[i][(k + 1) % n], rings[i + 1][(k + 1) % n], rings[i + 1][k]], round ? centre : (middle[i] + middle[i + 1]) * .5, color(i), gloss);
            Face([.. rings[0]], round ? centre : middle[1], color(0), gloss);
            Face([.. rings[^1]], round ? centre : middle[^2], color(rings.Length - 2), gloss);
        }

        void Draw(List<Facet> mesh)
        {
            var toMoon = new V(-Light.X, -Light.Y, -Light.Z).Unit();
            var eye = new V(0, Eye, 0);
            foreach (var f in mesh.OrderByDescending(f => f.Corners.Average(c => (c - eye).Dot(c - eye))))
            {
                var n = (f.Corners[1] - f.Corners[0]).Cross(f.Corners[2] - f.Corners[0]).Unit();
                var middle = f.Corners.Aggregate((a, b) => a + b) * (1.0 / f.Corners.Length);
                var view = (eye - middle).Unit();
                if (n.Dot(view) <= 0) continue;
                // The dark room gives a blue half-light, stronger from above and from the window.
                double seen = Seen(middle), moon = Math.Max(0, n.Dot(toMoon)) * seen;
                double room = .4 + .16 * Math.Max(0, n.Y) + .12 * Math.Max(0, -n.X);
                double shine = Math.Pow(Math.Max(0, n.Dot((toMoon + view).Unit())), 24) * f.Gloss * seen;
                byte Mix(byte c, double ambient, double direct) =>
                    (byte)Math.Clamp(c * (room * ambient + moon * direct) + 235 * shine, 0, 255);
                var color = Color.FromRgb(Mix(f.Color.R, .42, .78), Mix(f.Color.G, .66, .98), Mix(f.Color.B, 1.25, 1.12));
                var brush = new ImmutableSolidColorBrush(color);
                // The thin outline in the same colour closes the seams between faces.
                dc.DrawGeometry(brush, new ImmutablePen(brush, .7), Shape(Project([.. f.Corners.Select(c => (c.X, c.Y, c.Z))])));
            }
        }

        static IEnumerable<List<Point>> ShadowOf(List<Facet> mesh, double h, (double X, double Y, double Z) ray) =>
            mesh.Select(f => Project([.. f.Corners.Select(c => Cast((c.X, Math.Max(c.Y, h), c.Z), h, ray))]));

        // Headphones lying on the desk: both cups rest on their rims, the band on its edge behind them.
        // The coarse version only casts the shadow.
        static List<Facet> Headphones(V at, double turn, bool coarse = false)
        {
            const double Cup = .036, Span = .078, Depth = .15, BandEdge = .011;
            double tilt = Math.Asin((Cup - BandEdge) / Depth);
            V side = new(Math.Cos(turn), 0, Math.Sin(turn)), flat = new(-Math.Sin(turn), 0, Math.Cos(turn)), up = new(0, 1, 0);
            V back = flat * Math.Cos(tilt) - up * Math.Sin(tilt), over = up * Math.Cos(tilt) + flat * Math.Sin(tilt);
            // a: from the middle to the right cup, b: away along the band, c: across the band.
            V Place(double a, double b, double c) => at + up * Cup + side * a + back * b + over * c;
            Color metal = Color.Parse("#E2EAF6"), dark = Color.Parse("#2C3A5C"), pad = Color.Parse("#222C4A"), strap = Color.Parse("#7485A8");
            var mesh = new List<Facet>();

            // The band: an arch with a padded middle, thinner at the sliders.
            int steps = coarse ? 14 : 44, sides = coarse ? 4 : 10, around = coarse ? 14 : 48;
            var band = new V[steps + 1][];
            for (int i = 0; i <= steps; i++)
            {
                double t = (double)i / steps, angle = Math.PI * t, middle = Math.Sin(angle);
                double ca = Math.Cos(angle), sa = Math.Sin(angle);
                double a = -ca * Span, b = .02 + Math.Pow(sa, .8) * (Depth - .02);
                // Outward in the plane of the arch.
                double na = -ca / Span, nb = sa / Depth, len = Math.Sqrt(na * na + nb * nb);
                (na, nb) = (na / len, nb / len);
                double thick = middle > .55 ? .0055 : .0026, wide = middle > .55 ? .011 : .007;
                band[i] = [.. Enumerable.Range(0, sides).Select(k =>
                {
                    double turnAt = (k + .5) * 2 * Math.PI / sides, u = Math.Cos(turnAt), v = Math.Sin(turnAt);
                    double o = Math.Sign(u) * Math.Pow(Math.Abs(u), .6) * thick, w = Math.Sign(v) * Math.Pow(Math.Abs(v), .6) * wide;
                    return Place(a + na * o, b + nb * o, w);
                })];
            }
            Skin(mesh, band, i => Math.Sin(Math.PI * (i + .5) / steps) > .55 ? strap : metal, .5);

            // The cups: an ear pad inside, a shell and a bevelled plate outside.
            foreach (var s in new[] { -1.0, 1 })
            {
                (double Off, double R, Color C)[] profile =
                [
                    (-.021, .022, pad), (-.021, .030, pad), (-.017, .0335, pad), (-.008, .0335, pad), (-.007, .0345, dark),
                    (-.005, Cup, metal), (.005, Cup, metal), (.008, .033, metal), (.0084, .025, dark), (.0086, .0235, dark)
                ];
                if (coarse) profile = [(-.021, .0335, pad), (-.005, Cup, pad), (.0086, .035, pad)];
                var rings = profile.Select(p => Enumerable.Range(0, around).Select(k =>
                    Place(s * (Span + p.Off), Math.Cos(k * 2 * Math.PI / around) * p.R, Math.Sin(k * 2 * Math.PI / around) * p.R)).ToArray()).ToArray();
                Skin(mesh, rings, i => profile[i + 1].C, .8, true);
            }
            return mesh;
        }

        static List<Facet> Player(V at, double turn)
        {
            V side = new(Math.Cos(turn), 0, Math.Sin(turn)), flat = new(-Math.Sin(turn), 0, Math.Cos(turn));
            var body = new List<Facet>();
            // A rounded slab with a small bevel at the top.
            var rings = new[] { (.0, 0.0), (.0085, 0.0), (.0105, .0018) }.Select(r => Enumerable.Range(0, 28).Select(k =>
            {
                double angle = (k + .5) * Math.PI / 14, u = Math.Cos(angle), v = Math.Sin(angle);
                double a = Math.Sign(u) * Math.Pow(Math.Abs(u), .28) * (.023 - r.Item2), b = Math.Sign(v) * Math.Pow(Math.Abs(v), .28) * (.045 - r.Item2);
                return at + side * a + flat * b + new V(0, r.Item1, 0);
            }).ToArray()).ToArray();
            Skin(body, rings, _ => Color.Parse("#AFC3E0"), .5);
            return body;
        }
    }
}
