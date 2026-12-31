#!/usr/bin/env python3
"""A pretend console full of made-up games with drawn covers, for tests and pictures:  demo.py FOLDER [lab]      (needs Pillow; ffmpeg for a video)"""
import json, os, random, shutil, subprocess, sys, time  # noqa: E401
from pathlib import Path
from xml.sax.saxutils import escape
from PIL import Image, ImageDraw, ImageFilter, ImageFont
HERE = Path(__file__).resolve().parent
OUT = Path(sys.argv[1]).resolve()
SEEN = os.environ.get("DEMO_AT", str(OUT))      # where the menu finds the folder (run.sh: /w/test/demo)
FONT = str(HERE.parent / "es/resources/Roboto-Bold.ttf")
# name, console, scene, colours (sky top, sky bottom, near, light), days since played, favourite
GAMES = [
    ("Lantern Harbor", "psx", "sea", ("#1b2450", "#e8875a", "#101735", "#ffd98a"), 0, 1), ("Iron Meadow", "psx", "hills", ("#2c4a3e", "#d9c27a", "#16291f", "#fff1b8"), 3, 0),
    ("Night Train 88", "psx", "city", ("#120c2e", "#a03a7a", "#0a0719", "#ffcf5a"), 8, 1), ("Glass Desert", "psx", "dunes", ("#5a2a4a", "#f2a65a", "#7a3324", "#ffe9c2"), None, 0),
    ("Moss Kingdom", "gba", "hills", ("#4aa3c7", "#d8f0c0", "#2f7a3a", "#ffffff"), 1, 1), ("Tin Fox", "gba", "city", ("#e2703a", "#f7d08a", "#5a2a1a", "#fff4d0"), 2, 0),
    ("Star Courier", "gba", "space", ("#05061a", "#2a2f7a", "#0f1236", "#7fe0ff"), 5, 1), ("Pocket Orchard", "gba", "hills", ("#7ac6e8", "#fbe3ef", "#c75a7a", "#ffffff"), None, 0),
    ("Deep Signal", "snes", "sea", ("#02222e", "#0f7a80", "#01151d", "#b8fff0"), 12, 0), ("Castle of Ash", "snes", "castle", ("#2a0f14", "#c7502f", "#12070a", "#ffd27a"), 6, 1),
    ("Rocket Parade", "snes", "space", ("#1a0f3a", "#7a3ac7", "#0e0822", "#ffe46a"), None, 0), ("Winter Relay", "snes", "hills", ("#6a8fc0", "#eef4ff", "#3a5a8a", "#ffffff"), None, 0),
    ("Harbor Cats", "nes", "sea", ("#3a6ac0", "#a8dcff", "#1f3a6a", "#fff6c0"), 20, 0), ("Maze Baker", "nes", "maze", ("#3a1f12", "#c78a4a", "#1f0f08", "#ffe2a8"), None, 1),
    ("Bolt Runner", "nes", "city", ("#0f2a3a", "#3ac7b0", "#07161f", "#f6ff8a"), None, 0), ("Cave Radio", "GB", "maze", ("#1f3a1f", "#8ab05a", "#0f1f0f", "#e2f2b0"), 30, 0),
    ("Paper Dragon", "GB", "castle", ("#4a5a2a", "#d2dc9a", "#25301a", "#f8ffd8"), None, 0), ("Comet Café", "arcade", "space", ("#200a2a", "#d03a6a", "#12051a", "#ffd0e0"), 9, 1),
    ("Turbo Lagoon", "arcade", "sea", ("#0a5a8a", "#5ae0d0", "#063a5a", "#fffbd0"), None, 0), ("Neon Orchard", "arcade", "city", ("#0a0a24", "#3a5af0", "#050514", "#ff7ae0"), None, 0),
    ("Clockwork Tide", "nds", "castle", ("#123a4a", "#e0b06a", "#0a1f28", "#fff0c8"), 14, 0), ("Kite Season", "nds", "hills", ("#3a8ad0", "#ffe0b0", "#4a7a3a", "#ffffff"), None, 1),
    ("Mars Gardener", "ports", "dunes", ("#3a1420", "#e06a3a", "#4a1a14", "#ffe0c0"), 4, 0), ("Quiet Orbit", "ports", "space", ("#04121f", "#1f6a8a", "#030b14", "#d8f6ff"), None, 0)]
NAMES = {"psx": "PlayStation", "gba": "Game Boy Advance", "snes": "Super Nintendo", "nes": "Nintendo", "GB": "Game Boy", "arcade": "Arcade", "nds": "Nintendo DS", "ports": "Ports"}


def rgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def scene(kind, colours, w, h, seed, shift=0.0):
    """One landscape. shift moves the near parts, for the video."""
    r = random.Random(seed)
    top, low, near, light = map(rgb, colours)
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        d.line((0, y, w, y), mix(top, low, min(1, y / (h * .72))))
    if kind in ("space", "city", "castle") or sum(top) < 180:
        for _ in range(w * h // 1800 + 20):
            x, y, s = r.random() * w, r.random() * h * (1 if kind == "space" else .5), r.choice((1, 1, 2)) * w / 500
            d.ellipse((x, y, x + s, y + s), mix(low, light, .5 + r.random() / 2))
    glow = Image.new("L", (w, h))
    cx, cy, R = w * r.uniform(.3, .7), h * r.uniform(.42, .5), w * r.uniform(.12, .2)
    ImageDraw.Draw(glow).ellipse((cx - R * 1.7, cy - R * 1.7, cx + R * 1.7, cy + R * 1.7), 150)
    im.paste(Image.new("RGB", (w, h), light), mask=glow.filter(ImageFilter.GaussianBlur(R * .8)))
    d.ellipse((cx - R, cy - R, cx + R, cy + R), light)
    if kind == "space":
        d.arc((cx - R * 2, cy - R * .6, cx + R * 2, cy + R * .6), 160, 380, mix(light, low, .3), max(2, w // 60))
        x, y, s = w * (.3 + shift % .6), h * .68, w * .11
        d.polygon([(x, y - s), (x + s * .55, y + s * .7), (x, y + s * .35), (x - s * .55, y + s * .7)], light)
        d.polygon([(x - s * .2, y + s * .5), (x + s * .2, y + s * .5), (x, y + s * 1.3)], mix(light, low, .6))
        return im
    for k in range(4):   # layers, far to near
        c, base, step = mix(low, near, .25 + .25 * k), h * (.52 + .12 * k), w / (7 - k)
        off = -(shift * w * (.2 + .3 * k)) % step
        pts = [(-step * 2, h)]
        rr = random.Random(seed * 10 + k)
        up = [rr.uniform(.02, .16) * h for _ in range(9)]
        i, x = 0, -step * 2 + off
        while x < w + step * 2:
            a = up[(i - int(shift * w * (.2 + .3 * k) // step)) % 9]
            if kind == "city":
                pts += [(x, base - a * 1.6), (x + step * .8, base - a * 1.6), (x + step * .8, base)]
            elif kind == "castle":
                pts += [(x, base), (x, base - a * 1.5), (x + step * .2, base - a * 1.5 - step * .4), (x + step * .4, base - a * 1.5), (x + step * .4, base)]
            elif kind == "sea":
                pts += [(x, base + h * .06), (x + step / 2, base + h * .06 - a * .18)]
            else:
                pts += [(x + step * j / 6, base - a * (1 - abs(j / 3 - 1) ** (1.2 if kind == "dunes" else 2))) for j in range(6)]
            x += step
            i += 1
        d.polygon(pts + [(w * 2, h), (w * 2, h * 2), (-w, h * 2)], c)
        if kind == "city":
            for _ in range(26):
                x, y, s = rr.random() * w, base - rr.random() * h * .12 + h * .05, w / 110
                if im.getpixel((min(w - 1, int(x)), min(h - 1, int(y)))) == c:
                    d.rectangle((x, y, x + s, y + s * 1.6), mix(c, light, .75))
    if kind == "maze":
        s = w / 9
        for a in range(10):
            for b in range(int(h / s) + 1):
                if r.random() < .5:
                    d.line((a * s, b * s, a * s + s, b * s), mix(near, low, .5), max(2, w // 70))
                else:
                    d.line((a * s, b * s, a * s, b * s + s), mix(near, low, .5), max(2, w // 70))
    if kind == "sea":
        x, y, s = w * (.3 + shift % .5), h * .63, w * .12
        d.polygon([(x - s, y), (x + s, y), (x + s * .6, y + s * .45), (x - s * .6, y + s * .45)], near)
        d.polygon([(x, y - s * 1.5), (x, y - s * .1), (x + s * .8, y - s * .1)], light)
    return im


def title(im, name, size, y, light, shade):
    d = ImageDraw.Draw(im)
    lines, words = [], name.split()
    while words:
        lines.append(words.pop(0))
        while words and len(lines[-1]) + len(words[0]) < 8:
            lines[-1] += " " + words.pop(0)
    f = ImageFont.truetype(FONT, size)
    while max(d.textlength(t.upper(), f) for t in lines) > im.width * .88:
        size -= 1
        f = ImageFont.truetype(FONT, size)
    for i, t in enumerate(lines):
        x = (im.width - d.textlength(t.upper(), f)) / 2
        d.text((x + size / 14, y + i * size * 1.02 + size / 14), t.upper(), shade, f)
        d.text((x, y + i * size * 1.02), t.upper(), light, f)


def shot(kind, colours, seed, shift=0.0):
    """The game itself: few colours, big pixels."""
    im = scene(kind, colours, 320, 240, seed, shift).resize((160, 120), Image.BILINEAR).quantize(24).convert("RGB")
    d = ImageDraw.Draw(im)
    light, near = rgb(colours[3]), rgb(colours[2])
    x, y = 58, 92 - int(abs((shift * 9) % 2 - 1) * 10)
    d.rectangle((0, 102, 160, 120), near)
    for i in range(-1, 11):
        d.rectangle(((i * 16 - int(shift * 300) % 16), 102, (i * 16 - int(shift * 300) % 16) + 14, 104), mix(near, light, .4))
    d.rectangle((x, y, x + 7, y + 9), light)
    d.rectangle((x + 1, y - 5, x + 6, y - 1), mix(light, near, .3))
    d.rectangle((6, 6, 46, 10), near)
    d.rectangle((7, 7, 34, 9), light)
    return im.resize((640, 480), Image.NEAREST)


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    now, systems, rows = time.time(), [], {k: [] for k in NAMES}
    for n, (name, sid, kind, colours, ago, fav) in enumerate(GAMES):
        img = OUT / "roms" / sid / "images"
        img.mkdir(parents=True, exist_ok=True)
        size = (420, 420) if sid in ("psx", "GB") else (420, 588)
        c = scene(kind, colours, *size, n + 5)
        title(c, name, 74, size[1] * .07, rgb(colours[3]), rgb(colours[2]))
        c.save(img / f"{name}-thumb.png")
        shot(kind, colours, n + 5).save(img / f"{name}-image.png")
        m = Image.new("RGBA", (560, 190))
        title(m, name, 84, 6, rgb(colours[3]) + (255,), rgb(colours[2]) + (255,))
        m.save(img / f"{name}-marquee.png")
        ext = ".sh" if sid == "ports" else ".zip"
        (OUT / "roms" / sid / (name + ext)).write_bytes(b"x")
        x = f"<game><path>./{escape(name + ext)}</path><name>{escape(name)}</name>" + "".join(f"<{t}>./images/{escape(name)}-{k}.png</{t}>" for t, k in (("image", "image"), ("thumbnail", "thumb"), ("marquee", "marquee")))
        if n == 0:
            x += "<desc>The lamps of the old harbor went out one by one. Take the last boat, find who put them out, and light the way home before the tide turns.</desc><video>./videos/v.mp4</video><rating>0.8</rating><releasedate>19980412T000000</releasedate><genre>Adventure</genre><players>1</players>"
        if ago is not None:
            x += f"<lastplayed>{time.strftime('%Y%m%dT%H%M%S', time.localtime(now - ago * 86400 - 3000))}</lastplayed><playcount>{9 - min(8, ago // 3)}</playcount><gametime>{36000 // (ago + 1)}</gametime>"
        rows[sid].append(x + ("<favorite>true</favorite>" if fav else "") + "</game>")
    for sid, full in NAMES.items():
        roms = OUT / "roms" / sid
        (roms / "gamelist.xml").write_text('<?xml version="1.0"?>\n<gameList>\n' + "\n".join(rows[sid]) + "\n</gameList>")
        cmd = "bash %ROM%" if sid == "ports" else "/usr/local/bin/%EMULATOR% -L /cores/%CORE%.so %ROM%"
        cores = "" if sid == "ports" else '<emulators><emulator name="retroarch"><cores><core>a</core><core>b</core></cores></emulator></emulators>'
        systems.append(f"<system><name>{sid}</name><fullname>{full}</fullname><path>{SEEN}/roms/{sid}</path><extension>.zip .sh</extension><command>{cmd}</command>{cores}<platform>{sid}</platform><theme>{sid}</theme></system>")
    es = OUT / ".emulationstation"
    (es / "collections").mkdir(parents=True)
    (es / "es_systems.cfg").write_text("<systemList>\n" + "\n".join(systems) + "\n</systemList>")
    keys = {"up": 1073741906, "down": 1073741905, "left": 1073741904, "right": 1073741903, "a": 97, "b": 98, "x": 120, "y": 121, "start": 13, "select": 32, "leftshoulder": 49, "rightshoulder": 50, "lefttrigger": 51, "righttrigger": 52}
    (es / "es_input.cfg").write_text('<?xml version="1.0"?><inputList><inputConfig type="keyboard" deviceName="Keyboard" deviceGUID="-1">' + "".join(f'<input name="{k}" type="key" id="{v}" value="1"/>' for k, v in keys.items()) + "</inputConfig></inputList>")
    (es / "es_settings.cfg").write_text('<?xml version="1.0"?><bool name="ShowHelpPrompts" value="true"/><bool name="SplashScreen" value="false"/><int name="ScreenSaverTime" value="300000"/><string name="ScreenSaverBehavior" value="black"/>')
    (es / "collections" / "custom-Rainy days.cfg").write_text("\n".join(f"{SEEN}/roms/{s}/{n}.zip" for n, s, *_ in GAMES[4:9] if s != "ports"))
    first, kind, colours = OUT / "roms/psx", GAMES[0][2], GAMES[0][3]
    for file, ago, at in (("Lantern Harbor.state", .1, .5), ("Lantern Harbor.state1", 1.4, .9), ("Lantern Harbor.state.auto", 5, 1.3)):
        (first / file).write_bytes(b"state")
        shot(kind, colours, 5, at).save(first / (file + ".png"))
        os.utime(first / file, (now - ago * 86400,) * 2)
    (first / "videos").mkdir()
    if shutil.which("ffmpeg"):
        frames = OUT / "frames"
        frames.mkdir()
        for i in range(90):
            shot(kind, colours, 5, i / 45).save(frames / f"{i:03}.png")
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-r", "15", "-i", str(frames / "%03d.png"), "-pix_fmt", "yuv420p", str(first / "videos/v.mp4")], check=True)
        shutil.rmtree(frames)
    if "lab" in sys.argv:
        (OUT / "homelab-retro").mkdir()
        (OUT / "homelab-retro/retro-sync-state.json").write_text(json.dumps({"token": "x", "playtime": {}}))


main()
