// C++ 版 ban 位识别器：WIC 解码 + 梯度 Hough + 64x64 模板 NCC
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <string>
#include <vector>
#include <algorithm>

#include "names.h"
// zig/mingw 的 ole 导入库会引用该符号（实际用不到），补个桩
extern "C" BOOL __stdcall RegisterDialogClasses(HANDLE) { return TRUE; }
extern "C" BOOL __stdcall ScreenSaverConfigureDialog(HWND, UINT, WPARAM, LPARAM) { return FALSE; }
extern "C" BOOL __stdcall ScreenSaverProc(HWND, UINT, WPARAM, LPARAM) { return FALSE; }

static int g_edgeThr = 8;
static int g_voteThr = 20;

struct GrayImg {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
};

struct Circle { float x, y, r; int votes; };
struct Tmpl { int nameIdx; const unsigned char* px; };

static std::vector<Tmpl> g_tmpls;

// ---------------- 工具 ----------------

static std::wstring U8ToW(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring o(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &o[0], n);
    return o;
}

static bool LoadTemplates()
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(100), L"TEMPLATES");
    if (!res) return false;
    HGLOBAL hg = LoadResource(nullptr, res);
    if (!hg) return false;
    const unsigned char* p = (const unsigned char*)LockResource(hg);
    DWORD size = SizeofResource(nullptr, res);
    if (!p || size < 8) return false;
    if (memcmp(p, "GYT1", 4) != 0) return false;
    unsigned count = *(const unsigned*)(p + 4);
    p += 8;
    g_tmpls.clear();
    for (unsigned i = 0; i < count; ++i) {
        int idx = *(const unsigned short*)(p);
        g_tmpls.push_back({ idx, p + 4 });
        p += 4 + 64 * 64;
    }
    return !g_tmpls.empty();
}

// ---------------- 图片解码（GDI+ 动态加载） ----------------

typedef int GpStatus;
struct GpRect { int x, y, w, h; };
struct GpBitmapData { unsigned w, h; int stride; int format; void* scan0; unsigned long long reserved; };
struct GpStartupInput { unsigned version; void* callback; int suppressThread; int suppressCodecs; };

static HMODULE g_gp = nullptr;
static GpStatus(__stdcall* pGdipCreateBitmapFromFile)(const wchar_t*, void**) = nullptr;
static GpStatus(__stdcall* pGdipGetImageWidth)(void*, unsigned*) = nullptr;
static GpStatus(__stdcall* pGdipGetImageHeight)(void*, unsigned*) = nullptr;
static GpStatus(__stdcall* pGdipBitmapLockBits)(void*, const GpRect*, unsigned, int, GpBitmapData*) = nullptr;
static GpStatus(__stdcall* pGdipBitmapUnlockBits)(void*, GpBitmapData*) = nullptr;
static GpStatus(__stdcall* pGdipDisposeImage)(void*) = nullptr;
static ULONG_PTR g_gpToken = 0;

static bool InitGdiplus()
{
    if (g_gp) return true;
    g_gp = LoadLibraryW(L"gdiplus.dll");
    if (!g_gp) return false;
    auto startup = (GpStatus(__stdcall*)(ULONG_PTR*, const GpStartupInput*, void*))
        GetProcAddress(g_gp, "GdiplusStartup");
    pGdipCreateBitmapFromFile = (GpStatus(__stdcall*)(const wchar_t*, void**))
        GetProcAddress(g_gp, "GdipCreateBitmapFromFile");
    pGdipGetImageWidth = (GpStatus(__stdcall*)(void*, unsigned*))GetProcAddress(g_gp, "GdipGetImageWidth");
    pGdipGetImageHeight = (GpStatus(__stdcall*)(void*, unsigned*))GetProcAddress(g_gp, "GdipGetImageHeight");
    pGdipBitmapLockBits = (GpStatus(__stdcall*)(void*, const GpRect*, unsigned, int, GpBitmapData*))
        GetProcAddress(g_gp, "GdipBitmapLockBits");
    pGdipBitmapUnlockBits = (GpStatus(__stdcall*)(void*, GpBitmapData*))
        GetProcAddress(g_gp, "GdipBitmapUnlockBits");
    pGdipDisposeImage = (GpStatus(__stdcall*)(void*))GetProcAddress(g_gp, "GdipDisposeImage");
    if (!startup || !pGdipCreateBitmapFromFile || !pGdipGetImageWidth || !pGdipGetImageHeight ||
        !pGdipBitmapLockBits || !pGdipBitmapUnlockBits || !pGdipDisposeImage)
        return false;
    GpStartupInput in = { 1, nullptr, 0, 0 };
    const GpStatus st = startup(&g_gpToken, &in, nullptr);
    return st == 0;
}

static bool DecodeImage(const wchar_t* path, std::vector<unsigned char>& bgr, int& w, int& h)
{
    if (!InitGdiplus()) return false;

    void* bmp = nullptr;
    const GpStatus cs = pGdipCreateBitmapFromFile(path, &bmp);
    if (cs != 0 || !bmp) return false;

    unsigned ww = 0, hh = 0;
    pGdipGetImageWidth(bmp, &ww);
    pGdipGetImageHeight(bmp, &hh);
    if (!ww || !hh) { pGdipDisposeImage(bmp); return false; }

    GpRect rect = { 0, 0, (int)ww, (int)hh };
    GpBitmapData bd = { 0 };
    const int kFormat32bppArgb = 0x0026200A;
    if (pGdipBitmapLockBits(bmp, &rect, 1 /*ImageLockModeRead*/, kFormat32bppArgb, &bd) != 0) {
        pGdipDisposeImage(bmp);
        return false;
    }

    w = (int)ww;
    h = (int)hh;
    bgr.resize((size_t)w * h * 3);
    const unsigned char* src = (const unsigned char*)bd.scan0;
    for (int y = 0; y < h; ++y) {
        const unsigned char* row = src + (size_t)y * bd.stride;
        unsigned char* dst = &bgr[(size_t)y * w * 3];
        for (int x = 0; x < w; ++x) {
            dst[x * 3 + 0] = row[x * 4 + 0];
            dst[x * 3 + 1] = row[x * 4 + 1];
            dst[x * 3 + 2] = row[x * 4 + 2];
        }
    }

    pGdipBitmapUnlockBits(bmp, &bd);
    pGdipDisposeImage(bmp);
    return true;
}
// 双线性缩放（用于把超大截图归一化到 1920 宽）
static void ResizeBgr(const std::vector<unsigned char>& src, int sw, int sh,
                      std::vector<unsigned char>& dst, int dw, int dh)
{
    dst.resize((size_t)dw * dh * 3);
    const float fx = (float)sw / (float)dw;
    const float fy = (float)sh / (float)dh;
    for (int y = 0; y < dh; ++y) {
        const float sy = (y + 0.5f) * fy - 0.5f;
        int y0 = (int)floorf(sy);
        const float ty = sy - y0;
        int y1 = y0 + 1;
        if (y0 < 0) { y0 = 0; }
        if (y1 >= sh) { y1 = sh - 1; }
        for (int x = 0; x < dw; ++x) {
            const float sx = (x + 0.5f) * fx - 0.5f;
            int x0 = (int)floorf(sx);
            const float tx = sx - x0;
            int x1 = x0 + 1;
            if (x0 < 0) { x0 = 0; }
            if (x1 >= sw) { x1 = sw - 1; }
            const size_t i00 = ((size_t)y0 * sw + x0) * 3;
            const size_t i10 = ((size_t)y0 * sw + x1) * 3;
            const size_t i01 = ((size_t)y1 * sw + x0) * 3;
            const size_t i11 = ((size_t)y1 * sw + x1) * 3;
            unsigned char* o = &dst[((size_t)y * dw + x) * 3];
            for (int c = 0; c < 3; ++c) {
                const float v = src[i00 + c] * (1 - tx) * (1 - ty) + src[i10 + c] * tx * (1 - ty) +
                                src[i01 + c] * (1 - tx) * ty + src[i11 + c] * tx * ty;
                o[c] = (unsigned char)(v + 0.5f);
            }
        }
    }
}
// ---------------- 灰度 / 模糊 ----------------

static void ToGray(const std::vector<unsigned char>& bgr, GrayImg& g)
{
    g.px.resize((size_t)g.w * g.h);
    for (size_t i = 0, n = (size_t)g.w * g.h; i < n; ++i) {
        const int b = bgr[i * 3 + 0], gr = bgr[i * 3 + 1], r = bgr[i * 3 + 2];
        g.px[i] = (unsigned char)((r * 299 + gr * 587 + b * 114) / 1000);
    }
}

static void Blur5(GrayImg& g)
{
    static const float k[5] = { 0.06136f, 0.24477f, 0.38774f, 0.24477f, 0.06136f };
    std::vector<unsigned char> tmp(g.px.size());
    const int w = g.w, h = g.h;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int t = -2; t <= 2; ++t) {
                int xx = x + t; if (xx < 0) xx = 0; if (xx >= w) xx = w - 1;
                s += k[t + 2] * g.px[(size_t)y * w + xx];
            }
            tmp[(size_t)y * w + x] = (unsigned char)(s + 0.5f);
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int t = -2; t <= 2; ++t) {
                int yy = y + t; if (yy < 0) yy = 0; if (yy >= h) yy = h - 1;
                s += k[t + 2] * tmp[(size_t)yy * w + x];
            }
            g.px[(size_t)y * w + x] = (unsigned char)(s + 0.5f);
        }
}

// ---------------- 梯度 Hough ----------------

static std::vector<Circle> HoughCircles(const GrayImg& g, int rmin, int rmax,
                                        int edgeThr, int voteThr, int minDist)
{
    const int w = g.w, h = g.h;
    std::vector<short> gx((size_t)w * h, 0), gy((size_t)w * h, 0);
    std::vector<unsigned char> mag((size_t)w * h, 0);

    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const int i = y * w + x;
            const int a = g.px[i - w - 1], b = g.px[i - w], c = g.px[i - w + 1];
            const int d = g.px[i - 1], f = g.px[i + 1];
            const int p = g.px[i + w - 1], q = g.px[i + w], r = g.px[i + w + 1];
            const int dx = (c + 2 * f + r) - (a + 2 * d + p);
            const int dy = (p + 2 * q + r) - (a + 2 * b + c);
            gx[i] = (short)dx; gy[i] = (short)dy;
            int m = (int)(sqrt((double)dx * dx + (double)dy * dy) / 4.0);
            mag[i] = (unsigned char)(m > 255 ? 255 : m);
        }


    std::vector<Circle> found;
    std::vector<unsigned short> acc((size_t)w * h);

    for (int rr = rmin; rr <= rmax; ++rr) {
        memset(acc.data(), 0, (size_t)w * h * sizeof(unsigned short));
        for (int y = 1; y < h - 1; ++y)
            for (int x = 1; x < w - 1; ++x) {
                const int i = y * w + x;
                if (mag[i] < edgeThr) continue;
                const double m = sqrt((double)gx[i] * gx[i] + (double)gy[i] * gy[i]);
                if (m < 1e-6) continue;
                const double ux = gx[i] / m, uy = gy[i] / m;
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    const int cx = (int)(x + sgn * rr * ux + 0.5);
                    const int cy = (int)(y + sgn * rr * uy + 0.5);
                    if (cx > 0 && cx < w - 1 && cy > 0 && cy < h - 1)
                        acc[(size_t)cy * w + cx]++;
                }
            }

        for (int y = 1; y < h - 1; ++y)
            for (int x = 1; x < w - 1; ++x) {
                const int v = acc[(size_t)y * w + x];
                if (v < voteThr) continue;
                bool peak = true;
                for (int dy = -2; dy <= 2 && peak; ++dy)
                    for (int dx = -2; dx <= 2; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        if (acc[(size_t)ny * w + nx] > v) { peak = false; break; }
                    }
                if (peak) found.push_back({ (float)x, (float)y, (float)rr, v });
            }
    }

    std::sort(found.begin(), found.end(),
              [](const Circle& a, const Circle& b) { return a.votes > b.votes; });

    std::vector<Circle> out;
    for (const auto& c : found) {
        bool isNear = false;
        for (const auto& o : out)
            if (fabs(o.x - c.x) < minDist && fabs(o.y - c.y) < minDist) { isNear = true; break; }
        if (!isNear) out.push_back(c);
    }
    return out;
}

// ---------------- 行聚类 ----------------

static std::vector<std::vector<Circle>> BuildRows(std::vector<Circle> cs, float tol)
{
    std::sort(cs.begin(), cs.end(), [](const Circle& a, const Circle& b) { return a.y < b.y; });
    struct Row { float y; std::vector<Circle> items; };
    std::vector<Row> rows;

    for (const auto& c : cs) {
        bool placed = false;
        for (auto& r : rows) {
            if (fabs(r.y - c.y) <= tol) {
                r.items.push_back(c);
                float s = 0;
                for (const auto& i : r.items) s += i.y;
                r.y = s / (float)r.items.size();
                placed = true;
                break;
            }
        }
        if (!placed) rows.push_back({ c.y, { c } });
    }

    std::vector<std::vector<Circle>> out;
    for (auto& r : rows) {
        auto& it = r.items;
        std::sort(it.begin(), it.end(), [](const Circle& a, const Circle& b) { return a.x < b.x; });
        if (it.size() < 3) continue;
        std::vector<float> d;
        for (size_t i = 1; i < it.size(); ++i) d.push_back(it[i].x - it[i - 1].x);
        std::sort(d.begin(), d.end());
        const float med = d[d.size() / 2];
        if (med <= 0) continue;
        std::vector<Circle> keep;
        keep.push_back(it[0]);
        for (size_t i = 1; i < it.size(); ++i)
            if (it[i].x - keep.back().x >= 0.7f * med && it[i].x - keep.back().x <= 1.35f * med)
                keep.push_back(it[i]);
        if (keep.size() >= 3) out.push_back(keep);
    }

    std::sort(out.begin(), out.end(),
              [](const std::vector<Circle>& a, const std::vector<Circle>& b) { return a[0].y < b[0].y; });
    return out;
}

// ---------------- 采样 / 匹配 ----------------

static bool SamplePatch(const GrayImg& g, float cx, float cy, float s, unsigned char out[64 * 64])
{
    if (s < 4) return false;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const float sx = cx - s + (x + 0.5f) * (2 * s / 64.0f) - 0.5f;
            const float sy = cy - s + (y + 0.5f) * (2 * s / 64.0f) - 0.5f;
            int x0 = (int)floorf(sx), y0 = (int)floorf(sy);
            const float fx = sx - (float)x0, fy = sy - (float)y0;
            if (x0 < 0 || y0 < 0 || x0 + 1 >= g.w || y0 + 1 >= g.h) return false;
            const int i00 = y0 * g.w + x0;
            const float v = g.px[i00] * (1 - fx) * (1 - fy) + g.px[i00 + 1] * fx * (1 - fy) +
                            g.px[i00 + g.w] * (1 - fx) * fy + g.px[i00 + g.w + 1] * fx * fy;
            out[y * 64 + x] = (unsigned char)(v + 0.5f);
        }
    }
    return true;
}

static float Ncc(const unsigned char* a, const unsigned char* b)
{
    double ma = 0, mb = 0;
    for (int i = 0; i < 4096; ++i) { ma += a[i]; mb += b[i]; }
    ma /= 4096.0; mb /= 4096.0;
    double num = 0, da = 0, db = 0;
    for (int i = 0; i < 4096; ++i) {
        const double x = a[i] - ma, y = b[i] - mb;
        num += x * y; da += x * x; db += y * y;
    }
    if (da < 1e-9 || db < 1e-9) return 0.0f;
    return (float)(num / sqrt(da * db));
}

static float GreenRatio(const std::vector<unsigned char>& bgr, int w, int h, float cx, float cy, float r)
{
    const int x0 = std::max(0, (int)(cx - r)), x1 = std::min(w, (int)(cx + r));
    const int y0 = std::max(0, (int)(cy - r)), y1 = std::min(h, (int)(cy + r));
    if (x1 <= x0 || y1 <= y0) return 0.0f;

    int hit = 0, total = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const size_t i = ((size_t)y * w + x) * 3;
            const int b = bgr[i], g = bgr[i + 1], rr = bgr[i + 2];
            const int mx = std::max(b, std::max(g, rr)), mn = std::min(b, std::min(g, rr));
            const int delta = mx - mn;
            const int v = mx;
            const int s = mx == 0 ? 0 : delta * 255 / mx;
            int hue = 0;
            if (delta != 0) {
                double hh;
                if (mx == rr) hh = 60.0 * (g - b) / delta;
                else if (mx == g) hh = 60.0 * (b - rr) / delta + 120.0;
                else hh = 60.0 * (rr - g) / delta + 240.0;
                if (hh < 0) hh += 360.0;
                hue = (int)(hh / 2.0);       // OpenCV 0..180
            }
            total++;
            if (hue > 70 && hue < 100 && s > 120 && v > 120) hit++;
        }
    return total ? (float)hit / total : 0.0f;
}

// ---------------- 绿色图标半径估计（用于自适应缩放） ----------------

static float EstimateGreenRadius(const std::vector<unsigned char>& bgr, int w, int h)
{
    std::vector<unsigned char> mask((size_t)w * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = ((size_t)y * w + x) * 3;
            const int b = bgr[i], g = bgr[i + 1], r = bgr[i + 2];
            const int mx = std::max(b, std::max(g, r)), mn = std::min(b, std::min(g, r));
            const int delta = mx - mn;
            const int s = mx == 0 ? 0 : delta * 255 / mx;
            int hue = 0;
            if (delta != 0) {
                double hh;
                if (mx == r) hh = 60.0 * (g - b) / delta;
                else if (mx == g) hh = 60.0 * (b - r) / delta + 120.0;
                else hh = 60.0 * (r - g) / delta + 240.0;
                if (hh < 0) hh += 360.0;
                hue = (int)(hh / 2.0);
            }
            if (hue > 70 && hue < 100 && s > 110 && mx > 100)
                mask[(size_t)y * w + x] = 1;
        }

    std::vector<int> lab((size_t)w * h, 0);
    std::vector<float> radii;
    std::vector<int> stack;
    int next = 0;

    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t idx = (size_t)y * w + x;
            if (!mask[idx] || lab[idx]) continue;
            ++next;
            int minx = x, maxx = x, miny = y, maxy = y, area = 0;
            stack.clear();
            stack.push_back((int)idx);
            lab[idx] = next;
            while (!stack.empty()) {
                const int cur = stack.back();
                stack.pop_back();
                const int cy = cur / w, cx = cur % w;
                ++area;
                if (cx < minx) minx = cx;
                if (cx > maxx) maxx = cx;
                if (cy < miny) miny = cy;
                if (cy > maxy) maxy = cy;
                const int nb[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
                for (int k = 0; k < 4; ++k) {
                    const int nx = cx + nb[k][0], ny = cy + nb[k][1];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    const size_t ni = (size_t)ny * w + nx;
                    if (mask[ni] && !lab[ni]) { lab[ni] = next; stack.push_back((int)ni); }
                }
            }
            const int bw = maxx - minx + 1, bh = maxy - miny + 1;
            if (area < 120) continue;
            const float ar = (float)bw / (float)bh;
            if (ar < 0.7f || ar > 1.4f) continue;
            radii.push_back(bw / 2.0f);
        }

    if (radii.empty()) return 0.0f;
    std::sort(radii.begin(), radii.end());
    return radii[radii.size() / 2];
}
// ---------------- 主流程 ----------------

struct Result {
    int icons = 0;
    int bans = 0;
    int ambiguous = 0;          // 把握不大的图标数（best 与 second 太接近）
    std::vector<std::string> names;
};

static const char* kBannable[] = {
    "炎", "维多利亚", "谢拉格", "叙拉古", "卡西米尔", "萨尔贡", "阿戈尔", "乌萨斯",
    "伊比利亚", "莱塔尼亚", "精准", "奥术", "灵巧", "迅捷", "坚守", "助力",
    "不屈", "突袭", "聚合", "远见", "奇迹"
};

static bool IsBannable(int nameIdx)
{
    for (const char* n : kBannable)
        if (strcmp(n, kTmplNames[nameIdx]) == 0) return true;
    return false;
}

static int RecognizeFile(const wchar_t* path, const std::wstring& outPath, Result& res, std::string& err)
{
    std::vector<unsigned char> bgr;
    int w = 0, h = 0;
    if (!DecodeImage(path, bgr, w, h)) { err = "无法读取图片"; return -1; }
    if (!LoadTemplates()) { err = "模板资源缺失"; return -1; }
    // 按绿色图标半径归一化到「图标半径≈36」的标准尺度：
    // 模板就是在这个尺度下取的，缩放后匹配最稳。
    {
        float rs = EstimateGreenRadius(bgr, w, h);
        if (rs < 6.0f) rs = 33.0f * (float)w / 1920.0f;
        if (rs > 1.0f) {
            float sc = 36.0f / rs;
            if (sc < 0.30f) sc = 0.30f;
            if (sc > 4.00f) sc = 4.00f;
            if (sc < 0.85f || sc > 1.18f) {
                const int nw = (int)(w * sc + 0.5f);
                const int nh = (int)(h * sc + 0.5f);
                if (nw >= 160 && nh >= 100) {
                    std::vector<unsigned char> scaled;
                    ResizeBgr(bgr, w, h, scaled, nw, nh);
                    bgr.swap(scaled);
                    w = nw;
                    h = nh;
                }
            }
        }
    }

    GrayImg gray, raw;
    gray.w = raw.w = w;
    gray.h = raw.h = h;
    ToGray(bgr, gray);
    ToGray(bgr, raw);
    Blur5(gray);

    auto countIcons = [](const std::vector<std::vector<Circle>>& rs) {
        int n = 0;
        for (const auto& r : rs) n += (int)r.size();
        return n;
    };

    // 第一遍：沿用原来的固定半径范围（对 1920×1080 截图最稳）
    auto circles = HoughCircles(gray, 24, 42, g_edgeThr, g_voteThr, 60);
    auto rows = BuildRows(circles, 26.0f);

    // 第二遍：识别不足时按绿色图标估半径，适配放大/缩小的截图
    if (countIcons(rows) < 20) {
        float r0 = EstimateGreenRadius(bgr, w, h);
        if (r0 < 6.0f) r0 = 33.0f * (float)w / 1920.0f;   // 没有绿底时按画面宽度估
        if (r0 < 8.0f) r0 = 8.0f;
        const int rmin = std::max(8, (int)(r0 * 0.72f));
        const int rmax = std::max(rmin + 4, (int)(r0 * 1.35f));
        const float rowTol = std::max(8.0f, r0 * 0.7f);
        auto c2 = HoughCircles(gray, rmin, rmax, g_edgeThr, g_voteThr, (int)std::max(20.0f, r0 * 1.6f));
        auto r2 = BuildRows(c2, rowTol);
        if (countIcons(r2) > countIcons(rows)) { circles.swap(c2); rows.swap(r2); }
    }

    res.icons = 0;
    res.bans = 0;
    res.ambiguous = 0;
    res.names.clear();

    std::vector<std::string> bannedSet;
    for (const auto& row : rows) {
        for (const auto& c : row) {
            unsigned char patch[64 * 64];
            const float s = c.r * 0.92f;
            if (!SamplePatch(raw, c.x, c.y, s, patch)) continue;

            int best = -1;
            float bestScore = -1;
            for (size_t t = 0; t < g_tmpls.size(); ++t) {
                const float sc = fabsf(Ncc(patch, g_tmpls[t].px));
                if (sc > bestScore) { bestScore = sc; best = (int)t; }
            }
            res.icons++;
            if (best >= 0) {
                // 只和「不同盟约」的次优比，避免同一盟约的多个模板被判成歧义
                const int bestName = g_tmpls[best].nameIdx;
                float secondOther = -1;
                for (size_t t = 0; t < g_tmpls.size(); ++t) {
                    if (g_tmpls[t].nameIdx == bestName) continue;
                    const float sc = fabsf(Ncc(patch, g_tmpls[t].px));
                    if (sc > secondOther) secondOther = sc;
                }
                if (bestScore < 0.55f || (bestScore - secondOther) < 0.06f) res.ambiguous++;
            }
            if (best >= 0 && bestScore > 0.45f) {
                const int nameIdx = g_tmpls[best].nameIdx;
                const float gr = GreenRatio(bgr, w, h, c.x, c.y, c.r);
                if (gr <= 0.3f && IsBannable(nameIdx)) {
                    bool dup = false;
                    for (const auto& n : bannedSet) if (n == kTmplNames[nameIdx]) { dup = true; break; }
                    if (!dup) bannedSet.push_back(kTmplNames[nameIdx]);
                }
            }
        }
    }

    res.bans = (int)bannedSet.size();
    res.names = bannedSet;

    FILE* f = _wfopen(outPath.c_str(), L"wb");
    if (!f) { err = "无法写出结果文件"; return -1; }
    // 首行统计（# 开头，导入时会被跳过）
    {
        char head[96];
        sprintf(head, "#icons=%d ambiguous=%d bans=%d\n", res.icons, res.ambiguous, (int)bannedSet.size());
        fwrite(head, 1, strlen(head), f);
    }
    for (const auto& n : bannedSet) { fwrite(n.data(), 1, n.size(), f); fputc('\n', f); }
    fclose(f);

    return res.icons < 20 ? 2 : 0;
}

// ---------------- CLI ----------------

static std::wstring DirOf(const std::wstring& p)
{
    size_t k = p.find_last_of(L"\\/");
    return k == std::wstring::npos ? std::wstring(L".") : p.substr(0, k);
}

static std::vector<std::wstring> SplitCmdLine(const std::wstring& cmd)
{
    std::vector<std::wstring> out;
    size_t i = 0;
    while (i < cmd.size()) {
        while (i < cmd.size() && (cmd[i] == L' ' || cmd[i] == L'\t')) ++i;
        if (i >= cmd.size()) break;
        std::wstring cur;
        bool q = false;
        while (i < cmd.size()) {
            const wchar_t c = cmd[i];
            if (c == L'"') { q = !q; ++i; continue; }
            if (!q && (c == L' ' || c == L'\t')) break;
            cur += c;
            ++i;
        }
        out.push_back(cur);
    }
    return out;
}

// ---------------- 对外接口（供主程序调用） ----------------

extern "C" int RecogRun(const wchar_t* imagePath, const wchar_t* outPath,
                        int* outIcons, int* outBans, int* outAmbiguous, char* errBuf, int errBufSize)
{
    Result res;
    std::string err;
    const int code = RecognizeFile(imagePath, std::wstring(outPath), res, err);
    if (outIcons) *outIcons = res.icons;
    if (outBans) *outBans = res.bans;
    if (outAmbiguous) *outAmbiguous = res.ambiguous;
    if (errBuf && errBufSize > 0) {
        const int n = (int)err.size() < errBufSize - 1 ? (int)err.size() : errBufSize - 1;
        memcpy(errBuf, err.data(), n);
        errBuf[n] = 0;
    }
    return code;
}