# -*- coding: utf-8 -*-
"""坐标法复核引脚表：原理图上"引脚号"和"网络名"在同一行，据此配对。

用法：
    python tools\\pinmap.py data\\Flying.pdf 3 U6
    python tools\\pinmap.py data\\Ctrl.pdf   2 U5
"""
import re
import sys

import fitz


def get_items(page):
    """返回 [(x0, y0, x1, y1, text, color), ...]"""
    out = []
    d = page.get_text('dict')
    for blk in d['blocks']:
        for ln in blk.get('lines', []):
            for sp in ln['spans']:
                t = sp['text'].strip()
                if t:
                    out.append((sp['bbox'][0], sp['bbox'][1], sp['bbox'][2],
                                sp['bbox'][3], t, sp['color']))
    return out


def main():
    path = sys.argv[1]
    pno = int(sys.argv[2])
    sym = sys.argv[3]          # 例如 U6
    doc = fitz.open(path)
    page = doc[pno - 1]
    items = get_items(page)

    # 找符号位号文字（页面里出现 "U6" 的地方，且带引脚号列表）
    # 简化：把所有"网络名"候选 = 红/蓝/深色且形如 XXX_XXX 或已知网络
    # 这里用更稳的办法：找出所有 1~2 位的纯数字文本（引脚号），
    # 以及所有下划线命名的文本（网络名），按 y 配对。
    pins = []
    nets = []
    for (x0, y0, x1, y1, t, c) in items:
        if re.fullmatch(r'\d{1,2}', t):
            pins.append((y0, y1, x0, t))
        elif re.fullmatch(r'[A-Za-z][A-Za-z0-9]*(_[A-Za-z0-9]+)+', t) or \
                re.fullmatch(r'(USB|D)?[A-Z0-9_]*', t) and '_' in t:
            nets.append((y0, y1, x0, t))

    # 以某个 pin 号的 y 为中心，找同一行(±3pt)内、位于其左右的网络名
    rows = []
    for (y0, y1, x0, t) in pins:
        cy = (y0 + y1) / 2.0
        left = [n for n in nets if abs((n[0] + n[1]) / 2.0 - cy) < 4 and n[2] < x0]
        right = [n for n in nets if abs((n[0] + n[1]) / 2.0 - cy) < 4 and n[2] > x0]
        if left or right:
            L = min(left, key=lambda n: x0 - n[2])[3] if left else ''
            R = min(right, key=lambda n: n[2] - x0)[3] if right else ''
            rows.append((int(t), L, R, cy))
    rows.sort()
    print('%-6s %-22s %-22s' % ('pin', 'left-net', 'right-net'))
    for (p, L, R, cy) in rows:
        print('%-6d %-22s %-22s' % (p, L, R))


if __name__ == '__main__':
    main()
