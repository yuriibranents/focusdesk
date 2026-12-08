#!/usr/bin/env python3
"""Генератор растрових шрифтів FocusDesk (1 біт на піксель, моноширинні, з українською кирилицею).

Запуск:   python tools/gen_font.py components/display
          python tools/gen_font.py components/display --preview /tmp/preview.png
Потрібно: pip install pillow  і TTF-шрифт DejaVu Sans Mono Bold (є в Linux; у Windows
          вкажіть шлях через змінну FONT_TTF або параметр --ttf).

Порядок гліфів (має збігатися з glyph_index() у display.c):
  0..94    ASCII 0x20..0x7E
  95..158  кирилиця U+0410..U+044F  (А-Я, а-я)
  159..    додаткові символи EXTRAS (є, і, ї, ґ, °, – …)
"""
import os, sys
from PIL import Image, ImageDraw, ImageFont

EXTRAS = [0x0404, 0x0406, 0x0407, 0x0454, 0x0456, 0x0457, 0x0490, 0x0491, 0x00B0, 0x2013, 0x2026]
CODEPOINTS = list(range(0x20, 0x7F)) + list(range(0x410, 0x450)) + EXTRAS
FONTS = [  # ім'я, ширина клітинки, висота, розмір шрифту в пікселях
    ("font8x16", 8, 16, 13),
    ("font16x32", 16, 32, 26),
]
THRESHOLD = 110
CANDIDATES = [
    os.environ.get("FONT_TTF", ""),
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
    "C:/Windows/Fonts/DejaVuSansMono-Bold.ttf",
    "/Library/Fonts/DejaVuSansMono-Bold.ttf",
]


def find_ttf(arg):
    for p in ([arg] if arg else []) + CANDIDATES:
        if p and os.path.exists(p):
            return p
    sys.exit("Не знайдено DejaVuSansMono-Bold.ttf. Вкажіть --ttf <шлях>")


def render(font, ch, w, h):
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    asc, desc = font.getmetrics()
    base = (h - (asc + desc)) // 2 + asc
    x = max(0, (w - round(font.getlength(ch))) // 2)
    d.text((x, base), ch, font=font, fill=255, anchor="ls")
    return img


def pack(img):
    w, h = img.size
    bpr = (w + 7) // 8
    out = []
    for y in range(h):
        for bx in range(bpr):
            b = 0
            for bit in range(8):
                x = bx * 8 + bit
                if x < w and img.getpixel((x, y)) >= THRESHOLD:
                    b |= 0x80 >> bit
            out.append(b)
    return out


def main():
    args = sys.argv[1:]
    ttf_arg = None
    preview = None
    if "--ttf" in args:
        i = args.index("--ttf"); ttf_arg = args[i + 1]; del args[i:i + 2]
    if "--preview" in args:
        i = args.index("--preview"); preview = args[i + 1]; del args[i:i + 2]
    outdir = args[0] if args else "."
    ttf = find_ttf(ttf_arg)
    print("Шрифт:", ttf)

    c_lines = ['// АВТОМАТИЧНО ЗГЕНЕРОВАНО tools/gen_font.py. Не редагуйте вручну.',
               '#include "font_data.h"', '',
               'const uint16_t font_extras[FONT_NUM_EXTRAS] = {',
               "    " + ", ".join("0x%04X" % c for c in EXTRAS), '};', '']
    all_bits = {}
    for name, w, h, size in FONTS:
        font = ImageFont.truetype(ttf, size)
        data = []
        for cp in CODEPOINTS:
            data += pack(render(font, chr(cp), w, h))
        all_bits[name] = (w, h, data)
        c_lines.append("// %s: %dx%d, %d гліфів, %d байт" % (name, w, h, len(CODEPOINTS), len(data)))
        c_lines.append("const uint8_t %s_data[] = {" % name)
        for i in range(0, len(data), 16):
            c_lines.append("    " + ", ".join("0x%02X" % b for b in data[i:i + 16]) + ",")
        c_lines += ["};", ""]

    h_lines = ['// АВТОМАТИЧНО ЗГЕНЕРОВАНО tools/gen_font.py. Не редагуйте вручну.',
               '#pragma once', '#include <stdint.h>', '',
               '#define FONT_NUM_GLYPHS %d' % len(CODEPOINTS),
               '#define FONT_EXTRA_BASE %d' % (95 + 64),
               '#define FONT_NUM_EXTRAS %d' % len(EXTRAS),
               'extern const uint16_t font_extras[FONT_NUM_EXTRAS];']
    for name, *_ in FONTS:
        h_lines.append("extern const uint8_t %s_data[];" % name)

    os.makedirs(outdir, exist_ok=True)
    open(os.path.join(outdir, "font_data.c"), "w", encoding="utf-8").write("\n".join(c_lines) + "\n")
    open(os.path.join(outdir, "include", "font_data.h") if os.path.isdir(os.path.join(outdir, "include"))
         else os.path.join(outdir, "font_data.h"), "w", encoding="utf-8").write("\n".join(h_lines) + "\n")
    print("Записано font_data.c / font_data.h у", outdir)

    if preview:  # перегляд PNG із побітних даних (перевіряє, що в масивах саме те, що треба)
        lines = ["Привіт, Фокус! 0123456789", "Чуєш їх, доцю, га? Є ґ І ї", "Сидіння 59:59 Задача 15°"]
        index = {cp: i for i, cp in enumerate(CODEPOINTS)}
        sheet = Image.new("RGB", (480, 330), (20, 20, 20))
        y = 6
        for name, (w, h, data) in all_bits.items():
            bpr, gsz = (w + 7) // 8, ((w + 7) // 8) * h
            for line in lines:
                x = 6
                for ch in line:
                    g = data[index[ord(ch)] * gsz:(index[ord(ch)] + 1) * gsz]
                    for gy in range(h):
                        for gx in range(w):
                            if g[gy * bpr + gx // 8] & (0x80 >> (gx % 8)):
                                sheet.putpixel((x + gx, y + gy), (240, 240, 240))
                    x += w
                y += h + 4
        sheet = sheet.resize((960, 660), Image.NEAREST)
        sheet.save(preview)
        print("Превʼю:", preview)


if __name__ == "__main__":
    main()
