# -*- coding: utf-8 -*-
"""5 张样例的留一图评估：模板来自其余图片，测当前图片的图标命名准确率。"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_templates2 as B


def labels_for(fn, imgs, tmpls):
    if fn in B.LABELS:
        return [n for row in B.LABELS[fn] for n in row]
    got = B.assign(imgs[fn], tmpls, B.BANS[fn])
    m = {i: n for i, n, s in got}
    return [m.get(i, '?') for i in range(len(imgs[fn]))]


def main():
    files = list(B.LABELS) + list(B.BANS)
    imgs = {fn: B.load_image(fn) for fn in files}

    base = []
    for fn in B.LABELS:
        flat = [n for row in B.LABELS[fn] for n in row]
        for i, ic in enumerate(imgs[fn]):
            if i < len(flat):
                base.append((flat[i], ic['gray'], fn))

    names = {}
    for fn in files:
        names[fn] = labels_for(fn, imgs, [(n, g) for n, g, _ in base])

    total = correct = 0
    for test in files:
        tmpls = [(n, g) for n, g, src in base if src != test]
        # test1/test2 的模板来自 base（不含它们），但它们的标签也需要 base 才能算
        if test not in B.LABELS:
            extra = [(n, g) for n, g, src in base if src in B.LABELS]
            tmpls = extra
        errs = []
        for i, ic in enumerate(imgs[test]):
            want = names[test][i]
            if want == '?':
                continue
            best = max(((B.score(ic['gray'], g), n) for n, g in tmpls))
            total += 1
            if best[1] == want:
                correct += 1
            else:
                errs.append('%s->%s(%.2f)' % (want, best[1], best[0]))
        print('%-22s %d 个，错误 %s' % (test, len(imgs[test]), '、'.join(errs) if errs else '无'))
    print('\n留一图准确率: %d/%d = %.1f%%' % (correct, total, 100.0 * correct / total))


if __name__ == '__main__':
    main()
