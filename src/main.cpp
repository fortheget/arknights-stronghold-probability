// 干员检索 · 概率版 v6
// 在「干员检索 0.3.0」数据基础上重做：
//   - 词条 ban（大盟约全 ban 才移除 / 只有小盟约则小盟约全 ban 才移除）
//   - 多选干员，表格显示某级商店下的「单次刷新概率」与「碰奖励概率」
//   - 编队保存 / 调用 / 删除
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <commdlg.h>
#include "recog.h"
#include <string>
#include <vector>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cwchar>
#include <io.h>
#include <fcntl.h>
#include <cmath>
#include "data_ops.h"

// ---------------- 控件 ID ----------------
#define ID_TAG_BASE   1000
#define ID_TAGNAME_BASE 1500
#define ID_LIST       2000
#define ID_SEARCH     2001
#define ID_LEVEL_BASE 2100
#define ID_RELOAD     3000
#define ID_EXPORT     3001
#define ID_HELP       3002
#define ID_UNBANALL   3003
#define ID_TABLE      4000
#define ID_TEAM_COMBO 4001
#define ID_TEAM_SAVE  4002
#define ID_TEAM_DEL   4003
#define ID_SUMMARY    4004
#define ID_STATUS     4005
#define ID_TABLE2     4006
#define ID_FOCUS      4007
#define ID_LISTTITLE  4008
#define ID_POOLTIER_BASE 2700
#define ID_CLEAR_TABLE   2800
#define ID_HAVE_BASE  2200
#define ID_MODE_BASE  2300
#define ID_TOGGLE_GRADES 2400
#define ID_LOAD_BAN   2500
#define ID_RECOGNIZE  2600

static HINSTANCE g_inst;
static int g_recogIcons = 0;
static int g_recogAmbiguous = 0;
static HWND g_hMain, g_hList, g_hSearch, g_hTable, g_hTable2, g_hTeamCombo, g_hSummary, g_hStatus, g_hFocus, g_hListTitle;
static HWND g_hTag[kTagCount];
static HWND g_hTagName[kTagCount];
static HWND g_hLevelBtn[6];
static HWND g_hHaveBtn[3];
static HWND g_hPoolBtn[7];
static HWND g_hBtnClear;
static HWND g_hModeBtn[2];
static HWND g_hBtnCollapse;
static bool g_collapseGrades = false;
static HFONT g_font;

static bool g_banned[kTagCount];
static int  g_copies[kOpCount];
static bool g_selected[kOpCount];
static int  g_level = 1;
static int  g_focus = -1;
static int  g_fodderHave = 2;   // 碰料已有张数 0/1/2（默认 2）
static int  g_poolTier = 0;     // 牌库过滤：0=全部，1..6=只看该阶
static int  g_costMode = 0;     // 0=全成本（含刷新） 1=顺带碰（只算补买）
static std::wstring g_exeDir;

// ---- Fluent 风配色与状态 ----
static HBRUSH g_bgBrush;      // 窗口底色
static HBRUSH g_cardBrush;    // 卡片白
static HWND   g_hoverCtl;     // 当前鼠标悬停控件
static int    g_hoverRow = -1;

static const COLORREF kBg         = RGB(243, 243, 243);
static const COLORREF kCard       = RGB(255, 255, 255);
static const COLORREF kStroke     = RGB(233, 233, 233);
static const COLORREF kStroke2    = RGB(212, 212, 212);
static const COLORREF kText       = RGB(26, 26, 26);
static const COLORREF kMuted      = RGB(96, 96, 96);
static const COLORREF kAccent     = RGB(15, 108, 189);
static const COLORREF kAccentHot  = RGB(28, 122, 204);
static const COLORREF kSelBg      = RGB(232, 242, 252);
static const COLORREF kHoverBg    = RGB(246, 246, 246);
static const COLORREF kLine       = kStroke2;
static const COLORREF kBannedText = RGB(171, 171, 171);
static const COLORREF kBannedBg   = kCard;

struct Team { std::wstring name; std::vector<int> ops; };
static std::vector<Team> g_teams;
static std::vector<int> g_tableOps;   // 结果表第 n 行对应的干员

// ---------------- 小工具 ----------------
static std::wstring Fmt(const wchar_t* fmt, ...)
{
    wchar_t buf[1024];
    buf[0] = L'\0';
    va_list ap;
    va_start(ap, fmt);
    vswprintf(buf, sizeof(buf) / sizeof(buf[0]), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) / sizeof(buf[0]) - 1] = L'\0';
    return std::wstring(buf);
}

static std::wstring ExeDir()
{
    wchar_t path[MAX_PATH] = { 0 };
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path);
    size_t p = s.find_last_of(L"\\/");
    return (p == std::wstring::npos) ? std::wstring(L".") : s.substr(0, p);
}

static std::wstring Lower(std::wstring s)
{
    for (auto& c : s) { if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a'); }
    return s;
}

// ---------------- 词条与 ban ----------------
static bool IsMajorTag(int t) { return t >= 0 && t <= 9; }
static bool IsMinorTag(int t) { return t >= 10 && t <= 20; }

static bool OpBanned(int i)
{
    bool hasMajor = false, allMajorBanned = true;
    bool hasMinor = false, allMinorBanned = true;
    for (int k = 0; k < 3; ++k) {
        int t = kOps[i].t[k];
        if (t < 0 || t >= kTagCount) continue;
        if (IsMajorTag(t)) {
            hasMajor = true;
            if (!g_banned[t]) allMajorBanned = false;
        } else {
            // 小盟约；特殊词条（投资人 / 协防干员 / 调和）是「不可 ban 的小盟约」
            hasMinor = true;
            if (IsMinorTag(t)) {
                if (!g_banned[t]) allMinorBanned = false;
            } else {
                allMinorBanned = false;   // 特殊小盟约永远不算「被 ban」
            }
        }
    }
    if (hasMajor) return allMajorBanned;
    if (hasMinor) return allMinorBanned;
    return false;
}

static std::wstring OpTagText(int i)
{
    std::wstring s;
    for (int k = 0; k < 3; ++k) {
        int t = kOps[i].t[k];
        if (t >= 0 && t < kTagCount) {
            if (!s.empty()) s += L"/";
            s += kTagNames[t];
        }
    }
    if (s.empty()) s = L"无词条";
    return s;
}

static std::wstring OpLabel(int i)
{
    return Fmt(L"%03d  %s  %d阶  %s", i + 1, kOps[i].name, kOps[i].tier, OpTagText(i).c_str());
}

// ---------------- 价格与期望资金 ----------------
// 购入价：1 阶 2；2~4 阶 3；5~6 阶 4。特例：真理 / 至简 1；奥斯塔 / 忍冬 2。
static int PriceOf(int i)
{
    const wchar_t* n = kOps[i].name;
    if (!wcscmp(n, L"真理") || !wcscmp(n, L"至简")) return 1;
    if (!wcscmp(n, L"奥斯塔") || !wcscmp(n, L"忍冬")) return 2;
    const int t = kOps[i].tier;
    if (t <= 1) return 2;
    if (t <= 4) return 3;
    return 4;
}

// 期望资金 = 刷新期望次数（每次 1 金）× 1 + 干员售价
static double ExpectedGold(double p, int price)
{
    if (p <= 0) return 0;
    return 1.0 / p + price;
}

static std::wstring GoldText(double p, int price)
{
    if (p <= 0) return L"—";
    const double g = ExpectedGold(p, price);
    if (g > 99999.0) return L">99999";
    return Fmt(L"%.0f", g);
}

// ≤level 牌库（未 ban）所有干员的平均售价
static double AvgPriceOfPool(int level)
{
    long long sum = 0;
    int n = 0;
    for (int i = 0; i < kOpCount; ++i) {
        if (kOps[i].tier <= level && !OpBanned(i)) { sum += PriceOf(i); n++; }
    }
    return n > 0 ? (double)sum / (double)n : 0.0;
}


static std::wstring CostText(double v)
{
    if (v < 0) return L"—";
    if (v > 999999.0) return L">999999";
    return Fmt(L"%.0f", v);
}

// ---------------- 概率 ----------------
static int DrawCount(int level)
{
    if (level <= 1) return 3;
    if (level <= 3) return 4;
    return 5;
}

struct Stats {
    long long N = 0;
    int k = 0;
    int poolOps = 0;
};

static Stats ComputeFull(int level)
{
    Stats st;
    for (int i = 0; i < kOpCount; ++i) {
        if (kOps[i].tier <= level && !OpBanned(i)) {
            st.N += g_copies[i];
            st.poolOps++;
        }
    }
    st.k = DrawCount(level);
    if (st.N > 0 && st.k > st.N) st.k = (int)st.N;
    return st;
}

static double ProbAtLeastOne(long long N, long long c, int k)
{
    if (N <= 0 || c <= 0 || k <= 0) return 0.0;
    if (c >= N) return 1.0;
    if (k > N) k = (int)N;
    double miss = 1.0;
    for (int i = 0; i < k; ++i) {
        double num = (double)(N - c - i);
        if (num <= 0.0) return 1.0;
        miss *= num / (double)(N - i);
    }
    return 1.0 - miss;
}

// 碰奖励：从某一阶牌库按份数加权、抽 k 个不同名干员，目标出现在其中的概率
static double ProbInTopK(const std::vector<long long>& w, int targetIdx, int k)
{
    const int n = (int)w.size();
    if (targetIdx < 0 || targetIdx >= n) return 0.0;
    long long W = 0;
    for (long long x : w) W += x;
    const long long wt = w[targetIdx];
    if (W <= 0 || wt <= 0) return 0.0;

    int kk = (k < n) ? k : n;
    const double Wd = (double)W;
    double p = (double)wt / Wd;

    if (kk >= 2) {
        double p2 = 0.0;
        for (int j = 0; j < n; ++j) {
            if (j == targetIdx) continue;
            double wj = (double)w[j];
            p2 += (wj / Wd) * ((double)wt / (Wd - wj));
        }
        p += p2;
    }
    if (kk >= 3) {
        double p3 = 0.0;
        for (int j = 0; j < n; ++j) {
            if (j == targetIdx) continue;
            double wj = (double)w[j];
            double base = wj / Wd;
            double rest = Wd - wj;
            for (int m = 0; m < n; ++m) {
                if (m == targetIdx || m == j) continue;
                double wm = (double)w[m];
                double r2 = rest - wm;
                if (r2 <= 1e-12) continue;
                p3 += base * (wm / rest) * ((double)wt / r2);
            }
        }
        p += p3;
    }
    if (p < 0.0) p = 0.0;
    if (p > 1.0) p = 1.0;
    return p;
}

// 组合数 C(n, k)（k 很小，直接连乘）
static double CombSmall(double n, int k)
{
    if (k < 0 || n < k) return 0.0;
    double r = 1.0;
    for (int i = 0; i < k; ++i) r *= (n - i) / (double)(i + 1);
    return r;
}

// 一次刷新抽到 x 个目标份的概率（超几何，不放回）
static double HyperPmf(double N, double c, int k, int x)
{
    if (x < 0 || x > k || x > c) return 0.0;
    const double denom = CombSmall(N, k);
    if (denom <= 0) return 0.0;
    return CombSmall(c, x) * CombSmall(N - c, k - x) / denom;
}

// 从「已有 s 张」起凑够 3 张同名的期望刷新次数（增量服从超几何）
static double EThreeFrom(int have, double N, double c, int k)
{
    if (N <= 0 || c <= 0 || k <= 0) return 0.0;
    const double P0 = HyperPmf(N, c, k, 0);
    const double P1 = HyperPmf(N, c, k, 1);
    const double P2 = HyperPmf(N, c, k, 2);
    const double d = 1.0 - P0;
    if (d <= 1e-12) return 1.0;
    const double E2 = 1.0 / d;
    if (have >= 2) return E2;
    const double E1 = (1.0 + P1 * E2) / d;
    if (have == 1) return E1;
    return (1.0 + P1 * E1 + P2 * E2) / d;
}

// ≤level 牌库凑一次碰的期望刷新：按「抽到 k 阶干员的概率」加权
static double FodderRefreshExpect(int level, const Stats& shop, int have)
{
    if (shop.N <= 0) return 0.0;
    double sum = 0.0;
    for (int tier = 1; tier <= level; ++tier) {
        double copies = 0.0;
        int cnt = 0;
        for (int i = 0; i < kOpCount; ++i) {
            if (kOps[i].tier == tier && !OpBanned(i)) { copies += (double)g_copies[i]; cnt++; }
        }
        if (cnt == 0 || copies <= 0) continue;
        const double p = copies / (double)shop.N;
        const double cbar = copies / (double)cnt;
        sum += p * EThreeFrom(have, (double)shop.N, cbar, shop.k);
    }
    return sum;
}

// 碰牌预计资金 = (凑一次碰的期望刷新 + 3 × 均价) ÷ 碰奖励命中概率
static double PengGold(int level, int opIdx, int rewardTier, const std::vector<long long>& rw,
                       const std::vector<int>& rids, const Stats& shop)
{
    if (opIdx < 0 || OpBanned(opIdx) || kOps[opIdx].tier != rewardTier) return -1.0;
    int tpos = -1;
    for (size_t k = 0; k < rids.size(); ++k) if (rids[k] == opIdx) { tpos = (int)k; break; }
    if (tpos < 0) return -1.0;
    const double p = ProbInTopK(rw, tpos, 3);
    if (p <= 0.0) return -1.0;

    const int have = (g_fodderHave < 0) ? 0 : (g_fodderHave > 2 ? 2 : g_fodderHave);
    const double buy = (double)(3 - have) * AvgPriceOfPool(level);
    return buy / p;                                      // 顺带碰：只算补买的那几张
}
// 某一阶的奖励牌库（只含该阶、未 ban 的干员）
static void BuildRewardPool(int tier, std::vector<long long>& w, std::vector<int>& ids,
                            long long& W, int& names)
{
    w.clear(); ids.clear(); W = 0; names = 0;
    for (int i = 0; i < kOpCount; ++i) {
        if (kOps[i].tier == tier && !OpBanned(i)) {
            w.push_back(g_copies[i]);
            ids.push_back(i);
            W += g_copies[i];
            names++;
        }
    }
}

// ---------------- 配置文件 ----------------
static std::wstring IniPath() { return g_exeDir + L"\\牌库配置.ini"; }
static std::wstring TeamPath() { return g_exeDir + L"\\编队.txt"; }

static void ResetCopiesToDefault()
{
    for (int i = 0; i < kOpCount; ++i) g_copies[i] = kDefaultCopies[kOps[i].tier];
}

static std::string ReadFileBytes(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    DWORD size = GetFileSize(h, nullptr);
    if (size == INVALID_FILE_SIZE || size > (1u << 20)) { CloseHandle(h); return std::string(); }
    std::string raw(size, '\0');
    DWORD got = 0;
    ReadFile(h, &raw[0], size, &got, nullptr);
    raw.resize(got);
    CloseHandle(h);
    return raw;
}

static bool WriteFileUtf8(const std::wstring& path, const std::wstring& text)
{
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string raw(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &raw[0], bytes, nullptr, nullptr);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    WriteFile(h, raw.data(), (DWORD)raw.size(), &wrote, nullptr);
    CloseHandle(h);
    return true;
}

static std::wstring BytesToWide(const std::string& raw)
{
    if (raw.empty()) return std::wstring();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
    std::wstring w;
    if (wlen > 0) {
        w.resize(wlen);
        MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), &w[0], wlen);
    } else {
        wlen = MultiByteToWideChar(CP_ACP, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
        if (wlen > 0) {
            w.resize(wlen);
            MultiByteToWideChar(CP_ACP, 0, raw.c_str(), (int)raw.size(), &w[0], wlen);
        }
    }
    return w;
}

static std::vector<std::wstring> SplitLines(const std::wstring& w)
{
    std::vector<std::wstring> lines;
    size_t pos = 0;
    while (pos <= w.size()) {
        size_t eol = w.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = w.size();
        std::wstring line = w.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t')) line.pop_back();
        lines.push_back(line);
        if (eol == w.size()) break;
    }
    return lines;
}

static void ReadIni()
{
    ResetCopiesToDefault();
    std::string raw = ReadFileBytes(IniPath());
    if (raw.empty()) return;
    for (auto& line : SplitLines(BytesToWide(raw))) {
        if (line.empty() || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        int id = _wtoi(line.substr(0, eq).c_str());
        int n = _wtoi(line.substr(eq + 1).c_str());
        if (id >= 1 && id <= kOpCount && n >= 0 && n <= 999) g_copies[id - 1] = n;
    }
}

static void WriteIni()
{
    std::wstring s;
    s += L"# 牌库配置：每个干员的牌库份数（单次刷新按份数加权）\n";
    s += L"# 改完保存，回到程序点「重载牌库」即可生效。\n";
    s += L"# 默认份数：1阶24 2阶28 3阶36 4阶32 5阶16 6阶10\n";
    s += L"# 格式：编号=份数（编号 001~141，与干员表一致）\n";
    for (int i = 0; i < kOpCount; ++i) s += Fmt(L"%03d=%d\n", i + 1, g_copies[i]);
    if (!WriteFileUtf8(IniPath(), s))
        MessageBoxW(g_hMain, L"写入失败，请检查程序所在目录是否可写。", L"导出牌库配置", MB_ICONERROR);
    else
        MessageBoxW(g_hMain, Fmt(L"已导出到：\n%s", IniPath().c_str()).c_str(), L"导出牌库配置", MB_ICONINFORMATION);
}

static void Recompute();
static int ImportBannedFile(bool quiet);
static void RefreshTable();
// 读取 ban识别.txt；quiet=false 时弹提示。返回 ban 的词条数，失败 -1
static int ImportBannedFile(bool quiet)
{
    const std::wstring path = g_exeDir + L"\\ban识别.txt";
    std::string raw = ReadFileBytes(path);
    if (raw.empty()) {
        // 兼容旧版识别器：结果写在它自己所在目录
        const std::wstring alt = g_exeDir + L"\\识别器\\ban识别.txt";
        if (GetFileAttributesW(alt.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(alt.c_str(), path.c_str(), FALSE);
            raw = ReadFileBytes(path);
        }
    }
    if (raw.empty()) {
        if (!quiet) {
            const bool exists = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
            MessageBoxW(g_hMain,
                exists
                    ? L"识别结果为空：这张截图没有识别到被 ban 的盟约，或识别失败。\n建议重新截图（只截盟约面板、保持 100% 缩放、不要遮挡图标）。"
                    : L"没有找到 ban识别.txt。\n请确认「ban_recognizer.exe」与程序在同一目录（或「识别器」子目录）后重试。",
                L"读取识别", MB_ICONWARNING);
        }
        return -1;
    }

    for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;

    int n = 0;
    for (auto& line : SplitLines(BytesToWide(raw))) {
        std::wstring s = line;
        while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r')) s.pop_back();
        if (s.empty() || s[0] == L'#') continue;
        for (int i = 0; i < 21; ++i) {
            if (s == kTagNames[i]) {
                if (!g_banned[i]) { g_banned[i] = true; n++; }
                break;
            }
        }
    }

    for (int i = 0; i < kTagCount; ++i)
        if (g_hTag[i]) InvalidateRect(g_hTag[i], nullptr, TRUE);
    if (g_hList) Recompute();
    if (!quiet)
        MessageBoxW(g_hMain, Fmt(L"已按识别结果 ban 了 %d 个词条。", n).c_str(),
                    L"读取识别", MB_ICONINFORMATION);
    return n;
}

// 内置识别器（已并入本程序，无需外部 exe）
static int RunRecognizer(const std::wstring& imagePath)
{
    const std::wstring outFile = g_exeDir + L"\\ban识别.txt";
    DeleteFileW(outFile.c_str());

    int icons = 0, bans = 0, amb = 0;
    char err[256] = { 0 };
    const int code = RecogRun(imagePath.c_str(), outFile.c_str(), &icons, &bans, &amb, err, sizeof(err));
    g_recogIcons = icons;
    g_recogAmbiguous = amb;
    if (code < 0 && err[0]) {
        std::wstring msg = L"识别失败：";
        msg += BytesToWide(std::string(err));
        MessageBoxW(g_hMain, msg.c_str(), L"截图识别", MB_ICONERROR);
    }
    return code;
}
// 选一张截图 -> 调识别器 -> 导入结果
static void RecognizeFromImage()
{
    wchar_t file[MAX_PATH] = { 0 };
    OPENFILENAMEW ofn = { 0 };
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hMain;
    ofn.lpstrFilter = L"截图\0*.png;*.jpg;*.jpeg;*.bmp\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"选择包含盟约面板的截图";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    const int code = RunRecognizer(file);
    if (code < 0) {
        MessageBoxW(g_hMain,
            L"没能启动识别器。请确认 ban_recognizer.exe 与程序在同一目录（或「识别器」子目录）。",
            L"截图识别", MB_ICONERROR);
        return;
    }
    if (code == 0 && g_recogAmbiguous >= 3) {
        MessageBoxW(g_hMain,
            Fmt(L"识别完成：%d 个图标，其中 %d 个把握不大（可能是同形状的盟约）。\n"
                 L"已按最可能的结果勾选，请核对右侧 ban 列表。", g_recogIcons, g_recogAmbiguous).c_str(),
            L"截图识别", MB_ICONINFORMATION);
    }
    if (code == 2) {
        const int got = ImportBannedFile(true);
        MessageBoxW(g_hMain,
            got > 0
                ? L"这张截图识别不完整（背景干扰、缩放或裁剪导致）。\n"
                  L"已按识别到的部分勾选，请核对。\n\n"
                  L"建议重新截图：只截「盟约面板」、保持 100% UI 缩放、图标不要被遮挡。"
                : L"这张截图没能识别出盟约图标。\n\n"
                  L"建议重新截图：只截「盟约面板」、保持 100% UI 缩放、图标不要被遮挡。",
            L"截图识别", MB_ICONWARNING);
        if (got <= 0) return;
    } else if (code != 0) {
        MessageBoxW(g_hMain, Fmt(L"识别器返回错误（代码 %d）。", code).c_str(), L"截图识别", MB_ICONERROR);
        return;
    } else {
        ImportBannedFile(false);
    }
}

// ---------------- 编队读写 ----------------// ---------------- 编队读写 ----------------
static void LoadTeams()
{
    g_teams.clear();
    std::string raw = ReadFileBytes(TeamPath());
    if (raw.empty()) return;
    for (auto& line : SplitLines(BytesToWide(raw))) {
        if (line.empty() || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        Team t;
        t.name = line.substr(0, eq);
        while (!t.name.empty() && t.name.back() == L' ') t.name.pop_back();
        std::wstring list = line.substr(eq + 1);
        size_t p = 0;
        while (p < list.size()) {
            size_t c = list.find(L',', p);
            if (c == std::wstring::npos) c = list.size();
            int id = _wtoi(list.substr(p, c - p).c_str());
            if (id >= 1 && id <= kOpCount) t.ops.push_back(id - 1);
            p = c + 1;
        }
        if (!t.name.empty()) g_teams.push_back(t);
    }
}

static void SaveTeams()
{
    std::wstring s;
    s += L"# 编队：每行「编队名=编号,编号,...」（编号 001~141）\n";
    for (auto& t : g_teams) {
        s += t.name + L"=";
        for (size_t i = 0; i < t.ops.size(); ++i) {
            if (i) s += L",";
            s += Fmt(L"%03d", t.ops[i] + 1);
        }
        s += L"\n";
    }
    if (!WriteFileUtf8(TeamPath(), s))
        MessageBoxW(g_hMain, L"写入编队失败，请检查程序所在目录是否可写。", L"编队", MB_ICONERROR);
}

static void RefreshTeamCombo()
{
    SendMessageW(g_hTeamCombo, CB_RESETCONTENT, 0, 0);
    for (auto& t : g_teams) SendMessageW(g_hTeamCombo, CB_ADDSTRING, 0, (LPARAM)t.name.c_str());
    SetWindowTextW(g_hTeamCombo, L"");
}

// ---------------- 界面刷新 ----------------
static void CollectSelection()
{
    // 只更新「可见项」的勾选状态，被搜索过滤掉的项目保留原状态
    int count = (int)SendMessageW(g_hList, LB_GETCOUNT, 0, 0);
    for (int i = 0; i < count; ++i) {
        int op = (int)SendMessageW(g_hList, LB_GETITEMDATA, i, 0);
        if (op >= 0 && op < kOpCount)
            g_selected[op] = (SendMessageW(g_hList, LB_GETSEL, i, 0) > 0) && !OpBanned(op);
    }
}

static void FillList()
{
    wchar_t query[128] = { 0 };
    GetWindowTextW(g_hSearch, query, sizeof(query) / sizeof(query[0]));
    std::wstring q = Lower(query);

    SendMessageW(g_hList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_hList, LB_RESETCONTENT, 0, 0);

    int shown = 0;
    for (int i = 0; i < kOpCount; ++i) {
        if (g_poolTier && kOps[i].tier != g_poolTier) continue;   // 按「阶」过滤牌库
        std::wstring label = OpLabel(i);
        if (!q.empty() && Lower(label).find(q) == std::wstring::npos) continue;
        shown++;
        int idx = (int)SendMessageW(g_hList, LB_ADDSTRING, 0, (LPARAM)label.c_str());
        SendMessageW(g_hList, LB_SETITEMDATA, idx, (LPARAM)i);
        if (g_selected[i]) SendMessageW(g_hList, LB_SETSEL, TRUE, idx);
    }
    SendMessageW(g_hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hList, nullptr, TRUE);
    if (g_hListTitle) {
        if (g_poolTier)
            SetWindowTextW(g_hListTitle, Fmt(L"干员牌库 · %d 阶（%d 人）", g_poolTier, shown).c_str());
        else
            SetWindowTextW(g_hListTitle, Fmt(L"干员牌库 · 全部（%d 人）", shown).c_str());
    }
}

static void SetCell(int row, int col, const std::wstring& text)
{
    LVITEMW it = { 0 };
    it.iSubItem = col;
    it.pszText = (LPWSTR)text.c_str();
    SendMessageW(g_hTable, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static void SetCell2(int row, int col, const std::wstring& text)
{
    LVITEMW it = { 0 };
    it.iSubItem = col;
    it.pszText = (LPWSTR)text.c_str();
    SendMessageW(g_hTable2, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static std::wstring PctText(double p) { return Fmt(L"%.3f%%", p * 100.0); }

// 右下方「各阶商店」区块的折叠/展开布局
static void ApplyGradeLayout()
{
    if (!g_hBtnCollapse) return;
    if (g_collapseGrades) {
        ShowWindow(g_hFocus, SW_HIDE);
        ShowWindow(g_hTable2, SW_HIDE);
        SetWindowPos(g_hTable, nullptr, 788, 174, 464, 386, SWP_NOZORDER);
        SetWindowPos(g_hSummary, nullptr, 788, 568, 464, 20, SWP_NOZORDER);
        SetWindowTextW(g_hBtnCollapse, L"展开各阶");
    } else {
        ShowWindow(g_hFocus, SW_SHOW);
        ShowWindow(g_hTable2, SW_SHOW);
        SetWindowPos(g_hTable, nullptr, 788, 174, 464, 190, SWP_NOZORDER);
        SetWindowPos(g_hFocus, nullptr, 788, 372, 300, 20, SWP_NOZORDER);
        SetWindowPos(g_hTable2, nullptr, 788, 394, 464, 190, SWP_NOZORDER);
        SetWindowPos(g_hSummary, nullptr, 788, 592, 464, 20, SWP_NOZORDER);
        SetWindowTextW(g_hBtnCollapse, L"收起各阶");
    }
    InvalidateRect(GetParent(g_hTable), nullptr, TRUE);
}

static void RefreshTable()
{
    SendMessageW(g_hTable, LVM_DELETEALLITEMS, 0, 0);
    SendMessageW(g_hTable2, LVM_DELETEALLITEMS, 0, 0);

    Stats st = ComputeFull(g_level);
    const int rewardTier = (g_level >= 6) ? 6 : (g_level + 1);

    std::vector<long long> rw;
    std::vector<int> rids;
    long long RW = 0;
    int rnames = 0;
    BuildRewardPool(rewardTier, rw, rids, RW, rnames);

    g_tableOps.clear();
    int row = 0;
    int selCount = 0;
    for (int i = 0; i < kOpCount; ++i) {
        if (!g_selected[i] || OpBanned(i)) continue;   // 被 ban 的干员不进表格
        selCount++;
        g_tableOps.push_back(i);

        const int price = PriceOf(i);
        std::wstring dir = L"—", pen = L"—", dirGold = L"—", pengGold = L"—";
        if (!OpBanned(i) && kOps[i].tier <= g_level) {
            const double p = ProbAtLeastOne(st.N, g_copies[i], st.k);
            dir = PctText(p);
            dirGold = GoldText(p, price);
        }
        if (!OpBanned(i) && kOps[i].tier == rewardTier) {
            int tpos = -1;
            for (size_t k = 0; k < rids.size(); ++k) if (rids[k] == i) { tpos = (int)k; break; }
            const double pp = ProbInTopK(rw, tpos, 3);
            pen = PctText(pp);
            pengGold = CostText(PengGold(g_level, i, rewardTier, rw, rids, st));
        }

        LVITEMW it = { 0 };
        it.mask = LVIF_TEXT;
        it.iItem = row;
        it.iSubItem = 0;
        std::wstring name = Fmt(L"%03d %s", i + 1, kOps[i].name);
        it.pszText = (LPWSTR)name.c_str();
        SendMessageW(g_hTable, LVM_INSERTITEMW, 0, (LPARAM)&it);

        SetCell(row, 1, dir);
        SetCell(row, 2, pen);
        SetCell(row, 3, dirGold);
        SetCell(row, 4, pengGold);
        row++;
    }

    // ---- 各阶商店预计资金（焦点干员）----
    int f = g_focus;
    if (f < 0 || f >= kOpCount || !g_selected[f]) {
        f = -1;
        for (int i = 0; i < kOpCount; ++i) if (g_selected[i]) { f = i; break; }
    }
    if (f >= 0)
        SetWindowTextW(g_hFocus, Fmt(L"各阶商店 · 预计资金（%03d %s，售价 %d 金）",
                                     f + 1, kOps[f].name, PriceOf(f)).c_str());
    else
        SetWindowTextW(g_hFocus, L"各阶商店 · 预计资金（未选择干员）");

    for (int lv = 1; lv <= 6; ++lv) {
        Stats s2 = ComputeFull(lv);
        const int rt2 = (lv >= 6) ? 6 : (lv + 1);

        std::vector<long long> rw2;
        std::vector<int> rids2;
        long long RW2 = 0;
        int rn2 = 0;
        BuildRewardPool(rt2, rw2, rids2, RW2, rn2);

        std::wstring pTxt = L"—", refresh = L"—", dirGold = L"—", pengGold = L"—";
        if (f >= 0 && !OpBanned(f) && kOps[f].tier <= lv) {
            const double p = ProbAtLeastOne(s2.N, g_copies[f], s2.k);
            pTxt = PctText(p);
            if (p > 0) {
                const double r = 1.0 / p;
                refresh = (r > 99999.0) ? L">99999" : Fmt(L"%.1f", r);
            }
            dirGold = GoldText(p, PriceOf(f));
        }
        if (f >= 0) pengGold = CostText(PengGold(lv, f, rt2, rw2, rids2, s2));

        LVITEMW it = { 0 };
        it.mask = LVIF_TEXT;
        it.iItem = lv - 1;
        it.iSubItem = 0;
        std::wstring lvTxt = Fmt(L"%d 本", lv);
        it.pszText = (LPWSTR)lvTxt.c_str();
        SendMessageW(g_hTable2, LVM_INSERTITEMW, 0, (LPARAM)&it);

        SetCell2(lv - 1, 1, Fmt(L"%d", s2.k));
        SetCell2(lv - 1, 2, pTxt);
        SetCell2(lv - 1, 3, refresh);
        SetCell2(lv - 1, 4, dirGold);
        SetCell2(lv - 1, 5, pengGold);
    }

    {   // 高亮当前商店等级那一行
        LVITEMW si = { 0 };
        si.mask = LVIF_STATE;
        si.state = LVIS_SELECTED | LVIS_FOCUSED;
        si.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(g_hTable2, LVM_SETITEMSTATE, (WPARAM)(g_level - 1), (LPARAM)&si);
    }

    if (selCount == 0)
        SetWindowTextW(g_hSummary, Fmt(L"未选择干员 · 商店 %d 本 · 均价 %.2f 金", g_level, AvgPriceOfPool(g_level)).c_str());
    else
        SetWindowTextW(g_hSummary, Fmt(L"选中 %d 人 · 商店 %d 本 · 牌库 %lld 份 / %d 人 · 均价 %.2f 金",
                                       selCount, g_level, st.N, st.poolOps, AvgPriceOfPool(g_level)).c_str());

    int banCount = 0;
    for (int i = 0; i < kTagCount; ++i) if (g_banned[i]) banCount++;
    SetWindowTextW(g_hStatus, Fmt(L"商店 %d 本 · 抽出 %d 个 · 牌库 %lld 份 / %d 人 · 已 ban 词条 %d 个 · 碰奖励取 %d 阶 · 碰料已有 %d 张",
                                  g_level, st.k, st.N, st.poolOps, banCount, rewardTier, g_fodderHave).c_str());
}
// 词条点击：默认覆盖，Ctrl 加入，右键移除
enum TagMode { TAG_REPLACE, TAG_ADD, TAG_REMOVE };

static void ApplyTag(int tag, TagMode mode)
{
    if (mode == TAG_REPLACE)
        for (int i = 0; i < kOpCount; ++i) g_selected[i] = false;

    for (int i = 0; i < kOpCount; ++i) {
        bool has = false;
        for (int k = 0; k < 3; ++k) if (kOps[i].t[k] == tag) { has = true; break; }
        if (!has) continue;
        if (mode == TAG_REMOVE) g_selected[i] = false;
        else g_selected[i] = true;
    }
    FillList();
    RefreshTable();
}

static void Recompute()
{
    // 被 ban 的干员从已选区移除（不再显示）
    for (int i = 0; i < kOpCount; ++i)
        if (g_selected[i] && OpBanned(i)) g_selected[i] = false;
    FillList();
    RefreshTable();
}

// ---------------- 自绘（Fluent 风） ----------------
static void FillRounded(HDC dc, RECT rc, int radius, COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(dc, br);
    HGDIOBJ oldP = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldB);
    SelectObject(dc, oldP);
    DeleteObject(br);
    DeleteObject(pen);
}

static void DrawTextIn(HDC dc, const wchar_t* s, RECT rc, COLORREF color, UINT flags)
{
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &rc, flags);
}

static void DrawTagBox(const DRAWITEMSTRUCT* dis)
{
    int i = (int)dis->CtlID - ID_TAG_BASE;
    const bool banned = (i >= 0 && i < kTagCount) && g_banned[i];
    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);

    RECT box = { rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1 };
    if (banned) {
        FillRounded(dis->hDC, box, 4, kAccent, kAccent);
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
        HGDIOBJ oldP = SelectObject(dis->hDC, pen);
        MoveToEx(dis->hDC, box.left + 4, box.top + 9, nullptr);
        LineTo(dis->hDC, box.left + 7, box.top + 12);
        LineTo(dis->hDC, box.left + 13, box.top + 5);
        SelectObject(dis->hDC, oldP);
        DeleteObject(pen);
    } else {
        const bool hot = (g_hoverCtl == dis->hwndItem);
        FillRounded(dis->hDC, box, 4, RGB(255, 255, 255), hot ? kAccent : RGB(198, 198, 198));
    }
}

static void DrawTagName(const DRAWITEMSTRUCT* dis)
{
    int i = (int)dis->CtlID - ID_TAGNAME_BASE;
    const bool banned = (i >= 0 && i < kTagCount) && g_banned[i];
    RECT rc = dis->rcItem;
    if (g_hoverCtl == dis->hwndItem) {
        RECT r = { rc.left + 2, rc.top + 1, rc.right - 2, rc.bottom - 1 };
        FillRounded(dis->hDC, r, 4, kHoverBg, kHoverBg);
    } else {
        FillRect(dis->hDC, &rc, g_cardBrush);
    }
    RECT tr = { rc.left + 6, rc.top, rc.right - 2, rc.bottom };
    DrawTextIn(dis->hDC, kTagNames[i], tr, banned ? kBannedText : kText,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static bool IsPrimaryButton(int id) { return id == ID_TEAM_SAVE; }

static void DrawFlatButton(const DRAWITEMSTRUCT* dis)
{
    RECT rc = dis->rcItem;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool hot = (g_hoverCtl == dis->hwndItem);
    const bool primary = IsPrimaryButton((int)dis->CtlID);

    FillRect(dis->hDC, &rc, g_cardBrush);

    COLORREF fill, border, textc;
    if (primary) {
        fill = pressed ? RGB(11, 90, 158) : (hot ? kAccentHot : kAccent);
        border = fill;
        textc = RGB(255, 255, 255);
    } else {
        fill = pressed ? RGB(240, 240, 240) : (hot ? RGB(249, 249, 249) : RGB(255, 255, 255));
        border = kStroke2;
        textc = kText;
    }
    RECT r = { rc.left, rc.top, rc.right - 1, rc.bottom - 1 };
    FillRounded(dis->hDC, r, 6, fill, border);

    wchar_t text[128] = { 0 };
    GetWindowTextW(dis->hwndItem, text, sizeof(text) / sizeof(text[0]));
    DrawTextIn(dis->hDC, text, rc, textc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void DrawHavePill(const DRAWITEMSTRUCT* dis)
{
    const int idx = (int)dis->CtlID - ID_HAVE_BASE;
    const bool sel = (idx == g_fodderHave);
    const bool hot = (g_hoverCtl == dis->hwndItem);
    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);
    RECT r = { rc.left, rc.top + 2, rc.right - 1, rc.bottom - 2 };
    const COLORREF fill = sel ? kAccent : (hot ? RGB(240, 240, 240) : RGB(247, 247, 247));
    FillRounded(dis->hDC, r, 5, fill, sel ? kAccent : RGB(247, 247, 247));
    wchar_t text[8] = { 0 };
    GetWindowTextW(dis->hwndItem, text, 8);
    DrawTextIn(dis->hDC, text, r, sel ? RGB(255, 255, 255) : kText,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void DrawPoolPill(const DRAWITEMSTRUCT* dis)
{
    const int idx = (int)dis->CtlID - ID_POOLTIER_BASE;
    const bool sel = (idx == g_poolTier);
    const bool hot = (g_hoverCtl == dis->hwndItem);
    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);
    RECT r = { rc.left + 1, rc.top + 2, rc.right - 2, rc.bottom - 2 };
    const COLORREF fill = sel ? kAccent : (hot ? RGB(240, 240, 240) : RGB(247, 247, 247));
    FillRounded(dis->hDC, r, 5, fill, sel ? kAccent : RGB(247, 247, 247));
    wchar_t text[16] = { 0 };
    GetWindowTextW(dis->hwndItem, text, 16);
    DrawTextIn(dis->hDC, text, r, sel ? RGB(255, 255, 255) : kText,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void DrawModePill(const DRAWITEMSTRUCT* dis)
{
    const int idx = (int)dis->CtlID - ID_MODE_BASE;
    const bool sel = (idx == g_costMode);
    const bool hot = (g_hoverCtl == dis->hwndItem);
    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);
    RECT r = { rc.left, rc.top + 2, rc.right - 1, rc.bottom - 2 };
    const COLORREF fill = sel ? kAccent : (hot ? RGB(240, 240, 240) : RGB(247, 247, 247));
    FillRounded(dis->hDC, r, 5, fill, sel ? kAccent : RGB(247, 247, 247));
    wchar_t text[32] = { 0 };
    GetWindowTextW(dis->hwndItem, text, 32);
    DrawTextIn(dis->hDC, text, r, sel ? RGB(255, 255, 255) : kText,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void DrawLevelPill(const DRAWITEMSTRUCT* dis)
{
    const int lv = (int)dis->CtlID - ID_LEVEL_BASE + 1;
    const bool sel = (lv == g_level);
    const bool hot = (g_hoverCtl == dis->hwndItem);
    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);

    RECT r = { rc.left + 1, rc.top + 1, rc.right - 2, rc.bottom - 2 };
    COLORREF fill = sel ? kAccent : (hot ? RGB(242, 242, 242) : RGB(247, 247, 247));
    FillRounded(dis->hDC, r, 6, fill, sel ? kAccent : RGB(247, 247, 247));

    wchar_t text[32] = { 0 };
    GetWindowTextW(dis->hwndItem, text, sizeof(text) / sizeof(text[0]));
    DrawTextIn(dis->hDC, text, r, sel ? RGB(255, 255, 255) : kText,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void DrawListRow(const DRAWITEMSTRUCT* dis)
{
    const int op = (int)dis->itemData;
    const bool banned = (op >= 0 && op < kOpCount) && OpBanned(op);
    const bool sel = (dis->itemState & ODS_SELECTED) != 0;
    const bool hot = (g_hoverRow == (int)dis->itemID);

    RECT rc = dis->rcItem;
    FillRect(dis->hDC, &rc, g_cardBrush);

    RECT pill = { rc.left + 6, rc.top + 2, rc.right - 8, rc.bottom - 2 };
    if (sel) {
        FillRounded(dis->hDC, pill, 6, kSelBg, kSelBg);
    } else if (hot) {
        FillRounded(dis->hDC, pill, 6, kHoverBg, kHoverBg);
    }

    wchar_t text[256] = { 0 };
    SendMessageW(dis->hwndItem, LB_GETTEXT, (WPARAM)dis->itemID, (LPARAM)text);
    RECT tr = { rc.left + 16, rc.top, rc.right - 10, rc.bottom };
    DrawTextIn(dis->hDC, text, tr, banned ? kBannedText : kText,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (sel) {   // 左侧强调条
        RECT bar = { rc.left + 8, rc.top + 9, rc.left + 11, rc.bottom - 9 };
        FillRounded(dis->hDC, bar, 1, kAccent, kAccent);
    }
}

// 悬停追踪：所有自绘控件共用一个子类过程
static LRESULT CALLBACK HoverProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    WNDPROC old = (WNDPROC)GetPropW(h, L"gsj_oldproc");

    if (m == WM_RBUTTONUP) {
        const int id = GetDlgCtrlID(h);
        if (id >= ID_TAGNAME_BASE && id < ID_TAGNAME_BASE + kTagCount) {
            SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(id, 900), (LPARAM)h);
            return 0;
        }
    }
    if (m == WM_MOUSEMOVE) {
        if (g_hoverCtl != h) {
            HWND prev = g_hoverCtl;
            g_hoverCtl = h;
            if (prev) InvalidateRect(prev, nullptr, FALSE);
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);

        if (h == g_hList) {
            LRESULT r = SendMessageW(h, LB_ITEMFROMPOINT, 0, (LPARAM)l);
            int idx = HIWORD(r) ? -1 : (int)LOWORD(r);
            if (idx != g_hoverRow) {
                int prev = g_hoverRow;
                g_hoverRow = idx;
                RECT ir;
                if (prev >= 0 && SendMessageW(h, LB_GETITEMRECT, (WPARAM)prev, (LPARAM)&ir))
                    InvalidateRect(h, &ir, FALSE);
                if (idx >= 0 && SendMessageW(h, LB_GETITEMRECT, (WPARAM)idx, (LPARAM)&ir))
                    InvalidateRect(h, &ir, FALSE);
            }
        }
    } else if (m == WM_MOUSELEAVE) {
        if (g_hoverCtl == h) g_hoverCtl = nullptr;
        if (h == g_hList && g_hoverRow >= 0) {
            RECT ir;
            if (SendMessageW(h, LB_GETITEMRECT, (WPARAM)g_hoverRow, (LPARAM)&ir))
                InvalidateRect(h, &ir, FALSE);
            g_hoverRow = -1;
        }
        InvalidateRect(h, nullptr, FALSE);
    }
    return CallWindowProcW(old, h, m, w, l);
}

static void InstallHover(HWND h)
{
    if (!h) return;
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)HoverProc);
    SetPropW(h, L"gsj_oldproc", (HANDLE)old);
}

static void PaintCards(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);

    RECT client;
    GetClientRect(hwnd, &client);
    FillRect(dc, &client, g_bgBrush);

    struct { int x, y, w, h; } cards[] = {
        { 12, 12, 288, 676 },
        { 312, 12, 448, 676 },
        { 772, 12, 496, 676 },
    };
    for (auto& c : cards) {
        RECT r = { c.x, c.y, c.x + c.w, c.y + c.h };
        FillRounded(dc, r, 8, kCard, kStroke);
    }

    // 搜索框外框
    RECT s = { 326, 80, 742, 114 };
    FillRounded(dc, s, 6, RGB(255, 255, 255), kStroke2);

    EndPaint(hwnd, &ps);
}
// ---------------- 主窗口 ----------------
static HWND Make(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                 int x, int y, int w, int h, int id)
{
    HWND hw = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                              x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)g_font, TRUE);
    return hw;
}

static void CreateUi(HWND hwnd)
{
    // ---- 左卡片：词条 ----
    Make(hwnd, L"STATIC", L"词条", SS_LEFT, 28, 22, 120, 22, -1);
    Make(hwnd, L"STATIC", L"方块 = ban ｜ 名字 = 全选该词条", SS_LEFT, 28, 44, 250, 18, -1);
    for (int i = 0; i < kTagCount; ++i) {
        int col = i / 12, row = i % 12;
        const int x = 28 + col * 120, y = 72 + row * 28;
        if (i < 21) {
            g_hTag[i] = Make(hwnd, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, x, y + 3, 20, 20, ID_TAG_BASE + i);
            g_hTagName[i] = Make(hwnd, L"BUTTON", kTagNames[i], BS_OWNERDRAW | WS_TABSTOP,
                                 x + 24, y, 92, 26, ID_TAGNAME_BASE + i);
        } else {
            g_hTag[i] = nullptr;
            g_hTagName[i] = Make(hwnd, L"BUTTON", kTagNames[i], BS_OWNERDRAW | WS_TABSTOP,
                                 x + 24, y, 92, 26, ID_TAGNAME_BASE + i);
        }
    }
    HWND unb = Make(hwnd, L"BUTTON", L"全部解禁", BS_OWNERDRAW | WS_TABSTOP,
                    28, 72 + 12 * 28 + 14, 120, 32, ID_UNBANALL);
    Make(hwnd, L"BUTTON", L"识别 / 导入", BS_OWNERDRAW | WS_TABSTOP, 28, 470, 120, 32, ID_RECOGNIZE);
    Make(hwnd, L"STATIC", L"10 个大盟约 · 11 个小盟约\n3 个特殊：投资人 / 协防 / 调和",
         SS_LEFT, 28, 600, 240, 48, -1);

    // ---- 中卡片：牌库 ----
    g_hListTitle = Make(hwnd, L"STATIC", L"干员牌库", SS_LEFT, 328, 22, 240, 22, ID_LISTTITLE);
    Make(hwnd, L"STATIC", L"Ctrl / Shift 多选", SS_RIGHT, 576, 22, 168, 20, -1);
    for (int i = 0; i < 7; ++i) {
        std::wstring lab = (i == 0) ? std::wstring(L"all") : Fmt(L"%d本", i);
        g_hPoolBtn[i] = Make(hwnd, L"BUTTON", lab.c_str(), BS_OWNERDRAW | WS_TABSTOP,
                             328 + i * 50, 50, 46, 26, ID_POOLTIER_BASE + i);
    }
    g_hSearch = Make(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 336, 88, 400, 22, ID_SEARCH);
    SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索名称 / 编号");
    g_hList = Make(hwnd, L"LISTBOX", L"",
                   WS_VSCROLL | LBS_NOTIFY | LBS_EXTENDEDSEL | LBS_OWNERDRAWFIXED |
                   LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_TABSTOP,
                   328, 120, 416, 532, ID_LIST);
    SendMessageW(g_hList, LB_SETITEMHEIGHT, 0, 34);

    // ---- 右卡片：等级 / 编队 / 结果 / 各阶资金 ----
    Make(hwnd, L"STATIC", L"商店等级", SS_LEFT, 788, 22, 90, 22, -1);
    for (int i = 0; i < 6; ++i)
        g_hLevelBtn[i] = Make(hwnd, L"BUTTON", Fmt(L"%d本", i + 1).c_str(), BS_OWNERDRAW | WS_TABSTOP,
                              788 + i * 66, 48, 62, 30, ID_LEVEL_BASE + i);

    Make(hwnd, L"STATIC", L"编队", SS_LEFT, 788, 96, 40, 22, -1);
    g_hTeamCombo = Make(hwnd, L"COMBOBOX", L"", CBS_DROPDOWN | WS_VSCROLL | WS_TABSTOP,
                        830, 92, 186, 240, ID_TEAM_COMBO);
    HWND bSave = Make(hwnd, L"BUTTON", L"保存", BS_OWNERDRAW | WS_TABSTOP, 1022, 92, 62, 30, ID_TEAM_SAVE);
    HWND bDel = Make(hwnd, L"BUTTON", L"删除", BS_OWNERDRAW | WS_TABSTOP, 1092, 92, 62, 30, ID_TEAM_DEL);

    Make(hwnd, L"STATIC", L"选中干员的概率与资金", SS_LEFT, 788, 134, 260, 20, -1);
    g_hBtnClear = Make(hwnd, L"BUTTON", L"清空", BS_OWNERDRAW | WS_TABSTOP, 1164, 128, 84, 26, ID_CLEAR_TABLE);
    Make(hwnd, L"STATIC", L"右键结果行可删除 ｜ 直接=单次刷新 ｜ 碰奖励=下一阶三选一", SS_LEFT, 788, 152, 464, 18, -1);

    g_hTable = Make(hwnd, L"SYSLISTVIEW32", L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                    788, 174, 464, 190, ID_TABLE);
    SendMessageW(g_hTable, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
    SendMessageW(g_hTable, LVM_SETBKCOLOR, 0, (LPARAM)RGB(255, 255, 255));
    SendMessageW(g_hTable, LVM_SETTEXTBKCOLOR, 0, (LPARAM)RGB(255, 255, 255));
    SendMessageW(g_hTable, LVM_SETTEXTCOLOR, 0, (LPARAM)kText);
    {
        struct { const wchar_t* t; int w; } cols[] = {
            { L"干员", 138 }, { L"直接", 78 }, { L"碰奖励", 78 },
            { L"直接资金", 82 }, { L"碰牌资金", 86 }
        };
        for (int i = 0; i < 5; ++i) {
            LVCOLUMNW col = { 0 };
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.cx = cols[i].w;
            col.pszText = (LPWSTR)cols[i].t;
            SendMessageW(g_hTable, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&col);
        }
    }

    g_hFocus = Make(hwnd, L"STATIC", L"各阶商店 · 预计资金", SS_LEFT, 788, 372, 300, 20, ID_FOCUS);
    g_hTable2 = Make(hwnd, L"SYSLISTVIEW32", L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                     788, 394, 464, 190, ID_TABLE2);
    SendMessageW(g_hTable2, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
    SendMessageW(g_hTable2, LVM_SETBKCOLOR, 0, (LPARAM)RGB(255, 255, 255));
    SendMessageW(g_hTable2, LVM_SETTEXTBKCOLOR, 0, (LPARAM)RGB(255, 255, 255));
    SendMessageW(g_hTable2, LVM_SETTEXTCOLOR, 0, (LPARAM)kText);
    {
        struct { const wchar_t* t; int w; } cols[] = {
            { L"商店", 50 }, { L"抽出", 44 }, { L"单次概率", 80 }, { L"期望刷新", 80 },
            { L"直接资金", 82 }, { L"碰牌资金", 86 }
        };
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col = { 0 };
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.cx = cols[i].w;
            col.pszText = (LPWSTR)cols[i].t;
            SendMessageW(g_hTable2, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&col);
        }
    }

    g_hSummary = Make(hwnd, L"STATIC", L"", SS_LEFT, 788, 592, 464, 20, ID_SUMMARY);
    Make(hwnd, L"STATIC", L"碰料已有", SS_LEFT, 788, 654, 60, 22, -1);
    for (int i = 0; i < 3; ++i)
        g_hHaveBtn[i] = Make(hwnd, L"BUTTON", Fmt(L"%d", i).c_str(), BS_OWNERDRAW | WS_TABSTOP,
                             852 + i * 30, 652, 28, 26, ID_HAVE_BASE + i);
    HWND bReload = Make(hwnd, L"BUTTON", L"重载牌库", BS_OWNERDRAW | WS_TABSTOP, 788, 614, 92, 32, ID_RELOAD);
    HWND bExport = Make(hwnd, L"BUTTON", L"导出牌库配置", BS_OWNERDRAW | WS_TABSTOP, 890, 614, 112, 32, ID_EXPORT);
    HWND bHelp = Make(hwnd, L"BUTTON", L"规则说明", BS_OWNERDRAW | WS_TABSTOP, 1010, 614, 92, 32, ID_HELP);

    g_hBtnCollapse = Make(hwnd, L"BUTTON", L"收起各阶", BS_OWNERDRAW | WS_TABSTOP, 1112, 614, 74, 32, ID_TOGGLE_GRADES);

    g_hStatus = Make(hwnd, L"STATIC", L"", SS_LEFT, 28, 700, 1224, 20, ID_STATUS);

    // 悬停追踪
    InstallHover(g_hList);
    InstallHover(g_hSearch);
    for (int i = 0; i < kTagCount; ++i) { InstallHover(g_hTag[i]); InstallHover(g_hTagName[i]); }
    for (int i = 0; i < 6; ++i) InstallHover(g_hLevelBtn[i]);
    for (int i = 0; i < 3; ++i) InstallHover(g_hHaveBtn[i]);
    for (int i = 0; i < 7; ++i) InstallHover(g_hPoolBtn[i]);
    InstallHover(g_hBtnClear);
    InstallHover(g_hBtnCollapse);
    InstallHover(unb);
    InstallHover(GetDlgItem(hwnd, ID_LOAD_BAN));
    InstallHover(GetDlgItem(hwnd, ID_RECOGNIZE));
    InstallHover(bSave);
    InstallHover(bDel);
    InstallHover(bReload);
    InstallHover(bExport);
    InstallHover(bHelp);
}
static const wchar_t* kHelpText =
    L"【牌库怎么算】\n"
    L"· 商店 t 本的牌库 = 所有「阶 ≤ t」且未被 ban 的干员；\n"
    L"· 每名干员按牌库份数计入（默认 1阶24 / 2阶28 / 3阶36 / 4阶32 / 5阶16 / 6阶10），\n"
    L"  可在程序目录的「牌库配置.ini」里逐个修改，改完点「重载牌库」。\n"
    L"\n"
    L"【ban 规则】\n"
    L"· 大盟约 = 10 个阵营；小盟约 = 精准 / 奥术 / 灵巧 / 迅捷 / 坚守 / 助力 / 不屈 / 突袭 / 聚合 / 远见 / 奇迹。\n"
    L"· 有大盟约的干员：大盟约「全部」被 ban 才移除，否则保留。\n"
    L"· 只有小盟约的干员：小盟约「全部」被 ban 才移除，否则保留。\n"
    L"· 特殊词条（投资人 / 协防干员 / 调和）是不可 ban 的小盟约，带它的干员不会因此被移除；\n"
    L"  游戏里的「独行」「绝技」同属特殊词条，不参与 ban。\n"
    L"\n"
    L"【词条】\n"
    L"· 点词条左侧的小方块 = ban / 解 ban；被 ban 的干员在列表里变灰。\n"
    L"· 点词条名字 = 用该词条的干员「替换」已选；Ctrl + 点击 = 加入已选；右键 = 从已选移除该词条干员。\n"
    L"\n"
    L"【多选与概率】\n"
    L"· 中间列表按住 Ctrl 点选多个、Shift 连选；右侧表格逐行给出结果。\n"
    L"· 牌库顶部有 all / 1本~6本 过滤按钮（默认 all），只影响列表显示，不影响计算用的商店等级。\n"
    L"· 点「清空」清空已选；右键结果表的某一行可删除单个干员；被 ban 的干员不会出现在表格里。\n"
    L"· 直接概率 = 单次刷新至少出现 1 个：P = 1 - C(N-c,k)/C(N,k)。\n"
    L"· 碰奖励 = 凑齐 3 个同款后，从「商店等级 + 1 阶」牌库抽 3 个不同名干员、三选一命中，\n"
    L"  只取 t+1 阶（6 本时仍取 6 阶），候选按份数加权。\n"
    L"· 表格里「—」表示该干员不在对应牌库（阶不匹配 / 被 ban）。\n"
    L"\n"
    L"【价格与预计资金】\n"
    L"· 售价：1 阶 2 金；2~4 阶 3 金；5~6 阶 4 金；真理 / 至简固定 1 金；奥斯塔 / 忍冬按 2 金。\n"
    L"· 刷新 1 金 / 次；直接资金 = 1 / 单次概率 + 该干员售价。\n"
    L"· 碰牌资金 = (3−s) × ≤t 均价 ÷ p_碰，s 为碰料已有张数（右下角可切 0/1/2）。\n"
    L"  只算补买的那几张；刷新费视为「刷自己的目标」的共享成本，不重复计。\n"
    L"· 碰牌时 3 个同款按各自售价付费，碰牌奖励本身免费。\n"
    L"· 下方「各阶商店 · 预计资金」可折叠，逐档列出 1~6 本的抽出数、概率、刷新与资金。\n"
    L"· 点结果表某一行，下方「各阶商店」会切换到那名干员。\n"
    L"\n"
    L"【识别 ban 位（可选）】\n"
    L"· 点「识别 / 导入」，选一张游戏截图：程序自动调用识别器并把结果勾选为 ban。\n"
    L"· 识别只输出 21 个可 ban 盟约；独行 / 绝技 / 投资人 / 协防干员 / 调和 不参与。\n"
    L"\n"
    L"【截图建议】\n"
    L"· 尽量裁到「盟约面板」本身，去掉右侧地图与敌人栏，误检更少；\n"
    L"· 保持与模板相同的分辨率与 UI 缩放（模板取自 1920×1080、100% 缩放）；\n"
    L"· 图标不要被鼠标、弹窗、高亮框遮挡；\n"
    L"· 下方小字被截断不影响识别（程序认的是图标，不是文字）；\n"
    L"· 一张图最好同时包含「核心盟约」和「附加盟约」两栏。\n"
    L"\n"
    L"【编队】\n"
    L"· 选好干员后，在「编队」框输入名字，点「保存」；下拉选择已有编队即可调用；\n"
    L"· 编队保存在程序目录的「编队.txt」，可直接编辑。\n"
    L"\n"
    L"【启动提示】\n"
    L"· 首次启动会弹出要点提示；勾选「下次不再弹出」即不再显示。\n"
    L"· 想恢复提示：删掉注册表 HKCU\\\\Software\\\\干员检索概率版 下的 NoTips 即可。\n";

static LRESULT CALLBACK HelpWndProc(HWND h, UINT m, WPARAM w, LPARAM l);
static std::wstring TipsPath() { return g_exeDir + L"\\首次提示.txt"; }

static const wchar_t* kTipsRegKey = L"Software\\干员检索概率版";

static bool TipsSuppressed()
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kTipsRegKey, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD v = 0, sz = sizeof(v), type = 0;
        const bool yes = (RegQueryValueExW(k, L"NoTips", nullptr, &type, (BYTE*)&v, &sz) == ERROR_SUCCESS && v == 1);
        RegCloseKey(k);
        if (yes) return true;
    }
    // 只用注册表判断：避免「首次提示.txt」随程序一起发给别人后导致对方看不到提示
    return false;
}

static void SetTipsSuppressed(bool on)
{
    if (on) {
        HKEY k = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kTipsRegKey, 0, nullptr, 0, KEY_WRITE,
                            nullptr, &k, nullptr) == ERROR_SUCCESS) {
            DWORD v = 1;
            RegSetValueExW(k, L"NoTips", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
            RegCloseKey(k);
        }
    } else {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kTipsRegKey, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
            RegDeleteValueW(k, L"NoTips");
            RegCloseKey(k);
        }
        DeleteFileW(TipsPath().c_str());
    }
}

static bool ShouldShowTips()
{
    return !TipsSuppressed();
}

static const wchar_t* kTipsText =
    L"【词条】\n"
    L"· 点词条左侧小方块 = ban / 解 ban；被 ban 的干员在列表里变灰，也不会进入已选。\n"
    L"· 点词条名字 = 用该词条干员「替换」已选；Ctrl + 点击 = 加入；右键 = 移除该词条干员。\n"
    L"\n"
    L"【多选】\n"
    L"· 中间列表按住 Ctrl 点选多个、Shift 连选；右侧表格逐行给出结果。\n"
    L"\n"
    L"【识别 ban 位（可选）】\n"
    L"· 点「识别 / 导入」，选一张游戏截图：程序自动调用识别器并把结果勾选为 ban。\n"
    L"· 识别只输出 21 个可 ban 盟约；独行 / 绝技 / 投资人 / 协防干员 / 调和 不参与。\n"
    L"\n"
    L"【截图建议】\n"
    L"· 尽量裁到「盟约面板」本身，去掉右侧地图与敌人栏，误检更少；\n"
    L"· 保持与模板相同的分辨率与 UI 缩放（模板取自 1920×1080、100% 缩放）；\n"
    L"· 图标不要被鼠标、弹窗、高亮框遮挡；\n"
    L"· 下方小字被截断不影响识别（程序认的是图标，不是文字）；\n"
    L"· 一张图最好同时包含「核心盟约」和「附加盟约」两栏。\n"
    L"\n"
    L"【编队】\n"
    L"· 选好干员后，在「编队」框输入名字，点「保存」；下拉选择已有编队即可调用；\n"
    L"· 编队保存在程序目录的「编队.txt」，可直接编辑。\n";

static void ShowStartupTips(HWND parent)
{
    WNDCLASSEXW wc = { 0 };
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HelpWndProc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"GYSJ_HELP_WND";
    RegisterClassExW(&wc);

    RECT pr;
    GetWindowRect(parent, &pr);
    const int w = 820, h = 600;
    const int x = pr.left + ((pr.right - pr.left) - w) / 2;
    const int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"GYSJ_HELP_WND", L"使用提示",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                               x, y, w, h, parent, nullptr, g_inst, nullptr);
    if (!dlg) return;

    std::wstring body;
    for (const wchar_t* p = kTipsText; *p; ++p) {
        if (*p == L'\n') body += L"\r\n";
        else body += *p;
    }

    RECT cr;
    GetClientRect(dlg, &cr);
    const int cw = cr.right, chh = cr.bottom;

    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", body.c_str(),
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                14, 14, cw - 28, chh - 92, dlg, nullptr, g_inst, nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)g_font, TRUE);

    HWND chk = CreateWindowExW(0, L"BUTTON", L"下次不再弹出",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                               16, chh - 62, 220, 24, dlg, (HMENU)1001, g_inst, nullptr);
    SendMessageW(chk, WM_SETFONT, (WPARAM)g_font, TRUE);

    HWND ok = CreateWindowExW(0, L"BUTTON", L"知道了", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                              cw - 124, chh - 66, 104, 32, dlg, (HMENU)IDOK, g_inst, nullptr);
    SendMessageW(ok, WM_SETFONT, (WPARAM)g_font, TRUE);
    SetFocus(ok);
    SetForegroundWindow(dlg);
    SetWindowPos(dlg, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

    EnableWindow(parent, FALSE);
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // 勾选框一改动就落盘，避免关闭方式不同导致丢失
        if (msg.message == WM_COMMAND && LOWORD(msg.wParam) == 1001) {
            SetTipsSuppressed(SendMessageW(chk, BM_GETCHECK, 0, 0) == BST_CHECKED);
            continue;
        }
        const bool isOk = (msg.message == WM_COMMAND && LOWORD(msg.wParam) == IDOK);
        const bool isClose = (msg.message == WM_CLOSE && msg.hwnd == dlg);
        if (isOk || isClose) {
            SetTipsSuppressed(SendMessageW(chk, BM_GETCHECK, 0, 0) == BST_CHECKED);
            DestroyWindow(dlg);
            break;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
}
static LRESULT CALLBACK HelpWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE) { DestroyWindow(h); return 0; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) { DestroyWindow(h); return 0; }
    return DefWindowProcW(h, m, w, l);
}

static void ShowHelp(HWND parent)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = { 0 };
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = HelpWndProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"GYSJ_HELP_WND";
        RegisterClassExW(&wc);
        registered = true;
    }

    RECT pr;
    GetWindowRect(parent, &pr);
    const int w = 900, h = 640;
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"GYSJ_HELP_WND", L"规则说明",
                               WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                               x, y, w, h, parent, nullptr, g_inst, nullptr);
    if (!dlg) return;

    // EDIT 控件需要 CRLF 才会换行
    std::wstring body;
    for (const wchar_t* p = kHelpText; *p; ++p) {
        if (*p == L'\n') body += L"\r\n";
        else body += *p;
    }

    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", body.c_str(),
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                14, 14, w - 28, h - 96, dlg, nullptr, g_inst, nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)g_font, TRUE);

    HWND ok = CreateWindowExW(0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                              (w - 96) / 2, h - 74, 96, 32, dlg, (HMENU)IDOK, g_inst, nullptr);
    SendMessageW(ok, WM_SETFONT, (WPARAM)g_font, TRUE);
    SetFocus(ok);
    SetForegroundWindow(dlg);
    SetWindowPos(dlg, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

    EnableWindow(parent, FALSE);
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
}
static void ApplyTeam(const Team& t)
{
    for (int i = 0; i < kOpCount; ++i) g_selected[i] = false;
    for (int id : t.ops) if (id >= 0 && id < kOpCount) g_selected[id] = true;
    FillList();
    RefreshTable();
}

static bool SaveTeamByName(std::wstring n, bool notify)
{
    while (!n.empty() && (n.back() == L' ' || n.back() == L'\t')) n.pop_back();
    while (!n.empty() && (n.front() == L' ' || n.front() == L'\t')) n.erase(n.begin());
    if (n.empty()) {
        if (notify) MessageBoxW(g_hMain, L"请先在编队框里输入编队名。", L"保存编队", MB_ICONWARNING);
        return false;
    }
    std::vector<int> ops;
    for (int i = 0; i < kOpCount; ++i) if (g_selected[i]) ops.push_back(i);
    if (ops.empty()) {
        if (notify) MessageBoxW(g_hMain, L"当前没有选中任何干员。", L"保存编队", MB_ICONWARNING);
        return false;
    }

    bool found = false;
    for (auto& t : g_teams) if (t.name == n) { t.ops = ops; found = true; break; }
    if (!found) g_teams.push_back(Team{ n, ops });
    SaveTeams();
    if (notify) {
        RefreshTeamCombo();
        SetWindowTextW(g_hTeamCombo, n.c_str());
        MessageBoxW(g_hMain, Fmt(L"已保存编队「%s」，共 %d 人。", n.c_str(), (int)ops.size()).c_str(),
                    L"保存编队", MB_ICONINFORMATION);
    }
    return true;
}

static bool DeleteTeamByName(std::wstring n, bool notify)
{
    size_t k = g_teams.size();
    for (size_t i = 0; i < g_teams.size(); ++i)
        if (g_teams[i].name == n) { g_teams.erase(g_teams.begin() + i); break; }
    if (g_teams.size() == k) {
        if (notify) MessageBoxW(g_hMain, L"没有找到这个编队。", L"删除编队", MB_ICONWARNING);
        return false;
    }
    SaveTeams();
    if (notify) RefreshTeamCombo();
    return true;
}

static void SaveTeamFromEdit()
{
    wchar_t name[128] = { 0 };
    GetWindowTextW(g_hTeamCombo, name, sizeof(name) / sizeof(name[0]));
    SaveTeamByName(name, true);
}

static void DeleteTeamFromEdit()
{
    wchar_t name[128] = { 0 };
    GetWindowTextW(g_hTeamCombo, name, sizeof(name) / sizeof(name[0]));
    DeleteTeamByName(name, true);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        CreateUi(hwnd);
        g_level = 1;
        SendMessageW(g_hLevelBtn[0], BM_SETCHECK, BST_CHECKED, 0);
        return 0;

    case WM_PAINT:
        PaintCards(hwnd);
        return 0;

    case WM_APP + 21: {
        const int item = (int)SendMessageW(g_hTable, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
        if (item >= 0 && item < (int)g_tableOps.size()) {
            g_focus = g_tableOps[item];
            RefreshTable();
        }
        return 0;
    }

    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh->idFrom == ID_TABLE && nh->code == NM_CLICK) {
            PostMessageW(g_hMain, WM_APP + 21, 0, 0);   // 延后到通知返回后再重建表格
            return 0;
        }
        if (nh->idFrom == ID_TABLE && nh->code == NM_RCLICK) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_hTable, &pt);
            LVHITTESTINFO ht = { 0 };
            ht.pt = pt;
            int item = (int)SendMessageW(g_hTable, LVM_HITTEST, 0, (LPARAM)&ht);
            if (item >= 0 && item < (int)g_tableOps.size()) {
                g_selected[g_tableOps[item]] = false;
                FillList();
                RefreshTable();
            }
            return 0;
        }
        break;
    }

    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lp;
        if (dis->CtlID == ID_LIST) { DrawListRow(dis); return TRUE; }
        if (dis->CtlID >= ID_TAG_BASE && dis->CtlID < ID_TAG_BASE + kTagCount) {
            DrawTagBox(dis);
            return TRUE;
        }
        if (dis->CtlID >= ID_TAGNAME_BASE && dis->CtlID < ID_TAGNAME_BASE + kTagCount) {
            DrawTagName(dis);
            return TRUE;
        }
        if (dis->CtlID >= ID_LEVEL_BASE && dis->CtlID < ID_LEVEL_BASE + 6) {
            DrawLevelPill(dis);
            return TRUE;
        }
        if (dis->CtlID >= ID_HAVE_BASE && dis->CtlID < ID_HAVE_BASE + 3) {
            DrawHavePill(dis);
            return TRUE;
        }
        if (dis->CtlID >= ID_POOLTIER_BASE && dis->CtlID < ID_POOLTIER_BASE + 7) {
            DrawPoolPill(dis);
            return TRUE;
        }

        switch (dis->CtlID) {
        case ID_UNBANALL: case ID_RELOAD: case ID_EXPORT: case ID_HELP:
        case ID_TEAM_SAVE: case ID_TEAM_DEL: case ID_TOGGLE_GRADES: case ID_LOAD_BAN: case ID_RECOGNIZE: case ID_CLEAR_TABLE:
            DrawFlatButton(dis);
            return TRUE;
        }
        break;
    }

    case WM_MEASUREITEM: {
        LPMEASUREITEMSTRUCT mis = (LPMEASUREITEMSTRUCT)lp;
        if (mis->CtlID == ID_LIST) { mis->itemHeight = 34; return TRUE; }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND hctl = (HWND)lp;
        int cid = GetDlgCtrlID(hctl);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, cid == ID_STATUS ? RGB(110, 110, 110) : kMuted);
        return (LRESULT)(cid == ID_STATUS ? g_bgBrush : g_cardBrush);
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, kText);
        return (LRESULT)g_cardBrush;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);

        if (id >= ID_TAG_BASE && id < ID_TAG_BASE + kTagCount) {
            int i = id - ID_TAG_BASE;
            g_banned[i] = !g_banned[i];
            if (g_hTag[i]) InvalidateRect(g_hTag[i], nullptr, TRUE);
            if (g_hTagName[i]) InvalidateRect(g_hTagName[i], nullptr, TRUE);
            Recompute();
            return 0;
        }
        if (id >= ID_TAGNAME_BASE && id < ID_TAGNAME_BASE + kTagCount) {
            if (code == 900) {                       // 右键
                ApplyTag(id - ID_TAGNAME_BASE, TAG_REMOVE);
                return 0;
            }
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            ApplyTag(id - ID_TAGNAME_BASE, ctrl ? TAG_ADD : TAG_REPLACE);
            return 0;
        }

        if (id >= ID_POOLTIER_BASE && id < ID_POOLTIER_BASE + 7) {
            if (code == BN_CLICKED) {
                g_poolTier = id - ID_POOLTIER_BASE;
                for (int i = 0; i < 7; ++i) InvalidateRect(g_hPoolBtn[i], nullptr, TRUE);
                FillList();
            }
            return 0;
        }
        if (id >= ID_HAVE_BASE && id < ID_HAVE_BASE + 3) {
            if (code == BN_CLICKED) {
                g_fodderHave = id - ID_HAVE_BASE;
                for (int i = 0; i < 3; ++i) InvalidateRect(g_hHaveBtn[i], nullptr, TRUE);
                RefreshTable();
            }
            return 0;
        }
        if (id >= ID_LEVEL_BASE && id < ID_LEVEL_BASE + 6) {
            if (code == BN_CLICKED) {
                g_level = id - ID_LEVEL_BASE + 1;
                for (int i = 0; i < 6; ++i) InvalidateRect(g_hLevelBtn[i], nullptr, TRUE);
                Recompute();
            }
            return 0;
        }

        switch (id) {
        case ID_LIST:
            if (code == LBN_SELCHANGE) {
                CollectSelection();
                int caret = (int)SendMessageW(g_hList, LB_GETCARETINDEX, 0, 0);
                if (caret >= 0) {
                    int op = (int)SendMessageW(g_hList, LB_GETITEMDATA, caret, 0);
                    if (op >= 0 && op < kOpCount && g_selected[op]) g_focus = op;
                }
                RefreshTable();
            }
            return 0;
        case ID_SEARCH:
            if (code == EN_CHANGE) { FillList(); RefreshTable(); }
            return 0;
        case ID_TEAM_COMBO:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(g_hTeamCombo, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g_teams.size()) ApplyTeam(g_teams[sel]);
            }
            return 0;
        case ID_TEAM_SAVE: SaveTeamFromEdit(); return 0;
        case ID_TEAM_DEL:  DeleteTeamFromEdit(); return 0;
        case ID_LOAD_BAN:
            ImportBannedFile(false);
            return 0;
        case ID_RECOGNIZE:
            RecognizeFromImage();
            return 0;
        case ID_CLEAR_TABLE:
            for (int i = 0; i < kOpCount; ++i) g_selected[i] = false;
            FillList();
            RefreshTable();
            return 0;
        case ID_TOGGLE_GRADES:
            g_collapseGrades = !g_collapseGrades;
            InvalidateRect(g_hBtnCollapse, nullptr, TRUE);
            ApplyGradeLayout();
            return 0;
        case ID_RELOAD:
            ReadIni();
            Recompute();
            return 0;
        case ID_EXPORT:
            WriteIni();
            return 0;
        case ID_HELP:
            ShowHelp(hwnd);
            return 0;
        case ID_UNBANALL:
            for (int i = 0; i < kTagCount; ++i) {
                g_banned[i] = false;
                InvalidateRect(g_hTag[i], nullptr, TRUE);
            }
            Recompute();
            return 0;
        default:
            break;
        }
        break;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- 自检 ----------------
static bool Near(double a, double b, double eps = 1e-12) { return std::fabs(a - b) <= eps; }

static double ExactProb(long long N, long long c, int k)
{
    if (N <= 0 || c <= 0 || k <= 0) return 0.0;
    if (c >= N) return 1.0;
    if (k > N) k = (int)N;
    long double ratio = 1.0L;
    for (int i = 0; i < k; ++i) ratio *= (long double)(N - c - i) / (long double)(N - i);
    return (double)(1.0L - ratio);
}

static int RunSelfTest()
{
    int fail = 0;
    struct Case { long long N, c; int k; };
    Case cases[] = { {100,1,3}, {100,10,5}, {10,10,3}, {5000,36,5}, {7,2,9}, {1,1,1}, {4,0,3} };
    for (auto& t : cases) {
        double a = ProbAtLeastOne(t.N, t.c, t.k);
        double e = ExactProb(t.N, t.c, t.k);
        bool ok = Near(a, e, 1e-9);
        if (!ok) fail++;
        wprintf(L"case N=%lld c=%lld k=%d -> %.12f (expect %.12f) %ls\n", t.N, t.c, t.k, a, e, ok ? L"OK" : L"FAIL");
    }

    for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
    ResetCopiesToDefault();

    int fu = -1, bd = -1, ms = -1;
    for (int i = 0; i < kOpCount; ++i) {
        if (wcscmp(kOps[i].name, L"复奏") == 0) fu = i;
        if (wcscmp(kOps[i].name, L"摆渡人") == 0) bd = i;
        if (wcscmp(kOps[i].name, L"慕斯") == 0) ms = i;
    }
    if (fu >= 0) {
        g_banned[8] = true;
        bool kept = !OpBanned(fu);
        g_banned[4] = true;
        bool removed = OpBanned(fu);
        bool ok = kept && removed;
        if (!ok) fail++;
        wprintf(L"ban语义 复奏(两个大盟约): 只ban一个->%ls, 两个都ban->%ls %ls\n",
                kept ? L"保留" : L"移除", removed ? L"移除" : L"保留", ok ? L"OK" : L"FAIL");
        g_banned[8] = g_banned[4] = false;
    }
    if (bd >= 0) {
        g_banned[14] = true;
        bool kept = !OpBanned(bd);
        g_banned[16] = true;
        bool removed = OpBanned(bd);
        bool ok = kept && removed;
        if (!ok) fail++;
        wprintf(L"ban语义 摆渡人(只有小盟约): 只ban一个->%ls, 两个都ban->%ls %ls\n",
                kept ? L"保留" : L"移除", removed ? L"移除" : L"保留", ok ? L"OK" : L"FAIL");
        g_banned[14] = g_banned[16] = false;
    }
    if (ms >= 0) {
        g_banned[1] = true;
        bool removed = OpBanned(ms);
        if (!removed) fail++;
        wprintf(L"ban语义 慕斯(单个大盟约): ban 后->%ls %ls\n", removed ? L"移除" : L"保留", removed ? L"OK" : L"FAIL");
        g_banned[1] = false;
    }

    {
        std::vector<long long> w1 = { 1, 1, 1, 1 };
        double a = ProbInTopK(w1, 0, 3);
        bool ok = Near(a, 0.75, 1e-9);
        if (!ok) fail++;
        wprintf(L"碰奖励 4 人等权抽 3: %.6f (expect 0.750000) %ls\n", a, ok ? L"OK" : L"FAIL");
    }
    {
        std::vector<long long> w2 = { 5, 3, 2, 1, 1 };
        double exact = ProbInTopK(w2, 1, 3);
        unsigned long long s = 88172645463325252ull;
        auto rnd = [&]() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (double)(s >> 11) / 9007199254740992.0; };
        int hit = 0, N = 300000;
        for (int it = 0; it < N; ++it) {
            std::vector<long long> cur = w2;
            bool got = false;
            for (int d = 0; d < 3; ++d) {
                long long tot = 0;
                for (auto x : cur) tot += x;
                double r = rnd() * (double)tot, acc = 0.0;
                int pick = (int)cur.size() - 1;
                for (int i = 0; i < (int)cur.size(); ++i) { acc += (double)cur[i]; if (r <= acc) { pick = i; break; } }
                if (pick == 1) got = true;
                cur[pick] = 0;
            }
            if (got) hit++;
        }
        double mc = (double)hit / (double)N;
        bool ok = std::fabs(exact - mc) < 0.01;
        if (!ok) fail++;
        wprintf(L"碰奖励 加权 5,3,2,1,1 目标w=3: %.6f (MC %.6f) %ls\n", exact, mc, ok ? L"OK" : L"FAIL");
    }
    {
        int names = 0;
        long long W = 0;
        for (int i = 0; i < kOpCount; ++i) if (kOps[i].tier == 6) { W += kDefaultCopies[6]; names++; }
        bool ok = (names == 20 && W == 200);
        if (!ok) fail++;
        wprintf(L"奖励牌库 6 本 -> 6 阶: %d 人 / %lld 份 (expect 20 / 200) %ls\n", names, W, ok ? L"OK" : L"FAIL");
    }
    {
        {
        for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        int ye = -1, chu = -1;
        for (int i = 0; i < kOpCount; ++i) {
            if (wcscmp(kOps[i].name, L"夜莺") == 0) ye = i;
            if (wcscmp(kOps[i].name, L"初雪") == 0) chu = i;
        }
        // 夜莺：聚合 + 协防干员（无大盟约）→ 把可 ban 的聚合 ban 掉，仍应保留
        if (ye >= 0) {
            for (int k = 0; k < 3; ++k) {
                int tg = kOps[ye].t[k];
                if (tg >= 0 && tg < 21) g_banned[tg] = true;
            }
            bool kept = !OpBanned(ye);
            wprintf(L"特殊小盟约 夜莺（只有小盟约+特殊）: ban 聚合后 -> %ls %ls\n",
                    kept ? L"保留" : L"移除", kept ? L"OK" : L"FAIL");
            if (!kept) fail++;
            for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        }
        // 初雪：谢拉格（大盟约）+ 协防干员 → ban 谢拉格后应移除
        if (chu >= 0) {
            for (int k = 0; k < 3; ++k) {
                int tg = kOps[chu].t[k];
                if (tg >= 0 && tg <= 9) g_banned[tg] = true;
            }
            bool removed = OpBanned(chu);
            wprintf(L"特殊小盟约 初雪（大盟约+特殊）: ban 谢拉格后 -> %ls %ls\n",
                    removed ? L"移除" : L"保留", removed ? L"OK" : L"FAIL");
            if (!removed) fail++;
            for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        }
    }

    {
        for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        int idx = -1;
        for (int i = 0; i < kOpCount; ++i) if (wcscmp(kOps[i].name, L"锡人") == 0) idx = i;
        for (int i = 21; i < kTagCount; ++i) g_banned[i] = true;   // 三个特殊词条全部置 ban
        bool kept = (idx >= 0) && !OpBanned(idx);
        wprintf(L"特殊词条不参与 ban（锡人只带投资人）: 全 ban 后仍保留 -> %ls %ls\n",
                kept ? L"保留" : L"移除", kept ? L"OK" : L"FAIL");
        if (!kept) fail++;
        for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
    }

    {
        struct { const wchar_t* n; int p; } pc[] = {
            { L"真理", 1 }, { L"至简", 1 }, { L"奥斯塔", 2 }, { L"忍冬", 2 },
            { L"幽灵鲨", 2 }, { L"斯卡蒂", 3 }, { L"史尔特尔", 4 },
        };
        int bad = 0;
        for (auto& c : pc) {
            int idx = -1;
            for (int i = 0; i < kOpCount; ++i) if (wcscmp(kOps[i].name, c.n) == 0) { idx = i; break; }
            if (idx < 0 || PriceOf(idx) != c.p) {
                bad++;
                wprintf(L"  价格异常 %ls: 期望 %d 实际 %d\n", c.n, c.p, idx < 0 ? -1 : PriceOf(idx));
            }
        }
        wprintf(L"价格表（真理/至简=1，奥斯塔/忍冬=2，其余按阶） %ls\n", bad ? L"FAIL" : L"OK");
        if (bad) fail++;
    }
    {
        for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        ResetCopiesToDefault();
        int idx = -1;
        for (int i = 0; i < kOpCount; ++i) if (wcscmp(kOps[i].name, L"斯卡蒂") == 0) idx = i;
        Stats st = ComputeFull(6);
        double p = ProbAtLeastOne(st.N, g_copies[idx], st.k);
        double g = ExpectedGold(p, PriceOf(idx));
        bool ok = Near(g, 22.993, 0.01);
        wprintf(L"期望资金 斯卡蒂@6本: %.3f 金 (expect ≈22.99) %ls\n", g, ok ? L"OK" : L"FAIL");
        if (!ok) fail++;
    }
    {
        for (int i = 0; i < kTagCount; ++i) g_banned[i] = false;
        ResetCopiesToDefault();
        double avg6 = AvgPriceOfPool(6);
        bool okA = Near(avg6, 3.141844, 1e-5);
        wprintf(L"6 本平均售价: %.6f (expect 3.141844) %ls\n", avg6, okA ? L"OK" : L"FAIL");
        if (!okA) fail++;

        int idx = -1;
        for (int i = 0; i < kOpCount; ++i) if (wcscmp(kOps[i].name, L"史尔特尔") == 0) idx = i;

        // 单项 E(k)：4 本 3 阶（份 36），从 0/1/2 张起
        Stats s4 = ComputeFull(4);
        const double e3a = EThreeFrom(0, (double)s4.N, 36.0, s4.k);
        const double e3b = EThreeFrom(1, (double)s4.N, 36.0, s4.k);
        const double e3c = EThreeFrom(2, (double)s4.N, 36.0, s4.k);
        bool okE = Near(e3a, 49.189, 0.01) && Near(e3b, 32.92, 0.02) && Near(e3c, 16.66, 0.02);
        wprintf(L"E(3阶)@4本 已有0/1/2张 = %.2f / %.2f / %.2f (expect 49.19 / 32.92 / 16.66) %ls\n",
                e3a, e3b, e3c, okE ? L"OK" : L"FAIL");
        if (!okE) fail++;

        // 分阶加权：4 本从 0/1/2 张起
        const double w0 = FodderRefreshExpect(4, s4, 0);
        const double w1 = FodderRefreshExpect(4, s4, 1);
        const double w2 = FodderRefreshExpect(4, s4, 2);
        bool okW = Near(w0, 57.987, 0.02) && Near(w1, 38.79, 0.05) && Near(w2, 19.59, 0.05);
        wprintf(L"加权凑碰刷新@4本 已有0/1/2张 = %.2f / %.2f / %.2f (expect 57.99 / 38.79 / 19.59) %ls\n",
                w0, w1, w2, okW ? L"OK" : L"FAIL");
        if (!okW) fail++;

        Stats st = ComputeFull(6);
        std::vector<long long> rw; std::vector<int> rids; long long RW = 0; int rn = 0;
        BuildRewardPool(6, rw, rids, RW, rn);
        const int savedHave = g_fodderHave;
        g_fodderHave = 0;
        const double g0 = PengGold(6, idx, 6, rw, rids, st);
        g_fodderHave = 1;
        const double g1 = PengGold(6, idx, 6, rw, rids, st);
        g_fodderHave = savedHave;
        // 顺带碰口径：(3-s)×均价÷p_碰
        bool okB = Near(g0, 62.8, 0.6) && Near(g1, 41.9, 0.6);
        wprintf(L"碰牌资金 史尔特尔@6本 已有0/1张: %.2f / %.2f 金 (expect 62.8 / 41.9) %ls\n",
                g0, g1, okB ? L"OK" : L"FAIL");
        if (!okB) fail++;
    }
    // 编队读写往返（写到临时目录，避免影响真实编队文件）
        std::wstring savedDir = g_exeDir;
        wchar_t tmp[MAX_PATH] = { 0 };
        GetTempPathW(MAX_PATH, tmp);
        g_exeDir = std::wstring(tmp) + L"gysj_selftest";
        CreateDirectoryW(g_exeDir.c_str(), nullptr);

        g_teams.clear();
        g_teams.push_back(Team{ L"测试队", { 0, 53, 70 } });
        SaveTeams();
        g_teams.clear();
        LoadTeams();
        bool ok = !g_teams.empty() && g_teams[0].name == L"测试队" && g_teams[0].ops.size() == 3
                  && g_teams[0].ops[1] == 53;
        if (!ok) fail++;
        wprintf(L"编队读写往返: %d 个编队 %ls\n", (int)g_teams.size(), ok ? L"OK" : L"FAIL");
        DeleteFileW(TeamPath().c_str());
        RemoveDirectoryW(g_exeDir.c_str());
        g_exeDir = savedDir;
    }

    wprintf(L"\nSELFTEST %ls (%d failures)\n", fail ? L"FAILED" : L"PASSED", fail);
    return fail;
}

// 编队功能的命令行自检（不依赖窗口）
static int RunUiTest()
{
    int fail = 0;
    std::wstring savedDir = g_exeDir;
    wchar_t tmp[MAX_PATH] = { 0 };
    GetTempPathW(MAX_PATH, tmp);
    g_exeDir = std::wstring(tmp) + L"gysj_uitest";
    CreateDirectoryW(g_exeDir.c_str(), nullptr);
    DeleteFileW(TeamPath().c_str());

    g_teams.clear();
    for (int i = 0; i < kOpCount; ++i) g_selected[i] = false;
    g_selected[53] = g_selected[70] = g_selected[133] = true;

    bool ok = SaveTeamByName(L"  测试队  ", false);
    g_teams.clear();
    LoadTeams();
    ok = ok && g_teams.size() == 1 && g_teams[0].name == L"测试队" && g_teams[0].ops.size() == 3
         && g_teams[0].ops[0] == 53 && g_teams[0].ops[2] == 133;
    wprintf(L"uitest 保存/读取编队: %ls\n", ok ? L"OK" : L"FAIL");
    if (!ok) fail++;

    g_selected[70] = false;
    bool ok2 = SaveTeamByName(L"测试队", false);
    g_teams.clear();
    LoadTeams();
    ok2 = ok2 && g_teams.size() == 1 && g_teams[0].ops.size() == 2;
    wprintf(L"uitest 覆盖保存: %ls\n", ok2 ? L"OK" : L"FAIL");
    if (!ok2) fail++;

    bool ok3 = DeleteTeamByName(L"测试队", false);
    g_teams.clear();
    LoadTeams();
    ok3 = ok3 && g_teams.empty();
    wprintf(L"uitest 删除编队: %ls\n", ok3 ? L"OK" : L"FAIL");
    if (!ok3) fail++;

    DeleteFileW(TeamPath().c_str());
    RemoveDirectoryW(g_exeDir.c_str());
    g_exeDir = savedDir;

    wprintf(L"\nUITEST %ls (%d failures)\n", fail ? L"FAILED" : L"PASSED", fail);
    return fail;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int)
{
    g_inst = inst;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 2 && wcscmp(argv[1], L"--recognize") == 0) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* f = freopen("CONOUT$", "w", stdout);
            (void)f;
        }
        SetConsoleOutputCP(CP_UTF8);
        _setmode(_fileno(stdout), _O_U8TEXT);
        g_exeDir = ExeDir();
        ResetCopiesToDefault();
        const int code = RunRecognizer(argv[2]);
        const int n = (code == 0 || code == 2) ? ImportBannedFile(true) : -1;
        wprintf(L"RECOGNIZE code=%d banned=%d ambiguous=%d icons=%d\n", code, n, g_recogAmbiguous, g_recogIcons);
        LocalFree(argv);
        return code == 0 ? 0 : (code == 2 ? 2 : 1);
    }

    if (argv && argc > 1 && (wcscmp(argv[1], L"--selftest") == 0 || wcscmp(argv[1], L"--uitest") == 0)) {
        bool isUi = (wcscmp(argv[1], L"--uitest") == 0);
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* f = freopen("CONOUT$", "w", stdout);
            (void)f;
        }
        SetConsoleOutputCP(CP_UTF8);
        _setmode(_fileno(stdout), _O_U8TEXT);
        g_exeDir = ExeDir();
        int rc = isUi ? RunUiTest() : RunSelfTest();
        LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);

    SetProcessDPIAware();
    g_exeDir = ExeDir();
    ResetCopiesToDefault();
    ReadIni();
    LoadTeams();

    INITCOMMONCONTROLSEX icc = { 0 };
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    g_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");

    WNDCLASSEXW wc = { 0 };
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    g_bgBrush = CreateSolidBrush(kBg);
    g_cardBrush = CreateSolidBrush(kCard);
    wc.hbrBackground = g_bgBrush;
    wc.lpszClassName = L"GYSJ_PROB_WND3";

    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassExW(&wc)) return 1;

    RECT rc = { 0, 0, 1280, 768 };
    AdjustWindowRectEx(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);
    g_hMain = CreateWindowExW(0, wc.lpszClassName, L"干员检索 · 概率版 v6",
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              rc.right - rc.left, rc.bottom - rc.top,
                              nullptr, nullptr, inst, nullptr);
    if (!g_hMain) return 1;

    ShowWindow(g_hMain, SW_SHOW);
    UpdateWindow(g_hMain);
    RefreshTeamCombo();
    Recompute();
    DeleteFileW(TipsPath().c_str());          // 旧版标记文件已不再使用，顺手清掉
    if (ShouldShowTips()) ShowStartupTips(g_hMain);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hMain, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return 0;
}
