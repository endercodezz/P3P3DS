# P3P3DS — Release Notes

One section per version, newest first. `release.yml` publishes the section of the tagged version and the launcher shows it as *What's new*, so write for players and use full links.

## 0.5.1

For players of the Spanish translation. The game itself is the same as in 0.5.0: if you play in English or Russian, you do not need to build again.

### New
- Build from the Spanish translation by HxCannon, version 1.4, DUB or UNDUB (Japanese voices). It is a complete ISO: choose it as the game image and leave **Game language** at the original ([#321](https://github.com/endercodezz/P3P3DS/issues/321))
- The launcher is in Spanish too ([#324](https://github.com/endercodezz/P3P3DS/issues/324)). If a text sounds wrong, please write there
- **Settings** has an **About** tab with the author, the licence and the source code ([#327](https://github.com/endercodezz/P3P3DS/issues/327))

### Fixed
- Sending over Wi-Fi keeps the old file on the console until the new one is in place, also when the connection drops ([#299](https://github.com/endercodezz/P3P3DS/issues/299))
- A texture pack is no longer refused because of one bad line in `textures.ini`: the line is skipped and named. Files with accents saved in an old encoding are read too ([#321](https://github.com/endercodezz/P3P3DS/issues/321))
- The macOS package no longer contains debug data ([#295](https://github.com/endercodezz/P3P3DS/issues/295))

### Good to know
- The Spanish DUB version was played in the Azahar emulator through the first battle, and both versions start on the PC. Neither was tried on a console yet.
- The Spanish HD texture pack was not tested. If it does not install, please send the message from the launcher's log to [#321](https://github.com/endercodezz/P3P3DS/issues/321).

## 0.5.0

**P3P3DS Launcher (beta)** replaces the Builder's window on Windows, Linux and macOS. It makes `p3p3ds.3dsx` from your own *Persona 3 Portable* (`ULUS-10512`) ISO; nothing from the game is in the download. You still need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with its 3DS Development component.

### Coming from the Builder
The Builder (0.4.1 and older) does not update itself, and its notice "Builder 0.5.0 is available" means this launcher. Download and install it once from the table above, choose your ISO and build again; from then on the launcher updates itself. Saves on the SD card stay where they are.

### New
- Pages for building, mods, saves, updates, the log and settings, in English and Russian. Every action is in the bar at the bottom of its page, in sight at any window size ([#289](https://github.com/endercodezz/P3P3DS/issues/289))
- Choose the game language: build with a fan translation, so far Russian 0.8.3 ([#180](https://github.com/endercodezz/P3P3DS/issues/180))
- Changing the language, and many launcher updates, rebuild the game in seconds instead of minutes ([#47](https://github.com/endercodezz/P3P3DS/issues/47))
- The launcher updates itself from these releases
- Send the game to the console over Wi-Fi with [ftpd](https://github.com/mtheall/ftpd) (experimental)
- Copy or send a `.3dsx` you built earlier ([#291](https://github.com/endercodezz/P3P3DS/issues/291))
- See what mods and texture packs are on the SD card, change the order of the mods, and remove them ([#274](https://github.com/endercodezz/P3P3DS/issues/274))
- Any task can be cancelled; the log can be read while it runs
- The SD card is checked before the build, and an identical ISO is not copied again, whatever its name on the card
- Damaged texture packs are refused with a list of what is wrong ([#250](https://github.com/endercodezz/P3P3DS/pull/250))

### Game
- Mods are loaded by P3P3DS's own code; the external patch list is gone ([#231](https://github.com/endercodezz/P3P3DS/issues/231))
- CPU arithmetic closer to the PSP: `divu`, multiply-accumulate, `vdot` and rounding ([#12](https://github.com/endercodezz/P3P3DS/issues/12))
- Sine and cosine of the PSP's vector unit match the PSP bit for bit in the hardware test ([#257](https://github.com/endercodezz/P3P3DS/issues/257)); its reciprocals, roots and arcsine are much closer ([#264](https://github.com/endercodezz/P3P3DS/issues/264))
- Fixed a case in which the game could hang when a thread's callback was deleted ([#279](https://github.com/endercodezz/P3P3DS/issues/279))
- Saves: a delete that fails is reported to the game, and sizes count only real files ([#284](https://github.com/endercodezz/P3P3DS/issues/284))
- Texture packs no longer slow the game down with every new palette ([#287](https://github.com/endercodezz/P3P3DS/issues/287))
- More fixes in file reading, movie streams, graphics callbacks and texture memory ([#280](https://github.com/endercodezz/P3P3DS/issues/280), [#281](https://github.com/endercodezz/P3P3DS/issues/281), [#282](https://github.com/endercodezz/P3P3DS/issues/282), [#283](https://github.com/endercodezz/P3P3DS/issues/283), [#285](https://github.com/endercodezz/P3P3DS/issues/285), [#286](https://github.com/endercodezz/P3P3DS/issues/286))
- Loading the same PSP module twice keeps the first one working ([#99](https://github.com/endercodezz/P3P3DS/issues/99))

### Good to know
- The packages are not signed, so Windows and macOS ask before the first start.
- The opening movie is still skipped ([#19](https://github.com/endercodezz/P3P3DS/issues/19)), and deep floors of Tartarus can be slow ([#179](https://github.com/endercodezz/P3P3DS/issues/179)).
- P3P3DS is now under the GPL-3.0-or-later.

Thanks to everyone who contributed code and reports.
