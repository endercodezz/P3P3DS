using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace P3P3DS.Launcher;

// Sends the game to the console over FTP (#245). The other side is ftpd on the 3DS
// (github.com/mtheall/ftpd, source/ftpSession.cpp): passive mode, no password by default,
// one transfer at a time. Plain FTP: for the home network only.
internal sealed partial class Ftp : IDisposable
{
    readonly TcpClient control = new() { NoDelay = true };
    IPAddress server = IPAddress.None;
    StreamReader reader = StreamReader.Null;

    // "192.168.1.5", "192.168.1.5:5000" or "ftp://192.168.1.5:5000/", as ftpd shows it.
    internal static (string Host, int Port) Parse(string address)
    {
        var text = address.Trim();
        if (text.StartsWith("ftp://", StringComparison.OrdinalIgnoreCase)) text = text[6..];
        text = text.TrimEnd('/');
        int colon = text.LastIndexOf(':'), port = Product.FtpPort;
        if (colon >= 0 && !int.TryParse(text.AsSpan(colon + 1), System.Globalization.NumberStyles.None, null, out port)) port = 0;
        var host = colon >= 0 ? text[..colon] : text;
        if (port is < 1 or > 65535 || Uri.CheckHostName(host) is not (UriHostNameType.IPv4 or UriHostNameType.Dns))
            throw new ArgumentException(T("NeedConsole"));
        return (host, port);
    }

    internal static async Task<Ftp> Connect(string address, CancellationToken token)
    {
        var (host, port) = Parse(address);
        var ftp = new Ftp();
        try
        {
            await Timed(t => ftp.control.ConnectAsync(host, port, t).AsTask(), token);
            ftp.server = ((IPEndPoint)ftp.control.Client.RemoteEndPoint!).Address;
            ftp.reader = new StreamReader(ftp.control.GetStream(), new UTF8Encoding(false));
            await ftp.Expect(token, 220);
            if (await ftp.Send("USER anonymous", token, 230, 331) == 331) throw new IOException(T("ConsolePassword"));
            await ftp.Send("TYPE I", token, 200);
            return ftp;
        }
        catch (Exception ex)
        {
            ftp.Dispose();
            if (ex is SocketException or TimeoutException) throw new IOException(T("ConsoleSilent", $"{host}:{port}"), ex);
            throw;
        }
    }

    public void Dispose() => control.Dispose();

    // A console that falls asleep or leaves the network never closes the connection.
    static async Task Timed(Func<CancellationToken, Task> action, CancellationToken token)
    {
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(Product.FtpTimeout);
        try { await action(limit.Token); }
        catch (OperationCanceledException) when (!token.IsCancellationRequested) { throw new TimeoutException(T("ConsoleTimeout")); }
    }

    // The console answered, and the answer was no: unlike after a lost connection, its state is known.
    sealed class RefusedException(string message) : IOException(message);

    string reply = "";
    // ftpd closes the connection when a command arrives during a transfer.
    bool transferring;

    async Task<int> Expect(CancellationToken token, params int[] codes)
    {
        int code = 0;
        await Timed(async t =>
        {
            for (int lines = 0; ; lines++)
            {
                reply = await reader.ReadLineAsync(t) ?? throw new IOException(T("ConsoleTimeout"));
                // "250-text" opens a reply of several lines, "250 text" ends it.
                bool ends = reply.Length >= 4 && reply[3] == ' ' && int.TryParse(reply.AsSpan(0, 3), out code);
                if (ends) return;
                if (lines > 100 || reply.Length > 4096) throw new IOException(T("ConsoleError", "?"));
            }
        }, token);
        return codes.Length == 0 || codes.Contains(code) ? code : throw new RefusedException(T("ConsoleError", reply));
    }

    async Task<int> Send(string command, CancellationToken token, params int[] codes)
    {
        if (command.AsSpan().IndexOfAny('\r', '\n') >= 0) throw new ArgumentException(T("ConsoleError", "CR/LF"));
        await Timed(t => control.GetStream().WriteAsync(Encoding.UTF8.GetBytes(command + "\r\n"), t).AsTask(), token);
        return await Expect(token, codes);
    }

    // Null when there is no such file.
    internal async Task<long?> Size(string path, CancellationToken token) =>
        await Send("SIZE " + path, token, 213, 550) == 213 && long.TryParse(reply.AsSpan(4), out long size) ? size : null;

    // The folder may exist already; a real problem shows at the upload.
    internal Task MakeFolder(string path, CancellationToken token) => Send("MKD " + path, token);

    async Task<TcpClient> OpenData(CancellationToken token)
    {
        await Send("PASV", token, 227);
        var match = Passive().Match(reply);
        if (!match.Success) throw new IOException(T("ConsoleError", reply));
        // The console's own address, not the one in the reply.
        int port = (byte.Parse(match.Groups[1].Value) << 8) | byte.Parse(match.Groups[2].Value);
        var data = new TcpClient();
        try { await Timed(t => data.ConnectAsync(server, port, t).AsTask(), token); }
        catch { data.Dispose(); throw; }
        return data;
    }

    internal readonly record struct Entry(bool Folder, long Size);

    // What a folder holds; null when there is no such folder. The 3DS ignores the case of names.
    internal async Task<Dictionary<string, Entry>?> List(string path, CancellationToken token)
    {
        var lines = new List<string>();
        using (var data = await OpenData(token))
        {
            if (await Send("MLSD " + path, token, 125, 150, 550) == 550) return null;
            transferring = true;
            using var listing = new StreamReader(data.GetStream(), new UTF8Encoding(false));
            for (string? line = ""; line != null;)
            {
                await Timed(async t => line = await listing.ReadLineAsync(t), token);
                if (line != null) lines.Add(line);
                if (lines.Count > Product.FtpListLimit) throw new IOException(T("ConsoleError", "MLSD"));
            }
        }
        await Expect(token);
        transferring = false;
        if (!reply.StartsWith('2')) throw new IOException(T("ConsoleError", reply));
        var found = new Dictionary<string, Entry>(StringComparer.OrdinalIgnoreCase);
        foreach (var line in lines)
        {
            // "Type=file;Size=12;Modify=20261225000000; the name"
            if (line.IndexOf(' ') is not (>= 0 and var space)) continue;
            var facts = line[..space].Split(';', StringSplitOptions.RemoveEmptyEntries).Select(f => f.Split('=', 2))
                .Where(f => f.Length == 2).ToLookup(f => f[0], f => f[1], StringComparer.OrdinalIgnoreCase);
            var name = line[(space + 1)..];
            var type = facts["Type"].FirstOrDefault()?.ToLowerInvariant();
            // Paths are built from these names: one that leaves the folder is refused.
            if (type is not ("file" or "dir") || name is "" or "." or ".." || name.Contains('/')) continue;
            found[name] = new(type == "dir", long.TryParse(facts["Size"].FirstOrDefault(), out long size) ? size : -1);
        }
        return found;
    }

    async Task RemoveFolder(string path, CancellationToken token)
    {
        if (await List(path, token) is not { } inside) return;
        foreach (var (name, entry) in inside)
            if (entry.Folder) await RemoveFolder($"{path}/{name}", token);
            else await Send($"DELE {path}/{name}", token, 250);
        await Send("RMD " + path, token, 250);
    }

    async Task Rename(string from, string to, CancellationToken token)
    {
        await Send("RNFR " + from, token, 350);
        await Send("RNTO " + to, token, 250);
    }

    // The old file while the new one takes its place (#299).
    const string Replaced = ".replaced";

    // Finishes what a lost connection left of a replacement: the old file returns to a name that is
    // empty, and goes when the new one is there.
    async Task Reconcile(string folder, CancellationToken token)
    {
        if (await List(folder, token) is not { } inside) return;
        foreach (var (name, entry) in inside)
        {
            if (entry.Folder || !name.EndsWith(Replaced, StringComparison.OrdinalIgnoreCase)) continue;
            var original = name[..^Replaced.Length];
            if (!inside.TryGetValue(original, out var there)) await Rename($"{folder}/{name}", $"{folder}/{original}", default);
            else if (!there.Folder) await Send($"DELE {folder}/{name}", default, 250);
        }
    }

    // Puts the uploaded file in place of the old one, which is kept until that has worked. Without
    // Cancel: between the two steps the console has neither file under its name.
    async Task Promote(string temp, string path)
    {
        var old = path + Replaced;
        // The 3DS does not rename over an existing file.
        if (await Size(old, default) != null) await Send("DELE " + old, default, 250);
        await Rename(path, old, default);
        try { await Rename(temp, path, default); }
        catch (RefusedException)
        {
            // If this fails too, the old file stays under the other name for Reconcile.
            await Rename(old, path, default);
            throw;
        }
        // The new file is in place: an old one that cannot be deleted now goes at the next transfer.
        try { await Send("DELE " + old, default, 250); }
        catch (RefusedException) { }
    }

    // Uploads under a temporary name, checks the size and only then takes the old file's place.
    // `staged`: the file is part of a folder that is not in use yet, an old one there is worth nothing.
    internal async Task Upload(string source, string path, Action<long> sent, CancellationToken token, bool staged = false)
    {
        await using var file = File.OpenRead(source);
        await Upload(file, path, sent, token, staged);
    }

    async Task Upload(Stream file, string path, Action<long> sent, CancellationToken token, bool staged = false)
    {
        var temp = path + ".partial";
        try
        {
            long size;
            using (var data = await OpenData(token))
            {
                await Send("STOR " + temp, token, 125, 150);
                transferring = true;
                size = file.Length;
                var stream = data.GetStream();
                var block = new byte[Product.FtpBlock];
                int read;
                while ((read = await file.ReadAsync(block, token)) > 0)
                {
                    await Timed(t => stream.WriteAsync(block.AsMemory(0, read), t).AsTask(), token);
                    sent(read);
                }
            }
            await Expect(token);
            transferring = false;
            if (!reply.StartsWith('2')) throw new IOException(T("ConsoleError", reply));
            if (await Size(temp, token) != size) throw new IOException(T("ConsoleError", T("SizeDiffers")));
            token.ThrowIfCancellationRequested();
            bool exists = await Size(path, default) != null;
            if (exists && !staged) await Promote(temp, path);
            else
            {
                if (exists) await Send("DELE " + path, default, 250);
                await Rename(temp, path, default);
            }
        }
        catch
        {
            await Discard(temp);
            throw;
        }
    }

    // Best effort: without it the next upload writes over the same temporary file.
    async Task Discard(string temp)
    {
        try
        {
            using var brief = new CancellationTokenSource(TimeSpan.FromSeconds(3));
            if (transferring) await Expect(brief.Token);
            await Send("DELE " + temp, brief.Token);
        }
        catch (Exception) { }
        finally { transferring = false; }
    }

    [GeneratedRegex(@"\(\d+,\d+,\d+,\d+,(2[0-4]\d|25[0-5]|1?\d?\d),(2[0-4]\d|25[0-5]|1?\d?\d)\)")]
    private static partial Regex Passive();

    // A mod layer or a texture pack of the card (#272). An FTP client cannot ask ftpd for a file's
    // hash, so a sent part carries its content's hash in the name of an empty file.
    sealed record Part(string Path, string Hash, List<(string From, string Name)> Files, bool Folder)
    {
        internal const string Mark = ".sent-";
        internal string Parent => Path[..Path.LastIndexOf('/')];
        internal string Name => Path[(Path.LastIndexOf('/') + 1)..];
        internal string Marker => Folder ? $"{Path}/{Mark}{Hash}" : Path + Mark + Hash;
        // Uploads of a folder gather here, so a broken one goes on where it stopped.
        internal string Next => $"{Path}{NextMark}{Hash}";
        internal const string NextMark = ".new-";
        // The console has something under this name that the launcher did not put there.
        internal bool Foreign { get; set; }
        internal bool Present { get; set; }

        internal static Part? Read(string sd, string part, CancellationToken token)
        {
            var from = System.IO.Path.Combine(sd, Product.SdGameFolder, part);
            bool folder = !part.EndsWith(".cpk");
            List<(string From, string Name)> files = folder
                ? !Directory.Exists(from) ? [] : [.. Directory.EnumerateFiles(from, "*", SearchOption.AllDirectories)
                    .Select(f => (f, System.IO.Path.GetRelativePath(from, f).Replace('\\', '/'))).OrderBy(f => f.Item2, StringComparer.Ordinal)]
                : File.Exists(from) ? [(from, "")] : [];
            if (files.Count == 0) return null;
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            var block = new byte[Product.CopyBlock];
            foreach (var (path, name) in files)
            {
                using var file = File.OpenRead(path);
                hash.AppendData(Encoding.UTF8.GetBytes($"{name}\n{file.Length}\n"));
                for (int read; (read = file.Read(block)) > 0;)
                {
                    token.ThrowIfCancellationRequested();
                    hash.AppendData(block, 0, read);
                }
            }
            return new($"/{Product.SdGameFolder}/{part}", Convert.ToHexStringLower(hash.GetHashAndReset())[..16], files, folder);
        }
    }

    // Whether the console needs this part. Nothing is changed.
    async Task<bool> Needs(Part part, CancellationToken token)
    {
        var beside = await List(part.Parent, token) ?? [];
        if (!beside.TryGetValue(part.Name, out var there)) return true;
        if (there.Folder != part.Folder) throw new IOException(T("Conflict", part.Path));
        if (part.Folder)
        {
            var inside = await List(part.Path, token) ?? [];
            if (inside.ContainsKey(Part.Mark + part.Hash)) return false;
            part.Present = inside.Count > 0;
            part.Foreign = part.Present && !inside.Keys.Any(n => n.StartsWith(Part.Mark, StringComparison.OrdinalIgnoreCase));
            return true;
        }
        bool same = there.Size == new FileInfo(part.Files[0].From).Length;
        bool marked = beside.Keys.Any(n => n.StartsWith(part.Name + Part.Mark, StringComparison.OrdinalIgnoreCase));
        // Copied to the card by hand: the size decides, as for the image.
        if (same && (!marked || beside.ContainsKey(part.Name + Part.Mark + part.Hash))) return false;
        part.Present = true;
        part.Foreign = !marked;
        return true;
    }

    async Task SendPart(Part part, Action<long> sent, CancellationToken token)
    {
        await MakeFolder(part.Parent, token);
        var beside = await List(part.Parent, token) ?? [];
        if (!part.Folder)
        {
            foreach (var name in beside.Keys.Where(n => n.StartsWith(part.Name + Part.Mark, StringComparison.OrdinalIgnoreCase)))
                await Send($"DELE {part.Parent}/{name}", token, 250);
            await Upload(part.Files[0].From, part.Path, sent, token);
            await Upload(new MemoryStream(), part.Marker, _ => { }, token);
            return;
        }
        // What an earlier transfer of other content left behind.
        foreach (var (name, entry) in beside)
            if (entry.Folder && name.StartsWith(part.Name + Part.NextMark, StringComparison.OrdinalIgnoreCase) && $"{part.Parent}/{name}" != part.Next)
                await RemoveFolder($"{part.Parent}/{name}", token);
        await MakeFolder(part.Next, token);
        foreach (var group in part.Files.GroupBy(f => f.Name.LastIndexOf('/') is > 0 and var i ? f.Name[..i] : ""))
        {
            for (int i = 0; i >= 0 && group.Key.Length > 0;)
            {
                i = group.Key.IndexOf('/', i + 1);
                await MakeFolder($"{part.Next}/{(i > 0 ? group.Key[..i] : group.Key)}", token);
            }
            var there = await List(group.Key.Length > 0 ? $"{part.Next}/{group.Key}" : part.Next, token) ?? [];
            foreach (var (from, name) in group)
            {
                long size = new FileInfo(from).Length;
                // Whole files only: an upload in progress has another name.
                if (there.TryGetValue(name[(name.LastIndexOf('/') + 1)..], out var entry) && !entry.Folder && entry.Size == size) sent(size);
                else await Upload(from, $"{part.Next}/{name}", sent, token, true);
            }
        }
        await Upload(new MemoryStream(), $"{part.Next}/{Part.Mark}{part.Hash}", _ => { }, token, true);
        token.ThrowIfCancellationRequested();
        // From here to the end without Cancel: the console must not be left without the folder.
        var old = part.Path + ".old";
        var previous = part.Foreign ? old : part.Path + ".previous";
        if (part.Present)
        {
            await RemoveFolder(previous, default);
            await Rename(part.Path, previous, default);
        }
        try { await Rename(part.Next, part.Path, default); }
        catch when (part.Present)
        {
            await Rename(previous, part.Path, default);
            throw;
        }
        // The launcher's own older version goes; anything else stays as .old, like in the Builder.
        if (part.Present && !part.Foreign) await RemoveFolder(previous, default);
    }

    // The images in the game's folder on the console, by path. It starts the first .iso it finds,
    // whatever its name (platform/3ds/main.cpp, find_iso), so there should be one.
    async Task<List<(string Path, long Size)>> Images(CancellationToken token) =>
        [.. (await List("/" + Product.SdGameFolder, token) ?? []).Where(f => !f.Value.Folder && !f.Key.StartsWith("._") &&
            f.Key.EndsWith(Product.IsoExtension, StringComparison.OrdinalIgnoreCase)).Select(f => ($"/{Product.SdGameFolder}/{f.Key}", f.Value.Size))];

    // The homebrew always, the image only when the console does not have it: ftpd reports a
    // file's size but cannot set its time, so the size decides, under any name. The mod layers and textures of the
    // chosen card or folder go along when the console has others: a translation is half in them.
    internal static async Task SendGame(Settings s, bool replace, Action<double> report, CancellationToken token)
    {
        if (!s.HasGame) throw new IOException(T("NeedBuild"));
        using var ftp = await Connect(s.Console, token);
        foreach (var folder in new[] { "/" + Product.SdGameFolder, $"/{Product.SdGameFolder}/mods", "/" + Product.SdHomebrewFolder })
            await ftp.Reconcile(folder, token);
        var images = await ftp.Images(token);
        bool sendImage = false;
        var image = $"/{Product.SdGameFolder}/{Path.GetFileName(s.Iso)}";
        if (s.KeepImage || s.Iso.Length == 0)
        {
            if (images.Count == 0) throw new IOException(T("NoConsoleImage"));
        }
        else
        {
            if (!Path.IsPathFullyQualified(s.Iso) || !File.Exists(s.Iso)) throw new IOException(T("NeedIso"));
            long size = new FileInfo(s.Iso).Length;
            sendImage = images.All(i => i.Size != size);
            // Another image: it is replaced where it is, a second one beside it might not be the one that starts.
            if (sendImage && images.Count > 0)
            {
                if (images.All(i => !i.Path.Equals(image, StringComparison.OrdinalIgnoreCase))) image = images[0].Path;
                if (!replace) throw new IOException(T("OtherImage", image));
            }
        }
        // Everything is checked before anything is sent.
        var parts = new List<Part>();
        if (Path.IsPathFullyQualified(s.Sd))
            foreach (var name in Installed.Parts)
                if (await Task.Run(() => Part.Read(s.Sd, name, token), token) is { } part && await ftp.Needs(part, token))
                    parts.Add(part.Foreign && !replace ? throw new IOException(T("Conflict", part.Path)) : part);
        long total = Math.Max(1, new FileInfo(s.Game).Length + (sendImage ? new FileInfo(s.Iso).Length : 0)
            + parts.Sum(p => p.Files.Sum(f => new FileInfo(f.From).Length))), done = 0;
        void Sent(long bytes) => report((double)(done += bytes) / total);
        foreach (var folder in new[] { Product.SdGameFolder, Product.SdHomebrewFolder }) await ftp.MakeFolder("/" + folder, token);
        if (sendImage) await ftp.Upload(s.Iso, image, Sent, token);
        foreach (var part in parts) await ftp.SendPart(part, Sent, token);
        await ftp.Upload(s.Game, $"/{Product.SdHomebrewFolder}/{Product.Homebrew}", Sent, token);
    }
}
