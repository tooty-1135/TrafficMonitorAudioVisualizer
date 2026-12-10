"""產生本插件的主視窗示範皮膚（README「皮膚」一節）。

輸出兩個皮膚資料夾到本腳本旁：
  AudioVisualizer-深色     24-bit BMP 背景（主視窗走 GDI 雙緩衝）
  AudioVisualizer-半透明   32-bit PNG 背景（主視窗走 UpdateLayeredWindow + alpha）

版面（96 DPI 單位，text_height = 20）：
  layout_l（勾選「顯示更多資訊」）：雙行面板（上片 y=6、下片 y=28，間隙 2 px）、音訊頻譜、上傳／下載
  layout_s（未勾選）：雙行面板（上片 y=4、下片 y=24，間隙 0 px）
兩種版面的切片間隙不同，切換「顯示更多資訊」即可確認兩種間隙都能拼接。

安裝：把整個皮膚資料夾複製到 TrafficMonitor 的 skins\ 資料夾，重新啟動 TrafficMonitor，
再從主視窗右鍵 →「更換皮膚」選擇。

只用標準函式庫：python make_skins.py
"""

import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))

W = 260
X, ITEM_W = 6, 248
LAYOUT_L = {"top_y": 6, "bottom_y": 28, "spectrum_y": 52, "speed_y": 74, "h": 98}
LAYOUT_S = {"top_y": 4, "bottom_y": 24, "h": 48}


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


def gradient(y, h):
    """由上往下的深藍灰漸層。"""
    t = y / max(h - 1, 1)
    top, bottom = (40, 44, 58), (22, 24, 32)
    return tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))


def bmp_pixel(h):
    def f(x, y):
        if x == 0 or y == 0 or x == W - 1 or y == h - 1:
            return (70, 78, 100)
        return gradient(y, h)

    return f


def inside_round_rect(x, y, w, h, r):
    cx = min(max(x, r), w - 1 - r)
    cy = min(max(y, r), h - 1 - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def png_pixel(h):
    def f(x, y):
        if not inside_round_rect(x, y, W, h, 8):
            return (0, 0, 0, 0)
        r, g, b = gradient(y, h)
        return (r, g, b, 200)

    return f


def skin_xml(name):
    l, s = LAYOUT_L, LAYOUT_S
    half = (ITEM_W - 8) // 2
    # 注意：<plugin_map> 必須寫在 <layout> 之前。1.86 依文件順序解析，
    # 解析 <layout> 時才會用 plugin_map 把節點名稱對應到插件項目 ID。
    return f"""﻿<root>
	<skin>
		<text_color>16777215</text_color>
		<specify_each_item_color>0</specify_each_item_color>
		<skin_author>TrafficMonitor Audio Visualizer（{name}）</skin_author>
		<font name="Microsoft JhengHei UI" size="9" style="0"/>
		<display_text>
			<up>↑: </up>
			<down>↓: </down>
		</display_text>
	</skin>
	<plugin_map>
		<av_panel>MediaPanel</av_panel>
		<av_info>MediaInfo</av_info>
		<av_cover>MediaCover</av_cover>
		<av_spectrum>AudioSpectrum</av_spectrum>
		<av_top>MediaPanelTop</av_top>
		<av_bottom>MediaPanelBottom</av_bottom>
	</plugin_map>
	<layout text_height="20" no_label="0">
		<layout_l width="{W}" height="{l['h']}">
			<av_top x="{X}" y="{l['top_y']}" width="{ITEM_W}" align="0" show="1"/>
			<av_bottom x="{X}" y="{l['bottom_y']}" width="{ITEM_W}" align="0" show="1"/>
			<av_spectrum x="{X}" y="{l['spectrum_y']}" width="{ITEM_W}" align="0" show="1"/>
			<up x="{X}" y="{l['speed_y']}" width="{half}" align="0" show="1"/>
			<down x="{X + half + 8}" y="{l['speed_y']}" width="{half}" align="0" show="1"/>
		</layout_l>
		<layout_s width="{W}" height="{s['h']}">
			<av_top x="{X}" y="{s['top_y']}" width="{ITEM_W}" align="0" show="1"/>
			<av_bottom x="{X}" y="{s['bottom_y']}" width="{ITEM_W}" align="0" show="1"/>
		</layout_s>
	</layout>
	<preview width="{W + 10}" height="{l['h'] + s['h'] + 16}">
		<l x="0" y="0"/>
		<s x="0" y="{l['h'] + 8}"/>
	</preview>
</root>
"""


def main():
    bmp_dir = os.path.join(HERE, "AudioVisualizer-深色")
    png_dir = os.path.join(HERE, "AudioVisualizer-半透明")
    os.makedirs(bmp_dir, exist_ok=True)
    os.makedirs(png_dir, exist_ok=True)

    write_bmp(os.path.join(bmp_dir, "background.bmp"), W, LAYOUT_S["h"], bmp_pixel(LAYOUT_S["h"]))
    write_bmp(os.path.join(bmp_dir, "background_l.bmp"), W, LAYOUT_L["h"], bmp_pixel(LAYOUT_L["h"]))
    write_png(os.path.join(png_dir, "background.png"), W, LAYOUT_S["h"], png_pixel(LAYOUT_S["h"]))
    write_png(os.path.join(png_dir, "background_l.png"), W, LAYOUT_L["h"], png_pixel(LAYOUT_L["h"]))

    for d, name in ((bmp_dir, "深色"), (png_dir, "半透明")):
        with open(os.path.join(d, "skin.xml"), "w", encoding="utf-8", newline="\r\n") as f:
            f.write(skin_xml(name))
    print("generated 2 skins next to this script")


if __name__ == "__main__":
    main()
