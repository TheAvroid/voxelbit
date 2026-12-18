// ---------------------------------------------------------------------------
// app_gui.cpp -- the BODIES of the ForestApp methods declared in ui/app_gui.inl.
//
// The class is still declared in platform/app.h with ui/app_gui.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "ui/compass.h"   // (gCompassInverted -- the compass above the coords)
#include "render/framewarp.h"   // (the "reflex 2" row -- frameWarpRow)

// JOST'S OWN OUTLINES, for apple.bat's ".net" (user 2026-11-22: "make the .net have the same styling as the download
// button... a dark grey with transparency at the top and have the leds go around each letter of .net"): the LED has to
// run round each letter's real edge, and ImGui keeps only the bitmaps -- so the face's file is read once more here with
// the stb_truetype ImGui ships (static: its own copy, apart from imgui_draw.cpp's)
#pragma warning(push, 0)
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <imstb_truetype.h>
#pragma warning(pop)
#include <vector>

namespace {
struct NetGlyphLines {
    std::vector<std::vector<ImVec2>> runs;   // (closed contours, font units, y up)
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;   // (stbtt's box, font units)
};
std::vector<unsigned char> gNetTtf;   // (at file scope: blink can add these to a running game)
stbtt_fontinfo gNetFont;
int gNetFontState = 0;   // 0 untried, 1 read, -1 missing
NetGlyphLines gNetLines[128];
bool gNetLinesDone[128] = {};
// THE CARD'S SMOOTH SHADOW, cached: the words' coverage blurred, one sample a `gNetShadowStep` px, laid from the card's
// pos.x / baseline by (gNetShadowX0, gNetShadowY0); rebuilt when the layout's size changes
std::vector<float> gNetShadow;
int gNetShadowW = 0, gNetShadowH = 0;
float gNetShadowX0 = 0.0f, gNetShadowY0 = 0.0f, gNetShadowStep = 1.0f, gNetShadowKey[3] = {-1.0f, -1.0f, -1.0f};

const NetGlyphLines *netGlyphLines(const std::string &ttfPath, int cp) {
    if (cp < 0 || cp >= 128) return nullptr;
    if (gNetFontState == 0) {
        gNetFontState = -1;
        if (FILE *f = std::fopen(ttfPath.c_str(), "rb")) {
            std::fseek(f, 0, SEEK_END);
            const long n = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            if (n > 0) {
                gNetTtf.resize(size_t(n));
                if (std::fread(gNetTtf.data(), 1, size_t(n), f) == size_t(n) &&
                    stbtt_InitFont(&gNetFont, gNetTtf.data(), stbtt_GetFontOffsetForIndex(gNetTtf.data(), 0)))
                    gNetFontState = 1;
            }
            std::fclose(f);
        }
    }
    if (gNetFontState != 1) return nullptr;
    NetGlyphLines &g = gNetLines[cp];
    if (!gNetLinesDone[cp]) {
        gNetLinesDone[cp] = true;
        stbtt_GetCodepointBox(&gNetFont, cp, &g.bx0, &g.by0, &g.bx1, &g.by1);
        stbtt_vertex *v = nullptr;
        const int nv = stbtt_GetCodepointShape(&gNetFont, cp, &v);
        ImVec2 at(0.0f, 0.0f);
        for (int i = 0; i < nv; ++i) {
            const ImVec2 p(float(v[i].x), float(v[i].y));
            if (v[i].type == STBTT_vmove) {
                g.runs.emplace_back();
                g.runs.back().push_back(p);
            } else if (!g.runs.empty()) {
                std::vector<ImVec2> &run = g.runs.back();
                if (v[i].type == STBTT_vline) {
                    run.push_back(p);
                } else if (v[i].type == STBTT_vcurve) {   // (quadratic: flattened, 10 steps)
                    const ImVec2 c(float(v[i].cx), float(v[i].cy));
                    for (int k = 1; k <= 10; ++k) {
                        const float t = float(k) / 10.0f, s = 1.0f - t;
                        run.push_back(ImVec2(s * s * at.x + 2.0f * s * t * c.x + t * t * p.x, s * s * at.y + 2.0f * s * t * c.y + t * t * p.y));
                    }
                } else if (v[i].type == STBTT_vcubic) {
                    const ImVec2 c0(float(v[i].cx), float(v[i].cy)), c1(float(v[i].cx1), float(v[i].cy1));
                    for (int k = 1; k <= 14; ++k) {
                        const float t = float(k) / 14.0f, s = 1.0f - t;
                        const float a = s * s * s, b = 3.0f * s * s * t, c = 3.0f * s * t * t, d = t * t * t;
                        run.push_back(ImVec2(a * at.x + b * c0.x + c * c1.x + d * p.x, a * at.y + b * c0.y + c * c1.y + d * p.y));
                    }
                }
            }
            at = p;
        }
        for (std::vector<ImVec2> &run : g.runs)   // (a closed run's last point is its first again: once is enough)
            if (run.size() > 1 && run.back().x == run.front().x && run.back().y == run.front().y) run.pop_back();
        if (v) stbtt_FreeShape(&gNetFont, v);
    }
    return &g;
}
}   // namespace

namespace v2 {
// THE CONSOLE'S LINES TYPED BEFORE (2026-12-08 -- the up arrow, see the console box's callback). Globals: blink
constexpr int kConsoleHist = 64;
char gConsoleHist[kConsoleHist][256] = {};
int gConsoleHistN = 0;    // lines kept so far (the newest at (n - 1) % kConsoleHist)
int gConsoleHistAt = -1;  // how far back the box shows, -1 the line being typed
// THE UNDERWATER PASS'S SWITCHES (user 2026-12-01: "implement 1,3, 4, 5, and 6. put them all on, then put them on the water menu
// with their own toggles" + "when implementing these new features, toggle them on"): the water flags' bits 13..17 -- light
// shafts, the water's colour by depth, the deep bed's mud (the shader's) and the lakebed rocks, the seaweed's variety (the
// trees' -- TreeStream reads this too). Merged every frame by Tracer (render/tracer.cpp); all on to start
// [L]'S CLOUDS PAGE (user 2026-12-07: "can you give me a cloud setting on the l panel. list all the cloud toggles there. this
// sunrim being one, the recent shading work, etc"): the switches that are OFF, one bit each -- BlockyClouds.slang's
// BC_OFF_* (see-through 1, rounded edges 2, combined shapes 4, grow and shrink 8, height variety 16, dark undersides 32,
// sun rim 64, sun shading 128, sky blend 256, fly-through fog 512); render/tracer.cpp sends it. 0: every one on. For the
// session (not saved yet)
uint32_t gBlockyCloudOff = 0;
uint32_t gWaterExtraBits = 0xFE000u;   // (bit 18 the seashells -- the same day; bit 19 the crabs, later the same day; 20 was the sea pickles, removed)
extern char gDeckCallSaid[96];   // (asset.bat's caption of the call just played -- ui/app_room.cpp)
extern double gDeckCallAt;
static constexpr double kDeckCallShowS = 6.0;


extern int gConsoleCaret;   // the T box's caret, for the line in the world (ui/app_hud.cpp)
void v2HelpOpen(bool on);   // ui/app_hud.cpp: the /help list under the T box (Enter on "/help")
bool v2HelpIsOpen();
void yLed(ImDrawList *dl, ImVec2 la, ImVec2 lb, float rIn, float u, float size, float phase);   // (below drawYPanel's helpers; the T box too)
extern float gIconAppleTurnDeg;   // (ui/app_room.cpp: icon.bat's apple turn -- drawVrLPanel's slider)
bool iconViewSave(float tday, float sunDirDeg);   // (ui/app_room.cpp: icon.bat's "save view" -- drawVrLPanel's button)
void yLedPoly(ImDrawList *dl, const ImVec2 *pts, int n, float u, float size, float phase);   // (below: the LED along any closed outline)
// (the modern look's pieces, for [K]'s hand card on water.bat -- all below, with drawYPanel's)
void yGlassBody(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImU32 body, float clearH);
static float yHoverLift(ImGuiID key, bool hov, float u);
static void yHoverMark(bool hov, ImGuiID id);
void yPanelSound(ToolSounds &t, const std::string &dir, int k);
static void yLedFill(ImDrawList *dl, ImVec2 a, ImVec2 b, float phase, float alpha);
static void yKnob(ImDrawList *dl, ImVec2 c, float r, int segments);
// TEST.BAT'S UI (user 2026-12-14: "make the panel white instead of dark grey. keep the transparency. make the sliders red,
// not rainbow. this is on test.bat" + "can you give the ui a glass panel thickness ... the material property of a smooth
// glass panel"): only where V2_BLOCKY_CLOUDS is set -- test.bat's own env. Read each call (no guarded static: blink)
static bool yTestUi() {
    const char *e = std::getenv("V2_BLOCKY_CLOUDS");
    return e && e[0] && e[0] != '0';
}
// ...THE WHITE GLASS ITSELF OFF AGAIN (user 2026-12-14: "restore the panel to the dark panel" + "keep the red sliders"): the
// panels' body and the text inversion (yTestUiInk) are back to the dark glass and white text; the red sliders stay
// (yTestUi above). true here brings the white glass back
static bool yTestWhiteGlass() { return false && yTestUi(); }
// the sliders' red, in place of the LED's four hues: reds that breathe a little as they flow, never toward another hue
static constexpr int kRedRun[5][3] = {{255, 46, 46}, {232, 24, 36}, {255, 78, 64}, {226, 18, 30}, {255, 46, 46}};
// THE TEXT INVERTED FOR THE WHITE GLASS (user 2026-12-14: "inver tthe white text to dark grey. invert the gold text to
// red" / "on test.bat"): once the frame's panels are drawn, every glyph in the glass panels' own windows is recoloured --
// white / pale grey -> dark grey, gold -> red, a dark drop shadow -> white -- each keeping its alpha. Glyphs only: the font
// atlas's vertices that are neither its white pixel (boxes, fills, the LED) nor its baked anti-aliased lines
static void yTestUiInk() {
    ImGuiContext *ctx = ImGui::GetCurrentContext();   // (not GImGui: Falcor's DLL does not export it -- the link fails)
    if (!yTestWhiteGlass() || !ctx) return;
    static const char *const kPanels[] = {"##v2kpanel", "##v2lpanel", "##v2srvpanel", "##v2vrlpanel", "##v2buy",
                                          "settings##y", "tabs##y", "foot##y", "##ydrop1", "##ydrop2"};
    ImGuiContext &g = *ctx;
    ImFontAtlas *atlas = ImGui::GetIO().Fonts;
    const ImTextureID fontTex = atlas->TexID;
    const ImVec2 wuv = atlas->TexUvWhitePixel;
    ImVec4 lines(1e9f, 1e9f, -1e9f, -1e9f);   // (the baked lines' block in the atlas)
    for (const ImVec4 &l : atlas->TexUvLines) {
        lines.x = minf(lines.x, minf(l.x, l.z)), lines.y = minf(lines.y, minf(l.y, l.w));
        lines.z = maxf(lines.z, maxf(l.x, l.z)), lines.w = maxf(lines.w, maxf(l.y, l.w));
    }
    const float eps = 1e-6f;
    std::vector<uint8_t> done;
    for (ImGuiWindow *w : g.Windows) {
        if (!w || !w->Active || !w->DrawList) continue;
        bool ours = false;
        for (const char *n : kPanels) ours = ours || std::strcmp(w->Name, n) == 0;
        if (!ours) continue;
        ImDrawList *dl = w->DrawList;
        done.assign(size_t(dl->VtxBuffer.Size), 0);
        for (const ImDrawCmd &cmd : dl->CmdBuffer) {
            if (cmd.UserCallback || cmd.TextureId != fontTex) continue;
            for (unsigned int e = 0; e < cmd.ElemCount; ++e) {
                const unsigned int ix = unsigned(cmd.IdxOffset + e);
                if (ix >= unsigned(dl->IdxBuffer.Size)) break;
                const unsigned int vi = cmd.VtxOffset + dl->IdxBuffer[int(ix)];
                if (vi >= done.size() || done[vi]) continue;
                done[vi] = 1;
                ImDrawVert &v = dl->VtxBuffer[int(vi)];
                if (fabsf(v.uv.x - wuv.x) < eps && fabsf(v.uv.y - wuv.y) < eps) continue;   // (a box, a fill, the LED)
                if (v.uv.x >= lines.x - eps && v.uv.x <= lines.z + eps && v.uv.y >= lines.y - eps && v.uv.y <= lines.w + eps) continue;
                const int r = int((v.col >> IM_COL32_R_SHIFT) & 0xFFu), gg = int((v.col >> IM_COL32_G_SHIFT) & 0xFFu),
                          b = int((v.col >> IM_COL32_B_SHIFT) & 0xFFu);
                const ImU32 a = v.col & IM_COL32_A_MASK;
                const int hi = std::max(r, std::max(gg, b)), lo = std::min(r, std::min(gg, b));
                if (r > 130 && r >= gg && gg > b && r - b > 60) v.col = a | IM_COL32(214, 28, 34, 0);   // gold -> red
                else if (lo >= 140 && hi - lo < 50) {                                                    // white -> dark grey
                    // (DARKER -- user 2026-12-14: "make the grey text darker" / "this is on test.bat": white at an alpha
                    //  read as a light grey once inverted -- the quiet labels' 150 a pale 59%. Most of the way to solid:
                    //  150 -> ~218, the bright 235 -> ~248, so the hovered row still stands out)
                    const int al = int((v.col >> IM_COL32_A_SHIFT) & 0xFFu);
                    const int al2 = std::min(255, al + int(float(255 - al) * 0.65f));
                    v.col = (ImU32(al2) << IM_COL32_A_SHIFT) | IM_COL32(42, 44, 48, 0);
                }
                else if (hi < 60) v.col = a | IM_COL32(255, 255, 255, 0);                               // shadow -> white
            }
        }
    }
}

// THE KEYBIND PILLS' HOVER, 0..1 per pill (two a row) -- see the keybinds card in
// onGuiRender. At FILE scope, zero-filled, no initializer to run: a static inside
// that function is one blink cannot add to a running game.
static float gKeyEase[128] = {};

void ForestApp::shadowLine(const char *t, const ImVec4 &col) {
    if (!t || !*t) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImU32 ink = IM_COL32(0, 0, 0, 215);
    const float o = 2.0f;
    dl->AddText(ImVec2(p.x - o, p.y), ink, t);
    dl->AddText(ImVec2(p.x + o, p.y), ink, t);
    dl->AddText(ImVec2(p.x, p.y - o), ink, t);
    dl->AddText(ImVec2(p.x, p.y + o), ink, t);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
}

void ForestApp::cardEdge() {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    const ImVec2 s = ImGui::GetWindowSize();
    const float t = kCardEdgePx, h = t * 0.5f;
    // -- OUT FROM UNDER THE INNER CLIP RECT --------------------------
    //
    // (user 2026-09-22: "fix the gradient outlines around the settings
    //  boxes. on the sides it is cut off".)
    //
    // ImGui::Begin PUSHES InnerClipRect, not the window rect, and that
    // rectangle is the window inset by its padding -- sixteen pixels of it
    // on the left and right (styleV2 sets WindowPadding 16,14). So an edge
    // stroked two pixels in from the window was being clipped away down
    // both SIDES while the top and bottom, where the padding is smaller
    // relative to the stroke, survived. That asymmetry is the report.
    //
    // The watermark meets the same thing and answers it the same way -- see
    // the PushClipRectFullScreen where the copyright ring is drawn, which
    // reaches further left than the cursor its window sized itself around.
    //
    // THE WINDOW RECT, NOT THE SCREEN. A card may be dragged half off the
    // edge of the display and its edge should go with it; clipping to the
    // window is what the border always wanted and never had.
    dl->PushClipRect(p, ImVec2(p.x + s.x, p.y + s.y), false);
    const int v0 = dl->VtxBuffer.Size;
    // -- THE ROUNDING HAS TO BE INSET WITH THE RECTANGLE --------------
    //
    // (user 2026-09-22: "the outline of the ui is not reaching all of the
    //  ui box. theres an edge poking outside the gold outline. put the
    //  outline on the outter edge of the ui boxes".)
    //
    // AddRect CENTRES ITS STROKE, so a 4 px edge asked for at the window
    // rect would hang half outside it and be clipped to two. That is why
    // the rectangle is inset by half the stroke -- and inset with the SAME
    // corner radius, which is where the fill escaped.
    //
    // TWO ROUNDED RECTANGLES WITH ONE RADIUS ARE NOT CONCENTRIC. Move a
    // corner arc's centre inward by `h` and keep its radius and the arc
    // moves inward by `h` at the sides but pulls AWAY from the true corner
    // on the diagonal -- so the window's own background, drawn at the full
    // rect with the full radius, showed past the gold at all four corners.
    // That is the edge poking out.
    //
    // The inset of a rounded rect by `h` is the rect inset by `h` with the
    // radius reduced by `h`. Done that way the stroke's OUTER boundary is
    // exactly the window rect at exactly the window's rounding -- which is
    // the ask in one line: the outline is on the outer edge of the box.
    const float r = maxf(0.0f, ImGui::GetStyle().WindowRounding - h);
    dl->AddRect(ImVec2(p.x + h, p.y + h), ImVec2(p.x + s.x - h, p.y + s.y - h),
                IM_COL32_WHITE, r, 0, t);
    goldGradient(dl, v0, p.y, p.y + s.y);
    dl->PopClipRect();
}

// ---- THE DLSS MODE, ON [Y] BESIDE THE FRAME CAP (user 2026-10-08: "give me the ultra
//      performance mode in the dlss settings. put those settings with the frame cap on
//      y"). The frame recomputes the traced size from the mode every frame
//      (dlss_.optimalRenderSize), and the tracer hands it to Ray Reconstruction, which
//      rebuilds its feature when it changes. Saved as "dlssmode" when the panel closes.
// A FUNCTION OF ITS OWN, called as one statement, ON PURPOSE: written inline in guiBody
// its block renumbered the function's local scopes, so blink's layout check read a
// static further down (kMarks) as a changed type and refused the reload.
static void dlssModeRow(Gui::Window &cw, DlssQuality &q, bool &picked, Tracer &tracer) {
    Falcor::Gui::DropdownList dl = {{uint32_t(DlssQuality::UltraPerformance), "Ultra Performance"},
                                    {uint32_t(DlssQuality::Performance), "Performance"},
                                    {uint32_t(DlssQuality::Balanced), "Balanced"},
                                    {uint32_t(DlssQuality::Quality), "Quality"},
                                    {uint32_t(DlssQuality::Dlaa), "DLAA"}};
    uint32_t mode = uint32_t(q);
    if (!cw.dropdown("dlss", dl, mode)) return;
    q = DlssQuality(mode);
    picked = true;   // saved from now on -- see Options::dlssQualityPicked
    tracer.setQuality(q);
}

// -- FRAME GENERATION, UNDER THE DLSS MODE ON [Y] (user 2026-10-20: "on the y settings menu, I need you to add frame
//    generation settings. have an off option, 2x, 4x, and 6x") -- DLSS-G's multiplier, applied on the next frame (the
//    frame re-declares it when opt_.frameGen changes -- see slFgAsked_) and saved as "frame_gen". A card that cannot do
//    the pick gets the most it can (Streamline::setFrameGeneration clamps): 4x and 6x need an RTX 50-series. A --fg 3x
//    from the command line is shown while it is the mode. A function of its own for the reason dlssModeRow is.
// ...ONLY WHAT THE CARD CAN DO (user 2026-10-20: "dont let the player select 4x/6x frame generation if they only have
// a 4000 series card"): `maxGen` is DLSS-G's own numFramesToGenerateMax (Streamline::maxGeneratedFrames) -- 1 on an
// RTX 40 (2x), 3 for 4x, 5 for 6x, 0 with no frame generation at all -- and a multiplier past it is not offered.
// ...EVERY STEP, 2x TO 6x (user 2026-10-30: "make sure 2, 3, 4, 5, 6x frame gen are all listed"), in order. On this
// PC's 4070 the MFG Unlock addon (ReShade) raises maxGen to 5, so all five show.
static void frameGenRow(Gui::Window &cw, FrameGen &fg, bool &picked, bool &given, int maxGen) {
    Falcor::Gui::DropdownList dl = {{uint32_t(FrameGen::Off), "off"}};
    for (FrameGen f : {FrameGen::On2x, FrameGen::On3x, FrameGen::On4x, FrameGen::On5x, FrameGen::On6x})
        if (maxGen >= frameGenExtraFrames(f) || fg == f) dl.push_back({uint32_t(f), frameGenName(f)});
    uint32_t mode = uint32_t(fg);
    if (!cw.dropdown("frame generation", dl, mode)) return;
    fg = FrameGen(mode);
    picked = given = true;   // saved from now on, and the per-card raise at load leaves it alone
}

// -- REFLEX 2 (FRAME WARP) ON AND OFF, UNDER FULLSCREEN (user 2026-12-16: "put a reflex 2 toggle in the esc menu" / "so I
//    can see the game with and without it"): render/framewarp.h's dev test, so only where V2_FRAMEWARP=1 (test.bat) and
//    never in the players' build; live, not saved. A FUNCTION OF ITS OWN, called as one statement, for dlssModeRow's
//    reason: a new block inline in drawYPanel renumbers its scopes, and blink then reads its kTab static as changed.
//    `label` and `switchAt` are drawYPanel's own row pieces, so the row looks like the fps and fullscreen rows above it.
template <class Label, class Switch>
static void frameWarpRow(const Label &label, const Switch &switchAt, float u, float W, float rh, bool playerBuild) {
    if (playerBuild || !framewarpWanted()) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    label(p, "reflex 2", false);
    const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
    bool on = framewarpOn();
    if (switchAt("framewarp", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), on)) framewarpSetOn(on);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
    ImGui::Dummy(ImVec2(W, 0.0f));
}

#if V2_LIVE
// Guarded like the frame -- see onFrameRender in app_frame.cpp
void ForestApp::onGuiRender(Gui *pGui) {
    struct Call { ForestApp *app; Gui *gui; } call{this, pGui};
    if (!v2::liveGuardedCall([](void *p) { auto *c = static_cast<Call *>(p); c->app->guiBody(c->gui); }, &call))
        v2::liveFaultCaught("menus");
}

void ForestApp::guiBody(Gui *pGui) {
#else
void ForestApp::onGuiRender(Gui *pGui) {
#endif
    struct TestUiInk { ~TestUiInk() { yTestUiInk(); } } testUiInk;   // (test.bat: the panels' text inverted, after all of them -- every return)
    if (opt_.outGiven) return;
    // THE READOUT IS ONE NUMBER.
    //
    // It used to carry the resolutions, the denoiser mode, the clock, the
    // chunk and triangle counts and a line of key hints -- which is a
    // developer's console pinned over a wood you are trying to look at.
    // Everything it said is still available and better placed: the sizes
    // and the mode are rows in the settings menu that owns them, the clock
    // is in the sky, the counts are in --stats, and the keys are on F1.
    // THE READOUT STAYS TOP-LEFT while the menu is centred, and v2 gives
    // the reason: this number is read WHILE MOVING, and a number that
    // follows the crosshair around is a number in the way.
    const float fbW = float(getTargetFbo()->getWidth());
    const float fbH = float(getTargetFbo()->getHeight());
    // A CLEAN SCREEN WHILE A TAKE RECORDS (user 2026-11-17: "when... the player hits enter to record... remove the fps and
    // latency and also remove the recording box with the held and dropped text. remove the cinema from the top center.
    // remove any coords. then when hitting the enter button again to stop the recording... everything can come back"):
    // the take is the window as the screen shows it (recorder.h screenHwnd), so whatever is drawn here is in the video.
    // Off while recording: the frame rate and latency, the REC / held / dropped box, the cinema word, the compass with its
    // coordinates and the place name. Back the frame the take stops.
    // (OBS's takes counted here too, 11-22 -- OBS is out of the game since 2026-11-23)
    const bool recClean = recorder_.recording();

    // THE FACE FIRST, AND NOTHING ELSE ON THE FRAME THAT BAKES IT. The
    // window is what decides the size, so this cannot be done at load
    // time; see bakePx3 for why the frame is then given up.
    if (bakePx3(pGui, fbH)) return;

    // THE BUY PANEL, AND NOTHING ELSE while the game is not yet paid for -- see drawBuyPanel
    if (drawBuyPanel(pGui, fbW, fbH)) return;

    // THE VIDEO EDITOR, AND NOTHING ELSE. It covers the screen and dims the
    // game, so a readout or a crosshair drawn after it would sit on top of
    // a modal; drawn before it they would only be dimmed clutter.
    if (videoEdit_.isOpen()) {
        // IN THE MAIN UI'S TYPE (user 2026-11-22: "update and modernize the video editor with the main ui's styling"):
        // Jost, the ESC panel's face (yFont_), the pixel face only when it was never baked
        ImFont *veFace = yFont_ ? yFont_ : px3_;
        px3Font face(veFace);
        const float scale = veFace ? 1.0f : v2FontPx(fbH) / maxf(1.0f, ImGui::GetFontSize());
        videoEdit_.draw(fbW, fbH, scale);
        if (videoEdit_.wantsClose()) closeVideoEditor();
        return;
    }

    // CINEMA: the one word, and nothing else -- see ui/app_cinema.inl. The
    // pause menu and the console still draw when opened: you cannot use a
    // thing you cannot see.
    if (cinema_ && !menuOpen_ && !consoleOpen_ && !pauseOpen_) {
        // APPLE.BAT'S END CARD: a clean frame -- nothing over it but VOXELBIT.NET UNDER THE APPLE (user 2026-11-21:
        // "underneath the apple display the word voxelbit.net in the modern text"): the website's own type -- Jost Medium,
        // capitals, tracked (yBigFont_, the zombie banner's) -- in a soft charcoal, centred under the apple's foot as the
        // camera sees it, coming up once it has landed and going with the take's white at the end
        // (NOT IN ICON.BAT'S ROOM -- user 2026-12-02: "remove the voxelbit.net text"; V2_ICON_ROOM, see app_room.cpp iconRoom)
        static const bool kIconRoom = std::getenv("V2_ICON_ROOM") != nullptr;
        if (deckApple() && !kIconRoom) {
            ImFont *face = yBigFont_ ? yBigFont_ : yFont_;
            if (face && appleCamOn_ && appleT0Ms_ >= 0.0 && fbW > 0 && fbH > 0) {
                static const float loopS = [] {
                    const char *e = std::getenv("V2_APPLE_LOOP");
                    return e ? std::max(5.0f, float(std::atof(e))) : 12.0f;   // (publishDeckApple's kAppleLoopS)
                }();
                const float tAll = float((simMs_ - appleT0Ms_) * 0.001);
                const float t = tAll < 0.0f ? -1.0f : std::fmod(tAll, loopS);
                const float in = clampf((t - 2.9f) / 0.9f, 0.0f, 1.0f), out = clampf((t - (loopS - 0.9f)) / 0.6f, 0.0f, 1.0f);
                const float alpha = in * in * (3.0f - 2.0f * in) * (1.0f - out);
                if (alpha > 0.002f) {
                    // where the apple's foot is on the screen (the camera's own basis, apple.bat's vertical fov)
                    const Vec3 at = World::stageCentre();
                    const Vec3 f = normalize(appleCamDir_), r = normalize(cross(f, Vec3(0.0f, 1.0f, 0.0f))), u = cross(r, f);
                    const Vec3 v = at - appleCamPos_;
                    const float depth = std::max(0.1f, dot(v, f)), halfH = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f);
                    const float sy = 0.5f * float(fbH) * (1.0f - dot(v, u) / (depth * halfH));
                    // "voxelbit" AS THE WEBSITE'S PIXEL WORDMARK (user 2026-11-21: "replace the voxelbit word with the same pixel
                    // word on the website when it says voxelbit presents"): #vb-logo's own 62 cells (index.html -- 32 x 5, red
                    // "voxel", lime "bit", each cell its shade), sized as the site sizes it in that line: a cell 0.1765 em, so the
                    // small letters (4 cells) stand as tall as the capitals and l, b, t rise one over, feet on the baseline; a
                    // little air between letters as the tracked caps have. Then ".NET" in the LED Jost after it
                    struct VbCell { int c, r; unsigned rgb; };
                    static const VbCell kVb[] = {
                        {0, 1, 0xf6787e}, {0, 2, 0xec6a70}, {0, 3, 0xe25c62}, {0, 4, 0xd94e54}, {1, 4, 0xd04047}, {2, 3, 0xd04047},
                        {3, 1, 0xd94e54}, {3, 2, 0xd04047}, {5, 2, 0xec6a70}, {5, 3, 0xe25c62}, {6, 1, 0xec6a70}, {6, 4, 0xd04047},
                        {7, 1, 0xe25c62}, {7, 4, 0xc63239}, {8, 2, 0xd04047}, {8, 3, 0xc63239}, {10, 1, 0xf6787e}, {10, 4, 0xd94e54},
                        {11, 2, 0xe25c62}, {11, 3, 0xd94e54}, {12, 2, 0xd94e54}, {12, 3, 0xd04047}, {13, 1, 0xd94e54}, {13, 4, 0xbc242b},
                        {15, 2, 0xec6a70}, {15, 3, 0xe25c62}, {16, 1, 0xec6a70}, {16, 2, 0xe25c62}, {16, 4, 0xd04047}, {17, 1, 0xe25c62},
                        {17, 2, 0xd94e54}, {17, 4, 0xc63239}, {18, 1, 0xd94e54}, {18, 2, 0xd04047}, {18, 4, 0xbc242b}, {20, 0, 0xff868c},
                        {20, 1, 0xf6787e}, {20, 2, 0xec6a70}, {20, 3, 0xe25c62}, {20, 4, 0xd94e54}, {22, 0, 0xe0ffa8}, {22, 1, 0xcbf295},
                        {22, 2, 0xb7e682}, {22, 3, 0xa2d96e}, {22, 4, 0x8ecc5b}, {23, 1, 0xb7e682}, {23, 4, 0x7abf48}, {24, 1, 0xa2d96e},
                        {24, 4, 0x65b335}, {25, 2, 0x7abf48}, {25, 3, 0x65b335}, {27, 0, 0xe0ffa8}, {27, 2, 0xb7e682}, {27, 3, 0xa2d96e},
                        {27, 4, 0x8ecc5b}, {29, 1, 0xcbf295}, {30, 0, 0xcbf295}, {30, 1, 0xb7e682}, {30, 2, 0xa2d96e}, {30, 3, 0x8ecc5b},
                        {31, 1, 0xa2d96e}, {31, 4, 0x65b335}};
                    static const int kLetter0[8] = {0, 5, 10, 15, 20, 22, 27, 29};   // (where each letter starts, cells)
                    auto letterOf = [](int col) { int k = 0; while (k < 7 && col >= kLetter0[k + 1]) ++k; return k; };
                    const float px = std::max(20.0f, 0.04725f * float(fbH));   // (4.7% of the frame's height -- user 2026-11-21: 4.2% -> 50% bigger -> 25% smaller)
                    // (THE SAME SIZE AS ".NET" -- user 2026-11-21: "shrink the voxelbit text to be the same size as the .net
                    //  text": the cell was 0.1765 of the face's size, but ImGui sizes a face by its whole line, not its em, so
                    //  Jost's capitals stand ~0.48 of it and the wordmark came out half again too big. Now measured off the
                    //  face's own N: the small letters' 4 cells are its capital height exactly, the feet on its baseline)
                    const float fs = px / std::max(1.0f, face->FontSize);
                    // ".net" IN THE MODERN TYPE, LOWER CASE, GREY (user 2026-11-21: "have .net be the modern text" -- it was the
                    // wordmark's pixels; before that "make the net lowercase" and "keep it grey.. make sure it also has a
                    // gradient"): Jost Medium (this face) with n, e, t pointed back at their own lower-case glyphs for this line
                    // (the face maps a..z to its capitals -- app_hud's yFont_), put back after; sized so its n stands as tall as
                    // the mark's small letters (4 cells) -- the mark's l, b, t rise one cell over, as a t's ascender does; feet
                    // on one baseline; a grey from a mid grey at its top to the dark grey the .net was, down each letter; the dot
                    // evenly between the mark's t and the n (the same ink gap either side of it, measured off the glyphs)
                    const char *word = ".net";
                    auto lowerGlyph = [&](ImWchar c) -> int {
                        for (int gi = 0; gi < face->Glyphs.Size; ++gi)
                            if (face->Glyphs[gi].Codepoint == unsigned(c)) return gi;
                        return -1;
                    };
                    static const ImWchar kLow[3] = {'n', 'e', 't'};
                    ImWchar savedIdx[3] = {};
                    float savedAdv[3] = {};
                    bool swapped[3] = {};
                    for (int k = 0; k < 3; ++k) {
                        const ImWchar c = kLow[k];
                        const int gi = lowerGlyph(c);
                        if (gi < 0 || face->IndexLookup.Size <= int(c) || face->IndexAdvanceX.Size <= int(c)) continue;
                        savedIdx[k] = face->IndexLookup[c], savedAdv[k] = face->IndexAdvanceX[c];
                        face->IndexLookup[c] = ImWchar(gi), face->IndexAdvanceX[c] = face->Glyphs[gi].AdvanceX;
                        swapped[k] = true;
                    }
                    // THE MARK'S SIZE KEPT (as tall as the capitals were -- "...the same hiehgt as net")
                    const ImFontGlyph *gN = face->FindGlyph('N');   // (still the capital: N is not swapped)
                    const float capH = gN ? (gN->Y1 - gN->Y0) * fs : 0.48f * px;
                    const float cell = 0.2f * capH, air = 0.7f * cell;
                    // ...AND .net's SIZE OFF IT: its n's height (x-height) = the mark's 4 small cells
                    const ImFontGlyph *gn = face->FindGlyph('n');
                    const float xHatPx = gn ? (gn->Y1 - gn->Y0) * fs : 0.34f * px;
                    const float pxNet = px * (4.0f * cell) / std::max(1.0f, xHatPx), fsNet = pxNet / std::max(1.0f, face->FontSize);
                    // .net SPACED AS THE MARK IS (user 2026-11-22: "move the .net letters closer together to match the voxelbit
                    // lettering spacing"): the mark's letters stand one empty cell plus the air apart, ink to ink -- so do
                    // .net's, and the dot after the mark's t; the face's own tracked advances no longer set it
                    const float gap = cell + air;
                    const ImFontGlyph *ng[8] = {};
                    int nNet = 0;
                    float netInkW = 0.0f;
                    for (int k = 0; word[k] && k < 8; ++k) {
                        ng[k] = face->FindGlyph(ImWchar(word[k]));
                        if (ng[k]) netInkW += (ng[k]->X1 - ng[k]->X0) * fsNet, ++nNet;
                    }
                    netInkW += gap * float(std::max(0, nNet - 1));
                    auto colX = [&](int col) { return float(col) * cell + float(letterOf(std::min(col, 31))) * air; };
                    const float markW = colX(31) + cell;
                    const float allW = markW + gap + netInkW;
                    // (A LITTLE LOWER -- user 2026-11-21: "move it slightly lower on the screen"; was 4.5% under the foot)
                    const ImVec2 pos(0.5f * (float(fbW) - allW), sy + 0.075f * float(fbH));
                    const float base = pos.y + (gN ? gN->Y1 * fs : face->Ascent * fs);   // (the baseline)
                    // .net's line top, so its baseline is the mark's (its n's foot on the baseline); each letter's pen
                    const float netY = base - (gn ? gn->Y1 * fsNet : face->Ascent * fsNet);
                    float penAt[8] = {};
                    {
                        float inkL = pos.x + markW + gap;
                        for (int k = 0; word[k] && k < 8; ++k) {
                            if (!ng[k]) continue;
                            penAt[k] = inkL - ng[k]->X0 * fsNet;
                            inkL = penAt[k] + ng[k]->X1 * fsNet + gap;
                        }
                    }
                    ImDrawList *dl = ImGui::GetBackgroundDrawList();
                    auto cellAt = [&](int c, int r, ImU32 col, float ox, float oy) {
                        const float x = pos.x + colX(c), y = base - float(5 - r) * cell;
                        dl->AddRectFilled(ImVec2(x + ox, y + oy), ImVec2(x + ox + cell + 0.5f, y + oy + cell + 0.5f), col);
                    };
                    const std::string ttf = asset("game/assets/fonts/Jost-Medium.ttf");
                    netGlyphLines(ttf, '.');   // (the face's file read, once)
                    const float sTT = gNetFontState == 1 ? stbtt_ScaleForPixelHeight(&gNetFont, face->FontSize) : 0.0f;
                    // THE SHADOW, SMOOTH (user 2026-11-22: "the drop shadow is still using pixels... remove the pixels as the
                    // drop shadow and make it a smooth drop shadow" -- it was each cell's square, blurred a little, and .net's
                    // letters laid round): the words' own coverage -- the mark's cells and .net's glyphs, rasterised off the
                    // face's outlines -- in a mask a sample every ~1.25 px, Gaussian-blurred (sigma half a cell), drawn as one
                    // mesh whose vertex alphas carry it, so the edge has no steps; close, down and right as before. Built
                    // once and kept (it only changes when the card's size does)
                    {
                        const float sx = 0.025f * px, sdy = 0.035f * px, sigma = 0.5f * cell;
                        const float pad = 3.0f * sigma + 1.0f;
                        const float bx0 = -pad, bx1 = allW + pad, by0 = -6.5f * cell - pad, by1 = 1.5f * cell + pad;   // (from pos.x / base)
                        if (gNetShadow.empty() || fabsf(gNetShadowKey[0] - cell) > 1e-3f || fabsf(gNetShadowKey[1] - pxNet) > 1e-3f ||
                            fabsf(gNetShadowKey[2] - allW) > 1e-3f) {
                            float step = 1.25f;
                            while (((bx1 - bx0) / step + 1.0f) * ((by1 - by0) / step + 1.0f) > 16000.0f) step *= 1.15f;
                            const int W = int(ceilf((bx1 - bx0) / step)) + 1, H = int(ceilf((by1 - by0) / step)) + 1;
                            std::vector<float> m(size_t(W) * size_t(H), 0.0f);
                            const auto boxIn = [&](float rx0, float ry0, float rx1, float ry1) {   // (a box's area share per sample)
                                const int i0 = std::max(0, int(floorf((rx0 - bx0) / step - 0.5f))), i1 = std::min(W - 1, int(ceilf((rx1 - bx0) / step + 0.5f)));
                                const int j0 = std::max(0, int(floorf((ry0 - by0) / step - 0.5f))), j1 = std::min(H - 1, int(ceilf((ry1 - by0) / step + 0.5f)));
                                for (int j = j0; j <= j1; ++j) {
                                    const float cy = by0 + float(j) * step;
                                    const float oy = std::max(0.0f, std::min(ry1, cy + 0.5f * step) - std::max(ry0, cy - 0.5f * step)) / step;
                                    if (oy <= 0.0f) continue;
                                    for (int i = i0; i <= i1; ++i) {
                                        const float cx = bx0 + float(i) * step;
                                        const float ox = std::max(0.0f, std::min(rx1, cx + 0.5f * step) - std::max(rx0, cx - 0.5f * step)) / step;
                                        float &cv = m[size_t(j) * size_t(W) + size_t(i)];
                                        cv = std::min(1.0f, cv + ox * oy);
                                    }
                                }
                            };
                            for (const VbCell &q : kVb) {
                                const float rx = colX(q.c), ry = -float(5 - q.r) * cell;
                                boxIn(rx, ry, rx + cell, ry + cell);
                            }
                            if (sTT > 0.0f) {
                                const float sm = sTT * fsNet / step;
                                for (int k = 0; word[k] && k < 8; ++k) {
                                    const NetGlyphLines *lines = ng[k] ? netGlyphLines(ttf, word[k]) : nullptr;
                                    if (!lines) continue;
                                    const float offX = ng[k]->X0 - floorf(float(lines->bx0) * sTT), offY = ng[k]->Y0 - floorf(-float(lines->by1) * sTT);
                                    const float ox = penAt[k] - pos.x + offX * fsNet, oy = (netY - base) + offY * fsNet;   // (its origin)
                                    int w = 0, h = 0, xo = 0, yo = 0;
                                    unsigned char *bm = stbtt_GetCodepointBitmap(&gNetFont, sm, sm, word[k], &w, &h, &xo, &yo);
                                    if (!bm) continue;
                                    const int i0 = int(lroundf((ox + (float(xo) + 0.5f) * step - bx0) / step));
                                    const int j0 = int(lroundf((oy + (float(yo) + 0.5f) * step - by0) / step));
                                    for (int j = 0; j < h; ++j)
                                        for (int i = 0; i < w; ++i) {
                                            const int mi = i0 + i, mj = j0 + j;
                                            if (mi < 0 || mj < 0 || mi >= W || mj >= H) continue;
                                            float &gv = m[size_t(mj) * size_t(W) + size_t(mi)];
                                            gv = std::max(gv, float(bm[j * w + i]) / 255.0f);
                                        }
                                    stbtt_FreeBitmap(bm, nullptr);
                                }
                            }
                            // the blur: a Gaussian, one way then the other
                            const float sg = std::max(0.5f, sigma / step);
                            const int R = std::max(1, int(ceilf(3.0f * sg)));
                            std::vector<float> ker(size_t(2 * R + 1));
                            float ks = 0.0f;
                            for (int d = -R; d <= R; ++d) ks += ker[size_t(d + R)] = expf(-0.5f * float(d * d) / (sg * sg));
                            for (float &kv : ker) kv /= ks;
                            std::vector<float> tmp(m.size(), 0.0f);
                            for (int j = 0; j < H; ++j)
                                for (int i = 0; i < W; ++i) {
                                    float acc = 0.0f;
                                    for (int d = -R; d <= R; ++d) {
                                        const int ii = i + d;
                                        if (ii >= 0 && ii < W) acc += ker[size_t(d + R)] * m[size_t(j) * size_t(W) + size_t(ii)];
                                    }
                                    tmp[size_t(j) * size_t(W) + size_t(i)] = acc;
                                }
                            for (int j = 0; j < H; ++j)
                                for (int i = 0; i < W; ++i) {
                                    float acc = 0.0f;
                                    for (int d = -R; d <= R; ++d) {
                                        const int jj = j + d;
                                        if (jj >= 0 && jj < H) acc += ker[size_t(d + R)] * tmp[size_t(jj) * size_t(W) + size_t(i)];
                                    }
                                    m[size_t(j) * size_t(W) + size_t(i)] = acc;
                                }
                            gNetShadow.swap(m);
                            gNetShadowW = W, gNetShadowH = H, gNetShadowX0 = bx0, gNetShadowY0 = by0, gNetShadowStep = step;
                            gNetShadowKey[0] = cell, gNetShadowKey[1] = pxNet, gNetShadowKey[2] = allW;
                        }
                        const int W = gNetShadowW, H = gNetShadowH;
                        if (W > 1 && H > 1 && size_t(W) * size_t(H) == gNetShadow.size()) {
                            constexpr float kShadowA = 0.40f;   // (its darkest, where the words are solid)
                            const ImVec2 wuv = ImGui::GetFontTexUvWhitePixel();
                            dl->PrimReserve((W - 1) * (H - 1) * 6, W * H);
                            const ImDrawIdx b0 = ImDrawIdx(dl->_VtxCurrentIdx);
                            for (int j = 0; j < H; ++j)
                                for (int i = 0; i < W; ++i) {
                                    const float sv = gNetShadow[size_t(j) * size_t(W) + size_t(i)];
                                    const int a8 = int(clampf(sv * kShadowA * alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
                                    dl->PrimWriteVtx(ImVec2(pos.x + gNetShadowX0 + float(i) * gNetShadowStep + sx,
                                                            base + gNetShadowY0 + float(j) * gNetShadowStep + sdy),
                                                     wuv, IM_COL32(30, 32, 40, a8));
                                }
                            for (int j = 0; j < H - 1; ++j)
                                for (int i = 0; i < W - 1; ++i) {
                                    const ImDrawIdx q = ImDrawIdx(b0 + j * W + i);
                                    dl->PrimWriteIdx(q), dl->PrimWriteIdx(ImDrawIdx(q + 1)), dl->PrimWriteIdx(ImDrawIdx(q + W + 1));
                                    dl->PrimWriteIdx(q), dl->PrimWriteIdx(ImDrawIdx(q + W + 1)), dl->PrimWriteIdx(ImDrawIdx(q + W));
                                }
                        }
                    }
                    for (const VbCell &q : kVb)
                        cellAt(q.c, q.r, IM_COL32(int(q.rgb >> 16), int((q.rgb >> 8) & 255), int(q.rgb & 255), int(alpha * 255.0f)), 0.0f, 0.0f);
                    // .net AS THE DOWNLOAD PILL'S GLASS (user 2026-11-22: "make the .net have the same styling as the download
                    // button... a dark grey with transparency at the top", then the buy button's rainbow, then "actually make
                    // the .net a dark grey like the download button with transparency at the top"): each letter the pill's
                    // dark glass (yGlassBody's: rgb 1,1,2 at 0.80, 45% of that at the letter's own top easing to all of it
                    // 60% down -- the site's .btn.led) cut by the glyph, in thin rows of the atlas so the clearing is smooth
                    {
                        const ImU32 glassRgb = ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 1.0f)) & ~IM_COL32_A_MASK;
                        dl->PushTextureID(face->ContainerAtlas->TexID);
                        for (int k = 0; word[k] && k < 8; ++k) {
                            const ImFontGlyph *g = ng[k];
                            if (!g || !g->Visible) continue;
                            const float x0 = penAt[k] + g->X0 * fsNet, x1 = penAt[k] + g->X1 * fsNet;
                            const float y0 = netY + g->Y0 * fsNet, y1 = netY + g->Y1 * fsNet;
                            const float clearH = std::max(1.0f, 0.6f * (y1 - y0));
                            constexpr int kRows = 24;
                            dl->PrimReserve(kRows * 6, (kRows + 1) * 2);
                            const ImDrawIdx b0 = ImDrawIdx(dl->_VtxCurrentIdx);
                            for (int i = 0; i <= kRows; ++i) {
                                const float tRow = float(i) / float(kRows), y = y0 + (y1 - y0) * tRow, vRow = g->V0 + (g->V1 - g->V0) * tRow;
                                const float cRow = clampf((y - y0) / clearH, 0.0f, 1.0f);
                                const float aRow = 0.80f * (0.45f + 0.55f * cRow * cRow * (3.0f - 2.0f * cRow)) * alpha;
                                const ImU32 col = glassRgb | (ImU32(clampf(aRow, 0.0f, 1.0f) * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
                                dl->PrimWriteVtx(ImVec2(x0, y), ImVec2(g->U0, vRow), col);
                                dl->PrimWriteVtx(ImVec2(x1, y), ImVec2(g->U1, vRow), col);
                            }
                            for (int i = 0; i < kRows; ++i) {
                                const ImDrawIdx q = ImDrawIdx(b0 + 2 * i);
                                dl->PrimWriteIdx(q), dl->PrimWriteIdx(ImDrawIdx(q + 1)), dl->PrimWriteIdx(ImDrawIdx(q + 3));
                                dl->PrimWriteIdx(q), dl->PrimWriteIdx(ImDrawIdx(q + 3)), dl->PrimWriteIdx(ImDrawIdx(q + 2));
                            }
                        }
                        dl->PopTextureID();
                        // THE LED ROUND EACH LETTER -- OFF (user 2026-11-22: "remove the leds that go around"; true brings it
                        // back): yLedPoly round every contour of the face's outline, placed as ImGui placed the bitmap
                        constexpr bool kNetLedRing = false;
                        if (kNetLedRing && sTT > 0.0f) {
                            const float ledU = 0.21f * pxNet;
                            std::vector<ImVec2> pts;
                            for (int k = 0; word[k] && k < 8; ++k) {
                                const NetGlyphLines *lines = ng[k] && ng[k]->Visible ? netGlyphLines(ttf, word[k]) : nullptr;
                                if (!lines) continue;
                                const float offX = ng[k]->X0 - floorf(float(lines->bx0) * sTT), offY = ng[k]->Y0 - floorf(-float(lines->by1) * sTT);
                                for (const std::vector<ImVec2> &run : lines->runs) {
                                    if (run.size() < 3) continue;
                                    pts.resize(run.size());
                                    for (size_t i = 0; i < run.size(); ++i)
                                        pts[i] = ImVec2(penAt[k] + (run[i].x * sTT + offX) * fsNet, netY + (-run[i].y * sTT + offY) * fsNet);
                                    const int v0 = dl->VtxBuffer.Size;
                                    yLedPoly(dl, pts.data(), int(pts.size()), ledU, 1.0f, -0.18f * float(k));
                                    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
                                        ImDrawVert &vt = dl->VtxBuffer[i];
                                        const ImU32 a8 = ImU32(float((vt.col >> IM_COL32_A_SHIFT) & 0xFFu) * alpha + 0.5f);
                                        vt.col = (vt.col & ~IM_COL32_A_MASK) | (a8 << IM_COL32_A_SHIFT);
                                    }
                                }
                            }
                        }
                    }
                    for (int k = 0; k < 3; ++k)   // (the capitals back, for every other line drawn in this face)
                        if (swapped[k]) face->IndexLookup[kLow[k]] = savedIdx[k], face->IndexAdvanceX[kLow[k]] = savedAdv[k];
                }
            }
            return;
        }
        if (deckVr()) {   // (vr.bat's showcase: its title -- "halo" and its line -- the frame rate, and [Y]'s DLSS panel)
            // (NO TITLE since 2026-11-06 -- user: "remove the text from the screen"; drawVrTitle kept, uncalled)
            const float recY = (recClean || quitting_) ? 12.0f : drawFpsReadout(12.0f, fbH, opt_.showFps, false);
            // (the "bitlense" / "concept" title OFF again -- user 2026-11-06: "remove the text"; drawVrTitle kept, uncalled)
            // REC, as the game's badge says it (user 2026-11-06: "let me record the screen with enter"): a pulsing red
            // REC and the take's length under the frame rate, then "saving" while it is written -- on the foreground
            // list, drawn after the recorder took its frame, so the video never shows it
            if (!recClean && recorder_.busy()) {   // ("saving..." once it stops; nothing while it records -- recClean)
                ImDrawList *dl = ImGui::GetForegroundDrawList();
                if (px3_) ImGui::PushFont(px3_);
                const float pulse = 0.55f + 0.45f * std::sin(float(ImGui::GetTime()) * 4.0f);
                const std::string word = recorder_.recording() ? "REC  " + clockLabel(recorder_.elapsed()) : std::string("saving...");
                const ImVec2 at(12.0f, recY + 4.0f);
                dl->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 150), word.c_str());
                dl->AddText(at, recorder_.recording() ? ImColor(1.0f, 0.30f, 0.30f, pulse) : ImColor(0.85f, 0.85f, 0.88f, 0.9f),
                            word.c_str());
                if (px3_) ImGui::PopFont();
            }
            // ASSETEDITOR.BAT'S TREE, named (--deck-vr-trees): which of the deck's trees, its name and height, and the keys --
            // top right, the asset editor's panel's words, on the foreground list
            // (NOT ON ASSET.BAT since 2026-11-28 -- user: "remove the top right text": [L]'s line-up names and numbers them now;
            //  building.bat's 1 cm deck keeps its label)
            if (vrTrees() && deck1cm()) {
                ImDrawList *dl = ImGui::GetForegroundDrawList();
                if (px3_) ImGui::PushFont(px3_);
                char l1[96], l2[128];
                if (deck1cm()) {   // (building.bat, 2026-11-09: the deck's own .vox list -- see publishDeck1cm)
                    if (deck1cm_.empty()) {
                        std::snprintf(l1, sizeof l1, "BUILDINGS");
                        std::snprintf(l2, sizeof l2, "none found");
                    } else {
                        const Deck1cmTree &t = deck1cm_[size_t(deck1cmAt_)];
                        std::snprintf(l1, sizeof l1, "%s %d / %d   ,  .", t.cell >= 0.05f ? "building" : "tree", deck1cmAt_ + 1, int(deck1cm_.size()));
                        std::snprintf(l2, sizeof l2, "%s   %.1f m", t.label.c_str(), double(t.hM));
                    }
                } else if (deckCow()) {   // (--deck-cow: the animals, , and . to step)
                    std::snprintf(l1, sizeof l1, "animal %d / %d   ,  .", deckAnimal_ + 1, int(deckAnimals_.size()));
                    std::snprintf(l2, sizeof l2, "%s   %s   %.1f m",
                                  deckAnimals_.empty() ? "none" : deckAnimals_[size_t(deckAnimal_)].c_str(),
                                  deckClips_.empty() ? "" : deckClips_[size_t(std::clamp(deckClip_, 0, int(deckClips_.size()) - 1))].name.c_str(),
                                  double(deckCowH_));
                } else if (deckTrees_.empty()) {
                    std::snprintf(l1, sizeof l1, "ASSET EDITOR");
                    std::snprintf(l2, sizeof l2, "the trees are still loading");
                } else {
                    const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
                    std::snprintf(l1, sizeof l1, "tree %d / %d   ,  .", deckTree_ + 1, int(deckTrees_.size()));
                    std::snprintf(l2, sizeof l2, "%s   %.1f m", t.name, double(t.hM));
                }
                const float lh = ImGui::GetFontSize() * 1.35f;
                const bool callShown = deckCow() && gDeckCallAt >= 0.0 && simMs_ * 0.001 - gDeckCallAt < kDeckCallShowS;   // (the take just played)
                for (int k = 0; k < (callShown ? 3 : 2); ++k) {
                    const char *s = k == 0 ? l1 : k == 1 ? l2 : gDeckCallSaid;
                    const ImVec2 sz = ImGui::CalcTextSize(s);
                    const ImVec2 at(fbW - sz.x - 16.0f, 14.0f + lh * float(k));
                    dl->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 150), s);
                    dl->AddText(at, IM_COL32(240, 242, 246, 255), s);
                }
                if (px3_) ImGui::PopFont();
            }
            drawYPanel(pGui, fbW, fbH);   // (every frame: it slides out as it closes -- see drawYPanel's yOpen)
            // (ICON.BAT: the card is up from the start -- its sun and apple sliders, drawVrLPanel; [L] still hides it)
            {
                static bool iconCardOnce = false;
                if (kIconRoom && deckApple() && !iconCardOnce) iconCardOnce = true, vrLPanel_ = true;
            }
            if (vrLPanel_) drawVrLPanel(pGui, fbW, fbH);   // ([L] -- see drawVrLPanel)
            return;
        }
        if (!recClean) drawCinemaLabel(pGui, fbW, fbH);
        drawParrotNote(pGui, fbW > 0 ? float(fbW) : 1280.0f, fbH > 0 ? float(fbH) : 720.0f);
        return;
    }
    // ASSETEDITOR.BAT'S ANIMAL, NAMED, WHILE YOU WALK (the cinema's branch above draws it in cinema): which of them, its
    // name and height, and the keys -- top right, on the foreground list
    if (deckCow() && !recClean && !menuOpen_ && !consoleOpen_) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        if (px3_) ImGui::PushFont(px3_);
        char l1[96], l2[128];
        std::snprintf(l1, sizeof l1, "animal %d / %d   ,  .    c  cinema", deckAnimal_ + 1, int(deckAnimals_.size()));
        std::snprintf(l2, sizeof l2, "%s   %s   %.1f m", deckAnimals_.empty() ? "none" : deckAnimals_[size_t(deckAnimal_)].c_str(),
                      deckClips_.empty() ? "" : deckClips_[size_t(std::clamp(deckClip_, 0, int(deckClips_.size()) - 1))].name.c_str(),
                      double(deckCowH_));
        const float lh = ImGui::GetFontSize() * 1.35f;
        // (THE CALL JUST PLAYED, under the name -- user 2026-11-20: "label out each sound snippet in order on screen so I can
        //  see which sound is which": "call 2 / 4:  jay", for kDeckCallShowS after it -- ui/app_room.cpp, LifeSound::deckCall)
        const bool callShown = gDeckCallAt >= 0.0 && simMs_ * 0.001 - gDeckCallAt < kDeckCallShowS;
        for (int k = 0; k < (callShown ? 3 : 2); ++k) {
            const char *s = k == 0 ? l1 : k == 1 ? l2 : gDeckCallSaid;
            const ImVec2 sz = ImGui::CalcTextSize(s);
            const ImVec2 at(fbW - sz.x - 16.0f, 14.0f + lh * float(k));
            dl->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 150), s);
            dl->AddText(at, IM_COL32(240, 242, 246, 255), s);
        }
        if (px3_) ImGui::PopFont();
    }
    // ...AND [L] ON THE WALKED ANIMAL SHELF (2026-11-28, user: "the l panel isnt working"): the room's panel was drawn only in the
    // cinema's branch above, so on the life shelf -- walked, no cinema -- [L] opened it unseen. Its two shelf buttons here too
    if (deckVr() && vrTrees() && deckCow() && vrLPanel_ && !menuOpen_ && !consoleOpen_) drawVrLPanel(pGui, fbW, fbH);

    // NO TITLE BAR, NO MOVE, NO RESIZE GRIP on either panel. v2 drew its
    // own title and put the panel where it belonged; ImGui's chrome on top
    // of that is a second title over the first and a drag handle for a
    // window that is not meant to be dragged.
    const Gui::WindowFlags kBare = Gui::WindowFlags::AutoResize | Gui::WindowFlags::NoResize;

    // ---- the frame rate ------------------------------------------------
    //
    // NO BOX. The veil is zero, so the window paints nothing and what is on
    // the screen is the number and the number only -- which is what a
    // readout meant to be GLANCED at should be. The panel was buying one
    // thing, contrast, and the shadow below buys it back for two pixels
    // instead of a rectangle: gold over snow or a bright sky is gold you
    // cannot read.
    //
    // TOP LEFT, which is where it began and where it is again (user
    // 2026-09-07). The corner it sits in is the only thing that has moved:
    // it is still the bare number, still gold, still with no panel behind
    // it. Left-aligned it needs no measuring to place -- the corner is the
    // corner -- but the width is still measured, because the recorder's
    // panel has to be told where the readout ends so the two do not stack
    // on top of each other. See `below`.
    // -------------------------------------------------------------------
    // THE WATER PANEL -- `--water-ui`, top right.
    //
    // NO KEY. It was [I], then [O], then [L], and none of them stuck; it is
    // a start-up flag now (user 2026-09-14: "you remove the water panel
    // from l"). See onKeyEvent for the whole of that history.
    //
    // One row per term the water actually does, each a live uniform bit
    // (kWF* in Shared.slang) rather than a rebuild. v1 keeps the same row
    // of switches in its WATER_BAKE and its note is the reason this exists:
    // a panel that cannot speak for every site "is a lie", so every one of
    // these turns off the WHOLE term wherever it is evaluated.
    //
    // TOP RIGHT, AND SET EVERY FRAME. ImGui remembers window positions in
    // an ini between runs, so asking once is not the same as asking.
    // -------------------------------------------------------------------
    // ---- [Y] THE FRAME CAP, AND NOTHING ELSE (user 2026-10-07: "give me a cap
    //      setting on a 2d setting on the y button. thats all that should be there")
    // Frames SHOWN a second through Reflex's limiter -- see Options::fpsCap; it
    // applies on the next frame and is saved as the panel closes. Centred, set every
    // frame for the reason the water panel's corner is.
    // THE T BOX'S LED (user 2026-11-19: "when pressing t... have the led go around the pill"): the panel's LED round the
    // console's grey pill while you type -- the pill is drawn in the frame (Tonemap pillCover, tickConsole3d), centred on
    // the screen, and its size in pixels comes from there (v2ConsolePill); the light goes on the background list, over
    // the frame and under every window. The panel's own unit, so its line is the card's thickness
    // ...THE WHOLE BOX IN THE PANEL'S LOOK NOW (user 2026-11-19: "also make an led go around the box after you type
    // something in" + "change the pixel text to the more modern text that the rest of the ui is using"): drawConsoleBox
    // ...AND IN THE CINEMA TOO (user 2026-12-08: "let the console be able to show even when in cinema mode"): the box, its
    // replies and the /help list; the chat log, the ring's name and the ammo stay off there (drawConsoleBox asks cinema_)
    drawConsoleBox(pGui, fbH);
    drawZombieRoundHud();   // (/zombie's round -- player/app_zombie.cpp)
    drawYPanel(pGui, fbW, fbH);   // ([Y] -- see drawYPanel; every frame: it slides out as it closes)
    // [L]: THE WATER, WIND & LIFE AND WORLD SWITCHES -- one card in the middle, in the settings panel's look (drawLPanel;
    // user 2026-11-22: "modernize our l settings ui to match the main ui" -- the four pixel-font boxes down the right are gone)
    drawLPanel(pGui, fbW, fbH);   // (every frame: it slides out as it closes -- see drawLPanel's lOpen)
    drawServerPanel(pGui, fbW, fbH);   // ([M] in ui.bat only -- V2_SERVER_KEY; returns at once when never opened)

    // -------------------------------------------------------------------
    // THE STACK BADGE'S FOUR NUMBERS, LIVE.
    //
    // (user 2026-09-14: "let me adjust the display number just like how we
    // were able to in v1.")
    //
    // v1 tunes this from a card with exactly four sliders -- SB_K is
    // ['x', 'y', 'size', 'tilt'] -- and these are the same four. Built on
    // the water panel rather than on the settings menu because it is the
    // same KIND of thing: a handful of numbers you move while looking at
    // what they do, not a preference you set once.
    //
    // IT SHOWS THE COUNT IT IS TUNING and forces one if the hand is empty
    // of a stack, because four sliders that move nothing you can see are
    // four sliders nobody can use. v1 does the same -- "empty hand -> tune
    // the axe, the same fallback the pose card takes".
    //
    // NOT PER ITEM, which v1's is. Its badge is a screen-space blit whose
    // right place depends on how the model happens to project; this one
    // hangs off the model's own measured half-width, so the same four
    // numbers frame every tool in the kit. If one item ever needs its own,
    // the shape of it is v1's sbCfgs table.
    // -------------------------------------------------------------------
    // -------------------------------------------------------------------
    // EVERYTHING THAT POSES WHAT IS IN YOUR HAND, ON ONE KEY.
    //
    // (user 2026-09-17: "also let me adjust the aim down sights position in
    // the settings menu. put the hand held item adjustments and the aim
    // down site adjustments all on the k keybind with the stack number
    // positionings. stack the different boxes on the right side above one
    // another.")
    //
    // THREE CARDS, ONE KEY, STACKED DOWN THE RIGHT. They were in two
    // different places and one of them did not exist: the pose rows lived
    // in the settings menu -- which you have to open, which takes the
    // mouse, and which is the wrong shape for a thing you tune while
    // looking at it -- and the stack card was already here on [K]. The
    // sighted pose had no rows at all.
    //
    // WHY THEY ARE NOT ONE WINDOW. Each is bound to something different:
    // the first two to the tool the wheel is on, the third to a badge that
    // may not be drawn at all. Three windows means each can size itself to
    // its own content and be read past -- and the stacking below is the
    // only thing that has to know they are related.
    //
    // THE CURSOR IS THE WHOLE LAYOUT. `stackY` walks down the right edge as
    // each card declares its height, so a card that grows pushes the ones
    // under it and nothing overlaps. ImGui reports a window's size only
    // AFTER its contents are submitted, which is why every card positions
    // itself at the END of its own block -- the same order the water panel
    // and the stack card already used, now with one number carried between
    // them.
    // -------------------------------------------------------------------
    if (stackPanelOpen_) {
        float stackY = 12.0f;
        const float stackGap = 8.0f;

        // ---- 1. THE HAND ITEM'S POSE ---------------------------------
        // ...IN THE MAIN UI'S CLOTHES ON water.bat (user 2026-12-03: "I believe we already have a modern ui for the hand item
        // positionings. adjust the ui on water.bat"): the same rows -- in hand, the six numbers and the size, flip x / y / z,
        // the bow's arrow, copy pose -- on [L]'s dark glass with the LED flowing round it, Jost, [Y]'s LED sliders and pill
        // switch. A slider is dragged as [L]'s, and the WHEEL over one nudges it (shift: a tenth as far) for the last
        // hundredth. V2_HAND_UI=1 (water.bat); V2_WATER_CLOUDS is water.bat's alone too, so the game already running from it
        // shows it without a relaunch. Elsewhere the old card below
        const bool modernHand = std::getenv("V2_HAND_UI") != nullptr || std::getenv("V2_WATER_CLOUDS") != nullptr;
        if (modernHand) {
            // ONE CARD, TWO PILLS OVER IT (user 2026-12-03: "put the stack count and hand item under one panel, with 2 pills
            // above it like the main ui.. condesning like we did on the esc menu"): [L]'s layout -- the title pills centred over
            // one glass card in the middle of the screen, the page shown filled with the LED's colours, the other glass with its
            // LED round it -- and the card AS TALL AS ITS PAGE, easing to it, folding up and dropping down to the new page's
            // height as one is picked (the ESC card's condensing). HAND ITEM: in hand, the six numbers and the size, flip x / y /
            // z, the bow's arrow, copy pose. STACK COUNT (AMMO COUNT on a gun): show a count, its five numbers, defaults, bake.
            // A slider drags as [L]'s and the WHEEL over one nudges it (shift: a tenth as far)
            static int kPage = 0, kShownPage = -1, kLastFrame = -100;
            static float kOpen = 0.0f, kShownH = 0.0f;
            static float kPageH[2] = {0.0f, 0.0f};
            styleV2 style(pGui, px3_, 1.0f, fbH);
            px3Font face(yFont_ ? yFont_ : px3_);
            const float uu = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
            ImFont *font = ImGui::GetFont();
            const float fs = ImGui::GetFontSize() * style.scale, fsS = floorf(fs * 0.8f);
            const ImU32 cText = IM_COL32(255, 255, 255, 215), cDim = IM_COL32(255, 255, 255, 135);
            const auto textW = [&](const char *t, float size) { return font->CalcTextSizeA(size, 1e9f, 0.0f, t).x; };
            const float lDt = ImGui::GetIO().DeltaTime;
            // IN AS [L] DROPS IN: down from 2.5 lines over and faded in (0.07 s) -- drawn only while [K] is up
            if (ImGui::GetFrameCount() - kLastFrame > 2) kOpen = 0.0f, kShownH = 0.0f, kShownPage = -1;
            kLastFrame = ImGui::GetFrameCount();
            kOpen += (1.0f - kOpen) * (1.0f - expf(-lDt / 0.07f));
            if (kOpen > 0.995f) kOpen = 1.0f;
            const float kEase = kOpen * kOpen * (3.0f - 2.0f * kOpen);
            // (AS WIDE AS THE ESC MENU -- user 2026-12-03: "have this menu be as wide as the esc menu": [Y]'s card is 24 lines of
            //  rows and 1.4 of padding a side, as [L]'s is)
            const float pad = floorf(uu * 1.4f), rowH = floorf(uu * 1.75f), W = floorf(uu * 24.0f);
            const float labelW = floorf(textW("forward", fs) + uu * 1.2f), valW = floorf(textW("-0.000 rad", fs) + uu * 0.8f);
            const int sel = held_.ready() ? held_.selected() : -1;
            const char *kPages[2] = {"hand item", isGun(sel) ? "ammo count" : "stack count"};
            if (!held_.ready()) kPage = 1;
            const float cw = W + 2.0f * pad;
            const float chMax = maxf(maxf(kPageH[0], kPageH[1]), uu * 8.0f);   // (the window's room: the taller page)
            const float tabH = floorf(uu * 1.9f), tabGap = floorf(uu * 0.7f), tabSep = floorf(uu * 0.6f);
            const float blockH = tabH + tabGap + chMax;
            const float slide = -(1.0f - kEase) * uu * 2.5f;
            const ImVec2 ca(floorf(0.5f * (fbW - cw)), floorf(0.5f * (fbH - blockH) + slide) + tabH + tabGap);
            ImGui::SetNextWindowPos(ImVec2(ca.x, ca.y - tabH - tabGap - uu), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(cw, blockH + 2.0f * uu), ImGuiCond_Always);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::Begin("##v2kpanel", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             // (NO MOUSE WHILE IT IS THE GAME'S: a captured pointer rests in the middle of the screen, on a slider)
                             (looking_ ? ImGuiWindowFlags_NoInputs : 0));
            ImDrawList *dl = ImGui::GetWindowDrawList();
            ImDrawList *bg = ImGui::GetBackgroundDrawList();
            const int dlV0 = dl->VtxBuffer.Size, bgV0 = bg->VtxBuffer.Size;
            dl->PushClipRectFullScreen();
            // -- THE TWO PILLS, centred over the card ([L]'s, to the line) ------------------------------------------------
            {
                float tw[2], all = 0.0f;
                for (int t = 0; t < 2; ++t) tw[t] = floorf(textW(kPages[t], fs) + uu * 2.4f), all += tw[t];
                all += tabSep;
                float tx = floorf(ca.x + 0.5f * (cw - all));
                const float ty = ca.y - tabGap - tabH;
                static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
                for (int t = 0; t < 2; ++t) {
                    ImGui::SetCursorScreenPos(ImVec2(tx, ty));
                    ImGui::PushID(t + 300);
                    const bool hit = ImGui::InvisibleButton("##ktab", ImVec2(tw[t], tabH));
                    yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##ktab"));
                    const bool hov = ImGui::IsItemHovered();
                    const float dy = yHoverLift(ImGui::GetID("##klift"), hov, uu);
                    ImGui::PopID();
                    if (hit && kPage != t && (t == 1 || held_.ready())) kPage = t, yPanelSound(toolSfx_, opt_.soundDir, 2);
                    const bool on = kPage == t;
                    const ImVec2 a(tx, ty + dy), b(tx + tw[t], ty + tabH + dy);
                    const float rr = 0.5f * tabH;
                    for (int i = 0; i < 6; ++i) {
                        const float st = uu * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
                        dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), rr + g, 0,
                                    st + 0.5f);
                    }
                    if (on) {   // (filled with the LED's colours, cycling -- [L]'s shown page)
                        const float cyc = float(ImGui::GetTime()) * 0.25f;
                        const auto tabCol = [&](float f) {
                            f = f * 0.6f - cyc + 0.33f * float(t);
                            f = (f - floorf(f)) * 4.0f;
                            const int k = std::min(3, int(f));
                            const float m = f - float(k);
                            const ImVec4 c0 = ui::rgb(kTab[k][0], kTab[k][1], kTab[k][2]), c1 = ui::rgb(kTab[k + 1][0], kTab[k + 1][1], kTab[k + 1][2]);
                            return ImGui::GetColorU32(ImVec4(c0.x + (c1.x - c0.x) * m, c0.y + (c1.y - c0.y) * m, c0.z + (c1.z - c0.z) * m, 1.0f));
                        };
                        constexpr int kCols = 48;
                        const float cyy = 0.5f * (a.y + b.y);
                        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
                        dl->PrimReserve(kCols * 6, (kCols + 1) * 2);
                        const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
                        for (int i = 0; i <= kCols; ++i) {
                            const float fx = float(i) / float(kCols), xx = a.x + (b.x - a.x) * fx;
                            const float dxe = xx < a.x + rr ? (a.x + rr - xx) : xx > b.x - rr ? (xx - (b.x - rr)) : 0.0f;
                            const float half = sqrtf(maxf(0.0f, rr * rr - dxe * dxe));
                            const ImU32 c = tabCol(fx);
                            dl->PrimWriteVtx(ImVec2(xx, cyy - half), white, c);
                            dl->PrimWriteVtx(ImVec2(xx, cyy + half), white, c);
                        }
                        for (int i = 0; i < kCols; ++i) {
                            const ImDrawIdx v = ImDrawIdx(base + 2 * i);
                            dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
                            dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 1));
                        }
                    } else {
                        yGlassBody(dl, a, b, rr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)), tabH * 0.6f);
                        yLed(dl, a, b, rr, uu, 1.0f, 0.33f * float(t));
                    }
                    dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (tw[t] - textW(kPages[t], fs))), floorf(a.y + 0.5f * (tabH - fs))),
                                IM_COL32(255, 255, 255, 255), kPages[t]);
                    tx += tw[t] + tabSep;
                }
            }
            // -- THE CARD, AS FAR DOWN AS IT HAS DROPPED: a new page folds it to 4 lines and it eases to that page's height ----
            if (kShownPage != kPage) {
                if (kShownPage >= 0) kShownH = minf(kShownH, uu * 4.0f);
                kShownPage = kPage;
            }
            const float chPage = kPageH[kPage] > 0.0f ? kPageH[kPage] : uu * 12.0f;
            if (kShownH <= 0.0f) kShownH = uu * 4.0f;
            kShownH += (chPage - kShownH) * (1.0f - expf(-lDt / 0.10f));
            if (fabsf(chPage - kShownH) < 0.5f) kShownH = chPage;
            const ImVec2 cbs(ca.x + cw, ca.y + kShownH);
            const float cr = minf(uu * 2.6f, 0.5f * kShownH);
            {
                for (int i = 0; i < 10; ++i) {
                    const float st = uu * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
                    bg->AddRect(ImVec2(ca.x - g, ca.y - g), ImVec2(cbs.x + g, cbs.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), cr + g, 0,
                                st + 0.5f);
                }
                yGlassBody(bg, ca, cbs, cr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.86f)), minf(kShownH * 0.55f, uu * 15.0f));
                yLed(bg, ca, cbs, cr, uu, 1.0f, 0.0f);
            }
            dl->PushClipRect(ca, cbs, true);   // (the page revealed as the card drops)
            const float x = ca.x + pad;
            float y = ca.y + pad;
            // THE ROWS ([L]'s): a switch, a slider (drag, or the wheel), a pill button
            const auto switchRow = [&](const char *id, const char *name, bool &v) {
                const float pw = floorf(uu * 2.3f), ph = floorf(uu * 1.25f);
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                ImGui::PushID(id);
                const bool hit = ImGui::InvisibleButton("##row", ImVec2(W, rowH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##row"));
                const bool hov = ImGui::IsItemHovered();
                const float liftY = yHoverLift(ImGui::GetID("##lift"), hov, uu);
                float &k = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##k"), v ? 1.0f : 0.0f);
                ImGui::PopID();
                if (hit) v = !v, yPanelSound(toolSfx_, opt_.soundDir, v ? 3 : 1);
                k += ((v ? 1.0f : 0.0f) - k) * (1.0f - expf(-lDt / 0.06f));
                const float e = k * k * (3.0f - 2.0f * k);
                dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), hov ? IM_COL32(255, 255, 255, 255) : cText, name);
                ImVec4 off = ui::rgb(255, 64, 64), on = ui::rgb(129, 229, 107);
                off.w = on.w = hov ? 1.0f : 0.88f;
                const ImVec4 c(off.x + (on.x - off.x) * e, off.y + (on.y - off.y) * e, off.z + (on.z - off.z) * e, off.w);
                const ImVec2 sa(x + W - pw, floorf(y + 0.5f * (rowH - ph)) + liftY);
                dl->AddRectFilled(sa, ImVec2(sa.x + pw, sa.y + ph), ImGui::GetColorU32(c), ph * 0.5f);
                const float r = ph * 0.5f - maxf(2.0f, uu * 0.14f);
                const float kx0 = sa.x + ph * 0.5f, kx1 = sa.x + pw - ph * 0.5f;
                yKnob(dl, ImVec2(kx0 + (kx1 - kx0) * e, sa.y + ph * 0.5f), r, 20);
                y += rowH;
            };
            const auto sliderRow = [&](const char *id, const char *name, float &v, float lo, float hi, float step, const char *shown) {
                const float tx0 = x + labelW, tx1 = x + W - valW;
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                ImGui::PushID(id);
                ImGui::InvisibleButton("##s", ImVec2(W, rowH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##s"));
                const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), activated = ImGui::IsItemActivated();
                ImGui::PopID();
                bool moved = false;
                if (act && (activated || ImGui::GetIO().MouseDelta.x != 0.0f)) {
                    v = lo + clampf((ImGui::GetIO().MousePos.x - tx0) / maxf(1.0f, tx1 - tx0), 0.0f, 1.0f) * (hi - lo);
                    moved = true;
                }
                if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
                    v = clampf(v + ImGui::GetIO().MouseWheel * step * (ImGui::GetIO().KeyShift ? 0.1f : 1.0f), lo, hi);
                    moved = true;
                }
                dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), hov || act ? IM_COL32(255, 255, 255, 255) : cText, name);
                const float cy = floorf(y + rowH * 0.5f), th = maxf(3.0f, floorf(uu * 0.24f));
                const float kx = tx0 + clampf((v - lo) / maxf(1e-6f, hi - lo), 0.0f, 1.0f) * (tx1 - tx0);
                dl->AddRectFilled(ImVec2(tx0, cy - th), ImVec2(tx1, cy + th), IM_COL32(255, 255, 255, 40), th);
                if (kx > tx0 + 1.0f) yLedFill(dl, ImVec2(tx0, cy - th), ImVec2(kx, cy + th), 0.0f, 1.0f);
                yKnob(dl, ImVec2(kx, cy), uu * (hov || act ? 0.62f : 0.52f), 32);
                dl->AddText(font, fs, ImVec2(x + W - textW(shown, fs), floorf(y + 0.5f * (rowH - fs))), cText, shown);
                y += rowH;
                return moved;
            };
            const float pillH = floorf(uu * 1.55f);
            const auto pill = [&](const char *id, const char *label, float px, float pw, int k) {
                ImGui::SetCursorScreenPos(ImVec2(px, y));
                ImGui::PushID(id);
                const bool hit = ImGui::InvisibleButton("##p", ImVec2(pw, pillH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##p"));
                const bool hov = ImGui::IsItemHovered();
                const float dy = yHoverLift(ImGui::GetID("##lift"), hov, uu);
                ImGui::PopID();
                const ImVec2 a(px, y + dy), b(px + pw, y + pillH + dy);
                const float rr = 0.5f * pillH;
                if (hov) yLedFill(dl, a, b, 0.33f * float(k), 0.9f);
                else yGlassBody(dl, a, b, rr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.80f)), pillH * 0.6f);
                yLed(dl, a, b, rr, uu, 1.0f, 0.33f * float(k));
                dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (pw - textW(label, fs))), floorf(a.y + 0.5f * (pillH - fs))),
                            IM_COL32(255, 255, 255, 255), label);
                if (hit) yPanelSound(toolSfx_, opt_.soundDir, 2);
                return hit;
            };
            const auto note = [&](const std::string &t) {   // (small, dim, wrapped to the card)
                const ImVec2 ns = font->CalcTextSizeA(fsS, 1e9f, W, t.c_str());
                dl->AddText(font, fsS, ImVec2(x, y), cDim, t.c_str(), nullptr, W);
                y += ns.y;
            };
            // what the page is bound to: the hand's tool, its name over the rows, "n of m" on the right
            dl->AddText(font, fs, ImVec2(x, y), IM_COL32(255, 255, 255, 255), sel >= 0 ? held_.tool(sel).name : "nothing in hand");
            if (held_.ready() && held_.count() > 1) {
                const std::string of = fmt("%d of %d", sel + 1, held_.count());
                dl->AddText(font, fsS, ImVec2(x + W - textW(of.c_str(), fsS), y + floorf(0.5f * (fs - fsS))), cDim, of.c_str());
            }
            y += floorf(fs * 1.6f);
            char vb[32];
            if (kPage == 0 && held_.ready()) {
                // -- HAND ITEM ----------------------------------------------------------------------------------------------
                switchRow("inhand", "in hand", held_.shown);
                HeldPose &ps = held_.pose();
                std::snprintf(vb, sizeof vb, "%.3f", ps.x);
                sliderRow("px", "right", ps.x, -30.0f, 30.0f, 0.05f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.y);
                sliderRow("py", "up", ps.y, -30.0f, 30.0f, 0.05f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.z);
                sliderRow("pz", "forward", ps.z, 1.0f, 40.0f, 0.05f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.yaw);
                sliderRow("yaw", "yaw", ps.yaw, -PI, PI, 0.01f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.pitch);
                sliderRow("pitch", "pitch", ps.pitch, -PI, PI, 0.01f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.roll);
                sliderRow("roll", "roll", ps.roll, -PI, PI, 0.01f, vb);
                std::snprintf(vb, sizeof vb, "%.3f", ps.scale);
                sliderRow("size", "size", ps.scale, 0.25f, 2.0f, 0.01f, vb);
                y += floorf(uu * 0.4f);
                {   // FLIP X / Y / Z -- the old card's half turns about the file's own axes (see its note)
                    const auto flip = [&](int axis) {
                        HeldPose &p = held_.pose();
                        const float cy = cosf(p.yaw), sy = sinf(p.yaw), cp = cosf(p.pitch), sp = sinf(p.pitch);
                        const float cr2 = cosf(p.roll), sr = sinf(p.roll);
                        Vec3 ax(cr2 * cy, sr * cp + cr2 * sy * sp, sr * sp - cr2 * sy * cp);
                        Vec3 ay(-sr * cy, cr2 * cp - sr * sy * sp, cr2 * sp + sr * sy * cp);
                        Vec3 az(sy, -cy * sp, cy * cp);
                        if (axis != 0) ax = ax * -1.0f;
                        if (axis != 1) ay = ay * -1.0f;
                        if (axis != 2) az = az * -1.0f;
                        p.yaw = asinf(std::max(-1.0f, std::min(1.0f, az.x)));
                        p.pitch = atan2f(-az.y, az.z);
                        p.roll = atan2f(-ay.x, ax.x);
                    };
                    const float gap = floorf(uu * 0.6f), pw = floorf((W - 2.0f * gap) / 3.0f);
                    static const char *kFlip[3] = {"flip x", "flip y", "flip z"};
                    for (int k = 0; k < 3; ++k)
                        if (pill(kFlip[k], kFlip[k], x + float(k) * (pw + gap), pw, k)) flip(k);
                    y += pillH + floorf(uu * 0.7f);
                }
                if (held_.holdingBow()) {   // (the arrow on the string, whole voxels and quarter turns -- a WANT, as the old card's)
                    bool moved = false;
                    const auto intRow = [&](const char *id, const char *name, int &v, int lo, int hi) {
                        float f = float(v);
                        char b[16];
                        std::snprintf(b, sizeof b, "%d", v);
                        if (sliderRow(id, name, f, float(lo), float(hi), 1.0f, b)) {
                            const int n = std::clamp(int(std::lround(f)), lo, hi);
                            if (n != v) v = n, moved = true;
                        }
                    };
                    intRow("aa", "across", arrowWant_.across, -12, 12);
                    intRow("al", "along", arrowWant_.along, -12, 12);
                    intRow("au", "arrow up", arrowWant_.up, -12, 12);
                    intRow("at", "tilt", arrowWant_.turn[0], 0, 3);
                    intRow("ar", "roll", arrowWant_.turn[1], 0, 3);
                    intRow("as", "spin", arrowWant_.turn[2], 0, 3);
                    if (moved) arrowDirty_ = true;
                    y += floorf(uu * 0.4f);
                }
                if (pill("copy", "copy pose", x, W, 3)) {   // COPY, NOT SAVE -- see the old card's note
                    poseCopied_ = fmt("{ %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff }", ps.x, ps.y, ps.z, ps.yaw, ps.pitch, ps.roll,
                                      ps.scale);
                    poseCopied_ = std::string(held_.name()) + "  " + poseCopied_;
                    if (held_.holdingBow())
                        poseCopied_ += fmt("   arrow +{ %d, %d, %d } voxels on every frame, turned +{ %d, %d, %d } quarters",
                                           held_.arrow().across, held_.arrow().along, held_.arrow().up, held_.arrow().turn[0],
                                           held_.arrow().turn[1], held_.arrow().turn[2]);
                    std::printf("v2: held pose %s\n", poseCopied_.c_str());
                    std::fflush(stdout);
                    ImGui::SetClipboardText(poseCopied_.c_str());
                }
                y += pillH + floorf(uu * 0.5f);
                const size_t brace = poseCopied_.find('{');
                note(poseCopied_.empty() ? std::string("drag or scroll, then copy")
                                         : "copied  " + (brace != std::string::npos ? poseCopied_.substr(brace) : poseCopied_));
            } else {
                // -- STACK COUNT (the badge's numbers, bound to the hand's tool -- see the old card) ------------------------
                switchRow("sforce", "show a count", stackPanelForce_);
                StackCfg &cfg = stackFor(sel >= 0 ? sel : 0);
                std::snprintf(vb, sizeof vb, "%.4f m", double(cfg.cell));
                sliderRow("scell", "size", cfg.cell, 0.003f, 0.05f, 0.0005f, vb);
                std::snprintf(vb, sizeof vb, "%.3f m", double(cfg.across));
                sliderRow("sacross", "across", cfg.across, -0.4f, 0.6f, 0.005f, vb);
                std::snprintf(vb, sizeof vb, "%.3f m", double(cfg.up));
                sliderRow("sup", "up", cfg.up, -0.3f, 0.4f, 0.005f, vb);
                std::snprintf(vb, sizeof vb, "%.3f rad", double(cfg.tilt));
                sliderRow("stilt", "tilt", cfg.tilt, -1.6f, 1.6f, 0.01f, vb);
                std::snprintf(vb, sizeof vb, "%.3f m", double(cfg.along));
                sliderRow("salong", "along", cfg.along, -0.8f, 0.8f, 0.005f, vb);
                y += floorf(uu * 0.4f);
                {
                    const float gap = floorf(uu * 0.6f), pw = floorf((W - gap) * 0.5f);
                    if (pill("sdef", "defaults", x, pw, 0)) cfg = StackCfg{};
                    if (pill("sbake", "bake", x + pw + gap, pw, 2)) {   // THE BAKE -- see the old card's note: the line, to paste
                        stackBaked_ = fmt("        { \"%s\", { %.4ff, %.3ff, %.3ff, %.3ff, %.3ff } },",
                                          sel >= 0 ? held_.tool(sel).name : "?", double(cfg.cell), double(cfg.across), double(cfg.up),
                                          double(cfg.tilt), double(cfg.along));
                        std::printf("v2: stack badge bake -- paste into kStackBakes:\n%s\n", stackBaked_.c_str());
                        std::fflush(stdout);
                        ImGui::SetClipboardText(stackBaked_.c_str());
                    }
                    y += pillH + floorf(uu * 0.5f);
                }
                note(fmt("%s\n%.4f  %.3f  %.3f  %.3f  %.3f", stackBaked_.empty() ? "drag or scroll, then bake" : "copied -- paste into app.h",
                         double(cfg.cell), double(cfg.across), double(cfg.up), double(cfg.tilt), double(cfg.along)));
            }
            kPageH[kPage] = floorf(y + pad - ca.y);   // (this page's height, measured -- the card eases to it next frame)
            dl->PopClipRect();
            dl->PopClipRect();
            if (kEase < 0.999f) {   // (the fade in: every vertex drawn since the start, its alpha x the open amount)
                for (ImDrawList *d : {dl, bg}) {
                    const int v0 = d == dl ? dlV0 : bgV0;
                    for (int i = v0; i < d->VtxBuffer.Size; ++i) {
                        ImU32 &c = d->VtxBuffer[i].col;
                        const uint32_t al = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * kEase + 0.5f);
                        c = (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
                    }
                }
            }
            ImGui::End();
            ImGui::PopStyleVar(2);
        } else if (held_.ready()) {
            styleV2 style(pGui, px3_, 1.0f, fbH);
            ImGui::GetStyle().WindowPadding = ImVec2(8.0f, 8.0f);
            Gui::Window hw(pGui, "hand##v2", {0, 0}, {0, 0}, kBare);
            px3Font face(px3_);
            ImGui::SetWindowFontScale(style.scale);
            hw.text("HAND ITEM");
            hw.separator();
            hw.text(held_.name());
            if (held_.count() > 1)
                hw.text(fmt("  %d of %d -- the wheel changes tools", held_.selected() + 1,
                            held_.count()));
            hw.checkbox("in hand", held_.shown);   // no key any more -- see onKeyEvent
            hw.separator();
            // THE RANGES ARE IN WORLD VOXELS, like the pose itself. Thirty
            // voxels is three metres, further than a hand reaches in any
            // direction; forty forward is four, well past arm's length.
            hw.slider("  right", held_.pose().x, -30.0f, 30.0f, false, "%.3f");
            hw.slider("  up", held_.pose().y, -30.0f, 30.0f, false, "%.3f");
            hw.slider("  forward", held_.pose().z, 1.0f, 40.0f, false, "%.3f");
            hw.slider("  yaw", held_.pose().yaw, -PI, PI, false, "%.3f");
            hw.slider("  pitch", held_.pose().pitch, -PI, PI, false, "%.3f");
            hw.slider("  roll", held_.pose().roll, -PI, PI, false, "%.3f");
            // ONE IS EXACT: one model voxel per 10 cm world voxel. The
            // slider is still here because a viewmodel is judged by eye,
            // but anything other than 1.000 no longer matches the grid the
            // world is built on.
            hw.slider("  size", held_.pose().scale, 0.25f, 2.0f, false, "%.3f");
            // FLIP IT ACROSS ITS OWN X, Y OR Z (user 2026-10-26: "in the k settings. let me flip the obejct across the x, y,
            // and z axies" -- was "flip over" / "turn round" on the roll and the yaw): half a turn about the model's own
            // axis -- the .vox file's x (width), y (depth), z (height) -- composed onto the pose and read back as the
            // three sliders. The pose is R = Rx(pitch) Ry(yaw) Rz(roll) (HeldItem's), its columns the file's axes; a half
            // turn about one keeps that column and negates the other two, and yaw = asin(R02), pitch = atan2(-R12, R22),
            // roll = atan2(-R01, R00) give the angles back (yaw inside +-90 degrees: the same turn)
            {
                auto flip = [&](int axis) {
                    HeldPose &p = held_.pose();
                    const float cy = cosf(p.yaw), sy = sinf(p.yaw), cp = cosf(p.pitch), sp = sinf(p.pitch);
                    const float cr = cosf(p.roll), sr = sinf(p.roll);
                    Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
                    Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
                    Vec3 az(sy, -cy * sp, cy * cp);
                    if (axis != 0) ax = ax * -1.0f;
                    if (axis != 1) ay = ay * -1.0f;
                    if (axis != 2) az = az * -1.0f;
                    p.yaw = asinf(std::max(-1.0f, std::min(1.0f, az.x)));
                    p.pitch = atan2f(-az.y, az.z);
                    p.roll = atan2f(-ay.x, ax.x);
                };
                if (hw.button("flip x")) flip(0);
                if (hw.button("flip y")) flip(1);
                if (hw.button("flip z")) flip(2);
            }
            // ---- WHERE THE ARROW SITS ON THE STRING ------------------
            //
            // IN WHOLE VOXELS -- the arrow is voxels stamped into the bow's
            // own grid and there is nowhere for half a voxel to land (see
            // ArrowOffset). THE ROWS ONLY ASK: rebuilding a structure from
            // inside the interface means a blocking submit in the middle of
            // a command list that is still being written, which took the
            // game down once. The slider writes a WANT and the frame acts
            // on it beside world_.update.
            if (held_.holdingBow()) {
                bool moved = false;
                moved |= hw.slider("  arrow across", arrowWant_.across, -12, 12);
                moved |= hw.slider("  arrow along", arrowWant_.along, -12, 12);
                moved |= hw.slider("  arrow up", arrowWant_.up, -12, 12);
                // quarter turns: about the bow's width (tips it up and down), down the shaft (rolls it), and upright
                moved |= hw.slider("  arrow tilt", arrowWant_.turn[0], 0, 3);
                moved |= hw.slider("  arrow roll", arrowWant_.turn[1], 0, 3);
                moved |= hw.slider("  arrow spin", arrowWant_.turn[2], 0, 3);
                if (moved) arrowDirty_ = true;
            }
            // COPY, NOT SAVE. The bake writes defaults.h and this pose is
            // not in it -- a viewmodel pose belongs beside the model it
            // poses rather than in a file of renderer settings. So the row
            // hands over the literal to paste into HeldPose.
            if (hw.button("copy pose")) {
                poseCopied_ = fmt("{ %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff }",
                                  held_.pose().x, held_.pose().y, held_.pose().z,
                                  held_.pose().yaw, held_.pose().pitch, held_.pose().roll,
                                  held_.pose().scale);
                poseCopied_ = std::string(held_.name()) + "  " + poseCopied_;
                if (held_.holdingBow())
                    poseCopied_ += fmt("   arrow +{ %d, %d, %d } voxels on every frame, turned +{ %d, %d, %d } quarters",
                                       held_.arrow().across, held_.arrow().along,
                                       held_.arrow().up, held_.arrow().turn[0], held_.arrow().turn[1],
                                       held_.arrow().turn[2]);
                std::printf("v2: held pose %s\n", poseCopied_.c_str());
                std::fflush(stdout);
                ImGui::SetClipboardText(poseCopied_.c_str());
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kNote());
            ImGui::TextUnformatted(poseCopied_.empty() ? "  tune it, then copy"
                                                       : poseCopied_.c_str());
            ImGui::PopStyleColor();
            const ImVec2 hs = ImGui::GetWindowSize();
            ImGui::SetWindowPos(ImVec2(maxf(0.0f, fbW - hs.x - 12.0f), stackY));
            stackY += hs.y + stackGap;
        }

        // ---- 2. ...AND WHERE IT GOES DOWN THE SIGHTS ------------------
        //
        // ONLY FOR SOMETHING THAT HAS SIGHTS. `aimable` is set by handing
        // add() a second pose, so this card appears for the rifle and for
        // nothing else in the kit.
        if (held_.aimable()) {
            styleV2 style(pGui, px3_, 1.0f, fbH);
            ImGui::GetStyle().WindowPadding = ImVec2(8.0f, 8.0f);
            Gui::Window aw2(pGui, "sights##v2", {0, 0}, {0, 0}, kBare);
            px3Font face(px3_);
            ImGui::SetWindowFontScale(style.scale);
            aw2.text("AIM DOWN SIGHTS");
            aw2.separator();
            // -- TICK THIS AND THE GUN COMES UP AND STAYS UP -------------
            //
            // The sighted pose is only on screen while the gun is up, and
            // until this existed the only way to raise it was to HOLD the
            // right button -- the button you have to let go of to drag a
            // slider. See HeldItem::adsHold: it is OR'd with the button
            // rather than being a second state, so what is tuned here is
            // exactly what the button gives and not a preview of it.
            aw2.checkbox("aim down sights while I tune", held_.adsHold);
            // ...AND WHAT IT IS ACTUALLY DOING. The ease takes 90 ms, so
            // this reads 0% for a few frames after the tick and 100% once
            // the gun has arrived; a slider dragged in between moves a pose
            // that is only part way there, which is worth being able to
            // see rather than guess at.
            aw2.text(fmt("  up the eye: %.0f%%", double(held_.adsAmount() * 100.0f)));
            aw2.separator();
            aw2.slider("  right", held_.adsPose().x, -30.0f, 30.0f, false, "%.3f");
            aw2.slider("  up", held_.adsPose().y, -30.0f, 30.0f, false, "%.3f");
            aw2.slider("  forward", held_.adsPose().z, 1.0f, 40.0f, false, "%.3f");
            aw2.slider("  yaw", held_.adsPose().yaw, -PI, PI, false, "%.3f");
            aw2.slider("  pitch", held_.adsPose().pitch, -PI, PI, false, "%.3f");
            aw2.slider("  roll", held_.adsPose().roll, -PI, PI, false, "%.3f");
            aw2.slider("  size", held_.adsPose().scale, 0.25f, 2.0f, false, "%.3f");
            if (aw2.button("copy sights pose")) {
                adsCopied_ = fmt("{ %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff }",
                                 held_.adsPose().x, held_.adsPose().y, held_.adsPose().z,
                                 held_.adsPose().yaw, held_.adsPose().pitch,
                                 held_.adsPose().roll, held_.adsPose().scale);
                adsCopied_ = std::string(held_.name()) + " ADS  " + adsCopied_;
                std::printf("v2: sights pose %s\n", adsCopied_.c_str());
                std::fflush(stdout);
                ImGui::SetClipboardText(adsCopied_.c_str());
            }
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kNote());
            ImGui::TextUnformatted(adsCopied_.empty() ? "  paste into kRifleAds in app.h"
                                                      : adsCopied_.c_str());
            ImGui::PopStyleColor();
            const ImVec2 as = ImGui::GetWindowSize();
            ImGui::SetWindowPos(ImVec2(maxf(0.0f, fbW - as.x - 12.0f), stackY));
            stackY += as.y + stackGap;
        }

        // ---- 3. THE STACK BADGE'S FOUR NUMBERS -----------------------
        // ...IN THE SAME CLOTHES ON water.bat (user 2026-12-03: "do the same thing for stack count ui" / "same designs"): the
        // hand card's glass, LED, Jost, sliders, switch and pills (see modernHand) -- beside the hand card, to its left, so
        // the two stand side by side instead of running off the bottom. The same rows and the same bake as the old card
        if (modernHand) {
            // (on the one [K] panel above -- see modernHand)
        } else {
        styleV2 style(pGui, px3_, 1.0f, fbH);
        ImGui::GetStyle().WindowPadding = ImVec2(8.0f, 8.0f);
        Gui::Window sw(pGui, "stack##v2", {0, 0}, {0, 0}, kBare);
        px3Font face(px3_);
        ImGui::SetWindowFontScale(style.scale);
        const int sel = held_.ready() ? held_.selected() : -1;
        // THE CARD IS NAMED AFTER WHAT IT IS PLACING. The gun's badge is a
        // magazine and not a stack -- see setStackBadge -- and a card
        // headed STACK COUNT while you tune the ammo counter is the kind
        // of small lie that costs somebody ten minutes looking for the
        // other panel.
        sw.text(isGun(sel) ? "AMMO COUNT" : "STACK COUNT");
        sw.separator();
        sw.text(sel >= 0 ? held_.tool(sel).name : "nothing in hand");
        sw.checkbox("show a count while this is open", stackPanelForce_);
        sw.separator();
        // BOUND TO WHAT IS IN THE HAND, resolved every frame -- v1's own
        // rule for its card ("resolved from the hand each time the panel
        // refreshes, exactly as pkIt is"). Scroll to another tool and the
        // sliders are that tool's.
        StackCfg &cfg = stackFor(sel >= 0 ? sel : 0);
        sw.slider("size", cfg.cell, 0.003f, 0.05f, false, "%.4f m");
        sw.slider("across", cfg.across, -0.4f, 0.6f, false, "%.3f m");
        sw.slider("up", cfg.up, -0.3f, 0.4f, false, "%.3f m");
        sw.slider("tilt", cfg.tilt, -1.6f, 1.6f, false, "%.3f rad");
        sw.slider("along", cfg.along, -0.8f, 0.8f, false, "%.3f m");
        sw.separator();
        if (sw.button("defaults")) cfg = StackCfg{};
        // -- THE BAKE (user 2026-09-14: "let me bake the stack count number
        //    text into here") ---------------------------------------------
        //
        // WHAT A BAKE IS HERE: the four numbers as the four SOURCE LINES
        // they live on, ready to paste over the declarations in
        // setStackBadge. Not a config file and not a save -- this engine
        // bakes by pasting, which is what the asset editor's [C] does with
        // its strip table and what the settings menu's "copy pose" does
        // with a HeldPose. A tuned number that only exists in a running
        // process is a number that dies with it.
        //
        // TO THE CONSOLE AS WELL, ALWAYS. assetedit.h's note is the reason:
        // OpenClipboard fails outright when another program is holding it,
        // and a copy that silently did nothing is worse than no copy. The
        // console is the copy that cannot fail.
        if (sw.button("bake")) {
            // THE ROW, AS THE LINE THAT DECLARES IT. The table is keyed by
            // the tool's NAME rather than by its slot, because a slot is
            // where a thing happens to sit in the wheel this build and a
            // name is what it is -- the same reason v1 keys sbCfgs by
            // ITEM_NAMES and not by index.
            stackBaked_ = fmt("        { \"%s\", { %.4ff, %.3ff, %.3ff, %.3ff, %.3ff } },",
                              sel >= 0 ? held_.tool(sel).name : "?", double(cfg.cell),
                              double(cfg.across), double(cfg.up), double(cfg.tilt), double(cfg.along));
            std::printf("v2: stack badge bake -- paste into kStackBakes:\n%s\n",
                        stackBaked_.c_str());
            std::fflush(stdout);
            ImGui::SetClipboardText(stackBaked_.c_str());
        }
        sw.text(stackBaked_.empty() ? "tune it, then bake" : "copied -- paste into app.h");
        char line[160];
        std::snprintf(line, sizeof(line), "%.4f  %.3f  %.3f  %.3f  %.3f", double(cfg.cell),
                      double(cfg.across), double(cfg.up), double(cfg.tilt), double(cfg.along));
        sw.text(line);
        const ImVec2 ssz = ImGui::GetWindowSize();
        // UNDER THE OTHER TWO, not pinned to the bottom corner as it was
        // when it was the only card on this key. Clamped so that a tall
        // stack on a short window still has its last card on screen.
        ImGui::SetWindowPos(ImVec2(maxf(0.0f, fbW - ssz.x - 12.0f),
                                   minf(stackY, maxf(0.0f, fbH - ssz.y - 12.0f))));
        }
    }

    // -------------------------------------------------------------------
    // THE ASSET EDITOR'S READOUT -- top right, only on the deck.
    //
    // NOT OPTIONAL AND NOT A TOGGLE, unlike every other panel in this file.
    // Which frame is selected, what it plays, how far it has been nudged
    // and which axis the arrows are pointing at are not settings you turn
    // on to check: they are the tool's ENTIRE state, and a nudge whose
    // effect you cannot read is a nudge you have to count in your head.
    // v1's #edHud is up for the same reason and says the same first line.
    //
    // The key list is under it, out of AssetEdit::help, so the panel and F1
    // cannot describe two different sets of bindings.
    // -------------------------------------------------------------------
    // THE DECK'S TREES (user 2026-10-23) -- which one, and the two keys
    // (redstone.bat: none either -- user 2026-12-12, "remove the asset editor panel in the top right"; a condition, not a
    //  new block, so blink keeps the reload)
    if (world_.staged() && !gHomeRoom && !edit_.on() && !waterPanelOpen_ && !deckVr() && !redstoneOn()) {   // (vr.bat: no tree panel -- the headset, in cinema)
        styleV2 style(pGui, px3_, 1.0f, fbH);
        ImGui::GetStyle().WindowPadding = ImVec2(8.0f, 8.0f);
        Gui::Window ew(pGui, "asset editor##v2", {0, 0}, {0, 0}, kBare);
        px3Font face(px3_);
        ImGui::SetWindowFontScale(style.scale);
        const bool deckBuildings = deck1cm() && !deck1cm_.empty() && deck1cm_[0].cell >= 0.05f;   // (building.bat)
        ew.text(deckBuildings ? "BUILDINGS" : deck1cm() ? "1 CM TREES" : "ASSET EDITOR  [I]");
        ew.separator();
        if (deck1cm()) {   // (1cm.bat: the laser-scanned trees -- see publishDeck1cm)
            if (deck1cm_.empty()) {
                ew.text("no 1 cm trees found");
            } else {
                const Deck1cmTree &t = deck1cm_[size_t(deck1cmAt_)];
                char line[128];
                std::snprintf(line, sizeof(line), "%s %d / %d", deckBuildings ? "building" : "tree", deck1cmAt_ + 1, int(deck1cm_.size()));
                ew.text(line);
                std::snprintf(line, sizeof(line), "%s   %.1f m tall", t.label.c_str(), double(t.hM));
                ew.text(line);
                std::snprintf(line, sizeof(line), "%.2f million %s voxels", double(t.cells) * 1e-6, deckBuildings ? "10 cm" : "1 cm");
                ew.text(line);
                if (!deckBuildings) ew.text("laser scan " + t.name + " -- Demol et al. 2021, CC BY 4.0");
            }
        } else if (deckTrees_.empty()) {
            ew.text("no trees -- the models are still loading");
        } else {
            const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
            char line[96];
            std::snprintf(line, sizeof(line), "tree %d / %d", deckTree_ + 1, int(deckTrees_.size()));
            ew.text(line);
            std::snprintf(line, sizeof(line), "%s   %.1f m tall", t.name, double(t.hM));
            ew.text(line);
        }
        ew.separator();
        ew.text(",   previous tree");
        ew.text(".   next tree");
        const ImVec2 esz = ImGui::GetWindowSize();
        ImGui::SetWindowPos(ImVec2(maxf(0.0f, fbW - esz.x - 12.0f), 12.0f));
    }
    if (edit_.on() && !waterPanelOpen_) {
        std::vector<std::string> rows;
        edit_.hudLines(&rows);
        styleV2 style(pGui, px3_, 1.0f, fbH);
        ImGui::GetStyle().WindowPadding = ImVec2(8.0f, 8.0f);
        Gui::Window ew(pGui, "asset editor##v2", {0, 0}, {0, 0}, kBare);
        px3Font face(px3_);
        ImGui::SetWindowFontScale(style.scale);
        ew.text("ASSET EDITOR  [I]");
        ew.separator();
        for (const std::string &r : rows) ew.text(r.c_str());
        ew.separator();
        int nh = 0;
        const char *const *hr = AssetEdit::help(&nh);
        for (int i = 0; i < nh; ++i) ew.text(hr[i]);
        const ImVec2 esz = ImGui::GetWindowSize();
        ImGui::SetWindowPos(ImVec2(maxf(0.0f, fbW - esz.x - 12.0f), 12.0f));
    }

    float below = 12.0f;
    // HOISTED out of the frame-rate block: the coordinate readout shares
    // this corner now and "the two corners agree" has to mean three.
    const float inset = 12.0f;
    // -- THE FRAME RATE AND THE EXTRA INFO, COLOURED BY HOW THEY ARE DOING ------
    //
    // (user 2026-10-07: "give me 1% lows and 0.1% lows underneath fps. give me
    //  VRAM usage. make numbers dynamic. When the numbers get low the numbers go
    //  red and when the numbers are high its lime green. use crimson red color.
    //  when the numbers are red they get larger on the screen ... include all the
    //  colors between them like yellow and orange".)
    //
    // ONE SCALE, t: 0 is bad, 1 is good. The colour walks the hue wheel from
    // crimson (348 deg) up through red, orange and yellow to lime green (120 deg),
    // and the size grows to 1.5x as t falls to 0. The frame rates are judged
    // against 90 SHOWN (green at 90, crimson at 45 and below); the memory by its
    // HEADROOM under the budget (green at 1.5 GB free, crimson under 0.3 GB,
    // where the stalls begin -- see the VRAM census), since more used is worse.
    //
    // ON THE FOREGROUND LIST, like the compass, so a line can grow without a
    // window clipping it; sizes are whole pixels.
    // "FPS" and "Extra info" are separate rows under visuals.
    // (NONE OVER THE EXIT'S BLACK -- user 2026-11-19: "turn off the fps and latency when the game closes to the black
    //  screen": quitting_, from the press on, as the panel and the minimap go)
    if ((opt_.showFps || opt_.extraInfo) && !recClean && !quitting_) below = drawFpsReadout(inset, fbH, opt_.showFps, opt_.extraInfo);   // (see there)

    // ---- the compass -------------------------------------------------
    //
    // (user 2026-09-21: "add a compass feature. put it in the top middle
    //  of the screen. v1 had this feature ... make the compass color
    //  gold. like the fps.")
    //
    // A STRIP, NOT A DIAL, which is what v1 drew and what a first-person
    // camera wants: a dial asks you to read a needle against a ring, and
    // the only thing you ever want off a compass while walking is "which
    // way am I pointed" -- one letter, under one mark, dead ahead.
    //
    // THE SAME DRESS AS THE FRAME RATE, because the ask says so and
    // because they are the same kind of thing: 3x3 pixel face, gold, and
    // the two-pixel black shadow that keeps gold legible over a bright
    // sky -- but NOT in a window; see the first line inside the test.
    // ...OFF THE SCREEN (user 2026-11-17: "can you remove the coords from my screen along with the compass at the top. keep
    // the compass in the ui"): the strip is no longer drawn -- the ESC screen's compass stays. Kept, switched off.
    if (false && opt_.compass && !recClean) {
        // IT IS NOT IN A WINDOW, AND THAT IS THE WHOLE OF WHY IT WAS
        // INVISIBLE. This was first written as a bare Gui::Window with
        // nothing inside it, drawing into GetWindowDrawList() -- and a
        // window's draw list is CLIPPED TO ITS OWN RECTANGLE, which the
        // frame rate's note above already says in as many words. An
        // AutoResize window with no widgets in it is a few pixels of
        // padding wide, parked wherever ImGui last cascaded it, so every
        // glyph asked for at the middle of the screen landed outside the
        // clip and was thrown away. Nothing was ever on the screen.
        //
        // The foreground list is the viewport's own and is clipped to the
        // viewport; it is what the "press g to respawn" banner already
        // uses to put text in the middle of the screen, for exactly this
        // reason. See noticeText in app_hud.inl.
        ImDrawList *dl = ImGui::GetForegroundDrawList();

        // MEASURED AT THE SIZE IT IS DRAWN AT. CalcTextSize reports the
        // CURRENT WINDOW's font scale, and outside a window there is no
        // such thing to read -- it would measure one size while AddText
        // drew another. CalcTextSizeA takes the pixel size as an argument
        // and so cannot disagree with the AddText beside it.
        ImFont *face = px3_ ? px3_ : ImGui::GetFont();
        const float px = px3_ ? face->FontSize : maxf(1.0f, v2FontPx(fbH));
        auto wide = [&](const char *t) {
            return face->CalcTextSizeA(px, FLT_MAX, 0.0f, t);
        };

        // WHICH WAY IS NORTH. yaw_ is degrees and is built with
        // atan2(d.x, -d.z) -- see the "facing it" line in app_spawn.inl --
        // so zero looks down -Z. Calling that north makes +X east, which
        // is the convention every other heading in this engine already
        // uses and the one /locate prints.
        auto wrap180 = [](float d) {
            while (d > 180.0f) d -= 360.0f;
            while (d < -180.0f) d += 360.0f;
            return d;
        };
        struct Mark { float bearing; const char *label; };
        static const Mark kMarks[] = {
            {0.0f, "N"},   {45.0f, "NE"},  {90.0f, "E"},   {135.0f, "SE"},
            {180.0f, "S"}, {225.0f, "SW"}, {270.0f, "W"},  {315.0f, "NW"},
        };
        // HOW MUCH SKY THE STRIP COVERS. 120 degrees either side would fit
        // seven marks and read as a ruler; 60 shows two or three, which is
        // the span a person actually navigates by.
        const float kArcDeg = 60.0f;
        const float halfW = minf(240.0f, fbW * 0.16f) * (px / 12.0f);
        const float cx = fbW * 0.5f;
        const float top = 12.0f;

        // kGold() is an ImVec4 for the style stack; a draw list wants a
        // packed colour, and mixing the two is a compile error rather
        // than a wrong colour, which is the good outcome.
        const ImU32 gold = ImGui::GetColorU32(ui::kGold());
        const ImU32 shadow = IM_COL32(0, 0, 0, 150);
        const float drop = maxf(1.0f, px * 0.16f);

        for (const Mark &mk : kMarks) {
            const float off = wrap180(mk.bearing - yaw_);
            if (off < -kArcDeg || off > kArcDeg) continue;
            const float x = cx + (off / kArcDeg) * halfW;
            const ImVec2 tsz = wide(mk.label);
            const ImVec2 at(x - tsz.x * 0.5f, top);
            dl->AddText(face, px, ImVec2(at.x + drop, at.y + drop), shadow, mk.label);
            dl->AddText(face, px, at, gold, mk.label);
        }
        // ...AND THE MARK THAT SAYS WHICH ONE YOU ARE POINTED AT. Below
        // the letters rather than through them: a caret drawn over a glyph
        // is a smudge at this size.
        const float ty = top + wide("N").y + 1.0f;
        const float arm = maxf(3.0f, px * 0.33f);
        dl->AddTriangleFilled(ImVec2(cx + drop, ty + drop),
                              ImVec2(cx - arm + drop, ty + arm * 1.5f + drop),
                              ImVec2(cx + arm + drop, ty + arm * 1.5f + drop), shadow);
        dl->AddTriangleFilled(ImVec2(cx, ty), ImVec2(cx - arm, ty + arm * 1.5f),
                              ImVec2(cx + arm, ty + arm * 1.5f), gold);
    }

    // ---- the biome name ---------------------------------------------------
    //
    // (user 2026-09-27: "can you display the biome name in the top middle of
    //  the screen".) The wood the player stands in, from the terrain's own
    // answer (VoxelTerrain::woodName -- the same one /locate and the life
    // tables use), centred under the compass, or at the top without it.
    // Drawn exactly as the compass is: the viewport's foreground list and
    // the face's own ruler, so it is on the screen and centred.
    if (!recClean) {   // (not while a take records -- recClean)
        const char *w = world_.terrain.woodName(pos_.x, pos_.z);
        const char *label = !std::strcmp(w, "pine")     ? "pine forest"
                            : !std::strcmp(w, "birch")  ? "birch forest"
                            : !std::strcmp(w, "oak")    ? "oak forest"   // the Smokies' (user 2026-09-27: "just oak forest")
                            : !std::strcmp(w, "cherry") ? "cherry forest"
                            : !std::strcmp(w, "tropics") ? "tropics"   // Kualoa, Oahu (2026-10-01)
                                                        : w;   // desert, arctic
        // AS BIG AS "loading..." (user 2026-09-27: "making the loading text
        // as big as the biome text") -- the same call, noticeText at scale
        // 1 with the same tracking, so the two can never drift apart. Under
        // the compass's letters and arrow when it is on.
        const float cpx = px3_ ? px3_->FontSize : maxf(1.0f, v2FontPx(fbH));
        float y = 12.0f;   // (the top: the compass strip above it is gone -- 2026-11-17)
        (void)cpx;
        // THE COORDINATES, UNDER THE COMPASS (user 2026-10-07: "combine the compass and
        // the coords into one button. put the coords underneath the compass. put them
        // next to each other horizontally") -- x y z on one line, the biome's size,
        // and the biome name a line lower. (They lived in the top-left corner under
        // the frame rate until now.)
        // A SLEEK COMPASS ABOVE THE COORDINATES (user 2026-11-22: "when turning on coordinates add a sleek compass at the
        // top... put it above the coords. make it modern using the modern text"): a heading tape in the website's Jost
        // (yFont_) -- 120 degrees across, a tick every 5, taller every 15, N E S W large and the four between small, N in
        // the site's red, the ends fading out, and the heading under a centre notch. On with the coords, off while a take
        // records (recClean -- the block this sits in)
        if (showCoords_ && (yFont_ || yBigFont_)) {
            ImFont *cf = yBigFont_ ? yBigFont_ : yFont_;
            ImDrawList *cdl = ImGui::GetForegroundDrawList();
            const float U = noticeUi_;
            const float cx = fbW * 0.5f, halfW = 210.0f * U, arc = 60.0f;
            const float labY = y, tickB = y + 30.0f * U;
            auto wrap180c = [](float d) {
                while (d > 180.0f) d -= 360.0f;
                while (d < -180.0f) d += 360.0f;
                return d;
            };
            auto fade = [&](float off) {   // 1 in the middle, 0 at the ends
                const float e = clampf((std::fabs(off) / arc - 0.55f) / 0.45f, 0.0f, 1.0f);
                return 1.0f - e * e * (3.0f - 2.0f * e);
            };
            auto col = [](int r, int g, int b, float a) { return IM_COL32(r, g, b, int(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f)); };
            auto cLabel = [&](const char *t, float x, float top, float size, ImU32 c, float a) {
                // CENTRED ON ITS INK (user 2026-11-22: "center the compass letters better on the tick"): the tracked face's
                // width carries spacing after the last letter, so the ink's own span -- first glyph's X0 to last's X1 --
                // is what sits on the tick
                const float gk = size / maxf(1.0f, cf->FontSize);
                float pen = 0.0f, ink0 = 1e9f, ink1 = -1e9f;
                for (const char *p = t; *p; ++p) {
                    const ImFontGlyph *g = cf->FindGlyph(ImWchar(*p));
                    if (!g) continue;
                    ink0 = std::min(ink0, pen + g->X0 * gk), ink1 = std::max(ink1, pen + g->X1 * gk);
                    pen += g->AdvanceX * gk;
                }
                if (ink1 < ink0) ink0 = 0.0f, ink1 = cf->CalcTextSizeA(size, FLT_MAX, 0.0f, t).x;
                const ImVec2 at(floorf(x - 0.5f * (ink0 + ink1) + 0.5f), floorf(top));
                // a SOFT shadow: nine faint copies round a small drop (as the coords' under it)
                for (int s = 0; s < 9; ++s) {
                    const float ang = 6.2831853f * float(s) / 8.0f, rr = s == 8 ? 0.0f : 1.6f * U;
                    cdl->AddText(cf, size, ImVec2(at.x + 1.0f * U + rr * std::cos(ang), at.y + 1.2f * U + rr * std::sin(ang)),
                                 col(0, 0, 0, 0.07f * a), t);
                }
                cdl->AddText(cf, size, at, c, t);
            };
            // (no hairline under the ticks -- user 2026-11-22: "remove the line under the ticks")
            const float lw = maxf(1.0f, 1.0f * U);
            static const char *kPts[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            for (int b = 0; b < 360; b += 5) {
                const float off = wrap180c(float(b) - yaw_);
                if (std::fabs(off) > arc) continue;
                const float x = cx + off / arc * halfW, a = fade(off);
                if (b % 45 == 0) {
                    const int k = b / 45;
                    const bool card = k % 2 == 0;
                    // (N in the settings switches' OFF red -- user 2026-11-22: "make the n for north slightly darker red" /
                    //  "same red in the ui switches when off": ui::rgb(255, 64, 64), as switchAt's, so it shows the same)
                    ImVec4 nRed = ui::rgb(255, 64, 64);
                    nRed.w = a;
                    const ImU32 c = k == 0 ? ImGui::GetColorU32(nRed) : col(238, 240, 244, (card ? 0.95f : 0.7f) * a);
                    // (the rest INVERT what is under them, drawn by drawCompassPass before this -- user 2026-11-22: "can you
                    //  make the font match the circle color? dynamic"; ImGui draws them only when that pass could not run)
                    if (k == 0 || !gCompassInverted) cLabel(kPts[k], x, card ? labY : labY + 5.0f * U, (card ? 22.0f : 15.0f) * U, c, a);
                    if (!gCompassInverted)
                        cdl->AddRectFilled(ImVec2(floorf(x - 0.5f * lw), tickB - 5.0f * U), ImVec2(floorf(x - 0.5f * lw) + lw, tickB),
                                           col(238, 240, 244, 0.8f * a));
                } else if (!gCompassInverted) {
                    const float h = (b % 15 == 0 ? 6.0f : 3.0f) * U;
                    cdl->AddRectFilled(ImVec2(floorf(x - 0.5f * lw), tickB - h), ImVec2(floorf(x - 0.5f * lw) + lw, tickB),
                                       col(238, 240, 244, (b % 15 == 0 ? 0.6f : 0.3f) * a));
                }
            }
            // (no notch and no heading number under it -- user 2026-11-22: "remove the green arrow and the number beneath it")
            y = tickB + 10.0f * U;
        }
        if (showCoords_) {
            const std::string where = fmt("%.0f  %.0f  %.0f", pos_.x, pos_.y, pos_.z);
            // (25% bigger since 2026-11-21 -- user: "make the coords at the top of the screen 25% bigger": 0.5 -> 0.625,
            //  the line under it moved down with it)
            // (noticeText's lettering, but a SOFT drop shadow -- user 2026-11-22: "make the drop shadow under the numbers at
            //  top softer": nine faint copies round a small drop, not one hard 2 px copy)
            {
                const float baseFs = px3_ ? px3_->FontSize : ImGui::GetFontSize();
                const float npx = baseFs * 0.625f * noticeUi_;
                ImFont *nf = yFont_ ? ((yBigFont_ && npx > 1.4f * yFont_->FontSize) ? yBigFont_ : yFont_)
                                    : (px3_ ? px3_ : ImGui::GetFont());
                const float sp = 1.5f * noticeUi_;
                auto adv = [&](char ch) {
                    const char one[2] = {ch, 0};
                    return nf->CalcTextSizeA(npx, 1e9f, 0.0f, one).x;
                };
                float wide = 0.0f;
                for (const char *p = where.c_str(); *p; ++p) wide += adv(*p) + sp;
                wide -= sp;
                if (nf->ConfigData) wide -= nf->ConfigData->GlyphExtraSpacing.x * (npx / maxf(1.0f, nf->FontSize));
                ImDrawList *ndl = ImGui::GetForegroundDrawList();
                const float U = noticeUi_;
                const ImU32 txt = IM_COL32(196, 204, 214, int(0.95f * 255.0f));
                float x = floorf(fbW * 0.5f - wide * 0.5f);
                for (const char *p = where.c_str(); *p; ++p) {
                    const char one[2] = {*p, 0};
                    for (int s = 0; s < 9; ++s) {
                        const float ang = 6.2831853f * float(s) / 8.0f, rr = s == 8 ? 0.0f : 1.8f * U;
                        ndl->AddText(nf, npx, ImVec2(x + 1.0f * U + rr * std::cos(ang), y + 1.4f * U + rr * std::sin(ang)),
                                     IM_COL32(0, 0, 0, 20), one);
                    }
                    ndl->AddText(nf, npx, ImVec2(floorf(x), floorf(y)), txt, one);
                    x += adv(*p) + sp;
                }
            }
            y += cpx * 0.625f * noticeUi_ * 1.6f;
        }
        // half size (user 2026-09-27), with "loading..." -- see app_hud.inl
        noticeText(pGui, label, fbW * 0.5f, y, 0.5f, 0.95f, ImVec4(0.93f, 0.93f, 0.9f, 1.0f), /*tracking=*/1.5f);
    }

    // ---- what the recorder has to say, top left ------------------------
    //
    // IT IS DRAWN INTO THE WINDOW, NOT INTO THE FRAME, so it can never end
    // up in the recording -- see the note at the capture site in
    // onFrameRender. The badge pulses because a recorder that is running is
    // the one piece of state where "I did not notice it was still on" is
    // expensive.
    //
    // THE PANEL OPENS ONLY WHEN THERE IS A LINE FOR IT, which the fps
    // readout used to guarantee and no longer does. An empty AutoResize
    // window is not nothing on the screen: it is a small rounded rectangle
    // in the corner with nothing inside it.
    //
    // So the saved notice is retired HERE, before the test, rather than
    // inside the window where it used to be -- expiring mid-draw would
    // leave exactly that empty rectangle for a frame.
    // ---- where you are, under the frame rate ---------------------------
    //
    // (user 2026-09-19: "give me a toggle for coords. x, y, and z coords.")
    //
    // THE PLAYER'S FEET, NOT THE EYE. pos_ is where the body stands, and a
    // coordinate readout is for knowing where you ARE -- somewhere to walk
    // back to, a spot to describe. The eye is 1.6 m of head above that and
    // would make every y a decimal nobody asked for.
    //
    // IN METRES, which is the unit the whole engine is written in and the
    // one /locate and every log line already print. Voxels would be ten
    // times the number and agree with nothing the player can read anywhere
    // else.
    //
    // IT SHARES THE CORNER, so it takes `below` from whatever drew above it
    // and hands it on -- the frame rate, then this, then the recorder. Two
    // readouts stacked on one another is two readouts and neither legible;
    // that is the rule the REC badge already follows.
    // (MOVED 2026-10-07: the readout is drawn under the compass now -- see the biome
    // name above. This corner block is kept off rather than deleted.)
    if (false && showCoords_) {
        const float pad = 3.0f;
        styleV2 style(pGui, px3_, 0.0f, fbH);
        ImGui::GetStyle().WindowPadding = ImVec2(pad, pad);
        Gui::Window cw2(pGui, "v2coords", {0, 0}, {0, 0}, kBare);
        px3Font face(px3_);
        ImGui::SetWindowFontScale(style.scale);
        ImGui::SetWindowPos(ImVec2(inset - pad, below - pad));
        const std::string line =
            fmt("%.0f  %.0f  %.0f", pos_.x, pos_.y, pos_.z);
        const ImVec2 sz = ImGui::CalcTextSize(line.c_str());
        below += sz.y + 8.0f;
        // A DROP SHADOW, like the frame rate's and for its reason: this
        // sits over open sky as often as over ground, and a pale number on
        // a pale cloud is not a readout.
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f),
                                            IM_COL32(0, 0, 0, 150), line.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(196, 204, 214));
        ImGui::TextUnformatted(line.c_str());
        ImGui::PopStyleColor();
    }

    // -- LIVE (user 2026-11-02: "the game should go live everytime I open it"): a red dot and the word in the top
    //    right corner while the stream is up, grey "offline" while it is trying again -- yours alone: ImGui is drawn
    //    after the stream takes its frame, so the viewers never see it --
    if (streamer_.wanted()) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        const bool on = streamer_.live();
        const float pulse = on ? 0.6f + 0.4f * std::sin(float(ImGui::GetTime()) * 3.0f) : 0.55f;
        const float r = 7.0f * std::max(1.0f, ds.y / 1080.0f);
        const ImVec2 c(ds.x - 22.0f * r, 2.6f * r);
        dl->AddCircleFilled(c, r, on ? ImColor(1.0f, 0.22f, 0.2f, pulse) : ImColor(0.6f, 0.62f, 0.66f, pulse), 20);
        if (px3_) ImGui::PushFont(px3_);
        const char *word = on ? "live" : (streamer_.state() == vb::Streamer::State::Starting ? "connecting" : "offline");
        dl->AddText(ImVec2(c.x + 1.8f * r, c.y - ImGui::GetFontSize() * 0.5f),
                    on ? ImColor(1.0f, 0.35f, 0.32f, 1.0f) : ImColor(0.75f, 0.77f, 0.8f, 0.9f), word);
        if (px3_) ImGui::PopFont();
    }

    if (savedTake_.valid() && nowSeconds() - savedAt_ >= kSavedNotice)
        savedTake_ = vb::Take{};
    if (recHintAt_ >= 0.0 && nowSeconds() - recHintAt_ >= kSavedNotice)
        recHintAt_ = -1.0;
    if (!recClean && (recorder_.busy() || savedTake_.valid() || recHintAt_ >= 0.0)) {   // (REC's own box: not while it records)
        styleV2 style(pGui, px3_, 0.60f, fbH);  // a lighter veil than the menu's
        Gui::Window hud(pGui, "v2hud", {0, 0}, {12, 12}, kBare);
        px3Font face(px3_);
        ImGui::SetWindowFontScale(style.scale);
        // UNDER THE FRAME RATE, not on top of it -- see `below`.
        ImGui::SetWindowPos(ImVec2(12.0f, below));
        if (recorder_.recording()) {
            const float pulse = 0.55f + 0.45f * std::sin(float(ImGui::GetTime()) * 4.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.30f, 0.30f, pulse));
            ImGui::TextUnformatted(
                fmt("REC  %s", clockLabel(recorder_.elapsed()).c_str()).c_str());
            ImGui::PopStyleColor();
            // The costs, only once they are non-zero. A held frame is the
            // recorder covering a hitch in the GAME; a dropped one is the
            // encoder falling behind the recorder. They are different
            // problems and the readout does not merge them.
            if (recorder_.heldFrames() || recorder_.droppedFrames()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(200, 160, 90));
                ImGui::TextUnformatted(fmt("  %lld held  %lld dropped",
                                           (long long)recorder_.heldFrames(),
                                           (long long)recorder_.droppedFrames())
                                           .c_str());
                ImGui::PopStyleColor();
            }
        } else if (recorder_.busy()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(255, 214, 120));
            ImGui::TextUnformatted("encoding...");
            ImGui::PopStyleColor();
        } else if (savedTake_.valid()) {
            // WHERE THE PERSON WHO PRESSED R IS ACTUALLY LOOKING. The take
            // is written and the recorder names it on stdout, but stdout is
            // behind the window -- and with nothing opening any more, a
            // silent stop is indistinguishable from a stop that failed.
            //
            // It FADES rather than waiting to be dismissed. An
            // acknowledgement is not a dialog: the thing wanted after a
            // take is the wood back, not another key to press.
            const double f = (kSavedNotice - (nowSeconds() - savedAt_)) / 1.2;
            const float a = float(f > 1.0 ? 1.0 : f);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(150, 220, 160, a));
            ImGui::TextUnformatted(fmt("saved  %s", savedTake_.path.c_str()).c_str());
            ImGui::PopStyleColor();
            ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(150, 158, 170, a));
            ImGui::TextUnformatted(fmt("  %lld frames  %s",
                                       (long long)savedTake_.frames,
                                       clockLabel(savedTake_.seconds()).c_str())
                                       .c_str());
            ImGui::PopStyleColor();
        }
        // -- WHERE THE RECORDER IS, FOR SOMEONE HOLDING A GUN -----------
        //
        // Raised by the reload in onKeyEvent, which is the one moment the
        // player has just pressed what they believe is the record key and
        // watched a magazine go in instead. It fades on the take notice's
        // own clock rather than waiting to be dismissed -- the thing
        // wanted in a firefight is the firefight, not another key.
        if (recHintAt_ >= 0.0) {
            const double f = (kSavedNotice - (nowSeconds() - recHintAt_)) / 1.2;
            const float a = float(f > 1.0 ? 1.0 : f);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(255, 214, 120, a));
            ImGui::TextUnformatted("ctrl+r records -- r reloads the gun");
            ImGui::PopStyleColor();
        }
    }

    // ---- the copyright, bottom centre, on the ESC menu (was always) ----
    //
    // The JS engine's #copyr watermark, brought over as it is written
    // there: the same wording, the same gold, the same 0.64 opacity, the
    // same ten pixels off the bottom edge, centred. Its own note says why
    // it sits outside every overlay over there -- "it has to survive on the
    // loading screen, in play and on the esc menu alike" -- and the same
    // holds here, which is why it is drawn unconditionally rather than
    // beside the readout that comes and goes.
    //
    // THE (c) IS A LETTER AND A RING, and that is not a flourish: the 3x3
    // pixel face has no copyright glyph, so that engine builds the mark out
    // of a px3 "c" with a circle drawn round it. Anything else -- a Unicode
    // (c) from a fallback face, or the two characters -- is a different
    // typeface in the middle of a word. Same trick here, with the circle on
    // the window's own draw list.
    //
    // NOT IN THE RECORDING, like every other thing drawn here: the capture
    // happens in onFrameRender, upstream of the whole interface. That
    // matches the engine it comes from, whose watermark is a DOM element
    // over a canvas the recorder never sees.
    // ...NOW ONLY ON THE ESC MENU (user 2026-10-18: "Remove "2026 voxelbit - all rights reserved" from the bottom. only
    // have it when in the esc menu. remove it in gameplay"): the pause room, and the settings panel opened from it
    if (pauseOpen_ || menuOpen_) {
        // Padding, and it is NOT what keeps the ring off the window's
        // clip edge -- see the PushClipRectFullScreen below. Raising this
        // was the first fix tried and it cannot work, for a reason worth
        // writing down: ImGui insets InnerClipRect by HALF the window
        // padding but places the CURSOR at the full padding, so every
        // pixel added here moves the text one pixel further from the left
        // edge and the clip only half a pixel to meet it. The margin grows
        // at half a pixel per pixel spent, and the ring -- which starts to
        // the LEFT of the text origin -- keeps losing the race.
        const float pad = 11.0f;
        styleV2 style(pGui, px3_, 0.0f, fbH);  // no panel behind it either
        ImGui::GetStyle().WindowPadding = ImVec2(pad, pad);
        Gui::Window cop(pGui, "v2copy", {0, 0}, {0, 0}, kBare);
        px3Font face(px3_);
        // -- A QUARTER SMALLER (user 2026-09-21) -----------------------
        //
        // SCALE, NOT A FONT SIZE. px3_ is baked at one size and ImGui
        // scales the atlas, so the window scale is the only lever -- the
        // same note the settings heading carried when it wanted twice.
        //
        // EVERYTHING BELOW MEASURES ITSELF, so nothing else moves: the
        // width comes from CalcTextSize, the centring divides by it, and
        // the (c) ring is sized in em of the glyph it encircles. This is
        // the second 25% the line has taken -- it was cut from 7px to
        // 5.25px when it landed -- and it still reads because a pixel
        // face has no hinting to lose.
        ImGui::SetWindowFontScale(style.scale * 0.75f);

        // A SPACE AFTER THE c, so the ring has somewhere to be. That engine
        // gets the room from a flex box; here the gap is the space glyph.
        static const char *kMark = "c";
        static const char *kRest = " 2026 voxelbit - all rights reserved";
        const ImVec2 ms = ImGui::CalcTextSize(kMark);
        const ImVec2 rs = ImGui::CalcTextSize(kRest);
        const float wide = ms.x + rs.x;
        ImGui::SetWindowPos(ImVec2((fbW - wide) * 0.5f - pad, fbH - rs.y - 10.0f - pad));

        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        // -- OUT FROM UNDER THE WINDOW'S CLIP RECTANGLE -----------------
        //
        // Everything here is drawn by hand at absolute positions, and the
        // ring reaches further left than the cursor this window sized
        // itself around -- so an auto-resized window's rectangle is simply
        // the wrong shape to clip it by, and it was shaving the left of
        // the circle. The stroke read one pixel there against two on the
        // right, which is what a half-clipped stroke looks like and why an
        // angular PRESENCE test scored it a clean hundred per cent: enough
        // of it survived to be found, and the wrong half was measured.
        //
        // The overlay is screen furniture at a fixed corner, so it is
        // pinned to the screen and clipped by nothing else. Popped below.
        dl->PushClipRectFullScreen();
        // The shadow first, the whole line at once -- #copyr carries one
        // too, and without it gold on a bright sky is unreadable.
        dl->AddText(ImVec2(at.x + 1.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 150), kMark);
        dl->AddText(ImVec2(at.x + ms.x + 1.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 150), kRest);

        // THE ONE THING THAT DOES NOT FOLLOW THE PANEL -- see kGoldLight.
        const ImU32 gold = ImGui::GetColorU32(ui::kGoldLight(0.64f));
        dl->AddText(at, gold, kMark);
        dl->AddText(ImVec2(at.x + ms.x, at.y), gold, kRest);
        // -- THE RING, ROUND THE INK AND NOT ROUND THE LINE BOX --------
        //
        // CalcTextSize answers with the ADVANCE and the LINE HEIGHT, which
        // is a box the letter merely sits somewhere inside: for a lowercase
        // c that box is most of a line tall and the ink is a short bar
        // across the middle of it. Centring on that box put the circle high
        // and sized it to the leading, which is why it read as a letter
        // next to a circle rather than as a copyright mark.
        //
        // The glyph's own extent is the right thing to ask for, and ImGui
        // will give it: FindGlyph returns the ink box in the font's base
        // units, so scaling by the ratio of the current size to that base
        // puts it in pixels. The ring is then concentric with the letter by
        // construction, at any font size and after any SetWindowFontScale.
        //
        // HALF #copyr's 0.14 em OF THICKNESS, AND A PIXEL MORE RADIUS.
        //
        // The border width that is right in CSS is not right here, and the
        // reason is the size: at this text size 0.14 em is a stroke almost
        // as wide as the hole it encloses, so the ring filled in and the
        // gold c vanished ON TOP of gold. What was left to read was the c's
        // SHADOW -- a dark notch in a solid disc, sitting down and right of
        // centre because a shadow is offset by definition. The letter was
        // centred the whole time; there was nothing to see it against.
        //
        // So the stroke is halved and the circle grows by a pixel, which
        // puts daylight back between the ink and the ring. That is what the
        // CSS is really buying at ITS size, and this is the same look
        // arrived at through this font's numbers rather than through that
        // one's.
        {
            const ImFont *fnt = ImGui::GetFont();
            const ImFontGlyph *gl = fnt ? fnt->FindGlyph((ImWchar)'c') : nullptr;
            const float em = ImGui::GetFontSize();
            float cx = at.x + ms.x * 0.5f, cy = at.y + ms.y * 0.5f, rad = ms.x * 0.62f;
            if (gl && fnt->FontSize > 0.0f) {
                const float k = em / fnt->FontSize;
                const float x0 = at.x + gl->X0 * k, x1 = at.x + gl->X1 * k;
                const float y0 = at.y + gl->Y0 * k, y1 = at.y + gl->Y1 * k;
                cx = (x0 + x1) * 0.5f;
                // THE GLYPH BOX IS THE CENTRE. There WAS a pixel of
                // correction here, on the strength of a measurement that
                // said the c sat low in the ring -- and the measurement was
                // of the wrong thing. It was taken while the stroke was
                // 0.14 em, thick enough that the gold c disappeared into
                // gold and the only mark left to find was the c's SHADOW,
                // which is offset +1,+2 because that is what a shadow is.
                // So a shadow was measured and the ring was moved down to
                // meet it.
                //
                // With the stroke halved the letter is visible and can be
                // measured directly: ink rows 1963-1974 about a ring
                // spanning 1959-1980, which is the box centre exactly. The
                // correction is removed rather than re-tuned -- the metrics
                // were right the whole time.
                cy = (y0 + y1) * 0.5f;
                // TWO PIXELS MORE AIR (user 2026-09-07), on top of the one
                // the thinner stroke bought back. em * 0.13 is the gap
                // #copyr gets from its box-sizing; the constant beside it
                // is this face's, which is small enough that a proportional
                // term alone cannot buy a whole pixel.
                rad = maxf(x1 - x0, y1 - y0) * 0.5f + em * 0.13f + 3.0f;
            }
            const float ring = maxf(1.0f, em * 0.07f);
            // -- THE DARK IS AN OUTLINE, NOT A DROP SHADOW ---------------
            //
            // It was a drop shadow at the text's own +1,+2, and that ate
            // the left of the circle. A GLYPH is a solid block, so an
            // offset shadow only ever peeks out from behind it; a thin RING
            // is a one-pixel stroke, and an offset of one pixel lands the
            // dark arc squarely underneath it. The anti-aliased gold then
            // blends with black and the stroke muddies to nothing.
            //
            // Measured on a 16x crop before and after: coverage round the
            // left of the ring was 47-50% against 75-96% everywhere else,
            // and only the left -- because the y offset of two clears the
            // stroke while the x offset of one is about the width of it.
            //
            // So the dark is drawn CONCENTRIC and two pixels wider instead.
            // The gold covers the middle of it and dark shows on both
            // edges, which is what an outline is: the same contrast against
            // bright ground, and no side of the circle can be eaten because
            // nothing is offset into it.
            dl->AddCircle(ImVec2(cx, cy), rad, IM_COL32(0, 0, 0, 150), 0, ring + 2.0f);
            dl->AddCircle(ImVec2(cx, cy), rad, gold, 0, ring);
        }
        dl->PopClipRect();
        // The window has to be told how much it is holding: everything
        // above went straight to the draw list, which ImGui does not
        // measure. Without this the box is empty and collapses.
        ImGui::Dummy(ImVec2(wide, rs.y));
    }

    // ---- [G] held: the biome menu -------------------------------------
    // See biomeMenu_. One card in the settings' skin, centred, a button a
    // biome; a click goes there, letting go of G closes it.
    // V2_BIOME_MENU_TEST opens it and holds it open, so a --shot-ui run can
    // capture it without a key held.
    // -- (THE 2D PILLS ARE OFF: the menu is gold 3D text in the world since 2026-10-07,
    //    user: "replace the current teleport ui with 3d text ui ... make the letters
    //    gold" -- see ForestApp::tickTeleport3d, which also opens it for the test and
    //    closes it when TAB is let go. Kept below, not drawn.)
    static const bool kMenuTest = std::getenv("V2_BIOME_MENU_TEST") != nullptr;
    (void)kMenuTest;
    if (false && biomeMenu_) {
        bool close = !kMenuTest && !tabHeld();   // [TAB] held -- see the key in app_input.inl
        int pick = -1;
        if (!close) {
            const std::vector<BiomeItem> items = biomeMenuItems();
            cardSkin skin;
            px3Font face(px3_);
            ImGui::SetNextWindowPos(ImVec2(fbW * 0.5f, fbH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            // -- NO BOX, AND THE BIOMES ARE THE WEBSITE'S GOLD BUTTON (user
            //    2026-09-29: "remove the outerline/box on the teleport box.
            //    make the biome lavels a gold button, like the download
            //    button on the website") ----------------------------------
            // The window is only a layout now: no fill, no border, no gold
            // edge. Each biome is voxelbit.net's .dl -- a pill, a vertical
            // gradient #ffe9a6 -> #ffd76a (46%) -> #e0a72e, dark #241a05
            // text, a soft drop shadow, a 1 px white highlight under its top
            // edge, and a 3 px lift on hover -- drawn by hand, since ImGui
            // has no gradient for a rounded shape: one scanline at a time.
            ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::Begin("##v2biomes", nullptr, cardWinFlags() | ImGuiWindowFlags_NoMove);
            if (!px3_) ImGui::SetWindowFontScale(v2FontPx(fbH) / maxf(1.0f, ImGui::GetFontSize()));
            const float bw = maxf(220.0f, fbH * 0.16f);
            const float bh = ImGui::GetFrameHeight() * 1.35f;
            const float sc = bh / 30.0f;   // the site's px, scaled to this pill
            ImDrawList *dl = ImGui::GetWindowDrawList();
            // THE HEADING, with a dark ring so it reads over any ground now
            // that nothing is behind it.
            {
                const char *head = "teleport";
                const ImVec2 ts = ImGui::CalcTextSize(head);
                ImGui::SetCursorPosX(ImGui::GetStyle().WindowPadding.x + maxf(0.0f, (bw - ts.x) * 0.5f));
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float o = maxf(1.0f, sc * 1.2f);
                for (int k = 0; k < 8; ++k) {
                    const float a = float(k) * 0.785398f;
                    dl->AddText(ImVec2(at.x + cosf(a) * o, at.y + sinf(a) * o), IM_COL32(0, 0, 0, 170), head);
                }
                cardHead(head);
            }
            ImGui::Dummy(ImVec2(bw, bh * 0.35f));
            auto lerpCol = [](const float *a, const float *b, float t, float alpha) {
                return IM_COL32(int(a[0] + (b[0] - a[0]) * t), int(a[1] + (b[1] - a[1]) * t),
                                int(a[2] + (b[2] - a[2]) * t), int(alpha * 255.0f));
            };
            static const float kTop[3] = {255, 233, 166}, kMid[3] = {255, 215, 106}, kBot[3] = {224, 167, 46};
            // HALF THE GAP (user 2026-09-29: "decrease the gaps in between
            // the teleport pills by half"): it was two item spacings plus a
            // 0.28-pill spacer; now one spacing of half that.
            const float gap = 0.5f * (2.0f * ImGui::GetStyle().ItemSpacing.y + bh * 0.28f);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, gap));
            for (size_t i = 0; i < items.size(); ++i) {
                // NO "(here)" (user 2026-09-29: "remove the (here) in the biome menu")
                const std::string &text = items[i].name;
                const ImVec2 c0 = ImGui::GetCursorScreenPos();
                ImGui::PushID(int(i));
                if (ImGui::InvisibleButton("##gold", ImVec2(bw, bh))) pick = int(i);
                const bool hovNow = ImGui::IsItemHovered();
                // THE HOVER EASES IN AND OUT, as the site's 0.16 s ease does
                // ("make the hover transition smooth, not instant"): each pill
                // keeps its own 0..1 and chases the hover with a ~50 ms time
                // constant. (Not ImGui's state storage: that reaches GImGui,
                // which Falcor.dll does not export -- the link fails.)
                static float pillEase[32] = {};
                float &ease = pillEase[i & 31u];
                ease += ((hovNow ? 1.0f : 0.0f) - ease) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.05f));
                const float hv = ease;
                ImGui::PopID();
                const float lift = -3.0f * sc * hv;
                const float x0 = c0.x, x1 = c0.x + bw, y0 = c0.y + lift, y1 = y0 + bh, r = bh * 0.5f;
                dl->PushClipRectFullScreen();
                // the drop shadow: 0 4.5px 15px rgba(0,0,0,.45), deeper on hover
                const float sy = (4.5f + 3.0f * hv) * sc, blur = (15.0f + 4.5f * hv) * sc;
                const float sa = 0.45f + 0.05f * hv;
                for (int k = 6; k >= 1; --k) {
                    const float e = blur * float(k) / 12.0f;
                    dl->AddRectFilled(ImVec2(x0 - e, y0 + sy - e), ImVec2(x1 + e, y1 + sy + e),
                                      IM_COL32(0, 0, 0, int(255.0f * sa / 6.0f)), r + e);
                }
                // the pill, scanline by scanline down the gradient
                const int rows = maxi(2, int(bh));
                for (int y = 0; y < rows; ++y) {
                    const float t = (float(y) + 0.5f) / float(rows);
                    const float dy = (float(y) + 0.5f) - r;
                    const float in = r - sqrtf(maxf(0.0f, r * r - dy * dy));
                    const ImU32 col = t < 0.46f ? lerpCol(kTop, kMid, t / 0.46f, 1.0f)
                                                : lerpCol(kMid, kBot, (t - 0.46f) / 0.54f, 1.0f);
                    dl->AddRectFilled(ImVec2(x0 + in, y0 + float(y)), ImVec2(x1 - in, y0 + float(y) + 1.0f), col);
                }
                // a soft rim so the scanlined ends are not stair-stepped
                dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(224, 167, 46, 150), r, 0, 1.0f);
                // inset 0 1px 0 rgba(255,255,255,.55)
                {
                    const float dy = 1.5f - r, in = r - sqrtf(maxf(0.0f, r * r - dy * dy));
                    dl->AddRectFilled(ImVec2(x0 + in, y0 + 1.0f), ImVec2(x1 - in, y0 + 2.0f),
                                      IM_COL32(255, 255, 255, 140));
                }
                const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
                dl->AddText(ImVec2(x0 + (bw - ts.x) * 0.5f, y0 + (bh - ts.y) * 0.5f), IM_COL32(36, 26, 5, 255),
                            text.c_str());
                dl->PopClipRect();
            }
            ImGui::PopStyleVar(1);   // the pills' spacing
            ImGui::End();
            ImGui::PopStyleVar(1);
            ImGui::PopStyleColor(1);
            if (pick >= 0) {
                close = true;
                respawnToBiome(items[size_t(pick)].key);
            }
        }
        if (close) {
            biomeMenu_ = false;
            setCapture(true);
        }
    }

    // ---- the console --------------------------------------------------
    // Drawn before the settings panel and independently of it: T and Y are
    // separate surfaces and either may be up without the other.
    if (consoleOpen_) {
        const float cw = fbW > 0 ? float(fbW) : 1280.0f;
        const float margin = 12.0f;  // the HUD's inset, so the two line up
        const float boxW = minf(cw - margin * 2.0f, 720.0f);
        // THE BOX DRAWS NOTHING ANY MORE (user 2026-10-19: "put the text in
        // 3d space like the rest of the 3D ui"). The line, its caret, the
        // ghost and the reply are holo words at the bottom left of the view
        // -- see tickConsole3d (ui/app_hud.cpp). This window is only the
        // keyboard: focus, Tab, Enter and Escape all still come through it.
        // INVISIBLE BY ALPHA SET INSIDE IT, NOT BEFORE: ImGui hides (and
        // skips the items of) a window whose Begin sees alpha 0, which
        // would take the text field with it. No background or border, so
        // Begin itself draws nothing either.
        ImGui::SetNextWindowPos(ImVec2(cw * 0.5f, margin), ImGuiCond_Always,
                                ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(boxW, 0.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##v2console", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
    // PUSHED BY HAND HERE, because the console is the one surface that is
    // not a Gui::Window inside a styleV2 -- it is a bare ImGui window with
    // its own End() below, and the pop has to happen before that End.
    if (px3_) ImGui::PushFont(px3_);
        // The caret has to be taken on the frame the box appears, or the
        // first keystroke is eaten deciding what is focused.
        if (consoleFocus_) {
            ImGui::SetKeyboardFocusHere();
            consoleFocus_ = false;
        }
        // NOTHING IS DRAWN ABOVE THE PROMPT ANY MORE. The reply used to
        // sit here, stacked over the input the way a game console reads,
        // but Enter now shuts the box before it could be read -- so the
        // reply moved to the fading line at the foot of this branch, which
        // takes over this exact corner once the window is gone.
        ImGui::TextUnformatted(">");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        bool submitted = false;
        // ------------------------------------------ TAB COMPLETES THE WORD
        // ImGui fires CallbackCompletion on Tab, which is also the only way
        // to get Tab at all -- the key otherwise moves focus between widgets
        // and never reaches the box.
        //
        // It commits to the COMMON PREFIX of the matches, not to the first
        // one: with `l` typed and lake1/lake2/longs all matching, Tab gives
        // `l` back and the ghost shows what the first match would be. A
        // completion that guesses is worse than one that waits.
        auto completeCb = [](ImGuiInputTextCallbackData *d) -> int {
            // EVERY FRAME (CallbackAlways): where the caret is, for the 3D line's underscore
            gConsoleCaret = d->CursorPos;
            // UP AND DOWN WALK THE LINES TYPED BEFORE (user 2026-12-08: "let me type the up arrow while in the command
            // console, to select a previous command"): up the last, up again the one before; down back toward the newest,
            // past it an empty line
            if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
                if (gConsoleHistN <= 0) return 0;
                const int n = std::min(gConsoleHistN, kConsoleHist);
                int at = gConsoleHistAt;
                if (d->EventKey == ImGuiKey_UpArrow) at = at < 0 ? 0 : std::min(at + 1, n - 1);
                else if (d->EventKey == ImGuiKey_DownArrow) at = at < 0 ? -1 : at - 1;
                else return 0;
                gConsoleHistAt = at;
                d->DeleteChars(0, d->BufTextLen);
                if (at >= 0) d->InsertChars(0, gConsoleHist[(gConsoleHistN - 1 - at) % kConsoleHist]);
                return 0;
            }
            if (d->EventFlag != ImGuiInputTextFlags_CallbackCompletion) return 0;
            auto *self = static_cast<ForestApp *>(d->UserData);
            const std::string line(d->Buf, d->Buf + d->BufTextLen);
            const std::vector<std::string> hits = self->completions(line);
            if (hits.empty()) return 0;
            const std::string pre = commonPrefix(hits);
            const size_t cut = line.find_last_of(' ');
            const size_t tokStart = (cut == std::string::npos) ? 0 : cut + 1;
            if (pre.size() <= line.size() - tokStart) return 0;   // nothing to add
            d->DeleteChars(int(tokStart), int(line.size() - tokStart));
            d->InsertChars(int(tokStart), pre.c_str());
            // One match and it is complete: add the space so the next token
            // can be typed straight away.
            if (hits.size() == 1) d->InsertChars(d->CursorPos, " ");
            return 0;
        };
        bool helpAsked = false;   // (Enter on "/help": the list -- v2HelpOpen -- and the box stays)
        if (ImGui::InputText("##cmd", consoleBuf_, sizeof(consoleBuf_),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_CallbackCompletion |
                                 ImGuiInputTextFlags_CallbackHistory |
                                 ImGuiInputTextFlags_CallbackAlways,
                             completeCb, this)) {
            // CHAT (networking stage 1, 2026-11-01): joined, a line that is not a /command is said to everyone; the
            // players' build has the box for that alone, and the joining verbs
            const std::string typed(consoleBuf_);
            // (kept for the up arrow -- not an empty line, not the one just before it again, never a /login's password)
            {
                const size_t f = typed.find_first_not_of(' ');
                const bool login = f != std::string::npos && typed.compare(f, 6, "/login") == 0;
                const bool same = gConsoleHistN > 0 && typed == gConsoleHist[(gConsoleHistN - 1) % kConsoleHist];
                if (f != std::string::npos && !login && !same) {
                    std::snprintf(gConsoleHist[gConsoleHistN % kConsoleHist], sizeof gConsoleHist[0], "%s", typed.c_str());
                    ++gConsoleHistN;
                }
                gConsoleHistAt = -1;
            }
            {
                std::string t = typed;
                while (!t.empty() && t.back() == ' ') t.pop_back();
                const size_t f0 = t.find_first_not_of(' ');
                t = f0 == std::string::npos ? std::string() : t.substr(f0);
                for (char &ch : t) ch = char(std::tolower((unsigned char)ch));
                helpAsked = t == "/help";
            }
            const size_t first = typed.find_first_not_of(' ');
            const bool slashed = first != std::string::npos && typed[first] == '/';
            if (first == std::string::npos) consoleMsg_.clear();
            else if (!slashed && !netIsLogin(typed) && (netChatting() || opt_.playerBuild)) netSay(typed), consoleMsg_.clear();   // (a /login is never said)
            else if (opt_.playerBuild) {
                const size_t vAt = first + (slashed ? 1 : 0), vEnd = typed.find(' ', first);
                std::string v = typed.substr(vAt, vEnd == std::string::npos ? std::string::npos : vEnd - vAt);
                for (char &c : v) c = char(tolower((unsigned char)c));
                consoleMsg_.clear();   // (an empty answer keeps a notice the command made -- chatAdd's, /join's "joining ...")
                std::string reply = v == "join" || v == "leave" || v == "name" || v == "login" || v == "logout" || v == "players" || v == "say" || v == "web" ||
                                      v == "youtube" || v == "home" ||
                                      // THE VEHICLES (user 2026-11-17: "enable the prompt box for players. they should be able to spawn
                                      // the plane, car, etc"): /car, /plane, /jet, /boat -- with their names and "out"
                                      v == "car" || v == "plane" || v == "jet" || v == "boat" || v == "reset" ||   // (/reset: 11-20)
                                      v == "canoe" ||     // (/canoe: 11-28, the cedar canoe -- not on the list below)
                                      v == "smokies" ||   // (the place by name: 11-21; /cascades + /rockies removed 11-23)
                                      v == "rtp"          // (a random teleport on this map / in this level: 11-23)
                                  ? runCommand(typed)
                                  : "/car, /plane, /jet, /boat, /reset, /rtp, /smokies, /home, /join, /leave, /name <name>, /login <name> <password>, /logout, /players, /web, /youtube -- anything else is chat";
                if (!reply.empty()) consoleMsg_ = reply;
            } else {
                consoleMsg_.clear();   // (as above: a command's notice survives its empty answer)
                const std::string reply = runCommand(typed);
                if (!reply.empty()) consoleMsg_ = reply;
            }
            std::memset(consoleBuf_, 0, sizeof consoleBuf_);   // (all of it: a /login's password is not left lying in it)
            // CLOSES ON ENTER. A command is meant to be one keystroke to
            // open, the line, and done -- back in the wood looking at what
            // it did rather than reading past a box. The reply is not lost
            // with the window: it is handed to the fading line below, which
            // draws in exactly this corner for a few seconds afterwards.
            consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
            submitted = true;
        }
        // (THE LINE TAKES THE KEYS BACK -- user 2026-11-19: "after I type /help and enter.... I cant type anymore": with
        //  the /help list's pointer up, a click -- on the drawn box, a pill, anywhere -- fell outside this hidden field and
        //  left it; while the box is up and nothing else holds the keys, it is focused again next frame)
        if (!ImGui::IsItemActive() && !submitted && consoleOpen_ && !ImGui::IsAnyItemActive()) consoleFocus_ = true;
        // (THE GHOST -- the rest of the best match, dimmed after the caret --
        //  is drawn in the world with the line now: tickConsole3d.)

        // ---- ESC CLOSES IT, AND IT HAS TO BE ASKED HERE ----------------
        //
        // Not in onKeyEvent, which never sees the key. Falcor dispatches
        // keyboard as
        //
        //     if (mShowUI && mpGui->onKeyboardEvent(e)) return;   // eaten
        //     ... onKeyEvent(e);                                  // skipped
        //
        // and Gui::onKeyboardEvent returns io.WantCaptureKeyboard, which is
        // TRUE for every key while a text field is active. So the whole app
        // is deaf while you are typing -- by design, or typing "f" would
        // toggle fly mode.
        //
        // ImGui's own InputText does handle Escape, but only by reverting
        // the edit and dropping focus. That left the box open and unfocused
        // and took a second Escape to actually shut, which is what this is
        // fixing.
        //
        // IsKeyPressed rather than reading io.KeysDown: it is edge
        // triggered, so holding Escape does not close this and then arm the
        // quit on the next frame. ImGuiKey_Escape resolves because Falcor
        // populates io.KeyMap (Gui.cpp), which is worth knowing -- most of
        // its KeysDown indices are Falcor's own key codes, not ImGui's.
        const bool escaped = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (px3_) ImGui::PopFont();
        ImGui::PopStyleVar();   // the alpha pushed inside the window
        ImGui::End();
        ImGui::PopStyleVar();   // ...and the border pushed before it
        // Closed AFTER End(), because setConsoleOpen may hand the mouse
        // back and the window still has to be finished either way. Escape
        // throws the line away and takes the old reply with it; Enter has
        // already run the line and wants the reply left up.
        if (escaped) {
            consoleMsgUntil_ = 0.0;
            v2HelpOpen(false);
            setConsoleOpen(false);
        } else if (submitted && helpAsked) {
            // ("/help" + Enter: the list under the box, the box kept open for the wheel and the next line -- no reply)
            consoleMsg_.clear();
            consoleMsgUntil_ = 0.0;
            v2HelpOpen(true);
            // (THE LINE KEEPS THE KEYS -- user 2026-11-19: "after I type /help I cant type any other commands": a focus asked
            //  here, after the box's window had ended, went nowhere; the box's own refocus on its next frame, as on opening)
            consoleFocus_ = true;
        } else if (submitted) {
            v2HelpOpen(false);
            setConsoleOpen(false);
        }
    }
    // (WHAT THE COMMAND SAID, after the box has gone, is drawn in the world
    //  too, where the line was: tickConsole3d.)

    // THE NOTICE, BEFORE THE EARLY RETURN. The settings panel is the one
    // thing that suppresses it and drawNoticeGui makes that decision
    // itself -- putting it after this line would mean the banner only ever
    // showed with the menu open, which is exactly backwards.
    drawNoticeGui(pGui);
    drawMinimap();   // the map in the top right, always up (ui/app_hud.cpp) -- [M] is the map view
    drawMapDot();    // ...and the map view's red dot where the player stands
    drawWebPanel();  // ...and the web panel over all of it, when it is up (ui/app_web.cpp)

    if (!menuOpen_) return;
    // THE 3D LAYOUT DRAWS NO CARDS (user 2026-10-07: "when I press \ to switch,
    // remove the old ui from the screen and only have the new 3d ui in the middle
    // of the screen") -- the sound slider in the world is all of it; see
    // tickVolume3d. [\] again brings the cards back where they were.
    if (settings3d_) return;

    styleV2 style(pGui, px3_, 1.0f, fbH);
    // ITS OWN FLAGS, and both differences from the readout matter.
    //
    // AllowMove, because without it Falcor passes ImGuiWindowFlags_NoMove
    // and the panel cannot be dragged no matter what the position code
    // does. That was half of why it sat still; the other half was the
    // re-centring below.
    //
    // NOT AutoResize, because the panel has outgrown the screen. Auto-sized
    // windows do not scroll -- they simply grow, and the rows past the
    // bottom edge become unreachable. Giving it an explicit height capped
    // to the window turns the overflow into a scrollbar.
    // -- ...AND THE PANEL ITSELF HAS NO BOX ---------------------------
    //
    // (user 2026-09-20: "remove the big box that encompasses the smaller
    //  box categories. I want to see 3 seperate boxes.")
    //
    // THREE CARDS INSIDE A FOURTH IS A NESTED BOX, and nesting is the one
    // thing a card layout must not do: the outer fill says "these belong
    // together" at the same moment the inner three say "these are
    // separate", so the eye is told both at once. The cards ARE the panel
    // now -- the window keeps its position, its drag and its scrollbar,
    // and draws nothing of its own.
    //
    // PUSHED HERE RATHER THAN IN styleV2, which is shared: the water
    // panel, the stack and the HUD are each a single box and the fill is
    // right for every one of them.
    //
    // DECLARED BEFORE THE WINDOW, and that is the whole of why it is a
    // struct. ImGui reads these at Begin and they must be popped after
    // End -- Gui::Window ends in its DESTRUCTOR, so the only way to pop
    // afterwards is to be destroyed afterwards, which means being
    // constructed first.
    // -- THE PLACEMENT, ONCE, FOR THREE WINDOWS ---------------------
    //
    // See cardFlags/cardSkin. The three boxes are separate windows, so
    // ImGui owns each one's position from the first frame onward and this
    // only has to say where they START: side by side, centred, a fifth of
    // the way down. After that they are the player's to put anywhere, and
    // ImGui remembers each independently -- which is the whole ask.
    const float cw = ImGui::CalcTextSize("0").x * style.scale;
    // The trough, the gap, and the label beside it -- the same arithmetic
    // the one-column panel used, so every row is the width it was.
    float sliderW = 3.0f * 12.0f * cw;
    float colW = sliderW + 26.0f * cw + 32.0f;
    cardGap_ = kCardGapCh * cw;
    const float room = fbW * 0.98f;
    if (colW * 3.0f + cardGap_ * 2.0f > room) {
        // The TROUGHS give, never the labels: a shorter slider is still a
        // slider and a wrapped label is a broken row.
        sliderW = maxf(8.0f * cw,
                       sliderW - (colW * 3.0f + cardGap_ * 2.0f - room) / 3.0f);
        colW = sliderW + 26.0f * cw + 32.0f;
    }
    Gui::setSliderWidth(sliderW);

    // -- CONTROLS IS AS WIDE AS THE KEY LIST -------------------------
    //
    // The keys are laid out in COLUMNS (see keyHelpText) and the column
    // width the sliders want is narrower than the widest of those lines.
    // Pinned to it, the list was simply cut off at the window's edge --
    // captured and seen. Wrapping is not an option for text that is
    // already a table, so the window takes the width its content needs
    // and the two beside it are placed past THAT rather than past a
    // column they do not occupy.
    const float keyW = ImGui::CalcTextSize(keyBriefText()).x * style.scale;
    const float ctlW = maxf(colW, keyW + 4.0f * cw);

    // The hover index is per FRAME and per panel -- see hoverSlider.
    sliderN_ = 0;
    sliderHot_ = sliderHotNext_;
    sliderHotNext_ = -1;

    // ...AND THE GROWTH, ON THE FRAME CLOCK. Shrink the row that is being
    // left before adopting the one being entered; only when it has reached
    // zero does the circle change rows, so it never jumps the gap.
    {
        const float step = maxf(0.0f, ImGui::GetIO().DeltaTime) / kGrabGrowSec;
        if (sliderShown_ != sliderHot_) {
            sliderGrow_ -= step;
            if (sliderGrow_ <= 0.0f) {
                sliderGrow_ = 0.0f;
                sliderShown_ = sliderHot_;
            }
        } else {
            sliderGrow_ = clampf(sliderGrow_ + (sliderHot_ >= 0 ? step : -step), 0.0f, 1.0f);
        }
    }

    // -- TWO COLUMNS, AND THE BLOCK IS CENTRED ----------------------
    //
    // (user 2026-09-20: "move general under visuals. then move everything
    //  to the center of the screen.")
    //
    // CONTROLS IS THE TALL ONE -- it holds the whole key list -- so
    // stacking the two short boxes beside it is what squares the block
    // off. Three in a row left a wide strip of nothing under the two
    // that end early.
    //
    // CENTRING NEEDS THE HEIGHTS AND THE HEIGHTS NEED A FRAME. An
    // auto-sized window does not know how tall it is until it has been
    // laid out once, so the first placement uses whatever the last frame
    // measured -- zero, the first time -- and `menuPlaced_` is withheld
    // until all three have reported. The panel therefore settles on its
    // second frame and then stops moving, which is one frame nobody sees
    // and no guessed constants.
    // -- A SCREEN THAT CHANGED SIZE HAS NOT BEEN PLACED ON -------------
    //
    // (user 2026-09-22: "settings completely glitch out on the screen when
    //  going from fullscreen to windowed. and vice versa. keep the settings
    //  in the center of the screen at all times.")
    //
    // menuPlaced_ LATCHES, and that is right -- the boxes settle on their
    // second frame and then stop moving, so a card is the player's to drag
    // afterwards. What it was missing is that the latch is a statement
    // about a SCREEN SIZE: four absolute positions worked out from fbW and
    // fbH. Change those and the positions are answers to a question nobody
    // is asking any more, which at a fullscreen toggle means the block
    // sitting wherever it landed, off centre and overlapping.
    //
    // So the size is remembered with the placement and compared against the
    // live one. It re-centres on a fullscreen toggle, on a drag to a
    // monitor of another size, and on an ordinary window resize -- all of
    // which are the same event as far as this is concerned.
    //
    // THE STEADY TEST IS RESTARTED TOO, not just the flag. It compares each
    // card's height with last frame's, and at a resize last frame's belongs
    // to the old screen -- leaving it would let the very first frame at the
    // new size look "steady" and latch a placement made from stale heights,
    // which is the two-boxes-on-top-of-each-other the note below describes.
    if (fbW != menuFbW_ || fbH != menuFbH_) {
        menuPlaced_ = false;
        for (int i = 0; i < kCards; ++i) cardHWas_[i] = -1.0f;
        menuFbW_ = fbW;
        menuFbH_ = fbH;
    }
    const bool place = !menuPlaced_;
    //
    // -- AND SOUND MAKES IT FOUR (user 2026-09-22) ------------------
    //
    //    IT STACKS UNDER GENERAL, in the same right-hand column, which is
    //    what keeps the block square: controls is still the tall one, and
    //    three short boxes beside it is closer to its height than two
    //    were. A third COLUMN was the other option and it is the one the
    //    note above already rejected -- at this column width three abreast
    //    wraps every label, and the panel is centred on the screen rather
    //    than filling it.
    ImVec2 at[kCards];
    if (place) {
        // (sound, card 3, is gone from this layout -- it measures 0; see kSoundCard)
        // (general, card 2, is gone too -- it measures 0; see kGeneralCard)
        const float rightH = cardH_[1] + (cardH_[2] > 0.0f ? cardGap_ + cardH_[2] : 0.0f) +
                             (cardH_[3] > 0.0f ? cardGap_ + cardH_[3] : 0.0f);
        // THE LEFT COLUMN IS CONTROLS OVER KEYBINDS (2026-10-07) -- the keys
        // were the tall part of controls, so the column is as tall as it was
        // (controls, card 0, is gone from this layout too -- it measures 0; see
        // kControlsCard -- so keybinds stands at the top of the column)
        const float ctlTake = cardH_[0] > 0.0f ? cardH_[0] + cardGap_ : 0.0f;
        const float leftH = ctlTake + cardH_[4];
        const float blockH = maxf(leftH, rightH);
        // MEASURED, NOT RESERVED -- see cardW_. The right column is as wide
        // as its widest card, which is the only number that can centre a
        // block whose parts size themselves.
        const float leftW = maxf(cardW_[0], cardW_[4]) > 0.0f ? maxf(cardW_[0], cardW_[4]) : ctlW;
        const float rightW = maxf(cardW_[1], maxf(cardW_[2], cardW_[3]));
        // (no right column at all since visuals went: keybinds alone, centred)
        const float blockW = leftW + (rightW > 0.0f ? cardGap_ + rightW : 0.0f);
        const float x0 = floorf(maxf(0.0f, (fbW - blockW) * 0.5f));
        const float y0 = floorf(maxf(0.0f, (fbH - blockH) * 0.5f));
        at[0] = ImVec2(x0, y0);
        at[1] = ImVec2(x0 + leftW + cardGap_, y0);
        at[2] = ImVec2(at[1].x, y0 + cardH_[1] + cardGap_);
        at[3] = ImVec2(at[1].x, at[2].y + cardH_[2] + cardGap_);
        at[4] = ImVec2(x0, y0 + ctlTake);
        // -- SETTLED, NOT MERELY NON-ZERO -------------------------
        //
        // AN AUTO-SIZED WINDOW REACHES ITS SIZE OVER SEVERAL FRAMES, not
        // one: ImGui lays out what it can, measures, and grows. Latching
        // the placement the moment all three heights were non-zero took
        // VISUALS at about a fifth of its final height and put GENERAL
        // straight through the middle of it -- captured, and it read as
        // two boxes on top of each other.
        //
        // A height that has not changed since last frame is one the
        // window has finished growing into. Three or four frames, then it
        // locks and the boxes are the player's to move.
        //
        // A LOOP RATHER THAN A CONJUNCTION, now that there are four of
        // them: the spelled-out version was three `> 0` tests and three
        // `fabsf` tests, and adding a box to it meant adding two more
        // terms in two places and getting both right.
        bool steady = true;
        for (int i = 0; i < kCards; ++i)
            steady = steady && (i != 4 || (cardH_[i] > 0.0f && cardW_[i] > 0.0f)) &&
                     fabsf(cardH_[i] - cardHWas_[i]) < 0.5f;
        for (int i = 0; i < kCards; ++i) cardHWas_[i] = cardH_[i];
        if (steady) menuPlaced_ = true;
    }

    // -- THE WORD OVER THE THREE BOXES -----------------------------
    //
    // (user 2026-09-20: "remove v2 from the text. remove the fps from the
    //  settings. move the settings text up 10 pc. double the font size.")
    //
    // THE FRAME RATE WENT BACK WHERE IT LIVES. It is on the HUD already
    // and it is not a setting; having it here as well was the last of the
    // readout that used to sit above the tabs, and the reason the rest of
    // that readout went applies to it too.
    //
    // A TENTH OF THE SCREEN, not a tenth of anything else -- "up 10 pc"
    // over a panel whose own height changes with its contents can only
    // mean the window, and the window is what the cards are placed
    // against. Clamped at the top edge so a short window cannot push the
    // word off it.
    //
    // NoInputs matters: an invisible pane over the boxes would eat the
    // drag that is the point of them being separate.
    {
        // -- TOP CENTRE OF THE SCREEN, NOT OF THE BOXES --------------
        //
        // (user 2026-09-20: "make the settings in the middle top center of
        //  the screen. put it above the boxes. move it 50px down.")
        //
        // IT USED TO HANG OFF THE FIRST BOX -- at[0].x, and a tenth of the
        // screen above it -- which put it wherever the left column
        // happened to start and moved it every time the key list changed
        // width. The screen is the thing it should be centred on, and the
        // boxes are centred on the screen too, so the two agree without
        // either measuring the other.
        //
        // -- ...AND DOWN ONTO THE BOXES ---------------------------
        //
        // (user 2026-09-20: "move the settings text downwards to the top
        //  of the settings boxes.")
        //
        // FIFTY PIXELS FROM THE TOP OF THE SCREEN WAS A LONG WAY FROM
        // WHAT IT NAMES. The boxes sit in the middle of the window, so a
        // heading pinned to the top edge had most of the sky between it
        // and the thing it is the heading for. It rides the boxes now:
        // its bottom sits just above whichever of the three is highest,
        // so it stays a heading even after they are dragged about.
        //
        // STILL CENTRED ON THE SCREEN, not on the boxes. The boxes are
        // centred on the screen too until somebody moves one, and a word
        // that slides sideways every time a column changes width is what
        // the last arrangement was wrong about.
        //
        // ONE FRAME BEHIND, like the heights it sits beside: the boxes
        // are drawn after this, so where they are is last frame's answer.
        // They only move when dragged, and a heading a frame behind a
        // drag is not something an eye can catch.
        //
        // MEASURED, because the word has to be centred on its own width.
        // Placed every frame rather than once: this window takes no input
        // and cannot be dragged, so there is nothing for a latch to
        // protect and a resized window should re-centre it.
        // -- NO "settings" HEADING (user 2026-09-21: "remove the settings
        //    title from the settings menu").
        //
        //    The three cards name themselves and the key that opened them
        //    is the word that was written over them, so it was furniture.
        //
        //    headH_ STAYS AT 0 AND THAT IS LOAD-BEARING: the card placer
        //    above reads it to decide how far under the heading the boxes
        //    sit, and its own guard is `headH_ > 0.0f`. Leaving the member
        //    at zero is what makes that branch mean "there is no heading"
        //    rather than "the heading has not been measured yet".
    }

    cardSkin skin;
    {
        // POSITIONED FROM INSIDE, NOT BEFORE. Falcor's pushWindow calls
        // SetNextWindowPos({0,0}) itself, and SetNextWindowPos is
        // "next window" state -- the second call replaces the first,
        // whatever its condition. So anything set out here is thrown away
        // and all three boxes open in the corner on top of each other,
        // which is exactly what the first capture showed.
        //
        // SetWindowPos acts on the CURRENT window and nothing overwrites
        // it. It is what the one-panel version did, for the same reason.
        // -- NO CONTROLS CARD (user 2026-10-07: "remove the controls from the old
        //    menu") -- sensitivity and fov are rows of the 3D layout now ([\] in
        //    this menu, see tickVolume3d). Its slot measures 0, which the placer
        //    above reads as "not there".
        constexpr bool kControlsCard = false;
        cardH_[0] = cardW_[0] = 0.0f;
        if (kControlsCard) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                                ImVec2(ctlW, float(fbH) * 0.96f));
            // ONE PUSH NOW, not two: we drive Begin ourselves, so nothing
            // pushes another font over ours afterwards -- see cardWidgets.
            px3Font face(px3_);
            ImGui::Begin("controls##v2", nullptr, cardWinFlags());
            cardWidgets w(pGui);
            // ...and how tall it came out, for next frame's centring.
            cardH_[0] = ImGui::GetWindowSize().y;
            cardW_[0] = ImGui::GetWindowSize().x;
            cardY_[0] = ImGui::GetWindowPos().y;
            if (place) ImGui::SetWindowPos(at[0]);
            ImGui::SetWindowFontScale(style.scale);
            // AFTER THE FONT SCALE, or the name is laid out at the wrong
            // size and the rows under it start in the wrong place.
            cardHead("controls");
            ImGui::PushItemWidth(sliderW);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kText());
            // -- THE KEYS THEMSELVES, FIRST ---------------------------
            //
            // (user 2026-09-19: "list all the keybinds in controls in the
            //  settings".)
            //
            // ONE COPY, TWO READERS -- see ForestApp::keyHelpText, which
            // is the string F1 prints. A second list typed in here is a
            // list that goes stale, and [G] changing meaning this morning
            // is the proof: it would still say REFRESH.
            //
            // -- LISTED, NOT HIDDEN ---------------------------------
            //
            // (user 2026-09-20: "under controls list the keybinds.")
            //
            // IT WAS BEHIND A DISCLOSURE AND A SCROLLING CHILD, on the
            // argument that forty lines of keys above the sliders is a
            // wall for a returning player. That argument was about a
            // ONE-COLUMN panel where the keys pushed everything else off
            // the bottom. Controls is its own window now, so the wall has
            // nothing behind it to bury -- and a key list you have to
            // click to see is a key list nobody reads.
            //
            // THE BRIEF LIST, NOT THE PROSE ONE -- see keyBriefText. F1
            // and the console still print the long form, where the
            // explanations earn their place; a panel read at a glance
            // wants "caps lock = crouch" and nothing after it.
            //
            // The monospace font is not decoration: the string is laid out
            // in columns and the proportional face closes them up.
            // -- THE SLIDERS COME FIRST NOW (user 2026-09-22: "under
            //    controls have the sliders be at the top vs at the
            //    bottom") ---------------------------------------------
            //
            //    THE KEY LIST IS A REFERENCE AND THE SLIDERS ARE CONTROLS.
            //    Forty lines of keys are read once, when you are learning
            //    the game; sensitivity and field of view are dragged, and
            //    dragged again, by somebody who already knows the keys. The
            //    thing you come back to belongs where the eye lands.
            //
            //    THE RULE MOVED WITH THEM rather than staying put: it
            //    separates the two groups, so it belongs under whichever is
            //    on top. It used to close the key list and now opens it.
        // -- NO WALK SPEED ROW (user 2026-09-22: "remove the walk speed
        //    slider").
        //
        //    THE SPEED IS NOT GONE, THE ROW IS. player_.walk keeps its
        //    default, --walk still sets it, and app_capture.inl still
        //    reads it to decide when the footstep loop doubles its rate --
        //    so nothing downstream had to move. It was the one row in this
        //    card that changed how the GAME plays rather than how it is
        //    controlled, which is what made it the odd one out.
        //
        // No invalidate on the row below: it changes nothing that has already
        // been traced, only how far the next mouse movement will turn the view.
        //
        // -- THE NUMBER AND NOTHING ELSE (user 2026-09-22: "in the
        //    sensitivity slider remove the deg/px, just display the
        //    number"). The unit was true -- it is degrees of yaw per
        //    counted mouse pixel -- and true is not the same as wanted on a
        //    row nobody reads as a measurement. The value is unchanged; only
        //    the format string lost its suffix.
        // ...AND THE DEFAULT AT THE TROUGH'S MIDDLE (user 2026-10-04: "make 0.087
        // sensitivty the default and put the slider half way"): 0.02 .. 0.154 has
        // 0.087 at its centre (it was 0.02 .. 0.50); --sensitivity can still go past.
        hoverSlider(w, "Sensitivity", opt_.sensitivity, 0.02f, 0.154f, false, "%.3f");
        // AND NOTHING ELSE ABOUT THE MOUSE. There were two more rows here --
        // acceleration and weight -- and they are gone at the user's word; the
        // note in Options says why they were removed rather than zeroed.
        // Sensitivity is now the whole of it, which is what a raw mouse means.
        if (hoverSlider(w, "Field of view", fov_, 10.0f, 100.0f)) invalidate();
            // (THE KEY LIST THAT STOOD HERE HAS ITS OWN BOX NOW -- user
            // 2026-10-07: "seperate the keybinds from the controls menu". See
            // the keybinds card below; controls is the two sliders.)

        // ---- THE THING IN YOUR HAND ---------------------------------------
        //
        // SEVEN SLIDERS, AND THEY ARE THE POINT OF THIS SECTION. The pose came
        // over from the JS engine's held-item panel, and it came over because
        // that panel existed: nobody arrives at { 0.91, -0.10, 0.96, 0.04,
        // -1.42, 1.58 } by reasoning about it. A viewmodel is judged by eye and
        // adjusted by hand, and the two conversions between that engine and
        // this one (see render/helditem.h) mean the bake is a starting point
        // here rather than a finished answer.
        //
        // THERE IS NO LIGHTING ROW, and that is the feature. The tool is traced
        // at the primary vertex off the world's own materials, so how bright it
        // is has exactly one answer and it is the same answer the wood gets --
        // there is nothing here to tune, and nothing that can drift out of step
        // with the frame behind it. An earlier cut of this composited a
        // separately lit axe over the finished image and needed three rows to
        // make it agree with the picture; it never quite did.
        //
        // THESE SEVEN DO INVALIDATE, through animating(): moving the tool makes
        // every sample already in the film describe a tool that is somewhere
        // else.
        //
        // The values are the JS engine's units, voxels and radians, so a row
        // read here can be pasted straight back into that engine's PICK_DEFS
        // and vice versa. See the note on HeldPose.
        // -- THE POSE ROWS MOVED TO [K] (user 2026-09-17) -------------------
        //
        // "put the hand held item adjustments and the aim down site adjustments
        // all on the k keybind with the stack number positionings."
        //
        // They were seven sliders in the middle of a settings MENU, and a
        // viewmodel is not a setting: it is a thing you move while looking at
        // it, which means the menu must not be holding the mouse. [K] draws
        // them as a card down the right edge with the sights and the stack
        // badge under it -- see the block in drawUi. What is left here is the
        // pointer, because a row that used to be in a menu and is now nowhere
        // is worse than either.
        // -- ...AND THE POINTER IS GONE TOO (user 2026-09-22: "remove the
        //    stone axe in hand checkmark section. remove the k -- pose,
        //    sights and stack badge text").
        //
        //    TWO LINES, TWO KEYS, BOTH STILL BOUND. [H] still shows and
        //    hides whatever is in the hand and [K] still opens the pose
        //    cards -- see the drawUi block and keyBriefText, which is the
        //    key list printed a few rows above this in the same card. That
        //    list is what made these redundant: the checkbox named a key
        //    the list already names, and the note under it was a signpost
        //    to a card the list already points at.
        //
        //    AND THE RULE WENT WITH THEM. cardRule() was drawn to separate
        //    this group from the sliders above; with nothing under it, it
        //    would have been a line ruling off the bottom edge of the box.
            ImGui::PopStyleColor();
            ImGui::PopItemWidth();
            cardEdge();
            ImGui::End();
        }
        // ---- KEYBINDS: A BOX OF THEIR OWN, ONE PILL A KEY ------------------
        //
        // (user 2026-10-07: "seperate the keybinds from the controls menu.
        //  then, make each keybind have their own pill.")
        //
        // THE SAME LIST F1 PRINTS -- keyBriefText, one copy, so this cannot go
        // stale -- split at each line's " = ": the key in gold, what it does in
        // the card's text colour, inside a full-round capsule the colour of the
        // slider troughs. Every pill is as wide as the widest, so the keys and
        // the actions each line up as a column.
        // As wide as its pills need (ctlW was measured on the bare text, and a
        // pill's padding is wider than the " = " it replaces), capped at half
        // the screen.
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(float(fbW) * 0.5f, float(fbH) * 0.96f));
        {
            px3Font face(px3_);
            // NO BOX (user 2026-10-07: "remove the box around the keybinds"): the
            // fill and the border clear, and no cardEdge -- the pills carry their
            // own fill, and the heading its own outline (shadowLine), so both
            // still read over the wood. The window is still there to be dragged.
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::Begin("keybinds##v2", nullptr, cardWinFlags());
            cardH_[4] = ImGui::GetWindowSize().y;
            cardW_[4] = ImGui::GetWindowSize().x;
            cardY_[4] = ImGui::GetWindowPos().y;
            if (place) ImGui::SetWindowPos(at[4]);
            ImGui::SetWindowFontScale(style.scale);
            struct Bind { std::string key, act; };
            std::vector<Bind> binds;
            {
                const std::string all = keyBriefText();
                auto trim = [](std::string s) {
                    const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
                    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
                };
                for (size_t pos = 0; pos < all.size();) {
                    size_t e = all.find('\n', pos);
                    if (e == std::string::npos) e = all.size();
                    const std::string ln = all.substr(pos, e - pos);
                    pos = e + 1;
                    const size_t eq = ln.find(" = ");
                    if (eq == std::string::npos) continue;
                    binds.push_back({trim(ln.substr(0, eq)), trim(ln.substr(eq + 3))});
                }
            }
            // -- THE KEYBOARD (user 2026-10-07: "for the keybinds, give me a layout of my
            //    keyboard. its a compact keyboard" -- a 60% -- "make it a sleek ui design.
            //    just design the buttons, no boxes around the buttons") -----------------
            // The board cap by cap, 15 units a row, and nothing round it. A key the game
            // uses wears a thin gold edge and its action in gold under its legend; the
            // rest stay quiet. A 60% has no F-row, so F1 and F3 (Fn+1, Fn+3) sit on 1
            // and 3. What a board cannot hold -- the mouse -- is a row of the same caps
            // under it. Still keyBriefText underneath, so the players' build (no fly,
            // console, arcade) shows the keys it has and no others.
            struct Cap { const char *id, *legend; float w; };
            const Cap row0[] = {{"esc", "esc", 1}, {"1", "1", 1}, {"2", "2", 1}, {"3", "3", 1}, {"4", "4", 1},
                                {"5", "5", 1}, {"6", "6", 1}, {"7", "7", 1}, {"8", "8", 1}, {"9", "9", 1},
                                {"0", "0", 1}, {"-", "-", 1}, {"=", "=", 1}, {"bksp", "backspace", 2}};
            const Cap row1[] = {{"tab", "tab", 1.5f}, {"q", "q", 1}, {"w", "w", 1}, {"e", "e", 1}, {"r", "r", 1},
                                {"t", "t", 1}, {"y", "y", 1}, {"u", "u", 1}, {"i", "i", 1}, {"o", "o", 1},
                                {"p", "p", 1}, {"[", "[", 1}, {"]", "]", 1}, {"\\", "\\", 1.5f}};
            const Cap row2[] = {{"caps", "caps", 1.75f}, {"a", "a", 1}, {"s", "s", 1}, {"d", "d", 1}, {"f", "f", 1},
                                {"g", "g", 1}, {"h", "h", 1}, {"j", "j", 1}, {"k", "k", 1}, {"l", "l", 1},
                                {";", ";", 1}, {"'", "'", 1}, {"enter", "enter", 2.25f}};
            const Cap row3[] = {{"lshift", "shift", 2.25f}, {"z", "z", 1}, {"x", "x", 1}, {"c", "c", 1},
                                {"v", "v", 1}, {"b", "b", 1}, {"n", "n", 1}, {"m", "m", 1}, {",", ",", 1},
                                {".", ".", 1}, {"/", "/", 1}, {"rshift", "shift", 2.75f}};
            const Cap row4[] = {{"lctrl", "ctrl", 1.25f}, {"win", "win", 1.25f}, {"lalt", "alt", 1.25f},
                                {"space", "space", 6.25f}, {"ralt", "alt", 1.25f}, {"fn", "fn", 1.25f},
                                {"menu", "menu", 1.25f}, {"rctrl", "ctrl", 1.25f}};
            const Cap *rows[5] = {row0, row1, row2, row3, row4};
            const int rowN[5] = {int(std::size(row0)), int(std::size(row1)), int(std::size(row2)),
                                 int(std::size(row3)), int(std::size(row4))};
            // WHICH CAP EACH LINE OF THE LIST LIGHTS
            std::vector<std::pair<std::string, std::string>> onCap;   // cap id -> action
            for (const Bind &b : binds) {
                const std::string &k = b.key;
                auto put = [&](const std::string &id, const std::string &a) {
                    for (auto &oc : onCap)
                        if (oc.first == id) { oc.second += " / " + a; return; }
                    onCap.push_back({id, a});
                };
                if (k == "w a s d") { put("w", b.act); put("a", b.act); put("s", b.act); put("d", b.act); }
                else if (k == "shift") put("lshift", b.act);
                else if (k == "space") put("space", b.act);
                else if (k == "caps lock") put("caps", b.act);
                else if (k == "tab (hold)") put("tab", b.act + " (hold)");
                else if (k == "ctrl+g") put("g", b.act + " (ctrl)");
                else if (k == "enter" || k == "esc") put(k, b.act);
                else if (k == "f1") put("1", b.act + " (fn)");   // Fn+1 on a 60%
                else if (k == "f3") put("3", b.act + " (fn)");   // Fn+3
                else if (k.size() == 1) put(k, b.act);
                // (the mouse and wheel lines have no key on a board -- and no row of
                //  their own any more: blank caps under the spacebar read as keys the
                //  board does not have, user 2026-10-07)
            }
            auto actionOf = [&](const char *id) -> std::string {
                for (const auto &oc : onCap)
                    if (oc.first == id) return oc.second;
                return std::string();
            };
            // A WORD NEVER BREAKS, so a unit is wide enough for the widest word in any
            // action, and tall enough for the legend over two lines of action
            // HALF SIZE (user, same day: "shrink it in half"): the whole board -- caps,
            // gaps, legends and actions -- at half the card text, drawn through the
            // face with an explicit size (the compass's way), whole pixels
            ImFont *kf = ImGui::GetFont();
            const float fs = floorf(ImGui::GetFontSize() * 0.5f + 0.5f);
            const float lineH = fs;
            auto tw = [&](const char *t) { return kf->CalcTextSizeA(fs, FLT_MAX, 0.0f, t).x; };
            const float capPad = floorf(fs * 0.35f), capGap = floorf(fs * 0.3f);
            float wordW = 0.0f;
            auto eachWord = [](const std::string &s, auto fn) {
                size_t i = 0;
                while (i < s.size()) {
                    while (i < s.size() && s[i] == ' ') ++i;
                    size_t j = i;
                    while (j < s.size() && s[j] != ' ') ++j;
                    if (j > i) fn(s.substr(i, j - i));
                    i = j;
                }
            };
            for (const auto &oc : onCap)
                eachWord(oc.second, [&](const std::string &w) { wordW = maxf(wordW, tw(w.c_str())); });
            const float u = floorf(maxf(lineH * 3.0f + capPad * 2.0f + capGap, wordW + capPad * 2.0f + capGap));
            const float boardW = 15.0f * u;
            // THE HEADING CENTRED OVER THE BOARD (user, same day: "center the keybinds at
            // the top") -- the way the teleport menu centres its title
            {
                const float hw = ImGui::CalcTextSize("keybinds").x;
                ImGui::SetCursorPosX(ImGui::GetStyle().WindowPadding.x + maxf(0.0f, (boardW - hw) * 0.5f));
                shadowLine("keybinds", ui::kGold());
            }
            ImDrawList *dl = ImGui::GetWindowDrawList();
            // THE PILLS' FILL, lit from above (see the pills that stood here): the
            // slider troughs' colour, a fifth of the way to white at the top
            const ImU32 fill = ImGui::GetColorU32(ImGuiCol_FrameBg);
            auto chan = [](ImU32 c, int s) { return float((c >> s) & 0xFFu); };
            auto mix = [&](float k, float toWhite) {
                return IM_COL32(int(minf(255.0f, chan(fill, IM_COL32_R_SHIFT) * k + 255.0f * toWhite)),
                                int(minf(255.0f, chan(fill, IM_COL32_G_SHIFT) * k + 255.0f * toWhite)),
                                int(minf(255.0f, chan(fill, IM_COL32_B_SHIFT) * k + 255.0f * toWhite)), 255);
            };
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const float easeK = 1.0f - expf(-maxf(0.0f, ImGui::GetIO().DeltaTime) / 0.05f);
            int slot = 0;
            // ONE CAP: the eased hover (gKeyEase, as the pills had) and the fill -- and
            // NOTHING ON IT (user, same day: "remove the text and outlines from the
            // buttons"). A key the game uses is still the firmer cap, 75% to the rest's
            // 55%. The caps keep the size the labels gave them.
            auto cap = [&](float x, float y, float wpx, bool bound) {
                ImVec2 a(x + capGap * 0.5f, y + capGap * 0.5f);
                const float w = wpx - capGap, h = u - capGap;
                const bool hovNow = mouse.x >= a.x && mouse.x < a.x + w && mouse.y >= a.y && mouse.y < a.y + h;
                float &e = gKeyEase[slot++ & 127];
                e += ((hovNow ? 1.0f : 0.0f) - e) * easeK;
                const float hv = e;
                // FOUR PIXELS UP (user, same day: "double the hover height") -- it was two
                a.y -= floorf(4.0f * hv + 0.5f);
                const ImVec2 b2(a.x + w, a.y + h);
                const float rr = floorf(u * 0.16f);
                const int v0 = dl->VtxBuffer.Size;
                const ImU32 alpha = ImU32((bound ? 191.0f : 140.0f) + 51.0f * hv);
                dl->AddRectFilled(a, b2, (fill & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT), rr);
                ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(0.0f, a.y),
                                                              ImVec2(0.0f, b2.y), mix(0.8f, 0.2f + 0.12f * hv),
                                                              mix(0.6f + 0.2f * hv, 0.04f * hv));
            };
            const ImVec2 o = ImGui::GetCursorScreenPos();
            for (int r = 0; r < 5; ++r) {
                float x = o.x;
                for (int i = 0; i < rowN[r]; ++i) {
                    const Cap &c = rows[r][i];
                    cap(x, o.y + float(r) * u, c.w * u, !actionOf(c.id).empty());
                    x += c.w * u;
                }
            }
            const float boardH = 5.0f * u;
            ImGui::Dummy(ImVec2(boardW, boardH));
            ImGui::End();
            ImGui::PopStyleColor(2);
        }
        // -- NO VISUALS CARD (user 2026-10-07): its last two rows, the DLSS mode and
        //    frame generation, were taken out of the menu (see the note inside), and
        //    a box with only its name in it is a broken box. Its slot measures 0,
        //    which the placer above reads as "not there".
        constexpr bool kVisualsCard = false;
        cardH_[1] = cardW_[1] = 0.0f;
        if (kVisualsCard) {
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(colW, float(fbH) * 0.96f));
        {
            // ONE PUSH NOW, not two: we drive Begin ourselves, so nothing
            // pushes another font over ours afterwards -- see cardWidgets.
            px3Font face(px3_);
            ImGui::Begin("visuals##v2", nullptr, cardWinFlags());
            cardWidgets w(pGui);
            // ...and how tall it came out, for next frame's centring.
            cardH_[1] = ImGui::GetWindowSize().y;
            cardW_[1] = ImGui::GetWindowSize().x;
            cardY_[1] = ImGui::GetWindowPos().y;
            if (place) ImGui::SetWindowPos(at[1]);
            ImGui::SetWindowFontScale(style.scale);
            // AFTER THE FONT SCALE, or the name is laid out at the wrong
            // size and the rows under it start in the wrong place.
            cardHead("visuals");
            ImGui::PushItemWidth(sliderW);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kText());
        // ---- the whole screen, or the window --------------------------
        //
        // (user 2026-09-22: "add a fullscreen mode to the settings menu.
        //  under visuals. it should switch between fullscreen and window".)
        //
        // ABOVE THE COMPASS, because it is the only row in this panel that
        // is about the WINDOW rather than about anything inside it -- the
        // compass changes what is drawn on the screen and the mode below
        // changes how, and this changes what the screen is.
        //
        // ON THE EDGE, NOT EVERY FRAME. applyFullscreen already declines a
        // call that would not change anything, but driving it off the
        // checkbox's own return keeps the window untouched on the frames
        // nobody clicked -- and a SetWindowPos per frame is a resize storm
        // that would rebuild the swapchain sixty times a second.
        //
        // -- ...AND NONE OF THE FIVE ROWS ABOVE AND BELOW IS HERE ANY MORE (user
        //    2026-10-07: "remove fullscreen, compass, crosshair, fps, and extra info
        //    from the old ui"): fullscreen, compass, crosshair, FPS and extra info
        //    are switches in the 3D layout's row now -- see tickVolume3d. The notes
        //    are kept for why each one existed.
        // ---- the compass ----------------------------------------------
        //
        // (user 2026-09-21: "let it be toggleable in the settings under
        //  visuals".) It is the one row here that changes what is ON the
        // screen rather than how the screen is RENDERED -- everything
        // below it is the renderer.
        // ---- the mark you aim with ------------------------------------
        //
        // (user 2026-09-22: "let me toggle the cursor off and on the
        //  settings under visual".)
        //
        // NEXT TO THE COMPASS, because they are the same kind of thing:
        // both are drawn ON the frame rather than being part of how the
        // frame is made, and everything below them is the renderer.
        // ---- the frame rate, and the extra info under it --------------
        //
        // (user 2026-10-07: "make it a option in the settings to toggle off the
        //  extra information. call it extra info. so theres a seperate toggle for
        //  just fps and the extra information underneath it".) Drawn ON the
        // frame like the two above, so they sit with them.
        // ---- the denoiser ---------------------------------------------------
        //
        // NO ON/OFF ROW. Ray Reconstruction is always on -- at one sample a
        // pixel it is not an enhancement, it is the thing that makes the image
        // an image, and offering to switch it off is offering to break the
        // renderer. --no-dlss still exists for a reference render, which is the
        // only context where the accumulating film is the right answer.
        //
        // FOUR MODES (user 2026-09-23: "can you give me back the other
        // settings in the dlaa mode", then "remove ultra performance from
        // the list"). Performance is back; Ultra Performance stays off --
        // it upscales from a ninth of the pixels, and a conifer canopy,
        // thin geometry against bright sky, does not survive that. --dlss
        // ultra-performance still reaches it, and if the live mode is one
        // this list does not offer it is shown anyway (see below). Lowest
        // to highest, so the list reads as the dial it is.
        // ...AND ULTRA PERFORMANCE IS BACK (user 2026-10-04: "can you add
        // ultra performance to the modes", on the way to 120 fps -- Ray
        // Reconstruction is the biggest GPU pass, ~5.5 ms, and it scales
        // with the pixels it is given). The canopy caveat above still holds;
        // it is a choice now, not a default.
        // ...AND OFF THE LIST AGAIN (user 2026-10-04, the same day: "go ahead
        // and remove the ultra performance mode"). --dlss ultra-performance
        // still reaches it, shown by the rule below; the governor no longer
        // steps down into it (GovernorLimits::minDlss).
        // -- NO MODE ROW AND NO FRAME GENERATION ROW (user 2026-10-07: "remove frame
        //    generation and the mode from the ui. make performance the default. make
        //    sure to use 2x or 4x frame generation on by default"). Performance
        //    (Options::dlssQuality) and DLSS-G at 2x -- 4x where the card can, see
        //    app_load -- are what every launch gets; the settings file no longer
        //    carries either (loadSettings), so an old pick cannot outlive the row.
        //    --dlss and --fg at launch still choose.
        // (The "Dynamic resolution" row that stood here is gone -- user
        // 2026-10-07: "take it off of settings". Ray Reconstruction takes nothing
        // below half the output, so in Performance it had no room to work.
        // --dynres at launch still turns it on -- platform/dynres.h.)
        // (The Reflex row that stood here is gone -- user 2026-10-04: "remove
        // reflex from the ui screen" / "keep it low latency by default".
        // Low latency is always on; V2_REFLEX=off at launch is the one way
        // round it. See Streamline::reflexOn_.)
        cardRule();

        // -- AND NOTHING ELSE IN THIS CARD (user 2026-09-21: "remove all of
        //    the visual settings except the mode and compass").
        //
        //    NINE ROWS WENT, NOT NINE FEATURES -- the same trade the
        //    volumetric fog rows made a day earlier, and for the same
        //    reason. Gone from the PANEL: the neural radiance cache and its
        //    four training knobs, exposure, both shadow lifts, the sun
        //    glare, the vignette, fog density, fog height and the spark
        //    glow. Every one of them is still a launch flag and still bakes
        //    from defaults.h, so nothing has become unreachable -- it has
        //    stopped being in a menu.
        //
        //    WHAT IS LEFT IS WHAT A PLAYER CHANGES: whether the compass is
        //    on the screen, and which DLSS mode the image is reconstructed
        //    at. The rest was tuning, and tuning is work that finishes.
            ImGui::PopStyleColor();
            ImGui::PopItemWidth();
            cardEdge();
            ImGui::End();
        }
        }   // kVisualsCard
        // -- NO GENERAL CARD (user 2026-10-07: "remove the coords from general and
        //    remove the general category as well") -- its one row, coordinates, is
        //    a switch of the 3D layout now (see tickVolume3d), and the copy button
        //    went with it (/where still prints them). Its slot measures 0, which
        //    the placer above reads as "not there".
        constexpr bool kGeneralCard = false;
        cardH_[2] = cardW_[2] = 0.0f;
        if (kGeneralCard) {
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(colW, float(fbH) * 0.96f));
        {
            // ONE PUSH NOW, not two: we drive Begin ourselves, so nothing
            // pushes another font over ours afterwards -- see cardWidgets.
            px3Font face(px3_);
            ImGui::Begin("general##v2", nullptr, cardWinFlags());
            cardWidgets w(pGui);
            // ...and how tall it came out, for next frame's centring.
            cardH_[2] = ImGui::GetWindowSize().y;
            cardW_[2] = ImGui::GetWindowSize().x;
            cardY_[2] = ImGui::GetWindowPos().y;
            if (place) ImGui::SetWindowPos(at[2]);
            ImGui::SetWindowFontScale(style.scale);
            // AFTER THE FONT SCALE, or the name is laid out at the wrong
            // size and the rows under it start in the wrong place.
            cardHead("general");
            ImGui::PushItemWidth(sliderW);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kText());
        // -- WHERE YOU ARE --------------------------------------------
        //
        // (user 2026-09-19: "give me a toggle for coords. x, y, and z
        //  coords.")
        //
        // IN GENERAL RATHER THAN VISUALS, and the line the tabs are drawn
        // on is what decides it: visuals is what the PICTURE looks like and
        // this changes nothing about the picture -- it is a readout, like
        // the frame rate and the hardware line further down.
        //
        // -- ONE WORD (user 2026-09-22: "instead of show coordinates text,
        //    display coordinates only. no (f3) either. only display
        //    coordinates text").
        //
        //    THE KEY USED TO BE ON THE LABEL, on the rule that a checkbox
        //    is how you find a feature and a key is how you use it
        //    afterwards. That rule lost its last customer this morning --
        //    the hand row that also carried one is gone -- and the key
        //    list is printed at the top of the CONTROLS card two boxes
        //    over, which is where somebody looks for a key.
        //
        //    THE NOTE UNDER IT WENT WITH THE KEY. "metres, under the frame
        //    rate -- x y z at your feet" is a description of a readout
        //    nobody has to be told about once they have switched it on,
        //    and the ask is for the row to be the word and nothing else.
        // -- NO SNOW ROW, AND THE SNOW IS STILL THERE ----------------
        //
        // (user 2026-09-20: "just remove the snow for now. keep the code
        //  in place" / "also remove the snow selection from the settings
        //  menu".)
        //
        // THE FEATURE IS NOT DELETED, THE DOOR IS. Everything is where it
        // was -- flakeNearest and the flake lattice in Trace.cs.slang,
        // snowTime/snowFall/snowStep in V6Params, VoxelTerrain::snowLay
        // and the accumulation steps in onFrameRender. What has gone is
        // the one checkbox that let a player switch it on, because it
        // still flickers and half-finished weather is worse than none.
        //
        // `--snow` STILL WORKS, deliberately: that is how the next round
        // of this gets looked at without unpicking anything. VoxelTerrain
        // ::snowOn defaults false, so a player never meets it.
        //
        // TO PUT IT BACK: three lines, a w.checkbox on snowOn plus the
        // opt_ mirror. Nothing else has to be rebuilt or rewired.
        w.checkbox("Coordinates", showCoords_);
        // ...AND A COPY BUTTON BESIDE IT (user 2026-10-04: "next to the
        // coordinated text in the settings menu, add a copy button to copy the
        // coords") -- "x y z" in whole metres, the readout's own numbers,
        // ready to paste into a message or after /tp
        if (w.button("copy", true)) {
            const std::string where = fmt("%.0f %.0f %.0f", pos_.x, pos_.y, pos_.z);
            ImGui::SetClipboardText(where.c_str());
            std::printf("v2: coordinates copied -- %s\n", where.c_str());
            std::fflush(stdout);
        }

        // -- THE VOLUME ROW LEFT THIS CARD (user 2026-09-22: "can you
        //    create a sound settings box"). It is three rows in a box of
        //    its own now -- see the sound card below. Nothing about it
        //    changed on the way except that there are two more of it.

        // ---- WHICH SKY IS NOT A QUESTION THIS MENU ASKS ---------------------
        //
        // Atmospheric scattering is ON and stays on. The Preetham fit it
        // replaced survives only as a fallback for a machine where the LUT
        // shaders will not compile, and as --no-atmosphere for anyone comparing
        // against an image taken before 2026-09-06. Neither is worth a row, and
        // the wrong answer to it silently freezes every sunset.
        //
        // THE NIGHT FLOOR IS BACK, as half of the row below rather than as a
        // row of its own. It left with the sky group and lived on --night-floor
        // alone, which put the answer to "the night is too dark" behind a
        // relaunch. It stands in for airglow and starlight: the model knows
        // about sunlight and nothing else, so at 0 a deep night is honestly --
        // and uselessly -- black.
        //
        // AND NOTE THE TURBIDITY ROW BELOW. It is a PREETHAM parameter, and the
        // scattering path carries its own fixed aerosol profile and ignores it,
        // so with the atmosphere always on that slider moves nothing anybody
        // can see. It is left alone because --no-atmosphere still reads it.
        // ONE ROW FOR THE WHOLE NIGHT. It drives the moon's key light and the
        // airglow floor together -- Options::nightBrightness says why it has to
        // be both -- so 0.5x is a night half as bright at every phase of the
        // moon, rather than only on the ones where the term it happened to move
        // was the one doing the lighting. 0 is the physically honest black; 3
        // leaves the wood readable at midnight, which is usually what a
        // screenshot at that hour actually wants.
        //
        // LEFT OF 1.0 IS DARKER, which is the direction this gets reached for,
        // and the row is still named for brightness: every other slider in this
        // menu moves right for more of what it names, and one that ran
        // backwards would be wrong more often than it was clever.
        // NO NIGHT BRIGHTNESS OR SKY TURBIDITY ROW (user 2026-09-21).
        // --night and --turbidity still drive both, and both still bake.
        // NO DEPTH-OF-FIELD ROW HERE, and this time the reason is measured
        // rather than assumed. There was a slider, and the lens it drove was
        // correct -- the result still looked wrong. Ray Reconstruction wants
        // every sample in a pixel to share an origin, and a lens is precisely
        // the thing that stops them doing so; what came out was not shallow
        // focus but a smear the denoiser could not resolve. render/camera.h
        // said as much before any of it was tried.
        //
        // --aperture and --focus still drive the same lens OFFLINE, where the
        // film accumulates and there is no denoiser in the way. That is where
        // it earns its keep, and it is the only place it ever did.
        // -- NO TIME OF DAY ROW (user 2026-10-07: "remove the time of day slider
        //    from the old menu") -- it is the "time" row of the 3D layout now; the
        //    arrow keys still scrub the clock. The two rules that ruled it off from
        //    the coordinates went with it.

        // -- NO CYCLE SPEED ROW (user 2026-09-22: "under general, remove
        //    the cycle speed text, remove the slower, faster, pause
        //    boxes").
        //
        //    THE CLOCK IS NOT TOUCHED AND THE KEY STILL WORKS. `X + wheel`
        //    is the binding the removed line was advertising, and it is
        //    still bound (see app_input.inl) and still in the key list at
        //    the top of the CONTROLS card; nudgeSpeed and `paused` are
        //    unchanged. What has gone is three buttons and a readout, for
        //    a setting the wheel does better than a pair of steppers.
        //
        // -- AND NO BAKE BUTTON (same ask: "remove the bake as default
        //    box").
        //
        //    bakeDefaults() IS STILL HERE AND STILL WORKS -- see
        //    app_hud.inl. This was its only caller, so there is now no way
        //    to reach it from inside the running game; that is a real loss
        //    and it is the ask, said out loud rather than quietly worked
        //    around. Putting it back is one button, or one console command,
        //    whichever is wanted.
        //
        //    The note it carried is worth keeping: a bake writes SOURCE,
        //    not a config file, deliberately. A config read at startup
        //    would be one more thing that can be stale, missing, or
        //    disagree with the flags; a header means the defaults are
        //    visible in the diff, travel with the branch, and cost nothing
        //    at runtime.
        //
        // -- NO HARDWARE READOUT EITHER (user 2026-09-21: "remove cluster,
        //    neural, cuda text from settings"). Three lines that named
        //    capabilities of the device rather than anything to decide --
        //    true, and not a setting. --stats still prints all three.
            ImGui::PopStyleColor();
            ImGui::PopItemWidth();
            cardEdge();
            ImGui::End();
        }
        }   // kGeneralCard

        // ================================================================
        // SOUND -- THE FOURTH BOX
        // ================================================================
        //
        // (user 2026-09-22: "can you create a sound settings box. have it
        //  have the master volume, the ambient volume, the SFX volume. they
        //  all should have sliders.")
        //
        // THE MIX WAS ONE ROW IN GENERAL AND IT WAS THE WRONG ROW. "Volume"
        // sat under the coordinate toggle and over the time of day, named
        // for the whole of the sound and wired to exactly one bus -- so
        // there was no way to turn the axe down at all, and no way to turn
        // the game down without changing the balance between the birds and
        // everything else. Three faders in a box of their own is the shape
        // that question has always had.
        //
        // THE ORDER IS MASTER FIRST, which is not alphabetical and is not an
        // accident: a fader that moves the other two belongs above them, the
        // way it does on every desk, and it is the one somebody reaches for
        // when the answer is "all of it".
        //
        // EVERY ROW WRITES opt_ AND THEN CALLS applyVolumes -- see the note
        // on that function. No row touches a voice directly, which is what
        // lets the master be a master rather than a fourth level.
        // -- NO SOUND CARD (user 2026-10-07: "remove the sound category from the
        //    regular ui") -- the four faders are the gold voxel bars of the 3D
        //    layout now ([\] in this menu, see tickVolume3d). Its slot measures 0,
        //    which is what the placer above reads as "not there".
        constexpr bool kSoundCard = false;
        cardH_[3] = cardW_[3] = 0.0f;
        if (kSoundCard) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                                ImVec2(colW, float(fbH) * 0.96f));
            // ONE PUSH NOW, not two: we drive Begin ourselves, so nothing
            // pushes another font over ours afterwards -- see cardWidgets.
            px3Font face(px3_);
            ImGui::Begin("sound##v2", nullptr, cardWinFlags());
            cardWidgets w(pGui);
            // ...and how tall it came out, for next frame's centring.
            cardH_[3] = ImGui::GetWindowSize().y;
            cardW_[3] = ImGui::GetWindowSize().x;
            cardY_[3] = ImGui::GetWindowPos().y;
            if (place) ImGui::SetWindowPos(at[3]);
            ImGui::SetWindowFontScale(style.scale);
            // AFTER THE FONT SCALE, or the name is laid out at the wrong
            // size and the rows under it start in the wrong place.
            cardHead("sound");
            ImGui::PushItemWidth(sliderW);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kText());

            // NO invalidate ANYWHERE IN THIS CARD, and for a stronger
            // reason than the rows that merely do not need one: none of
            // this changes anything the renderer can even see.
            //
            // THE GATE IS THE DEVICE, NOT THE BED. This used to ask
            // ambience_.active(), which is whether the bird recording
            // decoded -- so a machine that had audio but a missing
            // bird_ambience.mp3 lost the SFX row too, and explained it as
            // "no audio". audio_.ready() is the question actually being
            // asked: is there an endpoint, with an engine on it.
            //
            // AND HIDDEN RATHER THAN GREYED when there is none, which is
            // the rule this row has always followed: a slider that does
            // nothing is worse than no slider. The LINE stays, because
            // hiding a control without saying why sends somebody hunting
            // through a menu for a row that was never going to be drawn.
            if (audio_.ready()) {
                // -- 1. ALL OF IT ----------------------------------
                //
                //    0 TO 1 AND IT STARTS AT THE TOP, which is the one
                //    range in this panel where the default is an end of the
                //    travel rather than its middle. That is what a master
                //    fader is: unity is the loudest the mix was designed to
                //    be, and everything it can do is take it down. A range
                //    that went past 1 would be offering to clip the two
                //    levels below it back into the mastering voice.
                // ...NOT IN THE 3D LAYOUT ([\] in this menu): Master is the gold voxel
                // bar in the world then -- see tickVolume3d
                if (!settings3d_ && hoverSlider(w, "Master", opt_.volume, 0.0f, 1.0f, false, "%.2f"))
                    applyVolumes();

                // -- 2. THE WOOD -----------------------------------
                //
                //    THE OLD "Volume" ROW, RENAMED TO WHAT IT DRIVES. It
                //    was called Volume because it was the only one; with a
                //    master above it that name now belongs to something
                //    else, and "Ambient" is what the bed is -- the birds and
                //    the wood, faded by the canopy closure at your feet.
                //
                //    THE DEFAULT IS THE MIDDLE OF THE TRACK, unchanged.
                //    This ran to 2.0 once, and the bed is a background:
                //    everything anybody would actually choose lived in the
                //    first eighth of the travel. The top is twice the
                //    default instead of eight times it, which puts the
                //    handle you start with in the centre.
                //
                //    The floor on `top` is what stops a bake at zero from
                //    welding the control shut: a slider whose top is its
                //    bottom can never be dragged back up, and this is the
                //    one setting somebody is most likely to take all the way
                //    down before baking.
                //
                //    --ambience 1.0, or 2.0, still reaches the baked level:
                //    the command line is a number rather than a drag.
                const float ambTop = maxf(0.05f, defaults::kAmbience * 2.0f);
                if (hoverSlider(w, "Ambient", opt_.ambience, 0.0f, ambTop, false, "%.2f"))
                    applyVolumes();

                // -- 3. EVERYTHING THE WORLD DOES ------------------
                //
                //    THE JS ENGINE'S SPLIT, and its reason: a wood that is
                //    too loud and an axe that is too loud are different
                //    complaints. This is the bus the tools, the gun, the
                //    bow, the pickups and the footsteps all sit on -- one
                //    number here where that engine has four, because v2 has
                //    fewer things that make a noise.
                //
                //    0 TO 2 PUTS THE DEFAULT IN THE CENTRE, like Ambient
                //    and unlike Master: 1.0 is the level the cues were
                //    levelled at rather than a ceiling, so there is a real
                //    answer above it as well as below.
                if (hoverSlider(w, "SFX", opt_.sfx, 0.0f, 2.0f, false, "%.2f"))
                    applyVolumes();

                // -- 4. THE FOOTSTEPS, ON THEIR OWN -----------------
                //
                //    (user 2026-09-30: "put a slider in settings under
                //    sound for the footstep sounds".) A gain over the
                //    footfalls within the SFX bus -- SFX above still moves
                //    them with everything else. 0 to twice the default
                //    (0.25, user 2026-09-30), so it starts HALF WAY along
                //    the track -- Ambient's rule, and its floor on the top.
                const float footTop = maxf(0.05f, defaults::kFootsteps * 2.0f);
                if (hoverSlider(w, "Footsteps", opt_.footsteps, 0.0f, footTop, false, "%.2f"))
                    applyVolumes();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, ui::kNote());
                ImGui::TextUnformatted(opt_.background
                                           ? "no audio under --background"
                                           : "no audio (--no-sound, or no endpoint)");
                ImGui::PopStyleColor();
            }

            ImGui::PopStyleColor();
            ImGui::PopItemWidth();
            cardEdge();
            ImGui::End();
        }
    }
    // -- NO CLOSING LINE, AND NO RULE UNDER THE BOXES --------------
    //
    // (user 2026-09-20: "remove the line at the bottom of the boxes and
    //  the text.")
    //
    // It read "Y or ESC close   F1 controls, in the console" over a rule
    // spanning the panel. It was written when there WAS a panel for it to
    // span and a tab bar hiding two thirds of the settings from anyone who
    // did not know to look; neither is true now. Both keys still work.
}

void yGlassBody(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImU32 body, float clearH);   // (below -- the settings panel's)
static float yHoverLift(ImGuiID key, bool hov, float u);                                   // (below -- the top pills' hover)
static void yHoverMark(bool hov, ImGuiID id);                                              // (below -- the hover's mark)
void yPanelSound(ToolSounds &t, const std::string &dir, int k);                            // (below -- the panel's cues)
// A PILL FILLED WITH THE LED'S COLOURS (the settings panel's top row fills the page shown so): blue, violet, pink, peach
// across it, cycling at the LED's pace, a mesh of 48 columns cut to the stadium's own shape. `phase` shifts the colours
// along, `alpha` fades it
static void yLedFill(ImDrawList *dl, ImVec2 a, ImVec2 b, float phase, float alpha) {
    static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
    const float cyc = float(ImGui::GetTime()) * 0.25f;
    // THE LED'S OWN COLOURS (user 2026-12-12: "can you make the led sliders match the leds going around the panel?"): as
    // yLedBitclient paints the ring -- the stops SMOOTHSTEPPED between, LIFTED a quarter toward white, and flowing the
    // ring's way (+flow; this ran -cyc, the other way) -- where it was a straight blend at full strength, the deeper
    // pink-to-peach of the sliders against the ring's paler light
    const auto col = [&](float f, float al) {
        f = f * 0.6f + cyc + phase;
        f = (f - floorf(f)) * 4.0f;
        const int k = std::min(3, int(f));
        float m = f - float(k);
        m = m * m * (3.0f - 2.0f * m);
        const bool red = yTestUi();   // (test.bat: red, unlifted -- see yTestUi)
        const int (*tab)[3] = red ? kRedRun : kTab;
        const float lift = red ? 0.0f : 0.25f;
        const auto ch = [&](int j) {
            const float v = (float(tab[k][j]) + float(tab[k + 1][j] - tab[k][j]) * m) / 255.0f;
            return int(255.0f * (v + (1.0f - v) * lift) + 0.5f);
        };
        return IM_COL32(ch(0), ch(1), ch(2), int(255.0f * al));
    };
    // ROUND ENDS, SOFT EDGE (user 2026-11-20, the buy button: "fix the edges of the buy button" -- its ends were faceted:
    // 48 EVEN columns across a wide pill left each round end a handful, and the mesh had no anti-aliasing). Now each end is
    // walked by ANGLE (kCap steps round its quarter circles), the straight run between in kMid, and a 1 px feather -- the
    // same colour fading to nothing -- laid outside the whole outline along its normal, so the edge is smooth at any size
    constexpr int kCap = 24, kMid = 24;
    const float rr = 0.5f * (b.y - a.y), cyy = 0.5f * (a.y + b.y), wTot = maxf(1.0f, b.x - a.x);
    const float fe = 1.0f;   // the feather, px
    struct Col { float x, half, nx, ny; };
    Col cols[kCap + 1 + kMid + kCap + 1];
    int n = 0;
    constexpr float kPi = 3.14159265f;
    for (int i = 0; i <= kCap; ++i) {   // the left end: from its tip round to its top
        const float ph = kPi - 0.5f * kPi * float(i) / float(kCap);
        cols[n++] = {a.x + rr + rr * cosf(ph), rr * sinf(ph), cosf(ph), -sinf(ph)};
    }
    for (int i = 1; i < kMid; ++i) {   // the straight run
        const float x = a.x + rr + (b.x - a.x - 2.0f * rr) * float(i) / float(kMid);
        cols[n++] = {x, rr, 0.0f, -1.0f};
    }
    for (int i = 0; i <= kCap; ++i) {   // the right end: from its top round to its tip
        const float ph = 0.5f * kPi - 0.5f * kPi * float(i) / float(kCap);
        cols[n++] = {b.x - rr + rr * cosf(ph), rr * sinf(ph), cosf(ph), -sinf(ph)};
    }
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 1) * 18, n * 4);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int i = 0; i < n; ++i) {
        const Col &c = cols[i];
        const float fx = (c.x - a.x) / wTot;
        const ImU32 in = col(fx, alpha), out = col(fx, 0.0f);
        dl->PrimWriteVtx(ImVec2(c.x + c.nx * fe, cyy - c.half + c.ny * fe), white, out);   // 0: the top's feather
        dl->PrimWriteVtx(ImVec2(c.x, cyy - c.half), white, in);                            // 1: the top
        dl->PrimWriteVtx(ImVec2(c.x, cyy + c.half), white, in);                            // 2: the bottom
        dl->PrimWriteVtx(ImVec2(c.x + c.nx * fe, cyy + c.half - c.ny * fe), white, out);   // 3: the bottom's feather
    }
    for (int i = 0; i + 1 < n; ++i) {
        const ImDrawIdx v = ImDrawIdx(base + 4 * i), w = ImDrawIdx(v + 4);
        // the fill
        dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 2));
        dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 2)), dl->PrimWriteIdx(ImDrawIdx(v + 2));
        // the top feather
        dl->PrimWriteIdx(ImDrawIdx(v + 0)), dl->PrimWriteIdx(ImDrawIdx(w + 0)), dl->PrimWriteIdx(ImDrawIdx(w + 1));
        dl->PrimWriteIdx(ImDrawIdx(v + 0)), dl->PrimWriteIdx(ImDrawIdx(w + 1)), dl->PrimWriteIdx(ImDrawIdx(v + 1));
        // the bottom feather
        dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 3));
        dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
    }
}

// ---- THE BUY PANEL ------------------------------------------------------------------------------------------------
// (user 2026-10-24: "they can download the game, the game make sure it works on the players machine. then it has a
// stripe prompt within the game") -- see LicenseUnlock in platform/license.h for the asking. Drawn over the RUNNING
// world once the loading screen has gone, so what is behind it is the proof: this PC's card, at the frame rate it is
// managing right now. The world goes on (wind, life, the sky); the player is held still and the pointer is free.

// THE WEBSITE'S GOLD BUTTON (.dl), as the teleport pills drew it: a vertical gradient #ffe9a6 -> #ffd76a (46%) ->
// #e0a72e pill, dark #241a05 text, a soft drop shadow, a white line under its top edge and a 3 px lift on hover.
[[maybe_unused]] static bool goldPill(const char *text, float bw, float bh, float &ease) {   // (the buy panel wore it until 2026-11-20)
    const ImVec2 c0 = ImGui::GetCursorScreenPos();
    const bool hit = ImGui::InvisibleButton(text, ImVec2(bw, bh));
    ease += ((ImGui::IsItemHovered() ? 1.0f : 0.0f) - ease) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.05f));
    const float hv = ease, sc = bh / 30.0f;   // (the site's px, scaled to this pill)
    auto lerpCol = [](const float *a, const float *b, float t) {
        return IM_COL32(int(a[0] + (b[0] - a[0]) * t), int(a[1] + (b[1] - a[1]) * t), int(a[2] + (b[2] - a[2]) * t), 255);
    };
    static const float kTop[3] = {255, 233, 166}, kMid[3] = {255, 215, 106}, kBot[3] = {224, 167, 46};
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float lift = -3.0f * sc * hv;
    const float x0 = c0.x, x1 = c0.x + bw, y0 = c0.y + lift, y1 = y0 + bh, r = bh * 0.5f;
    const float sy = (4.5f + 3.0f * hv) * sc, blur = (15.0f + 4.5f * hv) * sc, sa = 0.45f + 0.05f * hv;
    for (int k = 6; k >= 1; --k) {
        const float e = blur * float(k) / 12.0f;
        dl->AddRectFilled(ImVec2(x0 - e, y0 + sy - e), ImVec2(x1 + e, y1 + sy + e), IM_COL32(0, 0, 0, int(255.0f * sa / 6.0f)),
                          r + e);
    }
    const int rows = maxi(2, int(bh));
    for (int y = 0; y < rows; ++y) {
        const float t = (float(y) + 0.5f) / float(rows);
        const float dy = (float(y) + 0.5f) - r;
        const float in = r - sqrtf(maxf(0.0f, r * r - dy * dy));
        const ImU32 col = t < 0.46f ? lerpCol(kTop, kMid, t / 0.46f) : lerpCol(kMid, kBot, (t - 0.46f) / 0.54f);
        dl->AddRectFilled(ImVec2(x0 + in, y0 + float(y)), ImVec2(x1 - in, y0 + float(y) + 1.0f), col);
    }
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(224, 167, 46, 150), r, 0, 1.0f);
    {
        const float dy = 1.5f - r, in = r - sqrtf(maxf(0.0f, r * r - dy * dy));
        dl->AddRectFilled(ImVec2(x0 + in, y0 + 1.0f), ImVec2(x1 - in, y0 + 2.0f), IM_COL32(255, 255, 255, 140));
    }
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, true);
    dl->AddText(ImVec2(x0 + (bw - ts.x) * 0.5f, y0 + (bh - ts.y) * 0.5f), IM_COL32(36, 26, 5, 255), text,
                ImGui::FindRenderedTextEnd(text));
    return hit;
}

bool ForestApp::drawBuyPanel(Gui *pGui, float fbW, float fbH) {
    v2::LicenseUnlock &u = v2::licenseUnlock();
    u.tick();
    static double shownAt = -1.0, unlockedAt = -1.0;
    const double now = nowSeconds();
    if (!bootShown_) return false;
    v2::onlineTick();   // (the world is up: a player online on the website -- see onlineTick)
    // THE FREE MINUTES RUN DOWN (license.h kTrialSeconds): only real play counts -- the window in front, not minimised,
    // not paused. A frame's step is capped, so a hitch or a stall does not eat the trial.
    {
        static double lastAt = -1.0;
        const double dt = lastAt < 0.0 ? 0.0 : minf(float(now - lastAt), 0.25f);
        lastAt = now;
        HWND hw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
        const bool front = hw && ::GetForegroundWindow() == hw && !::IsIconic(hw);
        u.trialTick(dt, front && !pauseOpen_);
    }
    if (!u.blocking()) {
        // THE LAST MINUTE OF THE TRIAL, COUNTED DOWN at the top centre of the screen, in white
        if (u.inTrial() && u.trialLeft() <= 60.0) {
            px3Font face(px3_);
            const int left = int(u.trialLeft() + 0.999);
            char t[96];
            std::snprintf(t, sizeof t, "free trial  --  %d:%02d left", left / 60, left % 60);
            const ImVec2 ts = ImGui::CalcTextSize(t);
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const ImVec2 at(floorf((fbW - ts.x) * 0.5f), floorf(fbH * 0.012f)   /* (raised, user 11-05: was 0.04) */);
            dl->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 200), t);
            dl->AddText(at, IM_COL32(255, 255, 255, 255), t);   // (white, user 11-05)
        }
        // PAID, WHILE IT WAS UP: the pointer goes back into the game and a thank-you fades over ~3 s
        // (not when ui.bat's [B] put it away -- V2_BUY_KEY, app_input.cpp: nothing was paid, and it may come up again)
        static const bool kBuyKey = [] { const char *v = std::getenv("V2_BUY_KEY"); return v && *v == '1' && !v2::shippedBuild(); }();
        if (kBuyKey) shownAt = -1.0;
        if (shownAt >= 0.0 && unlockedAt < 0.0) {
            unlockedAt = now;
            setCapture(true);
        }
        const float a = unlockedAt < 0.0 ? 0.0f : clampf(1.0f - float(now - unlockedAt - 2.0) / 1.0f, 0.0f, 1.0f);
        if (a > 0.0f) {
            px3Font face(px3_);
            const char *t = "thank you -- enjoy voxelbit";
            const ImVec2 ts = ImGui::CalcTextSize(t);
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const ImVec2 at(floorf((fbW - ts.x) * 0.5f), floorf(fbH * 0.42f));
            dl->AddText(ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, int(200 * a)), t);
            dl->AddText(at, ImGui::GetColorU32(ImVec4(1.0f, 0.843f, 0.416f, a)), t);
        }
        return false;
    }
    if (shownAt < 0.0) shownAt = now;
    if (looking_) setCapture(false);
    holdLook_ = false;

    // (THE WORLD BEHIND IS NOT DIMMED -- user 2026-11-20: "there also seems to be a dark overlay over the whole screen when
    //  the buy panel is up. remove that... the regular ui doesnt have that": the ESC panel's way, the card alone over the
    //  running game. Was a 110-alpha near-black over the whole screen)

    // ...IN THE SETTINGS PANEL'S CLOTHES (user 2026-11-20: "can you redesign the buy panel to match the ui on ui.bat"): the
    // ESC panel's dark glass card (shadow rings outside the edge, yGlassBody, the LED flowing round it -- as the T box wears
    // them), its own face, white words; the buy button a pill filled with the LED's colours (as the page shown on the top
    // row is), the other buttons the panel's chips, the key box its dropdown's -- every one lifting on hover as the top
    // pills do (yHoverLift). What it says and does is as it was: the card and the frame rate behind it, Stripe, a key, quit
    styleV2 style(pGui, px3_, 1.0f, fbH);
    px3Font face(yFont_ ? yFont_ : px3_);
    const float uu = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * style.scale;
    const ImU32 cText = IM_COL32(255, 255, 255, 215), cDim = IM_COL32(255, 255, 255, 150);
    const auto textW = [&](const char *t, float size) { return font->CalcTextSizeA(size, 1e9f, 0.0f, t).x; };
    // the words first, so the card is sized to them
    const bool checking = u.state() == v2::LicenseUnlock::State::Checking;
    // (FEWER WORDS -- user 2026-11-20: "remove the voxelbit runs on your pc text... remove the nvidia geforce with the fps
    //  text... remove the it runs well here text.. keep the buy it once and its yours text... at the top say free trial
    //  expired": the title is the one fact, the line under it the one offer; the card's name and frame rate are gone)
    // (a PC the trial server never answered has had no hour yet: it is asked to connect -- license.h trialBegin)
    const char *title = checking ? "voxelbit" : u.needsNet() ? "free trial" : "free trial expired";
    const char *verdict = "buy it once and it's yours.";
    const std::string msg = u.message();
    const float titleS = fs * 1.6f, pad = floorf(uu * 1.4f), gap = floorf(uu * 0.55f);
    const float buyH = floorf(uu * 2.3f), chipH = floorf(uu * 1.6f);
    float w = maxf(maxf(textW(title, titleS), textW(verdict, fs)), textW(msg.c_str(), fs));
    w = maxf(w, floorf(uu * 22.0f));
    float h = pad + titleS + gap * 1.5f;
    if (!checking) h += fs + gap * 2.0f + buyH + gap * 1.6f + (msg.empty() ? 0.0f : fs + gap) + chipH;
    else h += fs;
    h += pad;
    const float cw = w + 2.0f * pad;
    const ImVec2 ca(floorf(0.5f * (fbW - cw)), floorf(0.5f * (fbH - h))), cb(ca.x + cw, ca.y + h);
    const float cr = minf(uu * 2.6f, 0.5f * h);
    // the card: its window takes the clicks, the glass under it (the background list, as the T box draws)
    // (THE EXIT UNDER THE CARD, as the ESC panel's -- see below: the window reaches down over it)
    const float footH = floorf(uu * 1.9f), footGap = floorf(uu * 0.7f);
    ImGui::SetNextWindowPos(ca, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(cw, h + footGap + footH + uu), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##v2buy", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();   // (a lifted pill stands over the card's edge)
    {
        ImDrawList *bg = ImGui::GetBackgroundDrawList();
        for (int i = 0; i < 10; ++i) {
            const float st = uu * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
            bg->AddRect(ImVec2(ca.x - g, ca.y - g), ImVec2(cb.x + g, cb.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), cr + g, 0, st + 0.5f);
        }
        yGlassBody(bg, ca, cb, cr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.86f)), minf(h * 0.55f, uu * 15.0f));
        yLed(bg, ca, cb, cr, uu, 1.0f, 0.0f);
    }
    float y = ca.y + pad;
    const float x = ca.x + pad;
    dl->AddText(font, titleS, ImVec2(floorf(ca.x + 0.5f * (cw - textW(title, titleS))), y), IM_COL32(255, 255, 255, 255), title);
    y += titleS + gap * 1.5f;
    if (checking) {
        dl->AddText(font, fs, ImVec2(floorf(ca.x + 0.5f * (cw - textW("checking your key...", fs))), y), cText, "checking your key...");
    } else {
        dl->AddText(font, fs, ImVec2(floorf(ca.x + 0.5f * (cw - textW(verdict, fs))), y), cText, verdict);
        y += fs + gap * 2.0f;
        // -- BUY: Stripe in the browser, and the game unlocks itself when the payment lands -- the LED pill
        {
            const char *bt = u.waiting() ? "open checkout again" : "buy  $10";
            // (SHORTER ON THE SIDES -- user 2026-11-20: "make the buy button shorter on the sides": 2.6 u round its words, was 4)
            const float bw = minf(w, maxf(uu * 8.0f, textW(bt, fs * 1.2f) + uu * 2.6f));
            const ImVec2 pa(floorf(ca.x + 0.5f * (cw - bw)), y);
            ImGui::SetCursorScreenPos(pa);
            const bool hit = ImGui::InvisibleButton("##buy", ImVec2(bw, buyH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##buy"));
            const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
            const float dy = yHoverLift(ImGui::GetID("##buylift"), hov && !act, uu);
            const ImVec2 a(pa.x, pa.y + dy), b(pa.x + bw, pa.y + buyH + dy);
            yLedFill(dl, a, b, 0.0f, hov ? 1.0f : 0.88f);
            dl->AddText(font, fs * 1.2f, ImVec2(floorf(a.x + 0.5f * (bw - textW(bt, fs * 1.2f))), floorf(a.y + 0.5f * (buyH - fs * 1.2f))),
                        IM_COL32(255, 255, 255, 255), bt);
            if (hit) u.buy(), yPanelSound(toolSfx_, opt_.soundDir, 3);
            y += buyH + gap * 1.6f;
        }
        if (!msg.empty()) {
            dl->AddText(font, fs, ImVec2(floorf(ca.x + 0.5f * (cw - textW(msg.c_str(), fs))), y), cDim, msg.c_str());
            y += fs + gap;
        }
        // -- THE BOTTOM ROW: a key from the website (the chip, then its box and ok), and quit
        const auto chip = [&](const char *id, const char *t, ImVec2 at) {
            // (THE DLSS BOX'S LOOK -- user 2026-11-20, a shot of the ULTRA PERFORMANCE box: "make the have a key pill look the
            //  same": its faint white glass, 16 at rest and 30 hovered, and room round its words)
            const float cwid = textW(t, fs) + uu * 2.4f;
            ImGui::SetCursorScreenPos(at);
            ImGui::PushID(id);
            const bool hit = ImGui::InvisibleButton("##c", ImVec2(cwid, chipH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##c"));
            const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
            const float dy = yHoverLift(ImGui::GetID("##lift"), hov && !act, uu);
            ImGui::PopID();
            const ImVec2 a(at.x, at.y + dy);
            dl->AddRectFilled(a, ImVec2(a.x + cwid, a.y + chipH),
                              act ? IM_COL32(255, 255, 255, 40) : hov ? IM_COL32(255, 255, 255, 30) : IM_COL32(255, 255, 255, 16), 0.5f * chipH);
            dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (cwid - textW(t, fs))), floorf(a.y + 0.5f * (chipH - fs))),
                        hov ? IM_COL32(255, 255, 255, 255) : cText, t);
            return hit;
        };
        static bool keyOpen = false, keyFocus = false;
        static char keyBuf[48] = {};
        if (!keyOpen) {
            // (CENTRED, AND ASKED -- user 2026-11-20: "then center the I have a key button.... instead make it HAVE A KEY?")
            const char *kt = "have a key?";
            const float ktW = textW(kt, fs) + uu * 2.4f;
            if (chip("key", kt, ImVec2(floorf(ca.x + 0.5f * (cw - ktW)), y))) keyOpen = keyFocus = true, yPanelSound(toolSfx_, opt_.soundDir, 2);
        } else {
            const float okW = textW("ok", fs) + uu * 2.4f;
            const float boxW = maxf(uu * 8.0f, w - okW - uu * 0.6f);
            // the key box: the dropdown's rounded field, ImGui's own text in it
            const ImVec2 ka(x, y), kb(x + boxW, y + chipH);
            dl->AddRectFilled(ka, kb, IM_COL32(255, 255, 255, 22), 0.5f * chipH);
            ImGui::SetCursorScreenPos(ImVec2(ka.x + uu * 0.6f, ka.y + 0.5f * (chipH - ImGui::GetFrameHeight())));
            ImGui::SetNextItemWidth(boxW - uu * 1.2f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (keyFocus) ImGui::SetKeyboardFocusHere(), keyFocus = false;   // (the caret, on the frame it appears)
            const bool enter = ImGui::InputTextWithHint("##key", "VXB-XXXX-XXXX-XXXX-XXXX", keyBuf, sizeof keyBuf,
                                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsUppercase);
            ImGui::PopStyleColor(3);
            if ((chip("ok", "ok", ImVec2(kb.x + uu * 0.6f, y)) || enter) && !u.busy()) u.submit(keyBuf), yPanelSound(toolSfx_, opt_.soundDir, 3);
        }
    }
    // THE EXIT, AT THE BOTTOM CENTRE UNDER THE CARD (user 2026-11-20: "instead of the quit button have the exit button at the
    // bottom center of the buy panel just like on the ui screen"): the ESC panel's own -- a red glass pill as wide as
    // "discord" and 2.2 lines more, 0.7 lines under the card, lifting on hover (see DISCORD AND EXIT, UNDER THE CARD)
    {
        const float bw = floorf(maxf(textW("discord", fs), textW("exit", fs)) + uu * 2.2f);
        const ImVec2 pa(floorf(ca.x + 0.5f * (cw - bw)), cb.y + footGap);
        ImGui::SetCursorScreenPos(pa);
        const bool hit = ImGui::InvisibleButton("##exit", ImVec2(bw, footH));
        yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##exit"));
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        const float dy = yHoverLift(ImGui::GetID("##exitlift"), hov && !act, uu);
        const ImVec2 a(pa.x, pa.y + dy), b(pa.x + bw, pa.y + footH + dy);
        const float r = 0.5f * footH;
        for (int i = 0; i < 6; ++i) {   // (the pills' shadow rings, outside the edge only)
            const float st = uu * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
            dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), r + g, 0, st + 0.5f);
        }
        const ImVec4 red = ui::rgb(214, 64, 64);
        yGlassBody(dl, a, b, r, ImGui::GetColorU32(ImVec4(red.x, red.y, red.z, act ? 1.0f : hov ? 0.92f : 0.75f)), footH * 0.6f);
        dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (bw - textW("exit", fs))), floorf(a.y + 0.5f * (footH - fs))), IM_COL32(255, 255, 255, 255), "exit");
        if (hit) beginQuit();
    }
    dl->PopClipRect();
    ImGui::End();
    ImGui::PopStyleVar(2);
    return true;
}

// THE ESC PANEL'S RESTART (user 2026-12-07: "it restarts the game and loads the person right back where he left off"):
// the exit's way out -- the panel away, the picture collapsing, its tune -- and then the game again. A developer build
// (V2_LIVE, every .bat under blink) writes where you are to build-live\resume.txt and exits 75, as Ctrl+F8 does: the
// launcher rebuilds if a source is newer and starts it there. The players' build is relaunched by onShutdown once its
// saves are written (position, kit, world), the same command line -- and it resumes at that position
bool gRestartAsked = false;

void ForestApp::beginRestart() {
    if (quitting_) return;
    gRestartAsked = true;
    std::printf("v2: restart asked for -- the game closes and comes back where you are\n");
    std::fflush(stdout);
    beginQuit();
}

int ForestApp::quitExitCode() {
    if (!gRestartAsked) return 0;
#if V2_LIVE
    v2::liveResumeWrite(nowSeconds(), player_.pos.x, player_.pos.z, yaw_, pitch_, float(clock_.tday), player_.fly, true);
    v2::gLiveExitCode = 75;
    return 75;
#else
    return 0;   // (onShutdown relaunches it, after the saves)
#endif
}

// THE SETTINGS PANEL'S 8-BIT CUES (user 2026-11-19: "add ui sounds from the 8 bit sound folder"): out of
// source/audio/8bit/, made 16-bit 48 kHz in game/sound/ (ui_*.wav), each at about -34 LUFS -- 10^((-34 - LUFS)/20) --
// the ones heard on every click (select, accept) a quarter under that. Loaded the first time each is played.
//   0 open    -- the panel coming up        (Open Dialogue Box 12, -25.7 LUFS)
//   1 close   -- a switch off               (Close Back Quit 14, -25.1)
//   2 select  -- a tab, a list opened, a key to rebind (Reverb Game Select, -24.1)
//   3 accept  -- a pick, a switch on, a key bound, COPY (Accept Select 06, -20.6)
//   4 teleport                                (Reverb Game Power Up 02, -22.4)
//   5 hide    -- the panel going (user 2026-11-19: "when the ui closes. play this sound UI Retro 8 Bit Reverb Game Lose
//                Item")                      (Reverb Game Lose Item, -23.8)
void yPanelSound(ToolSounds &t, const std::string &dir, int k) {
    static int cue[5] = {-2, -2, -2, -2, -2};
    static int hideCue = -2;   // (5, its own -- the tables above keep their size, so blink can reload this)
    static const char *const kFile[5] = {"ui_open", "ui_close", "ui_select", "ui_accept", "ui_teleport"};
    static const float kBase[5] = {0.385f, 0.359f, 0.24f, 0.16f, 0.263f};
    if (k == 5) {
        if (hideCue == -2) hideCue = t.loadCue(dir + "/ui_hide.wav", 0.309f, 2);
        t.playCue(hideCue);
        return;
    }
    if (k < 0 || k >= 5) return;
    if (cue[k] == -2) cue[k] = t.loadCue(dir + "/" + kFile[k] + ".wav", kBase[k], 2);
    // (a switch going OFF -- the minimap's, the FPS's, the coordinates' -- 25% quieter: user 2026-11-19, "make toggling off
    //  the minimap sound 25% quieter across the ui when using that sound effect". A gain at the play, not a new level in
    //  kBase: the cue is loaded once, so this reaches a running game too)
    if (k == 1) t.playCueAt(cue[k], 0.75f);
    else t.playCue(cue[k]);
}
// ...AND A HOVER'S (user 2026-11-19: "when hovering over something play this sound: UI Retro 8 Bit Reverb Game Coin 01"):
// game/sound/ui_hover.wav, -22.3 LUFS -> 0.26, and half that (a hover comes often -- as the old menu's tick, 09-30). Each
// of the panel's buttons marks itself while the mouse is on it (yHoverMark, its ImGui id); once a frame (yHoverTick, at
// the panel's top) a mark that was not last frame's plays it -- on coming onto a thing, never while resting on it
static ImGuiID gYHovNow = 0, gYHovWas = 0;
bool gPanelHover = false;   // (last frame: the mouse on one of the panel's buttons -- the square cursor, updateMenuCursor)
static int gYHoverCue = -2;
static void yHoverMark(bool hov, ImGuiID id) {
    if (hov) gYHovNow = id;
}
static void yHoverTick(ToolSounds &t, const std::string &dir) {
    gPanelHover = gYHovNow != 0;
    // ...OFF (user 2026-11-19, a few minutes on: "actually remove the sound from hovering over things"): the marks stay,
    // the sound does not play -- kHoverSound true brings it back
    constexpr bool kHoverSound = false;
    if (kHoverSound && gYHovNow != 0 && gYHovNow != gYHovWas) {
        if (gYHoverCue == -2) gYHoverCue = t.loadCue(dir + "/ui_hover.wav", 0.13f, 3);
        t.playCue(gYHoverCue);
    }
    gYHovWas = gYHovNow;
    gYHovNow = 0;
}
extern bool gCapPanelQuiet;   // (app_capture.cpp: the next close makes no sound -- a teleport has its own)

// [Y]: THE DLSS PANEL (the frame cap's old window -- see gCapPanelOpen), drawn by guiBody and, in the vr showcase,
// by its cinema branch too (user 2026-11-06: "let me bring up the y menu to adjust the dlss settings")
// THE LED (see drawYPanel, where it was a lambda): moved out to a function of its own so the T box's pill can wear the same
// light (user 2026-11-19: "when pressing t... have the led go around the pill") -- unchanged
// THE LED AS BITCLIENT DRAWS IT (user 2026-12-04: "adjust the style of the LEDs in the UI's to match bitclient" --
// bitclient's VoxelbitGlass.led, its 12-03 "upgrade the quality of our led"): along the outline's points P (clockwise on
// the screen, Nm their outward normals, Sf their place round the loop 0..1, L its length in px) --
//   - a band W wide lying just INSIDE the outline, on the glass (centred W/2 in);
//   - ANTI-ALIASED: both its edges fade over 1 px;
//   - a soft HALO: light bleeding out past the edge, 2.5x the band, from 0.30 to nothing (and 0.4 of that inwards, 0.14);
//   - the comet: a head round the edge every 3 s, a smooth (smoothstep) tail 40% of the way, a short soft lead-in ahead,
//     and a HOT HEAD -- the colour pushed toward white over the first 6% behind it;
//   - the four hues (blue, violet, pink, amber) smoothstepped between and lifted 25% toward white, flowing at 0.25 rev/s.
// No dark line under it (bitclient has none: the band sits on the dark glass, which reads by day)
static void yLedBitclient(ImDrawList *dl, const ImVec2 *P, const ImVec2 *Nm, const float *Sf, int kN, float L, float W, float phase) {
    if (kN < 3 || L <= 1.0f) return;
    static const int kStops[4][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}};
    const double now = ImGui::GetTime();
    const float head = float(fmod(now / 3.0 + double(phase), 1.0));
    const float flow = float(fmod(now * 0.25, 1.0));
    const float unit = W / 1.1f;   // (bitclient's GUI unit: its LED is 1.1 of them)
    const float lead = minf(0.05f, 6.0f * unit / L);
    const auto frac = [](float v) { return v - floorf(v); };
    const auto comet = [&](float behind) {
        if (behind > 1.0f - lead) {
            const float f = (behind - (1.0f - lead)) / lead;
            return f * f * (3.0f - 2.0f * f);
        }
        if (behind >= 0.4f) return 0.0f;
        const float g = 1.0f - behind / 0.4f;
        return g * g * (3.0f - 2.0f * g);
    };
    constexpr float kFeather = 1.0f;
    const float hw = 0.5f * W, halo = W * 2.5f + kFeather * 2.0f;
    // offsets from the band's middle along the outward normal, outside -> inside, and each one's share of the lit alpha
    const float off[6] = {hw + kFeather + halo, hw + kFeather, hw, -hw, -hw - kFeather, -hw - kFeather - halo * 0.4f};
    constexpr float kShare[6] = {0.0f, 0.30f, 1.0f, 1.0f, 0.14f, 0.0f};
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(kN * 30, kN * 6);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int i = 0; i < kN; ++i) {
        const float t = Sf[i], behind = frac(head - t), lit = comet(behind);
        // the colour: the four stops round the loop, smoothstepped, lifted a quarter toward white
        const float p = frac(t + flow) * 4.0f;
        const int k0 = std::min(3, int(p)), k1 = (k0 + 1) & 3;
        float m = p - float(k0);
        m = m * m * (3.0f - 2.0f * m);
        float c[3];
        for (int j = 0; j < 3; ++j) {
            const float v = (float(kStops[k0][j]) + float(kStops[k1][j] - kStops[k0][j]) * m) / 255.0f;
            c[j] = v + (1.0f - v) * 0.25f;
        }
        // the hot head
        const float hot = behind < 0.06f ? 0.55f * (1.0f - behind / 0.06f) : behind > 0.97f ? 0.55f * (behind - 0.97f) / 0.03f : 0.0f;
        for (int j = 0; j < 3; ++j) c[j] += (1.0f - c[j]) * hot;
        const ImVec2 mid(P[i].x - Nm[i].x * hw, P[i].y - Nm[i].y * hw);   // (the band's middle, W/2 inside the outline)
        for (int j = 0; j < 6; ++j)
            dl->PrimWriteVtx(ImVec2(mid.x + Nm[i].x * off[j], mid.y + Nm[i].y * off[j]), white,
                             ImGui::GetColorU32(ImVec4(c[0], c[1], c[2], clampf(lit * kShare[j], 0.0f, 1.0f))));
    }
    for (int i = 0; i < kN; ++i) {
        const ImDrawIdx v = ImDrawIdx(base + 6 * i), w = ImDrawIdx(base + 6 * ((i + 1) % kN));
        for (int j = 0; j < 5; ++j) {
            dl->PrimWriteIdx(ImDrawIdx(v + j)), dl->PrimWriteIdx(ImDrawIdx(v + j + 1)), dl->PrimWriteIdx(ImDrawIdx(w + j + 1));
            dl->PrimWriteIdx(ImDrawIdx(v + j)), dl->PrimWriteIdx(ImDrawIdx(w + j + 1)), dl->PrimWriteIdx(ImDrawIdx(w + j));
        }
    }
}
// bitclient's ONE LED WIDTH (VoxelbitUi.LED_W, 1.1 GUI units against Minecraft's 9-unit text line) in this UI's unit u
// (its text line): every LED the same, whatever `size` a caller asks
static float yLedWidth(float u) { return maxf(1.5f, u * (1.1f / 9.0f)); }

// THE SETTINGS SLIDERS' GLOW (user 2026-12-12: "your maybe matching the color but your not matching the brightness of the
// led that goes around the panel"): measured on a capture, the ring's band and the slider's fill are about as bright
// (~200 vs ~210 of 255) -- what the ring has and the fill had not is its HALO, the light bleeding out past the band that
// makes it read as lit. The ring's own: yLedBitclient's halo, 2.5 LED widths + the feather, from 0.30 at the band's edge
// to nothing -- laid round the fill (over, under and round its start cap; the knob covers its far end), in the fill's own
// colours (the same formula as the slider's runCol: f across the track, cyc the flow). Drawn BEFORE the fill.
static void ySliderGlow(ImDrawList *dl, float tx0, float span, float kx, float cy, float th, float u, float cyc) {
    static const int kRun[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
    const auto colAt = [&](float x, float al) {
        float f = clampf((x - tx0) / maxf(1.0f, span), 0.0f, 1.0f) * 0.75f + cyc;
        f = (f - floorf(f)) * 4.0f;
        const int k = std::min(3, int(f));
        float m = f - float(k);
        m = m * m * (3.0f - 2.0f * m);
        float c[3];
        const bool red = yTestUi();   // (test.bat: red, unlifted -- see yTestUi)
        const int (*run)[3] = red ? kRedRun : kRun;
        for (int j = 0; j < 3; ++j) {
            const float v = (float(run[k][j]) + float(run[k + 1][j] - run[k][j]) * m) / 255.0f;
            c[j] = v + (1.0f - v) * (red ? 0.0f : 0.25f);
        }
        return ImGui::GetColorU32(ImVec4(c[0], c[1], c[2], al));
    };
    const float xs = tx0 + th, halo = yLedWidth(u) * 2.5f + 2.0f;
    constexpr float kEdge = 0.30f;
    if (kx <= xs) return;
    // over and under the straight run, in the fill's twelve runs
    constexpr int kRuns = 12;
    for (int k = 0; k < kRuns; ++k) {
        const float xa = maxf(xs, tx0 + span * float(k) / float(kRuns)), xb = minf(kx, tx0 + span * float(k + 1) / float(kRuns));
        if (xb <= xa) continue;
        const ImU32 a0 = colAt(xa, 0.0f), b0 = colAt(xb, 0.0f), a1 = colAt(xa, kEdge), b1 = colAt(xb, kEdge);
        dl->AddRectFilledMultiColor(ImVec2(xa, cy - th - halo), ImVec2(xb, cy - th), a0, b0, b1, a1);
        dl->AddRectFilledMultiColor(ImVec2(xa, cy + th), ImVec2(xb, cy + th + halo), a1, b1, b0, a0);
    }
    // ...and round the start cap: a half ring, th out to th + halo, from the top round the left to the bottom
    constexpr int kSeg = 24;
    constexpr float kPi = 3.14159265f;
    const ImU32 in = colAt(xs, kEdge), out = colAt(xs, 0.0f);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(kSeg * 6, (kSeg + 1) * 2);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int i = 0; i <= kSeg; ++i) {
        const float ang = 0.5f * kPi + kPi * float(i) / float(kSeg);
        const float cx = cosf(ang), sy = -sinf(ang);
        dl->PrimWriteVtx(ImVec2(xs + cx * th, cy + sy * th), white, in);
        dl->PrimWriteVtx(ImVec2(xs + cx * (th + halo), cy + sy * (th + halo)), white, out);
    }
    for (int i = 0; i < kSeg; ++i) {
        const ImDrawIdx v = ImDrawIdx(base + 2 * i);
        dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
        dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 2));
    }
}

void yLed(ImDrawList *dl, ImVec2 la, ImVec2 lb, float rIn, float u, float size, float phase) {
        // SEEN BY DAY (user 2026-11-19: "the led looks good at night but in the day time I cant see it well" / "how can we make
        // the leds more noticable during the day time?"): (1) it runs just INSIDE the edge, on the dark glass, never over
        // the bright sky behind it; (2) a soft dark line under it -- an outline, as text has -- that travels with the comet
        // (...BACK ON THE OUTSIDE -- user 2026-11-19: "keep the leds on the outside": half its width out from the edge, so
        //  it hugs the outline from outside; the dark line under it stays, for the day)
        // (...ON THE EDGE'S MIDDLE -- user 2026-11-19: "make the led sit in the middle of the edge. not completely on the
        //  outside": the line's centre on the outline itself, half in, half out)
        const float inset = 0.0f;
        la = ImVec2(la.x + inset, la.y + inset), lb = ImVec2(lb.x - inset, lb.y - inset);
        rIn = maxf(0.0f, rIn - inset);
        const float r = minf(rIn, 0.5f * minf(lb.x - la.x, lb.y - la.y));
        const float sw = maxf(0.0f, (lb.x - la.x) - 2.0f * r), sh = maxf(0.0f, (lb.y - la.y) - 2.0f * r), arc = 1.5707963f * r;
        const float L = 2.0f * sw + 2.0f * sh + 4.0f * arc;
        if (L <= 1.0f) return;
        const auto at = [&](float s) {
            s = fmodf(s, L);
            if (s < 0.0f) s += L;
            const float rr = maxf(r, 1e-3f);
            const auto corner = [&](float cx, float cy, float ang) { return ImVec2(cx + r * cosf(ang), cy + r * sinf(ang)); };
            if (s < sw) return ImVec2(la.x + r + s, la.y);
            s -= sw;
            if (s < arc) return corner(lb.x - r, la.y + r, -1.5707963f + s / rr);
            s -= arc;
            if (s < sh) return ImVec2(lb.x, la.y + r + s);
            s -= sh;
            if (s < arc) return corner(lb.x - r, lb.y - r, s / rr);
            s -= arc;
            if (s < sw) return ImVec2(lb.x - r - s, lb.y);
            s -= sw;
            if (s < arc) return corner(la.x + r, lb.y - r, 1.5707963f + s / rr);
            s -= arc;
            if (s < sh) return ImVec2(la.x, lb.y - r - s);
            s -= sh;
            return corner(la.x + r, la.y + r, 3.14159265f + s / rr);
        };
        // (VIVID -- user 2026-11-19: "can you make the led brighter? it looks dull": the same four hues at full strength, was
        //  Google's muted 66,133,244 / 155,114,203 / 217,101,112 / 246,168,120)
        static const int kStops[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
        // (RED ON TEST.BAT -- user 2026-12-14: "make the led that goes around the white panel red": the sliders' reds,
        //  kRedRun, flowing round instead of the four hues -- every LED of test.bat's UI, as the sliders are)
        const int (*stops)[3] = yTestUi() ? kRedRun : kStops;
        const auto colourAt = [&](float t, float alpha, float lift = 0.12f) {
            t = t - floorf(t);
            const float f = t * 4.0f;
            const int k = std::min(3, int(f));
            const float m = f - float(k);
            const ImVec4 c0 = ui::rgb(stops[k][0], stops[k][1], stops[k][2]);
            const ImVec4 c1 = ui::rgb(stops[k + 1][0], stops[k + 1][1], stops[k + 1][2]);
            // (BRIGHTER -- user 2026-11-19: "can you make the leds brighter": the colour lifted a quarter toward white, so it
            //  reads as light, not as a mid-tone)
            const float rr2 = c0.x + (c1.x - c0.x) * m, gg2 = c0.y + (c1.y - c0.y) * m, bb2 = c0.z + (c1.z - c0.z) * m;
            return ImGui::GetColorU32(ImVec4(rr2 + (1.0f - rr2) * lift, gg2 + (1.0f - gg2) * lift, bb2 + (1.0f - bb2) * lift, alpha));
        };
        const float now = float(ImGui::GetTime());
        const float flow = now * 0.25f + phase, breathe = 0.85f + 0.15f * sinf(now * 1.7f);
        // SMOOTH CORNERS ON A BIG BOX (user 2026-11-22, the video editor's picture: "the corners... are not smooth"): 320
        // points spread evenly round the whole edge left a large box ~5 a corner -- facets. Now the points are laid by
        // piece: every corner's arc ~1 a 3 px of curve (at least 10), the straights ~1 a 10 px; Sf = each point's place
        // round the loop (0..1), which the colour and the comet run on
        std::vector<float> sAt;
        sAt.reserve(512);
        {
            const float pieces[8] = {sw, arc, sh, arc, sw, arc, sh, arc};
            float s0 = 0.0f;
            for (int q = 0; q < 8; ++q) {
                const float len = pieces[q];
                const bool curve = (q & 1) != 0;
                // (straights cut every ~4 px since 12-04, as bitclient's: a smooth glow along the edge)
                const int n = len <= 0.0f ? 0 : curve ? std::clamp(int(len / 3.0f), 10, 96) : std::clamp(int(len / 4.0f), 1, 600);
                for (int j = 0; j < n; ++j) sAt.push_back(s0 + len * float(j) / float(n));
                s0 += len;
            }
        }
        const int kN = int(sAt.size());
        if (kN < 8) return;
        std::vector<ImVec2> P(static_cast<size_t>(kN)), Nm(static_cast<size_t>(kN));   // (not size_t(kN): that declares a function)
        std::vector<float> Sf(static_cast<size_t>(kN));
        for (int i = 0; i < kN; ++i) P[size_t(i)] = at(sAt[size_t(i)]), Sf[size_t(i)] = sAt[size_t(i)] / L;
        for (int i = 0; i < kN; ++i) {
            const ImVec2 t(P[(i + 1) % kN].x - P[(i + kN - 1) % kN].x, P[(i + 1) % kN].y - P[(i + kN - 1) % kN].y);
            const float tl = maxf(1e-4f, sqrtf(t.x * t.x + t.y * t.y));
            Nm[i] = ImVec2(t.y / tl, -t.x / tl);   // (outward: the path runs clockwise on the screen)
        }
        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
        // GOING ROUND, NOT LIT ALL ROUND (user 2026-11-19: "the led should be going around the panels... not solid 100% of
        // the time"): a comet -- its head travels the edge once every ~3 s, a tail fading behind it over 40% of the way,
        // the rest of the edge dark; the head itself eases in over a short run ahead of it (no hard front)
        const float head = (now / 3.0f + phase) - floorf(now / 3.0f + phase);
        const auto comet = [&](int i) {
            const float f = Sf[size_t(i)];
            float behind = head - f;
            behind -= floorf(behind);
            float ahead = f - head;
            ahead -= floorf(ahead);
            constexpr float kTail = 0.40f, kFront = 0.02f;
            const float tail = behind < kTail ? powf(1.0f - behind / kTail, 1.6f) : 0.0f;
            const float front = ahead < kFront ? 1.0f - ahead / kFront : 0.0f;
            return maxf(tail, front);
        };
        const auto band = [&](float wIn, float wOut, float aMid, bool dark, float lift = 0.12f) {
            dl->PrimReserve(kN * 12, kN * 3);
            const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
            for (int i = 0; i < kN; ++i) {
                const float c = Sf[size_t(i)] + flow;
                const ImU32 mid = dark ? IM_COL32(0, 0, 0, int(255.0f * clampf(aMid * comet(i), 0.0f, 1.0f))) : colourAt(c, aMid * comet(i), lift);
                const ImU32 off = dark ? IM_COL32(0, 0, 0, 0) : colourAt(c, 0.0f, lift);
                dl->PrimWriteVtx(ImVec2(P[i].x - Nm[i].x * wIn, P[i].y - Nm[i].y * wIn), white, off);
                dl->PrimWriteVtx(P[i], white, mid);
                dl->PrimWriteVtx(ImVec2(P[i].x + Nm[i].x * wOut, P[i].y + Nm[i].y * wOut), white, off);
            }
            for (int i = 0; i < kN; ++i) {
                const ImDrawIdx v = ImDrawIdx(base + 3 * i), w = ImDrawIdx(base + 3 * ((i + 1) % kN));
                dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 1));
                dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(w + 1)), dl->PrimWriteIdx(w);
                dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 2));
                dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 1));
            }
        };
        dl->PushClipRectFullScreen();
        // BITCLIENT'S LED since 2026-12-04 (yLedBitclient: inside the edge, anti-aliased, a soft halo, the hot head, one
        // width). The 11-19 look -- centred on the edge, the dark line under it, laid twice + a hot middle -- is `band`
        // above, kept behind kOldLed
        constexpr bool kOldLed = false;
        if (kOldLed) {
            const float cw = maxf(1.5f, u * 0.105f * size);
            band(cw * 2.4f, cw * 2.4f, 0.60f, true);           // (the dark line under it -- read by day)
            band(cw * 1.15f, cw * 1.15f, 1.0f, false);
            band(cw * 1.15f, cw * 1.15f, 1.0f, false);
            band(cw * 0.45f, cw * 0.45f, 0.95f, false, 0.65f);   // (the hot middle)
        } else {
            yLedBitclient(dl, P.data(), Nm.data(), Sf.data(), kN, L, yLedWidth(u), phase);
        }
        (void)breathe, (void)size;
        dl->PopClipRect();
}

// THE KNOBS' GRADIENT (user 2026-11-19: "can you put a white/light grey gradient on the knobs. from top to bottom top is
// white"): the disc drawn as ever, then each of its vertices (the anti-aliased fringe's too, its alpha kept) coloured by
// its height in it -- white at the top to a light grey at the bottom
// THE TOP PILLS' HOVER, FOR EVERY CONTROL (user 2026-11-20: "when hovering over the dlss and frame gen pills and hovering
// over the on and off switches, and also when hovering over the copy button... make everything hover just like the pills
// at the top of the ui"): the tabs' lift -- up 0.24 u toward you, eased in and out over ~0.08 s, smoothstepped -- for the
// control whose id `key` is (its state in the window's storage). Returns the draw offset in y (negative: up)
static float yHoverLift(ImGuiID key, bool hov, float u) {
    float &lf = *ImGui::GetStateStorage()->GetFloatRef(key, 0.0f);
    lf += ((hov ? 1.0f : 0.0f) - lf) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.08f));
    return -u * 0.24f * lf * lf * (3.0f - 2.0f * lf);
}

static void yKnob(ImDrawList *dl, ImVec2 c, float r, int segments) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddCircleFilled(c, r, IM_COL32(255, 255, 255, 255), segments);
    constexpr float kTop[3] = {255.0f, 255.0f, 255.0f}, kBottom[3] = {196.0f, 198.0f, 204.0f};
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert &v = dl->VtxBuffer[i];
        const float t = clampf((v.pos.y - (c.y - r)) / maxf(1.0f, 2.0f * r), 0.0f, 1.0f);
        const uint32_t a = (v.col >> IM_COL32_A_SHIFT) & 0xFFu;
        const auto ch = [&](int k) { return uint32_t(kTop[k] + (kBottom[k] - kTop[k]) * t + 0.5f); };
        v.col = IM_COL32(ch(0), ch(1), ch(2), a);
    }
}

// THE GLASS CLEARER TOWARD ITS TOP (user 2026-11-19: "make it transparency" -- the card, then "make the pills at the top
// and bottom also transparent instead of the painted on white brush"): a rounded box's body as thin rows cut to its outline,
// each row's alpha its own -- 45% of the body's alpha at the very top, easing (smoothstep) to all of it `clearH` down
void yGlassBody(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImU32 body, float clearH) {
    const float h = b.y - a.y;
    r = minf(r, 0.5f * minf(b.x - a.x, h));
    const float bodyA = float((body >> IM_COL32_A_SHIFT) & 0xFFu) / 255.0f;
    if (bodyA <= 0.0f || h <= 0.0f) return;
    // TEST.BAT: WHITE GLASS (see yTestUi): the dark glass (rgb ~1,1,2) becomes white at the SAME alpha. (A slab-edge
    // thickness + smooth-glass rim was added 2026-12-14 and removed the same day -- user: "remove the panel effect you did
    // to make it 3d")
    const bool glassWhite = yTestWhiteGlass() && ((body >> IM_COL32_R_SHIFT) & 0xFFu) < 16u && ((body >> IM_COL32_G_SHIFT) & 0xFFu) < 16u &&
                            ((body >> IM_COL32_B_SHIFT) & 0xFFu) < 16u;
    if (glassWhite) body = (body & IM_COL32_A_MASK) | IM_COL32(255, 255, 255, 0);
    const ImU32 rgb = body & ~IM_COL32_A_MASK;
    const auto alphaAt = [&](float y) {
        const float t = clampf((y - a.y) / maxf(1.0f, clearH), 0.0f, 1.0f);
        return bodyA * (0.45f + 0.55f * t * t * (3.0f - 2.0f * t));
    };
    const auto insetAt = [&](float y) {   // (the outline's x inset at height y: the corners' arcs)
        float dy = 0.0f;
        if (y < a.y + r) dy = a.y + r - y;
        else if (y > b.y - r) dy = y - (b.y - r);
        else return 0.0f;
        dy = minf(dy, r);
        return r - sqrtf(maxf(0.0f, r * r - dy * dy));
    };
    // A ROW A PIXEL, AND A SOFT EDGE ALL ROUND (user 2026-11-19, a pill's round end: "the edges of the pill look rough"):
    // rows two pixels apart stepped down the curve, and the mesh had no fringe -- every edge pixel was in or out. Now one
    // row a pixel, each row's ends pushed out kFringe along the outline's own normal at alpha 0 (the caps' radius, the sides
    // straight out), and a fringe over the flat top and under the flat bottom -- ImGui's own anti-aliasing, by hand
    constexpr float kFringe = 1.0f;
    const int rows = std::clamp(int(ceilf(h)), 16, 800);
    const ImVec2 wuv = ImGui::GetFontTexUvWhitePixel();
    const auto normalAt = [&](float x, float y, bool left) {   // (the outline's outward normal at its point (x, y))
        float cy = y;
        if (y < a.y + r) cy = a.y + r;
        else if (y > b.y - r) cy = b.y - r;
        const float cx = left ? a.x + r : b.x - r;
        float nx = x - cx, ny = y - cy;
        const float l = sqrtf(nx * nx + ny * ny);
        if (l < 1e-3f) return ImVec2(left ? -1.0f : 1.0f, 0.0f);
        return ImVec2(nx / l, ny / l);
    };
    d->PrimReserve(rows * 18 + 12, (rows + 1) * 4);
    const ImDrawIdx base = ImDrawIdx(d->_VtxCurrentIdx);
    for (int i = 0; i <= rows; ++i) {
        const float y = a.y + h * float(i) / float(rows);
        const float in = insetAt(y);
        const ImU32 c = rgb | (ImU32(clampf(alphaAt(y), 0.0f, 1.0f) * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
        const ImU32 c0 = rgb;   // (alpha 0)
        const float xl = a.x + in, xr = b.x - in;
        const ImVec2 nl = normalAt(xl, y, true), nr = normalAt(xr, y, false);
        d->PrimWriteVtx(ImVec2(xl + nl.x * kFringe, y + nl.y * kFringe), wuv, c0);   // 0: outer left
        d->PrimWriteVtx(ImVec2(xl, y), wuv, c);                                      // 1: left
        d->PrimWriteVtx(ImVec2(xr, y), wuv, c);                                      // 2: right
        d->PrimWriteVtx(ImVec2(xr + nr.x * kFringe, y + nr.y * kFringe), wuv, c0);   // 3: outer right
    }
    const auto quad = [&](int p0, int p1, int p2, int p3) {
        d->PrimWriteIdx(ImDrawIdx(base + p0)), d->PrimWriteIdx(ImDrawIdx(base + p1)), d->PrimWriteIdx(ImDrawIdx(base + p2));
        d->PrimWriteIdx(ImDrawIdx(base + p0)), d->PrimWriteIdx(ImDrawIdx(base + p2)), d->PrimWriteIdx(ImDrawIdx(base + p3));
    };
    for (int i = 0; i < rows; ++i) {
        const int v = 4 * i, w = 4 * (i + 1);
        quad(v + 0, v + 1, w + 1, w + 0);   // the left fringe
        quad(v + 1, v + 2, w + 2, w + 1);   // the body
        quad(v + 2, v + 3, w + 3, w + 2);   // the right fringe
    }
    {   // the flat top's fringe (over row 0) and the flat bottom's (under the last)
        const int t = 0, bt = 4 * rows;
        quad(t + 1, t + 2, t + 3, t + 0);
        quad(bt + 0, bt + 3, bt + 2, bt + 1);
    }
}

// THE LED ALONG ANY CLOSED OUTLINE (user 2026-11-19, the web panel: "on the internet panels like youtube and google..
// around the edges play the same leds" / "where the gold outlines are"): yLed's light -- its four hues flowing round, the
// comet, the dark line under it, the hot middle -- walked along `pts` (screen points, closed) by arc length instead of
// round a rounded box. The outline's turn picks the outward side
void yLedPoly(ImDrawList *dl, const ImVec2 *pts, int n, float u, float size, float phase) {
    if (n < 3) return;
    std::vector<float> cum(size_t(n) + 1, 0.0f);
    for (int i = 0; i < n; ++i) {
        const ImVec2 p = pts[i], q = pts[(i + 1) % n];
        cum[size_t(i) + 1] = cum[size_t(i)] + sqrtf((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
    }
    const float L = cum[size_t(n)];
    if (L <= 1.0f) return;
    float area = 0.0f;   // (its winding: the outward normal's side)
    for (int i = 0; i < n; ++i) area += pts[i].x * pts[(i + 1) % n].y - pts[(i + 1) % n].x * pts[i].y;
    const float side = area > 0.0f ? -1.0f : 1.0f;
    // (a point every ~3 px round since 12-04 -- bitclient's smooth glow; was 320 whatever the length)
    const int kN = std::clamp(int(L / 3.0f), 64, 2000);
    std::vector<ImVec2> P(static_cast<size_t>(kN)), Nm(static_cast<size_t>(kN));
    std::vector<float> Sf(static_cast<size_t>(kN));
    int seg = 0;
    for (int k = 0; k < kN; ++k) {
        const float sAt = L * float(k) / float(kN);
        while (seg < n - 1 && cum[size_t(seg) + 1] < sAt) ++seg;
        const ImVec2 p = pts[seg], q = pts[(seg + 1) % n];
        const float sl = maxf(1e-4f, cum[size_t(seg) + 1] - cum[size_t(seg)]), t = (sAt - cum[size_t(seg)]) / sl;
        P[size_t(k)] = ImVec2(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
        Sf[size_t(k)] = float(k) / float(kN);
    }
    for (int k = 0; k < kN; ++k) {
        const ImVec2 t(P[size_t((k + 1) % kN)].x - P[size_t((k + kN - 1) % kN)].x, P[size_t((k + 1) % kN)].y - P[size_t((k + kN - 1) % kN)].y);
        const float tl = maxf(1e-4f, sqrtf(t.x * t.x + t.y * t.y));
        Nm[size_t(k)] = ImVec2(side * t.y / tl, -side * t.x / tl);
    }
    // BITCLIENT'S LED since 2026-12-04 (yLedBitclient, as yLed); the 11-19 bands below behind kOldLed
    constexpr bool kOldLed = false;
    if (!kOldLed) {
        yLedBitclient(dl, P.data(), Nm.data(), Sf.data(), kN, L, yLedWidth(u), phase);
        (void)size;
        return;
    }
    static const int kStops[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
    const auto colourAt = [&](float t, float alpha, float lift) {
        t = t - floorf(t);
        const float f = t * 4.0f;
        const int k = std::min(3, int(f));
        const float m = f - float(k);
        const ImVec4 c0 = ui::rgb(kStops[k][0], kStops[k][1], kStops[k][2]);
        const ImVec4 c1 = ui::rgb(kStops[k + 1][0], kStops[k + 1][1], kStops[k + 1][2]);
        const float rr = c0.x + (c1.x - c0.x) * m, gg = c0.y + (c1.y - c0.y) * m, bb = c0.z + (c1.z - c0.z) * m;
        return ImGui::GetColorU32(ImVec4(rr + (1.0f - rr) * lift, gg + (1.0f - gg) * lift, bb + (1.0f - bb) * lift, alpha));
    };
    const float now = float(ImGui::GetTime());
    const float flow = now * 0.25f + phase;
    const float head = (now / 3.0f + phase) - floorf(now / 3.0f + phase);
    const auto comet = [&](int k) {
        const float f = float(k) / float(kN);
        float behind = head - f;
        behind -= floorf(behind);
        float ahead = f - head;
        ahead -= floorf(ahead);
        constexpr float kTail = 0.40f, kFront = 0.02f;
        const float tail = behind < kTail ? powf(1.0f - behind / kTail, 1.6f) : 0.0f;
        const float front = ahead < kFront ? 1.0f - ahead / kFront : 0.0f;
        return maxf(tail, front);
    };
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    const auto band = [&](float wIn, float wOut, float aMid, bool dark, float lift) {
        dl->PrimReserve(kN * 12, kN * 3);
        const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
        for (int k = 0; k < kN; ++k) {
            const float c = float(k) / float(kN) + flow;
            const ImU32 mid = dark ? IM_COL32(0, 0, 0, int(255.0f * clampf(aMid * comet(k), 0.0f, 1.0f))) : colourAt(c, aMid * comet(k), lift);
            const ImU32 off = dark ? IM_COL32(0, 0, 0, 0) : colourAt(c, 0.0f, lift);
            dl->PrimWriteVtx(ImVec2(P[k].x - Nm[k].x * wIn, P[k].y - Nm[k].y * wIn), white, off);
            dl->PrimWriteVtx(P[k], white, mid);
            dl->PrimWriteVtx(ImVec2(P[k].x + Nm[k].x * wOut, P[k].y + Nm[k].y * wOut), white, off);
        }
        for (int k = 0; k < kN; ++k) {
            const ImDrawIdx v = ImDrawIdx(base + 3 * k), w = ImDrawIdx(base + 3 * ((k + 1) % kN));
            dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 1));
            dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(w + 1)), dl->PrimWriteIdx(w);
            dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 2));
            dl->PrimWriteIdx(ImDrawIdx(v + 1)), dl->PrimWriteIdx(ImDrawIdx(w + 2)), dl->PrimWriteIdx(ImDrawIdx(w + 1));
        }
    };
    const float cw = maxf(1.5f, u * 0.105f * size);
    band(cw * 2.4f, cw * 2.4f, 0.60f, true, 0.0f);       // (the dark line under it -- read by day)
    band(cw * 1.15f, cw * 1.15f, 1.0f, false, 0.12f);
    band(cw * 1.15f, cw * 1.15f, 1.0f, false, 0.12f);
    band(cw * 0.45f, cw * 0.45f, 0.95f, false, 0.65f);  // (the hot middle)
}

// THE TAB ICONS (user 2026-11-20: "at the top of the ui... instead of words... we put symbols... for example the settings
// would be a gear icon. make the pill a circle shape with the icon in it" -> "find me better icons... I dont like these" ->
// "for the credits icon use a person icon"): LUCIDE's (lucide.dev, ISC -- settings, map-pin, keyboard, user), its SVG
// paths flattened to point runs by tools/lucide_icons.py into ui/lucide_icons.inc; drawn here as Lucide draws them -- a
// 24-unit box, a 2-unit stroke, round dots. `c` the middle, `s` HALF the box, `th` the stroke in pixels
#include "ui/lucide_icons.inc"

static void yTabIcon(ImDrawList *d, int kind, ImVec2 c, float s, ImU32 col, float th) {
    const float k = s / 12.0f;
    for (const LucideRun &r : kLucideRuns) {
        if (r.icon != kind) continue;
        const float *p = kLucidePts + 2 * r.at;
        if (r.kind == 2) {
            d->AddCircleFilled(ImVec2(c.x + (p[0] - 12.0f) * k, c.y + (p[1] - 12.0f) * k), 0.5f * th * 1.15f, col, 12);
            continue;
        }
        for (int i = 0; i < r.n; ++i) d->PathLineTo(ImVec2(c.x + (p[2 * i] - 12.0f) * k, c.y + (p[2 * i + 1] - 12.0f) * k));
        d->PathStroke(col, r.kind == 1 ? ImDrawFlags_Closed : ImDrawFlags_None, th);
    }
}

// THE DROP SHADOW, DOWN AND TO THE RIGHT (user 2026-11-20: "can you add a subtle drop shadow to the ui" + "position the
// shadow on the bottom right like you would"): a soft band laid ONLY OUTSIDE the rounded outline [a, b] (radius r) -- never
// under the translucent glass, whose own corners a filled shadow showed through -- each point's darkness the distance to
// the same shape shifted by `off`: darkest along the bottom and right edges, next to nothing up and to the left. A mesh
// of rings out along the outline's normals, alpha per vertex (no stacked layers: those band on dark glass)
static void yDropShadow(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImVec2 off, float blur, float alpha) {
    const float hx = 0.5f * (b.x - a.x), hy = 0.5f * (b.y - a.y);
    r = minf(r, minf(hx, hy));
    const ImVec2 c(0.5f * (a.x + b.x), 0.5f * (a.y + b.y));
    // (the outline by pieces of ~4 px: the four arcs and the straight runs between, each point with its outward normal)
    struct P { float x, y, nx, ny; };
    std::vector<P> pts;
    const float step = 4.0f;
    const float cxs[4] = {c.x + hx - r, c.x + hx - r, c.x - hx + r, c.x - hx + r};
    const float cys[4] = {c.y - hy + r, c.y + hy - r, c.y + hy - r, c.y - hy + r};
    const float a0s[4] = {-1.5707963f, 0.0f, 1.5707963f, 3.14159265f};   // (top-right, bottom-right, bottom-left, top-left)
    for (int k = 0; k < 4; ++k) {
        const int arcN = std::max(4, int(r * 1.5707963f / step));
        for (int i = 0; i < arcN; ++i) {
            const float t = a0s[k] + 1.5707963f * float(i) / float(arcN), nx = cosf(t), ny = sinf(t);
            pts.push_back({cxs[k] + nx * r, cys[k] + ny * r, nx, ny});
        }
        // (then the straight run to the next corner's arc)
        const int k2 = (k + 1) & 3;
        const float t1 = a0s[k] + 1.5707963f, nx = cosf(t1), ny = sinf(t1);
        const float x0 = cxs[k] + nx * r, y0 = cys[k] + ny * r, x1 = cxs[k2] + nx * r, y1 = cys[k2] + ny * r;
        const int lineN = std::max(1, int(sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) / step));
        for (int i = 0; i < lineN; ++i) {
            const float f = float(i) / float(lineN);
            pts.push_back({x0 + (x1 - x0) * f, y0 + (y1 - y0) * f, nx, ny});
        }
    }
    // (the shifted shape's signed distance -- under 0 inside it; the shadow whole to a third of `blur` inside its edge,
    //  gone `blur` outside it, smoothstepped)
    const ImVec2 sc(c.x + off.x, c.y + off.y);
    const auto shade = [&](float x, float y) {
        const float qx = fabsf(x - sc.x) - (hx - r), qy = fabsf(y - sc.y) - (hy - r);
        const float ox = maxf(qx, 0.0f), oy = maxf(qy, 0.0f);
        const float sd = sqrtf(ox * ox + oy * oy) + minf(maxf(qx, qy), 0.0f) - r;
        float t = (sd + 0.35f * blur) / (1.35f * blur);
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        t = t * t * (3.0f - 2.0f * t);
        return alpha * (1.0f - t);
    };
    const float reach = sqrtf(off.x * off.x + off.y * off.y) + blur;
    constexpr int kRings = 9;
    const int n = int(pts.size());
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    d->PushClipRectFullScreen();
    d->PrimReserve(n * kRings * 6, n * (kRings + 1));
    const ImDrawIdx base = ImDrawIdx(d->_VtxCurrentIdx);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j <= kRings; ++j) {
            const float f = float(j) / float(kRings), dd = reach * f * f;   // (rings closer near the edge, where it changes most)
            const float x = pts[size_t(i)].x + pts[size_t(i)].nx * dd, y = pts[size_t(i)].y + pts[size_t(i)].ny * dd;
            const int al = int(255.0f * shade(x, y) + 0.5f);
            d->PrimWriteVtx(ImVec2(x, y), white, IM_COL32(0, 0, 0, al < 0 ? 0 : al > 255 ? 255 : al));
        }
    for (int i = 0; i < n; ++i) {
        const int i2 = (i + 1) % n;
        for (int j = 0; j < kRings; ++j) {
            const ImDrawIdx v00 = ImDrawIdx(base + i * (kRings + 1) + j), v01 = ImDrawIdx(v00 + 1);
            const ImDrawIdx v10 = ImDrawIdx(base + i2 * (kRings + 1) + j), v11 = ImDrawIdx(v10 + 1);
            d->PrimWriteIdx(v00), d->PrimWriteIdx(v10), d->PrimWriteIdx(v11);
            d->PrimWriteIdx(v00), d->PrimWriteIdx(v11), d->PrimWriteIdx(v01);
        }
    }
    d->PopClipRect();
}

// (the volumes set again once, ~2 s in -- so a rule applyVolumes gained since the start (ui.bat's no ambience, 2026-11-20)
//  takes hold in a game already running, and after any reload of this file)
static int gVolumesAgainAt = 0;
static void volumesAgainTick(ForestApp *app, void (ForestApp::*apply)()) {
    if (gVolumesAgainAt < 0) return;
    if (++gVolumesAgainAt >= 120) gVolumesAgainAt = -1, (app->*apply)();
}

// =====================================================================================================================
// [L], REDESIGNED (user 2026-11-22: "can you modernize our l settings ui to match the main ui?" / "put it in the middle of
// the screen" / "can you put shadow settings on the world settings" / "put wind and life under world" / "make the titles
// gold" / "your not giving me all the shadow settings" / "design the layout like the main ui... where theres one large
// box in the middle and pills at the top with the titles"): ONE card in the middle of the screen in the settings panel's
// clothes -- the dark glass with the LED flowing round it (yGlassBody, yLed), Jost, the [Y] panel's pill switches and
// LED sliders -- and over it a row of title pills, as [Y]'s tabs: the page shown filled with the LED's colours, the
// others glass with their LED round them, each lifting on hover. WATER: its terms, the wave height, all on. WORLD: the
// wood's layers, wind and life under them. SHADOWS: every shadow setting there is. The card is as tall as the tallest
// page, so the pills never move. What each does is as it was (the water's live and unsaved; the rest saved)
// =====================================================================================================================
void ForestApp::drawLPanel(Gui *pGui, float fbW, float fbH) {
    // IN AND OUT LIKE [Y] (user 2026-11-22: "port the drop down effect of the panels from the main ui to the visual effects
    // on the l key"): drawn every frame with an OPEN AMOUNT easing toward [L]'s state, as drawYPanel's yOpen -- opening, the
    // pills and the card slide DOWN 2.5 lines into place and fade in (0.07 s); closing, they rise twice as far and fade over
    // the last half (0.11 s), then it stops drawing with the card folded, so the next open drops. And a NEW PAGE DROPS
    // DOWN as [Y]'s does: the card folds to 4 lines and eases back down to its height (0.10 s), its rows clipped to the glass
    static float lOpen = 0.0f, lShownH = 40.0f;
    static int lShownPage = -1;
    const bool lWant = waterPanelOpen_;
    const float lDt = ImGui::GetIO().DeltaTime;
    lOpen += ((lWant ? 1.0f : 0.0f) - lOpen) * (1.0f - expf(-lDt / (lWant ? 0.07f : 0.11f)));
    if (lWant && lOpen > 0.995f) lOpen = 1.0f;
    if (!lWant && lOpen < 0.01f) {
        lOpen = 0.0f;
        if (lShownH > 40.0f) lShownH = 40.0f;   // (folded: the next open drops down)
        return;
    }
    const float lEase = lOpen * lOpen * (3.0f - 2.0f * lOpen);
    const float lFade = lWant ? lEase : minf(1.0f, lEase * 2.0f);
    const auto fadeFrom = [lFade](ImDrawList *d, int v0) {   // (every vertex drawn since v0, its alpha x the open amount)
        if (lFade >= 0.999f) return;
        for (int i = v0; i < d->VtxBuffer.Size; ++i) {
            ImU32 &c = d->VtxBuffer[i].col;
            const uint32_t a = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * lFade + 0.5f);
            c = (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }
    };
    styleV2 style(pGui, px3_, 1.0f, fbH);
    px3Font face(yFont_ ? yFont_ : px3_);
    const float uu = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * style.scale;
    const ImU32 cText = IM_COL32(255, 255, 255, 215), cGold = ImGui::GetColorU32(ui::kGold());
    const auto textW = [&](const char *t, float size) { return font->CalcTextSizeA(size, 1e9f, 0.0f, t).x; };
    // (renamed -- user 2026-11-22: "rename surface ripple to just ripple. rename world reflect to just reflection" /
    //  "rename sunlight to bed.... just sunlight")
    static const char *kWaterRows[11] = {"sun sparkle", "caustics", "reflection", "absorption", "in-scatter", "sunlight",
                                         "voxel swell", "ripple", "shore foam", "sun glare", "waves from wind"};
    static const char *kWorldRows[7] = {"trees", "shrubs", "boulders", "flowers", "mushrooms", "grass", "water"};
    static const char *kPages4[4] = {"water", "world", "shadows", "clouds"};   // (clouds since 2026-12-07 -- renamed with its 4th page: blink will not resize a static)
    static int page = std::getenv("V2_L_PAGE") ? std::clamp(std::atoi(std::getenv("V2_L_PAGE")), 0, 3) : 0;   // (a shot's page: --water-ui)
    const float pad = floorf(uu * 1.4f);
    // ROOM FROM THE WORDS THEMSELVES (user 2026-11-22, a shot of GRASS HEIG / GRASS REAC run into their sliders: "give more
    // room on the water tab and the shadows tab"): Jost's tracked capitals are wide, so each column is as wide as the
    // widest name it holds -- a switch's name, its pill and air; a slider's name, its track (at least 9 lines), its value
    static const char *kSwitchNames[] = {"long shadows", "lamp shadows", "far trees", "your shadow", "smooth slopes", "sky shadows",
                                         "wind", "life", "clouds"};
    static const char *kSliderNames[] = {"wave height", "long length", "edge softness", "grass height", "grass reach", "sun samples",
                                         "tree distance"};
    float nameW = 0.0f, sNameW = 0.0f;
    for (const char *t : kWaterRows) nameW = maxf(nameW, textW(t, fs));
    for (const char *t : kWorldRows) nameW = maxf(nameW, textW(t, fs));
    for (const char *t : kSwitchNames) nameW = maxf(nameW, textW(t, fs));
    for (const char *t : kSliderNames) sNameW = maxf(sNameW, textW(t, fs));
    // AS WIDE AS THE MAIN MENU (user 2026-11-22: "on the l menu... try to make the width of the menu match the main menu"):
    // [Y]'s card is 24 lines of rows and 1.4 of padding a side, and so is this. Two columns of switches fit in that only
    // if their words are a little smaller than [Y]'s, so the rows' text is sized to fit (fr: never under 72%, never over
    // the menu's own) -- one size for every row on the card; the title pills keep the menu's
    const float W = floorf(uu * 24.0f);
    const float rowH = floorf(uu * 1.8f), colGap = floorf(uu * 1.6f);
    // ...AND THE MAIN UI'S OWN TEXT SIZE (user 2026-11-22: "make the text on the visual settings the same size as the main
    // ui"): at the menu's width and its size two columns do not fit, so every page is ONE column, as [Y]'s rows are
    const float colW = W;
    const float fr = fs;
    (void)nameW;
    const float sLabelW = floorf(sNameW * (fr / fs) + uu * 1.0f), sValW = floorf(textW("0.32 deg", fr) + uu * 0.8f);
    // THE CARD AS TALL AS ITS PAGE, MEASURED (user 2026-12-01: "make the ui expand with the setting toggles: in this case make
    // it shrink to the settings" + "if I add more settings for example, make the ui box expand with it"): each page says where
    // its last row ended (lPageRows4, set after its rows are drawn) and the card eases to that -- chPage below; a page's
    // first frame uses these starting counts. ch, the window's room, is the tallest page's
    static float lPageRows4[4] = {7.0f, 10.0f, 11.0f, 11.0f};
    const float cw = W + 2.0f * pad, ch = maxf(maxf(lPageRows4[0], lPageRows4[3]), maxf(lPageRows4[1], lPageRows4[2])) * rowH + 2.0f * pad;
    const float tabH = floorf(uu * 1.9f), tabGap = floorf(uu * 0.7f), tabSep = floorf(uu * 0.6f);
    const float blockH = tabH + tabGap + ch;
    const float slide = -(1.0f - lEase) * uu * (lWant ? 2.5f : 5.0f);   // (above its place when closed -- see lOpen)
    const ImVec2 ca(floorf(0.5f * (fbW - cw)), floorf(0.5f * (fbH - blockH) + slide) + tabH + tabGap), cb(ca.x + cw, ca.y + ch);
    ImGui::SetNextWindowPos(ImVec2(ca.x, ca.y - tabH - tabGap - uu), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(cw, blockH + uu), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##v2lpanel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    const int dlV0 = dl->VtxBuffer.Size, bgV0 = bg->VtxBuffer.Size;   // (the fade -- fadeFrom)
    dl->PushClipRectFullScreen();   // (a lifted pill or switch stands over the window's edge)
    // -- THE TITLE PILLS, centred over the card ------------------------------------------------------------------------
    {
        float tw[4], all = 0.0f;
        for (int t = 0; t < 4; ++t) tw[t] = floorf(textW(kPages4[t], fs) + uu * 2.4f), all += tw[t];
        all += 3.0f * tabSep;
        float x = floorf(ca.x + 0.5f * (cw - all));
        const float y = ca.y - tabGap - tabH;
        static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
        for (int t = 0; t < 4; ++t) {
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushID(t + 100);
            const bool hit = ImGui::InvisibleButton("##tab", ImVec2(tw[t], tabH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##tab"));
            const bool hov = ImGui::IsItemHovered();
            const float dy = yHoverLift(ImGui::GetID("##lift"), hov, uu);
            ImGui::PopID();
            if (hit && page != t) page = t, yPanelSound(toolSfx_, opt_.soundDir, 2);
            const bool on = page == t;
            const ImVec2 a(x, y + dy), b(x + tw[t], y + tabH + dy);
            const float rr = 0.5f * tabH;
            for (int i = 0; i < 6; ++i) {   // (the pills' shadow rings, outside the edge only)
                const float st = uu * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
                dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), rr + g, 0, st + 0.5f);
            }
            if (on) {   // THE PAGE SHOWN, FILLED WITH THE LED'S COLOURS (as [Y]'s): 48 columns cut to the pill's shape, cycling
                const float cyc = float(ImGui::GetTime()) * 0.25f;
                const auto tabCol = [&](float f) {
                    f = f * 0.6f - cyc + 0.33f * float(t);
                    f = (f - floorf(f)) * 4.0f;
                    const int k = std::min(3, int(f));
                    const float m = f - float(k);
                    const ImVec4 c0 = ui::rgb(kTab[k][0], kTab[k][1], kTab[k][2]), c1 = ui::rgb(kTab[k + 1][0], kTab[k + 1][1], kTab[k + 1][2]);
                    return ImGui::GetColorU32(ImVec4(c0.x + (c1.x - c0.x) * m, c0.y + (c1.y - c0.y) * m, c0.z + (c1.z - c0.z) * m, 1.0f));
                };
                constexpr int kCols = 48;
                const float cyy = 0.5f * (a.y + b.y);
                const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
                dl->PrimReserve(kCols * 6, (kCols + 1) * 2);
                const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
                for (int i = 0; i <= kCols; ++i) {
                    const float fx = float(i) / float(kCols), xx = a.x + (b.x - a.x) * fx;
                    const float dxe = xx < a.x + rr ? (a.x + rr - xx) : xx > b.x - rr ? (xx - (b.x - rr)) : 0.0f;
                    const float half = sqrtf(maxf(0.0f, rr * rr - dxe * dxe));
                    const ImU32 c = tabCol(fx);
                    dl->PrimWriteVtx(ImVec2(xx, cyy - half), white, c);
                    dl->PrimWriteVtx(ImVec2(xx, cyy + half), white, c);
                }
                for (int i = 0; i < kCols; ++i) {
                    const ImDrawIdx v = ImDrawIdx(base + 2 * i);
                    dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
                    dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 1));
                }
            } else {
                yGlassBody(dl, a, b, rr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)), tabH * 0.6f);
                yLed(dl, a, b, rr, uu, 1.0f, 0.33f * float(t));
            }
            // (the titles WHITE -- user 2026-11-22: "make the text at the top pills white, not gold"; they were gold that
            //  morning, "make the titles gold")
            dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (tw[t] - textW(kPages4[t], fs))), floorf(a.y + 0.5f * (tabH - fs))),
                        IM_COL32(255, 255, 255, 255), kPages4[t]);
            x += tw[t] + tabSep;
        }
    }
    (void)cGold;
    // -- THE CARD, AS FAR DOWN AS IT HAS DROPPED (after the pills, so a page picked this frame folds it at once -- see lOpen)
    if (lShownPage != page) {
        if (lShownPage >= 0) lShownH = minf(lShownH, uu * 4.0f);
        lShownPage = page;
    }
    // AS TALL AS THIS PAGE'S OWN ROWS (user 2026-11-22: "have the box adjust to the length of the content... the main ui
    // does this"): water 13 (its 11, the wave height, all on), world 9 (its 7, wind, life), shadows 11 (6 switches, 5
    // sliders) -- the pills stay where the tallest put them, as [Y]'s do (yCardMaxH2), and the card eases to each
    // (world 10 since 2026-11-22 -- the tree distance -- and 11 while a change to it waits for the next load: its note)
    const bool treeDistWaits = gTreeDistAtLoad >= 0 && opt_.treeDist != gTreeDistAtLoad;
    (void)treeDistWaits;
    const float pageRows = lPageRows4[std::clamp(page, 0, 3)];   // (measured -- see lPageRows4)
    const float chPage = minf(ch, pageRows * rowH + 2.0f * pad);
    lShownH += (chPage - lShownH) * (1.0f - expf(-lDt / 0.10f));
    if (fabsf(chPage - lShownH) < 0.5f) lShownH = chPage;
    const ImVec2 cbs(cb.x, ca.y + lShownH);
    const float cr = minf(uu * 2.6f, 0.5f * lShownH);
    {   // the card: shadow rings outside its edge, the glass, the LED
        for (int i = 0; i < 10; ++i) {
            const float st = uu * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
            bg->AddRect(ImVec2(ca.x - g, ca.y - g), ImVec2(cbs.x + g, cbs.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), cr + g, 0, st + 0.5f);
        }
        yGlassBody(bg, ca, cbs, cr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.86f)), minf(lShownH * 0.55f, uu * 15.0f));
        yLed(bg, ca, cbs, cr, uu, 1.0f, 0.0f);
    }
    dl->PushClipRect(ca, cbs, true);   // (the page revealed as the card drops -- popped after the rows)
    // A ROW: its name on the left, the [Y] panel's pill switch on the right -- the whole row is the button
    const auto switchRow = [&](const char *id, const char *name, ImVec2 at, float wRow, bool &v) {
        const float pw = floorf(uu * 2.3f), ph = floorf(uu * 1.25f);
        ImGui::SetCursorScreenPos(at);
        ImGui::PushID(id);
        const bool hit = ImGui::InvisibleButton("##row", ImVec2(wRow, rowH));
        yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##row"));
        const bool hov = ImGui::IsItemHovered();
        const float liftY = yHoverLift(ImGui::GetID("##lift"), hov, uu);
        float &k = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##k"), v ? 1.0f : 0.0f);
        ImGui::PopID();
        if (hit) v = !v, yPanelSound(toolSfx_, opt_.soundDir, v ? 3 : 1);
        k += ((v ? 1.0f : 0.0f) - k) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.06f));
        const float e = k * k * (3.0f - 2.0f * k);
        dl->AddText(font, fr, ImVec2(at.x, floorf(at.y + 0.5f * (rowH - fr))), hov ? IM_COL32(255, 255, 255, 255) : cText, name);
        ImVec4 off = ui::rgb(255, 64, 64), on = ui::rgb(129, 229, 107);
        off.w = on.w = hov ? 1.0f : 0.88f;
        const ImVec4 c(off.x + (on.x - off.x) * e, off.y + (on.y - off.y) * e, off.z + (on.z - off.z) * e, off.w);
        const ImVec2 sa(at.x + wRow - pw, floorf(at.y + 0.5f * (rowH - ph)) + liftY);
        dl->AddRectFilled(sa, ImVec2(sa.x + pw, sa.y + ph), ImGui::GetColorU32(c), ph * 0.5f);
        const float r = ph * 0.5f - maxf(2.0f, uu * 0.14f);
        const float kx0 = sa.x + ph * 0.5f, kx1 = sa.x + pw - ph * 0.5f;
        yKnob(dl, ImVec2(kx0 + (kx1 - kx0) * e, sa.y + ph * 0.5f), r, 20);
        return hit;
    };
    // A SLIDER ROW: [Y]'s -- the name, the track with the LED's colours over the part it covers, the knob, the value on the
    // right. `steps` > 1: it lands on that many evenly spaced values. True on the frame it is let go
    const auto sliderRow = [&](const char *id, const char *name, ImVec2 at, float wRow, float &v, float lo, float hi, int steps,
                               const char *shown) {
        const float tx0 = at.x + sLabelW, tx1 = at.x + wRow - sValW;
        ImGui::SetCursorScreenPos(at);
        ImGui::PushID(id);
        ImGui::InvisibleButton("##s", ImVec2(wRow, rowH));
        yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##s"));
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), done = ImGui::IsItemDeactivated();
        ImGui::PopID();
        if (act) {
            float t = clampf((ImGui::GetIO().MousePos.x - tx0) / maxf(1.0f, tx1 - tx0), 0.0f, 1.0f);
            if (steps > 1) t = floorf(t * float(steps - 1) + 0.5f) / float(steps - 1);
            v = lo + t * (hi - lo);
        }
        dl->AddText(font, fr, ImVec2(at.x, floorf(at.y + 0.5f * (rowH - fr))), hov || act ? IM_COL32(255, 255, 255, 255) : cText, name);
        const float cy = floorf(at.y + rowH * 0.5f), th = maxf(3.0f, floorf(uu * 0.26f));
        const float kx = tx0 + clampf((v - lo) / maxf(1e-6f, hi - lo), 0.0f, 1.0f) * (tx1 - tx0);
        dl->AddRectFilled(ImVec2(tx0, cy - th), ImVec2(tx1, cy + th), IM_COL32(255, 255, 255, 40), th);
        if (kx > tx0 + 1.0f) yLedFill(dl, ImVec2(tx0, cy - th), ImVec2(kx, cy + th), 0.0f, 1.0f);
        yKnob(dl, ImVec2(kx, cy), uu * (hov || act ? 0.66f : 0.56f), 32);
        dl->AddText(font, fr, ImVec2(at.x + wRow - textW(shown, fr), floorf(at.y + 0.5f * (rowH - fr))), cText, shown);
        return done;
    };
    const float x = ca.x + pad;
    float y = ca.y + pad;
    const auto cell = [&](int i) { return ImVec2(x, y + float(i) * rowH); };   // (one column)
    char vb[24];
    if (page == 0) {
        // -- WATER: its terms (live bits of tracer_.waterFlags -- the voxel ocean's stays off the panel), the wave height,
        //    and "all on" -- under THE NEW WATER's switch (user 2026-11-28: "can you put this new water on a toggle on
        //    earth.bat... under the l panel. toggle the new and old water"; Options::newWater, applyNewWater)
        // (THE PANEL TRIMMED -- user 2026-12-01: "on the water panel, I want you to remove, the new water toggle, (keep the new
        //  water as default). remove voxel well. remove ripple. remove shore foam. remove waves from wind": those rows off the
        //  card -- their terms keep whatever they are (the new water stays as the settings and earth.bat's V2_NEW_WATER have it);
        //  kWaterShown is what is drawn, in order)
        static const int kWaterShown[] = {0, 1, 2, 3, 4, 5, 9};   // (sun sparkle, caustics, reflection, absorption, in-scatter, sunlight, sun glare)
        constexpr int kWaterShownN = int(sizeof(kWaterShown) / sizeof(kWaterShown[0]));
        for (int q = 0; q < kWaterShownN; ++q) {
            const int b = kWaterShown[q];
            char id[16];
            std::snprintf(id, sizeof id, "w%d", b);
            switchRow(id, kWaterRows[b], cell(q), colW, waterTerm_[b]);
        }
        y += float(kWaterShownN) * rowH;
        // (...AND THE UNDERWATER PASS'S -- gWaterExtraBits; the caustics, its #1, switched on once as it went in)
        {
            static bool causticsOnce = false;
            if (!causticsOnce) causticsOnce = true, waterTerm_[1] = true;
            static const char *kExtraRows[7] = {"light shafts", "depth colour", "deep mud", "lakebed rocks", "seaweed variety", "seashells",
                                                "crabs"};
            for (int q = 0; q < 7; ++q) {
                bool on = (gWaterExtraBits >> (13 + q)) & 1u;
                char id[16];
                std::snprintf(id, sizeof id, "wx%d", q);
                if (switchRow(id, kExtraRows[q], ImVec2(x, y + float(q) * rowH), colW, on))
                    gWaterExtraBits = on ? (gWaterExtraBits | (1u << (13 + q))) : (gWaterExtraBits & ~(1u << (13 + q)));
            }
            y += 7.0f * rowH;
        }
        lPageRows4[0] = maxf(1.0f, (y - (ca.y + pad)) / rowH);   // (the card's height -- see lPageRows4)
        // (no "wave height" slider since 2026-11-28 -- user: "remove wave hiehght slider from the panel, doesnt work": it
        //  scaled tracer_.waterWaveGain, which the smooth water and WaveWorks never read)
        // (no "all on" chip since 2026-12-01 -- user: "also remove the all on button")
    } else if (page == 1) {
        // -- WORLD: the wood's layers, then wind and life under them (no line between -- user 2026-11-22: "you are still
        //    seperating wind and life within the box with a line. remove that border")
        bool *vals[7] = {&opt_.showTrees, &opt_.showShrubs, &opt_.showBoulders, &opt_.showFlowers, &opt_.showMushrooms,
                         &opt_.showGrass, &opt_.showWater};
        bool chg = false;
        for (int b = 0; b < 7; ++b) {
            char id[16];
            std::snprintf(id, sizeof id, "l%d", b);
            chg |= switchRow(id, kWorldRows[b], cell(b), colW, *vals[b]);
        }
        chg |= switchRow("wind", "wind", cell(7), colW, opt_.swayOn);   // the trees, bushes, flowers and grass alike
        chg |= switchRow("life", "life", cell(8), colW, opt_.lifeOn);
        // (THE BLOCKY CLOUDS' SWITCH -- user 2026-12-06: "import these new clouds to earth.bat but put them on a toggle in the l
        //  menu" -- moved to the clouds page, 2026-12-07)
        // THE TREES' DETAIL DISTANCE (Options::treeDist -- user 2026-11-22, "can you double the distance of the tree
        // detail"): auto / 1x / 1.5x / 2x, taken when the map loads -- the note under it says so while a change waits
        y += 9.0f * rowH;
        float td = float(std::clamp(opt_.treeDist, 0, 3));
        static const char *kTdShown[4] = {"auto", "1x", "1.5x", "2x"};
        const int tdWas = opt_.treeDist;
        sliderRow("treed", "tree distance", ImVec2(x, y), W, td, 0.0f, 3.0f, 4, kTdShown[std::clamp(opt_.treeDist, 0, 3)]);
        opt_.treeDist = std::clamp(int(td + 0.5f), 0, 3);
        chg |= opt_.treeDist != tdWas;
        if (treeDistWaits) {
            y += rowH;
            const char *note = "the new distance comes in when the map loads";
            dl->AddText(font, fr * 0.8f, ImVec2(x, floorf(y + 0.5f * (rowH - fr * 0.8f))), IM_COL32(255, 255, 255, 120), note);
        }
        lPageRows4[1] = maxf(1.0f, (y + rowH - (ca.y + pad)) / rowH);   // (the card's height -- see lPageRows4)
        if (chg) saveSettings();
    } else if (page == 3) {
        // -- CLOUDS (see gBlockyCloudOff): the cube clouds themselves (off: the soft Cumulus ones -- test.bat's [J] flips the
        //    same), then each of their looks, live
        bool chg = false;
        if (switchRow("blocky", "clouds", cell(0), colW, tracer_.blockyClouds)) opt_.blockyClouds = tracer_.blockyClouds, chg = true;
        static const char *kCloudRows[10] = {"see-through", "rounded edges", "combined shapes", "grow and shrink", "height variety",
                                             "dark undersides", "sun rim", "sun shading", "sky blend", "fly-through fog"};
        // (NOT ON THE PAGE -- user 2026-12-07: "remove fly through fog / remove rounded edges / remove these from the settings.
        //  keep rounded edges though in the game itself": rounded edges always on (its bit kept clear), the fog gone from the
        //  shader -- kCloudShown is what is drawn, in order)
        // (...AND SUN SHADING OFF THE PAGE -- user 2026-12-07: "remove sun shading doesnt appear to do anything": kept on in
        //  the game, as it was)
        static const int kCloudShown2[] = {0, 2, 3, 4, 5, 6, 8};
        const int *kCloudShown = kCloudShown2;
        constexpr int kCloudShownN = int(sizeof(kCloudShown2) / sizeof(kCloudShown2[0]));
        gBlockyCloudOff &= ~((1u << 1) | (1u << 7) | (1u << 9));
        for (int i = 0; i < kCloudShownN; ++i) {
            const int q = kCloudShown[i];
            bool on = ((gBlockyCloudOff >> q) & 1u) == 0u;
            char id[16];
            std::snprintf(id, sizeof id, "cl%d", q);
            if (switchRow(id, kCloudRows[q], cell(1 + i), colW, on))
                gBlockyCloudOff = on ? (gBlockyCloudOff & ~(1u << q)) : (gBlockyCloudOff | (1u << q));
        }
        y += float(1 + kCloudShownN) * rowH;
        lPageRows4[3] = maxf(1.0f, (y - (ca.y + pad)) / rowH);   // (the card's height -- see lPageRows4)
        if (chg) saveSettings();
    } else {
        // -- SHADOWS: every one there is
        bool save = false;
        bool skyOn = opt_.r.skyRays > 0;
        save |= switchRow("longsh", "long shadows", cell(0), colW, opt_.longShadows);
        save |= switchRow("lampsh", "lamp shadows", cell(1), colW, opt_.lampShadows);
        save |= switchRow("farsh", "far trees", cell(2), colW, opt_.farTreeShadows);
        save |= switchRow("bodysh", "your shadow", cell(3), colW, opt_.bodyShadow);
        save |= switchRow("slopesh", "smooth slopes", cell(4), colW, opt_.slopeSmooth);
        if (switchRow("skysh", "sky shadows", cell(5), colW, skyOn)) opt_.r.skyRays = skyOn ? 1 : 0, save = true;
        y += 6.0f * rowH;
        std::snprintf(vb, sizeof vb, "%.1fx", double(opt_.longShadowX));
        save |= sliderRow("longx", "long length", ImVec2(x, y), W, opt_.longShadowX, 1.0f, 6.0f, 11, vb);
        y += rowH;
        // (the sun's size for its shadows: 0.27 the real sun, 0.32 the game's -- softer edges the larger)
        std::snprintf(vb, sizeof vb, "%.2f deg", double(opt_.sunSizeDeg));
        save |= sliderRow("sunsz", "edge softness", ImVec2(x, y), W, opt_.sunSizeDeg, 0.265f, 1.0f, 0, vb);
        y += rowH;
        std::snprintf(vb, sizeof vb, "%.1f m", double(opt_.grassShadeM));
        save |= sliderRow("grassm", "grass height", ImVec2(x, y), W, opt_.grassShadeM, 0.3f, 3.2f, 0, vb);
        y += rowH;
        float rings = float(opt_.grassShadeRings);
        static const char *kRingShown[3] = {"100 m", "200 m", "400 m"};
        save |= sliderRow("grassr", "grass reach", ImVec2(x, y), W, rings, 1.0f, 3.0f, 3, kRingShown[std::clamp(opt_.grassShadeRings, 1, 3) - 1]);
        opt_.grassShadeRings = std::clamp(int(rings + 0.5f), 1, 3);
        y += rowH;
        // (the sun's rays a pixel: more is less grain in the penumbrae, and slower)
        float rays = float(std::clamp(opt_.r.shadowRays, 1, 4));
        std::snprintf(vb, sizeof vb, "%d", std::clamp(opt_.r.shadowRays, 1, 4));
        save |= sliderRow("sunrays", "sun samples", ImVec2(x, y), W, rays, 1.0f, 4.0f, 4, vb);
        opt_.r.shadowRays = std::clamp(int(rays + 0.5f), 1, 4);
        lPageRows4[2] = maxf(1.0f, (y + rowH - (ca.y + pad)) / rowH);   // (the card's height -- see lPageRows4)
        if (save) saveSettings();
    }
    {   // the water's flags, whichever page is up (its switches are live)
        uint32_t wf = 0;
        for (int b = 0; b < 12; ++b)
            if (waterTerm_[b]) wf |= (1u << b);
        tracer_.waterFlags = wf;
    }
    dl->PopClipRect();   // (the card's)
    dl->PopClipRect();
    fadeFrom(dl, dlV0);
    fadeFrom(bg, bgV0);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ---- [M] THE SERVER PANEL, ui.bat ONLY -----------------------------------------------------------------------------
// (user 2026-11-25, a shot of the ForestRacks dashboard -- account, notifications, traffic, the voxelbit server and its
// tasks: "on the ui.bat I want you to redesign this panel with our modern designs.. put this panel on the m key. only on
// ui.bat, nowhere else"): the same figures in [L]'s clothes -- three title pills (OVERVIEW | SERVER | TASKS), one dark
// glass card with the LED round it, Jost capitals, rows of name left / value right, status chips with a dot (ACTIVE's
// breathes), the month's traffic as a track filled with the LED's colours, MANAGE as the LED pill (the ForestRacks panel
// in the web panel). Opens and folds like [L] (sOpen), a page change drops the card (sShownH).
// V2_SERVER_KEY=1 (ui.bat sets it, nothing else does -- app_input.cpp); the state is gSrvPanelOpen (app_capture.cpp).
// THE FIGURES ARE THE SHOT'S, 2026-11-25 -- typed in, not fetched (nothing here talks to the VPS); the overview says so.
extern bool gSrvPanelOpen;
void ForestApp::drawServerPanel(Gui *pGui, float fbW, float fbH) {
    static float sOpen = 0.0f, sShownH = 40.0f;
    static int sShownPage = -1;
    const bool sWant = gSrvPanelOpen;
    const float sDt = ImGui::GetIO().DeltaTime;
    sOpen += ((sWant ? 1.0f : 0.0f) - sOpen) * (1.0f - expf(-sDt / (sWant ? 0.07f : 0.11f)));
    if (sWant && sOpen > 0.995f) sOpen = 1.0f;
    if (!sWant && sOpen < 0.01f) {
        sOpen = 0.0f;
        if (sShownH > 40.0f) sShownH = 40.0f;   // (folded: the next open drops down)
        return;
    }
    const float sEase = sOpen * sOpen * (3.0f - 2.0f * sOpen);
    const float sFade = sWant ? sEase : minf(1.0f, sEase * 2.0f);
    const auto fadeFrom = [sFade](ImDrawList *d, int v0) {
        if (sFade >= 0.999f) return;
        for (int i = v0; i < d->VtxBuffer.Size; ++i) {
            ImU32 &c = d->VtxBuffer[i].col;
            const uint32_t a = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * sFade + 0.5f);
            c = (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }
    };
    styleV2 style(pGui, px3_, 1.0f, fbH);
    px3Font face(yFont_ ? yFont_ : px3_);
    const float uu = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * style.scale;
    const float fsS = floorf(fs * 0.78f), fsT = floorf(fs * 1.6f);
    // (the tracked face's trailing space off every width -- right-aligned words end on the edge, centred ones sit centred)
    const auto textW = [&](const char *t, float size) {
        const float trail = font->ConfigData ? font->ConfigData->GlyphExtraSpacing.x * (size / maxf(1.0f, font->FontSize)) : 0.0f;
        return font->CalcTextSizeA(size, 1e9f, 0.0f, t).x - trail;
    };
    const ImU32 cText = IM_COL32(255, 255, 255, 215), cDim = IM_COL32(255, 255, 255, 125), cWhite = IM_COL32(255, 255, 255, 255);
    static const int kGreen[3] = {129, 229, 107}, kRed[3] = {255, 64, 64}, kBlue[3] = {70, 150, 255}, kPeach[3] = {255, 170, 70};
    static const char *kPages[3] = {"overview", "server", "tasks"};
    static int page = std::getenv("V2_SRV_PAGE") ? std::clamp(std::atoi(std::getenv("V2_SRV_PAGE")), 0, 2) : 0;   // (a shot's page)
    static bool bookmarked = true;
    static double copiedAt = -10.0;
    static const char *kPlan[5] = {"x86 32/64 bit", "2048 mb memory", "1 cpu core", "20 gb storage", "1280 gb traffic"};
    const char *kPanelUrl = "https://virt.forestracks.com/server/222211cd-208f-4621-ae4f-450a85e12560";

    // -- THE MEASURES (every page's height from them, so the pills stand where the tallest page puts them)
    const float pad = floorf(uu * 1.4f), W = floorf(uu * 28.0f);
    const float rowH = floorf(uu * 1.8f), secH = floorf(uu * 1.6f), gapS = floorf(uu * 0.7f);
    const float hdrH = fsT + floorf(uu * 0.35f) + fsS + floorf(uu * 0.9f);
    const float colHdrH = floorf(uu * 1.2f), chipH = floorf(uu * 1.5f), chipGap = floorf(uu * 0.5f);
    const float btnH = floorf(uu * 2.1f), itemH = floorf(uu * 3.4f);
    int planLines = 1;
    {
        float lx = 0.0f;
        for (const char *t : kPlan) {
            const float w = floorf(textW(t, fsS) + uu * 1.8f);
            if (lx > 0.0f && lx + w > W) ++planLines, lx = 0.0f;
            lx += w + chipGap;
        }
    }
    const float hPage[3] = {
        hdrH + secH + 5.0f * rowH + gapS + secH + colHdrH + 3.0f * rowH + 2.0f * pad,
        hdrH + secH + 3.0f * rowH + gapS + secH + float(planLines) * chipH + float(planLines - 1) * chipGap + gapS * 1.6f + btnH + 2.0f * pad,
        hdrH + secH + itemH + gapS + rowH + 2.0f * pad,
    };
    const float ch = maxf(hPage[0], maxf(hPage[1], hPage[2]));
    const float cw = W + 2.0f * pad;
    const float tabH = floorf(uu * 1.9f), tabGap = floorf(uu * 0.7f), tabSep = floorf(uu * 0.6f);
    const float blockH = tabH + tabGap + ch;
    const float slide = -(1.0f - sEase) * uu * (sWant ? 2.5f : 5.0f);
    const ImVec2 ca(floorf(0.5f * (fbW - cw)), floorf(0.5f * (fbH - blockH) + slide) + tabH + tabGap), cb(ca.x + cw, ca.y + ch);
    ImGui::SetNextWindowPos(ImVec2(ca.x, ca.y - tabH - tabGap - uu), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(cw, blockH + uu), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##v2srvpanel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    const int dlV0 = dl->VtxBuffer.Size, bgV0 = bg->VtxBuffer.Size;
    dl->PushClipRectFullScreen();
    // -- THE TITLE PILLS ([L]'s): the page shown filled with the LED's colours, the others dark glass with the LED round them
    {
        float tw[3], all = 0.0f;
        for (int t = 0; t < 3; ++t) tw[t] = floorf(textW(kPages[t], fs) + uu * 2.4f), all += tw[t];
        all += 2.0f * tabSep;
        float x = floorf(ca.x + 0.5f * (cw - all));
        const float y = ca.y - tabGap - tabH;
        for (int t = 0; t < 3; ++t) {
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushID(t + 300);
            const bool hit = ImGui::InvisibleButton("##tab", ImVec2(tw[t], tabH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##tab"));
            const bool hov = ImGui::IsItemHovered();
            const float dy = yHoverLift(ImGui::GetID("##lift"), hov, uu);
            ImGui::PopID();
            if (hit && page != t) page = t, yPanelSound(toolSfx_, opt_.soundDir, 2);
            const ImVec2 a(x, y + dy), b(x + tw[t], y + tabH + dy);
            const float rr = 0.5f * tabH;
            for (int i = 0; i < 6; ++i) {
                const float st = uu * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
                dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), rr + g, 0, st + 0.5f);
            }
            if (page == t) {
                yLedFill(dl, a, b, 0.33f * float(t), 1.0f);
            } else {
                yGlassBody(dl, a, b, rr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)), tabH * 0.6f);
                yLed(dl, a, b, rr, uu, 1.0f, 0.33f * float(t));
            }
            dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (tw[t] - textW(kPages[t], fs))), floorf(a.y + 0.5f * (tabH - fs))), cWhite, kPages[t]);
            x += tw[t] + tabSep;
        }
    }
    // -- THE CARD, AS FAR DOWN AS IT HAS DROPPED (a new page folds it to 4 lines and lets it down to its own height)
    if (sShownPage != page) {
        if (sShownPage >= 0) sShownH = minf(sShownH, uu * 4.0f);
        sShownPage = page;
    }
    const float chPage = hPage[page];
    sShownH += (chPage - sShownH) * (1.0f - expf(-sDt / 0.10f));
    if (fabsf(chPage - sShownH) < 0.5f) sShownH = chPage;
    const ImVec2 cbs(cb.x, ca.y + sShownH);
    const float cr = minf(uu * 2.6f, 0.5f * sShownH);
    {
        for (int i = 0; i < 10; ++i) {
            const float st = uu * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
            bg->AddRect(ImVec2(ca.x - g, ca.y - g), ImVec2(cbs.x + g, cbs.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), cr + g, 0, st + 0.5f);
        }
        yGlassBody(bg, ca, cbs, cr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.86f)), minf(sShownH * 0.55f, uu * 15.0f));
        yLed(bg, ca, cbs, cr, uu, 1.0f, 0.0f);
    }
    dl->PushClipRect(ca, cbs, true);
    const float x = ca.x + pad;
    float y = ca.y + pad;
    // THE PIECES
    const auto header = [&](const char *title, const char *sub, bool dot) {
        float tx = x;
        if (dot) {   // (the server's OS mark, as the dashboard's: an orange disc)
            const float r = floorf(fsT * 0.3f);
            const ImVec2 c(x + r, floorf(y + 0.52f * fsT));
            dl->AddCircleFilled(c, r, IM_COL32(233, 84, 32, 255), 28);
            dl->AddCircle(c, r * 0.5f, IM_COL32(255, 255, 255, 230), 20, maxf(1.5f, r * 0.22f));
            tx += 2.0f * r + floorf(uu * 0.55f);
        }
        dl->AddText(font, fsT, ImVec2(tx, y), cWhite, title);
        y += fsT + floorf(uu * 0.35f);
        dl->AddText(font, fsS, ImVec2(x, y), cDim, sub);
        y += fsS + floorf(uu * 0.9f);
    };
    const auto section = [&](const char *t) {
        dl->AddText(font, fsS, ImVec2(x, floorf(y + secH - fsS - uu * 0.3f)), cDim, t);
        y += secH;
    };
    const auto rgbA = [](const int *c, int a) { return IM_COL32(c[0], c[1], c[2], a); };
    // a status chip, its right edge at xr, centred on ym: a tinted pill, a dot (breathing when `pulse`), the word
    const auto chip = [&](float xr, float ym, const char *t, const int *c, bool pulse) {
        const float h = floorf(uu * 1.3f), dotR = maxf(2.5f, floorf(uu * 0.2f));
        const float w = floorf(uu * 0.55f + 2.0f * dotR + uu * 0.4f + textW(t, fsS) + uu * 0.65f);
        const ImVec2 a(floorf(xr - w), floorf(ym - 0.5f * h)), b(a.x + w, a.y + h);
        dl->AddRectFilled(a, b, rgbA(c, 42), 0.5f * h);
        const ImVec2 dc(a.x + floorf(uu * 0.55f) + dotR, ym);
        if (pulse) {
            const float p = float(fmod(ImGui::GetTime() * 0.7, 1.0));
            dl->AddCircleFilled(dc, dotR * (1.0f + 1.4f * p), rgbA(c, int(150.0f * (1.0f - p) * (1.0f - p))), 24);
        }
        dl->AddCircleFilled(dc, dotR, rgbA(c, 255), 16);
        dl->AddText(font, fsS, ImVec2(dc.x + dotR + floorf(uu * 0.4f), floorf(ym - 0.5f * fsS)), rgbA(c, 255), t);
        return w;
    };
    const auto row = [&](const char *name, const char *val, ImU32 vc) {
        dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cText, name);
        if (val) dl->AddText(font, fs, ImVec2(floorf(x + W - textW(val, fs)), floorf(y + 0.5f * (rowH - fs))), vc, val);
        y += rowH;
    };
    // a pill button: the panel's faint glass chip, or (`led`) filled with the LED's colours; lifts on hover
    const auto button = [&](const char *id, const char *t, ImVec2 at, float w, float h, bool led, ImU32 tc) {
        ImGui::SetCursorScreenPos(at);
        ImGui::PushID(id);
        const bool hit = ImGui::InvisibleButton("##b", ImVec2(w, h));
        yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##b"));
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        const float dy = yHoverLift(ImGui::GetID("##lift"), hov && !act, uu);
        ImGui::PopID();
        const ImVec2 a(at.x, at.y + dy), b(at.x + w, at.y + h + dy);
        if (led) yLedFill(dl, a, b, 0.0f, hov ? 1.0f : 0.88f);
        else dl->AddRectFilled(a, b, act ? IM_COL32(255, 255, 255, 40) : hov ? IM_COL32(255, 255, 255, 30) : IM_COL32(255, 255, 255, 16), 0.5f * h);
        const float ts = led ? fs * 1.1f : fs;
        dl->AddText(font, ts, ImVec2(floorf(a.x + 0.5f * (w - textW(t, ts))), floorf(a.y + 0.5f * (h - ts))), hov ? cWhite : tc, t);
        return hit;
    };

    if (page == 0) {
        // -- OVERVIEW: the account (with the notifications), then the traffic -- this week, this month, the month's allowance
        header("greetings, blake helton", "forestracks  -  dashboard", false);
        section("account");
        row("email", "r***@gmail.com", cText);
        {
            dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cText, "two-factor");
            chip(x + W, floorf(y + 0.5f * rowH), "off", kRed, false);
            y += rowH;
        }
        row("last login", "nov 25, 2026 12:05 pm", cText);
        row("timezone", "america/chicago", cText);
        {
            dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cText, "notifications");
            chip(x + W, floorf(y + 0.5f * rowH), "none unread", kGreen, false);
            y += rowH;
        }
        y += gapS;
        section("traffic  -  as of nov 25");
        // three columns on the right: in (the LED's blue), out (its peach), total (white)
        const float colW = floorf(uu * 6.2f);
        const float cx[3] = {x + W - 2.0f * colW, x + W - colW, x + W};
        const char *hd[3] = {"in", "out", "total"};
        for (int k = 0; k < 3; ++k)
            dl->AddText(font, fsS, ImVec2(floorf(cx[k] - textW(hd[k], fsS)), floorf(y + 0.5f * (colHdrH - fsS))), cDim, hd[k]);
        y += colHdrH;
        const auto tRow = [&](const char *name, const char *vi, const char *vo, const char *vt) {
            const float ty = floorf(y + 0.5f * (rowH - fs));
            dl->AddText(font, fs, ImVec2(x, ty), cText, name);
            dl->AddText(font, fs, ImVec2(floorf(cx[0] - textW(vi, fs)), ty), rgbA(kBlue, 255), vi);
            dl->AddText(font, fs, ImVec2(floorf(cx[1] - textW(vo, fs)), ty), rgbA(kPeach, 255), vo);
            dl->AddText(font, fs, ImVec2(floorf(cx[2] - textW(vt, fs)), ty), cWhite, vt);
            y += rowH;
        };
        tRow("this week", "2.8 gb", "38.8 mb", "2.9 gb");
        tRow("this month", "37.8 gb", "50.1 gb", "87.9 gb");
        {   // the month's allowance: [L]'s slider track, the LED's colours over the part used
            const char *name = "allowance", *val = "87.9 / 1280 gb";
            const float tx0 = x + floorf(textW(name, fs) + uu * 1.2f), tx1 = x + W - floorf(textW(val, fs) + uu * 1.0f);
            const float cy = floorf(y + 0.5f * rowH), th = maxf(3.0f, floorf(uu * 0.26f));
            dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cText, name);
            dl->AddRectFilled(ImVec2(tx0, cy - th), ImVec2(tx1, cy + th), IM_COL32(255, 255, 255, 40), th);
            const float used = 87.9f / 1280.0f;
            yLedFill(dl, ImVec2(tx0, cy - th), ImVec2(maxf(tx0 + 2.0f * th, tx0 + (tx1 - tx0) * used), cy + th), 0.0f, 1.0f);
            dl->AddText(font, fs, ImVec2(floorf(x + W - textW(val, fs)), floorf(y + 0.5f * (rowH - fs))), cText, val);
            y += rowH;
        }
    } else if (page == 1) {
        // -- SERVER: the one there is -- its state, address (click: copied), plan chips, MANAGE and the bookmark
        const float hy = y;
        header("voxelbit", "ubuntu  -  kvm  -  forestracks", true);
        chip(x + W, floorf(hy + 0.5f * fsT), "active", kGreen, true);
        section("details");
        {
            const bool fresh = ImGui::GetTime() - copiedAt < 1.4;
            const char *ip = "23.148.201.93";
            const char *shown = fresh ? "copied" : ip;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            const bool hit = ImGui::InvisibleButton("##ip", ImVec2(W, rowH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##ip"));
            const bool hov = ImGui::IsItemHovered();
            const float dy = yHoverLift(ImGui::GetID("##iplift"), hov, uu);
            if (hit) ImGui::SetClipboardText(ip), copiedAt = ImGui::GetTime(), yPanelSound(toolSfx_, opt_.soundDir, 3);
            dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), hov ? cWhite : cText, "address");
            const float vw = textW(shown, fs);
            dl->AddText(font, fs, ImVec2(floorf(x + W - vw), floorf(y + 0.5f * (rowH - fs)) + dy),
                        fresh ? rgbA(kGreen, 255) : hov ? cWhite : cText, shown);
            if (hov && !fresh)
                dl->AddText(font, fsS, ImVec2(floorf(x + W - vw - textW("copy", fsS) - uu * 0.8f), floorf(y + 0.5f * (rowH - fsS)) + dy), cDim, "copy");
            y += rowH;
        }
        row("created", "nov 1, 2026 11:50 am", cText);
        row("relay port", "tcp 40000", cText);
        y += gapS;
        section("plan");
        {
            float lx = 0.0f;
            for (const char *t : kPlan) {
                const float w = floorf(textW(t, fsS) + uu * 1.8f);
                if (lx > 0.0f && lx + w > W) lx = 0.0f, y += chipH + chipGap;
                const ImVec2 a(x + lx, y);
                dl->AddRectFilled(a, ImVec2(a.x + w, a.y + chipH), IM_COL32(255, 255, 255, 16), 0.5f * chipH);
                dl->AddText(font, fsS, ImVec2(floorf(a.x + 0.5f * (w - textW(t, fsS))), floorf(a.y + 0.5f * (chipH - fsS))), cText, t);
                lx += w + chipGap;
            }
            y += chipH;
        }
        y += gapS * 1.6f;
        {   // MANAGE (the LED pill: the ForestRacks panel, in the web panel) and the bookmark, centred as a pair
            const char *bt = bookmarked ? "bookmarked" : "bookmark";
            const float mw = floorf(maxf(uu * 8.0f, textW("manage", fs * 1.1f) + uu * 2.6f));
            const float bw = floorf(textW("bookmarked", fs) + uu * 2.4f), gap = floorf(uu * 0.8f);
            const float bx = floorf(x + 0.5f * (W - mw - gap - bw));
            if (button("manage", "manage", ImVec2(bx, y), mw, btnH, true, cWhite)) {
                yPanelSound(toolSfx_, opt_.soundDir, 3);
                setServerPanelOpen(false);
                openWeb(kPanelUrl);
            }
            if (button("bookmark", bt, ImVec2(bx + mw + gap, y), bw, btnH, false, bookmarked ? ImGui::GetColorU32(ui::kGold()) : cText))
                bookmarked = !bookmarked, yPanelSound(toolSfx_, opt_.soundDir, bookmarked ? 3 : 1);
            y += btnH;
        }
    } else {
        // -- TASKS: recently completed -- one card a task: what, where and when, how long, done
        header("tasks", "recently completed on the server", false);
        section("recent");
        {
            const ImVec2 a(x, y), b(x + W, y + itemH);
            dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 12), floorf(uu * 1.0f));
            const float ip = floorf(uu * 0.9f), l1 = floorf(a.y + uu * 0.55f), l2 = floorf(a.y + itemH - uu * 0.55f - fsS);
            dl->AddText(font, fs, ImVec2(a.x + ip, l1), cWhite, "build");
            chip(b.x - ip, floorf(l1 + 0.5f * fs), "complete", kGreen, false);
            dl->AddText(font, fsS, ImVec2(a.x + ip, l2), cDim, "voxelbit  -  nov 1, 2026 12:30 pm");
            dl->AddText(font, fsS, ImVec2(floorf(b.x - ip - textW("37 sec", fsS)), l2), cText, "37 sec");
            y += itemH;
        }
        y += gapS;
        dl->AddText(font, fsS, ImVec2(x, floorf(y + 0.5f * (rowH - fsS))), cDim, "1 task  -  nothing running");
        y += rowH;
    }
    dl->PopClipRect();   // (the card's)
    dl->PopClipRect();
    fadeFrom(dl, dlV0);
    fadeFrom(bg, bgV0);
    // CLICKED OFF IT: back into the game, as [Y]
    if (gSrvPanelOpen && ImGui::IsMouseClicked(0) &&
        !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsAnyItemHovered())
        setServerPanelOpen(false);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void ForestApp::drawYPanel(Gui *pGui, float fbW, float fbH) {
    yHoverTick(toolSfx_, opt_.soundDir);   // (last frame's hover marks: a new one plays the hover sound)
    volumesAgainTick(this, &ForestApp::applyVolumes);
    // =================================================================================================================
    // [Y], REDESIGNED (user 2026-11-19: "can you redesign the 2d ui layout... make it more modern and clean"): two cards
    // of one style -- SETTINGS and KEYBINDS -- side by side, centred as a block the first time and dragged as you like
    // after (the keybinds follow the settings). Each card a dark translucent panel with rounded corners and a hairline
    // edge; inside it sections under small gold headings with a rule (DISPLAY, CONTROLS, AUDIO, WORLD), and every row
    // the same: its name on the left, its control on the right --
    //   * a dropdown for the DLSS mode and frame generation;
    //   * a SLIDER as a thin track with the gold fill up to a round knob (bigger when held or hovered), its value read
    //     out to the right of the track (it used to sit inside the gold, white on gold: unreadable);
    //   * a pill SWITCH (gold when on) for the coordinates, with a COPY chip beside it.
    // The keybinds as KEYCAPS: each key on a small rounded cap in gold, what it does beside it.
    // The text is the website's Download button's (yFont_ -- Jost, capitals, tracked). Drawn by hand on ImGui's draw list
    // over invisible buttons (ImGui's own sliders put the value inside the bar and the name after it).
    // =================================================================================================================
    const Gui::WindowFlags kBare = Gui::WindowFlags::AutoResize | Gui::WindowFlags::NoResize;
    // THICK GLASS (user 2026-11-19: "can you make the ui panel a 3dish? can you make it look like thick glass"): drawn by
    // hand under the card's contents (its ImGui fill and border cleared) -- a soft shadow under it lifting it off the
    // screen, a dark tinted body deepening toward the bottom, a sheen over the top half, and the EDGE'S THICKNESS: a bright
    // outer rim, a faint band and a fainter inner rim a few pixels in, the top edge catching the light and the bottom one
    // in shade. (No blur of what is behind -- the frame is not ours to sample here.) The pills the same, smaller.
    // ...WITH AN iPHONE'S CORNERS (user 2026-11-19: "make the corners of the ui the same roundess as an iphone corners"): an
    // iPhone's screen corner is ~14% of its width -- the card's radius kCardRound x the text's line, ~10% of its ~26-line
    // width, as round as ImGui's circular corners can carry it without the sides going flat-ended
    // (SECOND TRY, the same day -- user: "the pills looks fine but the main panel looks bad. try again": the first card had
    //  hard-edged overlays -- a darker lower half and two sheens ending in lines across it, a thick grey band round the
    //  edge, a heavy shadow. Now the card is made the way the pills are, which the user liked: one fill, ONE soft rounded
    //  sheen inside the top, a thin bright rim and a faint inner one, a fine light along the top edge, a soft low shadow)
    // A SOFT SHEEN (user 2026-11-19, a pill's lighter band with a crisp edge: "can you make the lighter color in the pill
    // blend in better with the rest of the pill ... remove the hard edges and make them softer"): `n` faint layers, each
    // smaller than the last -- they add up to `alpha` in the middle and thin to nothing at the edge, so no line shows
    // ...ONE SMOOTH GRADIENT, NOT LAYERS (user 2026-11-19, the card's sheen: "blend this in even more: I can still see the
    // hard lines"): the layers each added the screen's smallest step, and over dark glass each of those edges is a line.
    // Now a MESH of kRings concentric rounded outlines, the same points on each (kArc a corner), the outermost at nothing
    // and the light easing in by a smoothstep toward the middle -- the GPU blends between rings, so there is no edge to
    // see, only the slope, which is flat at both ends. `n` is unused now (kept: the callers pass it)
    // ...AND IN GREY, NOT WHITE, OVER THE DARK GLASS (the same day, "still not great towards the outer edges"): the UI blends
    // in linear light on an sRGB screen, so near black one step of a WHITE overlay's alpha is a visible jump -- `grey` (0..255)
    // is the overlay's own colour, and the card's sheen is a mid grey at a higher alpha: the same light, each step ~8x finer.
    // More rings, and a smootherstep (flat in its first two slopes at both ends) so the edge has nothing to catch the eye
    const auto softSheen = [](ImDrawList *d, ImVec2 a, ImVec2 b, float rr, int alpha, int n, int grey = 255) {
        (void)n;
        constexpr int kRings = 40, kArc = 12, kPts = 4 * (kArc + 1);
        const float w = b.x - a.x, h = b.y - a.y;
        if (w <= 2.0f || h <= 2.0f) return;
        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
        const auto ringPt = [&](int k, int i) {
            const float t = float(k) / float(kRings);
            const float ix = 0.5f * w * 0.70f * t, iy = 0.5f * h * 0.80f * t;
            const ImVec2 p0(a.x + ix, a.y + iy), p1(b.x - ix, b.y - iy);
            const float r = clampf(rr - iy, 0.0f, 0.5f * minf(p1.x - p0.x, p1.y - p0.y));
            const int c = i / (kArc + 1), j = i % (kArc + 1);
            const float ang = (-0.5f + 0.5f * float(c)) * 3.14159265f + 0.5f * 3.14159265f * float(j) / float(kArc);
            const ImVec2 cc = c == 0 ? ImVec2(p1.x - r, p0.y + r) : c == 1 ? ImVec2(p1.x - r, p1.y - r)
                            : c == 2 ? ImVec2(p0.x + r, p1.y - r) : ImVec2(p0.x + r, p0.y + r);
            return ImVec2(cc.x + r * cosf(ang), cc.y + r * sinf(ang));
        };
        const auto level = [&](int k) {
            const float t = float(k) / float(kRings);
            const float e = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
            return IM_COL32(grey, grey, grey, int(std::lround(float(alpha) * e)));
        };
        d->PrimReserve(kRings * kPts * 6 + kPts * 3, (kRings + 1) * kPts + 1);
        const ImDrawIdx base = ImDrawIdx(d->_VtxCurrentIdx);
        for (int k = 0; k <= kRings; ++k)
            for (int i = 0; i < kPts; ++i) d->PrimWriteVtx(ringPt(k, i), white, level(k));
        for (int k = 0; k < kRings; ++k)
            for (int i = 0; i < kPts; ++i) {
                const int i2 = (i + 1) % kPts;
                const ImDrawIdx o0 = ImDrawIdx(base + k * kPts + i), o1 = ImDrawIdx(base + k * kPts + i2);
                const ImDrawIdx n0 = ImDrawIdx(base + (k + 1) * kPts + i), n1 = ImDrawIdx(base + (k + 1) * kPts + i2);
                d->PrimWriteIdx(o0), d->PrimWriteIdx(o1), d->PrimWriteIdx(n1);
                d->PrimWriteIdx(o0), d->PrimWriteIdx(n1), d->PrimWriteIdx(n0);
            }
        // (the middle: the innermost outline filled from its centre at the full level)
        ImVec2 mid(0.0f, 0.0f);
        for (int i = 0; i < kPts; ++i) mid.x += ringPt(kRings, i).x, mid.y += ringPt(kRings, i).y;
        mid.x /= float(kPts), mid.y /= float(kPts);
        d->PrimWriteVtx(mid, white, level(kRings));
        const ImDrawIdx cIdx = ImDrawIdx(base + (kRings + 1) * kPts);
        for (int i = 0; i < kPts; ++i) {
            d->PrimWriteIdx(ImDrawIdx(base + kRings * kPts + i)), d->PrimWriteIdx(ImDrawIdx(base + kRings * kPts + (i + 1) % kPts));
            d->PrimWriteIdx(cIdx);
        }
    };
    const auto glass = [softSheen](ImDrawList *d, ImVec2 a, ImVec2 b, float r, float u, ImU32 body) {
        const float h = b.y - a.y;
        d->PushClipRectFullScreen();
        // (THE SHADOW AS RINGS OUTSIDE THE EDGE ONLY -- user 2026-11-19, the card's corner with a second, squarer dark shape
        //  inside it: "the corners are wrong on the main panel". The shadow was filled shapes UNDER the card, shifted down,
        //  and the translucent glass showed them -- their own corners inside its corner. Now nothing lies under the glass:
        //  ten thin rings round its outline, darkest against it, fading outward)
        // (a bottom-right drop shadow, yDropShadow, was tried 2026-11-20 and taken off the same day: "remove the drop shadow")
        for (int i = 0; i < 10; ++i) {
            const float st = u * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
            d->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), r + g, 0, st + 0.5f);
        }
        // (THE WHOLE GLASS UNCLIPPED -- user 2026-11-19, the grey stopping short of the card's sides: "your not coloring in
        //  the sides with grey". A window's draw list clips to its inner rect, which ImGui sets HALF THE PADDING in from the
        //  left and right edges: the body was cut off down both sides, the rim with it, while the shadow -- drawn here
        //  unclipped -- traced the true outline outside them)
        // ...CLEARER TOWARD THE TOP, NOT WHITENED (user 2026-11-19: "instead of adding what seems to be white brush to the
        //  top of the ui.. can you make it transparency?"): yGlassBody -- 45% of the glass's alpha at the top, whole by
        //  min(0.55 h, 15 u); nothing light laid on it
        yGlassBody(d, a, b, r, body, minf(h * 0.55f, u * 15.0f));
        // (NO SHEEN ON THE DARK GLASS -- user 2026-11-19, a third report of steps across the card's top: "the top part of the
        //  panel is still not blended well...". It was not the shape (stacked layers, then gradient boxes, then a fine mesh
        //  -- all showed the same steps): the UI is blended in LINEAR light on an sRGB screen, and near black one step of
        //  8-bit white is a big jump in brightness, so ANY faint light over the dark glass bands. The card is plain dark
        //  glass; its life is the LED round its edge)
        // (THE BUBBLE ON THE CARD TOO -- user 2026-11-19: "can you add bubble effects to the main panel": the pills' soft
        //  sheen, a gentler one, across the card's top -- on the darkest glass it may show a faint step, as told)
        // (...BLENDED FINER -- user 2026-11-19: "the bubble effect on the main panel needs to be blended better": 18 layers
        //  of ONE level each, not 6 of three -- the finest step the screen has -- over a little more of the card, so each
        //  edge is a hair's change)
        // (A LARGER PILL -- user 2026-11-19: "make the main sheen in the shape of a larger pill": a stadium, its ends round
        //  as its half height, taller and wider than the old rounded box; mid grey at 100 is the old white at 18's light)
        // (...THE SHEEN TAKEN OFF AGAIN, 2026-11-19 -- "instead of adding what seems to be white brush... make it
        //  transparency": the clearer top above is the card's light now)
        (void)softSheen;
        // (NO OUTLINES -- user 2026-11-19: "remove the outlines from the ui panel": the rim, the inner rim and the lit top
        //  line are gone; the LED round the edge is the card's edge now -- see the card)
        d->PopClipRect();
    };
    const auto pillGlass = [softSheen](ImDrawList *d, ImVec2 a, ImVec2 b, float u, ImU32 fill) {
        const float h = b.y - a.y, r = 0.5f * h;
        d->PushClipRectFullScreen();
        for (int i = 0; i < 6; ++i) {   // (rings outside the edge only -- nothing under the glass; see `glass`)
            const float st = u * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
            d->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), r + g, 0, st + 0.5f);
        }   // (the card's, smaller -- outside the edge only)
        // (CLEARER TOWARD THE TOP, NOT A SHEEN -- user 2026-11-19: "make the pills at the top and bottom also transparent
        //  instead of the painted on white brush": the card's glass, yGlassBody, whole by 60% down; the soft sheen is off)
        yGlassBody(d, a, b, r, fill, h * 0.6f);
        (void)softSheen;
        // (NO THIN WHITE OUTLINES -- user 2026-11-19: "remove the thin white outlines on the pills": the bright rim and the
        //  faint inner one are gone, as the card's went; the LED is a pill's edge)
        d->PopClipRect();   // (the whole pill unclipped: lifted on hover it stands over its own window's edge)
    };
    constexpr float kCardRound = 2.6f;
    // THE LED (Gemini's glow -- see the card): a rounded outline [a, b] of radius r, walked by arc length, as a ribbon mesh
    // (three vertices a point: in, on, out along the normal -- nothing overlaps, soft by construction), a glow fading to
    // nothing either way and a thin bright core; Google blue, violet, pink, warm peach flowing round once every ~4 s,
    // breathing a little. `size` scales its widths (1 the card's, less a pill's), `phase` shifts its colours along
    // ...THE GLOW HALVED (user 2026-11-19: "reduce the glow in half"): 0.42 -> 0.21 at the edge
    const auto led = yLed;   // (THE LED, a file function now -- the T box wears it too: ForestApp::guiBody, yLed)
    // (colours: the swapchain is sRGB and ImGui's are written as they are, so a mid grey reads light -- the quiet tones
    //  are WHITE AT AN ALPHA, the dark fill is near black, and the gold is ui::kGold(), the panels' own)
    const ImU32 cGold = ImGui::GetColorU32(ui::kGold());
    const ImU32 cGoldDim = ImGui::GetColorU32(ImVec4(ui::kGold().x, ui::kGold().y, ui::kGold().z, 0.80f));
    const ImU32 cText = IM_COL32(255, 255, 255, 235), cQuiet = IM_COL32(255, 255, 255, 150), cFaint = IM_COL32(255, 255, 255, 34);
    const ImU32 cTrack = IM_COL32(255, 255, 255, 40), cCap = IM_COL32(255, 255, 255, 22);
    // THE CARD'S LOOK, pushed BEFORE each window and popped after it (a struct made first is destroyed last -- see
    // v2-settings-cards: ImGui reads these at Begin and they must outlive End)
    struct CardStyle {
        int nv = 0, nc = 0;
        CardStyle(float u) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, floorf(u * 2.6f)), ++nv;   // (kCardRound: the glass's own corners)
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(floorf(u * 1.4f), floorf(u * 1.2f))), ++nv;
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f), ++nv;
            // (PILLS -- user 2026-11-19: "make these boxes pill shaped. also for dlss and frame gen as well": ImGui
            //  clamps a frame's rounding to half its height, so this is a full pill whatever the size; the open list a
            //  rounded panel)
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, floorf(u * 8.0f)), ++nv;
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, floorf(u * 1.4f)), ++nv;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(floorf(u * 0.6f), floorf(u * 0.35f))), ++nv;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(floorf(u * 0.5f), 0.0f)), ++nv;
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)), ++nc;   // (the glass is drawn -- see `glass`)
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.006f, 0.007f, 0.010f, 0.96f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1.0f, 1.0f, 1.0f, 0.06f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(1.0f, 1.0f, 1.0f, 0.10f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(1.0f, 1.0f, 1.0f, 0.12f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 1.0f, 1.0f, 0.06f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 1.0f, 1.0f, 0.10f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(1.0f, 1.0f, 1.0f, 0.08f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(1.0f, 1.0f, 1.0f, 0.12f)), ++nc;
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(1.0f, 1.0f, 1.0f, 0.14f)), ++nc;
        }
        ~CardStyle() { ImGui::PopStyleColor(nc), ImGui::PopStyleVar(nv); }
    };
    static float kbW = 0.0f;           // (the keybinds card's width last frame -- the block is centred on both)
    static float kbH = 0.0f;           // (...and its height)
    static int yPage = 0;              // (the page: 0 settings, 1 teleport, 2 keybinds -- the tabs over the card set it)
    static int yShownPage = -1;        // (the page the card last showed, and the height it shows now -- its drop-down)
    static float yShownH = 0.0f;
    static float yCardMaxH2 = 0.0f;    // (the tallest the card has been -- the block is centred on it, so pages do not move it; "2": a fresh one, 2026-11-19 -- the old held the unscrolled commands list height and kept the panel high)
    static int yDrop = 0, yDropPick = -1;   // (the dropdown open: 0 none, 1 dlss, 2 frame gen -- its own, see comboRow)
    static float yDropOpen = 0.0f, yDropClose = -1.0f;
    // IN AND OUT, BOTH SMOOTH (user 2026-11-19: "when pressing y the first time... the ui smoothly slides out nicely but then
    // when pressed again. its instant... make it slide down and back up when pressing y"): it was drawn only while open, so
    // the close was a cut. Now drawn every frame with an OPEN AMOUNT easing toward [Y]'s state (~0.07 s): opening, the block
    // (tabs, card, Discord / Exit) slides DOWN into place and fades in; closing, it slides back UP and fades out, and only
    // then stops drawing -- the card left folded, so the next open drops down again
    static float yOpen = 0.0f;
    // V2_YDROP_TEST=1: a TEST of the dropdown -- the mouse driven through ImGui's own input queue: to the DLSS box and a
    // click, then to its third choice and a click (frames 200-330); the [Y] log lines tell what happened
    static float yTestBox[2] = {0.0f, 0.0f}, yTestItem[2] = {0.0f, 0.0f};
    if (const char *t = std::getenv("V2_YDROP_TEST"); t && *t == '1') {
        ImGuiIO &io = ImGui::GetIO();
        const int f = ImGui::GetFrameCount();
        if (f >= 200 && f < 250) io.AddMousePosEvent(yTestBox[0], yTestBox[1]);
        if (f == 205) io.AddMouseButtonEvent(0, true);
        if (f == 208) io.AddMouseButtonEvent(0, false);
        if (f >= 260 && f < 330) io.AddMousePosEvent(yTestItem[0], yTestItem[1]);
        if (f == 265) io.AddMouseButtonEvent(0, true);
        if (f == 268) io.AddMouseButtonEvent(0, false);
    }
    // (CLOSING, A SLIDE UP YOU SEE -- user 2026-11-19: "when the ui closes have it do the sliding up animation": it eased out
    //  in ~0.1 s, fading as fast as it moved, so it read as a cut. Closing now runs slower (0.11 s, was 0.07), travels twice
    //  as far up, and holds its colour while it rises -- it fades only over the last half of the way)
    yOpen += ((gCapPanelOpen ? 1.0f : 0.0f) - yOpen) * (1.0f - expf(-ImGui::GetIO().DeltaTime / (gCapPanelOpen ? 0.07f : 0.11f)));
    if (gCapPanelOpen && yOpen > 0.995f) yOpen = 1.0f;
    if (!gCapPanelOpen && yOpen < 0.01f) {
        yOpen = 0.0f;
        if (yShownH > 40.0f) yShownH = 40.0f;   // (folded: the next open drops down)
        yDrop = 0, yDropClose = -1.0f, yDropPick = -1;   // (and no list left open)
        return;
    }
    const float yEase = yOpen * yOpen * (3.0f - 2.0f * yOpen);
    // (the fade: every vertex a window drew since `v0`, its alpha scaled by the open amount -- text, pills, LEDs alike)
    const float yFade = gCapPanelOpen ? yEase : minf(1.0f, yEase * 2.0f);
    const auto fadeFrom = [yFade](ImDrawList *d, int v0) {
        if (yFade >= 0.999f) return;
        for (int i = v0; i < d->VtxBuffer.Size; ++i) {
            ImU32 &c = d->VtxBuffer[i].col;
            const uint32_t a = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * yFade + 0.5f);
            c = (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }
    };
    static int yPanelFrames = 0;
    ImVec2 yAt(0.0f, 0.0f), ySz(0.0f, 0.0f);
    // ---------------------------------------------------------------- THE SETTINGS CARD
    {
        styleV2 style(pGui, px3_, 1.0f, fbH);
        px3Font probe(yFont_ ? yFont_ : px3_);   // (the face's line height -- every size below is in it)
        const float u = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
        CardStyle look(u);
        Gui::Window cw(pGui, "settings##y", {0, 0}, {0, 0}, kBare);
        px3Font face(yFont_ ? yFont_ : px3_);   // (the Download button's face -- yFont_)
        ImGui::SetWindowFontScale(style.scale);
        // CENTRED ON THE SCREEN, ALWAYS (user 2026-11-19: "make sure the ui is centered in the screen" -- it was centred
        // for its first frames and then stayed where it was, so the 50% larger text left it off-centre): the two cards
        // as one block, by their widths and the taller one's height, every frame (it is no longer dragged)
        {
            (void)yPanelFrames;
            const ImVec2 sz = ImGui::GetWindowSize();
            // (the TABS stand over the card -- a row of pills tabH tall, tabGap above it: the block is both)
            const float tabH = floorf(u * 3.0f), tabGap = floorf(u * 0.7f);   // (round icon pills since 2026-11-20 -- the tabs window's; 2.4 -> 3.0, "the entire button needs to be 25 larger")
            const float footH = floorf(u * 1.9f), footGap = floorf(u * 0.7f);   // (...and Discord / Exit under it)
            // (BY THE TALLEST PAGE, NOT THIS ONE -- user 2026-11-19: "when going to the teleport section everything moves
            //  downwards. prevent htis": a shorter page re-centred the block lower; now its top stays where the tallest
            //  page put it, and only the card's bottom edge -- and Discord / Exit under it -- moves)
            yCardMaxH2 = maxf(yCardMaxH2, sz.y);
            const float blockW = sz.x, blockH = yCardMaxH2 + tabH + tabGap + footGap + footH;
            const float slide = -(1.0f - yEase) * u * (gCapPanelOpen ? 2.5f : 5.0f);   // (above its place when closed: it slides down to it, and up from it further)
            ImGui::SetWindowPos(ImVec2(floorf((fbW - blockW) * 0.5f), floorf((fbH - blockH) * 0.5f + slide) + tabH + tabGap));
        }
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const int cardV0 = dl->VtxBuffer.Size;   // (the fade -- fadeFrom)
        // A NEW PAGE DROPS DOWN (user 2026-11-19: "when clicking on a pill at the top... can you have the main panel have a
        // smooth drop down instead of instant"): the card folds up to its top and eases down to the new page's height over
        // ~0.1 s, the page revealed as it goes (its contents clipped to the glass shown); Discord and Exit ride its edge
        const ImVec2 cardAt = ImGui::GetWindowPos(), cardSz = ImGui::GetWindowSize();
        if (yShownPage != yPage) {
            if (yShownPage >= 0) yShownH = minf(yShownH, u * 4.0f);
            yShownPage = yPage;
        }
        if (yShownH <= 0.0f) yShownH = cardSz.y;
        yShownH += (cardSz.y - yShownH) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.10f));
        if (fabsf(cardSz.y - yShownH) < 0.5f) yShownH = cardSz.y;
        glass(dl, cardAt, ImVec2(cardAt.x + cardSz.x, cardAt.y + yShownH), floorf(u * kCardRound), u,
              ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.80f)));
        // THE LED ROUND THE CARD (user 2026-11-19: "can you make a colorful led go around the main panel. try to get
        // inspiration off of what gemini does for google"): Gemini's glow -- Google blue into violet, pink and a warm peach
        // and back -- flowing round the card's rounded edge (once every ~4 s) and breathing a little, as a bright core line
        // with two soft glows either side of it. The edge is walked by arc length (the four sides and the four corners'
        // arcs), the colour by where along it a piece is plus the time. It follows the drop-down's edge
        led(dl, cardAt, ImVec2(cardAt.x + cardSz.x, cardAt.y + yShownH), floorf(u * kCardRound), u, 1.0f, 0.0f);
        dl->PushClipRect(cardAt, ImVec2(cardAt.x + cardSz.x, cardAt.y + yShownH), true);   // (popped as the card ends)
        const float W = floorf(u * 24.0f), rh = floorf(u * 2.1f), labelW = floorf(W * 0.38f);
        const auto textW = [](const char *t) { return ImGui::CalcTextSize(t).x; };
        // (THE TABS ARE OVER THE CARD, NOT IN IT -- user 2026-11-19: "make the header section seperate from the rest of the
        //  panel.. settings, teleport, and keybind text should be in their own pills above the card": see the tabs window
        //  at the end of drawYPanel. The card starts at its first section)
        int &page = yPage;
        const auto section = [&](const char *t) {
            ImGui::Dummy(ImVec2(W, u * 0.9f));
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddText(p, cGoldDim, t);
            const float x0 = p.x + textW(t) + u * 0.7f;
            dl->AddLine(ImVec2(x0, p.y + u * 0.55f), ImVec2(p.x + W, p.y + u * 0.55f), cFaint, 1.0f);
            ImGui::Dummy(ImVec2(W, u * 1.3f));
        };
        const auto label = [&](const ImVec2 &p, const char *t, bool hot) {
            dl->AddText(ImVec2(p.x, p.y + 0.5f * (rh - u)), hot ? cText : cQuiet, t);
        };
        // A DROPDOWN ROW: its name, the box filling the right side
        // A DROPDOWN ROW: its name, its box (a pill with the choice in it) filling the right side -- and, open, ITS LIST BESIDE
        // THE CARD. (OUR OWN, NOT IMGUI'S COMBO -- user 2026-11-19, the third report: "your still not makeing the dlss panels
        // slide back up smoothly... fix it". ImGui's combo popup is opened and shut by ImGui itself; now the box is a button
        // of ours and the list a small window of ours, and its opening, its folding and its closing are all ours: it unrolls
        // over ~0.16 s, and a pick -- or a click on the box or anywhere else -- folds it back up over the same, the pick taking
        // when it has folded. The progress moves by capped frame steps, so a hitch only pauses it)
        const auto comboRow = [&](const char *id, const char *name, const std::vector<std::pair<uint32_t, std::string>> &items,
                                  uint32_t &cur) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const char *preview = "";
            for (const auto &it : items)
                if (it.first == cur) preview = it.second.c_str();
            const float fh = ImGui::GetFrameHeight();
            const int which = id[0] == 'd' ? 1 : 2;   // (1 dlss, 2 frame gen)
            bool changed = false;
            ImGui::PushID(id);
            const ImVec2 fa(p.x + labelW, floorf(p.y + 0.5f * (rh - fh))), fb(p.x + W, fa.y + fh);
            if (which == 1) yTestBox[0] = 0.5f * (fa.x + fb.x), yTestBox[1] = 0.5f * (fa.y + fb.y);   // (V2_YDROP_TEST)
            ImGui::SetCursorScreenPos(fa);
            const bool boxHit = ImGui::InvisibleButton("##box", ImVec2(fb.x - fa.x, fh));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##box"));   // (the hover sound)
            const bool hot = ImGui::IsItemHovered();
            {   // (lifted on hover as the top pills are -- yHoverLift; drawn there, clicked where it rests)
                const float dy = yHoverLift(ImGui::GetID("##lift"), hot, u);
                const ImVec2 da(fa.x, fa.y + dy), db(fb.x, fb.y + dy);
                dl->AddRectFilled(da, db, (hot || yDrop == which) ? IM_COL32(255, 255, 255, 30) : IM_COL32(255, 255, 255, 16), 0.5f * fh);
                dl->AddText(ImVec2(da.x + u * 0.6f, da.y + 0.5f * (fh - u)), hot ? IM_COL32(255, 255, 255, 255) : cText, preview);
            }
            const float step = minf(ImGui::GetIO().DeltaTime, 1.0f / 30.0f) / 0.16f;
            if (boxHit) {
                std::printf("v2: [Y] %s box clicked -- list %s\n", id, yDrop == which ? "folding" : "opening");
                std::fflush(stdout);
                if (yDrop == which) {
                    if (yDropClose < 0.0f) yDropClose = 0.0f, yDropPick = -1;
                } else {
                    yDrop = which, yDropOpen = 0.0f, yDropClose = -1.0f, yDropPick = -1;
                    yPanelSound(toolSfx_, opt_.soundDir, 2);
                }
            }
            if (yDrop == which) {
                yDropOpen = minf(1.0f, yDropOpen + step);
                float rev = yDropOpen;
                bool shut = false;
                if (yDropClose >= 0.0f) {
                    yDropClose = minf(1.0f, yDropClose + step);
                    rev = minf(rev, 1.0f - yDropClose);
                    shut = yDropClose >= 1.0f;
                }
                rev = rev * rev * (3.0f - 2.0f * rev);
                const float pw = W - labelW, ih = floorf(rh * 0.82f), gap = floorf(u * 0.35f);
                const float total = float(items.size()) * (ih + gap);
                const ImVec2 la(floorf(cardAt.x + cardSz.x + u * 0.9f), fa.y);
                // (its own window over the scene, so the clicks on it are its own)
                ImGui::SetNextWindowPos(la);
                ImGui::SetNextWindowSize(ImVec2(pw, total + u));
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                ImGui::Begin(which == 1 ? "##ydrop1" : "##ydrop2", nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
                ImDrawList *pd = ImGui::GetWindowDrawList();
                pd->PushClipRect(ImVec2(la.x - u, la.y - u), ImVec2(la.x + pw + u, la.y + total * rev + u * 0.5f), false);
                for (size_t k = 0; k < items.size(); ++k) {
                    const auto &it = items[k];
                    const float y = la.y + float(k) * (ih + gap) - (1.0f - rev) * u * 0.6f;
                    ImGui::SetCursorScreenPos(ImVec2(la.x, y));
                    ImGui::PushID(int(k));
                    const bool pick = ImGui::InvisibleButton("##it", ImVec2(pw, ih));
                    yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##it"));   // (the hover sound)
                    const bool ih2 = ImGui::IsItemHovered() && yDropClose < 0.0f;
                    ImGui::PopID();
                    const bool sel = it.first == cur;
                    if (pick) {   // (folds up, then takes -- a pick counts even if a fold had already begun)
                        yDropPick = int(k);
                        if (yDropClose < 0.0f) yDropClose = 0.0f;
                        yPanelSound(toolSfx_, opt_.soundDir, 3);
                        std::printf("v2: [Y] %s picked \"%s\"\n", id, it.second.c_str());
                        std::fflush(stdout);
                    }
                    const ImVec2 ia(la.x, y), ib(la.x + pw, y + ih);
                    if (which == 1 && k == 2) yTestItem[0] = 0.5f * (ia.x + ib.x), yTestItem[1] = 0.5f * (ia.y + ib.y);   // (V2_YDROP_TEST)
                    const float fade = rev;
                    // (THE TABS' GLASS -- user 2026-11-19: "apply this design to the dlss drop down pills and the frame gen drop
                    //  down pills": a soft shadow outside, the body clearer toward its top -- yGlassBody, as the tab pills)
                    for (int ring = 0; ring < 6; ++ring) {
                        const float st = u * 0.07f, g = st * (float(ring) + 0.5f), fk = 1.0f - float(ring) / 6.0f;
                        pd->AddRect(ImVec2(ia.x - g, ia.y - g), ImVec2(ib.x + g, ib.y + g), IM_COL32(0, 0, 0, int(34.0f * fk * fk * fade)), 0.5f * ih + g, 0, st + 0.5f);
                    }
                    yGlassBody(pd, ia, ib, 0.5f * ih, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, (ih2 ? 0.90f : 0.80f) * fade)), ih * 0.6f);
                    // (THE ONE IN USE: ONLY ITS LED -- user 2026-11-19: "remove the gold color on the text and remove the lighter
                    //  grey on the pill... just have the led go around it": no lighter fill for it, its text white as the rest's;
                    //  the hover's own light stays)
                    if (ih2) pd->AddRectFilled(ia, ib, IM_COL32(255, 255, 255, int(22.0f * fade)), 0.5f * ih);
                    // (NO OUTLINES -- user 2026-11-19: "remove the outline one the dlss and frame gen pill boxes... and have the led
                    //  go around which ever one is selected": the thin white rim is gone from every option; the one in use wears
                    //  the card's LED, faded with the list and only once its pill has slid into view)
                    if (sel && ib.y <= la.y + total * rev + 1.0f) {
                        const int v0 = pd->VtxBuffer.Size;
                        led(pd, ia, ib, 0.5f * ih, u, 1.0f, 0.0f);
                        if (fade < 0.999f)
                            for (int vi = v0; vi < pd->VtxBuffer.Size; ++vi) {
                                ImU32 &c = pd->VtxBuffer[vi].col;
                                const uint32_t al = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * fade + 0.5f);
                                c = (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
                            }
                    }
                    pd->AddText(ImVec2(ia.x + u * 0.9f, y + 0.5f * (ih - u)),
                                IM_COL32(255, 255, 255, int((ih2 || sel ? 245.0f : 200.0f) * fade)),
                                it.second.c_str());
                }
                pd->PopClipRect();
                // (WITH ITS OWN ITEM ACTIVE TOO -- user 2026-11-19: "when selecting a new settings under dlss and frame gen...
                //  it doesnt let me select it": the option pressed becomes ImGui's active item, and a plain IsWindowHovered()
                //  is false while an item is active -- the press read as a click elsewhere, folded the list with no pick,
                //  and the release's pick was then refused)
                const bool listHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                ImGui::End();
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
                // (a click anywhere else folds it away too)
                if (ImGui::IsMouseClicked(0) && !listHovered && !hot && yDropClose < 0.0f) {
                    yDropClose = 0.0f, yDropPick = -1;
                    std::printf("v2: [Y] %s list -- a click off it, folding\n", id);
                    std::fflush(stdout);
                }
                if (shut) {   // (folded up: the pick takes, and it is shut)
                    if (yDropPick >= 0 && yDropPick < int(items.size())) cur = items[size_t(yDropPick)].first, changed = true;
                    std::printf("v2: [Y] %s list folded -- %s\n", id, changed ? items[size_t(yDropPick)].second.c_str() : "no pick");
                    std::fflush(stdout);
                    yDrop = 0, yDropClose = -1.0f, yDropPick = -1;
                }
            }
            ImGui::PopID();
            label(p, name, hot);
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
            ImGui::Dummy(ImVec2(W, 0.0f));
            return changed;
        };
        // A SLIDER ROW: its name, the thin track with the gold up to the knob, the value at the right end
        bool save = false;
        // (`mid`: the value at the track's MIDDLE -- the left half runs lo..mid, the right half mid..hi; unset, the middle
        //  of lo..hi. user 2026-11-19: "make 120 the max fov... and make 90 in the center of the slider" -- fov 10..90..120)
        const auto sliderRow = [&](const char *id, const char *name, float &v, float lo, float hi, const char *vfmt,
                                   float mid = -1.0e30f) {
            if (mid < -1.0e29f) mid = 0.5f * (lo + hi);
            const auto valueAt = [&](float t) { return t <= 0.5f ? lo + (mid - lo) * (t * 2.0f) : mid + (hi - mid) * ((t - 0.5f) * 2.0f); };
            const auto tOf = [&](float x) {
                return x <= mid ? 0.5f * clampf((x - lo) / maxf(1e-6f, mid - lo), 0.0f, 1.0f)
                                : 0.5f + 0.5f * clampf((x - mid) / maxf(1e-6f, hi - mid), 0.0f, 1.0f);
            };
            const ImVec2 p = ImGui::GetCursorScreenPos();
            // (the value's text first -- its column as wide as it needs; "@time12" is a time of day, 12-hour, no seconds --
            //  user 2026-11-19: "remove military time... make it normal time" / "remove the clock section and put the tiem to
            //  the right of the slider in time of day.. remove the seconds")
            char vb[32];
            if (vfmt[0] == '@') {
                const int mins = int(v * 60.0f + 0.5f) % (24 * 60), hh = mins / 60, mm = mins % 60;
                std::snprintf(vb, sizeof vb, "%d:%02d %s", hh % 12 == 0 ? 12 : hh % 12, mm, hh < 12 ? "am" : "pm");
            } else {
                std::snprintf(vb, sizeof vb, vfmt, double(v));
            }
            const float valW = maxf(floorf(u * 3.4f), floorf(textW(vb) + u * 0.4f));
            const float tx0 = p.x + labelW, tx1 = p.x + W - valW - u * 0.4f;
            ImGui::PushID(id);
            ImGui::InvisibleButton("##s", ImVec2(W, rh));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##s"));   // (the hover sound)
            const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), grabbed = ImGui::IsItemActivated();
            if (ImGui::IsItemDeactivated()) save = true;
            // THE KNOB GROWS SMOOTHLY (user 2026-11-19: "make the knobs expand more smoothly when the cursor hovers..
            // instead of instant"): eased toward hovered / not over ~0.08 s, kept in the window's own storage by this row's id
            float &grow = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##grow"), 0.0f);
            grow += (((hov || act) ? 1.0f : 0.0f) - grow) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.08f));
            ImGui::PopID();
            bool changed = false;
            // THE TIME OF DAY IS HEAVIER (user 2026-12-07: "can you make the time of day slider heavier. less sensitive"):
            // the knob does not jump to the mouse -- it is dragged from where it was grabbed, a third as fast (the track's
            // width = 8 hours, not 24); the other rows as they were
            float &grabX = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID((std::string(id) + "##grabx").c_str()), 0.0f);
            float &grabT = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID((std::string(id) + "##grabt").c_str()), 0.0f);
            if (grabbed) grabX = ImGui::GetIO().MousePos.x, grabT = tOf(v);
            if (act) {
                float t = vfmt[0] == '@' ? clampf(grabT + (ImGui::GetIO().MousePos.x - grabX) / maxf(1.0f, tx1 - tx0) / 3.0f, 0.0f, 1.0f)
                                         : clampf((ImGui::GetIO().MousePos.x - tx0) / maxf(1.0f, tx1 - tx0), 0.0f, 1.0f);
                // A SNAP TO THE MIDDLE (user 2026-11-19: "add a snap to the middle of the sliders"): dragged within 4% of
                // the track's middle, the knob catches there -- the slider's middle value exactly (not the time's: noon
                // would catch it on its slow way past)
                if (vfmt[0] != '@' && fabsf(t - 0.5f) < 0.04f) t = 0.5f;
                const float nv = valueAt(t);
                if (nv != v) v = nv, changed = true;
            }
            const float cy = floorf(p.y + rh * 0.5f), th = maxf(3.0f, floorf(u * 0.26f));   // (thicker -- was 0.16)
            const float t = tOf(v), kx = tx0 + t * (tx1 - tx0);
            label(p, name, hov || act);
            dl->AddRectFilled(ImVec2(tx0, cy - th), ImVec2(tx1, cy + th), cTrack, th);
            // (the middle's notch: a faint tick over and under the track, where the snap catches)
            {
                const float mx = floorf(0.5f * (tx0 + tx1)) + 0.5f;
                dl->AddLine(ImVec2(mx, cy - th - u * 0.30f), ImVec2(mx, cy + th + u * 0.30f), IM_COL32(255, 255, 255, 60), 1.0f);
            }
            // THE GOLD AS A GRADIENT (user 2026-11-19: "make the gold sliders have a gradeint on them"): the website's golds,
            // deep amber at the track's start to the light gold (#fbe3a1, the Download button's top) at its far end -- the
            // fill shows as much of it as it covers. A gradient box cannot round its ends: the start is a cap of its own
            {
                // (THE LED'S COLOURS, NOT GOLD -- user 2026-11-19: "make the sliders match the theme of the leds instead of
                //  gold": Google blue at the track's start through violet and pink to the warm peach at its end, in three
                //  runs; the fill shows as much of it as it covers. Each run a box of TWO colours left to right -- no
                //  diagonal crease, its corners agree top and bottom)
                // (...AND CYCLING -- user 2026-11-19: "make the sliders cycle through the colors": the LED's loop of colours
                //  -- blue, violet, pink, peach and round to blue -- flowing along the track at the LED's own pace, three
                //  quarters of the loop across a full track; twelve short runs so the colours stay true as they shift)
                // (...THE LED'S VIVID HUES -- user 2026-11-19: "did you make the leds on the sliders brighter as well? if not make it so")
                static const int kRun[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
                const float cyc = float(ImGui::GetTime()) * 0.25f;
                // (...AS THE RING AROUND THE PANEL PAINTS THEM -- user 2026-12-12: "can you make the led sliders match the leds
                //  going around the panel?": yLedBitclient's stops SMOOTHSTEPPED between and LIFTED a quarter toward white,
                //  flowing the ring's way (+cyc; this ran -cyc) -- it was a straight blend of the vivid hues)
                const auto runCol = [&](float f) {
                    f = clampf(f, 0.0f, 1.0f) * 0.75f + cyc;
                    f = (f - floorf(f)) * 4.0f;
                    const int k = std::min(3, int(f));
                    float m = f - float(k);
                    m = m * m * (3.0f - 2.0f * m);
                    const bool red = yTestUi();   // (test.bat: red, unlifted -- see yTestUi)
                    const int (*rs)[3] = red ? kRedRun : kRun;
                    const float lf = red ? 0.0f : 0.25f;
                    const ImVec4 c0 = ui::rgb(rs[k][0], rs[k][1], rs[k][2]), c1 = ui::rgb(rs[k + 1][0], rs[k + 1][1], rs[k + 1][2]);
                    const float r = c0.x + (c1.x - c0.x) * m, g = c0.y + (c1.y - c0.y) * m, b = c0.z + (c1.z - c0.z) * m;
                    return ImGui::GetColorU32(ImVec4(r + (1.0f - r) * lf, g + (1.0f - g) * lf, b + (1.0f - b) * lf, 1.0f));
                };
                const float xs = tx0 + th, span = maxf(1.0f, tx1 - tx0);
                ySliderGlow(dl, tx0, span, kx, cy, th, u, cyc);   // (the ring's halo round it, under the fill -- see there)
                dl->AddCircleFilled(ImVec2(xs, cy), th, runCol(0.0f), 16);
                constexpr int kRuns = 12;
                for (int k = 0; k < kRuns && kx > xs; ++k) {
                    const float f0 = float(k) / float(kRuns), f1 = float(k + 1) / float(kRuns);
                    const float xa = maxf(xs, tx0 + f0 * span), xb = minf(kx, tx0 + f1 * span);
                    if (xb <= xa) continue;
                    const ImU32 ca = runCol((xa - tx0) / span), cb = runCol((xb - tx0) / span);
                    dl->AddRectFilledMultiColor(ImVec2(xa, cy - th), ImVec2(xb, cy + th), ca, cb, cb, ca);
                }
            }
            const float ge = grow * grow * (3.0f - 2.0f * grow);
            const float r = u * (0.58f + 0.10f * ge);   // (0.58 at rest, 0.68 hovered, eased -- no gold ring round it)
            yKnob(dl, ImVec2(kx, cy), r, 32);   // (white to light grey, top to bottom)
            if (vfmt[0] == '@') {   // (re-read: it may have just moved)
                const int mins = int(v * 60.0f + 0.5f) % (24 * 60), hh = mins / 60, mm = mins % 60;
                std::snprintf(vb, sizeof vb, "%d:%02d %s", hh % 12 == 0 ? 12 : hh % 12, mm, hh < 12 ? "am" : "pm");
            } else {
                std::snprintf(vb, sizeof vb, vfmt, double(v));
            }
            dl->AddText(ImVec2(p.x + W - textW(vb), p.y + 0.5f * (rh - u)), act ? cGold : cText, vb);
            return changed;
        };
        // A SWITCH: a pill, gold with the knob right when on
        const auto switchAt = [&](const char *id, const ImVec2 &at, bool &v) {
            const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
            ImGui::SetCursorScreenPos(at);
            ImGui::PushID(id);
            const bool hit = ImGui::InvisibleButton("##t", ImVec2(pw, ph));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##t"));   // (the hover sound)
            const bool hov = ImGui::IsItemHovered();
            const float liftY = yHoverLift(ImGui::GetID("##lift"), hov, u);   // (the top pills' hover -- yHoverLift)
            ImGui::PopID();
            if (hit) v = !v, yPanelSound(toolSfx_, opt_.soundDir, v ? 3 : 1);
            // SMOOTH, NOT INSTANT (user 2026-11-19: "make the coordinates toggle smooth instead of instant"): the knob slides
            // and the pill fades to gold over ~0.12 s, eased -- its state in the window's storage by this switch's id
            float &k = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID(id), v ? 1.0f : 0.0f);
            k += ((v ? 1.0f : 0.0f) - k) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.06f));
            const float e = k * k * (3.0f - 2.0f * k);
            // (LIME GREEN ON, RED OFF -- user 2026-11-19: "make the coordinates a lime green when on and a red when off": the
            //  frame-rate readout's own two, #81e56b and #ff4040, eased between as the knob slides)
            ImVec4 off = ui::rgb(255, 64, 64), on = ui::rgb(129, 229, 107);
            if (hov) off.w = on.w = 1.0f; else off.w = on.w = 0.88f;
            const ImVec4 c(off.x + (on.x - off.x) * e, off.y + (on.y - off.y) * e, off.z + (on.z - off.z) * e, off.w + (on.w - off.w) * e);
            const ImVec2 sa(at.x, at.y + liftY);   // (drawn lifted; clicked where it rests)
            const float r = ph * 0.5f - maxf(2.0f, u * 0.14f);
            const float x0 = sa.x + ph * 0.5f, x1 = sa.x + pw - ph * 0.5f;
            if (yTestUi()) {
                // (TEST.BAT: THE SLIDERS' LOOK -- user 2026-12-14: "make the toggle buttons have the same effect as the
                //  sliders": the sliders' pale track, and ON the red flowing LED fill + its halo, grown with the knob)
                const float kxs = x0 + (x1 - x0) * e, cyy = sa.y + ph * 0.5f;
                dl->AddRectFilled(sa, ImVec2(sa.x + pw, sa.y + ph), IM_COL32(255, 255, 255, 40), ph * 0.5f);
                if (e > 0.01f) {
                    ySliderGlow(dl, sa.x, pw, kxs, cyy, ph * 0.5f, u, float(ImGui::GetTime()) * 0.25f);
                    yLedFill(dl, sa, ImVec2(kxs + ph * 0.5f, sa.y + ph), 0.0f, c.w * minf(1.0f, e * 1.5f));
                }
            } else
                dl->AddRectFilled(sa, ImVec2(sa.x + pw, sa.y + ph), ImGui::GetColorU32(c), ph * 0.5f);
            yKnob(dl, ImVec2(x0 + (x1 - x0) * e, sa.y + ph * 0.5f), r, 20);   // (the sliders' gradient)
            return hit;
        };
        // A CHIP BUTTON: a small rounded label
        const auto chipAt = [&](const char *id, const ImVec2 &at, const char *t) {
            const float cwid = textW(t) + u * 1.2f, ch = floorf(u * 1.25f);
            ImGui::SetCursorScreenPos(at);
            ImGui::PushID(id);
            const bool hit = ImGui::InvisibleButton("##b", ImVec2(cwid, ch));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##b"));   // (the hover sound)
            const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
            const float liftY = yHoverLift(ImGui::GetID("##lift"), hov && !act, u);   // (the top pills' hover -- yHoverLift)
            ImGui::PopID();
            const ImVec2 ca(at.x, at.y + liftY);   // (drawn lifted; clicked where it rests)
            dl->AddRectFilled(ca, ImVec2(ca.x + cwid, ca.y + ch), act ? IM_COL32(255, 255, 255, 50) : hov ? IM_COL32(255, 255, 255, 34) : cCap, ch * 0.5f);
            {   // (centred -- its tracking after the last letter not counted: see trailOf)
                const ImFont *f = ImGui::GetFont();
                const float trail = f && f->ConfigData ? f->ConfigData->GlyphExtraSpacing.x * (ImGui::GetFontSize() / maxf(1.0f, f->FontSize)) : 0.0f;
                dl->AddText(ImVec2(ca.x + 0.5f * (cwid - (textW(t) - trail)), ca.y + 0.5f * (ch - u)), hov ? cGold : cText, t);
            }
            return hit;
        };

        // -- DISPLAY: the DLSS mode and frame generation (as dlssModeRow / frameGenRow did it)
        if (page == 0) {
        section("display");
        {
            std::vector<std::pair<uint32_t, std::string>> q = {{uint32_t(DlssQuality::UltraPerformance), "Ultra Performance"},
                                                               {uint32_t(DlssQuality::Performance), "Performance"},
                                                               {uint32_t(DlssQuality::Balanced), "Balanced"},
                                                               {uint32_t(DlssQuality::Quality), "Quality"},
                                                               {uint32_t(DlssQuality::Dlaa), "DLAA"}};
            uint32_t mode = uint32_t(opt_.dlssQuality);
            if (comboRow("dlss", "dlss", q, mode)) {
                opt_.dlssQuality = DlssQuality(mode);
                std::printf("v2: [Y] dlss set -- mode %u\n", unsigned(mode));
                std::fflush(stdout);
                opt_.dlssQualityPicked = true;   // saved from now on -- see Options::dlssQualityPicked
                tracer_.setQuality(opt_.dlssQuality);
                // (SAVED NOW -- user 2026-11-20: "make sure that when a player edits anything in the settings... that the
                //  game remembers the settings when they come back": the pick was marked but never written, and nothing
                //  saves on the way out, so it was gone the next launch)
                saveSettings();
            }
            // (EVERY MULTIPLIER LISTED -- user 2026-11-19: "on frame gen... list all the multiplyers... 2x, 3x, 4x, 5x, 6x".
            //  The list had hidden the steps past what the card can do (user 2026-10-20); now all five show, and a pick past
            //  the card's own most is still clamped to it by Streamline::setFrameGeneration)
            std::vector<std::pair<uint32_t, std::string>> g = {{uint32_t(FrameGen::Off), "off"}};
            for (FrameGen f : {FrameGen::On2x, FrameGen::On3x, FrameGen::On4x, FrameGen::On5x, FrameGen::On6x})
                g.push_back({uint32_t(f), std::string(frameGenName(f))});
            uint32_t fgm = uint32_t(opt_.frameGen);
            if (comboRow("fg", "frame gen", g, fgm)) {
                opt_.frameGen = FrameGen(fgm);
                std::printf("v2: [Y] frame gen set -- %s\n", frameGenName(opt_.frameGen));
                std::fflush(stdout);
                opt_.frameGenPicked = opt_.frameGenGiven = true;   // saved, and the per-card raise at load leaves it alone
                saveSettings();   // (written now -- as the DLSS pick above)
            }
        }
        // THE FRAME RATE ON AND OFF (user 2026-11-19: "have a toggle for the fps in the settings... it should toggle the fps
        // as well as the latency text"): opt_.showFps -- the corner's frame rate and the latency under it -- saved ("fps")
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            label(p, "fps", false);
            const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
            if (switchAt("fps", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), opt_.showFps)) saveSettings();
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
            ImGui::Dummy(ImVec2(W, 0.0f));
        }
        // FULLSCREEN ON AND OFF (user 2026-11-24: "add a fullscreen toggle to the settings menu"): the whole monitor, no
        // frame (applyFullscreen -- the old 3D Esc room's switch, here now), at once and saved ("fullscreen") for the next
        // launch
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            label(p, "fullscreen", false);
            const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
            if (switchAt("fullscreen", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), opt_.fullscreen)) {
                applyFullscreen(opt_.fullscreen);
                saveSettings();
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
            ImGui::Dummy(ImVec2(W, 0.0f));
        }
        frameWarpRow(label, switchAt, u, W, rh, opt_.playerBuild);   // (REFLEX 2 on and off -- test.bat's dev test, see frameWarpRow)
        // -- CONTROLS (the old 3D Esc room's rows -- app_room.cpp -- on their ranges)
        section("controls");
        sliderRow("sens", "sensitivity", opt_.sensitivity, 0.02f, 0.154f, "%.3f");
        if (sliderRow("fov", "field of view", fov_, 10.0f, 120.0f, "%.0f", 90.0f)) invalidate();   // (90 in the middle, 120 the most)
        // -- AUDIO (each re-levelled as it moves)
        section("audio");
        if (sliderRow("master", "master", opt_.volume, 0.0f, 2.0f * defaults::kVolume, "%.2f")) applyVolumes();
        if (sliderRow("amb", "ambient", opt_.ambience, 0.0f, maxf(0.05f, defaults::kAmbience * 2.0f), "%.2f")) applyVolumes();
        if (sliderRow("sfx", "effects", opt_.sfx, 0.0f, 2.0f * defaults::kSfx, "%.2f")) applyVolumes();
        if (sliderRow("feet", "footsteps", opt_.footsteps, 0.0f, maxf(0.05f, defaults::kFootsteps * 2.0f), "%.2f")) applyVolumes();
        // -- WORLD: a developer's (the players' [Y] has no developer tooling -- user 2026-10-21): the day's clock to the
        //    second and its slider; the coordinates on and off, with a copy of "x y z" for /tp (user 2026-11-18)
        if (!opt_.playerBuild) {
            section("world");
            float hours = clock_.tday * 24.0f;
            // (NO CLOCK ROW -- user 2026-11-19: "remove the clock section and put the tiem to the right of the slider in time of
            //  day.. remove the seconds": the slider's own value is the time, 12-hour -- "@time12")
            if (sliderRow("time", "time of day", hours, 0.0f, 24.0f, "@time12")) {
                const float was = clock_.tday;
                clock_.tday = clampf(hours / 24.0f, 0.0f, 0.99999f);
                // THE CLOUDS MOVE WITH THE SKY (user 2026-12-07: "when I move the time of day slider, I want you to move the
                // clouds with the sky"): the wind clock carried on by the time the slider skipped, in the day's own seconds
                // (DAY_SECONDS a day -- an hour ~50 s of wind, ~450 m of drift); slid back, the clouds go back
                clouds_.advance((clock_.tday - was) * DAY_SECONDS);
                invalidate();
            }
            // FREEZE TIME (user 2026-11-29: "have a button in settings that allows the player to freeze time" -- "I guess under
            // the time of day slider"): the day clock's own pause (DayNight::paused -- vr.bat's still light) -- the sun, the
            // shadows and the clouds hold where they are; the slider above still sets the hour while it is frozen
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                label(p, "freeze time", false);
                const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
                if (switchAt("freezetime", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), clock_.paused)) {
                    std::printf("v2: time %s (settings)\n", clock_.paused ? "frozen" : "running again");
                    std::fflush(stdout);
                    saveSettings();   // (kept -- "freeze_time", 2026-12-01)
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
                ImGui::Dummy(ImVec2(W, 0.0f));
            }
            // THE MINIMAP ON AND OFF (user 2026-11-19: "I also want you to add a minimap toggle to the settings"): minimapOn_,
            // as M toggles it -- a developer's (the minimap is not in the players' build)
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                label(p, "minimap", false);
                const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
                if (switchAt("minimap", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), minimapOn_)) saveSettings();   // (kept -- "minimap", 2026-11-20)
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
                ImGui::Dummy(ImVec2(W, 0.0f));
            }
            // THE SNOW ON AND OFF (user 2026-11-20: "can you add a snow toggle in the settings" -> "wheres the snow button?" --
            // the first went into the old ImGui settings window, not shown any more): snowOn_, [\]'s falling snow that lies;
            // turned on, its fall and its lay start over as the key's do
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                label(p, "snow", false);
                const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
                if (switchAt("snow", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), snowOn_)) {
                    if (snowOn_) snowFallClock_ = snowLayClock_ = 0.0f;
                    std::printf("v2: snow %s (settings)\n", snowOn_ ? "falling" : "off");
                    std::fflush(stdout);
                    saveSettings();   // (kept -- "snow", 2026-12-01)
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
                ImGui::Dummy(ImVec2(W, 0.0f));
            }
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                label(p, "coordinates", false);
                const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
                if (switchAt("coords", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), showCoords_)) saveSettings();   // (kept at once, 2026-11-20)
                const float chW = textW("copy") + u * 1.2f;
                if (chipAt("copy", ImVec2(p.x + W - pw - u * 0.6f - chW, p.y + 0.5f * (rh - ph)), "copy")) {
                    yPanelSound(toolSfx_, opt_.soundDir, 3);
                    const std::string where = fmt("%.0f %.0f %.0f", pos_.x, pos_.y, pos_.z);
                    ImGui::SetClipboardText(where.c_str());
                    std::printf("v2: coordinates copied -- %s\n", where.c_str());
                    std::fflush(stdout);
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
                ImGui::Dummy(ImVec2(W, 0.0f));
            }
            // THE CLOUD TOGGLE (user 2026-12-07: "put the cloud toggle on the main settings menu" / "under world" / "below
            // coords"): the same switch as [L]'s WORLD page "blocky clouds" and [J] -- tracer_.blockyClouds, live (the tracer
            // reads it each frame), saved with it
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                label(p, "clouds", false);   // (was "blocky clouds" -- user 2026-12-07: "in settings, instead of saying blocky clouds, just say clouds")
                const float pw = floorf(u * 2.3f), ph = floorf(u * 1.25f);
                if (switchAt("blockyclouds", ImVec2(p.x + W - pw, p.y + 0.5f * (rh - ph)), tracer_.blockyClouds)) {
                    opt_.blockyClouds = tracer_.blockyClouds;
                    std::printf("v2: clouds %s (settings)\n", tracer_.blockyClouds ? "blocky" : "cumulus");
                    std::fflush(stdout);
                    saveSettings();
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rh));
                ImGui::Dummy(ImVec2(W, 0.0f));
            }
        }
        } else if (page == 1) {
            // THE TELEPORT PAGE (user 2026-11-20, in ui.bat: "add the teleport pill at the top... list all the teleports, like
            // north cascades... rockies, and smokies"): the --places maps (biomeMenuItems), one row each like the keybinds' --
            // the name on the left, "here" in gold on the right of the one you are on; a click on another goes there
            // (respawnToBiome -> switchPlace: saved and relaunched on that map) and the panel shuts
            section("teleport");
            const std::vector<BiomeItem> items = biomeMenuItems();
            const float rowH = floorf(u * 1.75f);
            int pick = -1;
            for (size_t i = 0; i < items.size(); ++i) {
                const BiomeItem &it = items[i];
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushID(int(i) + 3000);
                const bool hit = ImGui::InvisibleButton("##tp", ImVec2(W, rowH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##tp"));   // (the hover sound)
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hit && !it.here) pick = int(i);
                if (hov && !it.here)
                    dl->AddRectFilled(ImVec2(p.x - u * 0.5f, p.y + u * 0.08f), ImVec2(p.x + W + u * 0.5f, p.y + rowH - u * 0.08f),
                                      IM_COL32(255, 255, 255, 14), 0.5f * rowH);
                dl->AddText(ImVec2(p.x, p.y + 0.5f * (rowH - u)), hov || it.here ? cText : cQuiet, it.name.c_str());
                if (it.here) dl->AddText(ImVec2(p.x + W - textW("here"), p.y + 0.5f * (rowH - u)), cGold, "here");
            }
            if (items.empty()) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(W, rowH));
                dl->AddText(ImVec2(p.x, p.y + 0.5f * (rowH - u)), cQuiet, "no places");
            }
            if (pick >= 0) {
                yPanelSound(toolSfx_, opt_.soundDir, 2);
                setCapPanelOpen(false);
                respawnToBiome(items[size_t(pick)].key);
            }
        } else if (page == 3) {
            // THE CREDITS PAGE (user 2026-11-20: "can you add a credits section in the UI. add me as blake - creator,
            // neutron - developer, mizohi - artist"): one row each, the name on the left, the role in gold on the right --
            // the keybinds' rows. (No tab reaches it since the same day: "remove the credits sections for now")
            section("credits");
            const char *const kCredits[][2] = {{"blake", "creator"}, {"neutron", "developer"}, {"mizohi", "artist"}};
            const float rowH = floorf(u * 1.75f);
            for (const auto &c : kCredits) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(W, rowH));
                dl->AddText(ImVec2(p.x, p.y + 0.5f * (rowH - u)), cText, c[0]);
                dl->AddText(ImVec2(p.x + W - textW(c[1]), p.y + 0.5f * (rowH - u)), cGold, c[1]);
            }
        } else {
            // THE KEYBINDS PAGE (its own card until the same day): the game's key table (kKeyList), a developer's keys only
            // in a developer's build; CLICK A KEY TO CHANGE IT (user 2026-11-19: "let me click the keybinds to change it")
            // -- its cap gold and "press a key" pulsing until the next key (onKeyEvent -> rebind: a key another action had
            // swaps over, a reserved one is refused, Esc gives up), the binds saved when the wait ends; a fixed line says
            // it cannot be changed, a second click lets a waiting line go
            section("keybinds");
            struct Bind { std::string key, act; int a; };
            std::vector<Bind> binds;
            for (const KeyLine &l : kKeyList) {
                if (opt_.playerBuild && (l.dev || l.devBuild)) continue;
                if (l.act == kBindArcade) continue;   // ("remove the arcade from the keybinds list", 2026-11-19 -- the key still works)
                if (l.act == kBindInventory) continue;   // (user 2026-11-29: "remove inventory from the keybinds list" -- E is the crafting bench)
                const std::string key = l.fixedKey ? std::string(l.fixedKey)
                                        : rebindAct_ == l.act ? std::string("press a key") : keyName(bindKey(l.act));
                binds.push_back({key, std::string(l.action), l.fixedKey ? -1 : l.act});
            }
            float keyW = textW("press a key");
            for (const Bind &b : binds) keyW = maxf(keyW, textW(b.key.c_str()));
            const float capPad = u * 0.5f, rowH = floorf(u * 1.75f), capW = keyW + 2.0f * capPad;
            for (size_t i = 0; i < binds.size(); ++i) {
                const Bind &b = binds[i];
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushID(int(i) + 2000);
                const bool hit = ImGui::InvisibleButton("##k", ImVec2(W, rowH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##k"));   // (the hover sound)
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hit) {
                    if (b.a >= 0) rebindAct_ = rebindAct_ == b.a ? -1 : b.a, yPanelSound(toolSfx_, opt_.soundDir, 2);
                    else {
                        rebindAct_ = -1;
                        parrotNote_ = "that key can't be changed";
                        parrotNoteAtMs_ = simMs_;
                    }
                }
                const bool waiting = b.a >= 0 && rebindAct_ == b.a;
                const float ch = floorf(u * 1.3f), y0 = p.y + 0.5f * (rowH - ch);
                if (hov && !waiting)
                    dl->AddRectFilled(ImVec2(p.x - u * 0.5f, p.y + u * 0.08f), ImVec2(p.x + W + u * 0.5f, p.y + rowH - u * 0.08f),
                                      IM_COL32(255, 255, 255, 14), 0.5f * rowH);
                // (THE ACTION ON THE LEFT, ITS KEY ON THE RIGHT -- user 2026-11-19: "can you swap the keybinds layout... the
                //  keybinds should be on the right... and the action on the left": the cap stands at the row's right end)
                const float kx0 = p.x + W - capW;
                // (NO PILL ROUND THE KEY -- user 2026-11-19: "remove the pill around the keybinds": the gold word alone;
                //  waiting for a key it pulses instead of filling a gold pill)
                const ImVec4 gk = ui::kGold();
                const float pulse = waiting ? 0.55f + 0.45f * sinf(float(ImGui::GetTime()) * 5.0f) : 1.0f;
                dl->AddText(ImVec2(kx0 + 0.5f * (capW - textW(b.key.c_str())), y0 + 0.5f * (ch - u)),
                            waiting ? ImGui::GetColorU32(ImVec4(gk.x, gk.y, gk.z, pulse)) : cGold, b.key.c_str());
                dl->AddText(ImVec2(p.x, p.y + 0.5f * (rowH - u)), hov || waiting ? cText : cQuiet, b.act.c_str());
            }
        }
        // (the wait for a key ended -- a key taken or Esc -- since last frame: the binds kept)
        {
            int &waitWas = *ImGui::GetStateStorage()->GetIntRef(ImGui::GetID("##rebindWas"), -1);
            if (waitWas >= 0 && rebindAct_ < 0) saveSettings(), yPanelSound(toolSfx_, opt_.soundDir, 3);
            waitWas = rebindAct_;
        }
        if (save) saveSettings();   // (a slider let go: kept)
        dl->PopClipRect();   // (the drop-down's -- pushed with the glass)
        fadeFrom(dl, cardV0);
        yAt = ImGui::GetWindowPos();
        ySz = ImVec2(ImGui::GetWindowSize().x, yShownH);   // (the footer rides the shown edge)
    }
    // (THE KEYBINDS CARD is gone -- a page of the one card since 2026-11-19, "make keybinds a page with settings and teleport": nothing beside it, so the block is the card alone)
    kbW = 0.0f, kbH = 0.0f;
    if (gCapPanelOpen && yDrop == 0 && ImGui::IsMouseClicked(0) &&
        !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsAnyItemHovered())
    {
        setCapPanelOpen(false);   // (clicked off it: back into the game -- see above)
        // (...AND THAT CLICK IS NOT A SWING -- user 2026-12-02: "fix the esc ui from letting the player hit when clicking
        //  outiside of it": the button is still down as the panel goes; app_capture re-arms on its release)
        swingArmed_ = false;
    }
    // ---------------------------------------------------------------- THE TABS: SETTINGS, TELEPORT, KEYBINDS
    // Their own pills in a row over the card, centred on it (user 2026-11-19: "settings, teleport, and keybind text should
    // be in their own pills above the card"): each a pill of the card's dark glass, the page shown filled gold with dark
    // text, the others lighter on hover. A window of its own with no fill, so only the pills show
    {
        styleV2 style(pGui, px3_, 1.0f, fbH);
        px3Font probe(yFont_ ? yFont_ : px3_);
        const float u = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
        // THE WORDS AGAIN, NOT THE ICONS (user 2026-11-20: "remove the teleport tab from the ui... and bring back the text...
        // but keep the current symbols in code for later possibly"): kIconTabs true brings the round Lucide pills back
        constexpr bool kIconTabs = false;
        const float tabH = floorf(u * (kIconTabs ? 3.0f : 1.9f)), tabGap = floorf(u * 0.7f), gap = floorf(u * (kIconTabs ? 0.7f : 0.6f));   // (ROUND: tabH across too -- 2026-11-20; 25% larger the same day: 2.4 -> 3.0)
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        {
            Gui::Window tw(pGui, "tabs##y", {0, 0}, {0, 0}, kBare);
            px3Font face(yFont_ ? yFont_ : px3_);
            ImGui::SetWindowFontScale(style.scale);
            // TWO TABS (user 2026-11-19: "actually just remove the command tab and put all of the commands underneath the
            // console bar.. only when the player types /help" -- the T box's list, ui/app_hud.cpp drawConsoleBox): settings
            // (page 0) and keybinds (page 2); page 1 -- teleport, then commands -- is gone
            // (the list itself: drawConsoleBox, under the T box while "/help" is typed)
            // (TELEPORT back 2026-11-20, page 1 -- "add the teleport pill at the top"; a credits tab (page 3) came and went
            //  the same day -- "remove the credits sections for now": its page is kept, no tab reaches it)
            // (TELEPORT OUT AGAIN 2026-11-20 -- "remove the teleport tab": page 1 kept, no tab reaches it; the icons' order
            //  was settings, teleport, keybinds -- yTabIcon's kinds 0, 1, 2 -- so a tab's icon is its page)
            constexpr int kTabs = 2;
            const char *tabs[kTabs] = {"settings", "keybinds"};
            const int tabPage[kTabs] = {0, 2};
            yPage = yPage != 2 ? 0 : yPage;
            float tws[kTabs], all = 0.0f;
            for (int t = 0; t < kTabs; ++t)
                tws[t] = kIconTabs ? tabH : ImGui::CalcTextSize(tabs[t]).x + u * 2.0f, all += tws[t];   // (circles: as wide as tall)
            all += float(kTabs - 1) * gap;
            ImGui::SetWindowPos(ImVec2(floorf(yAt.x + 0.5f * (ySz.x - all)), floorf(yAt.y - tabGap - tabH)));
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const int tabV0 = dl->VtxBuffer.Size;
            const ImVec2 o = ImGui::GetCursorScreenPos();
            float x = o.x;
            for (int t = 0; t < kTabs; ++t) {
                ImGui::SetCursorScreenPos(ImVec2(x, o.y));
                ImGui::PushID(t);
                const bool tabHit = ImGui::InvisibleButton("##tab", ImVec2(tws[t], tabH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##tab"));   // (the hover sound)
                if (tabHit) {
                    if (yPage != tabPage[t]) yPanelSound(toolSfx_, opt_.soundDir, 2);
                    yPage = tabPage[t];
                }
                const bool hov = ImGui::IsItemHovered();
                // THE PILL LIFTS UNDER THE CURSOR (user 2026-11-19: "make hte pills hover when the cursor hovers"): up a
                // few pixels toward you, eased in and out over ~0.08 s -- its state in the window's storage by its id
                float &lift = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##lift"), 0.0f);
                lift += ((hov ? 1.0f : 0.0f) - lift) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.08f));
                // (the selected one stays in the row -- user 2026-11-20, after trying it joined to the card: "just restore the
                //  icons at the top without connected to the main ui panel")
                ImGui::PopID();
                const float dy = -u * 0.24f * lift * lift * (3.0f - 2.0f * lift);
                const bool on = yPage == tabPage[t];
                const ImVec2 a(x, o.y + dy), b(x + tws[t], o.y + tabH + dy);
                // THE PAGE SHOWN IS FILLED WITH THE LED'S COLOURS, NOT GOLD (user 2026-11-19: "instead of the gold overlay when
                // on settgings for example. make it the led theme but fill in the pill"): blue, violet, pink, peach across
                // the pill, cycling at the LED's pace -- a mesh of 48 columns cut to the pill's own shape (each column as tall
                // as the stadium is there), drawn under the glass's rims so its round ends get their soft edge from them
                if (on) {
                    // (the LED's vivid hues too, 2026-11-19 -- as the sliders')
                    static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
                    const float cyc = float(ImGui::GetTime()) * 0.25f;
                    const auto tabCol = [&](float f) {
                        f = f * 0.6f - cyc + 0.33f * float(t);
                        f = (f - floorf(f)) * 4.0f;
                        const int k = std::min(3, int(f));
                        const float m = f - float(k);
                        const ImVec4 c0 = ui::rgb(kTab[k][0], kTab[k][1], kTab[k][2]), c1 = ui::rgb(kTab[k + 1][0], kTab[k + 1][1], kTab[k + 1][2]);
                        return ImGui::GetColorU32(ImVec4(c0.x + (c1.x - c0.x) * m, c0.y + (c1.y - c0.y) * m, c0.z + (c1.z - c0.z) * m, 1.0f));
                    };
                    constexpr int kCols = 48;
                    const float rr = 0.5f * (b.y - a.y), cyy = 0.5f * (a.y + b.y);
                    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
                    dl->PushClipRectFullScreen();
                    dl->PrimReserve(kCols * 6, (kCols + 1) * 2);
                    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
                    for (int i = 0; i <= kCols; ++i) {
                        const float fx = float(i) / float(kCols), xx = a.x + (b.x - a.x) * fx;
                        const float dxe = xx < a.x + rr ? (a.x + rr - xx) : xx > b.x - rr ? (xx - (b.x - rr)) : 0.0f;
                        const float half = sqrtf(maxf(0.0f, rr * rr - dxe * dxe));
                        const ImU32 c = tabCol(fx);
                        dl->PrimWriteVtx(ImVec2(xx, cyy - half), white, c);
                        dl->PrimWriteVtx(ImVec2(xx, cyy + half), white, c);
                    }
                    for (int i = 0; i < kCols; ++i) {
                        const ImDrawIdx v = ImDrawIdx(base + 2 * i);
                        dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
                        dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 1));
                    }
                    dl->PopClipRect();
                }
                pillGlass(dl, a, b, u, on ? IM_COL32(0, 0, 0, 0)
                                          : ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)));   // (glass)
                // (THE SAME LED ROUND EACH TAB -- user 2026-11-19: "put the same leds around the top pills": thinner, each
                //  pill's colours a third of the way on from the last, so the light reads as one flow across the row)
                // (NOT ROUND THE PAGE SHOWN -- user 2026-11-19: "take the led off around the edges of the pill thats
                //  selected": its LED fill is enough; the others keep theirs)
                if (!on) led(dl, a, b, 0.5f * (b.y - a.y), u, 1.0f, 0.33f * float(t));   // (the card's thickness -- "make the pills have the same led thickness as the main panel")
                // (THE ICON, NOT THE WORD -- user 2026-11-20: "instead of words... we put symbols": yTabIcon (Lucide), white --
                //  dim, brighter on hover, full on the LED fill of the page shown)
                if (kIconTabs) {
                    const float half = floorf(tabH * 0.24f);   // (the icon's 24-unit box, half of it -- 48% of the circle: it grows with the button)
                    yTabIcon(dl, tabPage[t], ImVec2(x + 0.5f * tws[t], o.y + dy + 0.5f * tabH), half,
                             on ? IM_COL32(255, 255, 255, 255) : hov ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 170),
                             maxf(1.5f, half / 6.0f));   // (Lucide's 2-unit stroke)
                } else {   // (the word, centred -- its trailing glyph spacing taken off, as before the icons)
                    const float txw = ImGui::CalcTextSize(tabs[t]).x;
                    const ImFont *tf = ImGui::GetFont();
                    const float trail = tf && tf->ConfigData ? tf->ConfigData->GlyphExtraSpacing.x * (ImGui::GetFontSize() / maxf(1.0f, tf->FontSize)) : 0.0f;
                    dl->AddText(ImVec2(x + 0.5f * (tws[t] - (txw - trail)), o.y + dy + 0.5f * (tabH - ImGui::GetTextLineHeight())),
                                on ? IM_COL32(255, 255, 255, 255) : hov ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 160), tabs[t]);
                }
                x += tws[t] + gap;
            }
            ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + tabH));
            ImGui::Dummy(ImVec2(all, 0.0f));
            fadeFrom(dl, tabV0);
        }
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }
    // ---------------------------------------------------------------- DISCORD AND EXIT, UNDER THE CARD
    // (user 2026-11-19: "have the discord button and exit button seperate from the card at the bottom"): their own pills,
    // centred under it -- DISCORD (the website's invite, Discord's purple), EXIT (beginQuit, the third Esc's way out)
    {
        styleV2 style(pGui, px3_, 1.0f, fbH);
        px3Font probe(yFont_ ? yFont_ : px3_);
        const float u = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
        const float footH = floorf(u * 1.9f), footGap = floorf(u * 0.7f), gap = floorf(u * 0.6f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        {
            Gui::Window fw(pGui, "foot##y", {0, 0}, {0, 0}, kBare);
            px3Font face(yFont_ ? yFont_ : px3_);
            ImGui::SetWindowFontScale(style.scale);
            // (SHORTER AT THE ENDS, BOTH ONE WIDTH -- user 2026-11-19: "make the discord and exit buttons shorter at the
            //  ends... but make them both match": the longer word and 2.2 lines of pill round it, was 4)
            // (EXIT ALONE, CENTRED -- user 2026-11-19: "remove the discord from the ui.. make the exit centered at the bottom")
            // (...RESTART BESIDE IT, THE SAME RED -- user 2026-12-07: "next to the exit button, put a restart button, same color
            //  as exit. it restarts the game and loads the person right back where he left off": the two centred together)
            const float bw = floorf(maxf(maxf(ImGui::CalcTextSize("discord").x, ImGui::CalcTextSize("exit").x),
                                         ImGui::CalcTextSize("restart").x) + u * 2.2f);
            const float all = bw * 2.0f + gap;
            ImGui::SetWindowPos(ImVec2(floorf(yAt.x + 0.5f * (ySz.x - all)), floorf(yAt.y + ySz.y + footGap)));
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const int footV0 = dl->VtxBuffer.Size;
            const ImVec2 o = ImGui::GetCursorScreenPos();
            const auto pill = [&](const char *id, const char *t, float x, const ImVec4 &col) {
                ImGui::SetCursorScreenPos(ImVec2(x, o.y));
                ImGui::PushID(id);
                const bool hit = ImGui::InvisibleButton("##pb", ImVec2(bw, footH));
                yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##pb"));   // (the hover sound)
                const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
                float &lift = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##lift"), 0.0f);   // (lifts on hover, eased)
                lift += ((hov && !act ? 1.0f : 0.0f) - lift) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.08f));
                ImGui::PopID();
                const float dy = -u * 0.24f * lift * lift * (3.0f - 2.0f * lift);
                const float a = act ? 1.0f : hov ? 0.92f : 0.75f;
                pillGlass(dl, ImVec2(x, o.y + dy), ImVec2(x + bw, o.y + footH + dy), u, ImGui::GetColorU32(ImVec4(col.x, col.y, col.z, a)));   // (glass)
                const float txw = ImGui::CalcTextSize(t).x;
                const ImFont *ff = ImGui::GetFont();
                const float trail = ff && ff->ConfigData ? ff->ConfigData->GlyphExtraSpacing.x * (ImGui::GetFontSize() / maxf(1.0f, ff->FontSize)) : 0.0f;
                dl->AddText(ImVec2(x + 0.5f * (bw - (txw - trail)), o.y + dy + 0.5f * (footH - ImGui::GetTextLineHeight())), IM_COL32(255, 255, 255, 255), t);
                return hit;
            };
            if (pill("restart", "restart", o.x, ui::rgb(214, 64, 64))) beginRestart();
            if (pill("exit", "exit", o.x + bw + gap, ui::rgb(214, 64, 64))) beginQuit();
            ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + footH));
            ImGui::Dummy(ImVec2(all, 0.0f));
            fadeFrom(dl, footV0);
        }
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }
}

// [L]: THE VR SHOWCASE'S SETTINGS (user 2026-11-06: "let me press l for these settings. one option to stop and start the
// headset rotation" ... "let me zoom out with a slider in the l menu"): the turn on its podium on or off, and the camera's
// distance -- the wheel's own zoom, kVrZoomMin to kVrZoomMax. In the top-right corner, out of the [Y] panel's way.
// ...MODERNIZED (user 2026-11-28: "modernize the l panel on asset.bat to match our ui on the earth.bat. remove the zoom out
// slider, thatl be scroll wheel, remove the brightness slider" / "put the panel on the right side but in the middle" / "make
// sure you have the names of each tree with their number in the line up as well"): earth.bat's [L] card -- the dark glass
// with the LED round it (yGlassBody, yLed), Jost, the pill switch -- on the right of the screen, half way down, dropping in
// as [L]'s does. Its title pills are asset.bat's two shelves (life assets / tree assets -- setDeckLife), the one shown
// filled with the LED's colours. On the card: the turn on the podium, then THE LINE-UP -- every model on the shelf, its
// number, its name and height, the one shown lit; a click goes to it, the wheel over the card scrolls it (over the room the
// wheel zooms, as it always did -- the zoom slider's job). The brightness slider is gone (vrExposure_ stays at its start).
void ForestApp::drawVrLPanel(Gui *pGui, float fbW, float fbH) {
    yHoverTick(toolSfx_, opt_.soundDir);   // (last frame's hover marks -- and gPanelHover, the square cursor on a button)
    static double lastDrawn = -1.0, openedAt = 0.0;
    const double now = ImGui::GetTime();
    if (lastDrawn < 0.0 || now - lastDrawn > 0.25) openedAt = now;   // (shut a while: it drops in again)
    lastDrawn = now;
    const float open = clampf(float((now - openedAt) / 0.12), 0.0f, 1.0f);
    const float ease = open * open * (3.0f - 2.0f * open);
    styleV2 style(pGui, px3_, 1.0f, fbH);
    px3Font face(yFont_ ? yFont_ : px3_);
    const float uu = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * style.scale;
    const ImU32 cText = IM_COL32(255, 255, 255, 215), cDim = IM_COL32(255, 255, 255, 140), cGold = ImGui::GetColorU32(ui::kGold());
    const auto textW = [&](const char *t, float size) { return font->CalcTextSizeA(size, 1e9f, 0.0f, t).x; };
    const bool shelves = vrTrees() && !deckApple() && !deck1cm();
    const bool life = deckCow();
    const bool decor = deckDecor();
    // (THE LIFE SHELF A-Z, once a load of this file -- user 2026-12-02: "alphabtatize them": the list made at the load is
    //  ordered there too; this takes a running one, a live reload resetting the flag)
    {
        static bool lifeOrdered = false;
        if (!lifeOrdered && shelves && !deckAnimals_.empty()) lifeOrdered = true, orderDeckAnimals();
    }
    // (the name as shown -- "bass_hq" is "bass": user 2026-12-02, "remove the _HQ at the end of names")
    const auto shownName = [](const char *n) {
        std::string s = n ? n : "";
        // (...and no "reef/" before the reef's fish -- user 2026-12-08: "remove the reef text"; the folder still loads it)
        if (s.rfind("reef/", 0) == 0) s.erase(0, 5);
        // (...nor "tropical_life/" before the starfish -- user 2026-12-08: "remove tropical life from the star fish text")
        if (s.rfind("tropical_life/", 0) == 0) s.erase(0, 14);
        // (...AND THREE SLOTS SAID SHORTER -- user 2026-12-08: "on buck and doe, say deer. for 11, just say whitetail buck" /
        //  "8 just say black panther" -- the slots' own names still find them) (the same as app_room.cpp deckShownName)
        const char *const kSaid[][2] = {{"buck and doe", "deer"}, {"buck (whitetail_buck)", "whitetail buck"}, {"black panther and cubs", "black panther"},
                                        {"gorilla family", "gorilla"}, {"camel and calf", "camel"}, {"chicken family", "chicken"},
                                        {"cow and calf", "cow"}};   // (+ "remove family text from 32"; "15, just say camel, 18 just say chicken. 22 say cow", 2026-12-08)
        for (const auto &r : kSaid)
            if (s == r[0]) s = r[1];
        if (s.size() > 3 && (s[s.size() - 3] == '_' || s[s.size() - 3] == ' ') && (s[s.size() - 2] | 32) == 'h' && (s[s.size() - 1] | 32) == 'q')
            s.resize(s.size() - 3);
        return s;
    };
    // THE LINE-UP: the shelf shown -- the trees (deckTrees_) or the animals (deckAnimals_)
    const int n = !shelves ? 0 : life ? int(deckAnimals_.size()) : int(deckTrees_.size());
    const int cur = n > 0 ? (((life ? deckAnimal_ : deckTree_) % n) + n) % n : -1;
    const float pad = floorf(uu * 1.2f), rowH = floorf(uu * 1.7f);
    constexpr int kVisible = 12;   // (the line-up's rows on the card at once; the wheel scrolls the rest)
    const float W = floorf(uu * 22.0f);   // (17 at first -- user 2026-11-28, a shot: "the letters are overlapping")
    const float cw = W + 2.0f * pad;
    // (the line-up's heading on asset.bat -- its turn switch gone, user 2026-11-28: "remove the turn off the podium text with the
    //  button"; vr.bat's showcase, no shelves, keeps the switch)
    // (...and the tree shelf's SCANNED DOUGLAS-FIRS switch above it -- user 2026-11-28: "I dont see a toggle to toggle the
    //  new with the old": TreeStream::deckScans)
    const bool scanRow = shelves && !life && !decor;
    // ICON.BAT'S CARD (user 2026-12-02: "give me a simple ui that use our voxelbit design language that let me adjust the suns
    // position" + "give me another slider for rotating the apple on the scene, not the camera"): three of [Y]'s sliders --
    // the time of day (the sun's height and its arc), the sun's direction (the arc turned round the compass), the apple's
    // turn (gIconAppleTurnDeg, the model's own) -- in place of the podium switch
    static const bool iconSun = deckApple() && std::getenv("V2_ICON_ROOM") != nullptr;
    const float rowsAbove = iconSun ? 4.2f : scanRow ? 2.0f : 1.0f;   // (icon.bat: three sliders and "save view")
    const float ch = (rowsAbove + (shelves ? float(kVisible) : 0.0f)) * rowH + 2.0f * pad;
    const float tabH = floorf(uu * 1.9f), tabGap = floorf(uu * 0.7f), tabSep = floorf(uu * 0.5f);
    const float blockH = (shelves ? tabH + tabGap : 0.0f) + ch;
    const float slide = -(1.0f - ease) * uu * 2.5f;
    const ImVec2 ca(floorf(fbW - cw - uu * 2.0f), floorf(0.5f * (fbH - blockH)) + (shelves ? tabH + tabGap : 0.0f) + slide);
    const ImVec2 cb(ca.x + cw, ca.y + ch);
    ImGui::SetNextWindowPos(ImVec2(ca.x - uu, ca.y - (shelves ? tabH + tabGap : 0.0f) - uu), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(cw + 2.0f * uu, blockH + 2.0f * uu), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##v2vrlpanel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoFocusOnAppearing);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    const int dlV0 = dl->VtxBuffer.Size, bgV0 = bg->VtxBuffer.Size;
    dl->PushClipRectFullScreen();
    // -- THE TITLE PILLS: the two shelves ---------------------------------------------------------------------------------
    if (shelves) {
        // (three since 2026-12-02 -- user: "just, life, tree, decor. put the ferns in the decor": t 0 life, 1 tree, 2 decor)
        static const char *kShelf[3] = {"life", "tree", "decor"};
        static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
        float tw[3], all = 2.0f * tabSep;
        for (int t = 0; t < 3; ++t) tw[t] = floorf(textW(kShelf[t], fs) + uu * 2.2f), all += tw[t];
        float x = floorf(ca.x + 0.5f * (cw - all));
        const float y = ca.y - tabGap - tabH;
        const int shelfNow = life ? 0 : decor ? 2 : 1;
        for (int t = 0; t < 3; ++t) {
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushID(t + 300);
            const bool hit = ImGui::InvisibleButton("##shelf", ImVec2(tw[t], tabH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##shelf"));
            const bool hov = ImGui::IsItemHovered();
            const float dy = yHoverLift(ImGui::GetID("##lift"), hov, uu);
            ImGui::PopID();
            const bool on = t == shelfNow;
            if (hit && !on) setDeckShelf(t == 0 ? 1 : t == 1 ? 0 : 2), yPanelSound(toolSfx_, opt_.soundDir, 2);
            const ImVec2 a(x, y + dy), b(x + tw[t], y + tabH + dy);
            const float rr = 0.5f * tabH;
            for (int i = 0; i < 6; ++i) {
                const float st = uu * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
                dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), rr + g, 0, st + 0.5f);
            }
            if (on) {   // (the shelf shown, filled with the LED's colours -- [L]'s page pill)
                const float cyc = float(ImGui::GetTime()) * 0.25f;
                const auto tabCol = [&](float f) {
                    f = f * 0.6f - cyc + 0.33f * float(t);
                    f = (f - floorf(f)) * 4.0f;
                    const int k = std::min(3, int(f));
                    const float m = f - float(k);
                    const ImVec4 c0 = ui::rgb(kTab[k][0], kTab[k][1], kTab[k][2]), c1 = ui::rgb(kTab[k + 1][0], kTab[k + 1][1], kTab[k + 1][2]);
                    return ImGui::GetColorU32(ImVec4(c0.x + (c1.x - c0.x) * m, c0.y + (c1.y - c0.y) * m, c0.z + (c1.z - c0.z) * m, 1.0f));
                };
                constexpr int kCols = 48;
                const float cyy = 0.5f * (a.y + b.y);
                const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
                dl->PrimReserve(kCols * 6, (kCols + 1) * 2);
                const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
                for (int i = 0; i <= kCols; ++i) {
                    const float fx = float(i) / float(kCols), xx = a.x + (b.x - a.x) * fx;
                    const float dxe = xx < a.x + rr ? (a.x + rr - xx) : xx > b.x - rr ? (xx - (b.x - rr)) : 0.0f;
                    const float half = sqrtf(maxf(0.0f, rr * rr - dxe * dxe));
                    const ImU32 c = tabCol(fx);
                    dl->PrimWriteVtx(ImVec2(xx, cyy - half), white, c);
                    dl->PrimWriteVtx(ImVec2(xx, cyy + half), white, c);
                }
                for (int i = 0; i < kCols; ++i) {
                    const ImDrawIdx v = ImDrawIdx(base + 2 * i);
                    dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 2)), dl->PrimWriteIdx(ImDrawIdx(v + 3));
                    dl->PrimWriteIdx(v), dl->PrimWriteIdx(ImDrawIdx(v + 3)), dl->PrimWriteIdx(ImDrawIdx(v + 1));
                }
            } else {
                yGlassBody(dl, a, b, rr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)), tabH * 0.6f);
                yLed(dl, a, b, rr, uu, 1.0f, 0.33f * float(t));
            }
            dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (tw[t] - textW(kShelf[t], fs))), floorf(a.y + 0.5f * (tabH - fs))),
                        IM_COL32(255, 255, 255, 255), kShelf[t]);
            x += tw[t] + tabSep;
        }
    }
    // -- THE CARD: shadow rings, the glass, the LED -----------------------------------------------------------------------
    const float cr = minf(uu * 2.2f, 0.5f * ch);
    for (int i = 0; i < 10; ++i) {
        const float st = uu * 0.09f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 10.0f;
        bg->AddRect(ImVec2(ca.x - g, ca.y - g), ImVec2(cb.x + g, cb.y + g), IM_COL32(0, 0, 0, int(30.0f * f * f)), cr + g, 0, st + 0.5f);
    }
    yGlassBody(bg, ca, cb, cr, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.86f)), minf(ch * 0.55f, uu * 15.0f));
    yLed(bg, ca, cb, cr, uu, 1.0f, 0.0f);
    const float x = ca.x + pad;
    float y = ca.y + pad;
    // -- [L]'S PILL SWITCH, the whole row its button: true when clicked --------------------------------------------------
    const auto pillRow = [&](const char *id, const char *name, const char *note, bool state) -> bool {
        const float pw = floorf(uu * 2.3f), ph = floorf(uu * 1.25f);
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushID(id);
        const bool hit = ImGui::InvisibleButton("##pill", ImVec2(W, rowH));
        yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##pill"));
        const bool hov = ImGui::IsItemHovered();
        const float liftY = yHoverLift(ImGui::GetID("##pilllift"), hov, uu);
        float &k = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##pillk"), state ? 1.0f : 0.0f);
        ImGui::PopID();
        const bool st = hit ? !state : state;
        k += ((st ? 1.0f : 0.0f) - k) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.06f));
        const float e = k * k * (3.0f - 2.0f * k);
        dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), hov ? IM_COL32(255, 255, 255, 255) : cText, name);
        if (note && note[0])   // (what the switch shows, dim, left of the pill)
            dl->AddText(font, fs * 0.8f, ImVec2(x + W - pw - uu * 0.8f - textW(note, fs * 0.8f), floorf(y + 0.5f * (rowH - fs * 0.8f))),
                        cDim, note);
        ImVec4 off = ui::rgb(255, 64, 64), on = ui::rgb(129, 229, 107);
        off.w = on.w = hov ? 1.0f : 0.88f;
        const ImVec4 c(off.x + (on.x - off.x) * e, off.y + (on.y - off.y) * e, off.z + (on.z - off.z) * e, off.w);
        const ImVec2 sa(x + W - pw, floorf(y + 0.5f * (rowH - ph)) + liftY);
        dl->AddRectFilled(sa, ImVec2(sa.x + pw, sa.y + ph), ImGui::GetColorU32(c), ph * 0.5f);
        const float r = ph * 0.5f - maxf(2.0f, uu * 0.14f);
        const float kx0 = sa.x + ph * 0.5f, kx1 = sa.x + pw - ph * 0.5f;
        yKnob(dl, ImVec2(kx0 + (kx1 - kx0) * e, sa.y + ph * 0.5f), r, 20);
        y += rowH;
        return hit;
    };
    // -- THE TURN ON THE PODIUM (vr.bat's showcase only) -------------------------------------------------------------------
    if (!shelves && !iconSun && pillRow("vrspin", "turn on the podium", nullptr, vrSpinOn_))
        vrSpinOn_ = !vrSpinOn_, yPanelSound(toolSfx_, opt_.soundDir, vrSpinOn_ ? 3 : 1);
    // -- ICON.BAT: THE SUN AND THE APPLE (see iconSun) -- [Y]'s slider: the name, the track lit with the LED's colours up to
    //    the knob, the value on the right; live while dragged ------------------------------------------------------------
    if (iconSun) {
        const float labelW = floorf(uu * 8.6f), valW = floorf(uu * 5.2f);
        const auto slider = [&](const char *id, const char *name, float &v, float lo, float hi, const char *shown) -> bool {
            const float tx0 = x + labelW, tx1 = x + W - valW;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushID(id);
            ImGui::InvisibleButton("##s", ImVec2(W, rowH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##s"));
            const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
            ImGui::PopID();
            bool moved = false;
            if (act) {
                const float nv = lo + clampf((ImGui::GetIO().MousePos.x - tx0) / maxf(1.0f, tx1 - tx0), 0.0f, 1.0f) * (hi - lo);
                moved = nv != v, v = nv;
            }
            dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), hov || act ? IM_COL32(255, 255, 255, 255) : cText, name);
            const float cy = floorf(y + rowH * 0.5f), th = maxf(3.0f, floorf(uu * 0.26f));
            const float kx = tx0 + clampf((v - lo) / maxf(1e-6f, hi - lo), 0.0f, 1.0f) * (tx1 - tx0);
            dl->AddRectFilled(ImVec2(tx0, cy - th), ImVec2(tx1, cy + th), IM_COL32(255, 255, 255, 40), th);
            if (kx > tx0 + 1.0f) yLedFill(dl, ImVec2(tx0, cy - th), ImVec2(kx, cy + th), 0.0f, 1.0f);
            yKnob(dl, ImVec2(kx, cy), uu * (hov || act ? 0.66f : 0.56f), 32);
            dl->AddText(font, fs, ImVec2(x + W - textW(shown, fs), floorf(y + 0.5f * (rowH - fs))), cText, shown);
            y += rowH;
            return moved;
        };
        char vb[32];
        // the time of day, 12-hour
        float hours = clock_.tday * 24.0f;
        {
            const int mins = int(hours * 60.0f + 0.5f) % (24 * 60), h24 = mins / 60, h12 = h24 % 12 == 0 ? 12 : h24 % 12;
            std::snprintf(vb, sizeof vb, "%d:%02d %s", h12, mins % 60, h24 < 12 ? "am" : "pm");
        }
        if (slider("icontime", "time of day", hours, 0.0f, 24.0f, vb)) clock_.tday = clampf(hours / 24.0f, 0.0f, 0.99999f), invalidate();
        // the sun's direction, round the compass
        float dir = std::fmod(std::fmod(clock_.azimuthBase, 360.0f) + 360.0f, 360.0f);
        std::snprintf(vb, sizeof vb, "%.0f deg", double(dir));
        if (slider("icondir", "sun direction", dir, 0.0f, 360.0f, vb)) clock_.azimuthBase = dir, invalidate();
        // the apple's own turn
        std::snprintf(vb, sizeof vb, "%+.0f deg", double(gIconAppleTurnDeg));
        if (slider("iconturn", "apple turn", gIconAppleTurnDeg, -180.0f, 180.0f, vb)) invalidate();
        // SAVE VIEW (user 2026-12-02: "capture the settings so we can resuse the settings and angles"): a glass pill with the
        // LED round it, the card's width -- the camera, the moment, the sun and the apple into V2_ICON_VIEW's file, read back
        // at every launch (app_room.cpp iconViewSave / iconViewLoad); "saved" for two seconds after
        {
            static double savedAt = -10.0;
            static bool savedOk = false;
            y += floorf(rowH * 0.2f);
            const float bh = floorf(rowH * 0.95f);
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            const bool hit = ImGui::InvisibleButton("##iconsave", ImVec2(W, bh));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##iconsave"));
            const bool hov = ImGui::IsItemHovered();
            const float dy = yHoverLift(ImGui::GetID("##iconsavelift"), hov, uu);
            if (hit) {
                savedOk = iconViewSave(clock_.tday, clock_.azimuthBase), savedAt = ImGui::GetTime();
                yPanelSound(toolSfx_, opt_.soundDir, savedOk ? 3 : 1);
            }
            const ImVec2 a(x, y + dy), b(x + W, y + bh + dy);
            yGlassBody(dl, a, b, 0.5f * bh, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, hov ? 0.90f : 0.80f)), bh * 0.6f);
            yLed(dl, a, b, 0.5f * bh, uu, 1.0f, 0.33f);
            const bool fresh = ImGui::GetTime() - savedAt < 2.0;
            const char *word = fresh ? (savedOk ? "saved" : "could not save") : "save view";
            dl->AddText(font, fs, ImVec2(floorf(a.x + 0.5f * (W - textW(word, fs))), floorf(a.y + 0.5f * (bh - fs))),
                        fresh ? cGold : IM_COL32(255, 255, 255, 255), word);
            y += bh;
        }
    }
    // -- THE SCANNED DOUGLAS-FIRS (asset.bat's trees): the real trees in the line-up, or the game's grown ones ----------------
    if (scanRow) {
        const bool on = TreeStream::deckScans();
        if (pillRow("dfscans", "scanned douglas-firs", nullptr, on))
            setDeckScans(!on), yPanelSound(toolSfx_, opt_.soundDir, !on ? 3 : 1);
    }
    // -- THE LINE-UP --------------------------------------------------------------------------------------------------------
    if (shelves) {
        char head[64];
        std::snprintf(head, sizeof head, "%s  %d / %d", life ? "animals" : decor ? "decor" : "trees", cur + 1, n);
        dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cGold, head);
        y += rowH;
        static float scroll = 0.0f;
        static int lastCur = -1, lastN = -1;
        const float maxScroll = float(std::max(0, n - kVisible));
        const ImVec2 la(x, y), lb(x + W, y + float(kVisible) * rowH);
        if (ImGui::IsMouseHoveringRect(ca, cb) && ImGui::GetIO().MouseWheel != 0.0f) scroll -= ImGui::GetIO().MouseWheel * 3.0f;
        if (cur != lastCur || n != lastN) {   // (, and . stepped it -- or a new shelf: the one shown kept in sight)
            if (float(cur) < scroll) scroll = float(cur);
            if (float(cur) > scroll + float(kVisible - 1)) scroll = float(cur - kVisible + 1);
            if (n != lastN) scroll = clampf(float(cur - kVisible / 2), 0.0f, maxScroll);
            lastCur = cur, lastN = n;
        }
        scroll = clampf(scroll, 0.0f, maxScroll);
        const int first = int(scroll);
        dl->PushClipRect(la, lb, true);
        if (n == 0) dl->AddText(font, fs, ImVec2(x, floorf(y + 0.5f * (rowH - fs))), cDim, life ? "no animals found" : "the trees are still loading");
        // (bounded by the list AS IT IS NOW, not n: a shelf pill above -- setDeckShelf, setDeckScans -- swaps deckTrees_
        //  this same frame, trees' 94 -> decor's 8, and rows past the new end read freed names: the 12-03 2:22 pm crash)
        for (int i = first; i < std::min(std::min(n, first + kVisible), life ? int(deckAnimals_.size()) : int(deckTrees_.size())); ++i) {
            const float ry = y + float(i - first) * rowH;
            ImGui::SetCursorScreenPos(ImVec2(x, ry));
            ImGui::PushID(i + 1000);
            const bool hit = ImGui::InvisibleButton("##item", ImVec2(W, rowH));
            yHoverMark(ImGui::IsItemHovered(), ImGui::GetID("##item"));
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool sel = i == cur;
            if (sel || hov)
                dl->AddRectFilled(ImVec2(x - uu * 0.4f, ry + 1.0f), ImVec2(x + W + uu * 0.4f, ry + rowH - 1.0f),
                                  sel ? IM_COL32(255, 255, 255, 34) : IM_COL32(255, 255, 255, 16), rowH * 0.5f);
            if (sel) yLedFill(dl, ImVec2(x - uu * 0.4f, ry + rowH - 3.0f), ImVec2(x + W + uu * 0.4f, ry + rowH - 1.0f), 0.0f, 1.0f);
            if (hit && !sel) stepDeckTree(i - cur), yPanelSound(toolSfx_, opt_.soundDir, 2);
            char num[16], hgt[24];
            std::snprintf(num, sizeof num, "%d", i + 1);
            const std::string nameS = shownName(life ? deckAnimals_[size_t(i)].c_str() : deckTrees_[size_t(i)].name);
            const char *name = nameS.c_str();
            const ImU32 tc = sel || hov ? IM_COL32(255, 255, 255, 255) : cText;
            const float numW = textW("000", fs) + uu * 0.8f;
            dl->AddText(font, fs, ImVec2(x + numW - uu * 0.8f - textW(num, fs), floorf(ry + 0.5f * (rowH - fs))), sel ? cGold : cDim, num);
            // THE HEIGHT ON THE RIGHT, THE NAME IN WHAT IS LEFT (user 2026-11-28, a shot of "ENGELMANN SPRUCE" run into its
            // "14.5 M": "the letters are overlapping") -- Jost's tracked capitals are wide: a long name is drawn a little
            // smaller (to 70%), and past that cut short with ".."
            hgt[0] = 0;
            if (!life) std::snprintf(hgt, sizeof hgt, "%.1f m", double(deckTrees_[size_t(i)].hM));
            else if (sel && deckCowH_ > 0.0f) std::snprintf(hgt, sizeof hgt, "%.1f m", double(deckCowH_));
            const float hgtW = hgt[0] ? textW("00.0 m", fs) : 0.0f;
            if (hgt[0]) dl->AddText(font, fs, ImVec2(x + W - textW(hgt, fs), floorf(ry + 0.5f * (rowH - fs))), sel || life ? tc : cDim, hgt);
            const float room = W - numW - hgtW - uu * 1.0f;
            float nfs = fs;
            std::string shown = name;
            if (textW(shown.c_str(), nfs) > room) nfs = maxf(fs * 0.7f, fs * room / textW(shown.c_str(), fs));
            if (textW(shown.c_str(), nfs) > room) {   // (still too long at 70%: a letter off at a time, then "..")
                std::string base = shown;
                do {
                    base.pop_back();
                    while (!base.empty() && base.back() == ' ') base.pop_back();
                    shown = base + "..";
                } while (base.size() > 1 && textW(shown.c_str(), nfs) > room);
            }
            dl->AddText(font, nfs, ImVec2(x + numW, floorf(ry + 0.5f * (rowH - nfs))), tc, shown.c_str());
        }
        dl->PopClipRect();
        if (maxScroll > 0.0f) {   // (where in the line-up the card shows: a thin bar on the right edge)
            const float tH = lb.y - la.y, bH = maxf(uu, tH * float(kVisible) / float(n)), bY = la.y + (tH - bH) * (scroll / maxScroll);
            dl->AddRectFilled(ImVec2(cb.x - pad * 0.45f, bY), ImVec2(cb.x - pad * 0.45f + maxf(2.0f, uu * 0.15f), bY + bH),
                              IM_COL32(255, 255, 255, 60), 2.0f);
        }
    }
    dl->PopClipRect();
    // (the drop-in's fade -- every vertex drawn here, its alpha x the open amount)
    if (ease < 0.999f) {
        for (ImDrawList *d : {dl, bg}) {
            const int v0 = d == dl ? dlV0 : bgV0;
            for (int i = v0; i < d->VtxBuffer.Size; ++i) {
                ImU32 &c = d->VtxBuffer[i].col;
                const uint32_t a = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFFu) * ease + 0.5f);
                c = (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// THE FRAME RATE (and the extra info) in the top-left corner, as guiBody draws it -- and the vr showcase (user
// 2026-11-06: "put the fps in the top left corner"). Returns where the next thing in that corner may start.
float ForestApp::drawFpsReadout(float inset, float fbH, bool showFps, bool extraInfo) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        ImFont *face = px3_ ? px3_ : ImGui::GetFont();
        const float basePx = px3_ ? face->FontSize : maxf(1.0f, v2FontPx(fbH));
        // THE TWO ENDS (user 2026-10-07, the same day: "use #81e56b for the lime green
        // and #ff4040 for the red"): red at hue 0, the green at ~109 deg, and the hue
        // walked between them -- through orange and yellow -- with saturation and
        // value eased from one end's to the other's, so t 0 and 1 are those colours
        // As constants, hue/saturation/value worked out by hand -- NOT through
        // ImGui::ColorConvertRGBtoHSV, which the running live exe never linked, so
        // blink refused the reload ("Unresolved external symbol").
        auto heat = [](float t) {
            t = clampf(t, 0.0f, 1.0f);
            const float lo[3] = {0.0f, 0.74902f, 1.0f};            // #ff4040: hue 0, s 191/255, v 1
            const float hi[3] = {0.30328f, 0.53275f, 0.89804f};    // #81e56b: hue 109.2 deg, s 122/229, v 229/255
            float r, g, b;
            ImGui::ColorConvertHSVtoRGB(lo[0] + (hi[0] - lo[0]) * t, lo[1] + (hi[1] - lo[1]) * t,
                                        lo[2] + (hi[2] - lo[2]) * t, r, g, b);
            // LINEAR, BECAUSE THE SWAPCHAIN IS sRGB: it encodes what is written, and
            // crimson (220,20,60) handed over as-is came out (238,77,132) -- pink.
            // Decoded first, the encode lands on the colour that was asked for.
            auto lin = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
            return IM_COL32(int(lin(r) * 255.0f + 0.5f), int(lin(g) * 255.0f + 0.5f), int(lin(b) * 255.0f + 0.5f), 255);
        };
        float y = inset;
        // t < 0: NO NUMBER YET (the window is still filling) -- in the coordinates'
        // neutral grey, so "--" never reads as good or bad.
        // ONE SIZE FOR EVERY LINE (user, same day: "remove the number getting bigger
        // with lower numbers. keep the numbers a consistent size"), and the shadow
        // a pixel or two off the glyph ("move the drop shadow closer to the number")
        auto line = [&](const std::string &s, float t) {
            const bool none = t < -1.5f;
            t = clampf(t, 0.0f, 1.0f);
            const float px = std::round(basePx);
            const float drop = maxf(1.0f, std::round(px * 0.06f));
            dl->AddText(face, px, ImVec2(inset + drop, y + drop), IM_COL32(0, 0, 0, 150), s.c_str());
            dl->AddText(face, px, ImVec2(inset, y), none ? IM_COL32(196, 204, 214, 255) : heat(t), s.c_str());
            y += face->CalcTextSizeA(px, FLT_MAX, 0.0f, s.c_str()).y + maxf(4.0f, px * 0.35f);
        };
        auto rateT = [](float v) { return (v - 45.0f) / 45.0f; };
        const float shown = fps_ + genFps_;
        // WHAT IS ON THE SCREEN: rendered plus generated. fpsFrames_ counts only
        // the frames onFrameRender draws; DLSS-G inserts its own at the swapchain,
        // and the raw count made switching it on look like it cost frame rate.
        // ...AND SAID WHEN GENERATION IS PAUSED (user 2026-12-08: "when adjusting the frame gen, the fps in the top left
        // corner doesnt seem to be displaying right"): with a menu's pointer up (or /help, the web panel, the editor) the
        // game runs generation OFF on purpose (see fgWant in app_frame.cpp -- the 2026-11-19 menu lag), so the number there is
        // the rendered rate alone, true but unlike the setting just picked. Now it says so.
        const bool fgPaused = opt_.frameGen != FrameGen::Off && slFgAsked_ == FrameGen::Off && !fsrfg::ready();
        if (showFps) line(fgPaused ? fmt("%.0f  (frame gen paused in menus)", shown) : fmt("%.0f", shown), rateT(shown));
        // ...AND THE LATENCY UNDER IT (user 2026-10-30: "can you give me a latency indicator below the fps"): Reflex's
        // simulation-to-GPU-done time (Streamline::latencyMs), green at 20 ms and under, red at 60 and over
        if (showFps)
            line(latencyMs_ >= 0.0f ? fmt("%.0f ms", latencyMs_) : std::string("-- ms"),
                 latencyMs_ >= 0.0f ? (60.0f - latencyMs_) / 40.0f : -2.0f);
        if (extraInfo) {
            line(low1_ > 0.0f ? fmt("1%% low %.0f", low1_) : std::string("1% low --"), low1_ > 0.0f ? rateT(low1_) : -2.0f);
            line(low01_ > 0.0f ? fmt("0.1%% low %.0f", low01_) : std::string("0.1% low --"),
                 low01_ > 0.0f ? rateT(low01_) : -2.0f);
            if (vramUse_ >= 0.0f && vramBudget_ > 0.0f)
                line(fmt("VRAM %.1f / %.1f GB", vramUse_, vramBudget_),
                     maxf(-1.0f, (vramBudget_ - vramUse_ - 0.3f) / 1.2f));   // (never the "--" grey)
        }
    return y + 4.0f;
}

}  // namespace v2
