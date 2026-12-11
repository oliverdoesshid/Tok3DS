from PIL import Image, ImageDraw, ImageFont
import os
import wave

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

# ---- the 48x48 Home Menu icon ----
ICON = 48
icon = Image.new("RGB", (ICON, ICON), (10, 10, 15))
d = ImageDraw.Draw(icon)
d.rounded_rectangle([1, 1, ICON - 2, ICON - 2], radius=8, fill=(16, 16, 22))
# the two TikTok bars, with the offset that makes them famous
d.rounded_rectangle([11, 9, 17, 39], radius=3, fill=(37, 244, 238))
d.rounded_rectangle([16, 9, 22, 34], radius=3, fill=(254, 44, 85))
# a play mark
d.polygon([(26, 17), (26, 31), (37, 24)], fill=(245, 245, 250))
icon.save("icon.png")
print("saved icon.png")

# ---- the 256x128 banner ----
W, H = 256, 128
img = Image.new("RGB", (W, H), (12, 12, 18))
d = ImageDraw.Draw(img)
for y in range(H):
    t = y / (H - 1)
    d.line([(0, y), (W, y)], fill=(int(12 + 10 * t), int(12 + 10 * t), int(18 + 12 * t)))

# a phone, left side, with a tall video card and a play mark
x0, y0, x1, y1 = 16, 12, 104, 116
d.rounded_rectangle([x0, y0, x1, y1], radius=10, fill=(8, 8, 12), outline=(60, 60, 78), width=2)
d.rounded_rectangle([x0 + 6, y0 + 6, x1 - 6, y1 - 6], radius=6, fill=(26, 26, 36))
d.rectangle([x0 + 6, y0 + 6, x1 - 6, y0 + 26], fill=(37, 244, 238))
d.rectangle([x0 + 6, y0 + 78, x1 - 6, y1 - 6], fill=(254, 44, 85))
d.ellipse([x0 + 30, y0 + 40, x0 + 64, y0 + 74], fill=(255, 255, 255))
d.polygon([(x0 + 42, y0 + 48), (x0 + 42, y0 + 66), (x0 + 56, y0 + 57)], fill=(12, 12, 18))
# sound off: a small cross over a note
d.line([(x0 + 72, y0 + 30), (x0 + 86, y0 + 44)], fill=(255, 255, 255), width=3)
d.line([(x0 + 86, y0 + 30), (x0 + 72, y0 + 44)], fill=(255, 255, 255), width=3)

font = ImageFont.load_default()


def ptext(pos, s, fill, max_w, max_scale=5):
    w1 = int(font.getlength(s)) + 1
    scale = min(max_scale, max(1, max_w // w1))
    t = Image.new("RGB", (w1 + 2, 20), (0, 0, 0))
    td = ImageDraw.Draw(t)
    td.text((1, 0), s, font=font, fill=(255, 255, 255))
    bbox = t.getbbox()
    t = t.crop(bbox)
    t = t.resize((t.width * scale, t.height * scale), Image.NEAREST)
    mask = t.convert("L")
    img.paste(Image.new("RGB", t.size, fill), (pos[0], pos[1]), mask)
    return t.size


ptext((120, 26), "TIKTOK", (245, 245, 250), 124)
ptext((120, 62), "3DS", (37, 244, 238), 124)
ptext((120, 98), "NEW 3DS", (254, 44, 85), 124, 2)
img.save("resources/banner.png")
print("saved banner.png")

# 1 second of silence: the Home Menu wants an audio file for the banner.
with wave.open("resources/banner.wav", "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(44100)
    w.writeframes(b"\0" * 44100 * 2 * 2)
print("saved banner.wav")
