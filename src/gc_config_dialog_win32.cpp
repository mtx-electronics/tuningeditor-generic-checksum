// SPDX-License-Identifier: 0BSD
//
// gc_config_dialog_win32.cpp - the optional te_plugin_configure export.
//
// Windows-only (guarded by _WIN32, gated in CMakeLists.txt). Draws a native
// modal dialog parented to the host window. Per the ABI contract it does NOT
// create a Qt or second QApplication - it is pure Win32.
//
// This is a STRUCTURED editor: a profile picker, match/mapping fields, a table
// of checksum definitions, and a definition editor with dropdowns for the
// algorithm/verify/correct enums. It edits an in-memory gc::Config and uses the
// already-tested gc::loadConfig / gc::saveConfig for all JSON, so the GUI code
// never reimplements serialization. An "Edit JSON..." button opens a raw text
// editor on the same model for advanced cases (multi-region, multi-magic, extra
// mapping segments) that the structured form intentionally keeps simple.

#if defined(_WIN32)

#include "te_plugin.h"
#include "gc_config.h"
#include "gc_configpath.h"
#include "gc_algorithms.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <utility>
#include <cstdio>
#include <cwchar>
#include <cstdlib>

using namespace gc;

namespace {

// ============================================================================
//  Generic helpers (UTF-8, files, controls)
// ============================================================================
std::wstring toW(const std::string &s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
std::string fromW(const std::wstring &w)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::string readAll(const std::string &p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return "";
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}
bool writeAll(const std::string &p, const std::string &s)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << s; return (bool)f;
}
std::string toCRLF(const std::string &s)
{
    std::string o; o.reserve(s.size() + s.size()/16);
    for (char c : s) { if (c == '\n') o += "\r\n"; else if (c != '\r') o.push_back(c); }
    return o;
}
std::string toLF(const std::string &s)
{
    std::string o; o.reserve(s.size());
    for (char c : s) if (c != '\r') o.push_back(c);
    return o;
}

// --- control accessors -------------------------------------------------------
std::wstring getW(HWND h)
{
    int n = GetWindowTextLengthW(h);
    std::wstring w((size_t)n + 1, L'\0');
    GetWindowTextW(h, w.data(), n + 1);
    w.resize((size_t)n);
    return w;
}
void setW(HWND h, const std::wstring &s) { SetWindowTextW(h, s.c_str()); }
std::string  getU8(HWND h) { return fromW(getW(h)); }

std::wstring hexW(uint64_t v) { wchar_t b[24]; swprintf(b, 24, L"0x%llX", (unsigned long long)v); return b; }
uint64_t     getU64(HWND h)   { std::wstring s = getW(h); return s.empty() ? 0 : (uint64_t)wcstoull(s.c_str(), nullptr, 0); }

void cbAdd(HWND c, const wchar_t *s) { SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s); }
void cbSel(HWND c, int i)            { SendMessageW(c, CB_SETCURSEL, (WPARAM)i, 0); }
int  cbCur(HWND c)                   { return (int)SendMessageW(c, CB_GETCURSEL, 0, 0); }

void chkSet(HWND h, bool v) { SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0); }
bool chkGet(HWND h)         { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

// --- magic byte hex <-> bytes ------------------------------------------------
std::wstring bytesToHexW(const std::vector<uint8_t> &b)
{
    std::wstring s; wchar_t t[3];
    for (uint8_t x : b) { swprintf(t, 3, L"%02X", x); s += t; }
    return s;
}
int hexNib(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}
std::vector<uint8_t> hexToBytes(const std::wstring &s)
{
    std::vector<uint8_t> o; int hi = -1;
    for (wchar_t c : s) {
        int v = hexNib(c);
        if (v < 0) continue;          // skip spaces / separators
        if (hi < 0) hi = v;
        else { o.push_back((uint8_t)((hi << 4) | v)); hi = -1; }
    }
    return o;
}

// --- ListView helpers --------------------------------------------------------
void lvCol(HWND lv, int i, const wchar_t *t, int w)
{
    LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    c.pszText = const_cast<LPWSTR>(t); c.cx = w; c.iSubItem = i;
    SendMessageW(lv, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&c);
}
int lvAddRow(HWND lv, int row, const std::wstring &t)
{
    std::wstring tmp = t;
    LVITEMW it{}; it.mask = LVIF_TEXT; it.iItem = row; it.iSubItem = 0; it.pszText = tmp.data();
    return (int)SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
}
void lvSetCell(HWND lv, int row, int col, const std::wstring &t)
{
    std::wstring tmp = t;
    LVITEMW it{}; it.iSubItem = col; it.pszText = tmp.data();
    SendMessageW(lv, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}
int  lvSelected(HWND lv)        { return (int)SendMessageW(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED); }
void lvClear(HWND lv)           { SendMessageW(lv, LVM_DELETEALLITEMS, 0, 0); }
void lvSelect(HWND lv, int row)
{
    if (row < 0) return;
    LVITEMW it{}; it.mask = LVIF_STATE; it.state = LVIS_SELECTED | LVIS_FOCUSED;
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(lv, LVM_SETITEMSTATE, (WPARAM)row, (LPARAM)&it);
    SendMessageW(lv, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
}

// --- DPI + fonts -------------------------------------------------------------
UINT dpiForWindow(HWND hwnd)
{
    using GetDpiFn = UINT (WINAPI *)(HWND);
    if (HMODULE u = GetModuleHandleW(L"user32.dll"))
        if (auto fn = reinterpret_cast<GetDpiFn>(GetProcAddress(u, "GetDpiForWindow")))
            if (hwnd) { if (UINT d = fn(hwnd)) return d; }
    HDC dc = GetDC(hwnd);
    UINT dpi = 96;
    if (dc) { if (int v = GetDeviceCaps(dc, LOGPIXELSY)) dpi = (UINT)v; ReleaseDC(hwnd, dc); }
    return dpi;
}
HFONT makeUiFont(UINT dpi)
{
    LOGFONTW lf{};
    NONCLIENTMETRICSW ncm{}; ncm.cbSize = sizeof ncm;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0)) lf = ncm.lfMessageFont;
    if (lf.lfFaceName[0] == L'\0') lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    lf.lfHeight = -MulDiv(9, (int)dpi, 72);
    lf.lfWidth  = 0;
    return CreateFontIndirectW(&lf);
}
HFONT makeMonoFont(UINT dpi)
{
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(10, (int)dpi, 72);
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    lstrcpynW(lf.lfFaceName, L"Consolas", LF_FACESIZE);
    return CreateFontIndirectW(&lf);
}
BOOL CALLBACK setFontCb(HWND c, LPARAM f) { SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE); return TRUE; }
void applyFont(HWND parent, HFONT f)      { EnumChildWindows(parent, setFontCb, (LPARAM)f); }

HINSTANCE thisModule()
{
    HMODULE h = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&thisModule), &h);
    return reinterpret_cast<HINSTANCE>(h);
}
void msg(HWND o, const std::wstring &t, const std::wstring &title, UINT f)
{
    MessageBoxW(o, t.c_str(), title.c_str(), f);
}

// Enable common-controls v6 for this plugin's own windows regardless of whether
// the HOST .exe declares the dependency in its manifest. Without v6 active in
// the process, EM_SETCUEBANNER is ignored and the v5 tooltip control rejects our
// tools, so neither cue banners nor tooltips appear. We build a private
// activation context from a temporary manifest and keep it active (on this
// thread) for the whole dialog session, which also themes the controls.
struct ComctlV6Scope {
    HANDLE    ctx    = INVALID_HANDLE_VALUE;
    ULONG_PTR cookie = 0;
    bool      active = false;

    ComctlV6Scope()
    {
        wchar_t dir[MAX_PATH] = L"", file[MAX_PATH] = L"";
        if (!GetTempPathW(MAX_PATH, dir)) return;
        if (!GetTempFileNameW(dir, L"gcm", 0, file)) return;
        static const char *kManifest =
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
            "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">\r\n"
            "  <dependency><dependentAssembly>\r\n"
            "    <assemblyIdentity type=\"win32\" name=\"Microsoft.Windows.Common-Controls\"\r\n"
            "      version=\"6.0.0.0\" processorArchitecture=\"*\"\r\n"
            "      publicKeyToken=\"6595b64144ccf1df\" language=\"*\"/>\r\n"
            "  </dependentAssembly></dependency>\r\n"
            "</assembly>\r\n";
        if (!writeAll(fromW(file), kManifest)) { DeleteFileW(file); return; }
        ACTCTXW ac{}; ac.cbSize = sizeof ac; ac.lpSource = file;
        ctx = CreateActCtxW(&ac);
        DeleteFileW(file);                 // the context is parsed into memory by now
        if (ctx != INVALID_HANDLE_VALUE) active = (ActivateActCtx(ctx, &cookie) != FALSE);
    }
    ~ComctlV6Scope()
    {
        if (active) DeactivateActCtx(0, cookie);
        if (ctx != INVALID_HANDLE_VALUE) ReleaseActCtx(ctx);
    }
    ComctlV6Scope(const ComctlV6Scope &) = delete;
    ComctlV6Scope &operator=(const ComctlV6Scope &) = delete;
};

// Enum <-> combo index. Combos are populated in enum order, so the cast is the
// mapping; helpers below just clamp.
int widthToIndex(int w) { return w == 8 ? 0 : (w == 16 ? 1 : 2); }
int indexToWidth(int i) { return i == 0 ? 8 : (i == 1 ? 16 : 32); }

const wchar_t *verifyLabel(VerifyMode v)
{
    return v == VerifyMode::EqualConstant ? L"equals constant"
         : v == VerifyMode::SumToZero     ? L"sums to zero" : L"equals stored";
}
const wchar_t *correctLabel(CorrectMode c)
{
    return c == CorrectMode::CompensationWord ? L"compensation word"
         : c == CorrectMode::CrcSolve         ? L"solve CRC patch" : L"write value";
}

const char *kSample =
    "{\n  \"schemaVersion\": 1,\n  \"profiles\": []\n}\n";

bool validate(const std::string &text, std::string *why)
{
    Config c; std::string err;
    if (loadConfig(text, &c, &err)) return true;
    if (why) *why = err.empty() ? "invalid JSON" : err;
    return false;
}

// ---------------------------------------------------------------------------
//  Inline help for novices: hover tooltips + edit cue banners.
//  Tooltip text uses string literals (static lifetime) so the control may keep
//  the pointer safely. Cue banners require common controls v6 (the host app
//  provides it); without it they simply do nothing.
// ---------------------------------------------------------------------------
HWND makeTooltips(HWND parent, UINT dpi)
{
    HWND tt = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASS, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        parent, nullptr, thisModule(), nullptr);
    if (tt) {
        SendMessageW(tt, TTM_SETMAXTIPWIDTH, 0, (LPARAM)MulDiv(340, (int)dpi, 96));
        SendMessageW(tt, TTM_SETDELAYTIME, TTDT_AUTOPOP, (LPARAM)30000); // keep up 30s
        SendMessageW(tt, TTM_SETDELAYTIME, TTDT_INITIAL, (LPARAM)400);
    }
    return tt;
}
void addTip(HWND tt, HWND ctrl, const wchar_t *text)
{
    if (!tt || !ctrl) return;
    TTTOOLINFOW ti{};
    ti.cbSize   = TTTOOLINFOW_V1_SIZE;   // size through lpszText: accepted by comctl32 v5 and v6
    ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd     = GetParent(ctrl);
    ti.uId      = reinterpret_cast<UINT_PTR>(ctrl);
    ti.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(tt, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}
void cue(HWND edit, const wchar_t *text)
{
    if (edit) SendMessageW(edit, EM_SETCUEBANNER, (WPARAM)TRUE, reinterpret_cast<LPARAM>(text));
}

// ============================================================================
//  Raw JSON editor (the "Edit JSON..." escape hatch + Import/Export)
//  Edits `text` in place; returns true if the user applied a valid document.
// ============================================================================
// Control IDs start above the reserved IDOK(1)/IDCANCEL(2) range so that the
// Esc-key "case IDCANCEL" below never collides with one of these.
enum { RID_EDIT = 1001, RID_APPLY, RID_VALIDATE, RID_IMPORT, RID_EXPORT, RID_CANCEL };

struct RawState { std::string *text; UINT dpi; HFONT ui = nullptr; HFONT mono = nullptr;
                  HWND edit = nullptr; bool applied = false; bool done = false; };

std::wstring editToCRLF(const std::string &s) { return toW(toCRLF(s)); }
std::string  editFromCRLF(HWND e)              { return toLF(fromW(getW(e))); }

LRESULT CALLBACK RawProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp)
{
    RawState *st = reinterpret_cast<RawState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    auto S = [&](int v) { return MulDiv(v, st ? (int)st->dpi : 96, 96); };
    switch (m) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
        st = reinterpret_cast<RawState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        HINSTANCE hi = cs->hInstance;
        st->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
            ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
            0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)RID_EDIT, hi, nullptr);
        auto btn = [&](int id, const wchar_t *t) {
            CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                            0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };
        btn(RID_VALIDATE, L"Validate"); btn(RID_APPLY, L"Apply");
        btn(RID_IMPORT, L"Import..."); btn(RID_EXPORT, L"Export...");
        btn(RID_CANCEL, L"Cancel");
        st->ui = makeUiFont(st->dpi); st->mono = makeMonoFont(st->dpi);
        applyFont(hwnd, st->ui);
        SendMessageW(st->edit, WM_SETFONT, (WPARAM)st->mono, TRUE);
        setW(st->edit, editToCRLF(*st->text));
        {
            HWND tt = makeTooltips(hwnd, st->dpi);
            addTip(tt, st->edit, L"The raw configuration as JSON. Reaches every field, including ones the structured form keeps simple.");
            addTip(tt, GetDlgItem(hwnd, RID_VALIDATE), L"Check that the JSON parses into a valid configuration.");
            addTip(tt, GetDlgItem(hwnd, RID_APPLY),    L"Apply this JSON back into the editor. Only works if it is valid.");
            addTip(tt, GetDlgItem(hwnd, RID_IMPORT),   L"Replace the text with the contents of a .json file.");
            addTip(tt, GetDlgItem(hwnd, RID_EXPORT),   L"Save the current text to a .json file.");
            addTip(tt, GetDlgItem(hwnd, RID_CANCEL),   L"Close without applying changes.");
        }
        return 0;
    }
    case WM_SIZE: {
        if (!st) return 0;
        RECT rc; GetClientRect(hwnd, &rc);
        int pad = S(8), bh = S(28), bw = S(96), W = rc.right, H = rc.bottom;
        MoveWindow(st->edit, pad, pad, W - 2*pad, H - bh - 3*pad, TRUE);
        int x = pad, y = H - bh - pad;
        for (int id : { RID_VALIDATE, RID_APPLY, RID_IMPORT, RID_EXPORT, RID_CANCEL }) {
            MoveWindow(GetDlgItem(hwnd, id), x, y, bw, bh, TRUE); x += bw + pad;
        }
        return 0;
    }
    case WM_COMMAND: {
        if (!st) return 0;
        switch (LOWORD(wp)) {
        case RID_VALIDATE: {
            std::string why;
            msg(hwnd, validate(editFromCRLF(st->edit), &why) ? L"Configuration is valid."
                       : L"Invalid - " + toW(why), L"Validate", MB_ICONINFORMATION);
            return 0;
        }
        case RID_APPLY: {
            std::string text = editFromCRLF(st->edit), why;
            if (!validate(text, &why)) { msg(hwnd, L"Not applied - " + toW(why), L"Validation error", MB_ICONERROR); return 0; }
            *st->text = text; st->applied = true; st->done = true; return 0;
        }
        case RID_IMPORT: {
            wchar_t f[MAX_PATH] = L"";
            OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = hwnd;
            o.lpstrFilter = L"JSON (*.json)\0*.json\0All files\0*.*\0";
            o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&o)) setW(st->edit, editToCRLF(readAll(fromW(f))));
            return 0;
        }
        case RID_EXPORT: {
            wchar_t f[MAX_PATH] = L"config.json";
            OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = hwnd;
            o.lpstrFilter = L"JSON (*.json)\0*.json\0All files\0*.*\0";
            o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.lpstrDefExt = L"json"; o.Flags = OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameW(&o) && !writeAll(fromW(f), editFromCRLF(st->edit)))
                msg(hwnd, L"Could not write the file.", L"Export", MB_ICONWARNING);
            return 0;
        }
        case RID_CANCEL: case IDCANCEL: st->done = true; return 0;
        }
        return 0;
    }
    case WM_CLOSE: st->done = true; return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}

bool runRawJsonEditor(HWND parent, UINT dpi, std::string *text)
{
    RawState st; st.text = text; st.dpi = dpi;
    const wchar_t *kClass = L"GcRawJsonWindow";
    HINSTANCE hi = thisModule();
    WNDCLASSW wc{}; wc.lpfnWndProc = RawProc; wc.hInstance = hi; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kClass, L"Edit configuration (JSON)",
        WS_POPUPWINDOW | WS_CAPTION | WS_VISIBLE | WS_THICKFRAME,
        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(680, (int)dpi, 96), MulDiv(520, (int)dpi, 96),
        parent, nullptr, hi, &st);
    if (!hwnd) return false;
    if (parent) EnableWindow(parent, FALSE);
    MSG mm;
    while (!st.done && GetMessageW(&mm, nullptr, 0, 0))
        if (!IsDialogMessageW(hwnd, &mm)) { TranslateMessage(&mm); DispatchMessageW(&mm); }
    if (parent) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
    DestroyWindow(hwnd);
    if (st.ui)   DeleteObject(st.ui);
    if (st.mono) DeleteObject(st.mono);
    return st.applied;
}

// ============================================================================
//  Definition editor (per-ChecksumDef) - the dropdown-driven form
// ============================================================================
enum {
    DID_NAME = 100, DID_PRESET, DID_KIND, DID_WIDTH, DID_POLY, DID_INIT, DID_XOR,
    DID_REFIN, DID_REFOUT, DID_WORD, DID_BE, DID_2C,
    DID_RMODE, DID_RSTART, DID_RLEN,
    DID_SMODE, DID_SOFF, DID_SWIDTH, DID_SBE,
    DID_VERIFY, DID_CONST,
    DID_CORRECT, DID_CMODE, DID_COFF, DID_CWIDTH, DID_CBE,
    DID_EXCL, DID_ENABLED
};

struct DefState {
    ChecksumDef *def;        // in/out
    UINT  dpi;
    HFONT ui = nullptr;
    bool  ok = false, done = false;
    HWND h[ DID_ENABLED + 1 ] = {};   // control handles indexed by id
};

HWND &D(DefState &s, int id) { return s.h[id]; }

void defUpdateEnable(DefState &s)
{
    AlgoKind k    = (AlgoKind)cbCur(D(s, DID_KIND));
    bool isCrc    = (k == AlgoKind::Crc);
    bool isSumXor = (k == AlgoKind::Sum || k == AlgoKind::Xor);
    bool isSum    = (k == AlgoKind::Sum);
    EnableWindow(D(s, DID_POLY),   isCrc);
    EnableWindow(D(s, DID_INIT),   isCrc);
    EnableWindow(D(s, DID_XOR),    isCrc);
    EnableWindow(D(s, DID_REFIN),  isCrc);
    EnableWindow(D(s, DID_REFOUT), isCrc);
    EnableWindow(D(s, DID_WORD),   isSumXor);
    EnableWindow(D(s, DID_BE),     isSumXor);
    EnableWindow(D(s, DID_2C),     isSum);

    VerifyMode v = (VerifyMode)cbCur(D(s, DID_VERIFY));
    EnableWindow(D(s, DID_CONST), v == VerifyMode::EqualConstant);

    CorrectMode c = (CorrectMode)cbCur(D(s, DID_CORRECT));
    bool comp = (c != CorrectMode::StoreValue);
    EnableWindow(D(s, DID_CMODE),  comp);
    EnableWindow(D(s, DID_COFF),   comp);
    EnableWindow(D(s, DID_CWIDTH), comp);
    EnableWindow(D(s, DID_CBE),    comp);
}

void defLoadFromPreset(DefState &s, const AlgoSpec &a)
{
    cbSel(D(s, DID_KIND),  (int)a.kind);
    cbSel(D(s, DID_WIDTH), widthToIndex(a.width));
    setW(D(s, DID_POLY), hexW(a.poly));
    setW(D(s, DID_INIT), hexW(a.init));
    setW(D(s, DID_XOR),  hexW(a.xorOut));
    chkSet(D(s, DID_REFIN),  a.refIn);
    chkSet(D(s, DID_REFOUT), a.refOut);
    chkSet(D(s, DID_WORD),   a.wordWise);
    chkSet(D(s, DID_BE),     a.bigEndian);
    chkSet(D(s, DID_2C),     a.twosComplement);
}

void defBind(DefState &s)
{
    const ChecksumDef &d = *s.def;
    setW(D(s, DID_NAME), toW(d.name));

    // Preset combo: 0 = (custom), then each preset. Select a matching one.
    cbSel(D(s, DID_PRESET), 0);
    for (int i = 0; i < presetCount(); ++i) {
        AlgoSpec ps; if (presetByName(presetName(i), &ps) && ps == d.algo) { cbSel(D(s, DID_PRESET), i + 1); break; }
    }
    defLoadFromPreset(s, d.algo);

    Region r = d.regions.empty() ? Region{} : d.regions.front();
    cbSel(D(s, DID_RMODE), (int)r.mode);
    setW(D(s, DID_RSTART), hexW(r.start));
    setW(D(s, DID_RLEN),   hexW(r.length));

    cbSel(D(s, DID_SMODE), (int)d.store.mode);
    setW(D(s, DID_SOFF), hexW(d.store.offset));
    cbSel(D(s, DID_SWIDTH), widthToIndex(d.store.width));
    chkSet(D(s, DID_SBE), d.store.bigEndian);

    cbSel(D(s, DID_VERIFY), (int)d.verify);
    setW(D(s, DID_CONST), hexW(d.constantTarget));

    cbSel(D(s, DID_CORRECT), (int)d.correct);
    cbSel(D(s, DID_CMODE), (int)d.compensation.mode);
    setW(D(s, DID_COFF), hexW(d.compensation.offset));
    cbSel(D(s, DID_CWIDTH), widthToIndex(d.compensation.width));
    chkSet(D(s, DID_CBE), d.compensation.bigEndian);

    chkSet(D(s, DID_EXCL), d.excludeStoreFromRegion);
    chkSet(D(s, DID_ENABLED), d.enabled);
    defUpdateEnable(s);
}

void defCommit(DefState &s)
{
    ChecksumDef &d = *s.def;
    d.name = getU8(D(s, DID_NAME));

    d.algo.kind  = (AlgoKind)cbCur(D(s, DID_KIND));
    d.algo.width = indexToWidth(cbCur(D(s, DID_WIDTH)));
    d.algo.poly  = getU64(D(s, DID_POLY));
    d.algo.init  = getU64(D(s, DID_INIT));
    d.algo.xorOut= getU64(D(s, DID_XOR));
    d.algo.refIn = chkGet(D(s, DID_REFIN));
    d.algo.refOut= chkGet(D(s, DID_REFOUT));
    d.algo.wordWise = chkGet(D(s, DID_WORD));
    d.algo.bigEndian = chkGet(D(s, DID_BE));
    d.algo.twosComplement = chkGet(D(s, DID_2C));

    if (d.regions.empty()) d.regions.push_back(Region{});   // keep any extras
    d.regions.front().mode   = (AddrMode)cbCur(D(s, DID_RMODE));
    d.regions.front().start  = getU64(D(s, DID_RSTART));
    d.regions.front().length = getU64(D(s, DID_RLEN));

    d.store.mode      = (AddrMode)cbCur(D(s, DID_SMODE));
    d.store.offset    = getU64(D(s, DID_SOFF));
    d.store.width     = indexToWidth(cbCur(D(s, DID_SWIDTH)));
    d.store.bigEndian = chkGet(D(s, DID_SBE));

    d.verify         = (VerifyMode)cbCur(D(s, DID_VERIFY));
    d.constantTarget = getU64(D(s, DID_CONST));

    d.correct = (CorrectMode)cbCur(D(s, DID_CORRECT));
    d.compensation.mode      = (AddrMode)cbCur(D(s, DID_CMODE));
    d.compensation.offset    = getU64(D(s, DID_COFF));
    d.compensation.width     = indexToWidth(cbCur(D(s, DID_CWIDTH)));
    d.compensation.bigEndian = chkGet(D(s, DID_CBE));

    d.excludeStoreFromRegion = chkGet(D(s, DID_EXCL));
    d.enabled                = chkGet(D(s, DID_ENABLED));
}

LRESULT CALLBACK DefProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp)
{
    DefState *s = reinterpret_cast<DefState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    auto S = [&](int v) { return MulDiv(v, s ? (int)s->dpi : 96, 96); };
    switch (m) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
        s = reinterpret_cast<DefState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        HINSTANCE hi = cs->hInstance;

        auto label = [&](const wchar_t *t, int x, int y, int w) {
            HWND h = CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                     S(x), S(y), S(w), S(18), hwnd, nullptr, hi, nullptr);
            return h;
        };
        auto edit = [&](int id, int x, int y, int w) {
            D(*s, id) = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                S(x), S(y), S(w), S(22), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };
        auto combo = [&](int id, int x, int y, int w) {
            D(*s, id) = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                S(x), S(y), S(w), S(200), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };
        auto check = [&](int id, const wchar_t *t, int x, int y, int w) {
            D(*s, id) = CreateWindowExW(0, L"BUTTON", t,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                S(x), S(y), S(w), S(20), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };
        auto button = [&](int id, const wchar_t *t, int x, int y, int w, DWORD extra) {
            CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | extra,
                S(x), S(y), S(w), S(26), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };

        int y = 10;
        label(L"Name:", 10, y + 2, 90);            edit(DID_NAME, 110, y, 320);      y += 30;
        label(L"Preset:", 10, y + 2, 90);          combo(DID_PRESET, 110, y, 200);   y += 30;
        label(L"Algorithm:", 10, y + 2, 90);       combo(DID_KIND, 110, y, 130);
        label(L"Width:", 250, y + 2, 45);          combo(DID_WIDTH, 300, y, 70);     y += 30;
        label(L"Poly:", 10, y + 2, 90);            edit(DID_POLY, 110, y, 130);
        label(L"Init:", 250, y + 2, 45);           edit(DID_INIT, 300, y, 130);      y += 28;
        label(L"XorOut:", 10, y + 2, 90);          edit(DID_XOR, 110, y, 130);       y += 28;
        check(DID_REFIN, L"RefIn", 110, y, 80);    check(DID_REFOUT, L"RefOut", 195, y, 90);
        check(DID_2C, L"2's compl", 295, y, 110);  y += 24;
        check(DID_WORD, L"Word-wise", 110, y, 110);check(DID_BE, L"Big-endian", 230, y, 120); y += 30;

        label(L"Region:", 10, y + 2, 90);          combo(DID_RMODE, 110, y, 150);
        label(L"start", 270, y + 2, 35);           edit(DID_RSTART, 305, y, 125);    y += 28;
        label(L"length:", 110, y + 2, 50);         edit(DID_RLEN, 165, y, 125);      y += 30;

        label(L"Store:", 10, y + 2, 90);           combo(DID_SMODE, 110, y, 150);
        label(L"off", 270, y + 2, 25);             edit(DID_SOFF, 305, y, 125);      y += 28;
        label(L"width:", 110, y + 2, 45);          combo(DID_SWIDTH, 165, y, 70);
        check(DID_SBE, L"Big-endian", 250, y, 120);y += 30;

        label(L"Verify:", 10, y + 2, 90);          combo(DID_VERIFY, 110, y, 150);
        label(L"const", 270, y + 2, 40);           edit(DID_CONST, 310, y, 120);     y += 30;

        label(L"Correct:", 10, y + 2, 90);         combo(DID_CORRECT, 110, y, 150);  y += 30;
        label(L"Comp word:", 10, y + 2, 95);       combo(DID_CMODE, 110, y, 150);
        label(L"off", 270, y + 2, 25);             edit(DID_COFF, 305, y, 125);      y += 28;
        label(L"width:", 110, y + 2, 45);          combo(DID_CWIDTH, 165, y, 70);
        check(DID_CBE, L"Big-endian", 250, y, 120);y += 30;

        check(DID_EXCL, L"Exclude store bytes from region", 110, y, 280); y += 24;
        check(DID_ENABLED, L"Enabled", 110, y, 120); y += 34;

        button(IDOK, L"OK", 230, y, 90, BS_DEFPUSHBUTTON);
        button(IDCANCEL, L"Cancel", 330, y, 90, 0);

        // Populate dropdowns (enum order).
        cbAdd(D(*s, DID_PRESET), L"(custom)");
        for (int i = 0; i < presetCount(); ++i) cbAdd(D(*s, DID_PRESET), toW(presetName(i)).c_str());
        for (auto t : { L"Sum", L"Xor", L"CRC", L"Fletcher", L"Adler-32" }) cbAdd(D(*s, DID_KIND), t);
        for (auto t : { L"8", L"16", L"32" }) { cbAdd(D(*s, DID_WIDTH), t); cbAdd(D(*s, DID_SWIDTH), t); cbAdd(D(*s, DID_CWIDTH), t); }
        for (auto t : { L"File offset", L"Memory address" }) { cbAdd(D(*s, DID_RMODE), t); cbAdd(D(*s, DID_SMODE), t); cbAdd(D(*s, DID_CMODE), t); }
        for (auto t : { L"Equals stored", L"Equals constant", L"Sums to zero" }) cbAdd(D(*s, DID_VERIFY), t);
        for (auto t : { L"Write value", L"Compensation word", L"Solve CRC patch" }) cbAdd(D(*s, DID_CORRECT), t);

        s->ui = makeUiFont(s->dpi);
        applyFont(hwnd, s->ui);
        {
            HWND tt = makeTooltips(hwnd, s->dpi);
            addTip(tt, D(*s, DID_NAME),   L"A label for this checksum, e.g. 'Flash CRC' or 'Cal block sum'. Free text.");
            addTip(tt, D(*s, DID_PRESET), L"Pick a known algorithm to fill the parameters below. Choose (custom) to set them yourself. You may tweak fields after picking a preset - the fields are what gets saved, not the preset name.");
            addTip(tt, D(*s, DID_KIND),   L"Algorithm family: Sum/Xor (simple accumulators), CRC (polynomial), Fletcher, or Adler-32.");
            addTip(tt, D(*s, DID_WIDTH),  L"Result size in bits (8, 16, or 32).");
            addTip(tt, D(*s, DID_POLY),   L"CRC polynomial in 'normal' (Rocksoft) form. CRC-32 uses 0x04C11DB7.");
            addTip(tt, D(*s, DID_INIT),   L"CRC initial register value, e.g. 0xFFFFFFFF for CRC-32.");
            addTip(tt, D(*s, DID_XOR),    L"Value XORed into the CRC at the very end, e.g. 0xFFFFFFFF for CRC-32.");
            addTip(tt, D(*s, DID_REFIN),  L"Reflect (bit-reverse) each input byte before processing.");
            addTip(tt, D(*s, DID_REFOUT), L"Reflect the final CRC value before XorOut.");
            addTip(tt, D(*s, DID_WORD),   L"Sum/Xor in words of the chosen width instead of byte by byte.");
            addTip(tt, D(*s, DID_BE),     L"Treat multi-byte words as big-endian (most-significant byte first).");
            addTip(tt, D(*s, DID_2C),     L"Two's-complement sum: the stored value is the neg(sum) so the total is zero.");
            addTip(tt, D(*s, DID_RMODE),  L"How 'start' is read: a raw file offset, or a CPU address translated through the profile's Mapping.");
            addTip(tt, D(*s, DID_RSTART), L"First byte of the checksummed region. Additional regions: use Edit JSON.");
            addTip(tt, D(*s, DID_RLEN),   L"Number of bytes in the region.");
            addTip(tt, D(*s, DID_SMODE),  L"How the store offset is read: file offset or mapped CPU address.");
            addTip(tt, D(*s, DID_SOFF),   L"Where the checksum value is stored in the file.");
            addTip(tt, D(*s, DID_SWIDTH), L"Size of the stored value in bits.");
            addTip(tt, D(*s, DID_SBE),    L"Store/read the value as big-endian.");
            addTip(tt, D(*s, DID_VERIFY), L"How 'valid' is decided: equals the stored value, equals a fixed constant, or the region (incl. the stored value) sums to zero.");
            addTip(tt, D(*s, DID_CONST),  L"The fixed target value, used only when Verify = 'Equals constant'.");
            addTip(tt, D(*s, DID_CORRECT),L"How a bad checksum is fixed: write the computed value, adjust a compensation word, or GF(2)-solve a CRC patch word.");
            addTip(tt, D(*s, DID_CMODE),  L"How the compensation/patch word offset is read: file offset or mapped address.");
            addTip(tt, D(*s, DID_COFF),   L"Location of the compensation/patch word. Used when Correct is not 'Write value'.");
            addTip(tt, D(*s, DID_CWIDTH), L"Size of the compensation/patch word in bits.");
            addTip(tt, D(*s, DID_CBE),    L"Read/write the compensation/patch word as big-endian.");
            addTip(tt, D(*s, DID_EXCL),   L"When the store location sits inside the region, treat those bytes as zero while computing (the usual case).");
            addTip(tt, D(*s, DID_ENABLED),L"Uncheck to keep this definition but skip it during analyze and correct.");
            addTip(tt, GetDlgItem(hwnd, IDOK),     L"Save this definition.");
            addTip(tt, GetDlgItem(hwnd, IDCANCEL), L"Discard changes to this definition.");

            cue(D(*s, DID_NAME),  L"e.g. Flash CRC");
            cue(D(*s, DID_POLY),  L"e.g. 0x04C11DB7");
            cue(D(*s, DID_INIT),  L"e.g. 0xFFFFFFFF");
            cue(D(*s, DID_XOR),   L"e.g. 0xFFFFFFFF");
            cue(D(*s, DID_RSTART),L"e.g. 0x0");
            cue(D(*s, DID_RLEN),  L"e.g. 0x3FFFC");
            cue(D(*s, DID_SOFF),  L"e.g. 0x3FFFC");
            cue(D(*s, DID_CONST), L"e.g. 0x0");
            cue(D(*s, DID_COFF),  L"e.g. 0x0");
        }
        defBind(*s);
        return 0;
    }
    case WM_COMMAND: {
        if (!s) return 0;
        const int id = LOWORD(wp), code = HIWORD(wp);
        if (code == CBN_SELCHANGE) {
            if (id == DID_PRESET) {
                int i = cbCur(D(*s, DID_PRESET));
                if (i > 0) { AlgoSpec ps; if (presetByName(presetName(i - 1), &ps)) defLoadFromPreset(*s, ps); }
            }
            defUpdateEnable(*s);
            return 0;
        }
        switch (id) {
        case IDOK:     defCommit(*s); s->ok = true; s->done = true; return 0;
        case IDCANCEL: s->done = true; return 0;
        }
        return 0;
    }
    case WM_CLOSE: s->done = true; return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}

bool runDefEditor(HWND parent, UINT dpi, ChecksumDef *def)
{
    DefState s; s.def = def; s.dpi = dpi;
    const wchar_t *kClass = L"GcDefEditorWindow";
    HINSTANCE hi = thisModule();
    WNDCLASSW wc{}; wc.lpfnWndProc = DefProc; wc.hInstance = hi; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kClass, L"Checksum definition",
        WS_POPUPWINDOW | WS_CAPTION | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(470, (int)dpi, 96), MulDiv(620, (int)dpi, 96),
        parent, nullptr, hi, &s);
    if (!hwnd) return false;
    if (parent) {
        RECT pr, wr; GetWindowRect(parent, &pr); GetWindowRect(hwnd, &wr);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        SetWindowPos(hwnd, nullptr, pr.left + ((pr.right-pr.left)-w)/2, pr.top + ((pr.bottom-pr.top)-h)/2,
                     0, 0, SWP_NOSIZE | SWP_NOZORDER);
        EnableWindow(parent, FALSE);
    }
    MSG mm;
    while (!s.done && GetMessageW(&mm, nullptr, 0, 0))
        if (!IsDialogMessageW(hwnd, &mm)) { TranslateMessage(&mm); DispatchMessageW(&mm); }
    if (parent) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
    DestroyWindow(hwnd);
    if (s.ui) DeleteObject(s.ui);
    return s.ok;
}

// ============================================================================
//  Help / quick-start window (read-only walkthrough for novices)
// ============================================================================
const wchar_t *kHelpText =
    L"GENERIC CHECKSUM - QUICK START\r\n"
    L"\r\n"
    L"This plugin verifies and corrects standard integrity checksums in an ECU\r\n"
    L"file. You describe your file layout once as a 'profile'. The plugin then\r\n"
    L"recognizes matching files and checks each checksum you defined.\r\n"
    L"\r\n"
    L"1) PROFILE\r\n"
    L"   Click New and give it a name. The Match rules decide which files this\r\n"
    L"   profile applies to (the first profile that fits is used):\r\n"
    L"     - Size min/max: accept only files in this byte-size range (0/0 = any).\r\n"
    L"     - Function filter: match only when the host section name contains\r\n"
    L"       this text (case-insensitive).\r\n"
    L"     - Magic offset + bytes: require specific hex bytes at a fixed offset.\r\n"
    L"       This is the most reliable matcher.\r\n"
    L"\r\n"
    L"2) MAPPING (optional)\r\n"
    L"   Only needed if you want to enter regions and store positions as CPU\r\n"
    L"   addresses instead of plain file offsets. Map one memory Base to a\r\n"
    L"   FileOff for Size bytes. Leave all 0 to work in file offsets.\r\n"
    L"\r\n"
    L"3) DEFINITIONS\r\n"
    L"   Add one definition per checksum in the file. For each one:\r\n"
    L"     - Preset: pick a known algorithm (CRC-32, CRC-16/MODBUS, ...). It\r\n"
    L"       fills the parameters; you may fine-tune them. The fields - not the\r\n"
    L"       preset name - are what gets saved.\r\n"
    L"     - Region start/length: the bytes covered by the checksum.\r\n"
    L"     - Store: where the checksum value sits in the file (offset, width,\r\n"
    L"       byte order).\r\n"
    L"     - Verify: how 'valid' is decided - equals the stored value, equals a\r\n"
    L"       fixed constant, or the region sums to zero.\r\n"
    L"     - Correct: how a bad checksum is fixed - write the computed value,\r\n"
    L"       adjust a compensation word, or solve a CRC patch word.\r\n"
    L"\r\n"
    L"4) SAVE\r\n"
    L"   Writes config.json. If it changed, the host re-checks affected files.\r\n"
    L"\r\n"
    L"TIPS\r\n"
    L"   - Hover any field for a one-line explanation.\r\n"
    L"   - For layouts this form keeps simple (multiple magic patterns, several\r\n"
    L"     regions, or multiple mapping segments), use 'Edit JSON'. Nothing is\r\n"
    L"     lost - the form just shows the first of each.\r\n"
    L"   - Export shares a config; Import loads one. Open Folder reveals the\r\n"
    L"     config.json on disk.\r\n";

struct HelpState { UINT dpi; HFONT ui = nullptr; HWND edit = nullptr; bool done = false; };

LRESULT CALLBACK HelpProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp)
{
    HelpState *st = reinterpret_cast<HelpState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    auto S = [&](int v) { return MulDiv(v, st ? (int)st->dpi : 96, 96); };
    switch (m) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
        st = reinterpret_cast<HelpState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        HINSTANCE hi = cs->hInstance;
        st->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            0, 0, 10, 10, hwnd, nullptr, hi, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)IDCANCEL, hi, nullptr);
        st->ui = makeUiFont(st->dpi);
        applyFont(hwnd, st->ui);
        setW(st->edit, kHelpText);
        return 0;
    }
    case WM_SIZE: {
        if (!st) return 0;
        RECT rc; GetClientRect(hwnd, &rc);
        int pad = S(8), bh = S(28), bw = S(90), W = rc.right, H = rc.bottom;
        MoveWindow(st->edit, pad, pad, W - 2*pad, H - bh - 3*pad, TRUE);
        MoveWindow(GetDlgItem(hwnd, IDCANCEL), W - bw - pad, H - bh - pad, bw, bh, TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) { if (st) st->done = true; }
        return 0;
    case WM_CLOSE: if (st) st->done = true; return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}

void runHelp(HWND parent, UINT dpi)
{
    HelpState st; st.dpi = dpi;
    const wchar_t *kClass = L"GcHelpWindow";
    HINSTANCE hi = thisModule();
    WNDCLASSW wc{}; wc.lpfnWndProc = HelpProc; wc.hInstance = hi; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kClass, L"Generic Checksum - Help",
        WS_POPUPWINDOW | WS_CAPTION | WS_VISIBLE | WS_THICKFRAME,
        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(560, (int)dpi, 96), MulDiv(560, (int)dpi, 96),
        parent, nullptr, hi, &st);
    if (!hwnd) return;
    if (parent) EnableWindow(parent, FALSE);
    MSG mm;
    while (!st.done && GetMessageW(&mm, nullptr, 0, 0))
        if (!IsDialogMessageW(hwnd, &mm)) { TranslateMessage(&mm); DispatchMessageW(&mm); }
    if (parent) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
    DestroyWindow(hwnd);
    if (st.ui) DeleteObject(st.ui);
}

// ============================================================================
//  Main configuration dialog
// ============================================================================
enum {
    MID_PROFILE = 100, MID_PNEW, MID_PDEL, MID_PNAME,
    MID_SIZEMIN, MID_SIZEMAX, MID_FUNC, MID_MAGOFF, MID_MAGHEX,
    MID_BASE, MID_FOFF, MID_MSIZE, MID_NOTE,
    MID_LIST, MID_ADD, MID_EDIT, MID_DEL, MID_UP, MID_DOWN,
    MID_SAVE, MID_CLOSE, MID_IMPORT, MID_EXPORT, MID_RAW, MID_FOLDER, MID_HELP
};

struct MainState {
    Config      cfg;
    int         cur = -1;          // current profile index, -1 if none
    std::string path, original;
    bool        changed = false, done = false;
    UINT        dpi = 96;
    HFONT       ui = nullptr;
    HWND        h[ MID_HELP + 1 ] = {};
};
HWND &M(MainState &s, int id) { return s.h[id]; }

void repopProfileCombo(MainState &s)
{
    HWND c = M(s, MID_PROFILE);
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    for (const Profile &p : s.cfg.profiles) cbAdd(c, toW(p.name).c_str());
    if (s.cur >= 0) cbSel(c, s.cur);          // programmatic; no CBN_SELCHANGE
}

void refreshDefList(MainState &s)
{
    HWND lv = M(s, MID_LIST);
    lvClear(lv);
    if (s.cur < 0) return;
    const auto &defs = s.cfg.profiles[s.cur].defs;
    for (size_t i = 0; i < defs.size(); ++i) {
        const ChecksumDef &d = defs[i];
        int row = lvAddRow(lv, (int)i, d.enabled ? L"yes" : L"no");
        lvSetCell(lv, row, 1, toW(d.name));
        lvSetCell(lv, row, 2, toW(algoLabel(d.algo)));
        lvSetCell(lv, row, 3, verifyLabel(d.verify));
        lvSetCell(lv, row, 4, correctLabel(d.correct));
    }
}

void bindProfile(MainState &s)
{
    bool has = (s.cur >= 0);
    auto setEnabled = [&](int id, bool e) { EnableWindow(M(s, id), e); };
    for (int id : { MID_PNAME, MID_SIZEMIN, MID_SIZEMAX, MID_FUNC, MID_MAGOFF, MID_MAGHEX,
                    MID_BASE, MID_FOFF, MID_MSIZE, MID_ADD, MID_EDIT, MID_DEL, MID_UP, MID_DOWN, MID_PDEL })
        setEnabled(id, has);
    if (!has) {
        for (int id : { MID_PNAME, MID_SIZEMIN, MID_SIZEMAX, MID_FUNC, MID_MAGOFF, MID_MAGHEX, MID_BASE, MID_FOFF, MID_MSIZE })
            setW(M(s, id), L"");
        setW(M(s, MID_NOTE), L"");
        refreshDefList(s);
        return;
    }
    const Profile &p = s.cfg.profiles[s.cur];
    setW(M(s, MID_PNAME), toW(p.name));
    setW(M(s, MID_SIZEMIN), hexW(p.match.sizeMin));
    setW(M(s, MID_SIZEMAX), hexW(p.match.sizeMax));
    setW(M(s, MID_FUNC), toW(p.match.functionFilter));
    if (!p.match.magics.empty()) {
        setW(M(s, MID_MAGOFF), hexW(p.match.magics.front().offset));
        setW(M(s, MID_MAGHEX), bytesToHexW(p.match.magics.front().bytes));
    } else { setW(M(s, MID_MAGOFF), L""); setW(M(s, MID_MAGHEX), L""); }
    if (!p.mapping.empty()) {
        setW(M(s, MID_BASE),  hexW(p.mapping.front().baseAddr));
        setW(M(s, MID_FOFF),  hexW(p.mapping.front().fileOff));
        setW(M(s, MID_MSIZE), hexW(p.mapping.front().size));
    } else { setW(M(s, MID_BASE), L""); setW(M(s, MID_FOFF), L""); setW(M(s, MID_MSIZE), L""); }

    std::wstring note;
    if (p.match.magics.size() > 1) note += L"(+more magics in JSON) ";
    if (p.mapping.size() > 1)      note += L"(+more mapping segments in JSON)";
    setW(M(s, MID_NOTE), note);
    refreshDefList(s);
}

void commitProfile(MainState &s)
{
    if (s.cur < 0) return;
    Profile &p = s.cfg.profiles[s.cur];
    p.name = getU8(M(s, MID_PNAME));
    p.match.sizeMin = getU64(M(s, MID_SIZEMIN));
    p.match.sizeMax = getU64(M(s, MID_SIZEMAX));
    p.match.functionFilter = getU8(M(s, MID_FUNC));

    std::vector<uint8_t> bytes = hexToBytes(getW(M(s, MID_MAGHEX)));
    uint64_t magOff = getU64(M(s, MID_MAGOFF));
    if (!bytes.empty() || magOff != 0) {
        if (p.match.magics.empty()) p.match.magics.push_back(MagicRule{});
        p.match.magics.front().offset = magOff;
        p.match.magics.front().bytes  = bytes;
    } else if (!p.match.magics.empty() && p.match.magics.size() == 1) {
        p.match.magics.clear();                 // cleared in UI -> drop the lone magic
    }

    uint64_t base = getU64(M(s, MID_BASE)), foff = getU64(M(s, MID_FOFF)), msz = getU64(M(s, MID_MSIZE));
    if (msz != 0 || base != 0 || foff != 0) {
        if (p.mapping.empty()) p.mapping.push_back(MapSegment{});
        p.mapping.front().baseAddr = base;
        p.mapping.front().fileOff  = foff;
        p.mapping.front().size     = msz;
    } else if (p.mapping.size() == 1) {
        p.mapping.clear();                      // identity mapping
    }

    // Reflect the (possibly renamed) profile in the combo without firing events.
    HWND c = M(s, MID_PROFILE);
    SendMessageW(c, CB_DELETESTRING, (WPARAM)s.cur, 0);
    SendMessageW(c, CB_INSERTSTRING, (WPARAM)s.cur, (LPARAM)toW(p.name).c_str());
    cbSel(c, s.cur);
}

ChecksumDef defaultDef()
{
    ChecksumDef d; d.name = "New checksum";
    presetByName("CRC-32", &d.algo);
    d.regions.push_back(Region{});             // file offset 0, length 0
    d.store = StoreSpec{};
    return d;
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp)
{
    MainState *s = reinterpret_cast<MainState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    auto S = [&](int v) { return MulDiv(v, s ? (int)s->dpi : 96, 96); };
    switch (m) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
        s = reinterpret_cast<MainState *>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        HINSTANCE hi = cs->hInstance;

        auto label = [&](const wchar_t *t, int x, int y, int w) {
            CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE | SS_LEFT,
                            S(x), S(y), S(w), S(18), hwnd, nullptr, hi, nullptr);
        };
        auto group = [&](const wchar_t *t, int x, int y, int w, int h) {
            CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                            S(x), S(y), S(w), S(h), hwnd, nullptr, hi, nullptr);
        };
        auto edit = [&](int id, int x, int y, int w) {
            M(*s, id) = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                S(x), S(y), S(w), S(22), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };
        auto button = [&](int id, const wchar_t *t, int x, int y, int w) {
            M(*s, id) = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                S(x), S(y), S(w), S(26), hwnd, (HMENU)(INT_PTR)id, hi, nullptr);
        };

        label(L"Profile:", 12, 16, 50);
        M(*s, MID_PROFILE) = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            S(66), S(12), S(280), S(200), hwnd, (HMENU)(INT_PTR)MID_PROFILE, hi, nullptr);
        button(MID_PNEW, L"New", 356, 12, 80);
        button(MID_PDEL, L"Delete", 444, 12, 80);
        label(L"Name:", 12, 46, 50);  edit(MID_PNAME, 66, 44, 458);

        group(L"Match", 12, 76, 512, 116);
        label(L"Size min:", 24, 98, 60);  edit(MID_SIZEMIN, 90, 96, 120);
        label(L"Size max:", 224, 98, 60); edit(MID_SIZEMAX, 290, 96, 120);
        label(L"Function:", 24, 126, 60); edit(MID_FUNC, 90, 124, 320);
        label(L"Magic off:", 24, 154, 62);edit(MID_MAGOFF, 90, 152, 120);
        label(L"bytes(hex):", 224, 154, 66); edit(MID_MAGHEX, 290, 152, 120);

        group(L"Mapping segment 1 (empty = file-offset mode)", 12, 200, 512, 58);
        label(L"Base:", 24, 222, 40);  edit(MID_BASE, 66, 220, 120);
        label(L"FileOff:", 200, 222, 50); edit(MID_FOFF, 252, 220, 110);
        label(L"Size:", 376, 222, 36); edit(MID_MSIZE, 414, 220, 100);

        label(L"Definitions:", 12, 268, 100);
        M(*s, MID_LIST) = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            S(12), S(288), S(512), S(180), hwnd, (HMENU)(INT_PTR)MID_LIST, hi, nullptr);
        SendMessageW(M(*s, MID_LIST), LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        lvCol(M(*s, MID_LIST), 0, L"On",        S(40));
        lvCol(M(*s, MID_LIST), 1, L"Name",      S(150));
        lvCol(M(*s, MID_LIST), 2, L"Algorithm", S(140));
        lvCol(M(*s, MID_LIST), 3, L"Verify",    S(95));
        lvCol(M(*s, MID_LIST), 4, L"Correct",   S(80));
        button(MID_ADD,  L"Add",    532, 288, 80);
        button(MID_EDIT, L"Edit",   532, 320, 80);
        button(MID_DEL,  L"Remove", 532, 352, 80);
        button(MID_UP,   L"Up",     532, 392, 80);
        button(MID_DOWN, L"Down",   532, 424, 80);

        M(*s, MID_NOTE) = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_LEFT, S(12), S(474), S(512), S(18), hwnd, (HMENU)(INT_PTR)MID_NOTE, hi, nullptr);

        button(MID_SAVE,   L"Save",        12, 500, 80);
        button(MID_CLOSE,  L"Close",       96, 500, 80);
        button(MID_IMPORT, L"Import...",   180, 500, 80);
        button(MID_EXPORT, L"Export...",   264, 500, 80);
        button(MID_RAW,    L"Edit JSON...",348, 500, 90);
        button(MID_FOLDER, L"Open Folder", 442, 500, 90);
        button(MID_HELP,   L"Help",        540, 500, 80);

        s->ui = makeUiFont(s->dpi);
        applyFont(hwnd, s->ui);
        {
            HWND tt = makeTooltips(hwnd, s->dpi);
            addTip(tt, M(*s, MID_PROFILE), L"A profile describes one file/ECU layout. The plugin uses the first profile whose Match rules fit the loaded file.");
            addTip(tt, M(*s, MID_PNEW),    L"Create a new, empty profile.");
            addTip(tt, M(*s, MID_PDEL),    L"Delete the selected profile.");
            addTip(tt, M(*s, MID_PNAME),   L"A label for this profile. Not used for matching.");
            addTip(tt, M(*s, MID_SIZEMIN), L"Match only files at least this many bytes. 0 = no lower bound.");
            addTip(tt, M(*s, MID_SIZEMAX), L"Match only files at most this many bytes. 0 = no upper bound.");
            addTip(tt, M(*s, MID_FUNC),    L"Match only when the host-provided section/function name contains this text (case-insensitive). Empty = ignore.");
            addTip(tt, M(*s, MID_MAGOFF),  L"File offset where the magic bytes must appear.");
            addTip(tt, M(*s, MID_MAGHEX),  L"Bytes that must appear at the magic offset, as hex (e.g. 45 44 43). Empty = no magic check. Several magics: use Edit JSON.");
            addTip(tt, M(*s, MID_BASE),    L"Optional: a CPU memory address that maps to a file offset. Leave 0 for plain file-offset mode.");
            addTip(tt, M(*s, MID_FOFF),    L"File offset that the Base address maps to.");
            addTip(tt, M(*s, MID_MSIZE),   L"Length in bytes covered by this mapping segment. 0 = no mapping.");
            addTip(tt, M(*s, MID_LIST),    L"Each row is one checksum this profile verifies and corrects. Double-click a row to edit it.");
            addTip(tt, M(*s, MID_ADD),     L"Add a new checksum definition.");
            addTip(tt, M(*s, MID_EDIT),    L"Edit the selected definition.");
            addTip(tt, M(*s, MID_DEL),     L"Remove the selected definition.");
            addTip(tt, M(*s, MID_UP),      L"Move the selected definition up (order only).");
            addTip(tt, M(*s, MID_DOWN),    L"Move the selected definition down (order only).");
            addTip(tt, M(*s, MID_SAVE),    L"Write config.json. If it changed, the host re-analyzes affected files.");
            addTip(tt, M(*s, MID_CLOSE),   L"Close. Unsaved changes are discarded.");
            addTip(tt, M(*s, MID_IMPORT),  L"Load a configuration from another config.json.");
            addTip(tt, M(*s, MID_EXPORT),  L"Save this configuration to a chosen file.");
            addTip(tt, M(*s, MID_RAW),     L"Edit the raw JSON directly - for advanced layouts the form keeps simple.");
            addTip(tt, M(*s, MID_FOLDER),  L"Open the folder that holds config.json.");
            addTip(tt, M(*s, MID_HELP),    L"Show a short quick-start walkthrough.");

            cue(M(*s, MID_SIZEMIN), L"0x0 = any");
            cue(M(*s, MID_SIZEMAX), L"0x0 = any");
            cue(M(*s, MID_FUNC),    L"e.g. flash");
            cue(M(*s, MID_MAGOFF),  L"e.g. 0x0");
            cue(M(*s, MID_MAGHEX),  L"e.g. 45 44 43");
            cue(M(*s, MID_BASE),    L"e.g. 0x80000000");
            cue(M(*s, MID_FOFF),    L"e.g. 0x0");
            cue(M(*s, MID_MSIZE),   L"e.g. 0x100000");
        }
        repopProfileCombo(*s);
        bindProfile(*s);
        return 0;
    }
    case WM_NOTIFY: {
        if (!s) return 0;
        auto *nm = reinterpret_cast<LPNMHDR>(lp);
        if (nm->idFrom == MID_LIST && nm->code == NM_DBLCLK) {
            SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(MID_EDIT, BN_CLICKED), 0);
        }
        return 0;
    }
    case WM_COMMAND: {
        if (!s) return 0;
        const int id = LOWORD(wp), code = HIWORD(wp);

        if (id == MID_PROFILE && code == CBN_SELCHANGE) {
            commitProfile(*s);
            s->cur = cbCur(M(*s, MID_PROFILE));
            bindProfile(*s);
            return 0;
        }
        switch (id) {
        case MID_PNEW: {
            commitProfile(*s);
            Profile p; p.name = "New profile";
            s->cfg.profiles.push_back(p);
            s->cur = (int)s->cfg.profiles.size() - 1;
            repopProfileCombo(*s);
            bindProfile(*s);
            return 0;
        }
        case MID_PDEL: {
            if (s->cur < 0) return 0;
            s->cfg.profiles.erase(s->cfg.profiles.begin() + s->cur);
            if (s->cfg.profiles.empty()) s->cur = -1;
            else if (s->cur >= (int)s->cfg.profiles.size()) s->cur = (int)s->cfg.profiles.size() - 1;
            repopProfileCombo(*s);
            bindProfile(*s);
            return 0;
        }
        case MID_ADD: {
            commitProfile(*s);
            if (s->cur < 0) { msg(hwnd, L"Create a profile first.", L"Add", MB_ICONINFORMATION); return 0; }
            ChecksumDef d = defaultDef();
            if (runDefEditor(hwnd, s->dpi, &d)) {
                s->cfg.profiles[s->cur].defs.push_back(d);
                refreshDefList(*s);
                lvSelect(M(*s, MID_LIST), (int)s->cfg.profiles[s->cur].defs.size() - 1);
            }
            return 0;
        }
        case MID_EDIT: {
            if (s->cur < 0) return 0;
            int row = lvSelected(M(*s, MID_LIST));
            if (row < 0) return 0;
            ChecksumDef d = s->cfg.profiles[s->cur].defs[(size_t)row];
            if (runDefEditor(hwnd, s->dpi, &d)) {
                s->cfg.profiles[s->cur].defs[(size_t)row] = d;
                refreshDefList(*s);
                lvSelect(M(*s, MID_LIST), row);
            }
            return 0;
        }
        case MID_DEL: {
            if (s->cur < 0) return 0;
            int row = lvSelected(M(*s, MID_LIST));
            if (row < 0) return 0;
            auto &defs = s->cfg.profiles[s->cur].defs;
            defs.erase(defs.begin() + row);
            refreshDefList(*s);
            lvSelect(M(*s, MID_LIST), row < (int)defs.size() ? row : (int)defs.size() - 1);
            return 0;
        }
        case MID_UP:
        case MID_DOWN: {
            if (s->cur < 0) return 0;
            int row = lvSelected(M(*s, MID_LIST));
            auto &defs = s->cfg.profiles[s->cur].defs;
            int to = (id == MID_UP) ? row - 1 : row + 1;
            if (row < 0 || to < 0 || to >= (int)defs.size()) return 0;
            std::swap(defs[(size_t)row], defs[(size_t)to]);
            refreshDefList(*s);
            lvSelect(M(*s, MID_LIST), to);
            return 0;
        }
        case MID_SAVE: {
            commitProfile(*s);
            std::string text = saveConfig(s->cfg);
            if (!writeAll(s->path, text)) { msg(hwnd, L"Could not write:\n" + toW(s->path), L"Save failed", MB_ICONERROR); return 0; }
            s->changed = (text != s->original);
            s->original = text;
            msg(hwnd, L"Configuration saved.", L"Saved", MB_ICONINFORMATION);
            return 0;
        }
        case MID_IMPORT: {
            wchar_t f[MAX_PATH] = L"";
            OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = hwnd;
            o.lpstrFilter = L"JSON (*.json)\0*.json\0All files\0*.*\0";
            o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&o)) {
                Config c; std::string err;
                if (loadConfig(readAll(fromW(f)), &c, &err)) {
                    s->cfg = c; s->cur = c.profiles.empty() ? -1 : 0;
                    repopProfileCombo(*s); bindProfile(*s);
                } else msg(hwnd, L"Import failed - " + toW(err), L"Import", MB_ICONERROR);
            }
            return 0;
        }
        case MID_EXPORT: {
            commitProfile(*s);
            wchar_t f[MAX_PATH] = L"config.json";
            OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = hwnd;
            o.lpstrFilter = L"JSON (*.json)\0*.json\0All files\0*.*\0";
            o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.lpstrDefExt = L"json"; o.Flags = OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameW(&o) && !writeAll(fromW(f), saveConfig(s->cfg)))
                msg(hwnd, L"Could not write the file.", L"Export", MB_ICONWARNING);
            return 0;
        }
        case MID_RAW: {
            commitProfile(*s);
            std::string text = saveConfig(s->cfg);
            if (runRawJsonEditor(hwnd, s->dpi, &text)) {
                Config c; std::string err;
                if (loadConfig(text, &c, &err)) {
                    s->cfg = c; s->cur = c.profiles.empty() ? -1 : 0;
                    repopProfileCombo(*s); bindProfile(*s);
                } else msg(hwnd, L"JSON not applied - " + toW(err), L"Edit JSON", MB_ICONERROR);
            }
            return 0;
        }
        case MID_FOLDER:
            ShellExecuteW(hwnd, L"explore", toW(gc::configDir()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        case MID_HELP:
            runHelp(hwnd, s->dpi);
            return 0;
        case MID_CLOSE: case IDCANCEL: s->done = true; return 0;
        }
        return 0;
    }
    case WM_CLOSE: s->done = true; return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}

} // namespace

extern "C" TE_PLUGIN_EXPORT int TE_PLUGIN_CALL
te_plugin_configure(void *parent_native_handle, const char *config_dir)
{
    (void)config_dir;   // we use gc::configFile() so the path matches te_analyze
    HWND parent = reinterpret_cast<HWND>(parent_native_handle);

    // Make common-controls v6 active for every window/control we create below
    // (tooltips, cue banners, themed controls). Stays active until this returns.
    ComctlV6Scope v6ctx;

    INITCOMMONCONTROLSEX icc{ sizeof(icc),
        ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    MainState s;
    s.path     = gc::configFile();
    s.original = readAll(s.path);
    s.dpi      = dpiForWindow(parent);

    // Load the current config into the model. If it doesn't parse, offer the raw
    // editor so the user can fix it rather than silently discarding it.
    std::string err;
    if (s.original.empty()) { loadConfig(kSample, &s.cfg, nullptr); s.original = saveConfig(s.cfg); }
    else if (!loadConfig(s.original, &s.cfg, &err)) {
        if (MessageBoxW(parent, (L"config.json could not be parsed:\n" + toW(err) +
                        L"\n\nOpen the raw JSON editor to fix it?").c_str(),
                        L"Configuration", MB_ICONERROR | MB_YESNO) == IDYES) {
            std::string text = s.original;
            if (runRawJsonEditor(parent, s.dpi, &text) && writeAll(s.path, text))
                return TE_CONFIG_CHANGED;
        }
        return TE_CONFIG_ERROR;
    }
    s.cur = s.cfg.profiles.empty() ? -1 : 0;

    const wchar_t *kClass = L"GcConfigMainWindow";
    HINSTANCE hi = thisModule();
    WNDCLASSW wc{}; wc.lpfnWndProc = MainProc; wc.hInstance = hi; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
    RegisterClassW(&wc);

    const int winW = MulDiv(644, (int)s.dpi, 96);
    const int winH = MulDiv(584, (int)s.dpi, 96);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kClass,
        L"Generic Checksum - Configuration",
        WS_POPUPWINDOW | WS_CAPTION | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, winW, winH, parent, nullptr, hi, &s);
    if (!hwnd) return TE_CONFIG_ERROR;

    if (parent) {
        RECT pr, wr; GetWindowRect(parent, &pr); GetWindowRect(hwnd, &wr);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        SetWindowPos(hwnd, nullptr, pr.left + ((pr.right-pr.left)-w)/2, pr.top + ((pr.bottom-pr.top)-h)/2,
                     0, 0, SWP_NOSIZE | SWP_NOZORDER);
        EnableWindow(parent, FALSE);
    }

    MSG mm;
    while (!s.done && GetMessageW(&mm, nullptr, 0, 0))
        if (!IsDialogMessageW(hwnd, &mm)) { TranslateMessage(&mm); DispatchMessageW(&mm); }

    if (parent) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
    DestroyWindow(hwnd);
    if (s.ui) DeleteObject(s.ui);

    return s.changed ? TE_CONFIG_CHANGED : TE_CONFIG_UNCHANGED;
}

#endif // _WIN32
