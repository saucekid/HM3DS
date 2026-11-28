# Bottom-screen UI map

Rule: **use the game's own UI assets wherever they exist**. Where the original has no equivalent, build it in the same style (same fonts, palette, pixel scale, pulsing colour treatment) and mark it **imitation**. Asset names refer to the user's own project. Nothing is copied into the repo; everything is extracted at build time.

## Visual language of the original (audited)
| Trait | Where it comes from |
|---|---|
| Palette | `c_aqua` (#00FFFF) and `c_fuchsia` (#FF00FF) main text, `c_maroon` (#800000) drop shadow, black/white. Colours pulse between pairs with `merge_color` (`scrScoreDraw`, `scrPointsDraw`, `objEffector` draw) |
| Text motion | `draw_text_transformed`: text drawn slightly rotated and scaled, swaying with the view angle |
| HUD fonts | `fntScoreUpdate` (score/combo), `fntPointShow` (points popups, level complete), `fntDate` (in-game titles) |
| Menu fonts | `fntMenu` (pause, level select), `fntUnlock` (unlock/pause headers), `fntDescription` (mask descriptions), `fntGrade` / `fntGrading` / `fntFeats` / `fntDetails` (score screen) |
| Pixel scale | HUD text drawn at the original's 1366×768 port scale; on 320×240 the same fonts are used at ×1 or ×0.5 (no new rasterisation) |

## Layout (320×240)
```
┌──────────────────────────────────────────────┐ y=0
│ SCORE 12340          COMBO x4  ▮▮▮▮▯ (timer) │  fntScoreUpdate, aqua/fuchsia pulse, maroon shadow
├──────────────────────────────┬───────────────┤ y=44
│ [weapon sprite ×2]  M16       │  [MASK        │  weapon: in-world weapon sprite (original)
│ AMMO 23/30                    │   PORTRAIT]   │  mask: sprMasksBig frame (original)
├──────────────────────────────┴───────────────┤ y=110
│                MINIMAP / FLOOR MAP           │  imitation (rooms fill in as cleared)
│        or TOUCH-AIM PAD when touch aim is on │  imitation
├────────┬────────┬────────┬───────────────────┤ y=196
│ PAUSE  │ LOCK   │ LOOK   │  MENU             │  48 px tall buttons, fntMenu labels (imitation panels)
└────────┴────────┴────────┴───────────────────┘ y=240
```
Every touch target is at least 48×44 px (about 9.5 mm on a New 3DS XL screen) and has a button equivalent.

## Element → asset map
| Element | Source asset(s) | Status |
|---|---|---|
| Score readout | `fntScoreUpdate`, drawn like `scrScoreDraw` (pulse, shadow, sway) | **Original assets**, new position |
| Combo counter and timer | `fntScoreUpdate`. Timer bar from `global.combotime` | Font original. **Timer bar = imitation** (the original shows the combo as text only) |
| Points popups | `fntPointShow` (`scrPointsDraw`) | **Original**. Stays on the top screen where kills happen |
| Weapon readout | In-world weapon pickup sprite of the held weapon (from the sprite bank) ×2, name in `fntScoreUpdate` | Sprite and font **original**. Using the floor sprite as an icon is a new context (the original has no weapon icons) |
| Ammo | `scrStoryDrawAmmo` layout, `fntScoreUpdate` | **Original** |
| Mask portrait | `sprMasksBig` frame for the current mask | **Original** |
| Mask select screen | `objMaskMenu` / `scrDrawMaskMenu`: `sprMasksBig`, `fntDescription`, `fntUnlock`, locked masks via the original unlock state | **Original** assets, re-laid out for 320×240 with touch (tap a mask, A to confirm) |
| Pause menu | `objPause` / `objPauseUpdated`: `fntMenu`, `fntUnlock` | **Original** fonts and colours. Big touch rows are **imitation** layout |
| Settings / Controls / remap | `fntMenu`, `fntDetails`, palette | **Imitation** (no original settings screen) |
| Level complete / score | `objScoreStats`, `objScoreDetails`, `objLevelComplete`: `fntPointShow`, `fntGrade`, `fntGrading`, `fntFeats`, `fntDetails`, `fntChapter` | **Original**. Grade and points shown on the top screen as the original does; the details list moves to the bottom screen |
| Level title / chapter cards | `objLevelTitle`, `objMCLevelTitle`: `fntChapter`, `fntMenu`, `fntDate` | **Original**, top screen |
| Phone / dialogue | `objPhoneConversation` (its own fonts) | **Original**, top screen |
| Cursor | `sprCursor`, `sprCursorAction` (`objPlayerController`, `objEffector*`) | **Original**, top screen |
| Lock-on marker | Original lock-on draw (to verify in `objPlayerController`) | **Original** if it's a sprite, otherwise imitation |
| Minimap / floor map | Walls from the room's solid objects, cleared rooms tinted aqua, player fuchsia | **Imitation** (no original minimap) |
| Touch-aim pad | Circle and crosshair in aqua/fuchsia with maroon shadow | **Imitation** |
| Touch buttons | Panels in the palette with `fntMenu` labels | **Imitation** |
| Letters / collectibles counter | `sprLetters`, `fntCheckpoint` (`objLetterFound`) | **Original** (shown on the pause screen) |

## Open checks
- Confirm the lock-on marker asset in `objPlayerController`'s draw event when the transpiler output for it is available.
- Weapon name strings come from the original weapon tables; verify their source script when weapons are implemented (slice 6).
- Font licensing: the fonts are part of the game data and are handled exactly like the sprites (extracted, never committed).
