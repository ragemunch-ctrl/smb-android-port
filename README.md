# smb-android-port

A tool that turns **your own copy** of the Windows PC version of *Super Meat Boy* into a native Android app
(arm64, touch controls, Bluetooth controller support, sound, saves). No emulator, no Wine/Winlator.

**This repository contains no game code and no game data.** You must own the game and supply its files.
The tool reads your `SuperMeatBoy.exe`, translates it to C on your PC, and builds an APK that is for your own use.

## Quick start (Windows)

1. Download `port.exe` from the [Releases](../../releases) page (about 15 MB). Its SHA-256 is listed next to it.
2. Run it. It finds your Steam copy of Super Meat Boy, or asks you to pick the game folder (the one with `SuperMeatBoy.exe`).
3. If the Android build tools are not already on your PC, it asks before downloading them (about 900 MB, once):
   Java 17 from adoptium.net and the Android NDK/build-tools/platform from Google. They are kept in
   `%LOCALAPPDATA%\smb-android-port` and used only by this tool; nothing is installed system-wide.
   Downloading the Android SDK means you accept [Google's SDK terms](https://developer.android.com/studio/terms).
4. Wait a few minutes. `SuperMeatBoy.apk` appears next to `port.exe`.
5. Copy it to your phone and install it. Installing a newer build over an old one keeps your saves.

You need about 4 GB of free disk space the first time (2 GB afterwards) and an arm64 Android phone, Android 10 or newer.
Only the Steam release of `SuperMeatBoy.exe` is supported; the tool checks its SHA-256 and stops on a different build.
If something fails it writes `port-error-report.txt` (your user name removed) that you can attach to an issue.

Windows may warn about an unsigned program. If you would rather not run an exe, run from source:
`python -m pip install capstone`, then `python port.py` (Python 3.10+). Translate only, on any OS: `python3 port.py --game <folder> --generate-only`.

## Controls

Touch: left/right arrows bottom-left, tap anywhere on the right half to jump, small buttons on the edges for
pause/back/up/down/X/run. A Bluetooth controller works too (d-pad or left stick, A to jump, right trigger or X to run,
Start to pause); the touch buttons hide while a controller is in use.

## How it works

- `recompiler/` - a static translator from the game's 32-bit x86 code to C (`recomp.py`), and `generate.py`, which
  drives it and writes the generated sources and a memory image **on your machine**.
- `host/` - the runtime the translated code runs on: Windows API calls, a Direct3D 9 subset on OpenGL ES 3,
  an XAudio2 stand-in (mixer + AAudio), an XInput stand-in, a thread scheduler.
- `android/` - the NativeActivity app (touch/controller input, pause handling), the manifest, an original icon, and `build.ps1`.
- `port.py` and `fetch_tools.py` - the launcher: finds your game, checks it, fetches the build tools if needed, runs everything. `.github/workflows/build-exe.yml` builds `port.exe` from this source.

The APK contains copies of your game files (`gamedata.dat` etc.) next to the translated code, so it is a copy of the game.

## Legal

This is an independent hobby project, not affiliated with or endorsed by Team Meat. "Super Meat Boy" and its
assets are the property of their owners. The repository contains only original code written for this tool (MIT license, see `LICENSE`);
everything derived from the game is generated locally from files you already own and is never part of the repository.

- Do **not** upload or share the generated `work/` folder or the APK. They contain or derive from the game.
  `.gitignore` already excludes them.
- Do not use this on a copy you do not own.
- This is not legal advice; rules on personal copies and interoperability differ by country.

## Known limits

- The game's own online features (leaderboards/Steam) do not exist on Android; the "SQL SERVER ERROR" box is dismissed automatically at start-up.
- Tested on a Galaxy S21. Reports for other phones/controllers are welcome.
