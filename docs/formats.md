# Extracted data formats (v1)

Produced by `tools/extract.py` and read by `src/assets/`. All little-endian and packed. Every file is generated from the user's own game copy and git-ignored. Layouts are guarded by `static_assert` in the C++ headers.

## `romfs:/data/sprites.bin` (`HMSP`)
| Part | Layout |
|---|---|
| Header | `char magic[4]="HMSP"; u16 version=1; u16 npages; u32 nsprites, nframes, strtab_bytes, mask_bytes` |
| Pages × npages | `u16 w, h, group (0=core/resident, 1=room), pad` → texture `romfs:/gfx/pageNNN.t3x` |
| Sprites × nsprites (32 B) | `u32 name_off; u16 w, h; s16 xorig, yorig, bbox_l, bbox_t, bbox_r, bbox_b; u8 colkind, sepmasks; u16 frame_count; u32 first_frame, mask_off (0xFFFFFFFF = none)` |
| Frames × nframes (16 B) | `u16 page (0xFFFF = empty), x, y, w, h; s16 ox, oy (trim offset in the sprite canvas); u16 pad` |
| String table | NUL-terminated sprite names, in project order |
| Masks | For `colkind == 1` sprites: 1 mask (or one per frame if `sepmasks`), each `h` rows of `ceil(w/8)` bytes, MSB = leftmost pixel, set where alpha > `coltolerance` |

Atlas pages: 1024×1024 (last page of a group shrinks to the smallest POT height), RGBA8, lz11-compressed `.t3x` (tex3ds). Frames are alpha-trimmed and packed with a 1 px transparent gutter (skyline packer, `tools/packer.py`). Texture V is flipped (tex3ds stores rows bottom-up): `top = 1 - y/H`.

## `romfs:/data/fonts.bin` (`HMFN`)
`char magic[4]; u16 version, nfonts;` then per font `char name[32]; u16 page, x, y, size, nglyphs;` and `nglyphs × {u16 char, x, y, w, h; s16 shift, offset}`. Glyph x/y are relative to the font image, which sits at (x, y) on `page`.

## `romfs:/data/objects.bin` (`HMOB`)
`char magic[4]; u16 version=1, nobjects;` then `nobjects × {u16 sprite, mask, parent (0xFFFF none); u8 visible, solid, persistent, pad; s32 depth}` (14 B), indexed by object id.

## `romfs:/rooms/<room>.bin` (`HMRM`, version 2)
| Part | Layout |
|---|---|
| Header (28 B) | `char magic[4]; u16 version, width, height, speed; u32 colour; u8 persistent, views_enabled; u16 nviews; u32 ninstances, ntiles` |
| Views (28 B) | `u8 visible, pad; u16 follow_object (0xFFFF none); s16 xview, yview, wview, hview, xport, yport, wport, hport, hborder, vborder, hspeed, vspeed` |
| Instances (32 B) | `u16 object, pad; f32 x, y, xscale, yscale, rotation; u32 colour; s32 code_id (-1 none, else index into code.json rooms[room].instances)` |
| Tiles (36 B) | `u16 background, pad; s32 x, y; u16 xo, yo, w, h; s32 depth; f32 xscale, yscale; u32 colour` |
| Room pages (v2) | `u16 count; u16 page[count]`: non-core atlas pages the room's sprites use (core pages are always resident) |

Room-only sprites are packed room by room (rooms in name order), so a room's sprites share pages: mean 2.4, max 7 room pages per room.

Object, background, sound, room and font ids are indices into the sections of `romfs:/data/names.txt` (`[section] count` followed by one name per line, sorted). The transpiler will use the same order.

## `romfs:/data/sfx.bin` (`HMSF`)
`char magic[4]; u16 version, nsounds;` then `nsounds × {char name[32]; u32 offset, frames; u16 rate, channels; f32 volume}` then 16-byte-aligned interleaved PCM16 data. **Temporary:** replaced by DSP-ADPCM in slice 8.

## Host-only outputs (`build/extract/`)
- `code.json`: room creation code and instance creation code, input for the GML→C++ transpiler.
- `music/`: the original Ogg Vorbis files, unchanged (streamed in slice 8).
- `report.json`: page fill ratios, byte counts, timing.
