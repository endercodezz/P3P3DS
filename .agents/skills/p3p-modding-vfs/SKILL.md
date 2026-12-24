---
name: p3p-modding-vfs
description: Guide Persona 3 Portable asset extraction, CriWare CPK parsing, Atlus script/message patching, runtime mod loading, and fan-translation integration (for example the Russian translation).
---

# P3P mods and the VFS

Use when changing the VFS or the mod chain, integrating a mod or a fan translation, handling Atlus formats (CPK, PAC/BIN, BMD, BF, GIM, TM2, SPR), or applying EBOOT patches and script hooks.

## 1. Classify every mod by mechanism

Do not assume a mod only replaces files. Identify which of these it uses:
1. loose file override (`.bin`, `.tm2`, `.gim`, `.bmd`);
2. CPK archive (`mod.cpk`, `mod1.cpk`);
3. event script hook (compiled `.bf`, e.g. `p3p/Persona-3-Portable-Mod-Menu/hook/`);
4. dialogue patch (`.bmd` message tables);
5. font and glyph patch (font textures, character tables);
6. EBOOT patch (for example an xdelta).

## 2. The mod chain

The P3P3DS profile (`profiles/p3p/config/mod_support.hpp`) registers existing layers with the guest binder in this order. Run CTest `p3p_mod_support` with a local ISO and p3p-cpk to verify actual reads. `<root>` is `sdmc:/p3p3ds` on the 3DS, and `<root>/mods/` is the PSP's `ms0:/PSP/P3P/` (PC runner: `--mods <dir>`).

1. `<root>/mods/bind/<relative path>` (loose files);
2. `<root>/mods/mod.cpk`;
3. `<root>/mods/mod1.cpk` ... `mod3.cpk`, in order;
4. `disc0:/PSP_GAME/USRDIR/umd0.cpk`, `umd1.cpk` (ULUS-10512 has no `data.cpk`, `docs/VERIFICATION.md`); otherwise `SCE_ERROR_ERRNO_FILE_NOT_FOUND` (`0x80010002`, `core/include/p3p3ds/hle/iofilemgr.hpp`).

Path mapping lives in `profiles/p3p/config/mod_paths.hpp` and the VFS; never hardcode host or `sdmc:` paths in generic VFS code.

## 3. Tools

- `tools/cpk` (`p3p-cpk`, [README](../../../tools/cpk/README.md)): list and extract CPKs from the ISO or a `mod.cpk`, `diff` a mod against the game, `bind` an Aemulus package into a `bind/` folder, `patch` an EBOOT xdelta, `check-trace` an `--io-trace`.
- `tools/texpack` (`p3p-texpack`, [README](../../../tools/texpack/README.md)): PPSSPP texture packs to the 3DS pack format.
- Other projects' tools (links in `docs/REPOSITORIES.md`): `tools/CriFsV2Lib`, `tools/CriPakTools` (CPK), `tools/AtlusFileSystemLibrary` (PAC, BIN, GIM, TMX), `tools/Atlus-Script-Tools` (`.flow`/`.msg` to `.bf`/`.bmd`), `tools/Amicitia` (asset viewer).

## 4. Fan translation checklist

- Packaging: `mod.cpk`, loose files, or a mod-manager package (`p3p-cpk diff` shows which).
- Font: how glyphs are mapped (a changed 1-byte table such as CP1251, or a custom Atlus glyph layout).
- Dialogue: `.bmd` files load without truncation or parse errors.
- EBOOT: text-width or spacing patches go to `profiles/p3p/config/`, never into the runtime (AGENTS.md section 9).

Report a mod as:

```text
Mod Name:       <name>
Target Files:   <files or archives>
Type:           [Asset Override | Script Hook | Font Replacement | EBOOT Patch]
VFS Layer:      <bind/ | mod.cpk | memory patch>
Status:         [VERIFIED | UNVERIFIED]
```
