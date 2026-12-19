using System.Net;
using System.Net.Sockets;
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
        return codes.Length == 0 || codes.Contains(code) ? code : throw new IOException(T("ConsoleError", reply));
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

    // Uploads under a temporary name, checks the size and only then takes the old file's place.
    internal async Task Upload(string source, string path, Action<long> sent, CancellationToken token)
    {
        var temp = path + ".partial";
        try
        {
            long size;
            await Send("PASV", token, 227);
            var match = Passive().Match(reply);
            if (!match.Success) throw new IOException(T("ConsoleError", reply));
            using (var data = new TcpClient())
            {
                // The console's own address, not the one in the reply.
                int port = (byte.Parse(match.Groups[1].Value) << 8) | byte.Parse(match.Groups[2].Value);
                await Timed(t => data.ConnectAsync(server, port, t).AsTask(), token);
                await Send("STOR " + temp, token, 125, 150);
                transferring = true;
                await using var file = File.OpenRead(source);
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
            // The 3DS does not rename over an existing file.
            if (await Size(path, token) != null) await Send("DELE " + path, token, 250);
            await Send("RNFR " + temp, token, 350);
            await Send("RNTO " + path, token, 250);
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

    // The homebrew always, the image only when the console does not have it: ftpd reports a
    // file's size but cannot set its time, so the size decides.
    internal static async Task SendGame(Settings s, bool replace, Action<double> report, CancellationToken token)
    {
        if (!Path.IsPathFullyQualified(s.Iso) || !File.Exists(s.Iso)) throw new IOException(T("NeedIso"));
        if (!Path.IsPathFullyQualified(s.Target) || !File.Exists(s.Target)) throw new IOException(T("NeedBuild"));
        using var ftp = await Connect(s.Console, token);
        var image = $"/{Product.SdGameFolder}/{Path.GetFileName(s.Iso)}";
        var files = new List<(string From, string To)> { (s.Target, $"/{Product.SdHomebrewFolder}/{Product.Homebrew}") };
        if (await ftp.Size(image, token) is not { } there) files.Insert(0, (s.Iso, image));
        else if (there != new FileInfo(s.Iso).Length)
            files.Insert(0, replace ? (s.Iso, image) : throw new IOException(T("Conflict", image)));
        long total = Math.Max(1, files.Sum(f => new FileInfo(f.From).Length)), done = 0;
        foreach (var folder in new[] { Product.SdGameFolder, Product.SdHomebrewFolder }) await ftp.MakeFolder("/" + folder, token);
        foreach (var (from, to) in files)
            await ftp.Upload(from, to, read => report((double)(done += read) / total), token);
    }
}
