"""Build-time HOME Menu art from the user's own copy of the game (never committed).

Takes the game's English logo sprite (sprEuroHotlineMiamiLogo), scales it up with nearest-neighbour
so the pixel art stays crisp, and gives it depth by stacking darker offset copies under it (the same
extrusion trick the game's title screen uses for its logo). Writes:
  <out>/icon.png    48x48  SMDH icon: the rooster mask (sprMasksBig frame 0)
  <out>/banner.png  256x128 banner image (for bannertool, if installed)

Usage: python tools/make_icon.py <gmx project dir> <out dir>
"""
import os
import sys

from PIL import Image

LOGO = "sprEuroHotlineMiamiLogo_0.png"
MASK = "sprMasksBig_0.png"  # the rooster mask, as on the mask-select screen


def gradient(w, h, top, bottom):
    img = Image.new("RGBA", (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(int(top[i] * (1 - t) + bottom[i] * t) for i in range(3)) + (255,)
        for x in range(w):
            px[x, y] = c
    return img


def extruded(logo, scale, depth, step):
    """Logo scaled by `scale` (nearest), with `depth` darker copies stacked down-right by `step` px."""
    big = logo.resize((logo.width * scale, logo.height * scale), Image.NEAREST)
    alpha = big.split()[3]
    w, h = big.width + depth * step, big.height + depth * step
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    for k in range(depth, 0, -1):  # back to front: deep purple to magenta
        t = k / depth
        shade = (int(60 + 120 * (1 - t)), int(10 + 10 * (1 - t)), int(80 + 60 * (1 - t)), 255)
        layer = Image.new("RGBA", big.size, shade)
        layer.putalpha(alpha)
        out.alpha_composite(layer, (k * step, k * step))
    out.alpha_composite(big, (0, 0))
    return out


def place(canvas, art):
    x = (canvas.width - art.width) // 2
    y = (canvas.height - art.height) // 2
    canvas.alpha_composite(art, (max(0, x), max(0, y)))
    return canvas


def main():
    proj, out = sys.argv[1], sys.argv[2]
    src = os.path.join(proj, "sprites", "images", LOGO)
    if not os.path.exists(src):
        print("make_icon: logo sprite not found, keeping the default icon")
        return
    logo = Image.open(src).convert("RGBA")
    bbox = logo.getbbox()
    if bbox:
        logo = logo.crop(bbox)
    os.makedirs(out, exist_ok=True)

    sky_top, sky_bottom = (24, 4, 40), (120, 16, 90)  # night-to-neon gradient behind the logo
    # 48x48 icon: the rooster mask (first frame of the big mask-select sprite), fitted to 44 px.
    icon = Image.new("RGBA", (48, 48), (0, 0, 0, 255))  # plain black behind the mask
    mask_src = os.path.join(proj, "sprites", "images", MASK)
    if os.path.exists(mask_src):
        mask = Image.open(mask_src).convert("RGBA")
        if mask.getbbox():
            mask = mask.crop(mask.getbbox())
        k = 44 / max(mask.width, mask.height)
        mask = mask.resize((max(1, round(mask.width * k)), max(1, round(mask.height * k))), Image.LANCZOS)
        place(icon, mask)
    else:  # fall back to the logo
        scale = max(1, min((47 - 1) // logo.width, (47 - 1) // logo.height))
        place(icon, extruded(logo, scale, depth=1, step=1))
    icon.save(os.path.join(out, "icon.png"))

    # 256x128 banner
    scale = max(1, min((240 - 12) // logo.width, (112 - 12) // logo.height))
    # transparent background (the HOME Menu theme shows through); a deeper extrusion for depth
    scale = max(1, min((240 - 20) // logo.width, (112 - 20) // logo.height))
    banner = place(Image.new("RGBA", (256, 128), (0, 0, 0, 0)), extruded(logo, scale, depth=10, step=2))
    banner.save(os.path.join(out, "banner.png"))
    # Banner sound: 3 s of the title music from the user's copy (cut with ffmpeg, faded in/out),
    # played when the icon is selected on the HOME Menu. Falls back to silence.
    import shutil
    import subprocess
    import wave
    wav = os.path.join(out, "banner.wav")
    music = sys.argv[3] if len(sys.argv) > 3 else ""
    ffmpeg = os.environ.get("FFMPEG") or shutil.which("ffmpeg")
    if not ffmpeg:  # devkitPro's shell often lacks the Windows PATH: look where WinGet installs ffmpeg
        import glob
        base = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~/AppData/Local")
        found = sorted(glob.glob(os.path.join(base, "Microsoft", "WinGet", "Packages", "*FFmpeg*", "*", "bin", "ffmpeg.exe")))
        ffmpeg = found[-1] if found else None
    cut = False
    if music and os.path.exists(music) and ffmpeg:
        # 97.5 s: the track's main hook (the most-repeated 3 s window by spectral self-similarity; it
        # recurs at ~103 s and ~217-248 s), more recognisable than the intro build-up.
        r = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-ss", "97.5", "-t", "3", "-i", music,
                            "-af", "afade=t=in:d=0.15,afade=t=out:st=2.4:d=0.6", "-ac", "2", "-ar", "32000",
                            "-sample_fmt", "s16", wav])
        cut = r.returncode == 0 and os.path.exists(wav)
    if not cut:
        with wave.open(wav, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(22050)
            w.writeframes(b"\0\0" * 11025)
    print("make_icon: banner sound " + ("from " + os.path.basename(music) if cut else "silent"))
    print(f"make_icon: icon.png, banner.png, banner.wav from {LOGO} ({logo.width}x{logo.height})")


if __name__ == "__main__":
    main()
