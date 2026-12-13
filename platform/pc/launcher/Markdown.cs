using System.Text;
using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;

namespace P3P3DS.Launcher;

// Renders the GitHub-flavoured Markdown of release notes into controls: headings, paragraphs
// with hard line breaks, nested bullet and numbered lists, task boxes, quotes, fenced code,
// tables, rules, and the inlines **bold**, *italic*, ~~strike~~, `code`, links, autolinks and
// #123 issue references. Raw HTML is dropped, not interpreted; links open only http(s) URLs.
internal static partial class Markdown
{
    // Deeper quotes, lists or emphasis render as plain text: hostile notes cannot exhaust the stack.
    internal const int MaxDepth = 12;

    // What every block needs: where links go and which repository #123 refers to.
    sealed record Context(Action<string> Open, string Repository);

    internal static Control Render(string text, Action<string> open, string repository = "")
    {
        var root = new StackPanel { Spacing = 10 };
        if (text.Length > Product.NotesLimit) text = text[..Product.NotesLimit];
        var lines = Comment().Replace(text.Replace("\r\n", "\n").Replace('\r', '\n'), "").Split('\n');
        Blocks(lines, 0, lines.Length, root, new Context(open, repository), 0);
        return root;
    }

    static void Blocks(string[] lines, int from, int to, StackPanel target, Context ctx, int depth)
    {
        if (depth > MaxDepth)
        {
            target.Children.Add(new TextBlock { Text = string.Join("\n", lines[from..to]), FontSize = 14, Foreground = Look.Muted, TextWrapping = TextWrapping.Wrap });
            return;
        }
        var i = from;
        while (i < to)
        {
            var line = lines[i];
            if (line.Trim().Length == 0) { i++; continue; }
            var trimmed = line.TrimStart();
            if (trimmed.StartsWith("```") || trimmed.StartsWith("~~~"))
            {
                var fence = trimmed[..3];
                var code = new List<string>();
                for (i++; i < to && !lines[i].TrimStart().StartsWith(fence); i++) code.Add(lines[i]);
                i++;
                target.Children.Add(new Border
                {
                    Background = Look.Panel, BorderBrush = Look.Line, BorderThickness = new(1), CornerRadius = new(3),
                    Padding = new(12, 9),
                    Child = new TextBlock { Text = string.Join("\n", code), FontFamily = Look.Mono, FontSize = 12.5, Foreground = Look.Ink, TextWrapping = TextWrapping.Wrap }
                });
                continue;
            }
            if (Heading().Match(line) is { Success: true } heading)
            {
                var level = heading.Groups[1].Length;
                var block = Paragraph(heading.Groups[2].Value.TrimEnd('#', ' '), ctx, level switch { 1 => 22, 2 => 18, _ => 15.5 }, Look.Ink);
                block.FontWeight = FontWeight.Bold;
                block.Margin = new(0, target.Children.Count == 0 ? 0 : 6, 0, 0);
                target.Children.Add(block);
                i++;
                continue;
            }
            if (Rule().IsMatch(line))
            {
                target.Children.Add(new Border { Height = 1, Background = Look.Line, Margin = new(0, 4) });
                i++;
                continue;
            }
            if (trimmed.StartsWith('>'))
            {
                var quote = new List<string>();
                for (; i < to && lines[i].TrimStart().StartsWith('>'); i++)
                {
                    var q = lines[i].TrimStart()[1..];
                    quote.Add(q.StartsWith(' ') ? q[1..] : q);
                }
                var inner = new StackPanel { Spacing = 8 };
                var array = quote.ToArray();
                Blocks(array, 0, array.Length, inner, ctx, depth + 1);
                target.Children.Add(new Border { BorderBrush = Look.Accent, BorderThickness = new(3, 0, 0, 0), Padding = new(12, 2, 0, 2), Child = inner });
                continue;
            }
            if (Item().IsMatch(line))
            {
                i = List(lines, i, to, target, ctx, depth);
                continue;
            }
            if (trimmed.StartsWith('|') && i + 1 < to && TableRule().IsMatch(lines[i + 1]))
            {
                i = Table(lines, i, to, target, ctx);
                continue;
            }
            // A paragraph runs to a blank line or the start of another block. GitHub keeps
            // single line breaks in release notes, so they stay breaks here too.
            var paragraph = new List<string>();
            for (; i < to; i++)
            {
                var l = lines[i];
                if (l.Trim().Length == 0 || (paragraph.Count > 0 && Starts(l))) break;
                paragraph.Add(l.Trim());
            }
            target.Children.Add(Paragraph(string.Join("\n", paragraph), ctx, 14, Look.Muted));
        }
    }

    static bool Starts(string line)
    {
        var t = line.TrimStart();
        return Heading().IsMatch(line) || Rule().IsMatch(line) || Item().IsMatch(line) || t.StartsWith('>') || t.StartsWith("```") || t.StartsWith("~~~");
    }

    static int Indent(string line) => line.Length - line.TrimStart().Length;

    static int List(string[] lines, int i, int to, StackPanel target, Context ctx, int depth)
    {
        var list = new StackPanel { Spacing = 5 };
        var baseIndent = Indent(lines[i]);
        var ordered = false;
        while (i < to)
        {
            var match = Item().Match(lines[i]);
            if (!match.Success || Indent(lines[i]) != baseIndent) break;
            var marker = match.Groups[2].Value;
            // Bullets and numbers at one depth are two lists, as on GitHub.
            if (list.Children.Count > 0 && char.IsDigit(marker[0]) != ordered) break;
            ordered = char.IsDigit(marker[0]);
            var content = new List<string> { match.Groups[3].Value };
            var inner = baseIndent + marker.Length + 1;
            for (i++; i < to; i++)
            {
                var l = lines[i];
                if (l.Trim().Length == 0)
                {
                    // A blank line ends the item unless indented content follows it.
                    if (i + 1 < to && lines[i + 1].Trim().Length > 0 && Indent(lines[i + 1]) >= inner) { content.Add(""); continue; }
                    break;
                }
                if (Indent(l) <= baseIndent && (Item().IsMatch(l) || Starts(l))) break;
                if (Indent(l) <= baseIndent && content[^1].Length == 0) break;
                content.Add(Indent(l) >= inner ? l[Math.Min(inner, Indent(l))..] : l.TrimStart());
            }
            var bodyPanel = new StackPanel { Spacing = 5 };
            var first = content[0];
            Control bullet;
            if (TaskBox().Match(first) is { Success: true } box)
            {
                var done = box.Groups[1].Value.Trim().Length > 0;
                first = first[box.Length..];
                bullet = new Border
                {
                    Width = 12, Height = 12, Margin = new(0, 4, 0, 0), BorderBrush = Look.Accent, BorderThickness = new(1.5), CornerRadius = new(2),
                    Background = done ? Look.Accent : Brushes.Transparent, VerticalAlignment = VerticalAlignment.Top
                };
            }
            else
            {
                bullet = new TextBlock
                {
                    Text = char.IsDigit(marker[0]) ? marker : baseIndent > 0 ? "◦" : "•",
                    FontSize = 14, Foreground = Look.Accent, FontWeight = FontWeight.Bold, VerticalAlignment = VerticalAlignment.Top
                };
            }
            content[0] = first;
            var array = content.ToArray();
            Blocks(array, 0, array.Length, bodyPanel, ctx, depth + 1);
            Grid.SetColumn(bodyPanel, 1);
            list.Children.Add(new Grid { ColumnDefinitions = new("22,*"), Children = { bullet, bodyPanel } });
            while (i < to && lines[i].Trim().Length == 0 && i + 1 < to && Item().IsMatch(lines[i + 1]) && Indent(lines[i + 1]) == baseIndent) i++;
        }
        target.Children.Add(list);
        return i;
    }

    static string[] Cells(string line)
    {
        var t = line.Trim();
        if (t.StartsWith('|')) t = t[1..];
        if (t.EndsWith('|') && !t.EndsWith("\\|")) t = t[..^1];
        return [.. Regex.Split(t, @"(?<!\\)\|").Select(c => c.Trim().Replace("\\|", "|"))];
    }

    static int Table(string[] lines, int i, int to, StackPanel target, Context ctx)
    {
        var header = Cells(lines[i]);
        var rows = new List<string[]> { header };
        for (i += 2; i < to && lines[i].TrimStart().StartsWith('|'); i++) rows.Add(Cells(lines[i]));
        var grid = new Grid();
        for (int c = 0; c < header.Length; c++) grid.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        grid.ColumnDefinitions[^1].Width = GridLength.Star;
        for (int r = 0; r < rows.Count; r++)
        {
            grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            for (int c = 0; c < header.Length; c++)
            {
                var cell = Paragraph(c < rows[r].Length ? rows[r][c] : "", ctx, 13.5, r == 0 ? Look.Ink : Look.Muted);
                if (r == 0) cell.FontWeight = FontWeight.Bold;
                var border = new Border
                {
                    Child = cell, Padding = new(10, 6), BorderBrush = Look.Line, BorderThickness = new(0, 0, 0, 1),
                    Background = r == 0 ? Look.Panel : Brushes.Transparent
                };
                Grid.SetRow(border, r);
                Grid.SetColumn(border, c);
                grid.Children.Add(border);
            }
        }
        target.Children.Add(new Border { BorderBrush = Look.Line, BorderThickness = new(1, 1, 1, 0), Child = grid, HorizontalAlignment = HorizontalAlignment.Left });
        return i;
    }

    static TextBlock Paragraph(string text, Context ctx, double size, IBrush color)
    {
        var block = new TextBlock { FontSize = size, Foreground = color, TextWrapping = TextWrapping.Wrap, LineSpacing = size * .3 };
        block.Inlines ??= new InlineCollection();
        var links = new Dictionary<IBrush, LinkRun>();
        foreach (var inline in Inlines(text, links, ctx.Repository, size, 0)) block.Inlines.Add(inline);
        if (links.Count > 0) Clickable(block, links, ctx.Open);
        return block;
    }

    // Links are ordinary runs, so they wrap and sit on the baseline like the text around them.
    // Each owns its brush; a hit-tested text run is a link when its brush is one of them.
    internal sealed class LinkRun(string text, string url) : Run(text)
    {
        internal string Url { get; } = url;
    }

    static LinkRun? Hit(TextBlock block, Point point, Dictionary<IBrush, LinkRun> links)
    {
        var layout = block.TextLayout;
        var hit = layout.HitTestPoint(point - new Point(block.Padding.Left, block.Padding.Top));
        if (!hit.IsInside) return null;
        foreach (var line in layout.TextLines)
        {
            var start = line.FirstTextSourceIndex;
            if (hit.TextPosition < start || hit.TextPosition >= start + line.Length) continue;
            foreach (var run in line.TextRuns)
            {
                if (hit.TextPosition < start + run.Length)
                    return run.Properties?.ForegroundBrush is { } brush && links.TryGetValue(brush, out var link) ? link : null;
                start += run.Length;
            }
        }
        return null;
    }

    static void Clickable(TextBlock block, Dictionary<IBrush, LinkRun> links, Action<string> open)
    {
        LinkRun? hover = null;
        void Hover(LinkRun? link)
        {
            if (link == hover) return;
            if (hover?.Foreground is SolidColorBrush old) old.Color = Look.AccentColor;
            hover = link;
            if (link?.Foreground is SolidColorBrush now) now.Color = Look.AccentHoverColor;
            block.Cursor = link == null ? Cursor.Default : new Cursor(StandardCursorType.Hand);
            ToolTip.SetTip(block, link?.Url);
        }
        block.PointerMoved += (_, e) => Hover(Hit(block, e.GetPosition(block), links));
        block.PointerExited += (_, _) => Hover(null);
        block.PointerReleased += (_, e) =>
        {
            if (e.InitialPressMouseButton != MouseButton.Left || Hit(block, e.GetPosition(block), links) is not { } link) return;
            e.Handled = true;
            open(link.Url);
        };
    }

    // Inline parsing, left to right: the earliest match of any inline form wins.
    static IEnumerable<Inline> Inlines(string text, Dictionary<IBrush, LinkRun> links, string repository, double size, int depth)
    {
        var plain = new StringBuilder();
        IEnumerable<Inline> Flush()
        {
            if (plain.Length > 0) { yield return new Run(plain.ToString()); plain.Clear(); }
        }
        for (int i = 0; i < text.Length;)
        {
            var c = text[i];
            if (c == '\\' && i + 1 < text.Length && Escapable.Contains(text[i + 1])) { plain.Append(text[i + 1]); i += 2; continue; }
            if (c == '\n')
            {
                foreach (var r in Flush()) yield return r;
                yield return new LineBreak();
                i++;
                continue;
            }
            if (c == '`')
            {
                var ticks = 1;
                while (i + ticks < text.Length && text[i + ticks] == '`') ticks++;
                var close = text.IndexOf(new string('`', ticks), i + ticks, StringComparison.Ordinal);
                if (close > 0)
                {
                    foreach (var r in Flush()) yield return r;
                    yield return new Run(text[(i + ticks)..close].Trim()) { FontFamily = Look.Mono, FontSize = size * .9, Foreground = Look.AccentHover, Background = Look.Panel };
                    i = close + ticks;
                    continue;
                }
            }
            if (c == '!' && i + 1 < text.Length && text[i + 1] == '[' && LinkAt(text, i + 1) is { } image)
            {
                foreach (var r in Flush()) yield return r;
                yield return Link(image.Label.Length > 0 ? image.Label : image.Url, image.Url, links);
                i = image.End;
                continue;
            }
            if (c == '[' && LinkAt(text, i) is { } link)
            {
                foreach (var r in Flush()) yield return r;
                yield return Link(Strip(link.Label), link.Url, links);
                i = link.End;
                continue;
            }
            if (c == '<' && Angle().Match(text, i) is { Success: true } angle && angle.Index == i)
            {
                foreach (var r in Flush()) yield return r;
                yield return Link(angle.Groups[1].Value, angle.Groups[1].Value, links);
                i += angle.Length;
                continue;
            }
            if (c == '<' && Tag().Match(text, i) is { Success: true } tag && tag.Index == i)
            {
                i += tag.Length;
                continue;
            }
            if ((c == 'h' || c == 'H') && (i == 0 || !char.IsLetterOrDigit(text[i - 1])) && Bare().Match(text, i) is { Success: true } bare && bare.Index == i)
            {
                var url = bare.Value.TrimEnd('.', ',', ';', ':', '!', '?', ')');
                foreach (var r in Flush()) yield return r;
                yield return Link(url, url, links);
                i += url.Length;
                continue;
            }
            if (c == '#' && repository.Length > 0 && (i == 0 || !char.IsLetterOrDigit(text[i - 1])) && Reference().Match(text, i) is { Success: true } reference && reference.Index == i)
            {
                foreach (var r in Flush()) yield return r;
                yield return Link(reference.Value, $"{repository}/issues/{reference.Groups[1].Value}", links);
                i += reference.Length;
                continue;
            }
            if (c is '*' or '_' or '~' && depth < MaxDepth)
            {
                var run = 1;
                while (i + run < text.Length && text[i + run] == c) run++;
                run = Math.Min(run, c == '~' ? 2 : 3);
                var marker = new string(c, run);
                // Underscores inside words (snake_case) are text, as on GitHub.
                bool wordy = c == '_' && i > 0 && char.IsLetterOrDigit(text[i - 1]);
                var close = wordy || (c == '~' && run < 2) ? -1 : Closing(text, marker, i + run);
                if (close > i + run)
                {
                    foreach (var r in Flush()) yield return r;
                    Span span = c == '~' ? new Span { TextDecorations = TextDecorations.Strikethrough }
                        : run == 1 ? new Italic() : new Bold();
                    var target = span;
                    if (c != '~' && run == 3) { var italic = new Italic(); span.Inlines.Add(italic); target = italic; }
                    foreach (var inner in Inlines(text[(i + run)..close], links, repository, size, depth + 1)) target.Inlines.Add(inner);
                    yield return span;
                    i = close + run;
                    continue;
                }
            }
            plain.Append(c);
            i++;
        }
        foreach (var r in Flush()) yield return r;
    }

    const string Escapable = "\\`*_{}[]()#+-.!|~<>";

    static int Closing(string text, string marker, int from)
    {
        if (from >= text.Length || char.IsWhiteSpace(text[from])) return -1;
        for (int j = from; j <= text.Length - marker.Length; j++)
        {
            if (text[j] == '\\') { j++; continue; }
            if (text[j] == '`') { var end = text.IndexOf('`', j + 1); if (end > 0) { j = end; continue; } }
            if (string.CompareOrdinal(text, j, marker, 0, marker.Length) != 0) continue;
            if (char.IsWhiteSpace(text[j - 1])) continue;
            var after = j + marker.Length;
            if (after < text.Length && text[after] == marker[0]) { j = after; continue; }
            if (marker[0] == '_' && after < text.Length && char.IsLetterOrDigit(text[after])) continue;
            return j;
        }
        return -1;
    }

    sealed record Target(string Label, string Url, int End);

    static Target? LinkAt(string text, int open)
    {
        int depth = 0, j = open;
        for (; j < text.Length; j++)
        {
            if (text[j] == '\\') { j++; continue; }
            if (text[j] == '[') depth++;
            else if (text[j] == ']' && --depth == 0) break;
        }
        if (j + 1 >= text.Length || text[j + 1] != '(') return null;
        // The destination may hold balanced parentheses, as in Wikipedia URLs.
        int close = -1, parens = 0;
        for (int k = j + 2; k < text.Length && close < 0; k++)
        {
            if (text[k] == '(') parens++;
            else if (text[k] == ')' && parens-- == 0) close = k;
        }
        if (close < 0) return null;
        var url = text[(j + 2)..close].Trim();
        var space = url.IndexOf(' ');
        if (space > 0) url = url[..space];
        return new(text[(open + 1)..j], url.Trim('<', '>'), close + 1);
    }

    static string Strip(string label) => Formatting().Replace(label, "");

    static Inline Link(string label, string url, Dictionary<IBrush, LinkRun> links)
    {
        Uri uri;
        try { uri = Shell.SafeLink(url); }
        catch (ArgumentException) { return new Run(label); }
        var brush = new SolidColorBrush(Look.AccentColor);
        var link = new LinkRun(label, uri.AbsoluteUri) { Foreground = brush, TextDecorations = TextDecorations.Underline };
        links[brush] = link;
        return link;
    }

    [GeneratedRegex(@"<!--[\s\S]*?-->")] private static partial Regex Comment();
    [GeneratedRegex(@"^ {0,3}(#{1,6})\s+(.*)$")] private static partial Regex Heading();
    [GeneratedRegex(@"^ {0,3}([-*_])( *\1){2,} *$")] private static partial Regex Rule();
    [GeneratedRegex(@"^(\s*)([-*+]|\d{1,9}[.)])\s+(.*)$")] private static partial Regex Item();
    [GeneratedRegex(@"^\s*\|?\s*:?-{3,}:?\s*(\|\s*:?-{3,}:?\s*)*\|?\s*$")] private static partial Regex TableRule();
    [GeneratedRegex(@"^\[([ xX])\]\s+")] private static partial Regex TaskBox();
    [GeneratedRegex(@"<(https?://[^\s>]+)>")] private static partial Regex Angle();
    [GeneratedRegex(@"</?[A-Za-z][^>\n]*>")] private static partial Regex Tag();
    [GeneratedRegex(@"https?://[^\s<>()\[\]]+", RegexOptions.IgnoreCase)] private static partial Regex Bare();
    [GeneratedRegex(@"#(\d{1,6})\b")] private static partial Regex Reference();
    [GeneratedRegex(@"[*_~`]")] private static partial Regex Formatting();
}
