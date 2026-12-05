#!/usr/bin/env python3
"""Build assets/demo.gif: what kiyoctl for Windows does to the Kiyo picture.

The camera view is a drawn test chart, not a real camera frame, so no picture
from anyone's camera ends up in the repository. Blur levels follow what the
3x3 sharpness grid measured on a real Kiyo (tilt zone: one side soft;
kick to 232: all soft; 197: even). Needs Pillow; ffmpeg optional for a smaller GIF.

    python3 assets/make-demo.py
"""
import os, subprocess, tempfile
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 900, 500
CAM = (24, 24, 520, 330)          # camera view box (x, y, w, h)
BG, PANEL, FG, DIM = (13, 17, 23), (22, 27, 34), (230, 237, 243), (125, 133, 144)
GREEN, RED, AMBER, BLUE = (63, 185, 80), (248, 81, 73), (210, 153, 34), (121, 192, 255)
HERE = os.path.dirname(os.path.abspath(__file__))


def font(size, bold=False):
    for p in ("/System/Library/Fonts/Menlo.ttc", "/System/Library/Fonts/SFNSMono.ttf"):
        if os.path.exists(p):
            return ImageFont.truetype(p, size, index=1 if bold and p.endswith(".ttc") else 0)
    return ImageFont.load_default()


MONO, MONO_S, MONO_B = font(15), font(12), font(15, True)


def chart():
    """A sharp scene for the camera: a monitor full of text and a focus star."""
    w, h = CAM[2], CAM[3]
    im = Image.new("RGB", (w, h), (36, 40, 46))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((18, 16, w - 18, h - 16), 10, fill=(8, 10, 14), outline=(70, 76, 86), width=3)
    lines = ["Main  Advanced  Boot  Security  Exit",
             "", "BIOS Version        E17K4IMS.110", "Build Date          09/14/2026",
             "CPU Type            Core i7-10750H", "Memory              16384 MB",
             "Boot Mode           UEFI", "Secure Boot         Enabled", "",
             "> Update BIOS from USB drive", "  Load Optimized Defaults", "  Save & Exit"]
    f = font(14)
    for i, t in enumerate(lines):
        d.text((40, 34 + i * 22), t, fill=(200, 210, 220) if i else (121, 192, 255), font=f)
    cx, cy, r = w - 92, h - 92, 56          # Siemens star: sharp edges everywhere
    for k in range(24):
        if k % 2 == 0:
            d.pieslice((cx - r, cy - r, cx + r, cy + r), k * 15, k * 15 + 15, fill=(235, 235, 235))
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(235, 235, 235), width=2)
    return im


SHARP = chart()
NOISE = [Image.effect_noise((CAM[2], CAM[3]), 40).convert("RGB") for _ in range(2)]
BLURS = [SHARP] + [SHARP.filter(ImageFilter.GaussianBlur(r)) for r in (0.8, 1.6, 2.6, 3.8, 5.2)]


def camera(left, right, pix=0, noise=0, tick=0):
    """Blur from `left` at the left edge to `right` at the right edge (0..5): a tilted lens."""
    w, h = SHARP.size
    out = Image.new("RGB", (w, h))
    strip = 4
    for x in range(0, w, strip):
        b = left + (right - left) * x / (w - 1)
        lo = int(b); hi = min(lo + 1, 5); t = b - lo
        a = BLURS[lo].crop((x, 0, x + strip, h)); c = BLURS[hi].crop((x, 0, x + strip, h))
        out.paste(Image.blend(a, c, t), (x, 0))
    if pix > 1:                                     # low-res, blocky webcam picture
        out = out.resize((w // pix, h // pix), Image.BILINEAR).resize((w, h), Image.NEAREST)
    if noise > 0:                                   # sensor noise, changes every frame
        n = NOISE[0]
        out = Image.blend(out, n, min(0.35, noise / 60))
    return out


def grid_values(left, right):
    """3x3 grid numbers in the same scale kiyo-sharp prints (about 60 sharp, single digits soft)."""
    v = []
    for row in range(3):
        for col in range(3):
            b = left + (right - left) * (col + 0.5) / 3
            v.append(max(3, int(62 / (1 + 0.55 * b * b)) - row * 3 + (col == 1) * 4))
    return v


def even(v):
    return min(v) >= 20 and min(v) >= 0.45 * max(v)


# Storyboard. Each step: blur left, blur right, pixel block, noise, focus, status, terminal lines shown, hold
TERM = [
    ("> kiyoctl straight --check   # before", FG),
    ("lens crooked: one side soft, grid uneven", RED),
    ("> build.cmd", FG),
    ("built kiyoctl.exe + kiyo-sharp.exe: no driver, no admin", GREEN),
    ("> kiyoctl straight", FG),
    ("try 1: kick to 232, set 197", DIM),
    ("3x3 grid even (min 78), PASS", GREEN),
    ("lens straight at 197, saved to %USERPROFILE%\\.kiyoctl", GREEN),
]
STORY = []
def scene(n, l, r, pix, noise, focus, status, shown, hold=None):
    STORY.extend([(l, r, pix, noise, focus, status, shown, hold)] * n)

scene(22, 4.2, 1.2, 9, 22, 190, "nodriver", 2)       # before: pixelated, soft, crooked
scene(10, 4.2, 1.2, 9, 22, 190, "nodriver", 3)
for i in range(6):                                   # installing
    scene(1, 4.2, 1.2, 9, 22, 190, "installing", 3)
scene(14, 4.2, 1.2, 9, 22, 190, "crooked", 4)
scene(6, 4.2, 1.2, 9, 22, 190, "crooked", 5)
for i in range(8):                                   # kick to 232: everything soft
    scene(1, 4.2 + 0.8 * i / 7, 1.2 + 3.8 * i / 7, 9, 22, 232, "moving", 6)
for i in range(14):                                  # set 197: picture snaps clean
    t = i / 13
    scene(1, 5.0 * (1 - t), 5.0 * (1 - t), round(9 * (1 - t)), 22 * (1 - t), 197, "moving", 6)
scene(16, 0, 0, 0, 0, 197, "straight", 7)
scene(14, 0, 0, 0, 0, 197, "straight", 8)
scene(40, 0, 0, 0, 0, 197, "straight", 8)


def frame(l, r, pix, noise, focus, status, shown, hold, tick):
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    x, y, w, h = CAM
    im.paste(camera(l, r, pix, noise, tick), (x, y))
    # viewfinder: corners, REC dot, camera name, focus readout
    for cx, cy, sx, sy in ((x, y, 1, 1), (x + w, y, -1, 1), (x, y + h, 1, -1), (x + w, y + h, -1, -1)):
        d.line((cx, cy, cx + 22 * sx, cy), fill=FG, width=3); d.line((cx, cy, cx, cy + 22 * sy), fill=FG, width=3)
    if tick % 12 < 8:
        d.ellipse((x + 14, y + 12, x + 26, y + 24), fill=RED)
    d.text((x + 32, y + 9), "LIVE  Razer Kiyo 1532:0e03", fill=FG, font=MONO_B)
    d.text((x + w - 132, y + 9), f"focus {focus:3d}", fill=AMBER if 178 <= focus <= 195 else BLUE, font=MONO_B)
    # 3x3 sharpness grid over the picture
    v = grid_values(l + pix / 3, r + pix / 3)
    ok = even(v)
    for i, val in enumerate(v if status not in ("nodriver", "installing") else []):
        gx, gy = x + (i % 3) * w // 3, y + (i // 3) * h // 3
        col = GREEN if ok or val >= 0.45 * max(v) else RED
        d.rectangle((gx + 2, gy + 2, gx + w // 3 - 2, gy + h // 3 - 2), outline=col, width=1)
        pass  # Windows grid numbers use another scale; show pass/fail colour only
    # Kiyo Studio side panel
    px = x + w + 20
    d.rounded_rectangle((px, y, W - 24, y + h), 10, fill=PANEL, outline=(48, 54, 61))
    d.text((px + 18, y + 16), "kiyoctl for Windows", fill=FG, font=MONO_B)
    label, col = {"nodriver": ("Lens crooked", RED), "installing": ("Building...", AMBER),
                  "crooked": ("Lens crooked", RED), "moving": ("Straightening", DIM),
                  "straight": ("Lens straight", GREEN)}[status]
    d.ellipse((px + 18, y + 56, px + 32, y + 70), fill=col)
    d.text((px + 42, y + 53), label, fill=col, font=MONO_B)
    d.rounded_rectangle((px + 18, y + 90, W - 42, y + 122), 6, fill=(33, 38, 45), outline=(70, 76, 86))
    d.text((px + 40, y + 98), "kiyoctl straight", fill=FG, font=MONO)
    d.text((px + 18, y + 146), "Focus", fill=DIM, font=MONO_S)
    bx0, bx1, by = px + 18, W - 42, y + 170
    d.rounded_rectangle((bx0, by, bx1, by + 6), 3, fill=(48, 54, 61))
    tz0, tz1 = bx0 + (bx1 - bx0) * 178 / 255, bx0 + (bx1 - bx0) * 195 / 255
    d.rectangle((tz0, by, tz1, by + 6), fill=AMBER)
    kx = bx0 + (bx1 - bx0) * focus / 255
    d.ellipse((kx - 7, by - 4, kx + 7, by + 10), fill=FG)
    d.text((tz0 - 10, by + 14), "tilt zone", fill=AMBER, font=MONO_S)
    if hold is not None:
        d.text((px + 18, y + 220), "Hold", fill=DIM, font=MONO_S)
        n = round(228 * hold / 120)
        d.text((px + 18, y + 238), f"{hold:3d} s live stream", fill=GREEN, font=MONO_B)
        d.text((px + 18, y + 280), f"{n:3d} of {n} frames straight", fill=FG, font=MONO_S)
        d.text((px + 18, y + 298), "match 100%" if n else "match  --", fill=GREEN, font=MONO_B)
        d.rounded_rectangle((px + 18, y + 264, W - 42, y + 270), 3, fill=(48, 54, 61))
        d.rounded_rectangle((px + 18, y + 264, px + 18 + (W - 60 - px) * hold / 120, y + 270), 3, fill=GREEN)
    # terminal
    ty = y + h + 14
    d.rounded_rectangle((x, ty, W - 24, H - 18), 10, fill=PANEL, outline=(48, 54, 61))
    lines = TERM[:shown][-4:]
    if status == "installing":
        lines = lines + [("building" + "." * (tick % 4), DIM)]
    for i, (t, c) in enumerate(lines):
        d.text((x + 16, ty + 10 + i * 22), t, fill=c, font=MONO)
    return im


def main():
    frames = [frame(*s, tick=i) for i, s in enumerate(STORY)]
    out = os.path.join(HERE, "demo.gif")
    with tempfile.TemporaryDirectory() as tmp:
        for i, f in enumerate(frames):
            f.save(os.path.join(tmp, f"f{i:04d}.png"))
        try:
            subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", "10", "-i", os.path.join(tmp, "f%04d.png"),
                            "-vf", "scale=760:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle",
                            "-loop", "0", out], check=True)
        except (OSError, subprocess.CalledProcessError):
            frames[0].save(out, save_all=True, append_images=frames[1:], duration=100, loop=0, optimize=True)
    print(out, os.path.getsize(out), "bytes,", len(frames), "frames")


if __name__ == "__main__":
    main()
