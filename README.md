<div align="center">

<img src="docs/hm3ds-logo.gif" alt="HM3DS" width="420">

**Hotline Miami's own GameMaker code, compiled to C++ and running on 3DS**

![Console](https://img.shields.io/badge/console-New%203DS%20%C2%B7%20XL%20%C2%B7%202DS%20XL-c2185b)
![Old 3DS](https://img.shields.io/badge/Old%203DS%20%C2%B7%202DS-experimental-f57c00)
![3D](https://img.shields.io/badge/3D%20slider-supported-7b1fa2)
![Toolchain](https://img.shields.io/badge/toolchain-devkitARM%20%2B%20citro3d-00897b)
![Game files](https://img.shields.io/badge/game%20files-not%20included-555555)

<img src="docs/screenshots/title.png" alt="Title screen" width="260">
<img src="docs/screenshots/gameplay.png" alt="Gameplay with the touch aiming pad" width="260">

</div>

> **Bring your own game.** This repo ships no game files. Sprites, sounds, music and code are extracted from your copy at build time, so the builds you make are yours alone.

## Install
<p align="center">
	<img src="https://github.com/saucekid/HM3DS/releases/download/v1.0/qr.png" width="300" alt="Release screenshot" />
</p>

1. Build `hm3ds.cia` (below).
2. Put it on the SD card, or run `python tools/serve_cia.py` and scan the QR code with FBI → *Remote Install*.
3. Install with FBI. Made for New 3DS, New 3DS XL and New 2DS XL.

### Old 3DS / 2DS (experimental)

Also runs on an Old 3DS, 3DS XL or 2DS, at 30 fps with slightly lower-colour sprites. No C-Stick, ZL or ZR there, so try the **SWAPPED** layout (below), aim by touch, or turn on **AIM FOLLOWS**. Busy rooms may slow down. Only tested in an emulator so far.

## Controls

| | |
| --- | --- |
| Move · Aim | Circle Pad · C-Stick or touch |
| Attack · Pick up | R · L or B |
| Execute · Lock on · Look far | A · ZR · ZL |
| Restart · Pause | X · START |

Remap anything from the pause menu. Its tabs:

- **GAME:** screen size, volume, performance info.
- **AIM:** touch-aim pad (**LARGE**, or **CORNER** for a small pad in the bottom-right that leaves the bottom screen readable), smoothing, assist, aim follows movement, deadzone.
- **CONTROLS:** layout and button remapping. **SWAPPED** moves with A/B/X/Y and aims with the Circle Pad during play (the D-pad executes). Good on an Old 3DS, which has no C-Stick.

## Build

Needs devkitPro (3DS), makerom, Python 3, and [Pi0h1/HotlineMiami.gmx](https://github.com/Pi0h1/HotlineMiami.gmx) cloned into `HotlineMiami.gmx/`.

```
pip install -r tools/requirements.txt
make assets && make gen && make cia
```

---

Built on the community project [Pi0h1/HotlineMiami.gmx](https://github.com/Pi0h1/HotlineMiami.gmx), devkitPro, citro3d, makerom and [3ds-bannertool](https://github.com/carstene1ns/3ds-bannertool).
Hotline Miami is © Dennaton Games and Devolver Digital. Unofficial fan project; not affiliated.

*Made with a lot of help from AI (Claude). I'm a college student and didn't have the time to write all of it by hand.*
