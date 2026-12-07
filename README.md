# PS4 PKG Split & Merge

Move a big `.pkg` to a jailbroken PS4 with a small USB stick, without using the network.

- **PkgSplitter** (Windows) cuts the `.pkg` into parts that fit on your USB stick.
- **PKG Merger** (PS4 homebrew app) joins the parts back into the original `.pkg` on the console, with a progress bar.

```mermaid
flowchart LR
    pkg[game.pkg on the PC] --> split[PkgSplitter]
    split --> usb["USB stick<br/>one part at a time"]
    usb --> data["/data/pkg_merger on the PS4"]
    data --> merger[PKG Merger]
    merger --> out["/data/pkg/game.pkg"]
    out --> install[Package Installer]
```

The parts are plain byte slices named `<name>_001.pkgpart`, `<name>_002.pkgpart`, ... — the same format as
[VityaSchel/ps4-app-merge-pkgs](https://github.com/VityaSchel/ps4-app-merge-pkgs), so parts from either splitter work
with either merger.

## Requirements

- A PS4 with GoldHEN (homebrew enabled, Debug Settings available to install `.pkg` files).
- A USB stick formatted as **exFAT** (FAT32 can't hold files over 4 GB).
- Windows 10 or 11 for the splitter. Nothing to install: it uses the .NET Framework that comes with Windows.

## How to use

1. **Install PKG Merger** on the PS4: copy `IV0000-PKGM20000_00-PKGMERGER2000000.pkg` (from the releases, or build it,
   see below) to the USB stick and install it with the Package Installer.
2. **Split the game on the PC**: drag the `.pkg` onto `PkgSplitter.exe`, keep the default part size (14000 MB fits a
   16 GB stick), choose your USB drive as the output folder and write part 1.
3. **Move the part to the PS4**: copy it from the USB drive to `/data/pkg_merger` (for example with PS4 Xplorer or
   over FTP). Create the folder the first time.
4. Plug the stick back into the PC, let PkgSplitter write the next part, and repeat until all parts are on the PS4.
   You don't have to wait: PKG Merger can start with the parts that are already there and continue when the next one
   arrives.
5. **Open PKG Merger**, select the game and press **X** twice. When it says *Done!*, install
   `/data/pkg/<name>.pkg` from **Settings > Debug Settings > Game > Package Installer**.

## PKG Merger (PS4)

![icon](ps4-merger/sce_sys/icon0.png)

- **Shows what it is doing**: percent, a progress bar, GB done, the current part, speed and time left.
- **Fast start, little free space**: part 1 is moved into place instead of copied, and every other part is deleted
  from `/data` as soon as it has been joined. You need about one part of extra free space, not twice the game's size.
- **Checks everything**: the PKG header in part 1 gives the exact package size, so the app knows how many parts there
  must be and how big each one is. Parts with the wrong size (for example made with a different part size) are refused
  before anything is joined, and the finished file must match the header's size.
- **Can be paused and resumed**: press **Circle** to pause. If the app is closed or the console loses power, the join
  continues from the start of the part it was on. Missing parts can be added later: the app waits for them.
- **Shows the game's name and version**, read from the package's `PARAM.SFO`.
- **Keeps the console awake** while joining, so it doesn't go to rest mode.

| Button | Action |
|---|---|
| Up / Down | Choose a game |
| X | Join / Start / Continue |
| Circle | Back / Pause |
| Triangle | Look for parts again |

It looks for parts in `/data/pkg_merger`, `/data/pkg` and `/mnt/usb0`–`/mnt/usb7`. Parts on the console's drive are
deleted once joined; parts on a USB drive are left there. While joining, the output is
`/data/pkg/<name>.pkg.merging`, with the progress in `<name>.pkg.merging.info`; at the end it is renamed to
`<name>.pkg`.

> Reading parts straight from a USB drive only works if the console lets apps see `/mnt/usb*`. If it doesn't, the
> USB parts just don't show up: copy them to `/data/pkg_merger` instead.

## PkgSplitter (PC)

- Interactive: double-click it, or drag a `.pkg` onto it, and answer the questions.
- Writes the parts one at a time straight to the USB stick, so you don't need extra space on the PC.
- If something goes wrong (stick full or unplugged, wrong folder), it explains the problem and lets you try again
  without restarting. If older parts of the same game are taking up the stick, it offers to delete them.
- Refuses parts over 4 GB on FAT32 drives and checks free space before writing.
- Reads and writes at the same time and reserves each part's space up front, to go as fast as the stick allows.
- Making a part again later (for example part 3 after a crash) gives exactly the same bytes, as long as you use the
  same `.pkg` and the same part size.

Command line:

```
PkgSplitter.exe <file.pkg> [options]
  -s, --size <MB>      part size in MB (1 MB = 1,000,000 bytes), default 14000
  -o, --out <folder>   where to write the parts, default: folder of the .pkg
  -p, --parts <list>   only write these parts, e.g. 1  or  2-3  or  1,4 (default: all)
```

Example: `PkgSplitter.exe game.pkg -o E:\ -p 2` writes only part 2 to drive E:.

## Building

### PkgSplitter

Run `pc-splitter\build.bat`. It uses the C# compiler included with Windows
(`%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe`) and writes `PkgSplitter.exe` next to it.

### PKG Merger

You need:

- the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases) v0.5.4
  (`toolchain-llvm-18.tar.gz`), extracted anywhere;
- a clang and lld. `build.ps1` uses the ones bundled with [Zig](https://ziglang.org/download/) (`zig clang`,
  `zig ld.lld`), which is a single download;
- any .NET runtime, for the toolchain's `PkgTool.Core` (the script lets it run on a newer .NET than it was built for).

```powershell
cd ps4-merger
powershell -ExecutionPolicy Bypass -File build.ps1 -Toolchain C:\path\to\PS4Toolchain -Zig C:\path\to\zig.exe
```

The package is written to `ps4-merger\out\IV0000-PKGM20000_00-PKGMERGER2000000.pkg`.

### Testing PKG Merger on a PC

The joining and drawing code is plain C and also builds for Windows, with a small test program that uses a folder in
place of the PS4's drives (`<root>\data\pkg_merger`, `<root>\data\pkg`, `<root>\mnt\usb0`, ...):

```powershell
cd ps4-merger
zig cc -target x86_64-windows-gnu -O2 src\merge.c src\ui.c src\app.c host\main_host.c -o test.exe
.\test.exe C:\testroot list                 # what the app would find
.\test.exe C:\testroot join                 # join the first game
.\test.exe C:\testroot join 10              # stop after 10 chunks, like a power cut; run again to resume
.\test.exe C:\testroot shots C:\shots\s "xx..........s"   # press keys and save the screens as BMP
```

Keys for `shots`: `x` cross, `o` circle, `t` triangle, `u`/`d` up/down, `s` update and save a screen, `.` update only.

### Regenerating assets

- Font (the app draws text from built-in bitmaps, no font library):
  `csc /r:System.Drawing.dll /out:MakeFont.exe tools\MakeFont.cs`, then
  `MakeFont.exe tools\Montserrat-Regular.ttf src\font_data.h font_small:30 font_body:40 font_title:64`
- Icon: `powershell -ExecutionPolicy Bypass -File tools\make_icon.ps1`

## Project layout

```
pc-splitter/
  PkgSplitter.cs        the splitter
  build.bat
ps4-merger/
  src/
    main_ps4.c          PS4 side: screen, controller, clock, rest-mode prevention
    app.c / app.h       screens and controls
    merge.c / merge.h   finding parts, checking them, joining, resuming
    ui.c / ui.h         drawing into the frame buffer
    font_data.h         generated font bitmaps
  host/main_host.c      PC test program
  tools/                font and icon generators, Montserrat font
  sce_sys/, sce_module/ package metadata and modules from the OpenOrbis project template
  build.ps1
```

## Credits

- [VityaSchel/ps4-app-merge-pkgs](https://github.com/VityaSchel/ps4-app-merge-pkgs) — the original idea and part
  naming.
- [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) — PS4 libraries, tools and the
  `sce_module` / `right.sprx` files from its project template.
- [LibOrbisPkg](https://github.com/OpenOrbis/LibOrbisPkg) — reference for the PKG header layout.
- [Montserrat](https://github.com/JulietaUla/Montserrat) font, SIL Open Font License 1.1.
