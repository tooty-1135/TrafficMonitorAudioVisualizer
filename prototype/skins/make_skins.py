"""產生主視窗切片測試皮膚（規格第 8 節 #8 #9 #10）。

輸出兩個皮膚資料夾到本腳本旁：
  AV切片測試-BMP   24-bit BMP 背景（主視窗走 GDI 雙緩衝）
  AV切片測試-PNG   32-bit PNG 背景（主視窗走 UpdateLayeredWindow + alpha）

版面（96 DPI 單位，text_height = 20）：
  layout_l：上片 y=6、下片 y=28 → 間隙 2 px；另有 AVProbe 與內建的上傳／下載
  layout_s：上片 y=4、下片 y=24 → 間隙 0 px
切換詳細／精簡模式（主視窗右鍵 →「顯示更多資訊」）即可測試兩種間隙。

只用標準函式庫：python make_skins.py
"""

import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))

W = 300
H_L = 74
H_S = 48

# 切片區域（用於畫參考框與透明帶）
SLICE_X, SLICE_W = 6, 180
LAYOUT_L = {"top_y": 6, "bottom_y": 28, "probe_y": 50}
LAYOUT_S = {"top_y": 4, "bottom_y": 24}


def write_bmp(path, w, h, pixel):
    """24-bit bottom-up BMP；pixel(x, y) -> (r, g, b)。"""
    row_size = (w * 3 + 3) & ~3
    data = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray()
        for x in range(w):
            r, g, b = pixel(x, y)
            row += bytes((b, g, r))
        row += b"\0" * (row_size - len(row))
        data += row
    header = struct.pack("<2sIHHI", b"BM", 54 + len(data), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(data), 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(header + info + data)


def write_png(path, w, h, pixel):
    """RGBA PNG；pixel(x, y) -> (r, g, b, a)（非預乘）。"""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            raw += bytes(pixel(x, y))

    def chunk(tag, body):
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def stripes(x, y):
    """深藍底 + 斜紋：讓上下片之間的間隙看得出是否露出皮膚背景（#10）。"""
    if ((x + y) // 6) % 2 == 0:
        return (30, 34, 48)
    return (46, 52, 72)


def bmp_pixel(h):
    def f(x, y):
        # 外框
        if x == 0 or y == 0 or x == W - 1 or y == h - 1:
            return (90, 100, 130)
        return stripes(x, y)

    return f


def inside_round_rect(x, y, w, h, r):
    cx = min(max(x, r), w - 1 - r)
    cy = min(max(y, r), h - 1 - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def png_pixel(h):
    """圓角半透明面板；切片區右側有一條完全透明帶（x 130–149）與一條半透明帶（x 150–185），
    用來檢查插件畫在皮膚透明處時是否仍然看得到（PNG 皮膚的 alpha 修正）。"""

    def f(x, y):
        if not inside_round_rect(x, y, W, h, 8):
            return (0, 0, 0, 0)
        r, g, b = stripes(x, y)
        if 130 <= x < 150:
            return (0, 0, 0, 0)
        if 150 <= x < 186:
            return (r, g, b, 110)
        return (r, g, b, 235)

    return f


def skin_xml(fmt):
    l, s = LAYOUT_L, LAYOUT_S
    # 注意：<plugin_map> 必須寫在 <layout> 之前。1.86 依文件順序解析，
    # 解析 <layout> 時才會用 plugin_map 把節點名稱對應到插件項目 ID。
    return f"""﻿<root>
	<skin>
		<text_color>16777215</text_color>
		<specify_each_item_color>0</specify_each_item_color>
		<skin_author>AV Probe（{fmt} 切片測試）</skin_author>
		<font name="Microsoft JhengHei UI" size="9" style="0"/>
		<display_text>
			<up>上傳: </up>
			<down>下載: </down>
		</display_text>
	</skin>
	<plugin_map>
		<av_slice_top>AVSliceTop</av_slice_top>
		<av_slice_bottom>AVSliceBottom</av_slice_bottom>
		<av_probe>AVProbe</av_probe>
	</plugin_map>
	<layout text_height="20" no_label="0">
		<layout_l width="{W}" height="{H_L}">
			<av_slice_top x="{SLICE_X}" y="{l['top_y']}" width="{SLICE_W}" align="0" show="1"/>
			<av_slice_bottom x="{SLICE_X}" y="{l['bottom_y']}" width="{SLICE_W}" align="0" show="1"/>
			<av_probe x="{SLICE_X}" y="{l['probe_y']}" width="{SLICE_W}" align="0" show="1"/>
			<up x="192" y="{l['top_y']}" width="104" align="0" show="1"/>
			<down x="192" y="{l['bottom_y']}" width="104" align="0" show="1"/>
		</layout_l>
		<layout_s width="{W}" height="{H_S}">
			<av_slice_top x="{SLICE_X}" y="{s['top_y']}" width="{SLICE_W}" align="0" show="1"/>
			<av_slice_bottom x="{SLICE_X}" y="{s['bottom_y']}" width="{SLICE_W}" align="0" show="1"/>
			<up x="192" y="{s['top_y']}" width="104" align="0" show="1"/>
			<down x="192" y="{s['bottom_y']}" width="104" align="0" show="1"/>
		</layout_s>
	</layout>
	<preview width="{W + 10}" height="{H_L + H_S + 16}">
		<l x="0" y="0"/>
		<s x="0" y="{H_L + 8}"/>
	</preview>
</root>
"""


def main():
    bmp_dir = os.path.join(HERE, "AV切片測試-BMP")
    png_dir = os.path.join(HERE, "AV切片測試-PNG")
    os.makedirs(bmp_dir, exist_ok=True)
    os.makedirs(png_dir, exist_ok=True)

    write_bmp(os.path.join(bmp_dir, "background.bmp"), W, H_S, bmp_pixel(H_S))
    write_bmp(os.path.join(bmp_dir, "background_l.bmp"), W, H_L, bmp_pixel(H_L))
    write_png(os.path.join(png_dir, "background.png"), W, H_S, png_pixel(H_S))
    write_png(os.path.join(png_dir, "background_l.png"), W, H_L, png_pixel(H_L))

    for d, fmt in ((bmp_dir, "BMP"), (png_dir, "PNG")):
        with open(os.path.join(d, "skin.xml"), "w", encoding="utf-8", newline="\r\n") as f:
            f.write(skin_xml(fmt))
    print("generated:", bmp_dir, png_dir)


if __name__ == "__main__":
    main()
