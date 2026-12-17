# KeepHeadphones

A GTA VI mod for [Vodka](https://github.com/skuza-oss/vodka) that lets you keep
your headphones on in a car.

In the unmodded game, getting into any vehicle with a radio takes your
headphones off and switches you to the car radio. On scooters and bikes the
headphones stay on. This mod gives cars the scooter behaviour.

## What it does

- Getting into a car with headphones on keeps them on, and the music keeps
  playing with the usual headphone sound.
- While you wear headphones in a car, the car radio is switched off.
- Taking the headphones off in a car switches the car radio on.
- Other vehicles and their radios are not affected.

## Requirements

- GTA VI build 1.0.2.1 running under Vodka
- [VISE](https://github.com/letilav0/VISE) 0.7.1 or newer

On any other game build the mod detects the mismatch and stays inactive.

## Install

1. Download `KeepHeadphones.asi` from the
   [releases](https://github.com/realdegrees/KeepHeadphones/releases).
2. Put it in the `plugins` folder next to `vodka.exe`.
3. Start the game. `vise.log` shows `keepheadphones: ready` when it loaded.

To uninstall, delete the file.

## Known issues

- Headphones cannot be put on while you sit in a car. The game greys the item
  out there. Put them on before you get in.

## Build

Needs Visual Studio 2022 or newer, CMake 3.24 or newer and a checkout of VISE
for its SDK headers.

```powershell
cmake -S . -B build -A x64 -DVISE_SDK_INCLUDE_DIR=<path to VISE>/sdk/include
cmake --build build --config Release
```

The plugin is written to `build/Release/KeepHeadphones.asi`.

## How it works

The game asks one function whether a vehicle has a radio. The mod hooks that
function through VISE and answers "no" for the vehicle you are in while you
wear headphones, which is exactly the situation the game already handles for
scooters.
