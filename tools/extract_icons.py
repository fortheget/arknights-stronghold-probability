# -*- coding: utf-8 -*-
"""用 Hough 圆 + 行聚类定位盟约图标，生成带编号的对照图。"""
import json
import os

import cv2
import numpy as np

D = r'D:\DeepSeekHarness\workspace-temp\ban位图片样式'
OUT = r'C:\Users\ASUS\AppData\Local\Temp\dsh-analysis\cv\extract'
os.makedirs(OUT, exist_ok=True)


def imread_u(path):
    return cv2.imdecode(np.fromfile(path, dtype=np.uint8), cv2.IMREAD_COLOR)


def imwrite_u(path, img):
    ok, buf = cv2.imencode('.png', img)
    if ok:
        buf.tofile(path)


def find_circles(img):
    gray = cv2.cvtColor(img, cv2.COLOR_BGR2GRAY)
    gray = cv2.GaussianBlur(gray, (5, 5), 1.2)
    c = cv2.HoughCircles(gray, cv2.HOUGH_GRADIENT, dp=1.2, minDist=50,
                         param1=110, param2=32, minRadius=22, maxRadius=45)
    if c is None:
        return []
    return [(float(a), float(b), float(r)) for a, b, r in np.around(c[0]).astype(np.float32)]


def cluster_rows(circles, tol=28):
    rows = []
    for c in sorted(circles, key=lambda t: t[1]):
        for row in rows:
            if abs(row['y'] - c[1]) <= tol:
                row['items'].append(c)
                row['y'] = sum(i[1] for i in row['items']) / len(row['items'])
                break
        else:
            rows.append({'y': c[1], 'items': [c]})
    rows = [r for r in rows if len(r['items']) >= 3]
    for r in rows:
        r['items'].sort(key=lambda t: t[0])
    rows.sort(key=lambda r: r['y'])
    return rows


def green_ratio(img, cx, cy, r):
    x0, y0 = max(0, int(cx - r * 0.8)), max(0, int(cy - r * 0.8))
    x1, y1 = min(img.shape[1], int(cx + r * 0.8)), min(img.shape[0], int(cy + r * 0.8))
    patch = img[y0:y1, x0:x1]
    if patch.size == 0:
        return 0.0
    hsv = cv2.cvtColor(patch, cv2.COLOR_BGR2HSV)
    m = ((hsv[:, :, 0] > 140) & (hsv[:, :, 0] < 180) &
         (hsv[:, :, 1] > 110) & (hsv[:, :, 2] > 110))
    return float(m.mean())


def main():
    files = sorted(f for f in os.listdir(D) if f.lower().endswith('.png'))
    summary = []
    for name in files:
        img = imread_u(os.path.join(D, name))
        if img is None:
            continue
        rows = cluster_rows(find_circles(img))
        items = []
        cells = []
        for ri, row in enumerate(rows):
            for ci, (cx, cy, r) in enumerate(row['items']):
                g = green_ratio(img, cx, cy, r)
                items.append({'row': ri, 'col': ci, 'cx': cx, 'cy': cy, 'r': r,
                              'green_ratio': round(g, 3), 'green': g > 0.25})
                x0 = int(cx - r * 1.6); x1 = int(cx + r * 1.6)
                y0 = int(cy - r * 1.15); y1 = int(cy + r * 2.1)
                crop = img[max(0, y0):y1, max(0, x0):x1]
                if crop.size == 0:
                    continue
                crop = cv2.resize(crop, (150, 150))
                cv2.putText(crop, str(len(cells)), (4, 16), cv2.FONT_HERSHEY_SIMPLEX, 0.45, (0, 0, 255), 1)
                if g <= 0.25:
                    cv2.rectangle(crop, (0, 0), (149, 149), (0, 0, 255), 2)
                cells.append(crop)

        cols = 7
        rws = max(1, (len(cells) + cols - 1) // cols)
        sheet = np.full((rws * 150, cols * 150, 3), 25, np.uint8)
        for i, c in enumerate(cells):
            rr, cc = i // cols, i % cols
            sheet[rr * 150:(rr + 1) * 150, cc * 150:(cc + 1) * 150] = c
        imwrite_u(os.path.join(OUT, 'sheet_' + name.replace(' ', '_')), sheet)

        summary.append({'file': name, 'rows': [len(r['items']) for r in rows], 'items': items})
        print('%s: %d 行 %s，共 %d 个' % (name, len(rows), [len(r['items']) for r in rows], len(items)))

    with open(os.path.join(OUT, 'extract.json'), 'w', encoding='utf-8') as f:
        json.dump(summary, f, ensure_ascii=False, indent=1)


if __name__ == '__main__':
    main()
