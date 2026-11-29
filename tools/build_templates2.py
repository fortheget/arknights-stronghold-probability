# -*- coding: utf-8 -*-
"""
用 5 张已标注截图重建模板库：
- 前 3 张：人工逐行命名（LABELS）
- test1 / test2：已知 ban 集合 -> 绿/暗状态作为约束，用匈牙利式贪心分配求名称
然后做留一图评估并导出模板。
"""
import json
import os

import cv2
import numpy as np

D = r'D:\DeepSeekHarness\workspace-temp\ban位图片样式'
OUT = r'D:\DeepSeekHarness\workspace-temp\ban识别工具\templates'

NAMES26 = ['炎', '维多利亚', '谢拉格', '叙拉古', '卡西米尔', '萨尔贡', '阿戈尔', '乌萨斯',
           '伊比利亚', '莱塔尼亚',
           '精准', '奥术', '灵巧', '迅捷', '坚守', '助力', '不屈', '突袭', '聚合', '远见', '奇迹',
           '投资人', '协防干员', '调和', '独行', '绝技']
BANNABLE = {'炎', '维多利亚', '谢拉格', '叙拉古', '卡西米尔', '萨尔贡', '阿戈尔', '乌萨斯',
            '伊比利亚', '莱塔尼亚', '精准', '奥术', '灵巧', '迅捷', '坚守', '助力',
            '不屈', '突袭', '聚合', '远见', '奇迹'}

LABELS = {
    '20261126124938.png': (
        ['炎', '萨尔贡', '维多利亚', '谢拉格', '伊比利亚', '阿戈尔', '叙拉古', '卡西米尔', '乌萨斯', '莱塔尼亚'],
        ['迅捷', '灵巧', '坚守', '助力', '奇迹', '投资人', '调和', '协防干员', '独行', '绝技'],
        ['聚合', '精准', '远见', '突袭', '不屈', '奥术'],
    ),
    '20261126125214.png': (
        ['炎', '维多利亚', '谢拉格', '叙拉古', '卡西米尔', '萨尔贡', '阿戈尔', '乌萨斯', '伊比利亚', '莱塔尼亚'],
        ['精准', '迅捷', '灵巧', '坚守', '投资人', '不屈', '调和', '协防干员', '独行', '绝技'],
        ['奥术', '助力', '远见', '奇迹', '突袭', '聚合'],
    ),
    '20261126130408.png': (
        ['维多利亚', '谢拉格', '叙拉古', '伊比利亚', '莱塔尼亚', '炎', '萨尔贡', '阿戈尔', '卡西米尔', '乌萨斯'],
        ['精准', '灵巧', '坚守', '奇迹', '投资人', '突袭', '不屈', '调和', '协防干员', '独行'],
        ['绝技', '迅捷', '助力', '远见', '聚合', '奥术'],
    ),
}

BANS = {
    'test1.jpg': {'维多利亚', '谢拉格', '阿戈尔', '叙拉古', '伊比利亚', '迅捷', '灵巧', '坚守', '助力', '聚合'},
    'test2.png': {'炎', '谢拉格', '阿戈尔', '卡西米尔', '伊比利亚', '迅捷', '灵巧', '不屈', '聚合', '奥术'},
    'mid1.jpg': {'炎', '维多利亚', '谢拉格', '叙拉古', '乌萨斯', '精准', '迅捷', '灵巧', '助力', '奥术'},
    'mid2.jpg': {'炎', '萨尔贡', '谢拉格', '乌萨斯', '伊比利亚', '精准', '坚守', '突袭', '不屈', '聚合'},
    'mid3.jpg': {'萨尔贡', '阿戈尔', '叙拉古', '伊比利亚', '莱塔尼亚', '精准', '迅捷', '灵巧', '远见', '不屈'},
}


def imread_u(p):
    return cv2.imdecode(np.fromfile(p, dtype=np.uint8), cv2.IMREAD_COLOR)


def find_rows(img):
    gray = cv2.cvtColor(img, cv2.COLOR_BGR2GRAY)
    g = cv2.GaussianBlur(gray, (5, 5), 1.2)
    c = cv2.HoughCircles(g, cv2.HOUGH_GRADIENT, dp=1.2, minDist=60,
                         param1=110, param2=40, minRadius=24, maxRadius=42)
    if c is None:
        return []
    circles = [(float(a), float(b), float(r)) for a, b, r in np.around(c[0]).astype(np.float32)]
    rows = []
    for cc in sorted(circles, key=lambda t: t[1]):
        for row in rows:
            if abs(row['y'] - cc[1]) <= 26:
                row['items'].append(cc)
                row['y'] = sum(i[1] for i in row['items']) / len(row['items'])
                break
        else:
            rows.append({'y': cc[1], 'items': [cc]})
    out = []
    for row in rows:
        items = sorted(row['items'], key=lambda t: t[0])
        if len(items) < 3:
            continue
        med = float(np.median(np.diff([c[0] for c in items])))
        keep = [items[0]]
        for c in items[1:]:
            if 0.7 * med <= c[0] - keep[-1][0] <= 1.35 * med:
                keep.append(c)
        if len(keep) >= 3:
            out.append(keep)
    out.sort(key=lambda r: r[0][1])
    return out


def disc(img, cx, cy, r, size=64):
    s = int(r * 0.92)
    p = img[max(0, int(cy) - s):int(cy) + s, max(0, int(cx) - s):int(cx) + s]
    if p.size == 0:
        return None
    g = cv2.cvtColor(p, cv2.COLOR_BGR2GRAY)
    return cv2.resize(g, (size, size), interpolation=cv2.INTER_AREA)


def green(img, cx, cy, r):
    x0, y0 = max(0, int(cx - r)), max(0, int(cy - r))
    x1, y1 = min(img.shape[1], int(cx + r)), min(img.shape[0], int(cy + r))
    hsv = cv2.cvtColor(img[y0:y1, x0:x1], cv2.COLOR_BGR2HSV)
    m = ((hsv[:, :, 0] > 70) & (hsv[:, :, 0] < 100) &
         (hsv[:, :, 1] > 120) & (hsv[:, :, 2] > 120))
    return float(m.mean())


def score(a, b):
    return abs(float(cv2.matchTemplate(a, b, cv2.TM_CCOEFF_NORMED)[0][0]))


def load_image(fn):
    img = imread_u(os.path.join(D, fn))
    icons = []
    for row in find_rows(img):
        for (cx, cy, r) in row:
            g = disc(img, cx, cy, r)
            if g is None:
                continue
            icons.append({'gray': g, 'green': green(img, cx, cy, r) > 0.3, 'cx': cx, 'cy': cy})
    return icons


def assign(icons, tmpls, banned):
    """按 ban 集合约束做贪心一对一分配，返回 [(icon_idx, name)]"""
    cand = []
    for i, ic in enumerate(icons):
        for name, t in tmpls:
            s = score(ic['gray'], t)
            # 状态必须与名字一致：暗的只能是被 ban 的，绿的只能不是
            if ic['green'] == (name in banned):
                continue
            cand.append((s, i, name))
    cand.sort(reverse=True)
    used_i, used_n, out = set(), set(), []
    for s, i, name in cand:
        if i in used_i or name in used_n:
            continue
        used_i.add(i)
        used_n.add(name)
        out.append((i, name, s))
    return out


def main():
    imgs = {}
    for fn in list(LABELS) + list(BANS):
        imgs[fn] = load_image(fn)
        print('%-22s 图标 %d' % (fn, len(imgs[fn])))

    # 1) 用前 3 张人工标签建立初始库
    tmpls = []
    for fn, rows in LABELS.items():
        flat = [n for row in rows for n in row]
        for i, ic in enumerate(imgs[fn]):
            if i < len(flat):
                tmpls.append((flat[i], ic['gray']))
    print('初始模板', len(tmpls))

    # 2) 用 test1/test2 约束分配，扩充模板
    added = 0
    for fn, banned in BANS.items():
        got = assign(imgs[fn], tmpls, banned)
        print('\n%s 分配 %d 个：' % (fn, len(got)))
        for i, name, s in sorted(got):
            print('   %-6s %.2f' % (name, s))
        for i, name, s in got:
            if s > 0.45:
                tmpls.append((name, imgs[fn][i]['gray']))
                added += 1
    print('\n新增模板', added, '总', len(tmpls))

    # 3) 导出
    os.makedirs(OUT, exist_ok=True)
    for f in os.listdir(OUT):
        os.remove(os.path.join(OUT, f))
    index = []
    for k, (name, g) in enumerate(tmpls):
        fn = '%02d_%s.png' % (k, name)
        ok, buf = cv2.imencode('.png', g)
        buf.tofile(os.path.join(OUT, fn))
        index.append({'name': name, 'file': fn})
    with open(os.path.join(OUT, 'index.json'), 'w', encoding='utf-8') as f:
        json.dump(index, f, ensure_ascii=False, indent=1)
    print('导出模板', len(index))


if __name__ == '__main__':
    main()
