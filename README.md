# KeepHeadphones

Keep your headphones on when you get into a vehicle with a radio in GTA VI.

The game takes your headphones off in any vehicle that has a radio and switches
to the vehicle's radio. With this mod they stay on, the way they already do on
scooters and bikes, and you can swap between the two while you drive.

| Headphones | In a vehicle with a radio |
| --- | --- |
| On | Your music keeps playing, the vehicle radio is off |
| Off | The vehicle radio comes on |

- Headphones stay on when you get in.
- You can put them on and take them off while seated.
- The station carries over both ways, so the music does not change when you swap.

## Install

Needs [Vodka](https://github.com/skuza-oss/vodka) with
[VISE](https://github.com/letilav0/VISE) 0.7.1 or newer, game build 1.0.2.1.

1. Download `KeepHeadphones.asi` from [Releases](https://github.com/realdegrees/KeepHeadphones/releases).
2. Put it in the `plugins` folder next to `vodka.exe`.

To uninstall, delete the file.

## Build

Visual Studio 2022 or newer, CMake 3.24 or newer, and a VISE checkout for its SDK headers.

```powershell
cmake -S . -B build -A x64 -DVISE_SDK_INCLUDE_DIR=<path to VISE>/sdk/include
cmake --build build --config Release
```
