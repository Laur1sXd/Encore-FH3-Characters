# Encore FH3 Characters

Adds 100 selectable Encore avatars to Forza Horizon 3. The lineup follows a reproducible example of the first-open Encore Avatar Editor roster. Each avatar has HD portraits, a driving model, and a cutscene model adapted to FH3’s original body and joint weights. Offline events shuffle a mixed pool of original FH3 and Encore Drivatars.

## Use your own Encore avatar

Starting with **v1.0.1**, you can play as the avatar you created in **Encore Launcher → Avatar Editor**. Customize your avatar, choose **Save and Exit**, then start FH3 through Azimuth. Your avatar is selected automatically when your FH3 profile loads.

Your personal avatar also has its own tile in **Settings → Select Character**, immediately after the original FH3 characters and before the 100 Encore starters. If you change your clothes, hair, or appearance in Encore, save the changes and restart FH3 to update that same character.

## Encore FH3MP support

The updated **v1.0.1 compatibility build** works with both standalone Azimuth and FH3MP through Encore. Install `fh3-mods/EncoreFH3Characters.dll` in the Azimuth folder selected for FH3 in Encore, then launch FH3 from Encore. Your personal avatar and the 100 Encore starters are available in **Settings → Select Character**. Avatar visuals are local to each installation.

## Requirements

- Forza Horizon 3 build `1.0.125.0` through Azimuth, with FH3 Mod Platform `1.4.2` (API 17).
- Encore Launcher `2.1.8` with FH3MP set up (optional for online play).
- Local FH3 and FH2 `Mount` directories and the unpacked Encore avatar pack that contains `AvatarAssetPack.toc` and `tables/random.json`. The build also picks up Blizzard Mountain character models when the expansion is installed.
- Windows x64, Git, Rust with the MSVC toolchain, Visual Studio C++ Build Tools, and Python 3.11 or newer.
- The release DLL or the matching FH3 Mod Platform SDK header `fh3mod.h` if compiling the runtime yourself.

## Build and install

Run the following command from the repository root. Set the paths to your own files. The release DLL contains the runtime, and the script embeds the models and animations built from your local installation.

```powershell
.\build-local.ps1 -EncorePack 'C:\path\to\EncorePack' `
  -FH2Mount 'C:\path\to\FH2\Mount' -FH3Mount 'C:\path\to\FH3\Mount' `
  -RuntimeDll 'C:\path\to\EncoreFH3Characters.dll'
```

To compile the runtime as part of the build, supply `-SdkPath` with the directory containing the matching `fh3mod.h` instead of `-RuntimeDll`.

The build produces `outputs/Encore-FH3-Characters-v1.0.0.zip` containing `fh3-mods/EncoreFH3Characters.dll`. Launch through Azimuth and use **Settings → Select Character** in FH3. The first launch prepares the character cache and later launches reuse it.

To uninstall, select an original FH3 character, close FH3 and Azimuth, and remove `EncoreFH3Characters.dll` from `fh3-mods`. FH3 Mod Platform refreshes its registrations on the next launch. Look for `Encore FH3 Characters` in `fh3-mods/platform.log` when diagnosing load failures.

## Source and credits

The avatar converter patch is based on [Encore Launcher](https://github.com/Charelene/Encore-Launcher). It uses Encore’s existing avatar renderer and driver exporter. The upstream GPL-3.0 license is included in `converter/LICENSE`.

The native runtime uses [FH3 Mod Platform](https://github.com/Levilente/FH3_ModPlatform). The mod code and build tooling were developed with OpenAI Codex (GPT-6) assistance. Game models, animations, and textures are generated or gathered locally by the build.
