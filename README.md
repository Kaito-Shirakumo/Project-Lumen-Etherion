# Project-Lumen-Etherion — Paper Mario: Color Splash Recompiled (One-Screen Widescreen 16:9 4K 240Hz Edition v1.0.0)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A native Windows x64 static recompilation port of **Paper Mario: Color Splash** (Wii U), created in my free time out of boredom with the assistance of **ChatGPT Codex**, and based directly on [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub").
https://github.com/ZeldaWWHDRecomp/ZeldaWWHDRecomp

> **Credits & Disclaimer:** I did not build this port alone or write the underlying PowerPC-to-C recompiler, Vulkan renderer, or Wii U HLE runtime from scratch — this project is completely based on [**ZeldaWWHDRecomp** (Wind Waker HD Recompiled)](https://github.com "ZeldaWWHDRecomp GitHub") and its upstream contributors (including SDL3, ImGui, and the Wii U recompilation community), and was adapted for *Paper Mario: Color Splash* in my spare time out of boredom with the help of **ChatGPT Codex**. All credit for the core engine goes to the original *ZeldaWWHDRecomp* authors.

## Highlights & Features (v1.0.0 — One-Screen Widescreen 16:9 240Hz Edition)
* **True Single-Screen Widescreen 16:9 Experience:** Pre-configured to launch and run exclusively in a clean single-screen widescreen window (**GamePad Only** mode with black sidebars — no second TV window needed or switchable, and the title-screen TV/GamePad toggle icon is cleanly removed).
* **Up to 240 Hz Vulkan Frame Interpolation:** Smooth high-refresh-rate frame interpolation (up to 240 Hz / display refresh rate) while keeping the underlying game logic locked to its authentic 30 FPS timing.
* **Complete Controller-Only Gameplay (No Touch Required):**
  * **Battles:** Unlocks *"Simple + Button Controls"* right from the start (including the opening tutorial battle) to select, paint, and flick cards with your controller.
  * **Cutout Sequences (`Y`):** Control the scissors directly with the **Right Analog Stick** and paint/confirm Thing cards with **`A`** — zero mouse/touch input needed.
  * **Field Menu (`Plus +` / `Start`):** Pressing **`Plus (+)`** (e.g., **Options** on PS5 DualSense / **Start** on Xbox controllers) immediately opens the field menu on both levels and the World Map without the yellow *"Open Menu"* banner. Navigate the menu pointer with the **Left Analog Stick**, interact/sort cards with **`A`**, and flip card pages with **`ZL` / `ZR` (`L2` / `R2`)**. *(Press **`Minus (-)`** / **Create** inside levels to return to the World Map.)*
  * **Port Prisma Thing Shop:** Full controller navigation (`Left Stick` / `D-Pad`, `A` to select/buy, `ZL` / `ZR` to switch pages `1–3`, `B` to step back to the shop overview and `B` again to exit).
  * **Automatic Keyboard/Mouse Lockout:** Whenever a controller is connected, keyboard and mouse inputs are ignored in-game (except **`F1`** to open the Recompiler Settings overlay) so screenshot shortcuts or accidental clicks never interfere with gameplay.
* **Polished Visuals & Native Saves:** Fixed world/water/canal/waterfall color channels, proper 3D shading on unpainted structures, cleaned-up Thing squeeze transitions, integrated `latest.log` diagnostics, and native save-block persistence (`data00.bin`).
* **Loadiine Setup Wizard:** Point the launcher directly to your own legally dumped, extracted Loadiine folder (`code/main.rpx`, `content`, `meta`).

## Quick Start
1. Extract **`Project-Lumen-Etherion-v1.0.0-Windows.zip`** into a folder of your choice.
2. Launch **`Paper Mario Color Splash Recompiled.exe`**.
3. In the setup wizard, select your own extracted Loadiine folder of **Paper Mario: Color Splash** (containing `code`, `content`, and `meta`).
4. Press **`F1`** anytime in-game to open the settings overlay (Graphics, Audio, Controls, Save States).

## Save states and graphics

Open **F1 > Saves** to see five slots and their timestamps. **Shift+F1** through **Shift+F5** save slots 1 through 5. **F2** through **F6** load them in order. The portable installation stores them in `data-pmcs/states/slot_1.state` through `slot_5.state`. These files contain game data. Keep them private and continue using regular in-game saves. If a load is refused because the current threads are incompatible, retry from a similar point in the game.

Windows checks for NVIDIA adapters before Vulkan startup. On systems with an NVIDIA adapter, the runtime applies the conservative Vulkan settings automatically. Explicit environment variables take priority for each setting. Runtime variables use the `PMCS_` and `PMCS_VK_` prefixes.

## RecompLauncher and the command line
`recomplauncher.json` lets [RecompLauncher](https://recomplauncher.com) set up and start the game. Put it at the top of every release zip, next to `Paper Mario Color Splash Recompiled.exe`. It uses two arguments, which also work without the launcher:
* `--prepare --game=<folder>` sets the game up without a window. It prints `progress <0-1> <text>` lines and exits with 0 when the game is ready.
* `--game=<folder>` plays from that Loadiine folder once the game is set up.

When `RECOMPLAUNCHER_DATA` is set, the game, saves, settings and logs go in that folder instead of `data-pmcs`.

## Credits & Upstream Sources
* **Base Project:** [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub") — All core Wii U HLE services, GX2-to-Vulkan translation, audio mixing, frame interpolation, and launcher/ImGui architecture originate from the Wind Waker HD Recompilation project.
* **AI Assistance:** Adapted, debugged, and polished with **ChatGPT Codex**.

## Legal Notice
This repository and release archive contain **no copyrighted Nintendo game files, ROMs, or keys**. You must supply your own legally dumped copy of *Paper Mario: Color Splash*.

