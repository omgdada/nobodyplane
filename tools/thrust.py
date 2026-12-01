# -*- coding: utf-8 -*-
"""推力曲线记录与计算（配合电子秤）。

流程：
  1) 电机不转，读秤 → W0（整机重量，克）
  2) 逐档加油门，每档稳定后读秤 → 记录克数
  3) 本工具算 推力、推重比、悬停油门

用法：
  python tools\\thrust.py add 10 258        # 记录：10% 时秤读数 258 g（未去皮）
  python tools\\thrust.py net 10 170        # 记录：10% 时净推力 170 g（秤已去皮）
  python tools\\thrust.py calc 285          # 285 = W0，打印曲线与结论
  python tools\\thrust.py show              # 看已记录的数据
  python tools\\thrust.py clear             # 清空

数据文件：data/thrust.csv
"""
import io
import os
import sys

CSV = os.path.join('data', 'thrust.csv')


def read_rows():
    if not os.path.exists(CSV):
        return []
    rows = []
    for line in io.open(CSV, encoding='utf-8'):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        a, b = line.split(',')[:2]
        rows.append((float(a), float(b)))
    return rows


def write_rows(rows):
    os.makedirs('data', exist_ok=True)
    with io.open(CSV, 'w', encoding='utf-8') as f:
        f.write('# duty_percent, scale_grams\n')
        for a, b in rows:
            f.write('%g,%g\n' % (a, b))


def cmd_add(argv):
    rows = read_rows()
    pct, grams = float(argv[0]), float(argv[1])
    rows = [r for r in rows if abs(r[0] - pct) > 1e-6]
    rows.append((pct, grams))
    rows.sort()
    write_rows(rows)
    print('已记录：%.0f%% → %.1f g（共 %d 条）' % (pct, grams, len(rows)))


def cmd_clear(_):
    if os.path.exists(CSV):
        os.remove(CSV)
    print('已清空')


def cmd_show(_):
    rows = read_rows()
    if not rows:
        print('（还没有数据）')
        return
    for a, b in rows:
        print('  %5.0f%%   %8.1f g' % (a, b))


def cmd_calc(argv):
    w0 = float(argv[0]) if argv else None
    rows = read_rows()
    if not rows:
        print('没有数据，先用 add 记录')
        return
    if w0 is None:
        print('请给出 W0（电机不转时秤上的克数）：python tools\\thrust.py calc 285')
        return

    print('W0（整机重）= %.1f g' % w0)
    print()
    print('%-6s %-10s %-10s %-10s %s' % ('油门', '秤读数', '推力', '推力/机重', '备注'))
    print('-' * 62)

    pts = []
    for pct, grams in rows:
        thrust = w0 - grams
        ratio = thrust / w0 if w0 else 0
        note = ''
        if thrust <= 0:
            note = '还没拉力'
        elif ratio >= 1.0:
            note = '** 超过自重 **'
        pts.append((pct, grams, thrust, ratio))
        print('%-6.0f %-10.1f %-10.1f %-10.2f %s' % (pct, grams, thrust, ratio, note))

    # 线性外推：用最大两档估 100% 推力
    pts_by_pct = sorted(pts, key=lambda x: x[0])
    maxp = pts_by_pct[-1]
    print()
    print('--- 结论 ---')
    print('最大实测档 %.0f%%：推力 %.1f g，推重比 %.2f' % (maxp[0], maxp[2], maxp[3]))

    if len(pts_by_pct) >= 2:
        (p1, _, t1, _), (p2, _, t2, _) = pts_by_pct[-2], pts_by_pct[-1]
        if p2 > p1 and t2 > t1:
            slope = (t2 - t1) / (p2 - p1)          # g per %
            t100 = t2 + slope * (100 - p2)
            print('按最后两档线性外推 100%% 推力 ≈ %.0f g，推重比 ≈ %.2f'
                  % (t100, t100 / w0))
            # 悬停点：推力 = 自重
            hover = p1 + (w0 - t1) / slope if slope > 0 else None
            if hover is not None:
                if hover <= 100:
                    print('悬停油门（推力=自重）≈ %.0f%%' % hover)
                else:
                    print('悬停油门 > 100%% → **推重比不足，飞不起来**')
        else:
            print('数据不是单调递增，检查是否有桨装反/电机没转')

    print()
    print('判据：推重比 ≥ 1.6 才能稳住悬停（留 60% 余量给姿态修正）；< 1.2 基本飞不起来。')


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    cmd = sys.argv[1]
    if cmd == 'add':
        cmd_add(sys.argv[2:])
    elif cmd == 'calc':
        cmd_calc(sys.argv[2:])
    elif cmd == 'show':
        cmd_show(sys.argv[2:])
    elif cmd == 'clear':
        cmd_clear(sys.argv[2:])
    else:
        print(__doc__)


if __name__ == '__main__':
    main()
