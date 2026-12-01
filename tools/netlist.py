# -*- coding: utf-8 -*-
"""从 Altium 导出的 PDF 原理图里解析"网络 -> 引脚"连接关系。

原理图 PDF 每页文本层末尾有一段连接信息，结构是：

    <PIxxxx 对象 ID> ... <NL网络名>      <- 网络名出现在它连接的所有引脚之后

对象 ID 形如 PI + 位号 + 2 位引脚号，例如：
    PIU1013  -> U1 pin 13
    PIFB301  -> FB3 pin 01
    PIUSB0SLAVE101 -> USB_SLAVE1 pin 01

位号和引脚号的边界有歧义（U101 可能是 U1-pin01，也可能是 U-pin101），
所以用页面上出现的 COxxx（组件表）来消歧：取最长的、能匹配上的位号前缀。

用法：
    python tools\\netlist.py data\\Flying.pdf          # 打印到屏幕
    python tools\\netlist.py data\\Flying.pdf out.txt  # 存文件
"""
import io
import re
import sys

OBJ_RE = re.compile(r'^PI(.+)$')


def build_designators(lines):
    """从 COxxx 里收集本页所有位号，按长度倒序（长优先匹配）。"""
    desigs = set()
    for l in lines:
        if l.startswith('CO'):
            desigs.add(l[2:])
    # 排掉明显不是位号的
    desigs = {d for d in desigs if d and not d.isdigit()}
    return sorted(desigs, key=len, reverse=True)


def split_obj(tok, desigs):
    """'PIU1013' -> ('U1', '13')；'PIFB301' -> ('FB3','01')"""
    m = OBJ_RE.match(tok)
    if not m:
        return None
    rest = m.group(1)
    for d in desigs:
        if rest.startswith(d):
            pin = rest[len(d):]
            if pin.isdigit() and len(pin) <= 3:
                return (d, str(int(pin)))     # 去掉前导零：013 -> 13
    # 退化处理：最后两位是引脚号
    if len(rest) >= 3 and rest[-2:].isdigit():
        return (rest[:-2], rest[-2:])
    return None


def parse_page(text, desigs):
    lines = [l.strip() for l in text.split('\n') if l.strip()]
    # 找到最后一个 CO 行，之后才是网表段
    try:
        start = max(i for i, l in enumerate(lines) if l.startswith('CO')) + 1
    except ValueError:
        start = 0
    nets = {}
    pending = []
    for l in lines[start:]:
        if l.startswith('NL'):
            name = l[2:]
            items = []
            for t in pending:
                p = split_obj(t, desigs)
                if p and p not in items:
                    items.append(p)
            nets.setdefault(name, [])
            for it in items:
                if it not in nets[name]:
                    nets[name].append(it)
            pending = []
        elif l.startswith('PI'):
            pending.append(l)
        else:
            pending = []
    return nets


def main():
    path = sys.argv[1]
    import fitz
    doc = fitz.open(path)
    allnets = {}
    for i in range(doc.page_count):
        lines = [l.strip() for l in doc[i].get_text().split('\n') if l.strip()]
        desigs = build_designators(lines)
        nets = parse_page(doc[i].get_text(), desigs)
        for k, v in nets.items():
            allnets.setdefault(k, [])
            for it in v:
                if it not in allnets[k]:
                    allnets[k].append(it)
    out = io.open(sys.argv[2], 'w', encoding='utf-8') if len(sys.argv) > 2 else sys.stdout
    for name in sorted(allnets):
        pins = sorted(allnets[name], key=lambda x: (x[0], int(x[1]) if x[1].isdigit() else 0))
        out.write('%-18s %s\n' % (name, ', '.join('%s-%s' % (a, b) for a, b in pins)))
    if out is not sys.stdout:
        out.close()


if __name__ == '__main__':
    main()
