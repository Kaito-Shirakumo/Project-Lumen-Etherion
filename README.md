# Prototyp-Project-Lumen-Etherion (Paper Mario: Color Splash Recompiled)

A native Windows x64 static recompilation port of **Paper Mario: Color Splash** (Wii U), created in my free time out of boredom with the assistance of **ChatGPT Codex**, and based directly on [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub").

> **Credits & Disclaimer:** I did not build this port alone or write the underlying PowerPC-to-C recompiler, Vulkan renderer, or Wii U HLE runtime from scratch — this project is completely based on [**ZeldaWWHDRecomp** (Wind Waker HD Recompiled)](https://github.com "ZeldaWWHDRecomp GitHub") and its upstream contributors (including SDL3, ImGui, and the Wii U recompilation community), and was adapted for *Paper Mario: Color Splash* in my spare time out of boredom with the help of **ChatGPT Codex**. All credit for the core engine goes to the original *ZeldaWWHDRecomp* authors.

## Features (Built on [ZeldaWWHDRecomp](https://github.com "ZeldaWWHDRecomp GitHub"))
* **Native Windows x64 Vulkan Build:** Smooth 30 FPS gameplay with shader pre-warming, HDR/SDR support, and native save-block persistence (`data00.bin`).
* **Flexible Wii U GamePad & TV Modes (`F1` Overlay):** Play in **GamePad Only** mode (default), TV + GamePad dual-window mode, or switch views anytime via the in-game `F1` ImGui settings menu inherited from [ZeldaWWHDRecomp](https://github.com "ZeldaWWHDRecomp GitHub").
* **Controller-Ready Battle Controls:** Unlocks *"Simple + Button Controls"* right from the start (including the opening tutorial battle) alongside full mouse touch support for painting and flicking cards.
* **Loadiine Setup Wizard:** Point the launcher directly to your own legally dumped, extracted Loadiine folder (`code/main.rpx`, `content`, `meta`).

## Quick Start
1. Extract the release archive into a folder of your choice.
2. Launch **`Paper Mario Color Splash Recompiled.exe`**.
3. In the setup wizard, select your own extracted Loadiine folder of **Paper Mario: Color Splash** (containing `code`, `content`, and `meta`).
4. Press **`F1`** anytime in-game to open the settings overlay (Display, Audio, Controls, Save States).

## Known Issues (Prototype v0.1.0)
* Water surfaces in some areas currently render with a red tint (planned for a future update).
* Opening the in-game field menu currently uses the GamePad touch button (`R3` shortcut / mouse click).

## Credits & Upstream Sources
* **Base Project:** [**ZeldaWWHDRecomp**](https://github.com "ZeldaWWHDRecomp GitHub") — All core Wii U HLE services, GX2-to-Vulkan translation, audio mixing, and launcher/ImGui architecture originate from the Wind Waker HD Recompilation project.
* **AI Assistance:** Adapted and debugged with **ChatGPT Codex**.
* *(Keep all original third-party library tables and `LICENSE` notices from the upstream repository below.)*

## Legal Notice
This repository contains **no copyrighted Nintendo game files, ROMs, or keys**. You must supply your own legally dumped copy of *Paper Mario: Color Splash*.
