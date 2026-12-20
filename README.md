# Prototyp-Project-Lumen-Etherion (Paper Mario: Color Splash Recompiled)

A native Windows x64 static recompilation port of **Paper Mario: Color Splash** (Wii U), created in my free time out of boredom with the assistance of **ChatGPT Codex**, and based directly on [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub").
https://github.com/ZeldaWWHDRecomp/ZeldaWWHDRecomp

> **Credits & Disclaimer:** I did not build this port alone or write the underlying PowerPC-to-C recompiler, Vulkan renderer, or Wii U HLE runtime from scratch — this project is completely based on [**ZeldaWWHDRecomp** (Wind Waker HD Recompiled)](https://github.com "ZeldaWWHDRecomp GitHub") and its upstream contributors (including SDL3, ImGui, and the Wii U recompilation community), and was adapted for *Paper Mario: Color Splash* in my spare time out of boredom with the help of **ChatGPT Codex**. All credit for the core engine goes to the original *ZeldaWWHDRecomp* authors.

## Features (Prototype v0.2.0 — Built on [ZeldaWWHDRecomp](https://github.com "ZeldaWWHDRecomp GitHub"))
* **Single-Screen Widescreen Layout Out of the Box:** Pre-configured and optimized to run directly in a single widescreen window (**GamePad Only** view with clean black sidebars) — no separate second GamePad screen opens or is required, while TV and dual-window modes remain freely switchable anytime via the **`F1`** ImGui settings menu inherited from [ZeldaWWHDRecomp](https://github.com "ZeldaWWHDRecomp GitHub").
* **Full Controller Battle Controls Unlocked from the Start:** Unlocks *"Simple + Button Controls"* right away (including during the opening tutorial battle) so you can select, paint, and play battle cards completely with your controller — no touch inputs required in battles.
* **Instant Field Menu via `Plus (+)` / `Start` (No Yellow Touch Banner):** Pressing **`Plus (+)`** (e.g., **Options** on PS5 DualSense / **Start** on Xbox controllers) immediately opens the in-game field menu without the yellow *"Open Menu"* banner popping up. Inside the open field menu, you can move the virtual pointer with the **Left Analog Stick** and interact/drag cards with **`A`** (Cross). *(Pressing **`Minus (-)`** / **Create** returns to the World Map inside levels as usual.)*
* **Right-Stick Cutout Controls (`Y`):** Cutout sequences (`Y`) are controlled directly with the **Right Analog Stick** — no mouse clicks or dragging required.
* **Native Windows x64 Vulkan Build:** Smooth 30 FPS gameplay with fixed grass/water color channels, shader pre-warming, and native save-block persistence (`data00.bin`).
* **Loadiine Setup Wizard:** Point the launcher directly to your own legally dumped, extracted Loadiine folder (`code/main.rpx`, `content`, `meta`).

## Quick Start
1. Extract **`Prototyp-Project-Lumen-Etherion-v0.2.0-Windows.zip`** into a folder of your choice.
2. Launch **`Paper Mario Color Splash Recompiled.exe`**.
3. In the setup wizard, select your own extracted Loadiine folder of **Paper Mario: Color Splash** (containing `code`, `content`, and `meta`).
4. Press **`F1`** anytime in-game to open the settings overlay (Display, Audio, Controls, Save States).

## Known Issues (Prototype v0.2.0)
* Some visual/rendering glitches still occur in Port Prisma (such as red-tinted water in parts of the harbor/fountain plaza and reflection/rendering artifacts in the blue district canal water) — these are planned for upcoming updates.

## Credits & Upstream Sources
* **Base Project:** [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub") — All core Wii U HLE services, GX2-to-Vulkan translation, audio mixing, and launcher/ImGui architecture originate from the Wind Waker HD Recompilation project.
* **AI Assistance:** Adapted and debugged with **ChatGPT Codex**.

## Legal Notice
This repository and release archive contain **no copyrighted Nintendo game files, ROMs, or keys**. You must supply your own legally dumped copy of *Paper Mario: Color Splash*.

