using System.Net;
using System.Net.Sockets;
using System.Text;

// Answers like ftpd on the 3DS (github.com/mtheall/ftpd, source/ftpSession.cpp): the replies, the
// refusal to rename over a file, and the connection closed when a command comes during a transfer.
internal sealed class FakeFtpd : IDisposable
{
    readonly TcpListener listener = new(IPAddress.Loopback, 0);
    readonly Dictionary<string, int> uploads = [];
    internal readonly Dictionary<string, byte[]> Files = [];
    internal readonly HashSet<string> Folders = [];
    internal int Lose;
    internal bool Password, Interrupted;

    internal FakeFtpd()
    {
        listener.Start();
        Address = listener.LocalEndpoint.ToString()!;
        _ = Task.Run(async () =>
        {
            try { while (true) using (var client = await listener.AcceptTcpClientAsync()) await Serve(client); }
            catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { }
        });
    }

    internal string Address { get; }
    internal string Text(string path) => Encoding.UTF8.GetString(Files[path]);
    internal int Uploads(string path) => uploads.GetValueOrDefault(path);
    public void Dispose() => listener.Dispose();

    async Task Serve(TcpClient client)
    {
        using var reader = new StreamReader(client.GetStream(), Encoding.UTF8);
        using var writer = new StreamWriter(client.GetStream(), new UTF8Encoding(false)) { NewLine = "\r\n", AutoFlush = true };
        TcpListener? passive = null;
        string rename = "";
        try
        {
            await writer.WriteLineAsync("220 Hello!");
            while (await reader.ReadLineAsync() is { } line)
            {
                var (verb, path) = line.IndexOf(' ') is > 0 and var i ? (line[..i], line[(i + 1)..]) : (line, "");
                switch (verb)
                {
                    case "USER": await writer.WriteLineAsync(Password ? "331 Need password" : "230 OK"); break;
                    case "TYPE": await writer.WriteLineAsync("200 OK"); break;
                    case "MKD": await writer.WriteLineAsync(Folders.Add(path) ? $"257 \"{path}\" directory created" : "550 File exists"); break;
                    case "SIZE": await writer.WriteLineAsync(Files.TryGetValue(path, out var f) ? $"213 {f.Length}" : "550 No such file or directory"); break;
                    case "DELE": await writer.WriteLineAsync(Files.Remove(path) ? "250 OK" : "550 No such file or directory"); break;
                    case "RNFR":
                        rename = path;
                        await writer.WriteLineAsync(Files.ContainsKey(path) ? "350 OK" : "450 No such file or directory");
                        break;
                    case "RNTO":
                        if (Files.ContainsKey(path)) { await writer.WriteLineAsync("550 File exists"); break; }
                        Files.Remove(rename, out var moved);
                        Files[path] = moved!;
                        uploads[path] = Uploads(path) + 1;
                        await writer.WriteLineAsync("250 OK");
                        break;
                    case "PASV":
                        passive?.Dispose();
                        passive = new(IPAddress.Loopback, 0);
                        passive.Start(1);
                        int port = ((IPEndPoint)passive.LocalEndpoint).Port;
                        await writer.WriteLineAsync($"227 Entering Passive Mode (127,0,0,1,{port >> 8},{port & 255}).");
                        break;
                    case "STOR":
                        using (var data = await passive!.AcceptTcpClientAsync())
                        {
                            await writer.WriteLineAsync("150 Ready");
                            var content = new MemoryStream();
                            await data.GetStream().CopyToAsync(content);
                            if (client.Available > 0) { Interrupted = true; await writer.WriteLineAsync("503 Invalid command during transfer"); return; }
                            Files[path] = content.ToArray()[..Math.Max(0, (int)content.Length - Lose)];
                            await writer.WriteLineAsync("226 OK");
                        }
                        break;
                    default: await writer.WriteLineAsync("502 Invalid command"); break;
                }
            }
        }
        catch (IOException) { }
        finally { passive?.Dispose(); }
    }
}
