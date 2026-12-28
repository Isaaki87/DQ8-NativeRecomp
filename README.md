# Dragon Quest VIII Native Recomp

[Español](LEEME.md) · Version 0.0.1, **experimental**

An unofficial Windows port of Dragon Quest VIII, made on your own PC from your own disc by static recompilation.

**[Download v0.0.1](https://github.com/Isaaki87/DragonQuestVIII-NativeRecomp/releases/tag/v0.0.1)** · [Report a problem](https://github.com/Isaaki87/DragonQuestVIII-NativeRecomp/issues/new/choose)

> **Experimental.** This version did not pass the project's own final certification: a full installation from the final package has not been seen to finish, and only one PC has been measured. Expect faults.

## Adventure Launcher

| | |
|---|---|
| ![Main menu](docs/img/launcher-menu.jpg) | ![Graphics options](docs/img/launcher-graphics.jpg) |
| ![Recompiling](docs/img/launcher-recompile.jpg) | ![Cutscene options](docs/img/launcher-cutscenes.jpg) |

## Legal notice

This is an independent, unofficial fan project. It is not affiliated with or endorsed by Square Enix. Dragon Quest and its original elements belong to their respective owners.

**It does not include the game**, or any part of it: no disc image, translated code, music, textures or videos. You need your own legitimate copy of the European PAL edition for PlayStation 2. The project does not help you obtain one and does not support piracy. Neither your disc image nor any data about it leaves your PC.

The logo, map and icon shown by the launcher in the release package and in the screenshots are not the project's work. They belong to their respective owners, are used without their endorsement, and are **not** covered by the project's licence. They are not in this repository's source code. If you hold the rights and want them removed, open an issue.

Do not share the `aventura`, `cinematicas` or `partidas` folders: they contain material made from your disc.

## What you need

- The **European PAL edition, SLES-53974**, as an ISO file. No other edition works.
- Windows 10 or 11, 64-bit, with an x86-64 processor.
- A graphics card with Direct3D 11, Direct3D 12 or Vulkan.
- About 1.5 GB free. Restored cutscenes need more.

It has only been measured on one PC: Ryzen 7 5700X3D, RTX 4080 SUPER, Windows 11. Minimum requirements are not known.

## Install and play

1. Download the ZIP from [Releases](https://github.com/Isaaki87/DragonQuestVIII-NativeRecomp/releases) and, if you like, check it against its `.sha256` file: `Get-FileHash file.zip` in PowerShell.
2. Unzip everything into a folder where you can write, not `Program Files`.
3. Open `DQ8 Native Recomp.exe`. The program is not signed, so Windows may warn you.
4. Accept the notice and choose your ISO, or copy it to the `ISO` folder first. It is read in place, never copied or changed.
5. Choose **Recompile Game**. It takes a few minutes and is only needed once. You can cancel and resume.
6. Choose **New Adventure**.

The language is that of Windows, among the five of the disc: Spanish, English, French, German and Italian. Anything else starts in English. Change it in Options.

Start, or Esc, opens the pause menu. It works with a controller, keyboard or mouse.

## Features

| | |
|---|---|
| Original mode | Default. The pace and picture rate of the PAL console |
| Enhanced Mode | Up to 30, 40, 50 or 60 pictures per second over the same simulation. If the PC cannot keep up, pictures drop; speed and sound do not |
| Graphics | Direct3D 12, Vulkan or Direct3D 11; bilinear, Lanczos or FSR 1; internal resolution x1 or x2; 4:3 or 16:9 |
| Sound | EchoAudio, through the Windows default device |
| Adventure Save | Quick saves, besides the church saves. An update may invalidate quick saves; church saves remain valid |
| ZING | Optional. Restores the cutscenes on your PC with AI models, at 720p, 1080p or 4K. Slow, and needs a capable graphics card |
| Kazing Text | The game's lettering at output resolution, with the Charis SIL font |
| WHACK | Value editor and cheats. Always off when you start or load |

## Known limitations

- A full installation from the final package has not been verified from start to finish.
- Not certified against a real PlayStation 2. Picture and sound may differ from the console.
- Tested mainly up to Farebury. The open world, casino, shops and later areas have not been checked.
- Not tested on a clean Windows without development tools. If recompiling fails, please report it.
- Not tested on the ROG Ally X, older hardware, AMD or Intel graphics cards, or Windows N.
- Direct3D 11 at x2 shows a dark edge on the left and thicker outlines. Use Direct3D 12 or Vulkan.
- French, German and Italian menus have not been reviewed by native speakers.
- When it starts, the launcher asks GitHub whether there is a newer version. It sends nothing about you or your disc, and downloads nothing without your permission. Installing an update from GitHub has not been tested yet, because there is no later version.

Keep church saves as your main saves, and back up the `partidas` folder.

## Reporting a problem

Open an [issue](https://github.com/Isaaki87/DragonQuestVIII-NativeRecomp/issues/new/choose). Say what you were doing and where, your language, mode and graphics option, and what **Options, System, Information** shows. If recompiling failed, add `config/recompilacion.log`; check it first, as it contains folder names from your PC. **Never attach** the ISO, saves with quick-save files (`.alcsave`), `aventura` or `cinematicas`.

## Licence

Own code: [Apache-2.0](LICENSE), without the logo, map and icon mentioned above. Components and credits: [NOTICE](NOTICE). DirectML and the Visual C++ runtime are Microsoft software under their own terms. Changes: [CHANGELOG](CHANGELOG.md).
