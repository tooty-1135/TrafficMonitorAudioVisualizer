"""產生插件圖示 src/res/AudioVisualizer.ico。

圓角方塊（底部 #3FA9F5 → 頂部 #B44CFF，與頻譜預設漸層相同）+ 四根白色頻譜長條。
含 16、20、24、32、40、48、64 px，32-bit BGRA（直線 alpha），以 4×4 超取樣抗鋸齒。

只用標準函式庫：python tools/make_icon.py
"""

import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "src", "res", "AudioVisualizer.ico")

SIZES = [16, 20, 24, 32, 40, 48, 64]
SS = 4  # 每軸超取樣數

BOTTOM = (0x3F, 0xA9, 0xF5)
TOP = (0xB4, 0x4C, 0xFF)
BAR_LEVELS = [0.50, 0.95, 0.70, 0.80]


def inside_round_rect(x, y, x0, y0, x1, y1, r):
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    cx = min(max(x, x0 + r), x1 - r)
    cy = min(max(y, y0 + r), y1 - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def render(size):
    """回傳 top-down 的 (r, g, b, a) 列表，直線 alpha。"""
    radius = size * 0.22
    inner_l, inner_r = size * 0.20, size * 0.80
    inner_t, inner_b = size * 0.22, size * 0.80
    n = len(BAR_LEVELS)
    slot = (inner_r - inner_l) / n
    bar_w = slot * 0.62

    pixels = []
    for py in range(size):
        for px in range(size):
            acc = [0.0, 0.0, 0.0, 0.0]  # 預乘
            for sy in range(SS):
                for sx in range(SS):
                    x = px + (sx + 0.5) / SS
                    y = py + (sy + 0.5) / SS
                    if not inside_round_rect(x, y, 0, 0, size, size, radius):
                        continue
                    t = y / size  # 0 = 頂部
                    color = [TOP[i] * (1 - t) + BOTTOM[i] * t for i in range(3)]
                    for i, level in enumerate(BAR_LEVELS):
                        bx0 = inner_l + slot * i + (slot - bar_w) / 2
                        by0 = inner_b - (inner_b - inner_t) * level
                        if bx0 <= x <= bx0 + bar_w and by0 <= y <= inner_b:
                            color = [255, 255, 255]
                            break
                    for i in range(3):
                        acc[i] += color[i]
                    acc[3] += 1
            samples = SS * SS
            a = acc[3] / samples
            if acc[3] > 0:
                rgb = [round(acc[i] / acc[3]) for i in range(3)]
            else:
                rgb = [0, 0, 0]
            pixels.append((rgb[0], rgb[1], rgb[2], round(a * 255)))
    return pixels


def ico_image(size):
    pixels = render(size)
    xor = bytearray()
    for row in range(size - 1, -1, -1):  # BMP 由下而上
        for col in range(size):
            r, g, b, a = pixels[row * size + col]
            xor += bytes((b, g, r, a))
    mask_row = ((size + 31) // 32) * 4
    and_mask = bytes(mask_row * size)
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(xor) + len(and_mask), 0, 0, 0, 0)
    return header + bytes(xor) + and_mask


def main():
    images = [ico_image(s) for s in SIZES]
    out = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for size, data in zip(SIZES, images):
        dim = 0 if size >= 256 else size
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for data in images:
        out += data
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(out)
    print(f"wrote {os.path.normpath(OUT)} ({len(out)} bytes)")


if __name__ == "__main__":
    main()
