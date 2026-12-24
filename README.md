# [redmatter-speed]

Maximum walking speed mod for [Red Matter](https://store.steampowered.com/app/966680/Red_Matter/)

[redmatter-speed]: http://github.com/datacompboy/redmatter-speed

## Why

Game built for the immersion. Walking on a different planet with different gravity feels different, and inconvenient walking speed feels like that.

But walking in a sliding VR Treadmil is already alien enough / feels like walking thru the water. Additional difference between leg action and visible in-game movement increases motion sickness.

## What

This mod allows to override maximum walking speed from game default 175 cm/s. Try 300 cm/s (UE default) or 350 (2x game default), to your liking.

## How

Red Matter's `UVRMovementCmp::TickSmoothLocomotion` (`RVA 0x00F1FC50`) ignores `UVRMovementCmp::MaxWalkSpeed` (`+0xb4`) and hardcodes `175.0f` (`0x432F0000`) at four sites:

- `RVA 0x03A3E17C` (`.rdata` float constant — only referenced by `0x00F1FDF8` and `0x00F20233` in `TickSmoothLocomotion`)
- `RVA 0x00F1FF93` (Path A right-controller clamp immediate inside `0x00F1FF8D`)
- `RVA 0x00F201FE` (Path A left-controller clamp immediate inside `0x00F201F8`)
- `RVA 0x00F20261` (Path B analog thumbstick / VR treadmill clamp immediate inside `0x00F2025F`)

The plugin verifies exact byte signatures at all target RVAs before applying `VirtualProtect` + memory writes + `FlushInstructionCache`.

## Installation

If you use Vortex downloader, ensure that mod set to "Engine Injector" and install Ultimate ASI Loader using steps 1-2 below.

1. Download Ultimate-ASI-Loader as `winmm-x64.zip` from [ThirteenAG/Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases).
2. Place the x64 `winmm.dll` next to `RedMatter.exe`:
   ```
   <Steam>\steamapps\common\Red Matter\hypnos\Binaries\Win64\winmm.dll
   ```
3. Create a `plugins\` folder in that same directory and copy both files into it:
   ```
   <Steam>\steamapps\common\Red Matter\hypnos\Binaries\Win64\plugins\redmatter-speed.asi
   <Steam>\steamapps\common\Red Matter\hypnos\Binaries\Win64\plugins\redmatter-speed.ini
   ```
4. Launch Red Matter normally through Steam.

## Configuration (`redmatter-speed.ini`)

- `MaxWalkSpeed` (default `350.0`, vanilla `175.0`): smooth locomotion cap in cm/s. Edit this value and relaunch the game to fine-tune the feel for your treadmill.
- `ScaleObstacleBrakeRange` (default `false`): keep `false` so wall-proximity slowdown stays within ~2 m rather than starting 3.5 m away in corridors.
- `PatchDelayMs` (default `1500`): milliseconds to wait after DLL load before patching memory, so SteamStub finishes its startup checks cleanly without modifying `RedMatter.exe` on disk.
- `EnableLog` (default `true`): writes `redmatter-speed.log` next to the `.asi`.

## Building (Linux / MinGW-w64)

```bash
make                        # builds build/redmatter-speed.asi
make package                # verifies DLL imports and builds dist/redmatter-speed.zip
make package VERSION=v1.0.0 # builds versioned dist/redmatter-speed-v1.0.0.zip
```

## License

Released into the public domain under [The Unlicense](LICENSE).
