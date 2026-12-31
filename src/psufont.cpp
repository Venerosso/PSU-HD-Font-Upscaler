// PSU HD Font Upscaler - text mod for the PC version of Phantasy Star Universe.
//
// How the game draws text (names from the client's own RTTI / asset names):
//   segafon.bin : 16x16 glyphs, 2 bits per pixel, 64 bytes each
//   sega.bin    : sorted 3-byte entries { u16 big-endian UTF-16 char, u8 width }
//   TFontManager keeps four 256x256 A8R8G8B8 pages, each a 12x12 grid of
//   20-pixel cells. A cache miss locks the page and expands one glyph into it.
// Quads use UVs of cell/256, so a page may be any size as long as the glyph is
// painted at the same relative place. We replace only the "expand one glyph"
// function: it swaps the page for one Scale times larger and paints a sharp
// glyph there. Layout, colours, wrapping and the game's files are untouched.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <wctype.h>
#include <algorithm>
#include <map>
#include <vector>

static HMODULE g_self;
static wchar_t g_dir[MAX_PATH];
static FILE* g_log;
static void Log(const char* f, ...) {
    if (!g_log) return;
    va_list a; va_start(a, f); vfprintf(g_log, f, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}

// ---------------------------------------------------------------- settings
static struct {
    bool enabled = true, smooth = true, trace = false, dump = false;
    int scale = 0, weight = 600;
    float size = 1.0f;
    wchar_t font[64] = L"Segoe UI";
} cfg;

static void LoadConfig() {
    wchar_t ini[MAX_PATH], b[64];
    _snwprintf(ini, MAX_PATH, L"%ls\\psufont.ini", g_dir); ini[MAX_PATH - 1] = 0;
    cfg.enabled = GetPrivateProfileIntW(L"Font", L"Enabled", 1, ini) != 0;
    GetPrivateProfileStringW(L"Font", L"Mode", L"upscale", b, 64, ini);
    cfg.smooth = _wcsicmp(b, L"font") != 0; cfg.trace = _wcsicmp(b, L"trace") == 0;
    GetPrivateProfileStringW(L"Font", L"Font", L"Segoe UI", cfg.font, 64, ini);
    cfg.weight = std::min(900, std::max(100, (int)GetPrivateProfileIntW(L"Font", L"Weight", 600, ini)));
    cfg.scale = GetPrivateProfileIntW(L"Font", L"Scale", 0, ini);
    if (cfg.scale != 1 && cfg.scale != 2 && cfg.scale != 4 && cfg.scale != 8) cfg.scale = 0;
    cfg.dump = GetPrivateProfileIntW(L"Font", L"SaveDebugFiles", 0, ini) != 0;
    cfg.size = std::min(120, std::max(70, (int)GetPrivateProfileIntW(L"Font", L"SizePercent", 100, ini))) / 100.0f;
}

// ---------------------------------------------------------------- game data
static const uint8_t* const* g_bitmaps;   // -> segafon.bin
static const uint8_t* const* g_table;     // -> sega.bin
static const int* g_count;

typedef std::vector<float> Img;           // coverage 0..1

static Img Decode(const uint8_t* p, int n) {
    Img o(n * n);
    for (int i = 0; i < n * n; i++) o[i] = ((p[i >> 2] >> (6 - 2 * (i & 3))) & 3) / 3.0f;
    return o;
}
static int FindChar(unsigned ch) {
    const uint8_t* t = *g_table;
    int lo = 0, hi = *g_count - 1;
    while (t && lo <= hi) {
        int m = (lo + hi) / 2; unsigned c = t[m * 3] << 8 | t[m * 3 + 1];
        if (c == ch) return m;
        if (c < ch) lo = m + 1; else hi = m - 1;
    }
    return -1;
}
struct Box { float l, t, r, b; bool ok; };
// Ink bounds with sub-pixel edges estimated from the 4-level antialiasing.
static Box Ink(const Img& g, int n) {
    std::vector<float> cx(n), cy(n);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        cx[x] = std::max(cx[x], g[y * n + x]); cy[y] = std::max(cy[y], g[y * n + x]);
    }
    Box b = {0, 0, 0, 0, false};
    int x0 = 0, x1 = n - 1, y0 = 0, y1 = n - 1;
    while (x0 < n && cx[x0] == 0) x0++;
    if (x0 == n) return b;
    while (cx[x1] == 0) x1--;
    while (cy[y0] == 0) y0++;
    while (cy[y1] == 0) y1--;
    b.l = x0 + 1 - cx[x0]; b.r = x1 + cx[x1];
    b.t = y0 + 1 - cy[y0]; b.b = y1 + cy[y1];
    b.ok = b.r > b.l && b.b > b.t;
    return b;
}

// ------------------------------------------------- mode 1: smooth original
static float Cubic(float x) {              // Mitchell-Netravali
    x = fabsf(x);
    if (x < 1) return (7 * x * x * x - 12 * x * x + 16.0f / 3) / 6;
    if (x < 2) return (-7.0f / 3 * x * x * x + 12 * x * x - 20 * x + 32.0f / 3) / 6;
    return 0;
}
static Img Upsample(const Img& s, int n, int k) {
    int N = n * k; Img t(N * n), o(N * N);
    for (int i = 0; i < N; i++) {
        float c = (i + 0.5f) / k - 0.5f; int f = (int)floorf(c);
        for (int j = f - 1; j <= f + 2; j++) {
            if (j < 0 || j >= n) continue;
            float w = Cubic(c - j);
            for (int y = 0; y < n; y++) t[y * N + i] += w * s[y * n + j];
        }
    }
    for (int i = 0; i < N; i++) {
        float c = (i + 0.5f) / k - 0.5f; int f = (int)floorf(c);
        for (int j = f - 1; j <= f + 2; j++) {
            if (j < 0 || j >= n) continue;
            float w = Cubic(c - j);
            for (int x = 0; x < N; x++) o[i * N + x] += w * t[j * N + x];
        }
    }
    return o;
}
// Finds a crisp shape which, averaged back down to 16x16, reproduces the
// original glyph. That keeps the letterforms and just removes the blur.
static Img SmoothGlyph(const Img& s, int n, int k) {
    if (k == 1) return s;
    int N = n * k; Img latent = Upsample(s, n, k), hard(N * N);
    float gain = 0.75f * k;
    for (int it = 0;; it++) {
        for (int i = 0; i < N * N; i++) {
            float v = (latent[i] - 0.5f) * gain + 0.5f;
            hard[i] = v < 0 ? 0 : v > 1 ? 1 : v;
        }
        if (it == 8) break;
        Img e(n * n);
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) e[y / k * n + x / k] += hard[y * N + x];
        for (int i = 0; i < n * n; i++) e[i] = s[i] - e[i] / (k * k);
        Img u = Upsample(e, n, k);
        for (int i = 0; i < N * N; i++) latent[i] += 0.5f * u[i];
    }
    return hard;
}

// Mode "upscale": a small neural network that only knows lettering. It was
// trained on pairs of sharp glyphs and their 16x16 4-level versions, and turns
// the game's own bitmap into a 64x64 one. Weights are in net.h.
#include "net.h"
#include <xmmintrin.h>
static const int NC = 40;
// 3x3 convolution over a 16x16 map with a zero border. Layout: [y][x][channel].
struct Map { alignas(16) float v[18][18][NC]; };
static void Conv(const Map& a, Map& o, const float* w, const float* bias, int ci, int co) {
    memset(&o, 0, sizeof o);
    for (int y = 1; y <= 16; y++) for (int x = 1; x <= 16; x++) {
        float* d = o.v[y][x];
        for (int c = 0; c < co; c++) d[c] = bias[c];
        const float* k = w;                               // [ky][kx][ci][co]
        for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
            const float* s = a.v[y + j][x + i];
            for (int q = 0; q < ci; q++, k += co) {
                if (s[q] == 0) continue;
                __m128 f = _mm_set1_ps(s[q]);
                for (int c = 0; c < co; c += 4)
                    _mm_store_ps(d + c, _mm_add_ps(_mm_load_ps(d + c), _mm_mul_ps(f, _mm_loadu_ps(k + c))));
            }
        }
    }
}
static void Relu(Map& m) { float* p = &m.v[0][0][0]; for (int i = 0; i < 18 * 18 * NC; i++) if (p[i] < 0) p[i] = 0; }
static void Add(Map& m, const Map& b) { float *p = &m.v[0][0][0]; const float* q = &b.v[0][0][0]; for (int i = 0; i < 18 * 18 * NC; i++) p[i] += q[i]; }

static Img NetGlyph(const Img& s, int k) {
    static std::vector<float> W;
    if (W.empty()) {                                      // unpack 16-bit weights
        size_t at = 0;
        for (int l = 0; l < 14; l++) for (int i = 0; i < NET_LEN[l]; i++) W.push_back(NET_W[at++] * NET_SCALE[l]);
    }
    const float* w[7]; const float* b[7]; size_t at = 0;
    for (int l = 0; l < 7; l++) { w[l] = &W[at]; at += NET_LEN[l * 2]; b[l] = &W[at]; at += NET_LEN[l * 2 + 1]; }
    static Map in, h, t, u;
    memset(&in, 0, sizeof in);
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) in.v[y + 1][x + 1][0] = s[y * 16 + x];
    Conv(in, h, w[0], b[0], 1, NC);  Relu(h);
    for (int l = 1; l < 5; l += 2) {
        t = h; Relu(t); Conv(t, u, w[l], b[l], NC, NC); Relu(u);
        Conv(u, t, w[l + 1], b[l + 1], NC, NC); Add(h, t);
    }
    t = h; Relu(t); Conv(t, u, w[5], b[5], NC, NC); Relu(u); Add(h, u);
    Conv(h, t, w[6], b[6], NC, 16);
    Img o(64 * 64);                                       // logits
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++)
        o[y * 64 + x] = t.v[y / 4 + 1][x / 4 + 1][y % 4 * 4 + x % 4];
    int N = 16 * k; Img r(N * N);
    if (k == 8) {
        // Interpolate the edge position, not the edge blur, so 8x stays sharp.
        for (float& v : o) v = std::min(6.0f, std::max(-6.0f, v));
        Img q = Upsample(o, 64, 2);
        for (int i = 0; i < N * N; i++) r[i] = 1 / (1 + expf(-1.6f * q[i]));
    } else {
        int d = 4 / k;
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) r[y / d * N + x / d] += 1 / (1 + expf(-o[y * 64 + x])) / (d * d);
    }
    return r;
}

// ------------------------------------------------- mode 2: Windows font
static HDC g_dc;
struct Face { bool tried, ok; HFONT f; int px; float base, sx; };
static Face g_face[2];                     // 0 = western, 1 = CJK
static const int REF = 512;

static HFONT MakeFont(int px, bool cjk) {
    return CreateFontW(-px, 0, 0, 0, cfg.weight, 0, 0, 0, cjk ? SHIFTJIS_CHARSET : DEFAULT_CHARSET,
                       OUT_TT_ONLY_PRECIS, 0, ANTIALIASED_QUALITY, 0,
                       cjk ? L"Meiryo" : cfg.font);
}
static bool HasGlyph(unsigned ch) {
    WCHAR w = (WCHAR)ch; WORD gi = 0xffff;
    return GetGlyphIndicesW(g_dc, &w, 1, &gi, GGI_MARK_NONEXISTING_GLYPHS) == 1 && gi != 0xffff;
}
static bool Metrics(unsigned ch, GLYPHMETRICS& gm) {
    MAT2 m = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    return HasGlyph(ch) && GetGlyphOutlineW(g_dc, ch, GGO_METRICS, &gm, 0, 0, &m) != GDI_ERROR && gm.gmBlackBoxX;
}
static float Median(std::vector<float>& v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }

// Measures the game's own letters so the replacement gets the same cap height,
// baseline and typical width.
static Face& GetFace(bool cjk, int k) {
    Face& F = g_face[cjk];
    if (F.tried) return F;
    F.tried = true;
    if (!g_dc) g_dc = CreateCompatibleDC(0);
    HFONT ref = MakeFont(REF, cjk);
    if (!g_dc || !ref) return F;
    HGDIOBJ old = SelectObject(g_dc, ref);
    static const WCHAR hw[] = L"HEITLFNZ", hc[] = L"\u56fd\u65e5\u672c\u4e2d\u7530\u9593\u56de\u76ee";
    static const WCHAR ww[] = L"HNEFBDPRUabdeghnopqu023456789";
    std::vector<float> ratio, base, width;
    for (const WCHAR* c = cjk ? hc : hw; *c; c++) {
        int i = FindChar(*c); GLYPHMETRICS gm;
        if (i < 0 || !Metrics(*c, gm)) continue;
        Box b = Ink(Decode(*g_bitmaps + i * 64, 16), 16);
        if (!b.ok) continue;
        float r = (b.b - b.t) / gm.gmBlackBoxY;
        ratio.push_back(r);
        base.push_back(b.b + ((int)gm.gmBlackBoxY - gm.gmptGlyphOrigin.y) * -r);
    }
    if (!ratio.empty()) {
        float r = Median(ratio);
        for (const WCHAR* c = cjk ? hc : ww; *c; c++) {
            int i = FindChar(*c); GLYPHMETRICS gm;
            if (i < 0 || !Metrics(*c, gm)) continue;
            Box b = Ink(Decode(*g_bitmaps + i * 64, 16), 16);
            if (b.ok) width.push_back((b.r - b.l) / (gm.gmBlackBoxX * r));
        }
        F.sx = width.empty() ? 1.0f : std::min(1.25f, std::max(0.7f, Median(width)));
        F.base = Median(base);
        F.px = (int)(REF * r * cfg.size * k + 0.5f);
        F.f = MakeFont(F.px, cjk);
        F.ok = F.f && F.px >= 6 && F.px <= 32 * k;
        wchar_t nm[64] = L""; SelectObject(g_dc, F.f); GetTextFaceW(g_dc, 64, nm);
        Log("face %d: \"%ls\" %dpx baseline %.2f width x%.2f %s", cjk, nm, F.px, F.base, F.sx, F.ok ? "ok" : "rejected");
    }
    SelectObject(g_dc, old); DeleteObject(ref);
    return F;
}
static bool FontGlyph(unsigned ch, const Img& s, int width, int k, Img& out) {
    // Keep the game's own drawings for symbols and private-use characters.
    if (ch < 0x21 || (ch >= 0x2000 && ch < 0x3041) || (ch >= 0xd800 && ch < 0xf900) || ch >= 0xff00) return false;
    bool cjk = ch >= 0x3000;
    Box b = Ink(s, 16);
    if (!b.ok) return false;
    Face& F = GetFace(cjk, k);
    if (!F.ok) return false;
    SelectObject(g_dc, F.f);
    if (!HasGlyph(ch)) return false;
    float sx = F.sx;
    for (int pass = 0; pass < 2; pass++) {
        MAT2 m = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        LONG fx = (LONG)(sx * 65536); m.eM11.value = (short)(fx >> 16); m.eM11.fract = (WORD)fx;
        GLYPHMETRICS gm;
        DWORD n = GetGlyphOutlineW(g_dc, ch, GGO_GRAY8_BITMAP, &gm, 0, 0, &m);
        if (n == GDI_ERROR || !n) return false;
        float room = (float)(std::min(16, std::max(width, 1)) * k);
        if (pass == 0 && gm.gmBlackBoxX > room + 1) { sx *= room / gm.gmBlackBoxX; continue; }
        std::vector<uint8_t> px(n);
        if (GetGlyphOutlineW(g_dc, ch, GGO_GRAY8_BITMAP, &gm, n, px.data(), &m) == GDI_ERROR) return false;
        int pitch = (gm.gmBlackBoxX + 3) & ~3, N = 16 * k;
        int x0 = (int)floorf((b.l + b.r) * 0.5f * k - gm.gmBlackBoxX * 0.5f + 0.5f);
        x0 = std::max(0, std::min(x0, (int)room - (int)gm.gmBlackBoxX));
        int y0 = (int)floorf(F.base * k + 0.5f) - gm.gmptGlyphOrigin.y;
        // Accents/descenders that do not fit the 16-line cell: use the original.
        if (y0 < -k / 2 || y0 + (int)gm.gmBlackBoxY > N + k / 2) return false;
        out.assign(N * N, 0);
        for (int y = 0; y < (int)gm.gmBlackBoxY; y++) for (int x = 0; x < (int)gm.gmBlackBoxX; x++) {
            int X = x0 + x, Y = y0 + y;
            if (X >= 0 && X < N && Y >= 0 && Y < N && (size_t)(y * pitch + x) < n)
                out[Y * N + X] = std::min(1.0f, px[y * pitch + x] / 64.0f);
        }
        return true;
    }
    return false;
}

// Clean outlines for Latin letters, digits and punctuation, already fitted to
// the game's own letters. Falls back to the traced upscale if the game's letter
// turns out not to look like the stored one (different font file).
#include "clean.h"
static bool CleanGlyph(unsigned ch, const Img& s, int k, Img& out) {
    const int n = sizeof CLEAN_CH / sizeof *CLEAN_CH;
    int i = 0; while (i < n && CLEAN_CH[i] != ch) i++;
    if (i == n) return false;
    static uint8_t px[128 * 128];
    const unsigned char* p = CLEAN_RLE + CLEAN_AT[i];
    for (int at = 0; at < 128 * 128; p += 2) for (int c = 0; c < p[0] && at < 128 * 128; c++) px[at++] = p[1];
    int dx = 0, dy = 0;
    if (strchr("$<>\\^_`{|}~", (char)ch)) {           // not on the font sheet: centre on the game's letter
        float a = 0, ax = 0, ay = 0, b = 0, bx = 0, by = 0;
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) { a += s[y * 16 + x]; ax += s[y * 16 + x] * (x * 8 + 3.5f); ay += s[y * 16 + x] * (y * 8 + 3.5f); }
        for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) { b += px[y * 128 + x]; bx += (float)px[y * 128 + x] * x; by += (float)px[y * 128 + x] * y; }
        if (a <= 0 || b <= 0) return false;
        dx = (int)floorf(ax / a - bx / b + 0.5f); dy = (int)floorf(ay / a - by / b + 0.5f);
    }
    auto shrink = [&](int k, Img& o) {
        int N = 16 * k, d = 8 / k; o.assign(N * N, 0);
        for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
            int X = x + dx, Y = y + dy; if (X >= 0 && X < 128 && Y >= 0 && Y < 128) o[Y / d * N + X / d] += px[y * 128 + x] / (255.0f * d * d);
        }
    };
    Img t; shrink(1, t); float e = 0, w = 0;
    for (int j = 0; j < 256; j++) { e += (t[j] - s[j]) * (t[j] - s[j]); w += s[j] * s[j]; }
    if (w <= 0 || e > 0.8f * w) { Log("letter %u differs from the stored one (%.2f), traced instead", ch, w > 0 ? e / w : 0); return false; }
    shrink(k, out);
    return true;
}

// ------------------------------------------- accented and Japanese characters
// Two open fonts travel inside the DLL. Each character is drawn large and then
// placed exactly where the game's own 16x16 drawing has its ink.
struct Big { std::vector<uint8_t> px; int w = 0, h = 0, pitch = 0, ox = 0, oy = 0; };   // ox/oy: ink origin, y up
static const int BIGPX = 240;
static HFONT g_emb[2];
static bool EmbInit() {
    static int state = 0;
    if (state) return state > 0;
    state = -1;
    if (!g_dc) g_dc = CreateCompatibleDC(0);
    for (int i = 0; i < 2 && g_dc; i++) {
        HRSRC h = FindResourceA(g_self, MAKEINTRESOURCEA(101 + i), (LPCSTR)RT_RCDATA); DWORD n = 0;
        void* p = h ? LockResource(LoadResource(g_self, h)) : 0;
        if (!p || !AddFontMemResourceEx(p, SizeofResource(g_self, h), 0, &n) || !n) { Log("built-in font %d could not be loaded", i); return false; }
        const wchar_t* name = i ? L"PSUHD Letters B" : L"PSUHD Letters A";
        g_emb[i] = CreateFontW(-BIGPX, 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, 0, ANTIALIASED_QUALITY, 0, name);
        wchar_t got[64] = L""; HGDIOBJ o = SelectObject(g_dc, g_emb[i]); GetTextFaceW(g_dc, 64, got); SelectObject(g_dc, o);
        if (_wcsicmp(got, name)) { Log("built-in font %d: Windows chose \"%ls\" instead", i, got); return false; }
    }
    state = 1; Log("built-in fonts for accented and Japanese characters ready");
    return true;
}
static bool GetBig(unsigned ch, Big& b) {
    if (!EmbInit()) return false;
    for (int i = 0; i < 2; i++) {
        HGDIOBJ o = SelectObject(g_dc, g_emb[i]);
        GLYPHMETRICS gm; MAT2 m = {{0, 1}, {0, 0}, {0, 0}, {0, 1}}; bool ok = false;
        if (HasGlyph(ch)) {
            DWORD n = GetGlyphOutlineW(g_dc, ch, GGO_GRAY8_BITMAP, &gm, 0, 0, &m);
            if (n != GDI_ERROR && n) {
                b.px.resize(n);
                if (GetGlyphOutlineW(g_dc, ch, GGO_GRAY8_BITMAP, &gm, n, b.px.data(), &m) != GDI_ERROR) {
                    b.w = gm.gmBlackBoxX; b.h = gm.gmBlackBoxY; b.pitch = (b.w + 3) & ~3; b.ox = gm.gmptGlyphOrigin.x; b.oy = gm.gmptGlyphOrigin.y;
                    ok = b.w > 0 && b.h > 0 && n >= (DWORD)(b.pitch * b.h);
                }
            }
        }
        SelectObject(g_dc, o);
        if (ok) return true;
    }
    return false;
}
static bool IsCjk(unsigned ch) { return ch >= 0x3041; }
// Natural size and height of the game's Japanese characters, from common ones.
static bool CjkMetrics(float& sx, float& sy, float& base) {
    static int state = 0; static float a, b, c;
    if (!state) {
        state = -1; std::vector<float> vx, vy, vb;
        for (const wchar_t* p = L"\u56fd\u65e5\u672c\u4e2d\u7530\u9593\u56de\u76ee\u8a9e\u7d4c\u9a13\u5834\u6642\u51fa\u5165\u98df\u524d\u5f8c\u6b66\u5668"; *p; p++) {
            int i = FindChar(*p); Big g; if (i < 0) continue;
            Box k = Ink(Decode(*g_bitmaps + i * 64, 16), 16);
            if (!k.ok || !GetBig(*p, g)) continue;
            vx.push_back((k.r - k.l) / g.w); vy.push_back((k.b - k.t) / g.h); 
            vb.push_back((k.t + k.b) / 2 + (g.oy - g.h / 2.0f) * vy.back());
        }
        if (vx.size() >= 4) { a = Median(vx); b = Median(vy); c = Median(vb); state = 1; Log("Japanese size: %.2f x %.2f, baseline %.2f (%u samples)", a * BIGPX, b * BIGPX, c, (unsigned)vx.size()); }
    }
    sx = a; sy = b; base = c; return state > 0;
}
// How much thicker the game's strokes are than the built-in font's, in pixels.
static float CjkBold(bool kana) {
    static float v[2] = {-1, -1};
    if (v[kana] >= 0) return v[kana];
    float sx, sy, base; std::vector<float> q; v[kana] = 0;
    if (!CjkMetrics(sx, sy, base)) return 0;
    for (const wchar_t* p = kana ? L"\u3042\u3044\u304a\u304b\u304d\u3053\u3057\u305f\u306b\u306e\u306f\u307e\u30a2\u30a4\u30ab\u30b9\u30c8\u30eb\u30ec\u30f3" : L"\u56fd\u65e5\u672c\u4e2d\u7530\u9593\u76ee\u7d4c\u9a13\u5834\u6642\u51fa\u98df\u524d\u6b66\u5668"; *p; p++) {
        int i = FindChar(*p); Big g; if (i < 0 || !GetBig(*p, g)) continue;
        Img s = Decode(*g_bitmaps + i * 64, 16); Box k = Ink(s, 16); float a = 0, b = 0; for (float x : s) a += x;
        for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) b += g.px[y * g.pitch + x] / 64.0f;
        b *= (k.r - k.l) / g.w * (k.b - k.t) / g.h; if (b > 0) q.push_back(a / b);
    }
    if (q.size() >= 4) v[kana] = std::min(0.35f, std::max(0.f, (kana ? 1.1f : 1.0f) * (Median(q) - 1)));
    Log("%s strokes: +%.2f px", kana ? "kana" : "kanji", v[kana]);
    return v[kana];
}
static float Differ(const Img& t, const Img& s) {        // tolerant of half-pixel shifts
    auto at = [](const Img& i, int x, int y) { return x < 0 || y < 0 || x > 15 || y > 15 ? 0.f : i[y * 16 + x]; };
    auto blur = [&](const Img& i, int x, int y) { return (4 * at(i, x, y) + 2 * (at(i, x - 1, y) + at(i, x + 1, y) + at(i, x, y - 1) + at(i, x, y + 1)) + at(i, x - 1, y - 1) + at(i, x + 1, y - 1) + at(i, x - 1, y + 1) + at(i, x + 1, y + 1)) / 16; };
    float e = 0, w = 0;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) { float p = blur(t, x, y), q = blur(s, x, y); e += (p - q) * (p - q); w += q * q; }
    return w > 0 ? e / w : 9;
}
static bool FitGlyph(unsigned ch, const Img& s, int k, Img& out) {
    if (ch < 0xa1 || (ch >= 0xd800 && ch < 0xf900)) return false;
    Box b = Ink(s, 16); Big g;
    if (!b.ok || !GetBig(ch, g)) return false;
    float l = b.l, t = b.t, r_ = b.r, bt = b.b, bold = 0, boldy = 0;
    if (IsCjk(ch)) {
        float sx, sy, base;
        if (CjkMetrics(sx, sy, base)) {
            float w = g.w * sx, h = g.h * sy, cx = (l + r_) / 2, top = base - g.oy * sy;
            if (fabsf(w - (r_ - l)) < 0.9f) { l = cx - w / 2; r_ = cx + w / 2; }
            if (fabsf(top - t) < 0.8f && fabsf(top + h - bt) < 0.8f) { t = top; bt = top + h; }
        }
        if (ch < 0xff00) boldy = bold = CjkBold(ch < 0x3100);
        l += bold / 2; r_ -= bold / 2; t += bold / 2; bt -= bold / 2;
    } else if (ch < 0x250) {                             // accented: same baseline and stem width as the plain letters
        const float sy = 0.0170f * 1000 / BIGPX; float top = 14 - g.oy * sy, bot = top + g.h * sy;
        if (fabsf(bot - bt) < 0.8f) bt = bot;
        if (fabsf(top - t) < 0.5f) t = top;
        if (iswalpha((wchar_t)ch) && r_ - l > 2.5f) bold = std::min(0.6f, std::max(0.f, 1.66f - 0.092f * BIGPX * (r_ - l) / g.w));
        l += bold / 2; r_ -= bold / 2;
    }
    l = std::max(0.f, l); t = std::max(0.f, t); r_ = std::min(16.f, r_); bt = std::min(16.f, bt);
    if (r_ - l < 0.5f || bt - t < 0.5f) return false;
    // Exact area resampling through a summed table.
    const int M = 128; std::vector<double> sum((g.w + 1) * (g.h + 1));
    for (int y = 0; y < g.h; y++) { double row = 0; for (int x = 0; x < g.w; x++) { row += std::min(64, (int)g.px[y * g.pitch + x]) / 64.0; sum[(y + 1) * (g.w + 1) + x + 1] = sum[y * (g.w + 1) + x + 1] + row; } }
    auto S = [&](float x, float y) {
        x = std::min((float)g.w, std::max(0.f, x)); y = std::min((float)g.h, std::max(0.f, y));
        int i = std::min(g.w - 1, (int)x), j = std::min(g.h - 1, (int)y); double fx = x - i, fy = y - j; const double* p = &sum[j * (g.w + 1) + i];
        return (p[0] * (1 - fx) + p[1] * fx) * (1 - fy) + (p[g.w + 1] * (1 - fx) + p[g.w + 2] * fx) * fy;
    };
    const float ux = g.w / ((r_ - l) * 8), uy = g.h / ((bt - t) * 8);
    Img hi(M * M);
    for (int y = 0; y < M; y++) for (int x = 0; x < M; x++) {
        float x0 = (x - l * 8) * ux, x1 = x0 + ux, y0 = (y - t * 8) * uy, y1 = y0 + uy;
        if (x1 <= 0 || y1 <= 0 || x0 >= g.w || y0 >= g.h) continue;
        hi[y * M + x] = (float)((S(x1, y1) - S(x0, y1) - S(x1, y0) + S(x0, y0)) / (ux * uy));
    }
    if (bold > 0.03f) {                                  // widen upright strokes by a fraction of a pixel
        float d = bold * 8; Img o(M * M);
        for (int y = 0; y < M; y++) for (int x = 0; x < M; x++) {
            float v = 0;
            for (int i = -(int)(d / 2 + 1); i <= (int)(d / 2 + 1); i++) if (x + i >= 0 && x + i < M) v = std::max(v, hi[y * M + x + i] - std::max(0.f, (float)abs(i) - d / 2));
            o[y * M + x] = v;
        }
        hi.swap(o);
    }
    if (boldy > 0.03f) {
        float d = boldy * 8; Img o(M * M);
        for (int y = 0; y < M; y++) for (int x = 0; x < M; x++) {
            float v = 0;
            for (int i = -(int)(d / 2 + 1); i <= (int)(d / 2 + 1); i++) if (y + i >= 0 && y + i < M) v = std::max(v, hi[(y + i) * M + x] - std::max(0.f, (float)abs(i) - d / 2));
            o[y * M + x] = v;
        }
        hi.swap(o);
    }
    auto shrink = [&](int k, Img& o) { int N = 16 * k, d = 8 / k; o.assign(N * N, 0); for (int y = 0; y < M; y++) for (int x = 0; x < M; x++) o[y / d * N + x / d] += hi[y * M + x] / (d * d); };
    Img low; shrink(1, low); float e = Differ(low, s);
    if (e > 0.30f) { static int n; if (n++ < 40) Log("U+%04X looks different (%.2f), traced instead", ch, e); return false; }
    shrink(k, out); return true;
}
static bool SharpGlyph(unsigned ch, const Img& s, int k, Img& out) { return ch < 0x7f ? CleanGlyph(ch, s, k, out) : FitGlyph(ch, s, k, out); }

// Saves the game's own letters as a picture, so the typeface can be identified
// and the upscale checked. Left: original pixels. Right: what the mod draws.
static void SaveSheet() {
    static const wchar_t T[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?&@#%()[]+-=/*.,:;'\"   "
        L"\u00c0\u00c4\u00c9\u00ca\u00d1\u00d6\u00dc\u00c7\u00e0\u00e1\u00e2\u00e4\u00e9\u00e8\u00ea\u00eb\u00ed\u00ef\u00f1\u00f3\u00f4\u00f6\u00fa\u00fc\u00e7\u00df\u00e6\u0153\u00bf\u00a1\u2605\u25a0"
        L"\u3042\u3044\u3046\u3048\u304a\u304b\u304d\u3063\u306e\u306f\u3076\u307d\u30a2\u30a4\u30a6\u30a8\u30aa\u30ab\u30c3\u30d5\u30d7\u30ec\u30f3\u30fc"
        L"\u56fd\u65e5\u672c\u4e2d\u6b66\u5668\u9632\u5177\u7d4c\u9a13\u5024\u4f1a\u8a71\u6212\u8b77\u8eca";
    const int cols = 8, cell = 68, n = sizeof T / sizeof *T - 1, rows = (n + cols - 1) / cols, W = cols * cell * 2, H = rows * cell;
    std::vector<uint8_t> px(W * H, 0);
    for (int i = 0; i < n; i++) {
        if (T[i] == L' ') continue;
        int id = FindChar(T[i]); if (id < 0) continue;
        Img s = Decode(*g_bitmaps + id * 64, 16), o;
        if (cfg.trace || !SharpGlyph(T[i], s, 4, o)) o = NetGlyph(s, 4);
        int X = i % cols * cell + 2, Y = (rows - 1 - i / cols) * cell + 2;      // BMP rows run bottom-up
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
            px[(Y + 63 - y) * W + X + x] = (uint8_t)(s[y / 4 * 16 + x / 4] * 255 + 0.5f);
            px[(Y + 63 - y) * W + X + x + W / 2] = (uint8_t)(o[y * 64 + x] * 255 + 0.5f);
        }
    }
    wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\psufont_letters.bin", g_dir); p[MAX_PATH - 1] = 0;
    if (FILE* q = _wfopen(p, L"wb")) {                   // the game's small letter pictures, for checking the fit
        fwrite("PSUL", 1, 4, q); fwrite(g_count, 4, 1, q); fwrite(*g_table, 3, *g_count, q); fwrite(*g_bitmaps, 64, *g_count, q); fclose(q);
    }
    _snwprintf(p, MAX_PATH, L"%ls\\psufont_sheet.bmp", g_dir); p[MAX_PATH - 1] = 0;
    FILE* f = _wfopen(p, L"wb"); if (!f) { Log("could not save psufont_sheet.bmp"); return; }
    BITMAPFILEHEADER fh = {}; BITMAPINFOHEADER ih = {};
    fh.bfType = 0x4d42; fh.bfOffBits = sizeof fh + sizeof ih + 1024; fh.bfSize = fh.bfOffBits + W * H;
    ih.biSize = sizeof ih; ih.biWidth = W; ih.biHeight = H; ih.biPlanes = 1; ih.biBitCount = 8;
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    for (int i = 0; i < 256; i++) { uint8_t c[4] = {(uint8_t)i, (uint8_t)i, (uint8_t)i, 0}; fwrite(c, 4, 1, f); }
    fwrite(px.data(), 1, px.size(), f); fclose(f);
    Log("saved psufont_sheet.bmp (%d characters in the game's font)", *g_count);
}

// ------------------------------------------------------- the replaced blitter
struct Page { IDirect3DTexture9* tex; int k, pitch; };
static std::map<uint8_t*, Page> g_pages;   // key: the game's texture record
static std::map<uint32_t, std::vector<uint8_t>> g_cache;

static Page& GetPage(uint8_t* self, int page, uint8_t* rec) {
    Page& P = g_pages[rec];
    IDirect3DTexture9*& slot = *(IDirect3DTexture9**)(rec + 0x20);
    void*& bits = *(void**)(self + 0x128 + page * 4);
    if (P.tex == slot && P.tex) return P;
    P = {slot, 1, 256 * 4};
    D3DSURFACE_DESC d;
    if (!slot || FAILED(slot->GetLevelDesc(0, &d)) || d.Width != 256 || d.Height != 256 ||
        d.Format != D3DFMT_A8R8G8B8) { Log("page %d: unexpected texture, left alone", page); return P; }
    IDirect3DDevice9* dev = 0;
    if (FAILED(slot->GetDevice(&dev))) return P;
    int k = cfg.scale;
    if (!k) {
        D3DVIEWPORT9 v = {}; dev->GetViewport(&v);
        IDirect3DSwapChain9* sc = 0; D3DPRESENT_PARAMETERS pp = {};
        if (SUCCEEDED(dev->GetSwapChain(0, &sc))) { sc->GetPresentParameters(&pp); sc->Release(); }
        UINT h = pp.BackBufferHeight ? pp.BackBufferHeight : v.Height;
        k = h && h <= 768 ? 2 : 4;
    }
    D3DCAPS9 caps;
    if (SUCCEEDED(dev->GetDeviceCaps(&caps)))
        while (k > 1 && (256u * k > caps.MaxTextureWidth || 256u * k > caps.MaxTextureHeight)) k /= 2;
    IDirect3DTexture9* big = 0; D3DLOCKED_RECT r;
    if (k > 1 && SUCCEEDED(dev->CreateTexture(256 * k, 256 * k, 1, d.Usage, d.Format, d.Pool, &big, 0))) {
        if (SUCCEEDED(big->LockRect(0, &r, 0, 0))) {
            // Carry over anything the game had already cached.
            for (int y = 0; y < 256 * k; y++) {
                uint32_t* o = (uint32_t*)((uint8_t*)r.pBits + y * r.Pitch);
                const uint32_t* i = (const uint32_t*)bits + y / k * 256;
                for (int x = 0; x < 256 * k; x++) o[x] = bits ? i[x / k] : 0x00ffffff;
            }
            slot->UnlockRect(0);
            slot->Release();
            slot = big; bits = r.pBits;        // the game unlocks/releases ours from here on
            P = {big, k, r.Pitch};
            *(uint16_t*)(rec + 0x4c) = 1;      // minify: linear
            *(uint16_t*)(rec + 0x4e) = 1;      // magnify: linear
            Log("page %d: 256x256 -> %dx%d", page, 256 * k, 256 * k);
        } else big->Release();
    } else if (k > 1) Log("page %d: could not create the larger texture", page);
    dev->Release();
    return P;
}

extern "C" void __stdcall DrawGlyph(int page, uint8_t* self, const uint8_t* src, int x, int y, int w, int size) {
    if (page < 0 || page >= *(int*)(self + 4) || !src || (size != 16 && size != 12)) return;
    if (!*(void**)(self + 0x128 + page * 4) || !*(uint8_t**)(self + 0xc)) return;
    if (x < 0 || y < 0 || x + 16 > 256 || y + size > 256) return;
    uint8_t* rec = *(uint8_t**)(*(uint8_t**)(self + 0xc) + 4) + page * 0x60;
    Page& P = GetPage(self, page, rec);
    uint8_t* bits = *(uint8_t**)(self + 0x128 + page * 4);
    const int k = P.k, N = size * k;

    unsigned ch = 0; int idx = -1;
    if (size == 16 && *g_bitmaps && src >= *g_bitmaps) {
        idx = (int)(src - *g_bitmaps) / 64;
        if (idx < *g_count && *g_table) ch = (*g_table)[idx * 3] << 8 | (*g_table)[idx * 3 + 1]; else idx = -1;
    }
    static bool sheet = false;
    if (!sheet && idx >= 0) { sheet = true; if (cfg.dump) SaveSheet(); }
    std::vector<uint8_t> tmp, *a = &tmp;
    uint32_t key = (uint32_t)idx << 4 | k;
    auto hit = idx >= 0 ? g_cache.find(key) : g_cache.end();
    if (hit != g_cache.end()) a = &hit->second;
    else {
        Img s = Decode(src, size), o;
        if (cfg.smooth && !cfg.trace && k > 1 && idx >= 0 && size == 16 && SharpGlyph(ch, s, k, o)) {}
        else if (cfg.smooth || k == 1 || idx < 0 || !FontGlyph(ch, s, w, k, o)) o = size == 16 && k > 1 ? NetGlyph(s, k) : SmoothGlyph(s, size, k);
        tmp.resize(N * N);
        for (int i = 0; i < N * N; i++) tmp[i] = (uint8_t)(std::min(1.0f, std::max(0.0f, o[i])) * 255 + 0.5f);
        if (idx >= 0) { if (g_cache.size() > 2048) g_cache.clear(); a = &(g_cache[key] = tmp); }
    }
    // Paint the glyph and blank the rest of its 20x20 cell.
    const int cw = std::min(20, 256 - x) * k, chh = std::min(20, 256 - y) * k;
    for (int j = 0; j < chh; j++) {
        uint32_t* o = (uint32_t*)(bits + (y * k + j) * P.pitch) + x * k;
        for (int i = 0; i < cw; i++)
            o[i] = (i < N && j < N ? (uint32_t)(*a)[j * N + i] << 24 : 0) | 0x00ffffff;
    }
}

// Original: page in EAX, six stack arguments, callee cleans up. The caller keeps
// values on the x87 stack across the call, so FPU/SSE state is preserved.
extern "C" __attribute__((naked)) void Thunk() {
    __asm__ volatile(
        ".intel_syntax noprefix\n"
        "push ebp\n mov ebp, esp\n sub esp, 528\n and esp, -16\n"
        "fxsave [esp]\n fninit\n mov edx, esp\n push ebx\n mov ebx, edx\n"
        "sub esp, 12\n"
        "push [ebp+28]\n push [ebp+24]\n push [ebp+20]\n push [ebp+16]\n push [ebp+12]\n push [ebp+8]\n push eax\n"
        "call _DrawGlyph@28\n"
        "add esp, 12\n fxrstor [ebx]\n pop ebx\n"
        "mov esp, ebp\n pop ebp\n ret 24\n"
        ".att_syntax prefix\n");
}

// ----------------------------------------------------------------- hooking
static const char* SIG_BLIT  = "83 EC 10 53 8B 5C 24 28 55 8B 6C 24 30 43 83 FB 10 57 8B 7C 24 20 89 5C 24 30 7E 09 BB 10 00 00 00 "
                               "89 5C 24 30 3B 47 04 0F 8D ?? ?? ?? ?? 8B 84 87 28 01 00 00 33 C9 3B C1";
static const char* SIG_TABLE = "83 EC 08 55 8B 2D ?? ?? ?? ?? 56 8B 35 ?? ?? ?? ?? 57 33 C0 33 FF 3B E8 75 16";
static const char* SIG_BITS  = "8B 0D ?? ?? ?? ?? 75 05 C1 E0 06 EB 06 8D 04 80 C1 E0 04 03 C1";

static uint8_t* Scan(uint8_t* base, const char* sig, int& hits) {
    std::vector<int> pat;
    for (const char* p = sig; *p;) {
        if (*p == ' ') { p++; continue; }
        if (*p == '?') { pat.push_back(-1); p += 2; continue; }
        pat.push_back((int)strtoul(p, (char**)&p, 16));
    }
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    uint8_t *p = base, *end = base + nt->OptionalHeader.SizeOfImage, *found = 0; hits = 0;
    MEMORY_BASIC_INFORMATION mi;
    while (p < end && VirtualQuery(p, &mi, sizeof mi)) {
        uint8_t* e = std::min(end, (uint8_t*)mi.BaseAddress + mi.RegionSize);
        bool ok = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));   // packed clients mark their code as plain data, so look everywhere
        if (ok) for (; p + pat.size() <= e; p++) {
            size_t i = 0; while (i < pat.size() && (pat[i] < 0 || p[i] == pat[i])) i++;
            if (i == pat.size()) { found = p; hits++; }
        }
        p = e;
    }
    return hits == 1 ? found : 0;
}
static LONG g_done;
static bool Install(void* module) {
    static CRITICAL_SECTION cs; static LONG init;
    if (!InterlockedExchange(&init, 1)) InitializeCriticalSection(&cs);
    if (g_done) return true;
    if (!TryEnterCriticalSection(&cs)) return false;
    int a, b, c; uint8_t* base = (uint8_t*)module;
    uint8_t *f = Scan(base, SIG_BLIT, a), *t = Scan(base, SIG_TABLE, b), *g = Scan(base, SIG_BITS, c);
    if (f && t && g && !g_done) {
        g_table = *(const uint8_t* const**)(t + 6);
        g_count = *(const int**)(t + 13);
        g_bitmaps = *(const uint8_t* const**)(g + 2);
        DWORD old;
        if (VirtualProtect(f, 5, PAGE_EXECUTE_READWRITE, &old)) {
            int32_t rel = (int32_t)((uint8_t*)Thunk - (f + 5));
            f[0] = 0xe9; memcpy(f + 1, &rel, 4);
            VirtualProtect(f, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), f, 5);
            g_done = 1;
            Log("hooked glyph blitter at %p (mode: %s)", f, cfg.smooth ? "upscale" : "font");
        }
    }
    LeaveCriticalSection(&cs);
    if (!g_done) { static int last = -1; int now = a * 100 + b * 10 + c; if (now != last) Log("font code not matched yet (%d/%d/%d)", a, b, c); last = now; }
    return g_done != 0;
}
extern "C" __declspec(dllexport) BOOL WINAPI PSUFont_Attach(void* module) { return Install(module); }

static DWORD WINAPI Retry(void*) {         // only needed when the exe unpacks itself
    for (int i = 0; i < 6000 && !Install(GetModuleHandleW(0)); i++) Sleep(50);
    if (!g_done) Log("gave up: this client's font code is different; nothing was changed");
    return 0;
}

#ifndef PSUFONT_ASI
// ------------------------------------------------------------- DLL stand-in
// Built as version.dll by default (PSUFONT_SNMP: snmpapi.dll, PSUFONT_ASI: no
// stand-in at all). Every export jumps straight to Windows' own copy.
#ifndef PSUFONT_SNMP
#define PROXY_NAME "version.dll"
#define PROXY_EXPORTS(X) \
    X(0, GetFileVersionInfoA) \
    X(1, GetFileVersionInfoByHandle) \
    X(2, GetFileVersionInfoExA) \
    X(3, GetFileVersionInfoExW) \
    X(4, GetFileVersionInfoSizeA) \
    X(5, GetFileVersionInfoSizeExA) \
    X(6, GetFileVersionInfoSizeExW) \
    X(7, GetFileVersionInfoSizeW) \
    X(8, GetFileVersionInfoW) \
    X(9, VerFindFileA) \
    X(10, VerFindFileW) \
    X(11, VerInstallFileA) \
    X(12, VerInstallFileW) \
    X(13, VerLanguageNameA) \
    X(14, VerLanguageNameW) \
    X(15, VerQueryValueA) \
    X(16, VerQueryValueW)
#else
#define PROXY_NAME "snmpapi.dll"
// The game (and Windows' inetmib1.dll, which it uses to read the network
// adapter) needs the real snmpapi.dll. Every export jumps straight to it.
#define PROXY_EXPORTS(X) \
    X(0, SnmpSvcAddrIsIpx) \
    X(1, SnmpSvcAddrToSocket) \
    X(2, SnmpSvcBufRevAndCpy) \
    X(3, SnmpSvcBufRevInPlace) \
    X(4, SnmpSvcDecodeMessage) \
    X(5, SnmpSvcEncodeMessage) \
    X(6, SnmpSvcGenerateAuthFailTrap) \
    X(7, SnmpSvcGenerateColdStartTrap) \
    X(8, SnmpSvcGenerateLinkDownTrap) \
    X(9, SnmpSvcGenerateLinkUpTrap) \
    X(10, SnmpSvcGenerateTrap) \
    X(11, SnmpSvcGenerateWarmStartTrap) \
    X(12, SnmpSvcGetEnterpriseOID) \
    X(13, SnmpSvcGetUptime) \
    X(14, SnmpSvcInitUptime) \
    X(15, SnmpSvcReleaseMessage) \
    X(16, SnmpSvcReportEvent) \
    X(17, SnmpSvcSetLogLevel) \
    X(18, SnmpSvcSetLogType) \
    X(19, SnmpUtilAnsiToUnicode) \
    X(20, SnmpUtilAsnAnyCpy) \
    X(21, SnmpUtilAsnAnyFree) \
    X(22, SnmpUtilDbgPrint) \
    X(23, SnmpUtilIdsToA) \
    X(24, SnmpUtilMemAlloc) \
    X(25, SnmpUtilMemFree) \
    X(26, SnmpUtilMemReAlloc) \
    X(27, SnmpUtilOctetsCmp) \
    X(28, SnmpUtilOctetsCpy) \
    X(29, SnmpUtilOctetsFree) \
    X(30, SnmpUtilOctetsNCmp) \
    X(31, SnmpUtilOidAppend) \
    X(32, SnmpUtilOidCmp) \
    X(33, SnmpUtilOidCpy) \
    X(34, SnmpUtilOidFree) \
    X(35, SnmpUtilOidNCmp) \
    X(36, SnmpUtilOidToA) \
    X(37, SnmpUtilPrintAsnAny) \
    X(38, SnmpUtilPrintOid) \
    X(39, SnmpUtilStrlenW) \
    X(40, SnmpUtilUnicodeToAnsi) \
    X(41, SnmpUtilVarBindCpy) \
    X(42, SnmpUtilVarBindFree) \
    X(43, SnmpUtilVarBindListCpy) \
    X(44, SnmpUtilVarBindListFree) \
    X(45, SnmpSvcGetUptimeFromTime) \
    X(46, SnmpTfxClose) \
    X(47, SnmpTfxOpen) \
    X(48, SnmpTfxQuery) \
    X(49, SnmpUtilUTF8ToUnicode) \
    X(50, SnmpUtilUnicodeToUTF8)
#endif
#define X(i, n) #n,
static const char* const g_names[] = { PROXY_EXPORTS(X) };
#undef X
extern "C" { void* g_real[sizeof g_names / sizeof *g_names]; }
extern "C" void __stdcall ResolveExport(int i) {
    static HMODULE h;
    if (!h) {
        wchar_t p[MAX_PATH]; UINT l = GetSystemDirectoryW(p, MAX_PATH - 16); p[l] = 0;
        { char t[] = "\\" PROXY_NAME; size_t e = wcslen(p); for (char* c = t; *c; c++) p[e++] = *c; p[e] = 0; }; h = LoadLibraryW(p);
    }
    g_real[i] = h ? (void*)GetProcAddress(h, g_names[i]) : 0;
    if (!g_real[i]) {
        Log("Windows' own " PROXY_NAME " has no %s", g_names[i]);
        MessageBoxA(0, "Windows' own " PROXY_NAME " could not be used. Remove this mod's " PROXY_NAME " from the game folder.", "PSU HD Font", MB_ICONERROR);
        ExitProcess(1);
    }
}
#define X(i, n) extern "C" __attribute__((naked)) void P_##n() { __asm__ volatile( \
    "cmpl $0, _g_real+4*" #i "\n jne 1f\n pushal\n pushl $" #i "\n call _ResolveExport@4\n popal\n 1: jmp *_g_real+4*" #i "\n"); }
PROXY_EXPORTS(X)
#undef X

#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    g_self = h; DisableThreadLibraryCalls(h);
    GetModuleFileNameW(h, g_dir, MAX_PATH); if (wchar_t* s = wcsrchr(g_dir, L'\\')) *s = 0;
    wchar_t lp[MAX_PATH]; _snwprintf(lp, MAX_PATH, L"%ls\\psufont.log", g_dir); lp[MAX_PATH - 1] = 0;
    g_log = _wfopen(lp, L"w");
    LoadConfig();
    #ifdef PSUFONT_ASI
    Log("PSU HD Font Upscaler 1.4 (PSUHDFont.asi)");
#else
    Log("PSU HD Font Upscaler 1.4 (" PROXY_NAME ")");
#endif
    { wchar_t e[MAX_PATH]; GetModuleFileNameW(0, e, MAX_PATH); e[MAX_PATH - 1] = 0; wchar_t* n = wcsrchr(e, L'\\'); uint8_t* b = (uint8_t*)GetModuleHandleW(0);
      IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
      Log("game: %ls, build %08lx, size %08lx", n ? n + 1 : e, nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage); }
    if (!cfg.enabled) { Log("disabled in psufont.ini"); return TRUE; }
    if (!Install(GetModuleHandleW(0))) CloseHandle(CreateThread(0, 0, Retry, 0, 0, 0));
    return TRUE;
}
