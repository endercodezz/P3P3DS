global using static P3P3DS.Launcher.Strings;
using System.Globalization;
using System.Resources;

namespace P3P3DS.Launcher;

internal static class Strings
{
    private static readonly ResourceManager Resources = new(typeof(Strings).Namespace + ".Texts", typeof(Strings).Assembly);

    static readonly CultureInfo SystemCulture = CultureInfo.CurrentUICulture;

    // "" follows the system language; otherwise a culture name such as "ru".
    internal static void Use(string language)
    {
        CultureInfo culture;
        try { culture = language.Length == 0 ? SystemCulture : CultureInfo.GetCultureInfo(language); }
        catch (CultureNotFoundException) { culture = SystemCulture; }
        CultureInfo.CurrentUICulture = CultureInfo.DefaultThreadCurrentUICulture = culture;
    }

    // The neutral English texts plus every translation shipped next to the launcher, so adding
    // a Texts.<culture>.resx is enough to offer a language: no list to keep in step.
    internal static IReadOnlyList<CultureInfo> Languages()
    {
        var name = typeof(Strings).Assembly.GetName().Name + ".resources.dll";
        var found = new List<CultureInfo> { CultureInfo.GetCultureInfo("en") };
        foreach (var folder in Directory.Exists(AppContext.BaseDirectory) ? Directory.EnumerateDirectories(AppContext.BaseDirectory) : [])
        {
            if (!File.Exists(Path.Combine(folder, name))) continue;
            try { found.Add(CultureInfo.GetCultureInfo(Path.GetFileName(folder))); }
            catch (CultureNotFoundException) { }
        }
        return [.. found.DistinctBy(c => c.Name).OrderBy(c => c.Name, StringComparer.Ordinal)];
    }

    // A language's own name, capitalised: "English", "Русский".
    internal static string Native(CultureInfo culture) =>
        culture.NativeName.Length == 0 ? culture.Name : char.ToUpper(culture.NativeName[0], culture) + culture.NativeName[1..];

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
