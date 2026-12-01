# -*- coding: utf-8 -*-
"""一次连接内读多次地址，算增量 —— 用来测计数器速率，避免每次连接都复位目标。

用法：
    python tools\\probe.py <serial> <target> <addr>[:bytes] [addr2 ...] --delay 2
例：
    python tools\\probe.py B55B5A1A... stm32f103rc 0x200004b0 0x20000074 --delay 2
"""
import sys
import time

from pyocd.core.helpers import ConnectHelper


def main():
    argv = sys.argv[1:]
    delay = 2.0
    if '--delay' in argv:
        i = argv.index('--delay')
        delay = float(argv[i + 1])
        del argv[i:i + 2]
    serial, target = argv[0], argv[1]
    items = []
    for a in argv[2:]:
        addr, _, nb = a.partition(':')
        items.append((int(addr, 0), int(nb) if nb else 4))

    session = ConnectHelper.session_with_chosen_probe(
        unique_id=serial, target_override=target, options={'auto_unlock': True})
    with session:
        board = session.board
        target_obj = board.target
        target_obj.resume()          # 确保在跑

        def sample():
            out = []
            for addr, nb in items:
                try:
                    out.append(bytes(target_obj.read_memory_block8(addr, nb)))
                except Exception as e:
                    out.append(b'ERR ' + str(e).encode()[:60])
            return out

        a = sample()
        t0 = time.time()
        time.sleep(delay)
        b = sample()
        dt = time.time() - t0

        print('间隔 %.2f s' % dt)
        print('%-12s %-12s %-12s %s' % ('addr', 'before', 'after', 'delta'))
        for (addr, nb), x, y in zip(items, a, b):
            if not (isinstance(x, bytes) and isinstance(y, bytes)) or x.startswith(b'ERR'):
                print('0x%08X   %r %r' % (addr, x, y))
                continue
            nw = max(1, nb // 4)
            xs = [int.from_bytes(x[i * 4:i * 4 + 4], 'little') for i in range(nw)]
            ys = [int.from_bytes(y[i * 4:i * 4 + 4], 'little') for i in range(nw)]
            if nw == 1:
                print('0x%08X   %-12d %-12d %+d   (%.1f /s)'
                      % (addr, xs[0], ys[0], ys[0] - xs[0], (ys[0] - xs[0]) / dt if dt else 0))
            else:
                print('0x%08X  [%s] -> [%s]'
                      % (addr, ' '.join(str(v) for v in xs), ' '.join(str(v) for v in ys)))


if __name__ == '__main__':
    main()
