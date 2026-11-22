// ---------------------------------------------------------------------------
// app_web.cpp -- the BODIES of the ForestApp methods declared in ui/app_web.inl: THE WEB PANEL (user 2026-10-31: "I want
// to import chromium into the game engine. I can pull up google/internet... and go to websites"). Chromium off screen
// (platform/webpanel.h) drawn over the frame, full screen under a thin bar; run.bat's build only (not opt_.playerBuild).
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

#include <cctype>
#include <cstdlib>
#include <map>

namespace v2 {
void yLed(ImDrawList *dl, ImVec2 la, ImVec2 lb, float rIn, float u, float size, float phase);   // ui/app_gui.cpp
void yGlassBody(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImU32 body, float clearH);        // ui/app_gui.cpp

void yLedPoly(ImDrawList *dl, const ImVec2 *pts, int n, float u, float size, float phase);   // ui/app_gui.cpp


namespace {
constexpr const char *kWebHome = "https://www.google.com";
// THE PAGE'S SIZE ON THE SCREEN when it opens (user 2026-10-31: "restore the original size (bigger)" -- the first,
// full-screen window's was ~80% of the screen high; the world one had gone to 60%)
constexpr float kWebPageH = 0.78f;

// Falcor's key -> the Windows virtual key Chromium is given (letters and digits are their own)
int vkOf(Input::Key k) {
    using K = Input::Key;
    const uint32_t c = uint32_t(k);
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return int(c);
    if (c >= uint32_t(K::F1) && c <= uint32_t(K::F12)) return 0x70 + int(c - uint32_t(K::F1));
    switch (k) {
        case K::Space: return 0x20;
        case K::Escape: return 0x1B;
        case K::Tab: return 0x09;
        case K::Enter: case K::KeypadEnter: return 0x0D;
        case K::Backspace: return 0x08;
        case K::Insert: return 0x2D;
        case K::Del: return 0x2E;
        case K::Right: return 0x27;
        case K::Left: return 0x25;
        case K::Down: return 0x28;
        case K::Up: return 0x26;
        case K::PageUp: return 0x21;
        case K::PageDown: return 0x22;
        case K::Home: return 0x24;
        case K::End: return 0x23;
        case K::LeftShift: case K::RightShift: return 0x10;
        case K::LeftControl: case K::RightControl: return 0x11;
        case K::LeftAlt: case K::RightAlt: return 0x12;
        case K::Comma: return 0xBC;
        case K::Period: return 0xBE;
        case K::Minus: return 0xBD;
        case K::Equal: return 0xBB;
        case K::Semicolon: return 0xBA;
        case K::Slash: return 0xBF;
        case K::GraveAccent: return 0xC0;
        case K::LeftBracket: return 0xDB;
        case K::Backslash: return 0xDC;
        case K::RightBracket: return 0xDD;
        case K::Apostrophe: return 0xDE;
        default: return 0;
    }
}

// what was typed -> an address: a scheme kept, a dotted name made https, anything else a Google search
std::string webAddress(std::string s) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty()) return kWebHome;
    if (s.find("://") != std::string::npos || s.rfind("about:", 0) == 0 || s.rfind("file:", 0) == 0) return s;
    if (s.find(' ') == std::string::npos && s.find('.') != std::string::npos) return "https://" + s;
    std::string q = "https://www.google.com/search?q=";
    static const char *hex = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') q += char(c);
        else if (c == ' ') q += '+';
        else q += '%', q += hex[c >> 4], q += hex[c & 15];
    }
    return q;
}
}  // namespace

std::string ForestApp::webCommand(const std::string &rawArg) {
    // (THE PLAYERS' BUILD TOO since 2026-11-01, user: "the internet window doesnt work correctly like run.bat does")
    if (!WebPanel::available()) return "web: this build has no Chromium (engine/external/cef)";
    openWeb(rawArg);
    return web_ && web_->started() ? std::string() : "web: " + (web_ ? web_->error() : std::string("no panel"));
}

void ForestApp::openWeb(const std::string &url) {
    if (!WebPanel::available()) return;   // (the players' build too since 2026-11-01)
    if (!web_) web_ = std::make_unique<WebPanel>();
    if (!web_->started()) {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        std::string dir(self);
        dir = dir.substr(0, dir.find_last_of("\\/"));
        const char *la = std::getenv("LOCALAPPDATA");
        const std::string cache = std::string(la ? la : dir.c_str()) + "\\voxelbit-web";
        if (!web_->start(dir, cache)) {
            std::printf("v2: web: %s\n", web_->error().c_str());
            std::fflush(stdout);
            return;
        }
        std::printf("v2: web: Chromium up (profile %s)\n", cache.c_str());
        std::fflush(stdout);
    }
    const float H = ImGui::GetIO().DisplaySize.y;
    const int ph = std::max(64, int(H * kWebPageH)), pw = std::max(64, ph * 16 / 9);
    web_->setScale(std::max(1.0f, H / 1080.0f));
    if (!web_->hasBrowser()) web_->open(webAddress(url.empty() ? std::string(kWebHome) : url), pw, ph);
    else if (!url.empty()) web_->navigate(webAddress(url));
    web_->setAway(false);   // (unmuted, shown -- a video it paused waits for its play)
    webOpen_ = true;
    webAddrEditing_ = false;
    placeWeb();
    focusWeb(true);
}

void ForestApp::closeWeb() {
    if (!webOpen_) return;
    focusWeb(false);
    webOpen_ = false;
    if (web_) web_->setAway(true);   // (its sound stops with it -- WebPanel::setAway)
}

// the page and you: focused, the cursor and the keys are its; not, they are the walk's
void ForestApp::focusWeb(bool on) {
    webFocus_ = on;
    webAddrEditing_ = false;
    setCapture(!on);
    if (web_) {
        if (!on) web_->mouseLeave();
        web_->focus(on);
    }
}

// IN FRONT OF YOU, FACING YOU: 1.6 m out along the look, square to it, 16:9 and kWebPageH of the screen high whatever the
// field of view (a wide one -- 90 degrees up and down -- would leave a fixed 1.6 m page a postcard); the window's frame
// round it, its corners and the page's (see drawWebPanel)
void ForestApp::placeWeb() {
    Vec3 eye = pos_, w = forward();
    Vec3 u = normalize(cross(w, Vec3(0.0f, 1.0f, 0.0f)));
    float halfH = std::tan(fov_ * 0.5f * 3.14159265f / 180.0f);
    if (webCamOk_) {
        eye = Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z);
        w = Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z);
        u = Vec3(webCam_.u.x, webCam_.u.y, webCam_.u.z);
        halfH = webCam_.halfH;
    }
    constexpr float kOutM = 1.6f;
    webH_ = 2.0f * kOutM * kWebPageH * halfH, webW_ = webH_ * 16.0f / 9.0f;
    webOuterR_ = 0.07f * webH_;                    // the window's iPhone corners...
    // (A THIN FRAME -- user 2026-11-19, voxelbit.net in it: "its not filling in the window... fill it in": the frame round
    //  the page was 0.8 of the corner's radius, a dark band all round; now a rim, the page nearly to the window's edge)
    webFrameX_ = webFrameY_ = 0.18f * webOuterR_;   // ...all in the frame round the page...
    webInnerR_ = webOuterR_ - webFrameX_;          // ...whose own corners follow them in (a fifth of theirs)
    webAt_ = eye + w * kOutM;
    // (LOWER, the bar and the page centred together -- user 2026-11-19: "move the whole internet panel down some... make it
    //  centered including the top part": the bar over the page is ~6% of the view's height; the page sits half that down)
    webAt_ = webAt_ - normalize(cross(normalize(u), w)) * (0.03f * 2.0f * kOutM * halfH);
    webRight_ = normalize(u);
    webUp_ = normalize(cross(webRight_, w));
}

// a point of the world on the screen, through this frame's camera (false: behind the eye)
bool ForestApp::webOnScreen(const Vec3 &p, float fbW, float fbH, ImVec2 *s) const {
    if (!webCamOk_) return false;
    const Vec3 d = p - Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z);
    const float z = dot(d, Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z));
    if (z < 0.05f) return false;
    const float halfW = webCam_.halfH * fbW / std::max(1.0f, fbH);
    const float x = dot(d, Vec3(webCam_.u.x, webCam_.u.y, webCam_.u.z)) / (z * halfW);
    const float y = dot(d, Vec3(webCam_.v.x, webCam_.v.y, webCam_.v.z)) / (z * webCam_.halfH);
    *s = ImVec2((x + 1.0f) * 0.5f * fbW, (1.0f - y) * 0.5f * fbH);
    return true;
}

// a ray onto the page: (u, v) across and down it, 0..1 on it
bool ForestApp::webHit(const Vec3 &o, const Vec3 &d, float *u, float *v, float *dist) const {
    const Vec3 n = cross(webRight_, webUp_);
    const float dn = dot(d, n);
    if (std::fabs(dn) < 1e-6f) return false;
    const float t = dot(webAt_ - o, n) / dn;
    if (t <= 0.0f) return false;
    const Vec3 q = o + d * t - webAt_;
    *u = dot(q, webRight_) / webW_ + 0.5f;
    *v = 0.5f - dot(q, webUp_) / webH_;
    *dist = t;
    return *u >= 0.0f && *u <= 1.0f && *v >= 0.0f && *v <= 1.0f;
}

void ForestApp::shutdownWeb() {
    webOpen_ = false;
    if (web_) web_->shutdown();
    web_.reset();
    webTex_ = nullptr;
}

// THE PAGE IN A WINDOW, SET OUT AS THE VIDEO EDITOR IS (user 2026-10-31: "make sure that youtube/the internet takes place
// within a window, not the whole screen. make the corners of the window the same circumference as the iphones corners" ->
// "try to make it match how the video editor is set up"): the game dimmed behind (the editor's #vePanel), a row over the
// window -- the page's title, the address, and the editor's pills (back, forward, reload, done) -- and the page itself
// centred under it, its corners an iPhone screen's (55 points, at the game's UI scale), a soft shadow under it. One
// full-screen ImGui window as the editor's: the mouse is ImGui's, so the page is fed from ImGui's own mouse each frame.
namespace {
float s2l(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float alin(float a) { return 1.0f - std::pow(std::clamp(1.0f - a, 0.0f, 1.0f), 2.2f); }
ImU32 lin(uint32_t hex, float a = 1.0f) {   // (videoedit.h's: sRGB hex -> the linear target's colour)
    return ImGui::ColorConvertFloat4ToU32(ImVec4(s2l(float((hex >> 16) & 255) / 255.0f), s2l(float((hex >> 8) & 255) / 255.0f),
                                                 s2l(float(hex & 255) / 255.0f), alin(a)));
}
void softShadow(ImDrawList *dl, ImVec2 a, ImVec2 b, float r, float dy, float blur, float alpha) {
    for (int i = 6; i >= 1; --i) {
        const float k = float(i) / 6.0f, grow = blur * 0.5f * k;
        dl->AddRectFilled(ImVec2(a.x - grow, a.y + dy - grow), ImVec2(b.x + grow, b.y + dy + grow),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(0, 0, 0, alin(alpha * (1.0f - k) * 0.35f + 0.01f))), r + grow);
    }
}
// THE GLASS PILL WITH ITS LED (the [Y] panel's: yGlassBody + yLed) -- the bar's pills and its address box
void webPillGlass(ImDrawList *dl, ImVec2 a, ImVec2 b, float alpha, bool hov) {
    const float h = b.y - a.y, r = 0.5f * h, u = std::max(1.0f, ImGui::GetIO().DisplaySize.y * 0.0141f);
    for (int k = 0; k < 6; ++k) {
        const float st = u * 0.07f, g = st * (float(k) + 0.5f), fk = 1.0f - float(k) / 6.0f;
        dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * fk * fk * alpha)), r + g, 0, st + 0.5f);
    }
    yGlassBody(dl, a, b, r, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, (hov ? 0.90f : 0.80f) * alpha)), h * 0.6f);
    if (hov) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 22), r);
    if (alpha > 0.5f) yLed(dl, a, b, r, u, 1.0f, (a.x + a.y) * 0.0007f);
}
// the editor's pill: lifts under the mouse
bool webPill(const char *id, const char *label, ImVec2 pos, ImVec2 size, bool enabled, float dt) {
    static std::map<std::string, float> lifts;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float u = ImGui::GetFontSize() / 12.0f;
    ImGui::SetCursorScreenPos(pos);
    if (!enabled) ImGui::BeginDisabled();
    const bool pressed = ImGui::InvisibleButton(id, size);
    const bool hov = enabled && ImGui::IsItemHovered();
    if (!enabled) ImGui::EndDisabled();
    float &t = lifts[id];
    t += ((hov ? 1.0f : 0.0f) - t) * std::min(1.0f, dt / 0.05f);
    const float lift = t * 3.0f * u;
    const ImVec2 a(pos.x, pos.y - lift), b(pos.x + size.x, pos.y + size.y - lift);
    const float r = size.y * 0.5f, alpha = enabled ? 1.0f : 0.4f;
    if (t > 0.01f) softShadow(dl, a, b, r, 6.0f * u, 14.0f * u, 0.5f * t);
    // (THE PANEL'S PILLS, NOT GOLD -- user 2026-11-19: "make these pills have the leds instead of the gold outline" +
    //  "give these pills the same design as the ui pills... with some transparency": the tabs' glass (yGlassBody), the
    //  [Y] panel's LED round it, white words)
    webPillGlass(dl, a, b, alpha, hov);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(std::floor(a.x + (size.x - ts.x) * 0.5f), std::floor(a.y + (size.y - ts.y) * 0.5f)),
                IM_COL32(255, 255, 255, int((hov ? 255.0f : 225.0f) * alpha)), label);
    return pressed && enabled;
}
}  // namespace

void ForestApp::drawWebPanel() {
    if (!webOpen_ || !web_) return;
    // THE CURSOR STAYS FREE while it is focused (user 2026-10-31: "free up the cursor so I can use it in the web/youtube"):
    // the console closing, the boot's capture or a menu could take the look back -- not while the page has it
    if (webFocus_ && looking_) setCapture(false);
    const ImGuiIO &io = ImGui::GetIO();
    const float fbW = io.DisplaySize.x, fbH = io.DisplaySize.y;
    const float scale = std::max(1.0f, fbH / 1080.0f);
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);
    // -- the page's pixels: a fixed 16:9 page (the screen's 72% high), only what changed going up --
    const int ph = std::max(64, int(fbH * kWebPageH)), pw = std::max(64, ph * 16 / 9);
    web_->setScale(scale);
    web_->resize(pw, ph);
    {
        int dx = 0, dy = 0, dw = 0, dh = 0, fw = 0, fh = 0;
        if (web_->takeDirty(&webPx_, &dx, &dy, &dw, &dh, &fw, &fh)) {
            if (!webTex_ || webTexW_ != fw || webTexH_ != fh) {
                if (dx == 0 && dy == 0 && dw == fw && dh == fh) {
                    webTex_ = getDevice()->createTexture2D(uint32_t(fw), uint32_t(fh), Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1,
                                                           webPx_.data(), Falcor::ResourceBindFlags::ShaderResource);
                    webTexW_ = fw, webTexH_ = fh;
                }
            } else if (dw > 0 && dh > 0) {
                getRenderContext()->updateSubresourceData(webTex_.get(), 0, webPx_.data(), Falcor::uint3(uint32_t(dx), uint32_t(dy), 0),
                                                          Falcor::uint3(uint32_t(dw), uint32_t(dh), 1));
            }
        }
    }
    // -- THE WINDOW IN THE WORLD: the frame round the page (an iPhone's corners) and the page in it (its own small ones),
    //    each a rounded outline in page units with rings of it in to the middle -- every point a point of the world put on
    //    the screen, so the window leans and shrinks as you walk round it. The rings keep each triangle small: a big one
    //    would bend the page's picture (a triangle's texture runs straight on the screen).
    //    THE FRAME OUTSIDE THE PAGE (user 2026-10-31: "make the window larger but keep the software the same size. the
    //    border are cutting off the content"): the iPhone corners were cut out of the page itself; now the window is the
    //    page plus webFrameX_ / webFrameY_ round it, the big corners in that, the page's own corners webInnerR_ --
    //    WebRec.ps.slang draws the same shape into a recording --
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    auto worldOf = [&](ImVec2 uv) { return webAt_ + webRight_ * ((uv.x - 0.5f) * webW_) + webUp_ * ((0.5f - uv.y) * webH_); };
    constexpr int kRings = 10;
    std::vector<ImVec2> scr, uvs;
    std::vector<uint8_t> ok;
    int nr = 0;
    // one rounded box [u0, u1] x [v0, v1], corner radius ru x rv (page units): its rim + rings into scr / uvs / ok
    auto rounded = [&](float u0, float v0, float u1, float v1, float ru, float rv) {
        std::vector<ImVec2> rim;   // from the top left corner's arc, clockwise on the screen
        constexpr int kArc = 10, kEdge = 12;
        const float cx[4] = {u0 + ru, u1 - ru, u1 - ru, u0 + ru}, cy[4] = {v0 + rv, v0 + rv, v1 - rv, v1 - rv};
        const float a0[4] = {3.14159265f, 4.71238898f, 0.0f, 1.57079633f};
        for (int c = 0; c < 4; ++c) {
            for (int i = 0; i <= kArc; ++i) {
                const float a = a0[c] + 1.57079633f * float(i) / float(kArc);
                rim.emplace_back(cx[c] + std::cos(a) * ru, cy[c] + std::sin(a) * rv);
            }
            const ImVec2 from = rim.back();
            const int n = (c + 1) & 3;
            const ImVec2 to(cx[n] + std::cos(a0[n]) * ru, cy[n] + std::sin(a0[n]) * rv);
            for (int i = 1; i < kEdge; ++i) {
                const float k = float(i) / float(kEdge);
                rim.emplace_back(from.x + (to.x - from.x) * k, from.y + (to.y - from.y) * k);
            }
        }
        nr = int(rim.size());
        const ImVec2 mid(0.5f * (u0 + u1), 0.5f * (v0 + v1));
        scr.assign(size_t(nr) * kRings + 1, ImVec2(0, 0)), uvs.assign(scr.size(), mid), ok.assign(scr.size(), 0);
        ok[0] = webOnScreen(worldOf(mid), fbW, fbH, &scr[0]);
        for (int k = 1; k <= kRings; ++k)
            for (int i = 0; i < nr; ++i) {
                const float f = float(k) / float(kRings);
                const size_t q = 1 + size_t(k - 1) * size_t(nr) + size_t(i);
                uvs[q] = ImVec2(mid.x + (rim[size_t(i)].x - mid.x) * f, mid.y + (rim[size_t(i)].y - mid.y) * f);
                ok[q] = webOnScreen(worldOf(uvs[q]), fbW, fbH, &scr[q]);
            }
    };
    auto fill = [&](bool textured, ImU32 col) {
        if (textured) bg->PushTextureID(reinterpret_cast<ImTextureID>(webTex_.get()));
        auto tri = [&](size_t a, size_t b, size_t c) {
            if (!ok[a] || !ok[b] || !ok[c]) return;
            bg->PrimReserve(3, 3);
            const ImDrawIdx base = ImDrawIdx(bg->_VtxCurrentIdx);
            bg->PrimWriteVtx(scr[a], textured ? uvs[a] : io.Fonts->TexUvWhitePixel, col);
            bg->PrimWriteVtx(scr[b], textured ? uvs[b] : io.Fonts->TexUvWhitePixel, col);
            bg->PrimWriteVtx(scr[c], textured ? uvs[c] : io.Fonts->TexUvWhitePixel, col);
            bg->PrimWriteIdx(base), bg->PrimWriteIdx(ImDrawIdx(base + 1)), bg->PrimWriteIdx(ImDrawIdx(base + 2));
        };
        for (int i = 0; i < nr; ++i) {
            const int j = (i + 1) % nr;
            tri(0, 1 + size_t(i), 1 + size_t(j));
            for (int k = 1; k < kRings; ++k) {
                const size_t a = 1 + size_t(k - 1) * size_t(nr), b = a + size_t(nr);
                tri(a + size_t(i), b + size_t(i), b + size_t(j));
                tri(a + size_t(i), b + size_t(j), a + size_t(j));
            }
        }
        if (textured) bg->PopTextureID();
    };
    // the frame first, then the page on it; the frame's outline kept (the bar sits over it, the rim follows it)
    const float fx = webFrameX_ / webW_, fy = webFrameY_ / webH_;
    rounded(-fx, -fy, 1.0f + fx, 1.0f + fy, webOuterR_ / webW_, webOuterR_ / webH_);
    // (NOT FILLED HERE ANY MORE -- the frame's own pass draws the window behind what stands nearer, drawWebRec(onScreen);
    //  these rings still give the LED its outline and the mouse its page)
    constexpr bool kOverlayFill = false;
    if (kOverlayFill) fill(false, lin(0x0f131a));
    std::vector<uint8_t> okOut = ok;
    std::vector<ImVec2> scrOut = scr;
    const int nrOut = nr;
    rounded(0.0f, 0.0f, 1.0f, 1.0f, webInnerR_ / webW_, webInnerR_ / webH_);
    if (kOverlayFill) fill(webTex_ != nullptr, webTex_ ? IM_COL32_WHITE : lin(0x0f131a));
    scr = std::move(scrOut), ok = std::move(okOut), nr = nrOut;
    // the gold rim round the window (the editor's gold, kGoldDeep -- user 2026-10-31: "also make the outlines gold")
    {
        const size_t o = 1 + size_t(kRings - 1) * size_t(nr);
        std::vector<ImVec2> line;
        bool all = true;
        for (int i = 0; i < nr; ++i) {
            all = all && ok[o + size_t(i)];
            line.push_back(scr[o + size_t(i)]);
        }
        // (...THE PANEL'S LED NOW, where the gold was -- user 2026-11-19: "on the internet panels like youtube and google..
        //  around the edges play the same leds" / "where the gold outlines are": the [Y] panel's light, flowing round
        //  this outline -- yLedPoly, ui/app_gui.cpp; the recording pass keeps its gold rim)
        if (all) yLedPoly(bg, line.data(), int(line.size()), floorf(ImGui::GetIO().DisplaySize.y * 0.0141f), 1.0f, 0.0f);
    }
    const auto W3 = [&](float x, float y) { return webAt_ + webRight_ * x + webUp_ * y; };   // (page plane, metres from its middle)
    const float barH = 0.075f * webH_, barGap = 0.035f * webH_, pillGap = 0.25f * barH;
    const float barYc = 0.5f * webH_ + webFrameY_ + barGap + 0.5f * barH;
    const float barL = -0.5f * webW_ - webFrameX_, barR = 0.5f * webW_ + webFrameX_;
    ImFont *bf = ImGui::GetFont();
    const float textK = 0.42f * barH / std::max(1.0f, bf->FontSize);   // (metres a pixel of the words at the bar's size)
    struct Pill3 { std::vector<ImVec2> pts; ImVec2 c; float hpx; bool ok; };
    // a pill [x0, x1] (metres along the bar) as screen points: its two round ends, 16 points each
    const auto pill3 = [&](float x0p, float x1p) {
        Pill3 pl;
        const float r = 0.5f * barH;
        pl.ok = true;
        for (int k = 0; k <= 16; ++k) {   // the right end, top to bottom
            const float a = -1.57079633f + 3.14159265f * float(k) / 16.0f;
            ImVec2 sp;
            pl.ok = pl.ok && webOnScreen(W3(x1p - r + std::cos(a) * r, barYc - std::sin(a) * r), fbW, fbH, &sp);
            pl.pts.push_back(sp);
        }
        for (int k = 0; k <= 16; ++k) {   // the left end, bottom to top
            const float a = 1.57079633f + 3.14159265f * float(k) / 16.0f;
            ImVec2 sp;
            pl.ok = pl.ok && webOnScreen(W3(x0p + r + std::cos(a) * r, barYc - std::sin(a) * r), fbW, fbH, &sp);
            pl.pts.push_back(sp);
        }
        ImVec2 top, bot;
        pl.ok = pl.ok && webOnScreen(W3(0.5f * (x0p + x1p), barYc), fbW, fbH, &pl.c) &&
                webOnScreen(W3(0.5f * (x0p + x1p), barYc + r), fbW, fbH, &top) && webOnScreen(W3(0.5f * (x0p + x1p), barYc - r), fbW, fbH, &bot);
        pl.hpx = std::sqrt((top.x - bot.x) * (top.x - bot.x) + (top.y - bot.y) * (top.y - bot.y));
        return pl;
    };
    const auto inside = [](const std::vector<ImVec2> &poly, ImVec2 q) {   // (the outline is convex: one side of every edge)
        bool pos = false, neg = false;
        for (size_t k = 0; k < poly.size(); ++k) {
            const ImVec2 a = poly[k], b = poly[(k + 1) % poly.size()];
            const float cr = (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x);
            pos = pos || cr > 0.0f, neg = neg || cr < 0.0f;
        }
        return !(pos && neg);
    };
    // the glass: a fan from the middle, each point's alpha by its height in the pill (clearer toward the top), the LED
    const auto glass3 = [&](ImDrawList *dd, const Pill3 &pl, bool hov) {
        if (!pl.ok || pl.pts.size() < 3) return;
        float ymin = 1e9f, ymax = -1e9f;
        for (const ImVec2 &q : pl.pts) ymin = std::min(ymin, q.y), ymax = std::max(ymax, q.y);
        const float body = hov ? 0.90f : 0.80f;
        const auto col = [&](float y) {
            const float t = std::clamp((y - ymin) / std::max(1.0f, 0.6f * (ymax - ymin)), 0.0f, 1.0f);
            const float a = body * (0.45f + 0.55f * t * t * (3.0f - 2.0f * t));
            return ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, a));
        };
        const int n = int(pl.pts.size());
        const ImVec2 wuv = ImGui::GetFontTexUvWhitePixel();
        dd->PrimReserve(n * 3, n + 1);
        const ImDrawIdx base = ImDrawIdx(dd->_VtxCurrentIdx);
        dd->PrimWriteVtx(pl.c, wuv, col(pl.c.y));
        for (const ImVec2 &q : pl.pts) dd->PrimWriteVtx(q, wuv, col(q.y));
        for (int k = 0; k < n; ++k) {
            dd->PrimWriteIdx(base);
            dd->PrimWriteIdx(ImDrawIdx(base + 1 + k));
            dd->PrimWriteIdx(ImDrawIdx(base + 1 + (k + 1) % n));
        }
        yLedPoly(dd, pl.pts.data(), n, std::max(1.0f, fbH * 0.0141f), 1.0f, 0.0f);
    };
    const auto words3 = [&](ImDrawList *dd, const Pill3 &pl, const char *label, bool hov) {
        if (!pl.ok) return;
        const float fs = std::max(8.0f, 0.42f * pl.hpx);
        const ImVec2 sz = bf->CalcTextSizeA(fs, 1e9f, 0.0f, label);
        dd->AddText(bf, fs, ImVec2(std::floor(pl.c.x - 0.5f * sz.x), std::floor(pl.c.y - 0.5f * sz.y)),
                    IM_COL32(255, 255, 255, hov ? 255 : 225), label);
    };
    // THE BAR WHEN THE PAGE IS LET GO TOO (user 2026-11-19: "when I move the top pills dissapear"): drawn only inside the
    // focused window before -- now the same pills, the address's words on its own, on the background list, nothing to press
    if (!webFocus_) {
        float bxV = barR;
        const auto toolV = [&](const char *label) {
            const float wm = bf->CalcTextSizeA(bf->FontSize, 1e9f, 0.0f, label).x * textK + barH;
            const Pill3 pl = pill3(bxV - wm, bxV);
            bxV -= wm + pillGap;
            glass3(bg, pl, false);
            words3(bg, pl, label, false);
        };
        toolV("done");
        toolV(web_->loading() ? "stop" : "reload");
        toolV("forward");
        toolV("back");
        const Pill3 pl = pill3(barL, std::max(barL + barH * 2.0f, bxV));
        glass3(bg, pl, false);
        if (pl.ok) {
            float lx = 1e9f, rx = -1e9f, ty = 1e9f, by = -1e9f;
            for (const ImVec2 &q : pl.pts) lx = std::min(lx, q.x), rx = std::max(rx, q.x), ty = std::min(ty, q.y), by = std::max(by, q.y);
            const float fsA = std::max(8.0f, 0.42f * pl.hpx);
            bg->PushClipRect(ImVec2(lx + 0.3f * pl.hpx, ty), ImVec2(rx - 0.3f * pl.hpx, by), true);
            bg->AddText(bf, fsA, ImVec2(std::floor(lx + 0.5f * pl.hpx), std::floor(pl.c.y - 0.5f * fsA)), IM_COL32(255, 255, 255, 225),
                        web_->url().c_str());
            bg->PopClipRect();
        }
        return;
    }
    if (!webFocus_) return;   // (let go: the page in the world, nothing of the walk's taken)

    // where the page is on the screen (the bar sits over it)
    float minX = fbW, minY = fbH, maxX = 0.0f;
    for (size_t q = 1; q < scr.size(); ++q)
        if (ok[q]) minX = std::min(minX, scr[q].x), maxX = std::max(maxX, scr[q].x), minY = std::min(minY, scr[q].y);
    const uint32_t mods = (io.KeyShift ? WebPanel::kShift : 0u) | (io.KeyCtrl ? WebPanel::kCtrl : 0u) | (io.KeyAlt ? WebPanel::kAlt : 0u);
    // -- FOCUSED: one full-screen ImGui window, as the video editor's, so the mouse is ImGui's -- the bar over the page
    //    (its title, the address, the editor's pills) and the page fed from ImGui's own mouse --
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(fbW, fbH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    bool f6 = false, esc = false, done = false, letGo = false;
    if (ImGui::Begin("##v2web", nullptr, flags)) {
        ImGui::SetWindowFontScale(scale);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float E = ImGui::GetFontSize(), u = E / 12.0f;
        const float btnH = E + 13.0f * u, gap = 12.0f * u;
        // -- THE BAR IN THE WORLD (user 2026-11-19: "have the pills above the window in 3d space just like the main
        //    window"): the address and the four pills stand on the window's own plane, a gap over its frame -- each
        //    pill's outline a set of world points put on the screen, so the bar leans and shrinks with the window. The
        //    panel's look on each: the glass clearer toward its top, the LED round it, the words upright in the middle --
        (void)minX, (void)minY, (void)maxX;   // (the flat bar's old anchors -- the bar stands in the world now)
        const ImVec2 mp = io.MousePos;
        bool overBar = false;   // (the pointer on one of the bar's pills: its click is the pill's, not a "let go")
        // the pills, right to left from the window's right edge; what is left of the bar is the address
        float bxR = barR;
        const auto tool3 = [&](const char *label) {
            const float wm = bf->CalcTextSizeA(bf->FontSize, 1e9f, 0.0f, label).x * textK + barH;
            const Pill3 pl = pill3(bxR - wm, bxR);
            bxR -= wm + pillGap;
            const bool hov = pl.ok && inside(pl.pts, mp);
            overBar = overBar || hov;
            glass3(dl, pl, hov);
            words3(dl, pl, label, hov);
            return hov && io.MouseClicked[0];
        };
        done = tool3("done");
        if (tool3(web_->loading() ? "stop" : "reload")) web_->reload();
        if (tool3("forward")) web_->forward();
        if (tool3("back")) web_->back();
        {   // THE ADDRESS: its pill in the world, ImGui's own line laid flat over it to be typed in
            const Pill3 pl = pill3(barL, std::max(barL + barH * 2.0f, bxR));
            const bool hov = pl.ok && inside(pl.pts, mp);
            overBar = overBar || hov;
            glass3(dl, pl, hov || webAddrEditing_);
            if (!webAddrEditing_) std::snprintf(webAddr_, sizeof webAddr_, "%s", web_->url().c_str());
            if (pl.ok) {
                float lx = 1e9f, rx = -1e9f;
                for (const ImVec2 &q : pl.pts) lx = std::min(lx, q.x), rx = std::max(rx, q.x);
                // (ITS WORDS AT THE PILL'S SIZE -- user 2026-11-19, the address spilling under its pill: "the top pills of the
                //  internet are bugged still": the line kept the bar's old flat size; now its face is scaled so its
                //  letters are the pills' words' height, 0.42 of the pill on the screen, and its frame just holds them,
                //  centred on the pill's middle)
                const float h = std::max(8.0f, pl.hpx);
                const float fsA = std::max(8.0f, 0.42f * h), baseFs = std::max(1.0f, ImGui::GetFont()->FontSize);
                ImGui::SetWindowFontScale(fsA / baseFs);
                const float padY = std::max(1.0f, 0.12f * fsA), frameH = fsA + 2.0f * padY;
                const float aw = std::max(60.0f, rx - lx - h);
                ImGui::SetCursorScreenPos(ImVec2(lx + 0.5f * h, std::floor(pl.c.y - 0.5f * frameH)));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.5f * frameH);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, padY));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.92f));
                ImGui::SetNextItemWidth(aw);
                if (ImGui::InputText("##webaddr", webAddr_, sizeof webAddr_,
                                     ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                    web_->navigate(webAddress(webAddr_));
                    webAddrEditing_ = false;
                    web_->focus(true);
                }
                if (ImGui::IsItemActivated()) webAddrEditing_ = true;
                if (ImGui::IsItemDeactivated()) webAddrEditing_ = false;
                ImGui::PopStyleColor(5);
                ImGui::PopStyleVar(3);
                ImGui::SetWindowFontScale(scale);   // (the rest of the window as it was)
            }
        }
        // -- the page's mouse: ImGui's, through the camera onto the page --
        float pu = 0.0f, pv = 0.0f, pd = 0.0f;
        bool on = false;
        Vec3 rayO(0.0f, 0.0f, 0.0f), rayD(0.0f, 0.0f, 1.0f);
        if (webCamOk_) {
            const float halfW = webCam_.halfH * fbW / std::max(1.0f, fbH);
            const float sx = io.MousePos.x / fbW * 2.0f - 1.0f, sy = 1.0f - io.MousePos.y / fbH * 2.0f;
            rayD = normalize(Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z) + Vec3(webCam_.u.x, webCam_.u.y, webCam_.u.z) * (sx * halfW) +
                             Vec3(webCam_.v.x, webCam_.v.y, webCam_.v.z) * (sy * webCam_.halfH));
            rayO = Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z);
            on = webHit(rayO, rayD, &pu, &pv, &pd);
        }
        // HOLDING THE RIGHT BUTTON DRAGS THE WINDOW (user 2026-11-21: "let me drag the window with right click... holding right
        // click in the internet and youtube"): pressed on the window -- the page, its frame or the bar over it -- the spot
        // under the pointer is taken hold of, and while the button stays down the window slides in its own plane so that spot
        // stays under the pointer; let go, it stays there. The right button is the drag's now, never the page's
        static bool sWebDrag = false;
        static Vec3 sWebGrab(0.0f, 0.0f, 0.0f);   // (the grabbed spot, from the window's middle)
        {
            const Vec3 n = cross(webRight_, webUp_);
            const float dn = dot(rayD, n);
            const float t = std::fabs(dn) > 1e-6f ? dot(webAt_ - rayO, n) / dn : -1.0f;
            const bool planeOk = webCamOk_ && t > 0.0f;
            const Vec3 hitP = rayO + rayD * t;
            const bool onWinNow = planeOk && pu >= -webFrameX_ / webW_ && pu <= 1.0f + webFrameX_ / webW_ &&
                                  pv >= -webFrameY_ / webH_ - 0.25f && pv <= 1.0f + webFrameY_ / webH_;   // (the bar over it too)
            if (!sWebDrag && io.MouseClicked[1] && onWinNow && !webAddrEditing_) sWebDrag = true, sWebGrab = hitP - webAt_;
            if (sWebDrag) {
                if (!io.MouseDown[1]) sWebDrag = false;
                else if (planeOk) webAt_ = hitP - sWebGrab;
            }
        }
        const bool free = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered();
        const bool in = on && free;
        const int mx = std::clamp(int(pu * float(pw)), 0, pw - 1), my = std::clamp(int(pv * float(ph)), 0, ph - 1);
        static bool wasIn = false, held[3] = {false, false, false};
        static int lastX = -1, lastY = -1;
        if (in && (mx != lastX || my != lastY)) web_->mouseMove(mx, my, mods), lastX = mx, lastY = my;
        if (!in && wasIn) web_->mouseLeave(), lastX = lastY = -1;
        for (int bt = 0; bt < 2; ++bt) {   // (left and middle -- the right button drags the window, above)
            const int ib = bt == 0 ? 0 : bt == 1 ? 2 : 1;   // (ImGui: 0 left, 1 right, 2 middle -> ours: 0 left, 1 middle, 2 right)
            if (in && io.MouseClicked[ib]) {
                held[bt] = true;
                web_->mouseButton(mx, my, bt, false, mods);
                if (bt == 0) webAddrEditing_ = false, web_->focus(true);
            }
            if (held[bt] && io.MouseReleased[ib]) held[bt] = false, web_->mouseButton(mx, my, bt, true, mods);
        }
        // THE WHEEL SIZES THE WINDOW (user 2026-11-19: "using the scroll wheel when the internet/youtube is open... let it
        // make the window smaller/bigger"): a notch 10%, its middle where it is, 0.4..3x the size it opened at -- the
        // page's own pixels as they were; SHIFT + the wheel scrolls the page as the wheel did
        // (...THE WHEEL IS THE PAGE'S AGAIN, user 2026-11-19: "remove the scrolling feature to make the window smaller.. I cant
        //  scroll in the internet" -- the window's size stays as it opened)
        if (in && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
            web_->mouseWheel(mx, my, int(io.MouseWheelH * 120.0f), int(io.MouseWheel * 120.0f), mods);
        wasIn = in;
        // A CLICK OFF THE PAGE LETS IT GO: back to the walk, the page left up in the world
        // (off the WINDOW, its frame included -- pu / pv run on past the page)
        const bool onWin = webCamOk_ && pd > 0.0f && pu >= -webFrameX_ / webW_ && pu <= 1.0f + webFrameX_ / webW_ &&
                           pv >= -webFrameY_ / webH_ && pv <= 1.0f + webFrameY_ / webH_;
        letGo = !onWin && free && !overBar && io.MouseClicked[0];
        // -- THE PAGE'S KEYS, FROM IMGUI'S (user 2026-10-31: "the keyboard doesnt work in the browser"): Falcor gives every
        //    typed character to ImGui and none to the game (Gui::onKeyboardEvent), so the page takes them here -- the keys
        //    down / up (with ImGui's repeat) and the characters typed this frame -- unless the address is being typed.
        //    F6 puts the page away and Esc lets it go from here too: with ImGui holding the keyboard the game never hears them
        f6 = ImGui::IsKeyPressed(ImGuiKey(uint32_t(Input::Key::F6)), false);
        esc = !webAddrEditing_ && ImGui::IsKeyPressed(ImGuiKey(uint32_t(Input::Key::Escape)), false);
        if (!f6 && !esc && !done && !letGo && !webAddrEditing_ && !ImGui::IsAnyItemActive()) {
            static const Input::Key kKeys[] = {
                Input::Key::Space, Input::Key::Escape, Input::Key::Tab, Input::Key::Enter, Input::Key::KeypadEnter,
                Input::Key::Backspace, Input::Key::Insert, Input::Key::Del, Input::Key::Right, Input::Key::Left,
                Input::Key::Down, Input::Key::Up, Input::Key::PageUp, Input::Key::PageDown, Input::Key::Home, Input::Key::End,
                Input::Key::LeftShift, Input::Key::RightShift, Input::Key::LeftControl, Input::Key::RightControl,
                Input::Key::LeftAlt, Input::Key::RightAlt, Input::Key::Comma, Input::Key::Period, Input::Key::Minus,
                Input::Key::Equal, Input::Key::Semicolon, Input::Key::Slash, Input::Key::GraveAccent, Input::Key::LeftBracket,
                Input::Key::Backslash, Input::Key::RightBracket, Input::Key::Apostrophe};
            auto send = [&](Input::Key k) {
                const int vk = vkOf(k);
                if (!vk || k == Input::Key::Escape) return;   // (Esc lets the page go)
                const ImGuiKey ik = ImGuiKey(uint32_t(k));
                if (ImGui::IsKeyPressed(ik, true)) {
                    web_->key(vk, false, mods);
                    if (k == Input::Key::Enter || k == Input::Key::KeypadEnter) web_->character(13, mods);
                }
                if (ImGui::IsKeyReleased(ik)) web_->key(vk, true, mods);
            };
            for (Input::Key k : kKeys) send(k);
            // (W A S D are the walk's unless a text field has the keys -- WebPanel::typingField)
            const bool pageTyping = web_->typingField();
            for (uint32_t c = 'A'; c <= 'Z'; ++c)
                if (pageTyping || (c != 'W' && c != 'A' && c != 'S' && c != 'D')) send(Input::Key(c));
            for (uint32_t c = '0'; c <= '9'; ++c) send(Input::Key(c));
            for (uint32_t f = uint32_t(Input::Key::F1); f <= uint32_t(Input::Key::F12); ++f)
                if (f != uint32_t(Input::Key::F6)) send(Input::Key(f));
            if (!io.KeyCtrl)
                for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
                    if (io.InputQueueCharacters[i] >= 32) {
                        const ImWchar ch = io.InputQueueCharacters[i];
                        const bool walkKey = ch == 'w' || ch == 'a' || ch == 's' || ch == 'd' || ch == 'W' || ch == 'A' || ch == 'S' || ch == 'D';
                        if (pageTyping || !walkKey) web_->character(uint32_t(ch), mods);
                    }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    // (A CLICK OFF THE WINDOW CLOSES IT -- user 2026-11-19: "let me click outside the internet window to close it": it let
    //  the page go and left it standing in the world; Esc still only lets it go)
    // (...NO MORE -- user 2026-11-20: "remove the feature where when clicking off the internet/youtube the window dissapears...
    //  if the player is on the web, they can press esc to remove the web window... the user should be able to click off the
    //  window": a click off it LETS IT GO -- back to the walk, the page left standing -- and ESC puts it away. The [Y]
    //  panel keeps its click-off close)
    if (f6 || done || esc) closeWeb();
    else if (letGo) focusWeb(false);
}

bool ForestApp::webKey(const KeyboardEvent &e) {
    if (!webOpen_ || !web_) return false;
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::F6) {
        closeWeb();
        return true;
    }
    // (ESC PUTS IT AWAY, held or let go -- user 2026-11-20: "they can press esc to remove the web window")
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::Escape && !webAddrEditing_) {
        closeWeb();
        return true;
    }
    if (!webFocus_) return false;   // (let go: the keys are the walk's)
    return true;   // (the page's keys come from ImGui's -- drawWebPanel; none of them is the game's while it has them)
}

// LET GO, A CLICK ON THE PAGE WITH THE CROSSHAIR TAKES IT AGAIN (within 8 m) -- and is the page's click there too
bool ForestApp::webMouse(const MouseEvent &e) {
    if (!webOpen_ || !web_) return false;
    if (webFocus_) return true;   // (the page's mouse comes from ImGui's -- drawWebPanel)
    if (e.type != MouseEvent::Type::ButtonDown || e.button != Input::MouseButton::Left || !webCamOk_) return false;
    float pu = 0.0f, pv = 0.0f, pd = 0.0f;
    if (!webHit(Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z), Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z), &pu, &pv, &pd) ||
        pd > 8.0f) {
        // (let go and standing in the world, a click that is not on it is the game's -- it closed the page until
        //  2026-11-20: "remove the feature where when clicking off the internet/youtube the window dissapears")
        return false;
    }
    focusWeb(true);
    const int mx = int(pu * float(std::max(1, webTexW_))), my = int(pv * float(std::max(1, webTexH_)));
    web_->mouseMove(mx, my, 0u);
    web_->mouseButton(mx, my, 0, false, 0u);
    web_->mouseButton(mx, my, 0, true, 0u);
    return true;
}

// THE WINDOW INTO A RECORDING (see webRecPass_): onto the recording's copy of the frame, through this frame's camera --
// the same frame, page and rim drawWebPanel draws (WebRec.ps.slang)
void ForestApp::drawWebRec(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target, bool onScreen) {
    static bool failed = false;   // (the pass would not build: the takes go on without the window, not the game down)
    if (!webOpen_ || !webTex_ || !webCamOk_ || failed) return;
    try {
    if (!webRecPass_) {
        webRecPass_ = Falcor::FullScreenPass::create(getDevice(), "v1/shaders/WebRec.ps.slang");
        webRecPass_->getState()->setBlendState(alphaBlendState());
        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Point);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Clamp, Falcor::TextureAddressingMode::Clamp,
                             Falcor::TextureAddressingMode::Clamp);
        webSampler_ = getDevice()->createSampler(sd);
    }
    const auto f3 = [](const Vec3 &v) { return Falcor::float3(v.x, v.y, v.z); };
    const auto lin4 = [](uint32_t hex) {
        const auto c = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return Falcor::float4(c(float((hex >> 16) & 255) / 255.0f), c(float((hex >> 8) & 255) / 255.0f), c(float(hex & 255) / 255.0f), 1.0f);
    };
    auto var = webRecPass_->getRootVar();
    auto cb = var["gWebCB"];
    cb["gSize"] = Falcor::float2(float(target->getWidth()), float(target->getHeight()));
    cb["gHalf"] = Falcor::float2(webCam_.halfW, webCam_.halfH);
    cb["gCamPos"] = webCam_.pos;
    cb["gCamU"] = webCam_.u;
    cb["gCamV"] = webCam_.v;
    cb["gCamW"] = webCam_.w;
    cb["gAt"] = f3(webAt_);
    cb["gRight"] = f3(webRight_);
    cb["gUp"] = f3(webUp_);
    cb["gPageM"] = Falcor::float2(webW_, webH_);
    cb["gFrameM"] = Falcor::float2(webFrameX_, webFrameY_);
    cb["gOuterR"] = webOuterR_;
    cb["gInnerR"] = webInnerR_;
    cb["gRimM"] = onScreen ? 0.0f : 0.006f * webH_;   // (on screen the LED is its rim -- drawWebPanel)
    {
        const Falcor::ref<Texture> &dep = tracer_.guideDepth();
        cb["gUseDepth"] = dep ? 1.0f : 0.0f;
        cb["gDepthNear"] = 0.05f;    // (Tracer::kDepthNear -- the guide's projection, render/tracer.h; keep in step)
        cb["gDepthFar"] = 8000.0f;   // (Tracer::kDepthFar)
        cb["gDepthPad"] = 0.0f;
        cb["gDepthSize"] = dep ? Falcor::float2(float(dep->getWidth()), float(dep->getHeight())) : Falcor::float2(1.0f, 1.0f);
        if (dep) var["gDepth"] = dep;
    }
    cb["gGold"] = lin4(0xd2a453);
    cb["gFrameCol"] = lin4(0x0f131a);
    var["gPage"] = webTex_;
    var["gSampler"] = webSampler_;
    webRecPass_->execute(ctx, target);
    } catch (const std::exception &ex) {
        failed = true;
        std::printf("v2: web: the recording's window pass failed (%s) -- takes go on without it\n", ex.what());
        std::fflush(stdout);
    }
}

}  // namespace v2
