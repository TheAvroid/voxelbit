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
    webOpen_ = true;
    webAddrEditing_ = false;
    placeWeb();
    focusWeb(true);
}

void ForestApp::closeWeb() {
    if (!webOpen_) return;
    focusWeb(false);
    webOpen_ = false;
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
    webFrameX_ = webFrameY_ = 0.8f * webOuterR_;   // ...all in the frame round the page...
    webInnerR_ = webOuterR_ - webFrameX_;          // ...whose own corners follow them in (a fifth of theirs)
    webAt_ = eye + w * kOutM;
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
// the editor's pill: lifts and turns gold under the mouse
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
    dl->AddRectFilled(a, b, lin(0x1a2331, alpha), r);
    dl->AddRect(a, b, lin(!enabled ? 0x2a3342 : (hov ? 0xffd76a : 0xd2a453), alpha), r, 0, std::max(1.0f, u));
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(std::floor(a.x + (size.x - ts.x) * 0.5f), std::floor(a.y + (size.y - ts.y) * 0.5f)),
                lin(hov ? 0xffd76a : 0xcfe0f4, alpha), label);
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
    fill(false, lin(0x0f131a));
    std::vector<uint8_t> okOut = ok;
    std::vector<ImVec2> scrOut = scr;
    const int nrOut = nr;
    rounded(0.0f, 0.0f, 1.0f, 1.0f, webInnerR_ / webW_, webInnerR_ / webH_);
    fill(webTex_ != nullptr, webTex_ ? IM_COL32_WHITE : lin(0x0f131a));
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
        if (all) bg->AddPolyline(line.data(), int(line.size()), lin(0xd2a453), ImDrawFlags_Closed, std::max(2.0f, 2.0f * scale));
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
        const float x0 = std::max(8.0f * u, minX), x1 = std::min(fbW - 8.0f * u, std::max(maxX, x0 + 300.0f * u));
        const float y0 = std::max(8.0f * u, minY - gap - btnH);
        // -- the row: the title, the address, the pills (right to left, flush with the page's edge) --
        float bx = x1;
        auto tool = [&](const char *id, const char *label, bool enabled) {
            const float w = ImGui::CalcTextSize(label).x + 28.0f * u;
            bx -= w;
            const bool hit = webPill(id, label, ImVec2(bx, y0), ImVec2(w, btnH), enabled, dt);
            bx -= 8.0f * u;
            return hit;
        };
        done = tool("##webdone", "done", true);
        if (tool("##webreload", web_->loading() ? "stop" : "reload", true)) web_->reload();
        if (tool("##webfwd", "forward", true)) web_->forward();
        if (tool("##webback", "back", true)) web_->back();
        std::string title = web_->title();
        if (title.empty()) title = "web";
        if (title.size() > 40) title = title.substr(0, 38) + "..";
        const ImVec2 ts = ImGui::CalcTextSize(title.c_str());
        const float ty = y0 + (btnH - ts.y) * 0.5f;
        dl->AddText(ImVec2(x0 + 2.0f * u, ty + 2.0f * u), lin(0x000000, 0.5f), title.c_str());
        dl->AddText(ImVec2(x0, ty), lin(0xe8edf4), title.c_str());
        {
            const float ax = x0 + std::min(ts.x, 360.0f * u) + 20.0f * u, aw = std::max(120.0f * u, bx - ax - 4.0f * u);
            if (!webAddrEditing_) std::snprintf(webAddr_, sizeof webAddr_, "%s", web_->url().c_str());
            ImGui::SetCursorScreenPos(ImVec2(ax, y0));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, btnH * 0.5f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f * u, (btnH - E) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, u));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(lin(0x1a2331)));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImGui::ColorConvertU32ToFloat4(lin(0x1f2a3b)));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImGui::ColorConvertU32ToFloat4(lin(0x1f2a3b)));
            ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(lin(0xd2a453)));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(lin(0xcfe0f4)));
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
        }
        // -- the page's mouse: ImGui's, through the camera onto the page --
        float pu = 0.0f, pv = 0.0f, pd = 0.0f;
        bool on = false;
        if (webCamOk_) {
            const float halfW = webCam_.halfH * fbW / std::max(1.0f, fbH);
            const float sx = io.MousePos.x / fbW * 2.0f - 1.0f, sy = 1.0f - io.MousePos.y / fbH * 2.0f;
            const Vec3 d = normalize(Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z) + Vec3(webCam_.u.x, webCam_.u.y, webCam_.u.z) * (sx * halfW) +
                                     Vec3(webCam_.v.x, webCam_.v.y, webCam_.v.z) * (sy * webCam_.halfH));
            on = webHit(Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z), d, &pu, &pv, &pd);
        }
        const bool free = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered();
        const bool in = on && free;
        const int mx = std::clamp(int(pu * float(pw)), 0, pw - 1), my = std::clamp(int(pv * float(ph)), 0, ph - 1);
        static bool wasIn = false, held[3] = {false, false, false};
        static int lastX = -1, lastY = -1;
        if (in && (mx != lastX || my != lastY)) web_->mouseMove(mx, my, mods), lastX = mx, lastY = my;
        if (!in && wasIn) web_->mouseLeave(), lastX = lastY = -1;
        for (int bt = 0; bt < 3; ++bt) {
            const int ib = bt == 0 ? 0 : bt == 1 ? 2 : 1;   // (ImGui: 0 left, 1 right, 2 middle -> ours: 0 left, 1 middle, 2 right)
            if (in && io.MouseClicked[ib]) {
                held[bt] = true;
                web_->mouseButton(mx, my, bt, false, mods);
                if (bt == 0) webAddrEditing_ = false, web_->focus(true);
            }
            if (held[bt] && io.MouseReleased[ib]) held[bt] = false, web_->mouseButton(mx, my, bt, true, mods);
        }
        if (in && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
            web_->mouseWheel(mx, my, int(io.MouseWheelH * 120.0f), int(io.MouseWheel * 120.0f), mods);
        wasIn = in;
        // A CLICK OFF THE PAGE LETS IT GO: back to the walk, the page left up in the world
        // (off the WINDOW, its frame included -- pu / pv run on past the page)
        const bool onWin = webCamOk_ && pd > 0.0f && pu >= -webFrameX_ / webW_ && pu <= 1.0f + webFrameX_ / webW_ &&
                           pv >= -webFrameY_ / webH_ && pv <= 1.0f + webFrameY_ / webH_;
        letGo = !onWin && free && io.MouseClicked[0];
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
            for (uint32_t c = 'A'; c <= 'Z'; ++c) send(Input::Key(c));
            for (uint32_t c = '0'; c <= '9'; ++c) send(Input::Key(c));
            for (uint32_t f = uint32_t(Input::Key::F1); f <= uint32_t(Input::Key::F12); ++f)
                if (f != uint32_t(Input::Key::F6)) send(Input::Key(f));
            if (!io.KeyCtrl)
                for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
                    if (io.InputQueueCharacters[i] >= 32) web_->character(uint32_t(io.InputQueueCharacters[i]), mods);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    if (f6 || done) closeWeb();
    else if (esc || letGo) focusWeb(false);
}

bool ForestApp::webKey(const KeyboardEvent &e) {
    if (!webOpen_ || !web_) return false;
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::F6) {
        closeWeb();
        return true;
    }
    if (!webFocus_) return false;   // (let go: the keys are the walk's)
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::Escape) {
        focusWeb(false);
        return true;
    }
    return true;   // (the page's keys come from ImGui's -- drawWebPanel; none of them is the game's while it has them)
}

// LET GO, A CLICK ON THE PAGE WITH THE CROSSHAIR TAKES IT AGAIN (within 8 m) -- and is the page's click there too
bool ForestApp::webMouse(const MouseEvent &e) {
    if (!webOpen_ || !web_) return false;
    if (webFocus_) return true;   // (the page's mouse comes from ImGui's -- drawWebPanel)
    if (e.type != MouseEvent::Type::ButtonDown || e.button != Input::MouseButton::Left || !webCamOk_) return false;
    float pu = 0.0f, pv = 0.0f, pd = 0.0f;
    if (!webHit(Vec3(webCam_.pos.x, webCam_.pos.y, webCam_.pos.z), Vec3(webCam_.w.x, webCam_.w.y, webCam_.w.z), &pu, &pv, &pd) ||
        pd > 8.0f)
        return false;
    focusWeb(true);
    const int mx = int(pu * float(std::max(1, webTexW_))), my = int(pv * float(std::max(1, webTexH_)));
    web_->mouseMove(mx, my, 0u);
    web_->mouseButton(mx, my, 0, false, 0u);
    web_->mouseButton(mx, my, 0, true, 0u);
    return true;
}

// THE WINDOW INTO A RECORDING (see webRecPass_): onto the recording's copy of the frame, through this frame's camera --
// the same frame, page and rim drawWebPanel draws (WebRec.ps.slang)
void ForestApp::drawWebRec(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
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
    cb["gRimM"] = 0.006f * webH_;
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
