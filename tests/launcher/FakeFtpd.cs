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
    // Closes the connection at this many uploads from now (0: never), as when the console sleeps.
    internal int BreakAfter;
    internal int Stored { get; private set; }
    internal bool Password, Interrupted;
    internal Action<string>? Renamed;
    // Commands that are refused, that end the connection before anything happens, and renames that
    // happen but whose reply is lost with the connection (#299).
    internal Func<string, bool>? Refuse, Cut, LoseReply;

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
    internal List<string> Under(string folder) => [.. Files.Keys.Where(f => f.StartsWith(folder + "/")).Order(StringComparer.Ordinal)];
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
                if (Cut?.Invoke(line) == true) return;
                if (Refuse?.Invoke(line) == true) { await writer.WriteLineAsync("550 Refused"); continue; }
                switch (verb)
                {
                    case "USER": await writer.WriteLineAsync(Password ? "331 Need password" : "230 OK"); break;
                    case "TYPE": await writer.WriteLineAsync("200 OK"); break;
                    case "RMD":
                        bool gone = Folders.Contains(path) && !Files.Keys.Concat(Folders).Any(f => f.StartsWith(path + "/")) && Folders.Remove(path);
                        await writer.WriteLineAsync(gone ? "250 OK" : "550 Directory not empty");
                        break;
                    case "MLSD":
                        if (!Folders.Contains(path)) { await writer.WriteLineAsync("550 No such file or directory"); break; }
                        using (var data = await passive!.AcceptTcpClientAsync())
                        {
                            await writer.WriteLineAsync("150 Ready");
                            string Name(string f) => f[(path.Length + 1)..];
                            var inside = Files.Where(f => f.Key.StartsWith(path + "/") && !Name(f.Key).Contains('/')).Select(f => $"Type=file;Size={f.Value.Length};Modify=20261225000000;Perm=adfrw; {Name(f.Key)}\r\n")
                                .Concat(Folders.Where(f => f.StartsWith(path + "/") && !Name(f).Contains('/')).Select(f => $"Type=dir;Modify=20261225000000;Perm=cdeflmp; {Name(f)}\r\n"));
                            await data.GetStream().WriteAsync(Encoding.UTF8.GetBytes($"Type=cdir;Modify=20261225000000;Perm=cdeflmp; {path}\r\n" + string.Concat(inside)));
                        }
                        await writer.WriteLineAsync("226 OK");
                        break;
                    case "MKD": await writer.WriteLineAsync(Path.GetDirectoryName(path)!.Replace('\\', '/') is var up && up != "/" && !Folders.Contains(up) ? "550 No such file or directory" : Folders.Add(path) ? $"257 \"{path}\" directory created" : "550 File exists"); break;
                    case "SIZE": await writer.WriteLineAsync(Files.TryGetValue(path, out var f) ? $"213 {f.Length}" : "550 No such file or directory"); break;
                    case "DELE":
                        bool deleted = Files.Remove(path);
                        await writer.WriteLineAsync(deleted ? "250 OK" : "550 No such file or directory");
                        break;
                    case "RNFR":
                        rename = path;
                        await writer.WriteLineAsync(Files.ContainsKey(path) || Folders.Contains(path) ? "350 OK" : "450 No such file or directory");
                        break;
                    case "RNTO":
                        if (Folders.Contains(rename))
                        {
                            if (Files.ContainsKey(path) || Folders.Contains(path)) { await writer.WriteLineAsync("550 File exists"); break; }
                            foreach (var d in Folders.Where(d => d == rename || d.StartsWith(rename + "/")).ToList()) { Folders.Remove(d); Folders.Add(path + d[rename.Length..]); }
                            foreach (var file in Under(rename)) { Files.Remove(file, out var bytes); Files[path + file[rename.Length..]] = bytes!; }
                            await writer.WriteLineAsync("250 OK");
                            break;
                        }
                        if (Files.ContainsKey(path)) { await writer.WriteLineAsync("550 File exists"); break; }
                        Files.Remove(rename, out var moved);
                        Files[path] = moved!;
                        if (rename.EndsWith(".partial")) uploads[path] = Uploads(path) + 1;
                        Renamed?.Invoke(path);
                        if (LoseReply?.Invoke(line) == true) return;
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
                            if (BreakAfter > 0 && --BreakAfter == 0) return;
                            var content = new MemoryStream();
                            await data.GetStream().CopyToAsync(content);
                            if (client.Available > 0) { Interrupted = true; await writer.WriteLineAsync("503 Invalid command during transfer"); return; }
                            Files[path] = content.ToArray()[..Math.Max(0, (int)content.Length - Lose)];
                            Stored++;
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
