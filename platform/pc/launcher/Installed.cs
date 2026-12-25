namespace P3P3DS.Launcher;

// What the game loads from the SD card besides its ISO: the mod layers of
// profiles/p3p/config/mod_support.hpp and the texture pack. Only these fixed names are ever
// looked at or deleted.
internal sealed record Installed(string Part, string Path, string Name, int Files, long Bytes)
{
    internal static readonly string[] Parts =
        ["mods/bind", "mods/mod.cpk", "mods/mod1.cpk", "mods/mod2.cpk", "mods/mod3.cpk", "textures"];

    static string Locate(string sd, string part)
    {
        if (!System.IO.Path.IsPathFullyQualified(sd) || !Parts.Contains(part)) throw new ArgumentException(T("NeedCard"));
        return System.IO.Path.GetFullPath(System.IO.Path.Combine(sd, Product.SdGameFolder, part));
    }

    // The source's name, written next to the installed folder: the folder itself does not tell.
    static string Label(string path) => path + ".name";

    internal static List<Installed> Read(string sd, CancellationToken token)
    {
        var found = new List<Installed>();
        if (!System.IO.Path.IsPathFullyQualified(sd)) return found;
        foreach (var part in Parts)
        {
            var path = Locate(sd, part);
            int files = 0;
            long bytes = 0;
            if (part.EndsWith(".cpk"))
            {
                if (!File.Exists(path)) continue;
                (files, bytes) = (1, new FileInfo(path).Length);
            }
            else
            {
                if (!Directory.Exists(path)) continue;
                foreach (var file in new DirectoryInfo(path).EnumerateFiles("*", SearchOption.AllDirectories))
                {
                    token.ThrowIfCancellationRequested();
                    files++;
                    bytes += file.Length;
                }
                if (files == 0) continue;
            }
            found.Add(new(part, path, ReadName(path), files, bytes));
        }
        return found;
    }

    // One package of mods/bind, as the Builder keeps it (mod_tools.hpp).
    internal static Installed Package(string sd, ModPackage package, CancellationToken token)
    {
        if (package.Id.Length == 0 || !package.Id.All(char.IsAsciiHexDigit)) throw new InvalidDataException(T("BadEvent"));
        var path = System.IO.Path.Combine(System.IO.Path.GetDirectoryName(Locate(sd, "mods/bind"))!, "packages", package.Id);
        int files = 0;
        long bytes = 0;
        foreach (var file in new DirectoryInfo(path).EnumerateFiles("*", SearchOption.AllDirectories))
        {
            token.ThrowIfCancellationRequested();
            files++;
            bytes += file.Length;
        }
        return new("mods/bind", path, package.Name, files, bytes);
    }

    static string ReadName(string path)
    {
        var label = new FileInfo(Label(path));
        if (!label.Exists || label.Length > 1024) return "";
        // Something else was put there since (FAT keeps times to 2 s): the name is not its own.
        if (Directory.GetLastWriteTimeUtc(path) > label.LastWriteTimeUtc.AddSeconds(2)) return "";
        return new string([.. File.ReadAllText(label.FullName).Trim().Where(c => !char.IsControl(c))]);
    }

    // The Builder leaves this file in the game files of a translation (mod_tools.cpp).
    internal static bool HasTranslation(string sd) => System.IO.Path.IsPathFullyQualified(sd) &&
        File.Exists(System.IO.Path.Combine(Locate(sd, "mods/bind"), "translation.txt"));

    // After an install: remembers what the folder was made from.
    internal static void Remember(string sd, string part, string source) =>
        File.WriteAllText(Label(Locate(sd, part)), System.IO.Path.GetFileName(System.IO.Path.TrimEndingDirectorySeparator(source)));

    internal static void Remove(string sd, string part)
    {
        var path = Locate(sd, part);
        if (part.EndsWith(".cpk")) File.Delete(path);
        else if (Directory.Exists(path)) Directory.Delete(path, true);
        File.Delete(Label(path));
        // The files of the packages that mods/bind was made of.
        if (part == "mods/bind" && System.IO.Path.Combine(System.IO.Path.GetDirectoryName(path)!, "packages") is var packages && Directory.Exists(packages))
            Directory.Delete(packages, true);
    }
}
