# -*- coding: utf-8 -*-
"""
盟约 ban 位识别（OpenCV）

用法：
  python ban_recognizer.py 截图.png
  python ban_recognizer.py 截图.png --out ban识别.txt --debug debug.png

输出：每行一个被 ban 的盟约名（供桌面版「读取识别」导入）。
模板库在同一目录的 templates/ 下（index.json + 图标 png）。
"""
import argparse
import json
import os
import sys

import cv2
import numpy as np

if getattr(sys, 'frozen', False):
    HERE = os.path.dirname(sys.executable)                  # 打包后：exe 所在目录（输出写这里）
    TPL_DEFAULT = os.path.join(getattr(sys, '_MEIPASS', HERE), 'templates')  # 模板随包解压到临时目录
else:
    HERE = os.path.dirname(os.path.abspath(__file__))
    TPL_DEFAULT = os.path.join(HERE, 'templates')
# 21 个可 ban 的盟约：10 个大盟约 + 11 个小盟约（独行/绝技按特殊词条处理，不出现在这里）
BANNABLE = {'炎', '维多利亚', '谢拉格', '叙拉古', '卡西米尔', '萨尔贡', '阿戈尔', '乌萨斯',
            '伊比利亚', '莱塔尼亚', '精准', '奥术', '灵巧', '迅捷', '坚守', '助力',
            '不屈', '突袭', '聚合', '远见', '奇迹'}


def imread_u(p):
    return cv2.imdecode(np.fromfile(p, dtype=np.uint8), cv2.IMREAD_COLOR)


def imwrite_u(p, img):
    ok, buf = cv2.imencode('.png', img)
    if ok:
        buf.tofile(p)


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


def load_templates(tdir):
    with open(os.path.join(tdir, 'index.json'), encoding='utf-8') as f:
        index = json.load(f)
    tmpls = []
    for it in index:
        p = os.path.join(tdir, it['file'])
        data = np.fromfile(p, dtype=np.uint8)
        g = cv2.imdecode(data, cv2.IMREAD_GRAYSCALE) if data.size else None
        if g is not None:
            tmpls.append((it['name'], g))
    return tmpls


def analyze(img, tmpls):
    rows = find_rows(img)
    banned, unknown, details = [], [], []
    marks = []
    for row in rows:
        for (cx, cy, r) in row:
            patch = disc(img, cx, cy, r)
            if patch is None:
                continue
            best = max(((abs(float(cv2.matchTemplate(patch, t, cv2.TM_CCOEFF_NORMED)[0][0])), n)
                        for n, t in tmpls))
            score, name = best
            g = green(img, cx, cy, r)
            is_green = g > 0.3
            if score < 0.45:
                unknown.append((int(cx), int(cy), score))
            elif not is_green and name in BANNABLE:
                if name not in banned:
                    banned.append(name)
            details.append((name, score, is_green))
            marks.append((cx, cy, r, name, score, is_green))
    return banned, unknown, details, marks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image', nargs='?', default='')
    ap.add_argument('--batch', default='')
    ap.add_argument('--templates', default=TPL_DEFAULT)
    ap.add_argument('--out', default=os.path.join(HERE, 'ban识别.txt'))
    ap.add_argument('--debug', default='')
    ap.add_argument('-v', '--verbose', action='store_true')
    args = ap.parse_args()

    tmpls = load_templates(args.templates)
    if not tmpls:
        sys.exit('模板库为空：' + args.templates)
    if not args.image and not args.batch:
        sys.exit('用法: python ban_recognizer.py 截图.png 或 --batch 目录')

    # 批量模式
    if args.batch:
        exts = ('.png', '.jpg', '.jpeg', '.bmp')
        files = sorted(f for f in os.listdir(args.batch) if f.lower().endswith(exts))
        if not files:
            sys.exit('目录里没有 png：' + args.batch)
        for fn in files:
            img = imread_u(os.path.join(args.batch, fn))
            if img is None:
                print(fn, '读取失败')
                continue
            banned, unknown, details, marks = analyze(img, tmpls)
            print('%-28s 图标%2d  ban(%d): %s' % (fn, len(details), len(banned),
                                                 '、'.join(banned) if banned else '（无）'))
            if args.verbose:
                for name, score, is_green in details:
                    print('    %-6s %.2f %s' % (name, score, '绿' if is_green else '暗'))
        return

    img = imread_u(args.image)
    if img is None:
        sys.exit('读不到图片：' + args.image)

    banned, unknown, details, marks = analyze(img, tmpls)
    dbg = img.copy()
    for (cx, cy, r, name, score, is_green) in marks:
        col = (0, 0, 255) if (not is_green and name in BANNABLE) else (0, 200, 0)
        cv2.circle(dbg, (int(cx), int(cy)), int(r), col, 2)
        cv2.putText(dbg, '%s %.2f' % (name, score), (int(cx) - 40, int(cy) - int(r) - 5),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.45, col, 1)

    with open(args.out, 'w', encoding='utf-8') as f:
        for n in banned:
            f.write(n + '\n')
    if args.debug:
        imwrite_u(args.debug, dbg)

    print('识别到图标 %d 个，其中被 ban：%s' % (len(details), '、'.join(banned) if banned else '（无）'))
    if unknown:
        print('低置信（未计入）:', '、'.join('(%.2f)' % s for _, _, s in unknown))
    if args.verbose:
        for name, score, is_green in details:
            print('  %-6s score=%.2f %s' % (name, score, '绿' if is_green else '暗'))
    print('已写出', args.out)

    # 图标数明显偏少 -> 视为识别不完整，让上层提示重新截图
    if len(details) < 20:
        print('识别不完整：只找到 %d 个图标（正常约 26 个），建议重新截图。' % len(details))
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
