global using static P3P3DS.Launcher.Strings;
using System.Resources;

namespace P3P3DS.Launcher;

internal static class Strings
{
    private static readonly ResourceManager Resources = new(typeof(Strings).Namespace + ".Texts", typeof(Strings).Assembly);

    internal static string T(string key, params object?[] values)
    {
        var text = Resources.GetString(key) ?? throw new MissingManifestResourceException(key);
        return values.Length == 0 ? text : string.Format(text, values);
    }

    // The texts of one translation only, without falling back to the neutral ones.
    internal static Dictionary<string, string> Keys(System.Globalization.CultureInfo culture)
    {
        var set = Resources.GetResourceSet(culture, true, false)
            ?? Resources.GetResourceSet(System.Globalization.CultureInfo.InvariantCulture, true, false)!;
        return set.Cast<System.Collections.DictionaryEntry>().ToDictionary(e => (string)e.Key, e => (string)e.Value!);
    }
}
