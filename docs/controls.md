# Controls (New 3DS)

## What the original does (audited from the GMS 1.4 project)
| Action | Keyboard/mouse | Original gamepad (`scrXboxPlayerMouse`, `getid`) |
|---|---|---|
| Move | W A S D | Left stick |
| Aim | Mouse cursor (`global.mousex/y`) | Right stick direction (threshold ≈37% of full deflection). Below the threshold, facing follows movement |
| Attack / shoot | Left mouse (hold = automatic fire) | Right trigger (> ~8%) |
| Pick up / throw | Right mouse | Left trigger (press) **or** RB |
| Execute / finish a downed enemy | Space | A |
| Lock on to nearest enemy to the cursor (toggle) | (mouse UI) | Right-stick click |
| Look far (camera leans toward the cursor) | Shift (hold) | LB (hold) |
| Restart after death / confirm | R / Enter | Start |
| Pause / back | Esc | Start / Back |

Masks are **passive** in this game (each grants a perk when chosen at the start of a level). There is no mask-ability button, so none is mapped.

## Default 3DS mapping
```
            L   Pick up / throw                     R   Attack (hold = auto fire)
            ZL  Look far (hold)                     ZR  Lock-on (toggle)
        ┌───────────────────────────────────────────────────────────┐
        │                     TOP SCREEN 400x240                    │
        │                  gameplay, fill ×0.889                    │
        │                                                   (C)     │  C-stick: aim
        │   (O) Circle pad: move                    X  Restart*     │
        │                                         Y       A Execute │
        │   ✚ D-pad: menus / minimap pan            B  Pick up/throw│
        │                                                           │
        │          SELECT: bottom-screen menu   START: pause        │
        ├───────────────────────────────────────────────────────────┤
        │                 BOTTOM SCREEN 320x240 (touch)             │
        │  score · combo · weapon/ammo · mask · minimap · buttons   │
        │  optional TOUCH AIM pad (toggle)                          │
        └───────────────────────────────────────────────────────────┘
  * X restarts only when dead (the original's restart); Y is unbound by default.
```
| 3DS input | Action | Original equivalent |
|---|---|---|
| Circle pad | Move | Left stick / WASD |
| C-stick | Aim direction and distance | Right stick / mouse |
| R | Attack | Right trigger / LMB |
| L | Pick up / throw | Left trigger / RMB |
| B | Pick up / throw (alternative, thumb reach) | RB |
| A | Execute | A / Space |
| ZR | Lock-on toggle | Right-stick click |
| ZL (hold) | Look far | LB / Shift |
| X | Restart when dead | Start / R |
| START | Pause (restart when dead) | Start / Esc |
| SELECT | Show the bottom-screen menu | — (new) |
| D-pad | Menu navigation. In game: pan the minimap | Menu keys |
| Touch | Menus. Optional touch aim (see below) | Mouse |

**Every binding is remappable** on the bottom-screen Controls page. Bindings are stored in `sdmc:/3ds/hm3ds/controls.ini`. The remap table maps each *action* to a 3DS key mask, so two actions can share a key (as L and B already do for pick up/throw).

## Swapped layout and the corner pad

Pause → **CONTROLS → LAYOUT: SWAPPED** (for consoles without a C-Stick): during play, X/B/Y/A move up/down/left/right (two at once for diagonals) and the Circle Pad aims, with the same aim distance, deadzone and smoothing as the C-Stick. The face buttons then do no actions. An action left only on a face button falls back while playing: execute to the D-pad, attack to R, pick up to L (if nothing else uses that button). On-screen prompts show the fallback. Menus, mask select and dialogue keep the standard layout, so the Circle Pad and A still work there.

Pause → **AIM → TOUCH AIM PAD: CORNER** shrinks the touch-aim pad to a small circle in the bottom-right corner (centre 266,168, radius 46), so the level view on the bottom screen stays readable.

## Aiming with the C-stick
The original aims at a cursor, and the cursor's distance matters for two things: "look far" leans the camera toward it, and lock-on picks the enemy nearest to it. The stick therefore sets both direction and distance:

| Parameter | Default | Notes |
|---|---|---|
| Raw range | ±156 (libctru) | The C-stick is a short-travel pressure nub, so values saturate quickly |
| Inner deadzone | 20% (radial) | Below this, no aim input |
| Outer saturation | 85% | Treated as full deflection |
| Response curve | power 1.5 | Fine control near the centre |
| Cursor distance | 32 px at the deadzone edge → 150 px at full deflection (world pixels) | 150 ≈ the original view's half-height plus a margin, so look far still has a target |
| Stick released | Cursor keeps its last direction and eases back to 48 px. **Facing follows movement** if *Aim follows movement* is on (the original pad behaviour) | Option, default **on** |
| Smoothing | Exponential filter on the cursor position. Off / Low (τ = 40 ms) / High (τ = 90 ms) | Default **Low**: removes nub jitter without noticeable lag |
| Aim assist | Off / Lock-on only / Magnetism | Default **Lock-on only** (= the original). Magnetism: within 8° and line of sight, the aim angle bends up to 50% toward the nearest enemy |

Tuning is unverified until it has been played on hardware. Report back after testing and I'll adjust the defaults.

## Touch aim (optional, toggle)
- Toggled from the bottom-screen menu (**default off**) or bound to Y.
- When on, the bottom screen shows an **aim pad**: a circle representing the area around the player. Dragging sets the cursor's direction and distance (pad radius = 150 px world).
- **No conflict with the C-stick:** while the screen is touched, touch owns the cursor and C-stick input is ignored. On release, the C-stick takes over again from the current cursor position.
- The touch screen is single-point and resistive, so touch aim never uses multi-touch gestures.
- Nothing essential needs touch. Every touch button has a physical-button equivalent.

## Stereoscopic 3D
Cost estimate: the batch is built once and submitted twice with two camera matrices (offset per layer by depth). CPU +1–2 ms, GPU about ×2 fill on the top screen. **Low priority, off by default.** It's built only after the performance pass shows headroom on hardware.

## Pause settings panel (implemented 2026-11-27)

While the game is paused (START), the bottom screen shows two tabs:
- **Settings:** screen scale, aim smoothing, aim assist, aim follows movement, C-stick deadzone, volume. Tap the left or right half of a value to step it. Saved to `sdmc:/3ds/hm3ds/settings.ini`.
- **Controls:** tap an action, then press the 3DS button for it. A button already used by another action is swapped. RESET DEFAULTS restores the table above. Saved to `controls.ini`.
