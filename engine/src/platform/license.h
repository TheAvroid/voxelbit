// ---------------------------------------------------------------------------
// license.h -- THE KEY A PLAYER BOUGHT (user 2026-10-17: "can you build the last peice" -- the game side of the
// $10 sale: voxelbit.net's buy.php -> Stripe -> a VXB-XXXX-XXXX-XXXX-XXXX key; license.php answers whether a key
// is a paid, unrefunded copy).
//
// ONLY THE SHIPPED GAME ASKS: the installer's exe is named voxelbit.exe (the build tree's is v1.exe -- the same
// test main.cpp uses for fullscreen and the players' build), and never a headless run. V2_LICENSE_FORCE=1 asks
// anywhere, for testing.
//
// THE FIRST LAUNCH asks for the key in a small window (before the loading screen), checks it with
// https://voxelbit.net/license.php and keeps it in %LOCALAPPDATA%\voxelbit-license.txt with the time it was last
// found good. EVERY LAUNCH AFTER checks it again quietly:
//   valid                 -> play (the time is renewed)
//   invalid (refunded)    -> the window again, saying so
//   no answer (offline)   -> play, if it was found good within kLicenseOfflineDays -- a player on a plane still
//                            plays; past that, the window, saying the server could not be reached
//   taken (another PC)    -> the window, saying so
// Honest ceiling: a local check can be patched out of any exe. This stops casual sharing of the download link,
// which is what it is for.
//
// ONE KEY, ONE PC (user 2026-10-19: "have 1 key to 1 PC"): every check carries &pc=, this computer's id (licensePcId),
// and the first PC to check a key in owns it -- see license.php. Another PC with the same key is told "taken".
// ---------------------------------------------------------------------------
#pragma once

#include <windows.h>
#include <commctrl.h>   // EM_SETCUEBANNER
#include <shellapi.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")

namespace v2 {

inline constexpr int kLicenseOfflineDays = 30;
inline constexpr const wchar_t *kLicenseHost = L"voxelbit.net";
inline constexpr const char *kLicenseBuyUrl = "https://voxelbit.net/buy.php";

enum class LicenseAnswer { Valid, Invalid, Taken, NoAnswer };

// THIS PC'S ID, as license.php keeps it: 32 hex of SHA-256("voxelbit-pc-1:" + Windows' MachineGuid) -- the same on
// every launch and every install of the game, new only when Windows itself is reinstalled. Hashed so the raw id never
// leaves the machine. (The system drive's volume serial when the registry will not say; "" if neither, which the
// server treats as an old game -- see license.php.)
inline std::string licensePcId() {
    std::string id;
    wchar_t guid[128] = {};
    DWORD bytes = sizeof guid;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, guid, &bytes) == ERROR_SUCCESS)
        for (const wchar_t *p = guid; *p; ++p) id += char(*p < 128 ? *p : '?');
    if (id.empty()) {
        DWORD serial = 0;
        if (GetVolumeInformationW(L"C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0)) id = "vol:" + std::to_string(serial);
    }
    if (id.empty()) return "";
    const std::string msg = "voxelbit-pc-1:" + id;
    unsigned char h[32] = {};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)msg.data(), ULONG(msg.size()), h, sizeof h) != 0) return "";
    static const char *kHex = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 16; ++i) out += kHex[h[i] >> 4], out += kHex[h[i] & 15];
    return out;
}

// THE KEY AS TYPED, MADE CANONICAL: upper case, spaces gone, the dashes put back if they were left out.
// "" when it cannot be a key at all (the alphabet is buy.php's 31 unambiguous symbols: no 0 O 1 I L).
inline std::string licenseNormalize(const std::string &in) {
    std::string s;
    for (char c : in)
        if (std::isalnum(static_cast<unsigned char>(c))) s += char(std::toupper(static_cast<unsigned char>(c)));
    if (s.size() != 19 || s.compare(0, 3, "VXB") != 0) return "";
    static const char *kOk = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
    for (size_t i = 3; i < s.size(); ++i)
        if (!std::strchr(kOk, s[i])) return "";
    return "VXB-" + s.substr(3, 4) + "-" + s.substr(7, 4) + "-" + s.substr(11, 4) + "-" + s.substr(15, 4);
}

// ASK THE SERVER, with short timeouts so a dead network is a few seconds and not a hang
inline LicenseAnswer licenseAsk(const std::string &key) {
    LicenseAnswer out = LicenseAnswer::NoAnswer;
    HINTERNET ses = WinHttpOpen(L"voxelbit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return out;
    WinHttpSetTimeouts(ses, 5000, 5000, 6000, 6000);
    HINTERNET con = WinHttpConnect(ses, kLicenseHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    // (a changing query, so no cache between here and the server can answer for it)
    static const std::string pc = licensePcId();
    const std::wstring path = L"/license.php?key=" + std::wstring(key.begin(), key.end()) + L"&pc=" +
                              std::wstring(pc.begin(), pc.end()) + L"&t=" + std::to_wstring(unsigned(GetTickCount()));
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE)
                        : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                            WINHTTP_NO_HEADER_INDEX);
        std::string body;
        for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail > 0 && body.size() < 4096;) {
            std::string chunk(avail, '\0');
            DWORD got = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
            body.append(chunk.data(), got);
        }
        // ONLY A REAL ANSWER COUNTS: a 200 that says one or the other. A proxy page, a 5xx or a captive
        // portal is "no answer", never "invalid" -- a hotel's wifi must not cost a player their key
        if (status == 200 && body.find("\"valid\":true") != std::string::npos) out = LicenseAnswer::Valid;
        else if (status == 200 && body.find("\"taken\":true") != std::string::npos) out = LicenseAnswer::Taken;
        else if (status == 200 && body.find("\"valid\":false") != std::string::npos) out = LicenseAnswer::Invalid;
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return out;
}

inline std::string licenseFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-license.txt" : std::string();
}
inline bool licenseLoad(std::string *key, long long *goodAt) {
    FILE *f = std::fopen(licenseFile().c_str(), "rb");
    if (!f) return false;
    char k[64] = {};
    long long t = 0;
    const int n = std::fscanf(f, "%63s %lld", k, &t);
    std::fclose(f);
    if (n < 1) return false;
    *key = licenseNormalize(k);
    *goodAt = n >= 2 ? t : 0;
    return !key->empty();
}
inline void licenseSave(const std::string &key, long long goodAt) {
    if (FILE *f = std::fopen(licenseFile().c_str(), "wb")) {
        std::fprintf(f, "%s %lld\n", key.c_str(), goodAt);
        std::fclose(f);
    }
}

// ...WHAT A KEY ALREADY ON ANOTHER PC IS TOLD (the support address is the site's support_email)
inline constexpr const wchar_t *kLicenseTakenMsg =
    L"That key is already used on another PC -- a key plays on one PC. New PC? Email voxelbitmail@gmail.com to move it.";

// -- THE WINDOW -------------------------------------------------------------------------------------------------
struct LicenseDialog {
    HWND wnd = nullptr, edit = nullptr, status = nullptr, play = nullptr;
    HFONT font = nullptr, big = nullptr;
    HBRUSH bg = nullptr;   // the window's own dark, behind every label (a black box round each one otherwise)
    bool done = false, ok = false;
    std::string key;
    // TEST ONLY: drawn off-screen, never activated, captured to this .bmp and closed (scratch harness)
    std::string shot;
    void capture() {
        RECT r;
        GetWindowRect(wnd, &r);
        const int w = r.right - r.left, h = r.bottom - r.top;
        HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader, bi.bmiHeader.biWidth = w, bi.bmiHeader.biHeight = h;
        bi.bmiHeader.biPlanes = 1, bi.bmiHeader.biBitCount = 32;
        void *bits = nullptr;
        HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mdc, bmp);
        PrintWindow(wnd, mdc, 0x2 /*PW_RENDERFULLCONTENT*/);
        if (FILE *f = std::fopen(shot.c_str(), "wb")) {
            BITMAPFILEHEADER fh = {};
            fh.bfType = 0x4D42, fh.bfOffBits = sizeof fh + sizeof bi.bmiHeader, fh.bfSize = fh.bfOffBits + DWORD(w * h * 4);
            std::fwrite(&fh, sizeof fh, 1, f), std::fwrite(&bi.bmiHeader, sizeof bi.bmiHeader, 1, f), std::fwrite(bits, 4, size_t(w * h), f);
            std::fclose(f);
        }
        SelectObject(mdc, old), DeleteObject(bmp), DeleteDC(mdc), ReleaseDC(nullptr, sdc);
    }

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        LicenseDialog *d = reinterpret_cast<LicenseDialog *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        switch (m) {
            case WM_COMMAND:
                if (!d) break;
                if (LOWORD(w) == 1 || (LOWORD(w) == IDOK)) d->tryKey();
                else if (LOWORD(w) == 2) ShellExecuteA(nullptr, "open", kLicenseBuyUrl, nullptr, nullptr, SW_SHOWNORMAL);
                else if (LOWORD(w) == 3 || LOWORD(w) == IDCANCEL) d->done = true;
                return 0;
            case WM_CTLCOLORSTATIC: {
                HDC dc = reinterpret_cast<HDC>(w);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, d && reinterpret_cast<HWND>(l) == d->status ? RGB(255, 196, 92) : RGB(232, 236, 242));
                return reinterpret_cast<LRESULT>(d && d->bg ? d->bg : GetStockObject(BLACK_BRUSH));
            }
            case WM_ERASEBKGND: {
                RECT r;
                GetClientRect(h, &r);
                FillRect(reinterpret_cast<HDC>(w), &r, d && d->bg ? d->bg : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                return 1;
            }
            case WM_CLOSE:
                if (d) d->done = true;
                return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
    void say(const wchar_t *s) {
        SetWindowTextW(status, s);
        UpdateWindow(wnd);
    }
    void tryKey() {
        wchar_t buf[96] = {};
        GetWindowTextW(edit, buf, 95);
        std::string typed;
        for (const wchar_t *p = buf; *p; ++p) typed += char(*p < 128 ? *p : '?');
        const std::string k = licenseNormalize(typed);
        if (k.empty()) {
            say(L"That doesn't look like a key -- it's VXB- and 16 letters/numbers, from your receipt page.");
            return;
        }
        say(L"Checking your key with voxelbit.net ...");
        EnableWindow(play, FALSE);
        const LicenseAnswer a = licenseAsk(k);
        EnableWindow(play, TRUE);
        if (a == LicenseAnswer::Valid) {
            key = k, ok = true, done = true;
        } else if (a == LicenseAnswer::Taken) {
            say(kLicenseTakenMsg);
        } else if (a == LicenseAnswer::Invalid) {
            say(L"That key isn't valid (or it was refunded). Check it against your receipt page.");
        } else {
            say(L"Couldn't reach voxelbit.net -- check your internet connection and try again.");
        }
    }
    bool run(const wchar_t *why, const std::string &prefill) {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc = {};
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
        wc.lpszClassName = L"voxelbitLicense";
        RegisterClassW(&wc);
        const int W = 560, H = 300;
        RECT r = {0, 0, W, H};
        const DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRect(&r, style, FALSE);
        const int ww = r.right - r.left, wh = r.bottom - r.top;
        wnd = CreateWindowExW(0, wc.lpszClassName, L"voxelbit", style, (GetSystemMetrics(SM_CXSCREEN) - ww) / 2,
                              (GetSystemMetrics(SM_CYSCREEN) - wh) / 2, ww, wh, nullptr, nullptr, inst, nullptr);
        if (!wnd) return false;
        bg = CreateSolidBrush(RGB(14, 16, 20));
        SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        font = CreateFontW(-17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        big = CreateFontW(-26, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto mk = [&](const wchar_t *cls, const wchar_t *text, DWORD st, int x, int y, int w, int h, int id, HFONT f) {
            HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | st, x, y, w, h, wnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
            SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
            return c;
        };
        mk(L"STATIC", L"Enter your license key", 0, 32, 26, 496, 34, 0, big);
        mk(L"STATIC", why, 0, 32, 66, 496, 44, 0, font);
        edit = mk(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_UPPERCASE | ES_AUTOHSCROLL, 32, 118, 496, 34, 0, big);
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"VXB-XXXX-XXXX-XXXX-XXXX"));
        if (!prefill.empty()) SetWindowTextW(edit, std::wstring(prefill.begin(), prefill.end()).c_str());
        status = mk(L"STATIC", L"", 0, 32, 162, 496, 44, 0, font);
        play = mk(L"BUTTON", L"Play", WS_TABSTOP | BS_DEFPUSHBUTTON, 32, 226, 150, 40, 1, font);
        mk(L"BUTTON", L"Buy a key ($10)", WS_TABSTOP, 196, 226, 180, 40, 2, font);
        mk(L"BUTTON", L"Quit", WS_TABSTOP, 390, 226, 138, 40, 3, font);
        MSG msg;
        if (!shot.empty()) {   // (test: off-screen, not activated, one capture)
            SetWindowPos(wnd, nullptr, -4000, -4000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            ShowWindow(wnd, SW_SHOWNOACTIVATE);
            for (int i = 0; i < 20; ++i)
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) TranslateMessage(&msg), DispatchMessageW(&msg);
            if (!prefill.empty()) tryKey();   // (and the status line a typed key gets)
            RedrawWindow(wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            capture();
            done = true;
        } else {
            ShowWindow(wnd, SW_SHOW);
            SetForegroundWindow(wnd);
            SetFocus(edit);
        }
        while (!done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (IsDialogMessageW(wnd, &msg)) continue;   // (Tab between the controls, Enter = Play, Esc = Quit)
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        DestroyWindow(wnd);
        DeleteObject(font);
        DeleteObject(big);
        DeleteObject(bg);
        UnregisterClassW(wc.lpszClassName, inst);
        return ok;
    }
};

// THE GATE: true to play, false to quit. Prints what it decided (never the key).
inline bool licenseGate() {
    std::string key;
    long long goodAt = 0;
    const long long now = static_cast<long long>(std::time(nullptr));
    const wchar_t *why = L"It's on the page you saw after buying. You only need to enter it once.";
    if (licenseLoad(&key, &goodAt)) {
        const LicenseAnswer a = licenseAsk(key);
        if (a == LicenseAnswer::Valid) {
            licenseSave(key, now);
            std::printf("v2: license ok\n");
            return true;
        }
        if (a == LicenseAnswer::NoAnswer && goodAt > 0 && now - goodAt < 86400LL * kLicenseOfflineDays) {
            std::printf("v2: license server unreachable -- playing offline on a key checked %lld day(s) ago\n", (now - goodAt) / 86400);
            return true;
        }
        why = a == LicenseAnswer::Invalid ? L"Your saved key is no longer valid (was it refunded?). Enter a valid key to play."
            : a == LicenseAnswer::Taken   ? kLicenseTakenMsg
                                          : L"Your key hasn't been checked in a while and voxelbit.net can't be reached. Connect to the internet, then Play.";
        // (a saved key the server could not be asked about stays in the box -- one click once online)
        if (a == LicenseAnswer::Invalid || a == LicenseAnswer::Taken) key.clear();
    }
    LicenseDialog d;
    if (!d.run(why, key)) {
        std::printf("v2: no license -- quitting\n");
        return false;
    }
    licenseSave(d.key, now);
    std::printf("v2: license accepted and saved\n");
    return true;
}

}  // namespace v2
