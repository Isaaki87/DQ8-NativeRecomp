# DQ8 Native Recomp

**English** · [Español](README.es.md)

*Dragon Quest VIII for PlayStation 2, European PAL edition, statically recompiled to run natively on your PC.*

**[Download v0.0.1](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/tag/v0.0.1)** · [Install](#installation) · [Limitations](#status-and-limitations) · [Report a problem](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

> **Experimental.** Version 0.0.1 did not pass the project's own final certification: a full installation from the final package has not been seen to finish, and only one PC has been measured. Expect faults.
>
> **The game is not included.** You need your own legitimate copy of the European PAL edition, SLES-53974.

![Main menu of Adventure Launcher](docs/img/launcher-menu.jpg)

## Contents

- [What is DQ8 Native Recomp?](#what-is-dq8-native-recomp)
- [The European PAL edition](#the-european-pal-edition)
- [Original Mode and Enhanced Mode](#original-mode-and-enhanced-mode)
- [The technologies of Operation Alchemy](#the-technologies-of-operation-alchemy)
- [Gallery](#gallery)
- [Philosophy](#philosophy)
- [Requirements](#requirements) · [Installation](#installation) · [Status and limitations](#status-and-limitations)
- [Reporting a problem](#reporting-a-problem)
- [Credits and legal notice](#credits-and-legal-notice)

## What is DQ8 Native Recomp?

An independent fan project that turns the PlayStation 2 version of Dragon Quest VIII into a native Windows program, by **static recompilation**. Its development is known internally as *Operation Alchemy*.

The game was compiled for the processors of the PlayStation 2. A PC cannot run that code directly. This project reads the program on your disc, translates it to C++, and compiles that C++ for your own processor. The result runs on a **specialised runtime** that takes the place of the console around it: memory, transfers, timing, graphics, sound, disc and controllers.

```mermaid
flowchart TB
    A["Your PAL disc image<br>(read in place)"] --> B["Translators<br>EE and VU1 to C++"]
    B --> C["Clang<br>on your PC"]
    C --> D["Native library<br>for your processor"]
    D --> E["The game"]
    F["Runtime, AlchemyGS,<br>EchoAudio"] --> E
```

**The game's code is produced on your PC and stays there.** Neither this repository nor the download contains it.

### What is recompiled, and what is not

| Part of the console | How it runs here |
|---|---|
| **EE**, the main processor | Native. 667,783 instructions of the main program and 111,986 of its five overlays are translated ahead of time. One start-up routine, which the game copies elsewhere in memory, is interpreted |
| **VU0**, as part of EE code (*macro mode*) | Native, inside the EE code |
| **VU0**, its own microprogram | Interpreted. It is a single small program of 112 instructions |
| **VU1**, geometry and lighting | Native. 119 programs are rebuilt from your disc. Any other falls back to the interpreter |
| **IOP**, the input and output processor | Interpreted. It runs the modules on the disc; the system libraries they call are rewritten in C++ |
| **System calls of the EE** | Rewritten in C++ (high-level emulation) |
| **GS**, graphics | Reproduced on your graphics card by AlchemyGS |
| **SPU2**, sound | Reproduced in software, then played by EchoAudio |

### How does it differ from emulation?

A general-purpose emulator reproduces a console and runs many games, translating or interpreting each one as it plays. Here the bulk of one specific game is translated **once, before playing**, and compiled with the full optimisation of a modern compiler. The surrounding runtime only has to serve this game.

The boundary is not absolute. As the table shows, some parts are still interpreted, and the hardware around the processors is reproduced as an emulator would. Before entering an overlay, the runtime checks that the code in memory is the code it translated; if it is not, it uses the interpreter.

In the project's tests, the native code and the interpreter reach exactly the same machine state. Both share their floating-point arithmetic, so this shows that the translation is consistent, **not** that it equals a real PlayStation 2.

## The European PAL edition

The project has been built specifically on the **European PAL edition, SLES-53974**. It is not an adaptation of work on the American one, and no other edition works.

- **Five languages on one disc:** Spanish, English, French, German and Italian.
- **Automatic language:** the launcher follows the language of Windows among those five, and uses English for any other. You can change it in Options.
- **The European experience, kept as it was:** its texts, its voices, its 4:3 and 16:9 pictures and its pace of 50 fields per second.

This is part of the project's identity. For many European players this disc *was* the game: the one that spoke their language. PAL editions are often treated as a slower variant to be replaced by the American one. Here the PAL edition is the reference, not an obstacle. Its timing is respected, and fluidity is added on top of it rather than by changing the game underneath.

![The same dialogue in French, Spanish, German and Italian](docs/img/kazing-languages.jpg)
*The same line in French, Spanish, German and Italian. Left, the original lettering; right, Kazing Text. Internal resolution x1.*

## Original Mode and Enhanced Mode

Both modes run **the same adventure**. What changes is how many pictures you see.

| | Original Mode (default) | Enhanced Mode (experimental) |
|---|---|---|
| Pictures | Those the game makes: 25 per second in 3D, 50 in its main menu | Up to a target of 30, 40, 50 or 60 per second |
| Simulation, combat, physics, scripts | PAL pace | The same |
| Sound | PAL pace | The same |
| If the PC cannot keep up | – | Pictures are dropped first, to protect speed and sound |

### Original Mode

It keeps the cadence and behaviour of the console, with a cleaner presentation. The game already draws full 512-line pictures and then blends them to soften the flicker of a television; the project shows the complete, **progressive** picture without that blend. Internal resolution, scaling and lettering can be improved without the simulation noticing.

### Enhanced Mode

It adds pictures between those of the game:

1. The game hands over the complete drawing list of each picture before it has to be shown.
2. Alchemy Cadence matches that list with the previous one: camera, objects and bones.
3. For each new instant, it works out their intermediate positions **before rendering**.
4. **The whole scene is drawn again**, with the game's own geometry, through VU1 and the graphics card.

So it is **not a speed-up**: the game still takes its decisions 25 or 50 times per second. And it is **not AI frame generation**: no pixels are blended and no neural network is involved. In four recorded scenes, memory, sound and disc reads were identical with and without it.

![Four consecutive pictures of a battle in Enhanced Mode](docs/img/enhanced-frames.jpg)
*Four consecutive pictures of one attack, in Enhanced Mode at 60.*

**Known limitations of Enhanced Mode**

- Menus, videos and loading screens keep their own rate.
- Text, numbers and new effects still change at 25 per second.
- Very fast movements follow straight lines between two pictures of the game. Quick blows in combat are its least faithful part.
- Two objects with the same geometry that cross very closely could swap for one picture. It has not been seen.
- It has been measured in four 3D scenes and the introduction, on one PC. The open world, large spells, shops and the casino have not been tested.

## The technologies of Operation Alchemy

### AlchemyGS Core

**The graphics engine.** It reproduces the Graphics Synthesizer, the graphics chip of the PlayStation 2, on a modern graphics card. It derives from IronGS, CoreGS and GT4Recomp, with extensive changes for this game.

- **DirectX 11, DirectX 12 and Vulkan**, with one core and one set of rules for the three.
- **Progressive** rendering.
- Internal resolution **x1 or x2**.
- At x1, graphics memory matches the project's reference exactly in the recorded test scenes, with the three interfaces. That reference has not been compared with a real console.

*For the player:* a consistent picture whichever interface you choose, and a moderate load. x2 is the maximum by design, because output quality is ZoomScaler's job.

### Alchemy Cadence

**Separate clocks for the game and the picture.** Simulation, sound, pictures and presentation each keep their own time, and information only flows from the simulation to the picture. It is the foundation of Enhanced Mode.

*For the player:* the display never sets the speed of the game. If a picture is not going to arrive on time, it is skipped.

### Multi-SIMD

**Code compiled for your processor.** The recompiled game can use one of three instruction sets, chosen by detecting your processor:

| Variant | Used when |
|---|---|
| **AVX2** | The processor and Windows support it |
| **SSE4.1** | AVX2 is not available |
| **SSE2** | The base of every 64-bit x86 processor |

The three give the same machine state in the project's tests. For that reason FMA instructions are **deliberately not used**: they round differently and would break that equality.

*For the player:* the design covers several generations of processors. That is not a promise of compatibility: older processors have not been tested, and all three variants performed almost the same on the test PC.

### ZoomScaler

**Internal resolution and output resolution, separated.** Multiplying the internal resolution is the expensive way to a sharp picture. ZoomScaler takes the modest internal picture and scales it carefully to the size of your screen, up to 4K, keeping its proportions.

- **Bilinear**, soft and light.
- **Lanczos**, the default.
- **FSR 1**, by AMD.

*For the player:* a good picture on a large screen without making the graphics card draw every pixel of the 3D scene at that size.

![Graphics options](docs/img/launcher-graphics.jpg)

### EchoAudio

**The original sound, with an independent output.** The runtime generates the game's 48,000 samples per second by the game's own clock. EchoAudio takes them to your sound card, whose clock is never exactly equal, and corrects the difference with a tiny resampling, under 0.1 % in practice.

- The game **never waits for the sound**.
- If sound runs short, it fades out and in instead of crackling. If the sound device disappears or changes, it is designed to open the new one; removing a device while playing has not been tested.

*For the player:* original music, voices and effects from your disc. The sound has been compared with the data on the disc, not with a recording of a console.

### ZING — Cinematic Restoration

**Optional restoration of the cutscenes, on your own PC, with artificial intelligence.** The disc stores its videos at 512 × 448. ZING rebuilds them at **720p, 1080p or 4K**, with their original rate or at up to **60 pictures per second**.

![A detail of the prologue, original and restored](docs/img/zing-comparison.jpg)
*Detail of the prologue inside the game. Left, original, captured at 720p and enlarged to match; right, ZING at 1080p. The subtitles are drawn by the game and are not restored.*

| Part | What it does |
|---|---|
| **Restoration** | The AnimeSR v2 model enlarges and cleans each picture. The average colour of the original is restored afterwards |
| **ZING Motion** | The RIFE 4.26 model creates the intermediate pictures for 60. Duration does not change, and nothing is interpolated across a change of shot |
| **ZING Eco** | Lets the graphics card rest between pictures: less power and heat, more time. The result is the same. It lowers power, not total energy |
| **ZING Adaptive Cache** | Prepares cutscenes while you play, in a separate process of the lowest priority. It steps aside if the game needs the PC |
| **ZING Portable Pack** | Exports what you have prepared to a personal file, for another device of yours |

- **Progressive and resumable.** Work is saved in blocks of two seconds, each one verified. You can stop at any time and continue later; what is missing is shown in its original form.
- **Prepare on a powerful PC, play elsewhere.** Playing restored cutscenes does not run any model, only video decoding. Importing a pack checks that it matches your own disc.
- **The game stays in charge.** Timing, sound, skipping and subtitles are the game's. ZING recognises each picture and replaces it; in any doubt, you see the original.

**No cutscenes are distributed, neither original nor restored.** Packs contain video of the game and are for personal use only.

*Worth knowing:* 1080p is the recommended option, since 4K adds little detail. In foliage with a lot of motion the improvement is small, and the model can turn leaves into strokes. The generator has been validated with four sequences, not with all 38 videos, and its speed only measured on an RTX 4080 SUPER.

### KAZING — HD Text Restoration

**The game's lettering, redrawn at the resolution of your screen, even at internal resolution x1.** The game draws each letter as a small rectangle cut from an image. AlchemyGS recognises those rectangles, sets them aside and draws them again after scaling, with the free font Charis SIL.

![Combat with original and HD text](docs/img/kazing-combat.jpg)
*Left, original; right, Kazing Text. Both at internal resolution x1.*

Only the shape of each letter changes. Words, positions, line breaks, colours, shadows, transparency and the pace at which text appears are the game's.

*Not covered:* labels that are images, such as HP and MP figures, damage numbers, some titles, and the subtitles and credits of the cutscenes. In any doubt, the original drawing returns. It is on by default and can be turned off.

### Adventure Launcher

**Everything in one window:** installation, recompilation, settings, saves, pause menu, cutscenes and updates, in the five languages of the disc, with controller, keyboard or mouse.

![Recompiling the game](docs/img/launcher-recompile.jpg)

**You do not install any development tools.** The package carries its own translators and compiler, and uses nothing else from your system. The launcher recognises your disc, explains what is wrong if it is another edition or is damaged, and recompiles the game. You can cancel and resume.

### Adventure Save

**Church saves and quick saves, together.** The game's own saves work as always. Adventure Save adds complete captures of the state of the adventure, made from the pause menu.

Its main rule is that **a quick save must never endanger a later church save**. If the memory card has changed since, the quick save is refused, not forced, and the launcher explains it and offers the church save.

*Worth knowing:* an update may invalidate quick saves. Church saves remain valid, so use them as your main ones.

### WHACK

**Optional cheats, built into the pause menu and off by default.** Gold, casino tokens, experience and skill points; unlimited HP and MP, maximum tension, one-hit enemies, experience and gold multipliers, and no random encounters. They are turned off whenever you start or load, and the saves they touch are marked as modified.

### SageClean and SageTest

The project's internal discipline, not something the player uses.

- **SageClean** is a tool that audits the project folder: size limits, duplicates, and game data where it should not be. It only reports; it never deletes.
- **SageTest** is the name given in the design documents to validation against a frozen reference. In v0.0.1 it is not a separate tool. The work is done by the [tests](tests) and the comparison tools in [tools](tools): native code against interpreter, graphics memory against its reference, and sound against the disc.

## Gallery

Real captures of the project. Game captures come from development builds; the launcher ones, from v0.0.1 before its last fixes.

| Exploration | Farebury |
|---|---|
| ![The hero in the first forest](docs/img/game-forest.jpg) | ![The party inside the gate of Farebury](docs/img/game-farebury.jpg) |
| *First forest. Internal resolution x2, shown at 4:3* | *Entrance to Farebury. Internal resolution x2, shown at 4:3* |

| Combat | Restored cutscene |
|---|---|
| ![Yangus in combat](docs/img/game-combat.jpg) | ![A picture of the prologue restored by ZING](docs/img/zing-frame.jpg) |
| *Internal resolution x1, with Kazing Text* | *Prologue, ZING at 1080p* |

| Pause menu | Cheats |
|---|---|
| ![Pause menu](docs/img/launcher-pause.jpg) | ![WHACK cheats](docs/img/launcher-cheats.jpg) |

| General options | Cutscene options |
|---|---|
| ![General options](docs/img/launcher-general.jpg) | ![Cutscene options](docs/img/launcher-cutscenes.jpg) |

## Philosophy

Operation Alchemy rests on four pillars:

1. **Fidelity to the original game.** Logic, physics, animation, scripts and sound come from your disc. Improvements are applied around the game, and in any doubt the original prevails.
2. **A modern experience.** Install, play, pause and configure in one window, in your language, on a current screen.
3. **Performance and efficiency.** A good picture should come from spending resources well, not from spending more.
4. **Preservation of the European PAL edition.** With its languages, its pace and its identity.

## Requirements

- Your own copy of the **European PAL edition, SLES-53974**, as an ISO file.
- Windows 10 or 11, 64-bit, with an x86-64 processor.
- A graphics card with Direct3D 11, Direct3D 12 or Vulkan. To *create* restored cutscenes, one with DirectX 12.
- About 1.5 GB free. Restored cutscenes need more: around 2 GB, by estimate, for all those of one picture format at 1080p.

**Minimum requirements are not known.** Four processor cores is the design target, not a certified minimum.

## Installation

1. Download the ZIP from [Releases](https://github.com/Isaaki87/DQ8-NativeRecomp/releases). If you like, check it against its `.sha256` file: `Get-FileHash file.zip` in PowerShell.
2. Unzip everything into a folder where you can write, not `Program Files`.
3. Open `DQ8 Native Recomp.exe`. The program is not signed, so Windows may warn you.
4. Choose your ISO, or copy it to the `ISO` folder first. It is read in place, never copied or changed.
5. Choose **Recompile Game**. It took about one minute on the test PC and will take longer on a modest one. It is only needed once.
6. Choose **New Adventure**.

Start, or Esc, opens the pause menu.

By opening the program you should know its [legal notice](#credits-and-legal-notice). In the v0.0.1 package it is already marked as accepted, so it may not appear on first start. You can read it in **Credits, Legal information**.

**Updates.** When it starts, the launcher asks GitHub whether there is a newer version. It sends nothing about you or your disc, and downloads nothing without your permission.

**Your files.** Do not share the `aventura`, `cinematicas` or `partidas` folders: they contain material made from your disc. Do keep a copy of `partidas`: it holds your saves.

## Status and limitations

### Implemented in v0.0.1

Native recompilation on your PC, both modes, the three graphics interfaces, x1 and x2, ZoomScaler, EchoAudio, ZING, Kazing Text, Adventure Launcher, Adventure Save, WHACK and the update check.

### Hardware

| | Status |
|---|---|
| Ryzen 7 5700X3D, RTX 4080 SUPER, Windows 11 | **Tested.** The only PC measured |
| ROG Ally X | Not tested. It is the project's reference for efficiency, not a certified device |
| AMD and Intel graphics cards | Not tested |
| Older processors and graphics cards | Not tested. Cards without ordered pixel access, such as Polaris or Kepler, are not supported |
| Clean Windows without development tools, Windows N | Not tested |

### Known limitations

- A full installation did finish with an earlier build. It has **not** been repeated from start to finish with the final package.
- Not certified against a real PlayStation 2. Picture and sound may differ from the console.
- Tested mainly up to Farebury. The open world, casino, shops beyond Farebury and later areas have not been checked.
- Direct3D 11 at x2 shows a dark edge on the left and thicker outlines. Use Direct3D 12 or Vulkan.
- If the graphics card fails while playing, the session ends with an error.
- French, German and Italian menus of the launcher have not been reviewed by native speakers.
- Finding, downloading and verifying an update from GitHub works. Replacing an installed version with a later one from GitHub has not been tested, because there is none yet.

### Future goals

Not promises, and without dates:

- Certify a clean installation, more hardware and the ROG Ally X.
- Check the rest of the adventure.
- Compare picture and sound with a real console.
- Keep quick saves valid between updates.
- Restore more elements of the interface, beyond text.

## Reporting a problem

Open an [issue](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose). Say what you were doing and where, your language, mode and graphics option, and what **Options, System, Information** shows. If recompiling failed, add `config/recompilacion.log`; check it first, as it contains folder names from your PC.

**Never attach** the ISO, quick saves (`.alcsave`), or the `aventura` or `cinematicas` folders.

## For developers

[Building](docs/COMPILAR.md) · [RecompLauncher](docs/RECOMPLAUNCHER.md) · [Recompilation](docs/RECOMPILACION.md) · [Cadence](docs/CADENCIA_60.md) · [Clocks](docs/RELOJES.md) · [EchoAudio](docs/ECHOAUDIO.md) · [ZING](docs/ZING.md) · [Kazing Text](docs/KAZING_TEXT.md) · [Adventure Save](docs/ADVENTURE_SAVE.md) · [WHACK](docs/WHACK.md) · [Origin of the code](docs/PROCEDENCIA.md)

These documents are in Spanish. Some mention internal reports that are not published.

## Credits and legal notice

### Legal notice

This is an independent, unofficial fan project. It is **not** an official product, and it is not affiliated with or endorsed by Square Enix, Level-5, Armor Project, Bird Studio or Sony Interactive Entertainment. Dragon Quest and its original elements belong to their respective owners.

**It does not include the game**: no disc image, translated code, music, game textures or videos. You need your own legitimate copy of the European PAL edition for PlayStation 2. The project does not help you obtain one and does not support piracy. Neither your disc image nor any data about it leaves your PC.

The logo, map and icon shown by the launcher in the release package and in the screenshots are not the project's work. They belong to their respective owners, are used without their endorsement, and are **not** covered by the project's licence. Neither are the pictures of the game in the captures on this page. If you hold the rights and want something removed, open an issue.

### Built upon the work of others

| Project | Used for | Licence |
|---|---|---|
| [PS2 Web Recomp](https://github.com/snuri00/ps2-web-recomp), by Samir Nuri | Base of the runtime and the translators | MIT |
| CoreGS and GT4Recomp, by João Alano and contributors, through IronGS | Base of AlchemyGS | Apache-2.0; earlier versions MIT |
| Play!, by Jean-Philip Desjardins | MPEG-2 tables | BSD 2-Clause |
| AMD FidelityFX FSR 1 | A ZoomScaler filter | MIT |
| [AnimeSR v2](https://github.com/TencentARC/AnimeSR), THL A29 Limited (Tencent) | Restoration of cutscenes | Apache-2.0 |
| [RIFE 4.26](https://github.com/hzwer/Practical-RIFE), by hzwer | Intermediate pictures of cutscenes | MIT |
| ONNX Runtime and DirectML, Microsoft | Running those models | MIT; Microsoft terms |
| Clang and LLD, LLVM Project | Compiling the game on your PC | Apache-2.0 with LLVM Exceptions |
| [Charis SIL](https://software.sil.org/charis), SIL International | Lettering | OFL 1.1 |
| stb_image, xxHash | Images and checksums | MIT or public domain; BSD 2-Clause |
| Visual C++ 2022 runtime, Microsoft | Needed by ONNX Runtime | Microsoft terms |

Knowledge of the console's sound also comes from the **psx-spx** documentation. The author of the runtime states that PCSX2, Play! and ps2sdk were consulted to learn how the console behaves.

### Licence

Own code and documentation: [Apache-2.0](LICENSE), without the logo, map, icon and game pictures mentioned above. Full attributions: [NOTICE](NOTICE). DirectML and the Visual C++ runtime are Microsoft software under their own terms. The release carries every licence in its `licencias` folder. Changes: [CHANGELOG](CHANGELOG.md).
