# Kamata

Kamata is a native Windows version of **Ridge Racer V**, rebuilt from the ground up for modern PCs: the original race, tick for tick, at any frame rate, with experimental ray-traced lighting, reflections and shadows, DLAA and FSR. It runs on the Steam Deck through Proton.

### [Get the latest release here](https://github.com/danisandoval/Kamata/releases/latest)

### This repository and its releases contain no game data. You need your own copy of Ridge Racer V (USA) to play.

### How Kamata was made

Kamata was built by its author with AI coding agents (Anthropic's Claude) working under strict, automated checks. Every race is compared tick for tick against the game's own code, pictures are compared by measurement against a reference build, and every change goes through an architecture review. It reuses no one else's decompilation: the reference it is checked against is the author's own private build of the original game's code.

## Table of Contents

- [System Requirements](#system-requirements)
- [How to Install](#how-to-install)
- [Mac (Apple Silicon)](#mac-apple-silicon)
- [Features](#features)
  - [Plug and Play](#plug-and-play)
  - [Settings Menu](#settings-menu)
  - [The Original Race, Exactly](#the-original-race-exactly)
  - [High Frame Rate Support](#high-frame-rate-support)
  - [Ray-Traced Reflections and Shadows (Experimental)](#ray-traced-reflections-and-shadows-experimental)
  - [DLAA and FSR (Experimental)](#dlaa-and-fsr-experimental)
  - [Any Resolution, Any Window](#any-resolution-any-window)
  - [Low Input Lag](#low-input-lag)
  - [Fast Loading](#fast-loading)
  - [Steam Deck Support](#steam-deck-support)
  - [Portable and Private](#portable-and-private)
- [Known Issues](#known-issues)
- [FAQ](#faq)
- [Building](#building)
- [Libraries Used and Special Thanks](#libraries-used-and-special-thanks)

## System Requirements

- **Operating system:** Windows 10 or 11, 64-bit. Steam Deck and Linux through Proton 10.
- **Graphics:** a graphics card and driver with Direct3D 12.
  - The experimental ray-traced reflections and shadows need a card with ray queries (DirectX 12 Ultimate class).
  - The experimental DLAA needs an NVIDIA RTX card. The experimental FSR and Kamata's own anti-aliasing run on any card.
- **Storage:** about 700 MB beside `kamata.exe` for the unpacked disc.
- **Game:** your Ridge Racer V (USA, SLUS-20002) disc image as a `.chd` file.

Keep your graphics driver up to date: most startup problems come from old drivers.

## How to Install

1. Make a `.chd` image of your own Ridge Racer V (USA) disc.
2. Download `Kamata-<version>-win64.zip` from the [releases](https://github.com/danisandoval/Kamata/releases/latest) and unzip it anywhere you can write to.
3. Start `kamata.exe`. Windows may warn that the program is not signed: choose **More info**, then **Run anyway**.
4. Kamata asks for your `.chd` once (or drop it onto `kamata.exe`). It checks the image and unpacks it into a `disc` folder beside the exe. You can delete the `.chd` afterwards.

> **Note:** only the USA release is supported. A modified or damaged image is refused with a message saying which file is wrong.

## Mac (Apple Silicon)

A native Mac version, `Kamata.app`, draws with Metal. It is in preparation: no Mac download is published yet, and this section describes it as it is built and checked today.

- **Requirements:** a Mac with Apple silicon (M1 or later) and macOS 26 or later. Intel Macs are not supported. Ray tracing, DLAA and FSR are Windows only.
- **Disc setup:** at the first start Kamata asks for your `.chd` once, checks it and unpacks it (about 700 MB). To use a disc you have already unpacked, or a `.chd` kept elsewhere, set `disc = /full/path/to/the/folder` (or to the `.chd`) under `[game]` in `kamata.ini`.
- **Your files:** `kamata.ini`, `career.kcar`, `last_race.krpl`, `kamata.log` and the unpacked `disc` folder are in `~/Library/Application Support/Kamata` (in the Finder: **Go**, **Go to Folder**). Nothing is written inside `Kamata.app`, so a newer app replaces the old one and keeps your settings and progress.
- **First open (Gatekeeper):** the app is signed ad hoc, not notarised by Apple, so macOS refuses the first double-click. The expected steps, **not yet observed on a downloaded copy**: click **Done**, open **System Settings**, **Privacy & Security**, click **Open Anyway** beside the message about Kamata and confirm. From the Terminal the same is `xattr -dr com.apple.quarantine /Applications/Kamata.app`.

## Features

#### Plug and Play

Point Kamata at your disc image once and play. There is no emulator to set up, no BIOS and no plugins: Kamata is a native program that reads the game's models, textures, courses and sounds from your disc while it runs.

#### Settings Menu

Press **Select** on the controller or **F1** on the keyboard, anywhere in the game, to open the settings page, drawn in the game's own style. The game pauses while it is open. Display, graphics, controls and sound are there, with a line explaining each choice; your changes are saved to `kamata.ini` when you close it. The refresh rate, the full-screen resolution and turning rumble off change at once; the rest apply after a restart, and the menu says which. It opens by itself the first time you start Kamata. Editing `kamata.ini` by hand still works.

#### The Original Race, Exactly

Kamata's simulation is a function-by-function reimplementation of the game's own logic, in new C++ source. Every race is checked tick for tick against the original: the same cars, the same AI, the same physics and the same results. The menus, the garage, the Grand Prix, Time Attack, Duel and the other modes, the replays and the attract mode are all there.

#### High Frame Rate Support

The game still thinks at its original 60 ticks a second, but Kamata draws every picture at its own moment in time, so it runs smoothly at 90, 120, 144, 240 Hz or any other refresh rate, or uncapped. The speed of the game never changes with the frame rate.

On a variable refresh rate (G-Sync, FreeSync) display, set `vrr = true` in `kamata.ini`: pictures come as fast as your machine draws them, capped just under the display's top rate so it stays in its variable refresh range. On a fixed-rate display of 120 Hz or more, a picture too heavy for the full rate (4K with ray tracing, for example) makes Kamata step down to an even rate (240, then 120, then 60) and back up when there is room, instead of stuttering.

#### Ray-Traced Reflections and Shadows (Experimental)

On cards that support it, the cars can show ray-traced reflections of the course, and the sun can cast ray-traced shadows.

New in 1.1: a ray-traced look (`lighting = rt`). The course is lit when the race loads by the sun, the sky, every street lamp and the tunnel lights, with one bounce; the cars, props and scenery are lit every picture from it, and the cars' own lights add to the scene.

All of these are off by default and switched on in `kamata.ini`. With them off you get the game's own lighting, reflections and shadows, rebuilt for modern hardware.

> **Note:** ray tracing is experimental in this release and will be improved in future versions. Expect rough edges.

#### DLAA and FSR (Experimental)

Kamata's own temporal anti-aliasing is on by default and is the recommended choice. NVIDIA DLAA and AMD FSR can be chosen in `kamata.ini`. DLAA's files come from NVIDIA and are never part of the download: Kamata asks before fetching them, and nothing is downloaded if you say no.

> **Note:** DLAA and FSR are experimental in this release and will be improved in future versions.

#### Any Resolution, Any Window

Full screen or a window of any size, switched with Alt+Enter or F11. The 3D picture fills the window at its own resolution, and the 2D screens keep the game's layout, scaled sharply. Full screen uses the desktop's resolution, or the one you set with `fullscreen_resolution` in `kamata.ini` (the display is switched while the game is full screen).

On laptops with two graphics cards Kamata picks the faster one; `adapter` in `kamata.ini` chooses another.

#### Low Input Lag

On Windows the CPU and the GPU work on one picture at a time, so your input reaches the screen as fast as the display allows. On the Steam Deck Kamata keeps one more picture in flight by default, because that is what keeps the Deck's GPU running at speed; `kamata.ini` lets you choose either way.

#### Fast Loading

Courses and menus load in a fraction of the original's time, and loads happen at the same points as in the game, behind its own fades.

#### Steam Deck Support

Kamata runs on the Steam Deck through Proton at the Deck's 90 Hz, tested in game mode. Rumble works, and the settings that suit the Deck are picked automatically. For the best frame rate with the lowest input lag, see [the Steam Deck FAQ](#how-do-i-get-the-best-experience-on-the-steam-deck).

#### Portable and Private

Settings, saves, the last replay and the log all live in the folder of `kamata.exe`, so the folder can be moved or copied. Kamata makes no network connection except the optional DLAA download, one request at the start that asks GitHub for the latest release's version number (nothing about the player is sent beyond what any HTTPS request carries; set `check_updates = false` in `kamata.ini` to turn it off) and, only when a newer release is out and the player says Yes, the download of that release's zip from GitHub, checked against the SHA-256 GitHub gives for it and put in place of the program's own files (the player's settings, career and disc are never touched); crash reports stay on your machine.

## Known Issues

- Ray tracing, DLAA and FSR are experimental. With the ray-traced look, a dark car in a tunnel can look darker than in the game, and car brightness differs from the game's from shot to shot.
- Moving the window between monitors with different refresh rates is handled but has not been tested on real multi-monitor setups.
- The program is not code-signed, so Windows SmartScreen warns on the first start. Each release lists the SHA-256 of its files.

## FAQ

#### Is this an emulator?

No. Kamata simulates no PlayStation 2 hardware. It is a native Windows program: the game's logic is reimplemented in new C++ source, and every model, texture, course and sound is read from your disc at run time. The download contains no game data and no recompiled game binary.

#### Which version of the game do I need?

The USA release of Ridge Racer V (SLUS-20002), as a `.chd` disc image. Other regions are not supported.

#### Where are my settings and saves?

In the folder of `kamata.exe`: `kamata.ini` (settings, with a comment on every key), `career.kcar` (your progress), `last_race.krpl` (the last race) and `kamata.log`. If that folder cannot be written, for example under Program Files, they go to `%APPDATA%\Kamata\Kamata`.

#### How do I get the best experience on the Steam Deck?

Out of the box, Kamata keeps one extra picture in flight on the Deck (`frame_latency = auto` in `kamata.ini`), which keeps the frame rate steady with the Deck's automatic GPU clock.

For the best frame rate with the lowest input lag:

1. Set `frame_latency = 1` in `kamata.ini` (the `[display]` section).
2. Open the Quick Access menu (the **...** button), go to **Performance**, turn on **Manual GPU Clock** and set it to **1600 MHz**. Steam can keep this as a per-game setting for Kamata.

> **Note:** with `frame_latency = 1` and the automatic GPU clock, the Deck keeps its GPU at a low clock between pictures, and busy moments (smoke, many cars) can drop frames. The manual 1600 MHz clock avoids that, at the cost of some battery life.

#### The game does not start or reports a problem. What should I do?

Look at `kamata.log` beside `kamata.exe` first: it says what went wrong. Update your graphics driver. If it still fails, open an issue with the log attached.

## Building

You don't need to build Kamata to play it: download a [release](https://github.com/danisandoval/Kamata/releases/latest). To build it yourself, see [BUILDING.md](BUILDING.md). `SOURCE_COMMIT.txt` names the exact commit this source comes from.

## Libraries Used and Special Thanks

- [SDL3](https://github.com/libsdl-org/SDL) for the window, input and sound.
- [libchdr](https://github.com/rtissera/libchdr) with [miniz](https://github.com/richgel999/miniz), [dr_flac](https://github.com/mackron/dr_libs) and the [LZMA SDK](https://www.7-zip.org/sdk.html) to read the disc image.
- [AMD FidelityFX Super Resolution 2](https://github.com/GPUOpen-Effects/FidelityFX-FSR2) for FSR.
- [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) headers for DLAA (the libraries themselves are downloaded only on your choice).
- [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler) to build the shaders.
- The private reference Kamata was checked against was built with [PS2Recomp](https://github.com/ran-j/PS2Recomp); it is not part of Kamata.
- Third-party components and their licences: [third_party/PROVENANCE.md](third_party/PROVENANCE.md).

Kamata is free software under the GNU General Public License version 3, with additional permissions under its section 7 for loading NVIDIA's Streamline and DLSS libraries at run time and for conveying the Mac version with Apple's Metal Shader Converter library (see [LICENSE](LICENSE)). Kamata is not affiliated with or endorsed by Bandai Namco. Ridge Racer is a trademark of Bandai Namco Entertainment Inc.
