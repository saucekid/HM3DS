# Decisions

## First launch after installing (relaunch for the 124 MB mode)
- The CIA asks for the New 3DS's 124 MB mode (`SystemModeExt` in `meta/hm3ds.rsf`), but the console applies it
  only when the system itself launches the title. FBI's "launch" right after installing starts it in a smaller
  mode, where the full 32-bit atlas pages don't fit in linear memory. Ported from BR3DS: on a New 3DS with under
  90 MB of application memory, `main` relaunches the title once through the system (`aptSetChainloaderToSelf`),
  which comes back up in the 124 MB mode. `sdmc:/3ds/hm3ds/relaunch.flag` stops a loop if even the relaunch gets
  the small mode; it is removed on every start that goes on.
- If the relaunch doesn't help (or a .3dsx runs in a small launcher mode), a New 3DS keeps its 804 MHz speedup and
  full frame rate but loads 16-bit pages like the Old 3DS (`gfx::lowMemory`). The 30 fps half rate now depends
  only on the model, not on `lowMemory`.
- The heap layout already matched BR3DS's other startup fix: the regular heap is fixed and the linear heap gets the
  rest, so startup can't panic before `main` in a smaller mode. `main.cpp` replaces libctru's
  `__system_allocateHeaps` to pick the heap by mode: 14 MiB normally, 8 MiB when under 80 MiB is left (Old 3DS,
  ~5 MiB in use), leaving linear ~45 MiB there.

## Old 3DS
- Screens redraw at 30 fps while the game steps at 60; skipped frames still run draw events with nothing built
  for the screens, so GML state set in Draw and draws into surfaces (gore) stay right.
- Smaller GPU command buffer (2x default; peak use was ~2% of 8x) and vertex buffers (49k each; busiest rooms
  ~21k), so the police station fits in a real Old 3DS's linear memory (37 MiB in use).
- The music thread skips core 2, which an Old 3DS doesn't have (asking for it crashed Azahar).
- Tested only in Azahar's Old 3DS mode (at 100% and 50% CPU): ~30 fps on the disco floor and police station.
