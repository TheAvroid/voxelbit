// ---------------------------------------------------------------------------
// app_hud.cpp -- the BODIES of the ForestApp methods declared in ui/app_hud.inl.
//
// The class is still declared in platform/app.h with ui/app_hud.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "platform/args.h"   // (settingsFile -- the minimap switch read)
#include <map>
#include "ui/compass.h"   // (the compass above the coords)

namespace v2 {

float ForestApp::px3Px(float fbH) {
    // Matched to the face it replaces rather than to the line box, which
    // this font leaves half empty: a capital here is five cells, or half
    // the size, where Consolas at v2FontPx gives about six tenths of it.
    const float want = 1.2f * v2FontPx(fbH);
    // v2FontPx stops at 24, so in practice this is twenty up to about
    // 1200 lines and thirty above it -- two screen pixels to a cell, or
    // three.
    return clampf(roundf(want / 10.0f) * 10.0f, 20.0f, 30.0f);
}

bool ForestApp::bakePx3(Gui *gui, float fbH) {
    if (px3Failed_) return false;
    if (opt_.font.empty() || opt_.font == "off") {
        px3_ = nullptr;
        return false;
    }
    const float want = px3Px(fbH);
    // (...and [Y]'s face at its own size: a change to that size re-bakes too, live -- yFont_->FontSize is what it was baked at)
    if (px3_ && want == px3Size_ && (!yFont_ || yFont_->FontSize == clampf(roundf(0.93f * want), 18.0f, 33.0f))) return false;

    // Asked before the atlas is touched rather than after: addFont throws
    // on a file it cannot read, and a throw halfway through would leave
    // ImGui holding a font the uploaded texture does not have -- which is
    // not a missing font, it is every glyph in the interface reading from
    // the wrong place in the atlas.
    if (FILE *fp = std::fopen(opt_.font.c_str(), "rb")) {
        std::fclose(fp);
    } else {
        std::fprintf(stderr, "v2: cannot open font %s -- drawing in Consolas\n",
                     opt_.font.c_str());
        px3Failed_ = true;
        return false;
    }

    ImGuiIO &io = ImGui::GetIO();
    const bool locked = io.Fonts->Locked;
    io.Fonts->Locked = false;

    // -- ALL THE FACES FIRST, THEN ONE UPLOAD (2026-11-26: a tester's RX 7600 XT crashed on its FIRST FRAME, twice, inside
    // Gui::addFont -> createTexture2D -> the atlas texture's upload, at two different ones of the three calls this made:
    // each addFont rebuilt the whole atlas and uploaded it again as a NEW texture, three in one frame, each with a 14 px
    // copy of its face Falcor adds besides). Now the three faces go in, the atlas is built and uploaded ONCE (the one
    // addFont below), and the case remaps -- a rebuild makes every face's lookup tables afresh -- come after it.
    //
    // THE px3 FACE: NO OVERSAMPLING, WHICH IS NOT THE DEFAULT. stb's is a horizontal prefilter: it rasterises at three
    // times the width and blurs back down -- right for an outline face, wrong for a grid of squares (a blur). PixelSnapH
    // keeps the text origin whole, so the cells cannot drift off the grid they were baked onto.
    ImFontConfig cfg;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;
    ImFont *face = io.Fonts->AddFontFromFileTTF(opt_.font.c_str(), want, &cfg);

    // [Y]'S TEXT IS THE WEBSITE'S DOWNLOAD BUTTON'S (user 2026-11-19): voxelbit.net's .btn -- Jost 500, uppercase,
    // letter-spacing 0.26em -- game/assets/fonts/Jost-Medium.ttf (SIL OFL 1.1), the tracking baked into every advance,
    // a to z pointed at A to Z (below). Missing file: [Y] keeps px3. ...AND MADE BIG (user 2026-11-19, the zombie round's
    // banner: "this text looks blurry.. fix it"): the same face at the banner's own size, never stretched -- 96..220 px,
    // and on a card that is not NVIDIA no more than 120 (the biggest thing in the atlas; V2_NOT_NVIDIA, main.cpp)
    ImFont *jf = nullptr, *bf = nullptr;
    float jpx = 0.0f, bpx = 0.0f, jSpace = 0.0f;
    yFont_ = nullptr;
    if (face) {
        const std::string jp = asset("game/assets/fonts/Jost-Medium.ttf");
        if (FILE *fj = std::fopen(jp.c_str(), "rb")) {
            std::fclose(fj);
            jpx = clampf(roundf(0.93f * want), 18.0f, 33.0f);   // (x1.5 -- user 2026-11-19: "can you make the ui 50% larger")
            ImFontConfig jc;
            jc.GlyphExtraSpacing.x = jSpace = roundf(0.26f * jpx * 10.0f) / 10.0f;
            jf = io.Fonts->AddFontFromFileTTF(jp.c_str(), jpx, &jc);
            if (jf) {
                bpx = clampf(roundf(jpx * 6.3f), 96.0f, 220.0f);
                if (std::getenv("V2_NOT_NVIDIA")) bpx = std::min(bpx, 120.0f);
                ImFontConfig bc;
                bc.GlyphExtraSpacing.x = roundf(0.26f * bpx * 10.0f) / 10.0f;
                bc.OversampleH = 1;   // (big already: no need to oversample -- keeps the atlas small)
                bf = io.Fonts->AddFontFromFileTTF(jp.c_str(), bpx, &bc);
            }
        }
    }
    // THE ONE UPLOAD (Falcor rebuilds the atlas and makes its texture here)
    bool ok = face != nullptr;
    if (ok) {
        try {
            gui->addFont("px3", opt_.font);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "v2: font atlas upload failed (%s)\n", e.what());
            ok = false;
        }
    }
    io.Fonts->Locked = locked;
    if (!ok) {
        px3Failed_ = true;
        px3_ = nullptr;
        return false;
    }
    // ---- NO CAPITALS, AND IT IS DONE IN THE FACE --------------------- (px3: A to Z pointed at a to z, in this face and no
    // other -- NOT by lowercasing the strings: ImGui hashes a label into its widget ID. TWO TABLES, because FindGlyph reads
    // IndexLookup and CalcTextSize reads IndexAdvanceX)
    if (face->IndexLookup.Size > 'z' && face->IndexAdvanceX.Size > 'z')
        for (int up = 'A'; up <= 'Z'; ++up) {
            const int lo = up - 'A' + 'a';
            face->IndexLookup[up] = face->IndexLookup[lo];
            face->IndexAdvanceX[up] = face->IndexAdvanceX[lo];
        }
    // ...and the Jost faces the other way: every label capitals
    for (ImFont *f : {jf, bf}) {
        if (!f || f->IndexLookup.Size <= 'z' || f->IndexAdvanceX.Size <= 'z') continue;
        for (int lo = 'a'; lo <= 'z'; ++lo) {
            const int up = lo - 'a' + 'A';
            f->IndexLookup[lo] = f->IndexLookup[up];
            f->IndexAdvanceX[lo] = f->IndexAdvanceX[up];
        }
    }
    if (jf) {
        yFont_ = jf;
        std::printf("v2: [Y] text in Jost Medium at %.0f px, capitals, tracked %.1f px\n", jpx, jSpace);
    }
    if (bf) {
        yBigFont_ = bf;
        std::printf("v2: big words in Jost Medium at %.0f px\n", bpx);
    }
    px3_ = face;
    px3Size_ = want;
    const bool lower = face->FindGlyph('A') == face->FindGlyph('a');
    std::printf("v2: text in %s at %.0f px (%.0f-pixel cells), %s -- the atlas uploaded once\n", opt_.font.c_str(),
                want, want / 10.0f,
                lower ? "lowercase only" : "MIXED CASE -- the remap did not take");
    return true;
}

auto ForestApp::alphaBlendState() -> Falcor::ref<Falcor::BlendState> {
    Falcor::BlendState::Desc bd;
    bd.setRtBlend(0, true).setRtParams(0, Falcor::BlendState::BlendOp::Add,
                                       Falcor::BlendState::BlendOp::Add,
                                       Falcor::BlendState::BlendFunc::SrcAlpha,
                                       Falcor::BlendState::BlendFunc::OneMinusSrcAlpha,
                                       // The swapchain's alpha is not ours.
                                       Falcor::BlendState::BlendFunc::Zero,
                                       Falcor::BlendState::BlendFunc::One);
    return Falcor::BlendState::create(bd);
}

void ForestApp::drawVitals(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
    if (!vitalsPass_ || quitting_) return;
    // NOT WHILE THE MENU IS UP. The panel is read, not fought through, and
    // a red rim over it is only in the way.
    if (menuOpen_) return;
    // ...AND NO FOURTH STEP (user 2026-10-13: "remove the last phase of the hunger/damage. it takes up too much of the
    // screen"): both rims stop at step 3 -- the bars still run to 4 underneath, only the picture is capped
    // ...AND ONE STEP LESS AGAIN, BOTH (user 2026-10-18: "can you cut back the damage pixels by 1 phase?" -> "lower
    // cap", then "I want them too look the same when they are capped out"): red and gold both stop at step 2
    // ...SPREAD OVER THOSE TWO, NOT CUT AT THEM (user 2026-10-28: "when I spam eat the steak, sometime ... the red
    // pixels on the screen do not adjust"): levels 2, 3 and 4 all drew as 2, so a bite from 1 hp to 2, or 2 to 3,
    // changed nothing on screen. Now every point is its own step -- 0.5, 1, 1.5, 2 -- and the worst looks as it did
    constexpr float kVitalsShownMax = 2.0f;
    const float red = float(vitals_.redLevel()) * (kVitalsShownMax / 4.0f),
                gold = float(vitals_.goldLevel()) * (kVitalsShownMax / 4.0f);
    if (red <= 0.0f && gold <= 0.0f) return;
    auto var = vitalsPass_->getRootVar();
    var["gVitCB"]["gSize"] = float2(float(target->getWidth()), float(target->getHeight()));
    var["gVitCB"]["gRedLevel"] = red;
    var["gVitCB"]["gGoldLevel"] = gold;
    var["gVitCB"]["gHurtT"] = vitals_.hurtT;
    var["gVitCB"]["gSeed"] = float(vitSeed_);
    vitalsPass_->execute(ctx, target);
}

void ForestApp::drawGameOver(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
    if (!gameOver_) return;
    // (THE COMPASS'S JUMP darkens the screen with the same curtain, no words -- see tickTravel)
    if (deathAtMs_ < 0.0 && travelT0_ < 0.0) return;
    const double age = deathAtMs_ >= 0.0 ? simMs_ - deathAtMs_ : 0.0;
    // NO RED SCREEN (user 2026-10-14: "on death, you display a solid red screen... instead just keep the player floating
    // upwards within the game, then when the new area loads, teleport the player"): the rise is seen in the wood, and
    // only its last kTravelFadeMs go dark -- the compass's plain black -- so the view can go ahead and load the respawn
    // (the streaming follows the eye); dark until the body is put down there
    float fade = travelFade() / 0.9f;
    if (deathAtMs_ >= 0.0) {
        const double lead = kGameOverHoldMs - kTravelFadeMs;
        fade = respawnMoved_ ? 1.0f / 0.9f : float(std::clamp((age - lead) / kTravelFadeMs, 0.0, 1.0)) / 0.9f;
        if (fade <= 0.0f) return;
    }
    auto var = gameOver_->getRootVar();
    var["gOverCB"]["gSize"] = float2(float(target->getWidth()), float(target->getHeight()));
    var["gOverCB"]["gFade"] = fade;
    var["gOverCB"]["gPad"] = int3(1, 0, 0);   // plain black, death and the compass alike (GameOver.ps.slang)
    // TWO LINES, AND THE FONT IS THE WOOD'S OWN -- holoPackGlyph is what
    // the signs in the world are lettered with, so the death screen is in
    // the same hand as everything else. See shaders/GameOver.ps.slang.
    // -- THE WORDS ARE DRAWN IN THE GUI PASS NOW -----------------------
    //
    // See drawNoticeGui: this shader's alphabet is holoPackGlyph, which is
    // the world's SIGN font and not the pixel font every other word on the
    // screen is set in. The curtain and the vignette stay here -- they are
    // full-screen and belong in the render path -- and the glyph counts go
    // to zero, so the shader itself is untouched and putting the lettering
    // back is a matter of restoring these two lines.
    const std::string l0 = "";
    const std::string l1 = "";
    const int n0 = 0;
    const int n1 = 0;
    var["gOverCB"]["gCount0"] = n0;
    var["gOverCB"]["gCount1"] = n1;
    for (int i = 0; i < 16; ++i)
        var["gOverCB"]["gGlyph"][i] = i < n0 ? holoPackGlyph(l0[size_t(i)]) : 0u;
    for (int i = 0; i < 16; ++i)
        var["gOverCB"]["gGlyph"][16 + i] = i < n1 ? holoPackGlyph(l1[size_t(i)]) : 0u;
    gameOver_->execute(ctx, target);
}

// THE DISCOVERY WORDS IN THE MODERN FACE (user 2026-11-23: "make the discovery text the same modern text as everything else
// and not the pixel text"): "discovery" and the name under it are drawn by drawNoticeGui in the panel's Jost (noticeText),
// put on the screen where tickDiscovery's holo words stood -- 3 m out, 0.48 of that up the view, under the trophy, which
// stays in the world. false: the pixel words in the world as before
static constexpr bool kAchUiText = true;

void ForestApp::drawNoticeGui(Gui *pGui) {
    // THE WINDOW, ASKED HERE. onGuiRender takes these off the target fbo
    // and this is called from inside it, so the same question has the same
    // answer -- but they are its locals, not members.
    const float fbW = float(getTargetFbo()->getWidth());
    const float fbH = float(getTargetFbo()->getHeight());
    if (!px3_ && !bakePx3(pGui, fbH)) {
        // No face yet on the first frame or two; nothing is drawn rather
        // than falling back to Consolas, which would be the same mismatch
        // in the other direction.
    }
    // WHERE "SPAWNING IN" IS DECIDED -- see the note this replaces. Armed
    // before the gates so a player who opens the menu on arrival does not
    // restart the clock.
    if (spawnAtMs_ < 0.0) spawnAtMs_ = simMs_;
    // -- THE DEATH SCREEN'S WORDS, IN THE HAND EVERYTHING ELSE USES ----
    //
    // (user 2026-09-21: "the game over screen doesnt seem to be using the
    //  right pixel font. double check this and fix.")
    //
    // IT WAS NOT, AND IT WAS NOT A BUG SO MUCH AS A DIFFERENT ALPHABET.
    // drawGameOver lettered both lines with holoPackGlyph -- the font the
    // SIGNS IN THE WORLD are cut from, a same-height uppercase alphabet
    // built for geometry in the traced scene (see V2Holo). Every other
    // word on the screen is 3x3-pixel.otf through ImGui. The two are not
    // close, and the death screen is the one place a player stops and
    // reads.
    //
    // SO THE LETTERS MOVE TO THIS PASS AND THE CURTAIN STAYS IN THAT ONE.
    // GameOver.ps.slang still draws the fade and the vignette -- it is
    // full-screen and belongs in the render path -- and its glyph count is
    // simply zero now, so the shader and its constant buffer are untouched
    // and the change is one line to undo.
    //
    // NOT gated on hintSpent_ below: it is drawn before that early-out,
    // because a dead player has certainly spent the hint.
    if (deathAtMs_ >= 0.0) {
        const double dage = simMs_ - deathAtMs_;
        const float dfade = float(dage <= 0.0             ? 0.0
                                  : dage >= kGameOverFadeMs ? 1.0
                                                            : dage / kGameOverFadeMs);
        if (dfade > 0.0f) {
            const float dw = ImGui::GetIO().DisplaySize.x;
            const float dh = ImGui::GetIO().DisplaySize.y;
            std::string why = deathWhy_;
            for (char &c : why) c = char(std::tolower((unsigned char)c));
            // THE SAME SCALE PAIR THE DISCOVERY BANNER USES, so the two
            // pieces of screen type in this engine are set the same way --
            // a small tracked-out label over a larger line.
            // IN THE PANEL'S FACE NOW (user 2026-11-19: "make the game over screen have the modern text"): both lines in
            // yFont_ (Jost, as the settings panel and the T box) -- noticeText letters in px3_, so it is lent for these two
            ImFont *const pixelFace = px3_;
            // (the BIG face when there is one -- the words are big; noticeText sizes by the face's own size, so the
            //  scales are brought down by the ratio: the same size on screen, drawn from glyphs made at about it)
            ImFont *const lent = yBigFont_ ? yBigFont_ : yFont_;
            const float faceK = (yBigFont_ && yFont_) ? yFont_->FontSize / yBigFont_->FontSize : 1.0f;
            if (lent) px3_ = lent;
            // THE TWO LINES CENTRED AS ONE BLOCK on the screen's middle (user 2026-11-19: "center these words better"):
            // "game over" stood at 42% down and its line hung under it -- the pair sat low. Its height: the second line's
            // own offset (as before) and the second line's size
            const float faceFs = px3_ ? px3_->FontSize : ImGui::GetFontSize();
            const float off2 = (56.0f * kBannerScale + 20.0f) * noticeUi_;
            const float h2 = why.empty() ? 0.0f : faceFs * 1.3f * kBannerScale * faceK * noticeUi_;
            const float h1 = faceFs * 2.6f * kBannerScale * faceK * noticeUi_;
            const float top1 = why.empty() ? dh * 0.5f - 0.5f * h1 : dh * 0.5f - 0.5f * (off2 + h2);
            noticeText(pGui, "game over", dw * 0.5f, top1, 2.6f * kBannerScale * faceK,
                       dfade, ImVec4(0.94f, 0.30f, 0.28f, 1.0f),
                       /*tracking=*/8.0f * kBannerScale);
            if (!why.empty())
                // +20 px UNDER THE RED (user 2026-09-21: "move the text
                // down 20 pixels. its too close"). Scaled by noticeUi_ with
                // the rest of the block, so the gap holds at every
                // framebuffer size rather than closing up on a small one.
                noticeText(pGui, why.c_str(), dw * 0.5f,
                           top1 + off2,
                           1.3f * kBannerScale * faceK, dfade,
                           ImVec4(0.92f, 0.92f, 0.90f, 1.0f),
                           /*tracking=*/4.0f * kBannerScale);
            px3_ = pixelFace;   // (the pixel face back for everything else)
        }
    }

    // ...AND THE DEATH SCREEN IS DRAWN BEFORE THAT RETURN, because the
    // return's own condition includes being dead. Everything below it is
    // a notice for a LIVING player -- the hint, the discovery banner --
    // and the curtain is the one piece of screen type that belongs on
    // top of a death. Putting the block after it was a silent no-op: the
    // curtain came up with no words on it at all.
    if (menuOpen_ || quitting_ || deathAtMs_ >= 0.0) return;

    const float cw = fbW > 0.0f ? fbW : 1280.0f;
    const float ch = fbH > 0.0f ? fbH : 720.0f;
    noticeUi_ = maxf(1.0f, ch / 1080.0f);
    teamHud(pGui, cw, ch);   // (team deathmatch's score -- player/app_team.cpp)

#if V2_LIVE
    // A LIVE RELOAD SAYS SO ON SCREEN -- the consoles that used to show it
    // are hidden (see platform/livereload.h): "code reloaded" for a
    // moment, or a failure for long enough to read, pointing at the log.
    {
        const unsigned seq = v2::gLiveReloadSeq.load(std::memory_order_acquire);
        if (seq != v2::gLiveReloadShown) {
            v2::gLiveReloadShown = seq;
            v2::gLiveReloadShownAt = nowSeconds();
            // the chime -- on a reload that WORKED (code, shaders, life); a
            // failure is the red notice alone
            if (v2::gLiveReloadOk.load(std::memory_order_relaxed)) {
                if (v2::gLiveReloadCue == -2)
                    v2::gLiveReloadCue = toolSfx_.loadCue(opt_.soundDir + "/reload.wav", kSfxCodeReloadBase);
                toolSfx_.playCue(v2::gLiveReloadCue);
            }
        }
        const bool ok = v2::gLiveReloadOk.load(std::memory_order_relaxed);
        const double hold = ok ? 2.5 : 7.0, age = nowSeconds() - v2::gLiveReloadShownAt;
        if (age >= 0.0 && age < hold)
            noticeText(pGui, v2::gLiveNoticeText[0] ? v2::gLiveNoticeText
                             : ok ? "code reloaded" : "reload failed - see build-live run.log", cw * 0.5f, ch * 0.12f,
                       0.9f, float(age < hold - 0.5 ? 1.0 : (hold - age) / 0.5),
                       ok ? ImVec4(0.55f, 0.95f, 0.60f, 1.0f) : ImVec4(0.95f, 0.42f, 0.36f, 1.0f), /*tracking=*/4.0f);
        // ...AND A PENDING RESTART STAYS UP, small, at the top (see gLiveRestartWhy): until then saves that include
        // the same header cannot go in
        if (v2::gLiveRestartWhy[0]) {
            char line[260];
            std::snprintf(line, sizeof line, "restart pending - Ctrl+F8: %s", v2::gLiveRestartWhy);
            noticeText(pGui, line, cw * 0.5f, ch * 0.05f, 0.6f, 0.85f, ImVec4(0.98f, 0.72f, 0.30f, 1.0f), /*tracking=*/3.0f);
        }
    }
#endif
    // A TELEPORT'S WAIT (teleportTo): the screen faded out while the place loads -- in quickly, out softly once it is in
    {
        const float want = tpHoldS_ >= 0.0 ? 1.0f : 0.0f;
        const float rate = want > tpCoverA_ ? 9.0f : 3.0f;
        const float dtc = std::min(0.1f, ImGui::GetIO().DeltaTime);
        tpCoverA_ = want > tpCoverA_ ? std::min(want, tpCoverA_ + rate * dtc) : std::max(want, tpCoverA_ - rate * dtc);
        if (tpCoverA_ > 0.0f) {
            ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(cw, ch),
                                                          IM_COL32(0, 0, 0, int(255.0f * tpCoverA_)));
            noticeText(pGui, "loading", cw * 0.5f, ch * 0.5f, 1.0f, tpCoverA_, ImVec4(0.92f, 0.92f, 0.90f, 1.0f),
                       /*tracking=*/4.0f);
        }
    }
    // [B] BUILD MODE: the three keys, for as long as the hologram is up.
    if (buildMode_) {
        char line[128];
        // (the barrels' since 2026-11-02 -- see [B] in app_input.cpp)
        // (the lookout's since 2026-11-19)
        std::snprintf(line, sizeof(line), "fire lookout    scroll to raise    enter to place    b to cancel");
        noticeText(pGui, line, cw * 0.5f, ch * 0.80f, 1.0f, 0.9f, ImVec4(0.92f, 0.92f, 0.90f, 1.0f),
                   /*tracking=*/4.0f);
    }

    // -- THE DISCOVERY'S TWO LINES, IN THE MODERN FACE (kAchUiText): tickDiscovery's fade, at the holo words' place ------
    if (kAchUiText && achAtMs_ >= 0.0 && !achLabel_.empty()) {
        const double age = simMs_ - achAtMs_;
        const float a = age >= kAchHoldMs + kAchFadeMs ? 0.0f
                        : age < kAchFadeMs             ? float(age / kAchFadeMs)
                        : age < kAchHoldMs             ? 1.0f
                                                       : float((kAchHoldMs + kAchFadeMs - age) / kAchFadeMs);
        if (a > 0.0f) {
            // (tickDiscovery's numbers: 3 m out, the word's middle 0.48 x 3 m up the view, 6-row glyphs of 0.016 m; the name's
            //  middle 0.152 m under it in 0.018 m cells -- on the screen through the view's own vertical field)
            constexpr float kReach = 3.0f, kWordCell = 0.016f, kNameCell = 0.018f;
            const float halfH = std::tan(0.5f * viewFov() * PI / 180.0f) * kReach;   // metres of half the view's height at 3 m
            const float ppm = 0.5f * ch / maxf(1e-3f, halfH);                         // screen pixels a metre there
            const float wordY = 0.5f * ch - 0.48f * kReach * ppm;
            const float nameY = wordY + (3.0f * kWordCell + 3.0f * kNameCell + 0.05f) * ppm;
            // the pixel glyph's 6 rows = the modern face's lower-case height ~ half its size: sized so the words read as
            // large as before, then laid with their middles where the old ones' were
            const float baseFs = (px3_ ? px3_->FontSize : ImGui::GetFontSize()) * noticeUi_;
            const float wordPx = 6.0f * kWordCell * ppm * 1.55f, namePx = 6.0f * kNameCell * ppm * 1.55f;
            const ImVec4 gold(1.0f, 0.78f, 0.36f, 1.0f), white(0.96f, 0.96f, 0.94f, 1.0f);
            noticeText(pGui, "discovery", cw * 0.5f, wordY - 0.62f * wordPx, wordPx / maxf(1.0f, baseFs), a, gold,
                       /*tracking=*/0.10f * wordPx / maxf(0.01f, noticeUi_));
            noticeText(pGui, achLabel_.c_str(), cw * 0.5f, nameY - 0.62f * namePx, namePx / maxf(1.0f, baseFs), a, white,
                       /*tracking=*/0.03f * namePx / maxf(0.01f, noticeUi_));
        }
    }
    // -- v1's BANNER: IN THE WORLD NOW (see tickDiscovery) -- this 2D one is kept, off, for a look back ----------
    constexpr float achA = 0.0f;
    if (achA > 0.0f) {
        // #achv sits at calc(50% - 350px), which on a 1080-line window is a
        // fifth of the way down. Proportional rather than a fixed 350 so it
        // does not walk into the middle of a short window.
        // TWENTY PIXELS UP, BOTH LINES (user 2026-09-20: "move the
        // discovery text along with the projectile text up 20 pixels on
        // the screen"). A RAW twenty, not scaled by noticeUi_: the ask is
        // in screen pixels on the display it was read on, and multiplying
        // it by the interface scale would make it thirty-seven there.
        const float top = ch * 0.20f - kNoticeRaiseP;
        // -- A QUARTER SMALLER, AND EVERY NUMBER OF IT ---------------
        //
        // (user 2026-09-20: "decrease the discovery banner text by 25%".)
        //
        // ONE FACTOR OVER THE WHOLE BANNER rather than two smaller type
        // sizes typed in. The tracking and the gap between the two lines
        // are part of how a label is set -- shrink the glyphs and leave
        // the letter-spacing where it was and it stops reading as one
        // word -- so the scale multiplies all four.
        noticeText(pGui, "discovery", cw * 0.5f, top, 1.0f * kBannerScale, achA,
                   kBadgeGold, /*tracking=*/6.0f * kBannerScale);
        noticeText(pGui, achLabel_.c_str(), cw * 0.5f,
                   top + 26.0f * kBannerScale * noticeUi_, 1.9f * kBannerScale, achA,
                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f), /*tracking=*/4.0f * kBannerScale);
    }

    // -- "loading..." UNDER THE CROSSHAIR WHILE [G]'s DESTINATION LOADS --
    //
    // (user 2026-09-27: "having a loading... text display underneath the
    //  cursor. make sure the text is gold.") The banner's gold, the
    // game's one gold; the crosshair is the window's centre, and the line
    // sits a little under it. A slow breath in the alpha says it is alive.
    if (hopPending()) {
        // A GOLD BAR UNDER THE WORDS fills as the destination's ring comes
        // in, over the game -- which goes on (user 2026-09-27: "have the
        // loading text with the bar stay on the screen without taking the
        // player away from the game"). A PILL, twice the first bar's
        // thickness ("make the loading bar twice as thick and make it pill
        // shape"): both ends round, the fill a pill of its own inside the
        // track, and never narrower than it is tall so it stays one.
        // ...NOT ANY MORE: THE BAR IS VOXELS IN THE WORLD since 2026-10-07 (user: "make the
        // loading bar out of voxels just like the slider") -- see ForestApp::tickLoadBar3d.
        // The pill is kept below, not drawn.
        if (false) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const float bw = 220.0f * noticeUi_, bh = 6.0f * noticeUi_, rr = bh * 0.5f;
            const float bx = cw * 0.5f - bw * 0.5f, by = ch * 0.5f + 44.0f * noticeUi_;
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), IM_COL32(20, 18, 12, 170), rr,
                              ImDrawFlags_RoundCornersAll);
            const float fw = maxf(bh, bw * clampf(hopProgress(), 0.0f, 1.0f));
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + fw, by + bh), ImGui::ColorConvertFloat4ToU32(kBadgeGold),
                              rr, ImDrawFlags_RoundCornersAll);
        }
        const float breath = 0.75f + 0.25f * float(std::sin(simMs_ * 0.006));
        // HALF THE SIZE IT WAS (user 2026-09-27: "making the loading text and
        // the oak forest text 50% smaller") -- the biome label is the same call.
        // (THE WORD IS 3D NOW, over the voxel bar -- user 2026-10-07: "make the loading
        // text also 3d" -- see ForestApp::tickLoadBar3d. Not drawn here any more.)
        if (false) noticeText(pGui, "loading...", cw * 0.5f, ch * 0.5f + 22.0f * noticeUi_, 0.5f, breath, kBadgeGold,
                   /*tracking=*/1.5f);
    }

    drawParrotNote(pGui, cw, ch);
    drawEditorHud(pGui, cw, ch);   // (the map editor -- fps.bat [Tab], player/app_mapedit.cpp)
    // -- "you got skunked" UNDER THE CROSSHAIR, in the gas's own green,
    //    for two and a half seconds after you walk into a skunk's cloud --
    // ...REMOVED (user 2026-10-18: "remove the you got skunked text"): the gas still hurts, the words are gone
    constexpr bool kSkunkedNotice = false;
    if (kSkunkedNotice) {
        const double age = simMs_ - skunkedAtMs_;
        if (age >= 0.0 && age < 2500.0) {
            const float a = age < 200.0 ? float(age / 200.0) : age > 1800.0 ? float((2500.0 - age) / 700.0) : 1.0f;
            noticeText(pGui, "you got skunked", cw * 0.5f, ch * 0.5f + 60.0f * noticeUi_, 0.6f, a,
                       ImVec4(0.78f, 0.82f, 0.40f, 1.0f), /*tracking=*/1.5f);
        }
    }
    // THE "press g to respawn" HINT IS GONE (user 2026-09-26: "remove the
    // press g to respawn text"). [G] itself still respawns; noticeKeyLine
    // is kept for any later key prompt.
    //
    // -- "hold tab to teleport", ON THIS MACHINE'S FIRST BOOT ONLY --------
    //
    // (user 2026-10-01: "add the 'hold tab to teleport' text when the player
    //  first boots up the game on their machine. dont let it say it again
    //  if they launch the game a second time".) The old hint's clock and
    // blinks -- kHintDelayMs after the first spawn, kHintBlinks of them --
    // with "tab" in the gold. ONCE PER MACHINE, not per launch: a marker
    // in %LOCALAPPDATA% (beside the window placement) is written the moment
    // it shows, and a launch that finds it never shows it. Pressing Tab
    // first counts as having seen it (tabUsed_). --background never
    // writes the marker, so a test run cannot use up a player's first boot.
    // -- ...AND IT IS NOT SHOWN ANY MORE (user 2026-10-07: "remove the tab keybind") --
    // Tab no longer teleports; the pause menu's compass does. Kept, switched off.
    if (false && !hintSpent_ && !world_.levelOn() && deathAtMs_ < 0.0) {
        if (!tabHintChecked_) {
            tabHintChecked_ = true;
            if (tabHintSeen()) hintSpent_ = true;
        }
        if (tabUsed_) {   // found it unaided: nothing to teach, now or next launch
            hintSpent_ = true;
            if (!opt_.background) markTabHintSeen();
        }
        // V2_HINT_HOLD=1: up from the first frame and held steady, for a
        // --shot-ui to look at (headless frames cannot be aimed at a blink).
        static const bool hold = std::getenv("V2_HINT_HOLD") != nullptr;
        if (hold) {
            noticeKeyLine(pGui, cw * 0.5f, ch * 0.5f + 60.0f * noticeUi_, 1.0f, "hold tab to teleport", "tab");
            return;
        }
        const double age = simMs_ - spawnAtMs_ - kHintDelayMs;
        if (!hintSpent_ && age >= 0.0) {
            if (!hintSaid_) {
                hintSaid_ = true;
                if (!opt_.background) markTabHintSeen();
                std::printf("v2: hint -- hold tab to teleport (first boot)\n");
                std::fflush(stdout);
            }
            if (age >= kHintShowMs) {
                hintSpent_ = true;
            } else {
                const double ph = std::fmod(age, kHintBlinkMs);
                float a = 0.0f;
                if (ph < kHintBlinkOnMs)
                    a = float(std::min(1.0, std::min(ph / kHintRampMs, (kHintBlinkOnMs - ph) / kHintRampMs)));
                if (a > 0.0f)
                    noticeKeyLine(pGui, cw * 0.5f, ch * 0.5f + 60.0f * noticeUi_, a, "hold tab to teleport",
                                  "tab");
            }
        }
    }
}

void ForestApp::noticeText(Gui *pGui, const char *text, float cx, float topY, float scale, float alpha,
                    const ImVec4 &col, float tracking) {
    (void)pGui;
    if (!text || !*text) return;
    // IN THE NEW UI'S FACE (user 2026-11-19: "all text that appears after hitting enter on a command should be in the new
    // ui"): sized as ever -- the pixel face's size times the scale, so every notice keeps its place -- but lettered in the
    // panel's Jost (yFont_), the big one (yBigFont_) for big words so nothing is a stretched bitmap. px3 when Jost is not
    // there
    const float baseFs = px3_ ? px3_->FontSize : ImGui::GetFontSize();
    const float px = baseFs * scale * noticeUi_;
    ImFont *face = yFont_ ? ((yBigFont_ && px > 1.4f * yFont_->FontSize) ? yBigFont_ : yFont_) : (px3_ ? px3_ : ImGui::GetFont());
    // Tracked out by drawing a glyph at a time: v1 sets letter-spacing on
    // this banner and that spacing is most of why it reads as a label
    // rather than as a word. ImGui has no such style, so the advance is
    // stepped by hand.
    const float sp = tracking * noticeUi_;
    const auto adv = [&](char ch) {
        const char one[2] = {ch, 0};
        return face->CalcTextSizeA(px, 1e9f, 0.0f, one).x;
    };
    float wide = 0.0f;
    for (const char *p = text; *p; ++p) wide += adv(*p) + sp;
    wide -= sp;
    // ...AND THE FACE'S OWN TRACKING OFF THE LAST LETTER (user 2026-11-19, the game over words: "center these words
    // better"): a tracked face (Jost, GlyphExtraSpacing) carries its spacing in every advance, the last letter's too
    if (face->ConfigData) wide -= face->ConfigData->GlyphExtraSpacing.x * (px / maxf(1.0f, face->FontSize));
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const float shadow = maxf(1.0f, 2.0f * noticeUi_);
    float x = floorf(cx - wide * 0.5f);
    for (const char *p = text; *p; ++p) {
        const char one[2] = {*p, 0};
        dl->AddText(face, px, ImVec2(floorf(x + shadow), floorf(topY + shadow)), IM_COL32(0, 0, 0, int(alpha * 184.0f)), one);
        dl->AddText(face, px, ImVec2(floorf(x), floorf(topY)),
                    IM_COL32(int(col.x * 255.0f), int(col.y * 255.0f), int(col.z * 255.0f), int(alpha * 255.0f)), one);
        x += adv(*p) + sp;
    }
}

void ForestApp::noticeKeyLine(Gui *pGui, float cx, float topY, float alpha, const char *kText,
                       const char *key) {
    (void)pGui;
    if (px3_) ImGui::PushFont(px3_);
    // 1.25 ONCE, AND A QUARTER OFF IT (user 2026-09-20: "shrink the press
    // g to respawn by 25%"). Written as the product rather than as 0.9375
    // so the number that was tuned and the cut that was asked for stay
    // legible as two separate decisions.
    const float s = 1.25f * 0.75f * noticeUi_;
    // WHICH LETTERS ARE THE KEY, found rather than counted -- the accent
    // cannot drift onto the wrong letter if the wording is ever reworded.
    const std::string t(kText);
    const std::string k = std::string(" ") + key + " ";
    const size_t g = t.find(k);
    const size_t gi = (g == std::string::npos) ? t.size() : g + 1;
    const size_t ge = (g == std::string::npos) ? t.size() : gi + k.size() - 2;
    float wide = 0.0f;
    for (size_t i = 0; i < t.size(); ++i) {
        char one[2] = {t[i], 0};
        wide += ImGui::CalcTextSize(one).x * s;
    }
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ImFont *face = px3_ ? px3_ : ImGui::GetFont();
    const float px = ImGui::GetFontSize() * s;
    const float shadow = maxf(1.0f, 2.0f * noticeUi_);
    float x = cx - wide * 0.5f;
    for (size_t i = 0; i < t.size(); ++i) {
        char one[2] = {t[i], 0};
        const ImVec4 c = (i >= gi && i < ge) ? kBadgeGold : ImVec4(0.94f, 0.94f, 0.92f, 1.0f);
        dl->AddText(face, px, ImVec2(x + shadow, topY + shadow),
                    IM_COL32(0, 0, 0, int(alpha * 184.0f)), one);
        dl->AddText(face, px, ImVec2(x, topY),
                    IM_COL32(int(c.x * 255.0f), int(c.y * 255.0f), int(c.z * 255.0f),
                             int(alpha * 255.0f)),
                    one);
        x += ImGui::CalcTextSize(one).x * s;
    }
    if (px3_) ImGui::PopFont();
}

// THE TROPHY over a discovery (game/assets/decoration/trophy.vox, the user's) -- one model, loaded with the crafting
// showcase's (its own colours, matched exactly)
void ForestApp::loadTrophy() {
    VoxModel vm;
    std::string err;
    if (!voxLoad(v2::asset("game/assets/decoration/trophy.vox"), &vm, &err)) {
        std::printf("  trophy   OFF: %s%c", err.c_str(), 10);
        return;
    }
    trophyModel_ = world_.addFlyerModel(vm, "trophy", &trophySx_, &trophySy_, &trophySz_, false, 0);
}

// THE DISCOVERY IN THE WORLD (user 2026-10-13): v1's banner's words and timing -- gold "discovery", the white name under
// it, kAchFadeMs in, kAchHoldMs held, kAchFadeMs out -- as holo text 3 m out in the view's upper middle, with the TROPHY
// turning over them at the crafting showcase's pace. Re-laid each frame on the view, as the E menu is.
void ForestApp::tickDiscovery(float dt) {
    float a = 0.0f;
    if (achAtMs_ >= 0.0) {
        const double age = simMs_ - achAtMs_;
        if (age >= kAchHoldMs + kAchFadeMs) achAtMs_ = -1.0;
        else if (age < kAchFadeMs) a = float(age / kAchFadeMs);
        else if (age < kAchHoldMs) a = 1.0f;
        else a = float((kAchHoldMs + kAchFadeMs - age) / kAchFadeMs);
    }
    V2Holo &word = tracer_.holo[kHoloAch0], &name = tracer_.holo[kHoloAch0 + 1];
    if (a <= 0.0f || menuOpen_) {
        word = V2Holo{};
        name = V2Holo{};
        world_.publishTrophy(false, trophyModel_, trophySx_, trophySy_, trophySz_, pos_, camRight(), camUp(), forward());
        trophySpin_ = 0.0f;
        return;
    }
    trophySpin_ += dt;
    const Vec3 F = forward(), R = camRight(), U = camUp();
    // (6 rows a glyph: 10 cm and 11 cm tall) -- the name under the word 25% smaller, 0.024 -> 0.018 (user 2026-10-13:
    // "the text under discovery.... make it 25% smaller")
    constexpr float kReach = 3.0f, kWordCell = 0.016f, kNameCell = 0.018f;
    const Vec3 mid = player_.eyePosition() + F * kReach + U * (0.48f * kReach);   // the view's upper middle ("move the discovery text/trophy up on the screen more")
    const float3 r3(R.x, R.y, R.z), u3(U.x, U.y, U.z);
    const float k = 0.8f * 4.0f;                     // the menus' ink (goldInk / the labels' white)
    if (kAchUiText) {   // (the words are drawNoticeGui's now, in the modern face -- 2026-11-23)
        word = V2Holo{};
        name = V2Holo{};
    } else {
        holoSetWord(word, "discovery", float3(mid.x, mid.y, mid.z), r3, u3, kWordCell, float3(k, k * 0.72f, k * 0.25f) * a);
        const Vec3 nm = mid - U * (3.0f * kWordCell + 3.0f * kNameCell + 0.05f);
        holoSetWord(name, achLabel_, float3(nm.x, nm.y, nm.z), r3, u3, kNameCell, float3(k, k, k) * a);
    }
    // THE TROPHY over the words, turning about the view's up (kCraftSpinRad's 0.45 rad/s), bobbing as the showcase does
    // (held still 2026-11-18 -- user: "stop rotating objects in the ui"; TURNING AGAIN 2026-11-23 -- user: "make the trophy
    //  asset spin instead of staying still": the old 0.45 rad/s, one turn in ~14 s, on the discovery's own clock)
    constexpr float kTrophySpinRad = 0.45f;
    const float spin = kTrophySpinRad * trophySpin_;
    const Vec3 tr = R * cosf(spin) + F * sinf(spin), ti = F * cosf(spin) - R * sinf(spin);
    // (25% SMALLER -- user 2026-12-07: "make the trophy above the discovery text 25% smaller": its frame scaled kTrophyScale
    //  about its middle, as the placed campfire's is; its foot kept the same 0.18 m over the words, the middle lowered to suit)
    constexpr float kTrophyScale = 0.75f;
    const Vec3 tc = mid + U * (3.0f * kWordCell + 0.18f + kTrophyScale * 0.5f * float(trophySy_) * VOXEL_M + 0.04f * sinf(1.6f * trophySpin_));
    // ...TILTED TOWARDS YOU a little, its top coming at you (user 2026-10-13: "then rotate it forward a little" -> "or tilt
    // it rather"): the turned frame turned again about the view's right, as the E menu's steak is
    constexpr float kTilt = 0.35f;   // ~20 degrees
    const float ct = cosf(kTilt), st = sinf(kTilt);
    const auto tilt = [&](const Vec3 &v) { return v * ct + cross(R, v) * st + R * (dot(R, v) * (1.0f - ct)); };
    world_.publishTrophy(true, trophyModel_, trophySx_, trophySy_, trophySz_, tc, tilt(tr) * kTrophyScale, tilt(U) * kTrophyScale,
                         tilt(ti) * kTrophyScale);
}

// THE T CONSOLE IN THE WORLD (user 2026-10-19: "have the text box appear in the top middle of the screen" -> "and put
// the text in 3d space like the rest of the 3D ui"): the typed line, its caret, the completion's ghost and, after Enter,
// the reply -- holo words 3 m out at the bottom left of the view, re-laid each frame on the view as the discovery is.
// The ImGui box (app_gui.cpp) still takes the keys -- focus, Tab, Enter, Escape -- but draws nothing.
//
// THE LINE IS kConLine GLYPHS (three slots) AND WRAPS, up to kConLines, the last ones showing when it is longer (a /vibe
// request is a sentence or three). Left-aligned in a box in the corner, so typing grows rightward and the text
// never slides; the reply is word-wrapped, left-aligned too. kHoloCons slots, all a menu's (in front of the world).
extern Vec3 gViewPos, gViewDir;   // the camera as last drawn (platform/app_frame.cpp)
int gConsoleCaret = 0;   // the caret's byte in consoleBuf_, kept by the box's CallbackAlways
// THE T BOX IN THE PANEL'S LOOK (user 2026-11-19: "also make an led go around the box after you type something in" +
// "change the pixel text to the more modern text that the rest of the ui is using"): tickConsole3d still lays the box out
// -- the rows, the caret, the ghost, the reply's wrap and fade -- but writes it here instead of as words in the world, and
// drawConsoleBox draws it in the UI pass: the panel's dark glass pill, the panel's face (yFont_), its LED round the edge,
// typing or answering. kConBoxUi false: the pixel words and the in-world pill as before
static constexpr bool kConBoxUi = true;
struct ConBoxItem {
    int row = 0, col = 0;
    std::string s;
    float bright = 1.0f;   // (the menus' white times this -- the ghost 0.3, the matches 0.22)
    bool gold = false;     // (the caret)
};
static struct {
    bool on = false;
    float alpha = 1.0f;
    std::vector<std::string> rowText;   // (each row's own text: where a column falls is measured along it)
    std::vector<ConBoxItem> items;
    int minCols = 0;                    // (typing: the box is this many columns of the row's text wide at least)
} gConBox;
void yLed(ImDrawList *dl, ImVec2 la, ImVec2 lb, float rIn, float u, float size, float phase);   // ui/app_gui.cpp
void yGlassBody(ImDrawList *d, ImVec2 a, ImVec2 b, float r, ImU32 body, float clearH);         // ui/app_gui.cpp (the tabs' glass)
// THE /help LIST (user 2026-11-19: "only show all the commands when the players types /help and presses enter.. then the
// player can scroll down the list"): opened by Enter on "/help" (ui/app_gui.cpp, which then keeps the box open), shut with
// the box; gHelpScroll in rows (eased toward gHelpScrollTo, the wheel's)
static bool gHelpList = false;
static float gHelpScroll = 0.0f, gHelpScrollTo = 0.0f;
void v2HelpOpen(bool on) {
    gHelpList = on;
    gHelpScroll = gHelpScrollTo = 0.0f;
}
bool v2HelpIsOpen() { return gHelpList; }

void ForestApp::tickConsole3d() {
    gConBox.on = false;
    gConBox.items.clear();
    gConBox.rowText.clear();
    V2Holo *slot = &tracer_.holo[kHoloCon0];
    for (int i = 0; i < kHoloCons; ++i) slot[i] = V2Holo{};
    const double now = nowSeconds();
    const bool open = consoleOpen_;
    const bool reply = !open && !consoleMsg_.empty() && now < consoleMsgUntil_;
    if (!open && !reply) return;
    constexpr int kConLine = 36, kConLines = 3;
    constexpr float kReach = 3.0f, kCell = 0.012f;   // (a glyph 7 cm tall 3 m out; the discovery's name is 0.018)
    const float pitch = float(kHoloAdvance) * kCell, lineH = float(kHoloRows + 3) * kCell;
    // ON THE CAMERA, NOT THE EYE (user 2026-10-20: "the command box doesnt open in the right place or the right
    // dimensions when in 3rd person"): F5 puts the camera 4 m behind the eye (or in front of it, looking back), so
    // words laid kReach out from the EYE stood 7 m from the camera -- small, off the corner -- or behind it. The view
    // as last drawn (gViewPos/gViewDir, app_frame.cpp), its right and up as camRight/camUp make them.
    const bool outside = view_ != 0 && lengthSq(gViewDir) > 1e-6f;
    const Vec3 F = outside ? normalize(gViewDir) : forward();
    Vec3 R = cross(F, Vec3(0.0f, 1.0f, 0.0f));
    R = lengthSq(R) > 1e-6f ? normalize(R) : camRight();
    const Vec3 U = cross(R, F);
    const Vec3 viewEye = outside ? gViewPos : player_.eyePosition();
    // BOTTOM LEFT AGAIN (user 2026-10-20: "put the text command box at the bottom left again"; it was the top middle,
    // then the middle): the pill's corner kConMarginPx in from the view's own bottom-left at kReach -- the camera's
    // fov (viewFov, the sights' zoom included) and the frame's aspect, as Camera::gpu frames it. `top` is the first
    // line's top centre, set by anchor() once the box's size is known, so the box grows UPWARD and the caret never moves
    constexpr float kConMarginPx = 24.0f, kPillPad = 2.5f;
    const Falcor::ref<Fbo> &fbo = getTargetFbo();
    const float fbW = fbo ? float(fbo->getWidth()) : 1280.0f, fbH = fbo ? maxf(1.0f, float(fbo->getHeight())) : 720.0f;
    const float halfH = std::tan(0.5f * viewFov() * PI / 180.0f) * kReach, halfW = halfH * fbW / fbH;
    const float marginM = kConMarginPx / fbH * 2.0f * halfH;
    const Vec3 corner = viewEye + F * kReach - R * (halfW - marginM) - U * (halfH - marginM);
    Vec3 top = corner;
    const auto anchor = [&](float wide, int rows) {
        const float inkH = float(rows - 1) * lineH + float(kHoloRows) * kCell;
        const float r = 0.5f * inkH + kPillPad * kCell;
        // (IN THE MIDDLE OF THE SCREEN -- user 2026-11-19: "when pressing t.. have the command box appear in the middle of
        //  the screen to type": centred on the view both ways, its lines' middle on the view's middle -- the bottom-left
        //  corner's place kept as `corner`, unused here)
        (void)r;
        top = viewEye + F * kReach + U * (0.5f * inkH);
    };
    const float3 r3(R.x, R.y, R.z), u3(U.x, U.y, U.z);
    const float k = 0.8f * 4.0f;   // the menus' ink (goldInk / the labels' white)
    const float3 white(k, k, k), gold(k, k * 0.72f, k * 0.25f);
    int used = 0;
    // `s` on line `row` from column `col` of a line starting at `left`, cut into slot-sized words (blank ones skipped;
    // the last slot is the pill's)
    const auto run = [&](const Vec3 &left, int row, int col, const std::string &s, const float3 &tint) {
        if (kConBoxUi) {   // (recorded for drawConsoleBox -- the tint read back as a brightness, and the gold caret)
            ConBoxItem it;
            it.row = row, it.col = col, it.s = s;
            it.bright = maxf(0.0f, tint.x / k);
            it.gold = tint.z < 0.5f * tint.x;
            gConBox.items.push_back(it);
            return;
        }
        for (size_t at = 0; at < s.size() && used < kHoloCons - 1; at += size_t(kHoloMaxGlyphs)) {
            const std::string part = s.substr(at, size_t(kHoloMaxGlyphs));
            if (part.find_first_not_of(' ') == std::string::npos) continue;
            const float w = float(holoWidthCells(part)) * kCell;
            const Vec3 m = left + R * (float(col + int(at)) * pitch + 0.5f * w) -
                           U * (float(row) * lineH + 0.5f * float(kHoloRows) * kCell);
            holoSetWord(slot[used++], part, float3(m.x, m.y, m.z), r3, u3, kCell, tint);
        }
    };
    // THE PILL (user 2026-10-19: "create a pill box around the text box. make it a translucent grey box"): the glass
    // grey, round-ended, around `rows` lines `wide` metres across centred on the view, kPillPad cells clear of the ink
    // above and below and a radius clear at each end. Its own slot, the last, drawn under the words (Tonemap pillCover)
    const auto pill = [&](float wide, int rows, float alpha) {
        if (kConBoxUi) {
            (void)wide, (void)rows;
            gConBox.on = true;
            gConBox.alpha = clampf(alpha * 2.0f, 0.0f, 1.0f);   // (the pill's 0.5 is the box whole)
            return;
        }
        const float inkH = float(rows - 1) * lineH + float(kHoloRows) * kCell;
        const float r = 0.5f * inkH + kPillPad * kCell;
        const Vec3 c = top - U * (0.5f * inkH);
        V2Holo &h = slot[kHoloCons - 1];
        h = V2Holo{};
        h.org = float3(c.x, c.y, c.z);
        h.right = r3;
        h.up = u3;
        h.cell = r;
        h.pad1 = 0.5f * wide + r;
        h.pad0 = 6.0f;
        h.count = 1u;   // (a slot with no glyphs is not live)
        std::memcpy(&h.bits[0].x, &alpha, sizeof alpha);
    };

    if (reply) {
        // Solid first and only fading over the last kConsoleMsgFade seconds, so a reply still being read does not dim
        const float left = float(consoleMsgUntil_ - now);
        const float a = left >= kConsoleMsgFade ? 1.0f : left / kConsoleMsgFade;
        std::vector<std::string> lines;
        size_t p = 0;
        while (p <= consoleMsg_.size() && int(lines.size()) < kConLines) {
            size_t e = consoleMsg_.find('\n', p);
            if (e == std::string::npos) e = consoleMsg_.size();
            std::string para = consoleMsg_.substr(p, e - p);
            while (!para.empty() && (para.back() == '\r' || para.back() == ' ')) para.pop_back();
            // greedy word wrap at kConLine; a word longer than a line is cut
            while (!para.empty() && int(lines.size()) < kConLines) {
                size_t cut = para.size();
                if (cut > size_t(kConLine)) {
                    cut = para.find_last_of(' ', size_t(kConLine));
                    if (cut == std::string::npos || cut == 0) cut = size_t(kConLine);
                }
                lines.push_back(para.substr(0, cut));
                para = para.substr(cut);
                while (!para.empty() && para[0] == ' ') para.erase(0, 1);
            }
            p = e + 1;
        }
        if (lines.empty()) return;
        // LEFT-ALIGNED in the corner's box, as wide as its widest line
        int widest = 0;
        for (const std::string &l : lines) widest = std::max(widest, int(l.size()));
        const float wide = float(widest * kHoloAdvance - (kHoloAdvance - kHoloCols)) * kCell;
        anchor(wide, int(lines.size()));
        gConBox.rowText = lines, gConBox.minCols = 0;
        const Vec3 ll = top - R * (0.5f * wide);
        for (size_t i = 0; i < lines.size(); ++i) run(ll, int(i), 0, lines[i], white * a);
        pill(wide, int(lines.size()), 0.5f * a);
        return;
    }

    // THE LINE: "> " and what is typed, in fixed kConLine-glyph rows from a left edge half a full row left of centre
    const std::string buf = netMasked(consoleBuf_);   // (a /login's password as stars)
    const std::string text = "> " + buf;
    const int caret = 2 + std::max(0, std::min(gConsoleCaret, int(buf.size())));
    const int total = std::max(int(text.size()), caret + 1);
    const int rows = (total + kConLine - 1) / kConLine;
    const int first = std::min(std::max(0, rows - kConLines), caret / kConLine);   // the last rows, unless the caret is above them
    // the box is the full kConLine wide whatever is typed, as tall as the rows showing
    const float lineW = float(kConLine * kHoloAdvance - (kHoloAdvance - kHoloCols)) * kCell;
    anchor(lineW, std::min(kConLines, rows - first));
    for (int r = first; r < first + kConLines && r < rows; ++r)
        gConBox.rowText.push_back(r * kConLine < int(text.size()) ? text.substr(size_t(r * kConLine), size_t(kConLine)) : std::string());
    gConBox.minCols = kConLine;
    const Vec3 left = top - R * (0.5f * lineW);
    for (int r = first; r < first + kConLines && r * kConLine < int(text.size()); ++r)
        run(left, r - first, 0, text.substr(size_t(r * kConLine), size_t(kConLine)), white);
    pill(lineW, std::min(kConLines, rows - first), 0.5f);
    // THE CARET, an underscore under the character it sits before, gold and blinking
    if (std::fmod(now, 1.0) < 0.6 && caret / kConLine - first < kConLines)
        run(left, caret / kConLine - first, caret % kConLine, "_", gold);
    // THE GHOST -- the rest of the best match, dimmed straight after the text, and how many there are when more than one.
    // Only while something is typed: an empty line would otherwise show "/locate" as though it had been
    if (!buf.empty()) {
        const std::vector<std::string> hits = completions(buf);
        if (!hits.empty()) {
            const size_t cut = buf.find_last_of(' ');
            const size_t tokStart = (cut == std::string::npos) ? 0 : cut + 1;
            std::string rest = hits[0].substr(std::min(hits[0].size(), buf.size() - tokStart));
            if (rest.size() > size_t(kHoloMaxGlyphs)) rest.resize(size_t(kHoloMaxGlyphs));
            const int end = int(text.size());
            const int row = end / kConLine - first;
            if (!rest.empty() && row >= 0 && row < kConLines) {
                run(left, row, end % kConLine, rest, white * 0.3f);
                if (hits.size() > 1) {
                    char tb[48];
                    std::snprintf(tb, sizeof tb, " (%d matches, tab)", int(hits.size()));
                    run(left, row, end % kConLine + int(rest.size()), tb, white * 0.22f);
                }
            }
        }
    }
}

static float gHelpTestAt[2] = {0.0f, 0.0f};   // (V2_HELP_TEST: the third pill showing's middle)
int v2ChatRows(const std::string **s, const float **a, const uint32_t **c);   // player/app_net.cpp: the chat log's rows
extern char gRingName[48];   // (ui/app_room.cpp: the inventory ring's chosen name -- drawConsoleBox draws it)
extern char gAmmoText[16];
extern bool gAmmoLeft;    // (ui/app_room.cpp: the gun's count, where it stands on screen -- drawn below in Jost)
extern float gAmmoX, gAmmoY, gAmmoPx;
extern double gAmmoAtMs;
void ForestApp::drawConsoleBox(Gui *pGui, float fbH) {
    // THE CHAT LOG, bottom left, in the panel's look (player/app_net.cpp tickChat3d makes the rows): the face, the glass,
    // each row its own colour and fade -- see v2ChatRows
    {
        const std::string *cs = nullptr;
        const float *ca = nullptr;
        const uint32_t *cc = nullptr;
        const int nRows = v2ChatRows(&cs, &ca, &cc);
        if (nRows > 0 && !cinema_) {
            styleV2 style(pGui, px3_, 1.0f, fbH);
            px3Font face(yFont_ ? yFont_ : px3_);
            const float u = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
            ImFont *font = ImGui::GetFont();
            const float fs = ImGui::GetFontSize(), lineH = floorf(fs * 1.35f);
            float wide = 0.0f, alpha = 0.0f;
            for (int i = 0; i < nRows; ++i)
                wide = maxf(wide, font->CalcTextSizeA(fs, 1e9f, 0.0f, cs[i].c_str()).x), alpha = maxf(alpha, ca[i]);
            const float padX = floorf(u * 1.0f), padY = floorf(u * 0.55f);
            const float bw = wide + 2.0f * padX, bh = float(nRows) * lineH + 2.0f * padY;
            const ImVec2 ds = ImGui::GetIO().DisplaySize;
            // (IN THE MIDDLE, over where the T box opens -- user 2026-11-19: "after typing /join you are still displaying the
            //  box in the bottom left of the screen... display it in the middle like everything else")
            const ImVec2 a(floorf(0.5f * (ds.x - bw)), floorf(0.5f * ds.y - u * 2.2f - bh)), b(a.x + bw, a.y + bh);
            ImDrawList *dl = ImGui::GetBackgroundDrawList();
            const float r = minf(0.5f * bh, u * 1.4f);
            for (int k = 0; k < 6; ++k) {
                const float st = u * 0.07f, g = st * (float(k) + 0.5f), fk = 1.0f - float(k) / 6.0f;
                dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * fk * fk * alpha)), r + g, 0, st + 0.5f);
            }
            yGlassBody(dl, a, b, r, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.80f * alpha)), bh * 0.6f);
            for (int i = 0; i < nRows; ++i) {
                const uint32_t col = (cc[i] & ~IM_COL32_A_MASK) | (uint32_t(clampf(ca[i], 0.0f, 1.0f) * 235.0f) << IM_COL32_A_SHIFT);
                dl->AddText(font, fs, ImVec2(a.x + padX, floorf(a.y + padY + float(i) * lineH + 0.5f * (lineH - fs))), col, cs[i].c_str());
            }
        }
    }
    // V2_HELP_TEST=1 (a TEST, the dropdown's way -- ImGui's own mouse queue): the box opens at frame 150, the /help list at
    // 170, the pointer onto the third pill at 200 and a click at 205; "v2: /help -- ran ..." says it took
    if (const char *t = std::getenv("V2_HELP_TEST"); t && *t == '1') {
        ImGuiIO &io = ImGui::GetIO();
        const int f = ImGui::GetFrameCount();
        if (f == 150) setConsoleOpen(true);
        if (*t == '1' && t[1] == 't') {   // (V2_HELP_TEST=1t: TYPED -- "/help", Enter, then "abc": does the line still take keys?)
            if (f == 160) io.AddInputCharactersUTF8("/help");
            if (f == 165) io.AddKeyEvent(ImGuiKey_Enter, true);
            if (f == 167) io.AddKeyEvent(ImGuiKey_Enter, false);
            if (f == 175) std::printf("v2: help test -- after Enter: box %s, list %s, line \"%s\"\n", consoleOpen_ ? "open" : "shut",
                                      gHelpList ? "up" : "gone", consoleBuf_);
            if (f == 177) io.AddMousePosEvent(20.0f, 20.0f);   // (a click on nothing first -- the field must take the keys back)
            if (f == 178) io.AddMouseButtonEvent(0, true);
            if (f == 180) io.AddMouseButtonEvent(0, false);
            if (f == 185) io.AddInputCharactersUTF8("abc");
            if (f == 200) std::printf("v2: help test -- typed abc: line \"%s\"\n", consoleBuf_);
        } else if (f == 170) v2HelpOpen(true), std::printf("v2: help test -- list open\n");
        if (f >= 200 && f < 240) io.AddMousePosEvent(gHelpTestAt[0], gHelpTestAt[1]);
        if (f == 205) io.AddMouseButtonEvent(0, true), std::printf("v2: help test -- click at %.0f %.0f\n", gHelpTestAt[0], gHelpTestAt[1]);
        if (f == 208) io.AddMouseButtonEvent(0, false);
        if (f == 260) std::printf("v2: help test -- box %s, list %s\n", consoleOpen_ ? "open" : "shut", gHelpList ? "up" : "gone");
        std::fflush(stdout);
    }
    // THE INVENTORY RING'S NAME (ui/app_room.cpp gRingName -- user 2026-11-20: "replace the text in the middle with our new
    // modern text"): the panel's face (yFont_, Jost, its letters spaced and in capitals), in the middle of the view -- the
    // ring's middle
    {
        if (gRingName[0] && !cinema_) {   // (the cinema draws the console only -- see the call in app_gui.cpp)
            styleV2 rs(pGui, px3_, 1.0f, fbH);
            px3Font rf(yFont_ ? yFont_ : px3_);
            ImFont *f = ImGui::GetFont();
            // (THE Esc PANEL'S LETTERING, EXACTLY -- user 2026-11-20: "remove the outline on the text in the inventory in the
            //  middle.. the lettering should match the esc ui": its size (the panel's line, 1x), its white, no halo)
            const float size = ImGui::GetFontSize() * rs.scale * 1.5f;   // (50% larger -- user 2026-11-20, right after)
            const float trail = f->ConfigData ? f->ConfigData->GlyphExtraSpacing.x * (size / maxf(1.0f, f->FontSize)) : 0.0f;
            const ImVec2 ts = f->CalcTextSizeA(size, 1e9f, 0.0f, gRingName);
            const ImVec2 mid(0.5f * ImGui::GetIO().DisplaySize.x, 0.5f * ImGui::GetIO().DisplaySize.y);
            const ImVec2 at(floorf(mid.x - 0.5f * (ts.x - trail)), floorf(mid.y - 0.5f * ts.y));
            ImGui::GetBackgroundDrawList()->AddText(f, size, at, IM_COL32(255, 255, 255, 255), gRingName);
        }
    }
    // THE AMMO COUNT, IN THE PANEL'S FACE (user 2026-11-20: "the ammo counter ... is still using the old pixel text... use
    // the new modern text"): where setStackBadge put it (gAmmoX/Y, beside the gun as the [K] card places it), Jost, white,
    // a soft shadow under it so it reads over the bright sky -- while it is fresh (set this frame or the last few)
    // ...BACK IN THE PIXEL TEXT (user 2026-12-18: "make the ammo count the pixel text"): the game's own px3 face, at a whole
    // number of its cells -- a multiple of ten pixels (app_hud.inl: only those land each cell on whole screen pixels), so the
    // squares stay square -- the nearest one to the size it had
    if (gAmmoText[0] && gAmmoAtMs >= 0.0 && simMs_ - gAmmoAtMs < 120.0 && !menuOpen_ && !cinema_) {
        styleV2 as(pGui, px3_, 1.0f, fbH);
        px3Font af(px3_ ? px3_ : yFont_);
        ImFont *f = ImGui::GetFont();
        const float ammoPx = px3_ ? std::max(10.0f, std::round(gAmmoPx / 10.0f) * 10.0f) : gAmmoPx;
        const ImVec2 ts = f->CalcTextSizeA(ammoPx, 1e9f, 0.0f, gAmmoText);
        const ImVec2 at(floorf(gAmmoLeft ? gAmmoX : gAmmoX - 0.5f * ts.x), floorf(gAmmoY - 0.5f * ts.y));   // (the mph's left end at the point)
        ImDrawList *dl = ImGui::GetBackgroundDrawList();
        dl->AddText(f, ammoPx, ImVec2(at.x + 2.0f, at.y + 2.0f), IM_COL32(0, 0, 0, 110), gAmmoText);
        dl->AddText(f, ammoPx, at, gAmmoText[0] == '0' && gAmmoText[1] == 0 ? IM_COL32(255, 96, 80, 255) : IM_COL32(255, 255, 255, 255), gAmmoText);
    }
    // THE CANOE'S PROMPT (user 2026-11-28: "when the user has his mouse over the canoe, have a pop up in 3d space above the
    // canoe with has a white circle with the letter e"): while your crosshair is on the canoe you are out of (canoeAimed --
    // E or the right button gets you in), a white disc with a dark E floats over its middle -- a point in the world 0.5 m
    // over its rim, projected as the mph is; ~22 cm across there, never under 24 px or over 120
    // ...BOUNCING IN, a lowercase e in its middle (user 2026-11-28: "center the e and make it lowercase. when the e key
    // appears, have a bounce in. not instant"): its size over kPopS on an ease-out-back (a little past full, then back),
    // from the moment the crosshair comes onto the canoe -- off it, it goes and the next look bounces it in again
    // ...AND BOUNCING OUT (user 2026-11-28: "then when the user points of the canooe, make the e button bounce out"): off
    // the vehicle it stays where it was, swells a touch and shrinks away over kOutS -- the in's ease-out-back run
    // backwards; back on it in the meantime, it bounces in again from its start
    static double ePopAt = -1.0, eOutAt = -1.0;
    static Vec3 eLastP(0.0f, 0.0f, 0.0f);
    const bool eOn = canoeAimed() && !menuOpen_ && !pauseOpen_ && !cinema_;
    const double eNow = ImGui::GetTime();
    if (eOn) {
        if (ePopAt < 0.0) ePopAt = eNow;
        eOutAt = -1.0;
        eLastP = boardPromptAt(boardAimed());   // (over whichever vehicle E would board -- your own or an AI's)
    } else if (ePopAt >= 0.0) {
        ePopAt = -1.0, eOutAt = eNow;   // (just looked off it: out)
    }
    constexpr float kPopS = 0.35f, kOutS = 0.28f;
    const auto easeOutBack = [](float t) { const float m = t - 1.0f; return 1.0f + 2.70158f * m * m * m + 1.70158f * m * m; };
    float popNow = -1.0f, ptNow = 1.0f;
    if (eOn) ptNow = std::clamp(float(eNow - ePopAt) / kPopS, 0.0f, 1.0f), popNow = easeOutBack(ptNow);
    else if (eOutAt >= 0.0) {
        const float ot = float(eNow - eOutAt) / kOutS;
        if (ot >= 1.0f) eOutAt = -1.0;
        else popNow = easeOutBack(1.0f - ot);
    }
    if (popNow > 0.0f) {
        const float pt = ptNow, pop = popNow;
        const Vec3 p = eLastP;
        const Vec3 v = p - pos_, fw = forward(), rt = camRight(), up = camUp();
        const float z = dot(v, fw);
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        if (z > 0.1f && ds.y > 0.0f) {
            const float halfH = tanf(viewFov() * PI / 360.0f), halfWs = halfH * ds.x / ds.y;
            const ImVec2 c(0.5f * ds.x * (1.0f + dot(v, rt) / (z * halfWs)), 0.5f * ds.y * (1.0f - dot(v, up) / (z * halfH)));
            const float r = std::clamp(0.11f / (z * halfH) * 0.5f * ds.y, 12.0f, 60.0f) * pop;
            // A MOUSE, ITS RIGHT BUTTON DOWN IN GREEN (user 2026-11-28: "remove the e button. instead show a vector icon of a
            // mouse, and show the right button on the mouse pressed down with green" + "put it back to right click"): the
            // E disc, its LED ring and its push are gone -- a pill-shaped mouse, the button's white gradient and the UI
            // glass's clearer top kept, a thin dark outline, the two buttons split, a scroll wheel, and the RIGHT button
            // filled green and shaded as pressed (darker at its top edge). Bounces in and out as the disc did
            if (r > 0.5f) {
                ImDrawList *dl = ImGui::GetBackgroundDrawList();
                const float W = 1.5f * r, H = 2.3f * r, R = 0.5f * W, lw = std::max(1.5f, 0.07f * r);
                const ImVec2 a(c.x - 0.5f * W, c.y - 0.5f * H), b(c.x + 0.5f * W, c.y + 0.5f * H);
                const float yS = a.y + 0.42f * H;   // (where the buttons end)
                const ImU32 shade = IM_COL32(0, 0, 0, int(70.0f * std::min(1.0f, pt * 2.0f)));
                dl->AddRectFilled(ImVec2(a.x + 0.08f * r, a.y + 0.12f * r), ImVec2(b.x + 0.08f * r, b.y + 0.12f * r), shade, R);
                // (the body: white to a cool white down it, clearer toward its top -- yGlassBody's curve)
                {
                    const int v0 = dl->VtxBuffer.Size;
                    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 240), R);
                    for (int vi = v0; vi < dl->VtxBuffer.Size; ++vi) {
                        ImDrawVert &dv = dl->VtxBuffer[vi];
                        const float t = std::clamp((dv.pos.y - a.y) / H, 0.0f, 1.0f);
                        const float tc = std::clamp(t / 0.55f, 0.0f, 1.0f), clear = 0.45f + 0.55f * tc * tc * (3.0f - 2.0f * tc);
                        const int al = int(float((dv.col >> IM_COL32_A_SHIFT) & 0xFF) * clear);
                        dv.col = IM_COL32(int(255.0f - 47.0f * t), int(255.0f - 40.0f * t), int(255.0f - 30.0f * t), al);
                    }
                }
                // (the right button, pressed: green, a darker band at its top as the key sits down in its slot)
                {
                    const ImVec2 ra(c.x + 0.5f * lw, a.y + 0.5f * lw), rb(b.x - 0.5f * lw, yS - 0.5f * lw);
                    const int v0 = dl->VtxBuffer.Size;
                    dl->AddRectFilled(ra, rb, IM_COL32(70, 210, 120, 255), R - 0.5f * lw, ImDrawFlags_RoundCornersTopRight);
                    for (int vi = v0; vi < dl->VtxBuffer.Size; ++vi) {
                        ImDrawVert &dv = dl->VtxBuffer[vi];
                        const float t = std::clamp((dv.pos.y - ra.y) / std::max(1.0f, rb.y - ra.y), 0.0f, 1.0f);
                        const float k = 0.62f + 0.38f * std::min(1.0f, t / 0.35f);   // (the pressed edge's shadow, then lit)
                        const int al = int((dv.col >> IM_COL32_A_SHIFT) & 0xFF);
                        dv.col = IM_COL32(int(70.0f * k), int(210.0f * k), int(120.0f * k), al);
                    }
                }
                const ImU32 ink = IM_COL32(40, 44, 52, 230);
                dl->AddLine(ImVec2(a.x, yS), ImVec2(b.x, yS), ink, lw);   // (the buttons' edge)
                dl->AddLine(ImVec2(c.x, a.y), ImVec2(c.x, yS), ink, lw);  // (between them)
                // (the wheel, over the split)
                dl->AddRectFilled(ImVec2(c.x - 0.11f * r, a.y + 0.17f * H), ImVec2(c.x + 0.11f * r, a.y + 0.33f * H),
                                  IM_COL32(60, 64, 72, 255), 0.11f * r);
                dl->AddRect(a, b, ink, R, 0, lw);   // (its outline, over all)
            }
        }
    }
    if (!kConBoxUi || !gConBox.on || gConBox.rowText.empty()) return;
    styleV2 style(pGui, px3_, 1.0f, fbH);
    px3Font face(yFont_ ? yFont_ : px3_);   // (the panel's own face and size)
    const float u = floorf(ImGui::GetTextLineHeight() * style.scale + 0.5f);
    ImFont *font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float lineH = floorf(fs * 1.35f);
    const auto widthOf = [&](const std::string &s) { return s.empty() ? 0.0f : font->CalcTextSizeA(fs, 1e9f, 0.0f, s.c_str()).x; };
    // (a column's x along its row: the row's own text up to it, and past its end a space's width a column)
    const float spaceW = maxf(1.0f, widthOf("n"));
    const auto colX = [&](int row, int col) {
        const std::string &t = gConBox.rowText[size_t(std::clamp(row, 0, int(gConBox.rowText.size()) - 1))];
        if (col <= int(t.size())) return widthOf(t.substr(0, size_t(col)));
        return widthOf(t) + spaceW * float(col - int(t.size()));
    };
    float wide = gConBox.minCols > 0 ? spaceW * float(gConBox.minCols) * 0.9f : 0.0f;
    for (size_t r = 0; r < gConBox.rowText.size(); ++r) wide = maxf(wide, widthOf(gConBox.rowText[r]));
    for (const ConBoxItem &it : gConBox.items) wide = maxf(wide, colX(it.row, it.col) + widthOf(it.s));
    const int rows = int(gConBox.rowText.size());
    const float inkH = float(rows) * lineH;
    const float padY = floorf(u * 0.55f), h = inkH + 2.0f * padY, r = 0.5f * h;
    const float w = wide + 2.0f * r;
    const ImVec2 c(0.5f * ImGui::GetIO().DisplaySize.x, 0.5f * ImGui::GetIO().DisplaySize.y);
    const ImVec2 a(floorf(c.x - 0.5f * w), floorf(c.y - 0.5f * h)), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const int v0 = dl->VtxBuffer.Size;
    // the panel's glass: rings of shadow outside, the dark body, the LED on the edge
    for (int i = 0; i < 6; ++i) {
        const float st = u * 0.07f, g = st * (float(i) + 0.5f), f = 1.0f - float(i) / 6.0f;
        dl->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), IM_COL32(0, 0, 0, int(34.0f * f * f)), r + g, 0, st + 0.5f);
    }
    // (THE TABS' GLASS -- user 2026-11-19: "give the prompt pill transparency like the other pills": clearer toward its top)
    yGlassBody(dl, a, b, r, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.80f)), h * 0.6f);
    yLed(dl, a, b, r, u, 1.0f, 0.0f);
    const float x0 = a.x + r, y0 = a.y + padY + 0.5f * (lineH - fs);
    for (const ConBoxItem &it : gConBox.items) {
        const ImVec2 at(floorf(x0 + colX(it.row, it.col)), floorf(y0 + float(it.row) * lineH));
        ImU32 col = IM_COL32(255, 255, 255, int(235.0f * clampf(it.bright, 0.0f, 1.0f)));
        if (it.gold) col = ImGui::GetColorU32(ui::kGold());
        dl->AddText(font, fs, at, col, it.s.c_str());
    }
    // THE COMMANDS, UNDER THE BOX, WHILE "/help" IS TYPED (user 2026-11-19: "remove the command tab and put all of the
    // commands underneath the console bar.. only when the player types /help"): one a row on the box's dark glass -- the
    // command left, what it does right; the players' build lists only what its T box runs
    if (!consoleOpen_) gHelpList = false;   // (shut with the box)
    if (gConBox.minCols > 0 && consoleOpen_) {
        if (gHelpList) {
            struct Cmd { const char *c, *d; bool player; };
            // (NOT static -- a static table that changes size refuses every live reload after it: "restart pending ...
            //  kCmds changed size", 2026-11-19)
            const Cmd kCmds[] = {
                {"/tp x z", "go to a spot", false},       {"/tp animal", "the nearest one", false},
                {"/home", "your tower", true},            {"/sethome", "home is here", false},
                       {"/respawn", "a new spot", false},
                {"/zombie", "rounds on or off", false},   {"/zombie (round)", "start at a round", false},
                {"/car", "drive a car", true},            {"/plane", "fly a plane", true},
                {"/jet", "fly the f-16", true},           {"/boat", "sail a boat", true},
                {"/reset", "a stuck vehicle upright", true},
                {"/rtp", "a random spot on this map", true},   // (/cascades + /rockies removed -- user 2026-11-23)
                {"/smokies", "go to the smokies", true},
                {"/helicopter", "summon one / send it away", false},
                       
                 
                {"/bot", "a helper bot", false},          
                {"/name (name)", "your name", true},        {"/join", "go online", true},
                {"/leave", "go offline", true},           {"/players", "who is online", true},
                {"/web", "a web page", true},             {"/youtube", "youtube", true},
            };
            // EACH ITS OWN PILL, AS THE DROPDOWN'S CHOICES (user 2026-11-19: "have all the different commands displayed like
            // this" -- the dlss list): dark pills a row each, a gap between, the command left, what it does right and quieter
            // (THE SETTINGS TAB'S PILL, EXACTLY -- user 2026-11-20: "make all the commands when typing /help match the pill
            //  box of these" + the SETTINGS tab: its height (1.9 u), its gap (0.6 u), its text size (the panel's scale) and
            //  its words centred, all one width -- the longest command and 2 u, as the tab column)
            const float hfs = fs * style.scale;
            const auto hWidth = [&](const char *t) { return font->CalcTextSizeA(hfs, 1e9f, 0.0f, t).x; };
            const float hTrail = font->ConfigData ? font->ConfigData->GlyphExtraSpacing.x * (hfs / maxf(1.0f, font->FontSize)) : 0.0f;
            // (THE PROMPT BOX'S HEIGHT -- user 2026-12-08: "make the /help suggestion pill boxes the same height as the main
            //  console box ... keep the width though": h, the box's own, for 1.9 u; the width below as it was)
            const float ih = floorf(h), gap = floorf(u * 0.6f), padX = u;
            float cw = 0.0f;
            for (const Cmd &cmd : kCmds) {
                if (opt_.playerBuild && !cmd.player) continue;
                cw = maxf(cw, hWidth(cmd.c));
            }
            // (SHORTER -- user 2026-11-19: "can you make the pills shorter on the help commands": as wide as the longest
            //  command and its padding, centred under the box -- not the box's whole width)
            const float pw = floorf(cw + 2.0f * padX);
            // (ON THE LEFT -- user 2026-11-19: "keep the commands on the left side, not in the center": under the box's own
            //  left edge)
            const float listX = floorf(a.x);
            // (kHelpRows show; the wheel scrolls a row a notch, eased; clipped to the rows showing)
            constexpr int kHelpRows = 10;
            int nRows = 0;
            for (const Cmd &cmd : kCmds) nRows += (opt_.playerBuild && !cmd.player) ? 0 : 1;
            const float maxScroll = float(std::max(0, nRows - kHelpRows));
            // (A WHOLE ROW A NOTCH, no easing -- user 2026-11-19, a row sliced at the top: "the pills under the prompt box
            //  seemed to be getting clipped when scrolling": between rows the edge cut through a pill; now a row is always
            //  wholly shown or not at all. A touchpad's fractions add up to whole rows)
            gHelpScrollTo = clampf(gHelpScrollTo - ImGui::GetIO().MouseWheel, 0.0f, maxScroll);
            gHelpScroll = clampf(roundf(gHelpScrollTo), 0.0f, maxScroll);
            const float top = floorf(b.y + u * 0.6f), step = ih + gap;
            const float shown = float(std::min(nRows, kHelpRows)) * step - gap;
            dl->PushClipRect(ImVec2(listX - u, top - u * 0.45f), ImVec2(listX + pw + u, top + shown + u * 0.45f), true);   // (room for the shadows)
            float y = floorf(top - gHelpScroll * step);   // (whole pixels: the pills and their words move together, no shimmer)
            // (ONLY THE ROWS SHOWING ARE DRAWN -- user 2026-11-19, a sliver of the row above under the box: "still an issue";
            //  the clip's room for the shadows let the hidden row's foot through)
            const int firstRow = int(gHelpScroll + 0.5f);
            int row = -1;
            // (CLICK ONE TO RUN IT -- user 2026-11-19: "enable the cursor when typing /help... then let me select one of
            //  the commands and let it get sent through to the console.. it should execute... then all of the commands
            //  should go away": the pointer is up while the list is (updateMenuCursor), a pill lights under it, a click
            //  runs that command as Enter would and shuts the box and the list; one that needs words after it -- /tp x z,
            //  /tp animal, /name name -- is put in the box instead, its verb and a space, to finish)
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const bool clicked = ImGui::IsMouseClicked(0);
            const char *picked = nullptr;
            for (const Cmd &cmd : kCmds) {
                if (opt_.playerBuild && !cmd.player) continue;
                ++row;
                if (row < firstRow || row >= firstRow + kHelpRows) {
                    y += ih + gap;
                    continue;
                }
                const ImVec2 ia(listX, y), ib(listX + pw, y + ih);
                if (row == firstRow + 2) gHelpTestAt[0] = 0.5f * (ia.x + ib.x), gHelpTestAt[1] = 0.5f * (ia.y + ib.y);
                bool over = mp.x >= ia.x && mp.x < ib.x && mp.y >= ia.y && mp.y < ib.y && mp.y >= top && mp.y < top + shown;
                // EXACTLY THE TAB PILLS OVER THE CARD (user 2026-11-19: "the hover effect on the commands is not the same as
                // the ui pills at the top" + "have all the leds going around the commands go around at the same time"): the
                // shadow rings, the glass and the LED all lift together (0.24 u, eased over ~0.08 s); the glass 0.80 -> 0.90
                // under the pointer, the words dim white (160) -> bright (235); no light laid over it; every pill's LED on
                // the same beat (phase 0)
                static float lifts[64] = {};
                float &lf = lifts[row & 63];
                lf += ((over ? 1.0f : 0.0f) - lf) * (1.0f - expf(-ImGui::GetIO().DeltaTime / 0.08f));
                const float dy = -u * 0.24f * lf * lf * (3.0f - 2.0f * lf);
                const ImVec2 la2(ia.x, ia.y + dy), lb2(ib.x, ib.y + dy);
                for (int k = 0; k < 6; ++k) {
                    const float st = u * 0.07f, g = st * (float(k) + 0.5f), fk = 1.0f - float(k) / 6.0f;
                    dl->AddRect(ImVec2(la2.x - g, la2.y - g), ImVec2(lb2.x + g, lb2.y + g), IM_COL32(0, 0, 0, int(34.0f * fk * fk)), 0.5f * ih + g, 0, st + 0.5f);
                }
                yGlassBody(dl, la2, lb2, 0.5f * ih, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, over ? 0.90f : 0.80f)), ih * 0.6f);
                yLed(dl, la2, lb2, 0.5f * ih, u, 1.0f, 0.0f);
                if (over && clicked) picked = cmd.c;
                const float ty = floorf(y + dy + 0.5f * (ih - hfs));
                dl->AddText(font, hfs, ImVec2(floorf(ia.x + 0.5f * (pw - (hWidth(cmd.c) - hTrail))), ty),
                            over ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 160), cmd.c);
                // (no description at the right since 2026-11-19 -- user: "remove the explanation on the right side")
                y += ih + gap;
            }
            dl->PopClipRect();
            if (picked) {
                std::string line(picked);
                const size_t sp = line.find(' ');
                const std::string tail = sp == std::string::npos ? std::string() : line.substr(sp + 1);
                if (tail == "x z" || tail == "animal" || tail == "name" || tail == "(name)" || tail == "(round)") {   // (words to come: into the box)
                    line = line.substr(0, sp + 1);
                    std::snprintf(consoleBuf_, sizeof consoleBuf_, "%s", line.c_str());
                    gHelpList = false;
                    consoleFocus_ = true;
                } else {                                                      // (the whole command: run, and away)
                    std::printf("v2: /help -- ran %s\n", picked), std::fflush(stdout);
                    consoleMsg_ = runCommand(line);
                    consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
                    consoleBuf_[0] = 0;
                    setConsoleOpen(false);   // (shuts the list too)
                }
            }
        }
    }

    // (A FADE IN -- user 2026-11-19: "have the prompt pill come in via a fade, not instant": over kConFadeInS from the frame
    //  it first shows -- a frame without it starts the next showing from nothing)
    constexpr float kConFadeInS = 0.15f;
    static int conLastFrame = -10;
    static float conIn = 0.0f;
    const int frameNow = ImGui::GetFrameCount();
    if (frameNow - conLastFrame > 1) conIn = 0.0f;
    conLastFrame = frameNow;
    conIn = minf(1.0f, conIn + ImGui::GetIO().DeltaTime / kConFadeInS);
    const float fadeAll = gConBox.alpha * conIn * conIn * (3.0f - 2.0f * conIn);
    // (a reply fades out over its last moments: every vertex the box drew, its alpha scaled)
    if (fadeAll < 0.999f)
        for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
            ImU32 &cv = dl->VtxBuffer[i].col;
            const uint32_t al = uint32_t(float((cv >> IM_COL32_A_SHIFT) & 0xFFu) * fadeAll + 0.5f);
            cv = (cv & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
        }
}

void ForestApp::replayDiscovery() {
    if (achLabel_.empty()) achLabel_ = "stone age";   // (none yet this session: show the one there is to earn)
    achAtMs_ = simMs_;
    trophySpin_ = 0.0f;
    toolSfx_.discovered();
    std::printf("v2: discovery replayed -- %s%c", achLabel_.c_str(), 10);
    std::fflush(stdout);
}

void ForestApp::unlockAch(const char *key, const char *label) {
    // ONCE AN INSTALL, NOT ONCE A SESSION (user 2026-10-17: "only have the discovery pop up once per install"): every
    // discovery made is kept in %LOCALAPPDATA%\voxelbit-discoveries.txt (one key a line) -- read in on the first ask of
    // a session, added to as each fires. Not for a headless run (a test still sees its discovery fire)
    // ...AND ONLY FOR THE PLAYERS' BUILD (user 2026-10-20: "make the discovery acheivements work when running run.bat
    // ... first try I mean"): a developer run (run.bat, developer.bat) is once a SESSION again, so every launch's
    // first stone/shot/sowing shows its discovery -- the file had them all marked from earlier play
    const bool keep = opt_.playerSaves && !opt_.background && opt_.shotPath.empty();
    const char *base = std::getenv("LOCALAPPDATA");
    const std::string file = base && *base ? std::string(base) + "\\voxelbit-discoveries.txt" : std::string();
    static bool read = false;
    if (keep && !read && !file.empty()) {
        read = true;
        if (FILE *f = std::fopen(file.c_str(), "rb")) {
            char line[128];
            while (std::fgets(line, sizeof line, f)) {
                std::string k(line);
                while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
                if (!k.empty()) achFired_.push_back(k);
            }
            std::fclose(f);
        }
    }
    for (const std::string &k : achFired_)
        if (k == key) return;
    achFired_.emplace_back(key);
    if (keep && !file.empty())
        if (FILE *f = std::fopen(file.c_str(), "ab")) {
            std::fprintf(f, "%s\n", key);
            std::fclose(f);
        }
    achLabel_ = label;
    achAtMs_ = simMs_;
    toolSfx_.discovered();
    std::printf("v2: discovery -- %s\n", label);
    std::fflush(stdout);
}

void ForestApp::makeCrosshair() {
    crosshair_ = Falcor::FullScreenPass::create(getDevice(), "v1/shaders/Crosshair.ps.slang");
    Falcor::BlendState::Desc bd;
    bd.setRtBlend(0, true).setRtParams(0, Falcor::BlendState::BlendOp::Add,
                                       Falcor::BlendState::BlendOp::Add,
                                       Falcor::BlendState::BlendFunc::OneMinusDstColor,
                                       // (OneMinusSrcColor, was Zero -- 2026-11-19, the ring's smooth edge: with the
                                       //  source white it is the same inversion; a partly covered pixel inverts part way)
                                       Falcor::BlendState::BlendFunc::OneMinusSrcColor,
                                       // Alpha is left exactly as it was: the
                                       // swapchain's is not ours to invert.
                                       Falcor::BlendState::BlendFunc::Zero,
                                       Falcor::BlendState::BlendFunc::One);
    crosshair_->getState()->setBlendState(Falcor::BlendState::create(bd));
    // THE HITMARKER'S PASS (user 2026-11-09: "make a hitmarker indicator around the crosshair like in call of duty"):
    // an ordinary alpha blend -- it is white or red, and it fades
    hitMarker_ = Falcor::FullScreenPass::create(getDevice(), "v1/shaders/Hitmarker.ps.slang");
    Falcor::BlendState::Desc hb;
    hb.setRtBlend(0, true).setRtParams(0, Falcor::BlendState::BlendOp::Add, Falcor::BlendState::BlendOp::Add,
                                       Falcor::BlendState::BlendFunc::SrcAlpha, Falcor::BlendState::BlendFunc::OneMinusSrcAlpha,
                                       Falcor::BlendState::BlendFunc::Zero, Falcor::BlendState::BlendFunc::One);
    hitMarker_->getState()->setBlendState(Falcor::BlendState::create(hb));
}

void ForestApp::drawCrosshair(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
    // The settings panel owns the middle of the screen, and while it is up
    // the mouse is a cursor -- a mark that does not follow it is in the way.
    // ...AND NOT OVER A SCREEN THAT IS SWITCHING OFF. The crosshair is
    // drawn after the tone map, so it would sit there in full brightness
    // over a collapsing picture and then float alone on the black.
    // ...AND NOT IF IT HAS BEEN SWITCHED OFF (user 2026-09-22). The row
    // is under visuals, beside the compass -- the two things in that card
    // that are ON the screen rather than part of how it is rendered.
    // ...BUT IT IS THE POINTER IN THE 3D SETTINGS (2026-10-07) -- see setMenuOpen
    // ...AND NONE OVER THE CRAFTING SHOWCASE (user 2026-10-12: "remove the crosshair in the e menu"): its item is
    // where the crosshair would be (tickCraft)
    // ...AND NONE WHILE THE T BOX IS OPEN (user 2026-10-19: "move the text box to be in the middle of the screen and
    // remove the cursor from the screen when the text box is open") -- the box is where it would be (tickConsole3d)
    // ...AND NONE OVER [M]'s MAP (user 2026-10-25: "remove the crosshair in map mode, and let the current cursor in map mode
    // become the cross crosshair") -- the freed pointer is the cross there (updateMenuCursor), from the moment it rises
    // ...AND NONE AT THE WHEEL OR THE HELM (user 2026-11-16: "remove the cross cursor when in the boat or car") -- nothing
    // to aim there. The plane keeps it: its guns and missiles fire where it points
    // ...AND NONE WHILE THE SETTINGS PANEL IS UP (user 2026-11-19: "when I open the ui... remove the cross cursor"): the
    // freed mouse is the pointer there (gCapPanelOpen, Esc)
    const bool driving = car_.on && !carSpec_.plane();
    // ...AND NONE WHILE A WEB PAGE HAS THE POINTER (user 2026-11-19: "theres a cross hair stuck on the internet... as Im moving
    // my own cursor")
    // ...BUT OVER A BARREL'S STORAGE IT STAYS (user 2026-12-02: "when I right click on the barrel.... let me keep my cursor on
    // screen" -> "I should never lose the cursor that I have ingame"): the look goes on there, so the crosshair does too
    const bool barrelStorage = craftOpen_ && barrelOpen_ >= 0;
    if (!crosshair_ || !opt_.crosshair || (menuOpen_ && !settings3d_) || (craftOpen_ && !barrelStorage) || consoleOpen_ || quitting_ ||
        mapView_ || driving || gCapPanelOpen || (webOpen_ && webFocus_))
        return;

    const float w = float(target->getWidth()), h = float(target->getHeight());
    // v2's sizes, and v2's whole-number scaling rule with them: 32 px across
    // and 4 px thick at 1080p, DOUBLING at 2160p rather than growing
    // continuously, so the bars stay hard-edged instead of landing half on a
    // pixel and going grey.
    const float scale = maxf(1.0f, floorf(h / 1080.0f));

    auto var = crosshair_->getRootVar();
    var["gCrossCB"]["gSize"] = float2(w, h);
    var["gCrossCB"]["gArm"] = 12.0f * scale;    // (the ring's outer radius -- 2026-11-19, the cross's 16 px arm before)
    var["gCrossCB"]["gHalf"] = 1.5f * scale;    // (half its line: 3 px through)
    // -- ONLY THE CROSS'S OWN BOX IS SHADED (2026-09-23) -----------------
    //
    // A full-screen pass shaded all 7.6 million pixels of a 3820x1990 frame
    // to draw a 64-pixel cross, discarding every one of them but that. The
    // viewport and the scissor are cut to the box the arms can reach: the
    // shader reads SV_Position, which stays in whole-target pixels however
    // small the viewport is, so every pixel it does shade comes out exactly
    // as before, and the ones it no longer shades it was discarding anyway.
    const float arm = 16.0f * scale + 2.0f;
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float x0 = maxf(0.0f, floorf(cx - arm)), y0 = maxf(0.0f, floorf(cy - arm));
    const float x1 = minf(w, ceilf(cx + arm)), y1 = minf(h, ceilf(cy + arm));
    auto st = crosshair_->getState();
    st->setFbo(target, false);
    st->setViewport(0, Falcor::GraphicsState::Viewport(x0, y0, x1 - x0, y1 - y0, 0.0f, 1.0f),
                    true);
    crosshair_->execute(ctx, target, /*autoSetVpSc=*/false);
    // ...AND THE HITMARKER ROUND IT, a quarter second and fading (hitMarkMs_ -- the bot's and the life's hits): ticks 9..20 px
    // out along the diagonals at 1080p, 3 px thick; red when the hit killed
    const double hitAge = simMs_ - hitMarkMs_;
    if (hitMarker_ && hitMarkMs_ >= 0.0 && hitAge >= 0.0 && hitAge < kHitMarkMs) {
        auto hv = hitMarker_->getRootVar();
        hv["gHitCB"]["gSize"] = float2(w, h);
        hv["gHitCB"]["gAlpha"] = float(1.0 - hitAge / kHitMarkMs);
        hv["gHitCB"]["gRed"] = hitMarkKill_ ? 1.0f : 0.0f;
        hv["gHitCB"]["gGreen"] = 0.0f;
        hv["gHitCB"]["gTurn"] = 0.0f;
        hv["gHitCB"]["gIn"] = 15.0f * scale;    // (the red ring: 15..18 px -- 3 px out from the crosshair's 12 px ring, 2026-11-19)
        hv["gHitCB"]["gOut"] = 18.0f * scale;
        hv["gHitCB"]["gHalf"] = 1.5f * scale;
        const float reach = 20.0f * scale + 3.0f;   // (the box the ticks can reach -- as the cross's own)
        auto hs = hitMarker_->getState();
        hs->setFbo(target, false);
        hs->setViewport(0, Falcor::GraphicsState::Viewport(maxf(0.0f, floorf(cx - reach)), maxf(0.0f, floorf(cy - reach)),
                                                           2.0f * reach, 2.0f * reach, 0.0f, 1.0f), true);
        hitMarker_->execute(ctx, target, /*autoSetVpSc=*/false);
    }
    // ...AND LIME GREEN WHILE A FISH IS ON THE LINE (user 2026-11-21: "when catching a fish.... add a green circle around the
    // cross hair much in the same way as when the player shoots life ... when the fish is reeled in all the way... the lime
    // green circle dissapears"): the same ring, held whole from the BITE (rodFish_ 3) through the hook set (4) until it is
    // landed (5) or lost -- (user 2026-11-21: "the green circle ... only appears when the fish is being reeled in... it
    // needs to display at the moment the fish bites"; was from 4 only)
    if (hitMarker_ && rodCast_ == 2 && (rodFish_ == 3 || rodFish_ == 4)) {
        auto hv = hitMarker_->getRootVar();
        hv["gHitCB"]["gSize"] = float2(w, h);
        hv["gHitCB"]["gAlpha"] = 1.0f;
        hv["gHitCB"]["gRed"] = 0.0f;
        hv["gHitCB"]["gGreen"] = 1.0f;
        // (THE WEBSITE'S LED since 12-04 -- Hitmarker.ps.slang: flowing round at 0.25 turns a second, on the wall clock so
        //  it keeps turning whatever the sim does; its halo reaches 26 px)
        hv["gHitCB"]["gTurn"] = float(std::fmod(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), 4.0) / 4.0);
        hv["gHitCB"]["gIn"] = 15.0f * scale;
        hv["gHitCB"]["gOut"] = 18.0f * scale;
        hv["gHitCB"]["gHalf"] = 1.5f * scale;
        const float reach = 27.0f * scale + 3.0f;
        auto hs = hitMarker_->getState();
        hs->setFbo(target, false);
        hs->setViewport(0, Falcor::GraphicsState::Viewport(maxf(0.0f, floorf(cx - reach)), maxf(0.0f, floorf(cy - reach)),
                                                           2.0f * reach, 2.0f * reach, 0.0f, 1.0f), true);
        hitMarker_->execute(ctx, target, /*autoSetVpSc=*/false);
    }
}

// THE MENU POINTER (see app_hud.inl): the crosshair's ring at the mouse, over the GUI. Drawn only while a menu wants the
// pointer (gMenuCross -- updateMenuCursor) and the mouse is over the window's client area; anywhere else Windows' own
// cursor shows as before. The shader centres its ring on gSize / 2, so gSize = twice the mouse puts it there -- no new
// binding, no shader change
bool v2SoftPointerSeen();
bool v2SoftPointerOn();
static constexpr bool kDrawMenuPointer = false;   // (true with app_capture.cpp's kSoftPointer: the drawn ring)   // (app_capture.cpp: from now on menuRingCursor hides the Windows cursor; true the first time)
void ForestApp::onAfterGuiRender(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
    // (OFF since 2026-11-19 evening -- see kSoftPointer, platform/app_capture.cpp: Windows' ring is the menu pointer again)
    if (!v2SoftPointerOn() && !kDrawMenuPointer) return;
    if (!crosshair_ || opt_.background || !getWindow()) return;
    if (v2SoftPointerSeen() && gMenuCross.load() && !gHideCursor.load())
        ::SetCursor(nullptr);   // (a menu already up: the Windows ring off now, not on the next mouse move)
    if (!gMenuCross.load() || gHideCursor.load() || !target) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    POINT p{};
    RECT rc{};
    if (!hwnd || !::GetCursorPos(&p) || !::ScreenToClient(hwnd, &p) || !::GetClientRect(hwnd, &rc) || !::PtInRect(&rc, p))
        return;
    const float w = float(target->getWidth()), h = float(target->getHeight());
    // (the client area in the target's pixels -- they match unless the swapchain lags a resize)
    const float mx = (float(p.x) + 0.5f) * w / maxf(1.0f, float(rc.right - rc.left));
    const float my = (float(p.y) + 0.5f) * h / maxf(1.0f, float(rc.bottom - rc.top));
    const float scale = maxf(1.0f, floorf(h / 1080.0f));   // (drawCrosshair's rule: the HUD ring's own size)
    auto var = crosshair_->getRootVar();
    var["gCrossCB"]["gSize"] = float2(2.0f * mx, 2.0f * my);
    var["gCrossCB"]["gArm"] = 12.0f * scale;
    var["gCrossCB"]["gHalf"] = 1.5f * scale;
    const float arm = 16.0f * scale + 2.0f;
    const float x0 = maxf(0.0f, floorf(mx - arm)), y0 = maxf(0.0f, floorf(my - arm));
    const float x1 = minf(w, ceilf(mx + arm)), y1 = minf(h, ceilf(my + arm));
    if (x1 <= x0 || y1 <= y0) return;
    auto st = crosshair_->getState();
    st->setFbo(target, false);
    st->setViewport(0, Falcor::GraphicsState::Viewport(x0, y0, x1 - x0, y1 - y0, 0.0f, 1.0f), true);
    crosshair_->execute(ctx, target, /*autoSetVpSc=*/false);
}

// ---------------------------------------------------------------------------
// THE VIDEO-MEMORY CENSUS (user 2026-10-06: "Find out what's using the 9.3 GB.
// Measure each consumer"). Every live Falcor resource, by name, from the
// registry Falcor patch 11 keeps (engine/PATCHES.md), against what Windows
// says this process holds. The difference is what Falcor never created:
// DLSS / frame generation (Streamline allocates its own), the swapchain, the
// driver. --stats prints it at the end; /vram prints it in the game.
// ---------------------------------------------------------------------------
std::string ForestApp::vramCensus(bool print) {
    const std::vector<Falcor::LiveResourceInfo> live = Falcor::liveResourceCensus();
    struct Group {
        uint64_t bytes = 0;
        size_t count = 0;
    };
    std::map<std::string, Group> groups;
    uint64_t total = 0, unnamedB = 0, unnamedT = 0;
    std::vector<const Falcor::LiveResourceInfo *> unnamed;
    for (const auto &r : live) {
        total += r.bytes;
        std::string key = r.name;
        if (key.empty()) {
            const bool buf = r.type == Falcor::Resource::Type::Buffer;
            (buf ? unnamedB : unnamedT) += r.bytes;
            key = buf ? "(unnamed buffers)" : "(unnamed textures)";
            unnamed.push_back(&r);
        }
        Group &g = groups[key];
        g.bytes += r.bytes;
        ++g.count;
    }
    float use = 0.0f, budget = 0.0f;
    vramNow(&use, &budget);
    const double mb = 1.0 / (1024.0 * 1024.0);
    const double useMB = double(use) * 1024.0, budgetMB = double(budget) * 1024.0;
    char line[256];
    std::snprintf(line, sizeof line,
                  "vram census: process %.0f MB of a %.0f MB budget | Falcor resources %.0f MB in %zu | "
                  "outside Falcor (DLSS/frame gen, swapchain, driver) %.0f MB",
                  useMB, budgetMB, double(total) * mb, live.size(), useMB - double(total) * mb);
    if (print) {
        std::printf("\n%s\n", line);
        std::vector<std::pair<std::string, Group>> v(groups.begin(), groups.end());
        std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second.bytes > b.second.bytes; });
        double shown = 0.0;
        for (size_t i = 0; i < v.size() && i < 60; ++i) {
            if (double(v[i].second.bytes) * mb < 1.0) break;
            shown += double(v[i].second.bytes) * mb;
            std::printf("  %9.1f MB  %5zu x  %s\n", double(v[i].second.bytes) * mb, v[i].second.count,
                        v[i].first.c_str());
        }
        std::printf("  (%.1f MB in groups under 1 MB)\n", double(total) * mb - shown);
        std::sort(unnamed.begin(), unnamed.end(), [](const auto *a, const auto *b) { return a->bytes > b->bytes; });
        std::printf("  the biggest unnamed:\n");
        for (size_t i = 0; i < unnamed.size() && i < 25; ++i) {
            const auto *r = unnamed[i];
            if (double(r->bytes) * mb < 4.0) break;
            std::printf("    %8.1f MB  %s %ux%ux%u\n", double(r->bytes) * mb,
                        Falcor::to_string(r->type).c_str(), r->width, r->height, r->depth);
        }
        std::fflush(stdout);
    }
    return line;
}

void ForestApp::printHitch() {
    if (hitch_.size() < 30) {
        std::printf("\n=== HITCH: only %zu frames, not enough to judge ===\n",
                    hitch_.size());
        return;
    }
    // THE FIRST SECOND IS THE PRIME, not the walk. Every chunk in the
    // starting disc arrives at once there; including it would report the
    // load as though it were something you feel while strolling.
    // (V2_HITCH_SKIP=0 keeps them -- 2026-10-25, the user's hitch in the first five seconds)
    const size_t skip = std::getenv("V2_HITCH_SKIP") ? std::min<size_t>(hitch_.size(), size_t(std::atoi(std::getenv("V2_HITCH_SKIP"))))
                                                     : std::min<size_t>(hitch_.size() / 4, 120);
    std::vector<HitchFrame> f(hitch_.begin() + long(skip), hitch_.end());
    // V2_HITCH_CSV=<path>: every frame as a row, for a distribution the
    // percentiles cannot show (2026-10-04 pass: p95 sat at twice the median).
    const char *csvAt = std::getenv("V2_HITCH_CSV");
    if (csvAt) std::printf("  hitch csv -> %s\n", csvAt);
    if (const char *csv = csvAt)
        if (FILE *fp = std::fopen(csv, "w"); !fp) {
            std::printf("  hitch csv: could not open it (errno %d)\n", errno);
        } else {
            std::fprintf(fp, "frame,total,pre,stream,life,phys,tlas,gpu,vram,budget,bigtris,bigcx,bigcz,bigfar,passes%c", 10);
            for (size_t i = 0; i < f.size(); ++i) {
                const HitchFrame &h = f[i];
                float gpuAll = 0.0f;
                for (const auto &g : h.gpu)
                    if (size_t(g.first) < hitchEvName_.size() &&
                        hitchEvName_[size_t(g.first)].find("onFrameRender") != std::string::npos &&
                        hitchEvName_[size_t(g.first)].find('/', 1) == std::string::npos)
                        gpuAll = std::max(gpuAll, g.second);
                std::fprintf(fp, "%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d%c", i + skip, double(h.total),
                             double(h.seg[0]), double(h.stream), double(h.life), double(h.phys), double(h.tlas),
                             double(gpuAll), double(h.vramUse), double(h.vramBudget), h.bigTris, h.bigCx, h.bigCz,
                             h.bigFar, 32);
                // ...and every GPU pass over 2 ms, by its leaf name (V2_HITCH_PASS_MIN=<ms>
                // lowers that -- the first seconds after a load are many small passes)
                static const float passMin = std::getenv("V2_HITCH_PASS_MIN")
                                                 ? float(std::atof(std::getenv("V2_HITCH_PASS_MIN"))) : 2.0f;
                for (const auto &g : h.gpu) {
                    if (g.second < passMin || size_t(g.first) >= hitchEvName_.size()) continue;
                    const std::string &nm = hitchEvName_[size_t(g.first)];
                    const size_t sl = nm.find_last_of('/');
                    std::fprintf(fp, "%s=%.1f ", sl == std::string::npos ? nm.c_str() : nm.c_str() + sl + 1, double(g.second));
                }
                std::fprintf(fp, "%c", 10);
            }
            std::fclose(fp);
            // ...and the wall-clock periods (frameMs_), which are what a
            // player sees; the totals above include the Reflex sleep.
            if (FILE *pp = std::fopen((std::string(csv) + ".period").c_str(), "w")) {
                for (float ms : frameMs_) std::fprintf(pp, "%.3f%c", double(ms), 10);
                std::fclose(pp);
            }
        }
    std::vector<float> t;
    t.reserve(f.size());
    for (const HitchFrame &h : f) t.push_back(h.total);
    std::sort(t.begin(), t.end());
    auto pc = [&](double q) { return t[size_t(q * double(t.size() - 1))]; };
    const double budget = 16.7;   // one frame at 60 fps
    size_t over = 0, over2 = 0;
    double sum = 0.0;
    for (float v : t) {
        sum += v;
        if (v > budget) ++over;
        if (v > budget * 2.0) ++over2;
    }
    std::printf("\n=== HITCH: %zu frames walking (%zu of prime skipped) ===\n", f.size(),
                skip);
    std::printf("  mean %.2f ms   median %.2f   p90 %.2f   p99 %.2f   worst %.2f\n",
                sum / double(t.size()), pc(0.50), pc(0.90), pc(0.99), t.back());
    std::printf("  over 16.7 ms: %zu frames (%.1f%%)   over 33.3: %zu (%.1f%%)\n", over,
                100.0 * double(over) / double(t.size()), over2,
                100.0 * double(over2) / double(t.size()));
    // ...AND SPLIT: THE FIRST SECONDS vs STEADY (2026-10-06 lows pass). A
    // run that sets off on the load's frame 0 put ~90% of its slow frames in
    // frames 120-400 -- the load's backlog still landing -- and those set the
    // whole run's 1% low. Lows from the wall-clock periods (what you see).
    if (frameMs_.size() > 600) {
        auto lows = [](std::vector<float> p, double *l1, double *l01, float *worst) {
            std::sort(p.begin(), p.end());
            const size_t k = std::max<size_t>(1, p.size() / 100), k2 = std::max<size_t>(1, p.size() / 1000);
            double s1 = 0.0, s2 = 0.0;
            for (size_t i = 0; i < k; ++i) s1 += p[p.size() - 1 - i];
            for (size_t i = 0; i < k2; ++i) s2 += p[p.size() - 1 - i];
            *l1 = 1000.0 * double(k) / s1, *l01 = 1000.0 * double(k2) / s2, *worst = p.back();
        };
        const size_t a = std::min<size_t>(120, frameMs_.size()), b = std::min<size_t>(400, frameMs_.size());
        double f1, f01, s1, s01;
        float fw, sw;
        lows(std::vector<float>(frameMs_.begin() + long(a), frameMs_.begin() + long(b)), &f1, &f01, &fw);
        lows(std::vector<float>(frameMs_.begin() + long(b), frameMs_.end()), &s1, &s01, &sw);
        std::printf("  lows      first seconds (frames %zu-%zu): 1%% %.1f fps, 0.1%% %.1f, worst %.1f ms | "
                    "steady (%zu on): 1%% %.1f fps, 0.1%% %.1f, worst %.1f ms\n",
                    a, b, f1, f01, double(fw), b, s1, s01, double(sw));
    }

    // ...AND THE TEN WORST, with what streaming was doing on each. A hitch
    // that is all `stream` is the world arriving; one that is none of it is
    // somewhere else entirely, and that difference is the whole point of
    // printing both.
    std::vector<const HitchFrame *> worst;
    for (const HitchFrame &h : f) worst.push_back(&h);
    std::sort(worst.begin(), worst.end(),
              [](const HitchFrame *a, const HitchFrame *b) { return a->total > b->total; });
    std::printf("\n  the ten worst frames\n");
    std::printf("  %7s %7s %7s %7s %7s %7s %7s %7s %7s %7s %6s\n", "total", "stream", "blas",
                "tlas", "rering", "drain", "read", "phys", "life", "pub", "chunk");
    for (size_t i = 0; i < 10 && i < worst.size(); ++i) {
        const HitchFrame *h = worst[i];
        std::printf("  %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %6d\n",
                    double(h->total), double(h->stream), double(h->blas), double(h->tlas),
                    double(h->rering), double(h->drain), double(h->cread), double(h->phys),
                    double(h->life), double(h->pub), h->adopted);
        // ...and a structure build big enough to matter, split -- see
        // World::Profile::bAcq.
        if (h->blas > 1.0f)
            std::printf("          blas = acquire %.2f  upload %.2f  prebuild %.2f  "
                        "result %.2f  create %.2f\n",
                        double(h->bAcq), double(h->bUpd), double(h->bPre), double(h->bRes),
                        double(h->bCre));
        // ...and where the rest of it went, by block of onFrameRender.
        std::printf("          frame #%zu  vram %.2f of %.2f GB  cpu:", size_t(h - f.data()) + skip,
                    double(h->vramUse), double(h->vramBudget));
        for (int s = 0; s < int(kSegCount); ++s)
            if (h->seg[s] >= 2.0f) std::printf("  %s %.1f", kSegName[s], double(h->seg[s]));
        std::printf("\n");
        {   // ...and the streaming jobs in it, by name (platform/framebudget.h)
            bool any = false;
            for (int j = 0; j < int(kJobCount); ++j)
                if (h->job[j] >= 1.0f) {
                    if (!any) std::printf("          jobs:"), any = true;
                    std::printf("  %s %.1f", kStreamJobName[j], double(h->job[j]));
                }
            if (any) std::printf("\n");
        }
        // THE GPU, this frame's and the one before (a Reflex wait in "pre"
        // is the previous frame's device work), largest passes first.
        const size_t at = size_t(h - f.data());
        for (int back = 1; back >= 0; --back) {
            if (at < size_t(back)) continue;
            std::vector<std::pair<int, float>> g = f[at - size_t(back)].gpu;
            if (g.empty()) continue;
            std::sort(g.begin(), g.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
            std::printf("          gpu%s:", back ? "[-1]" : "    ");
            for (size_t k = 0; k < g.size() && k < 7; ++k) {
                const std::string &nm = size_t(g[k].first) < hitchEvName_.size() ? hitchEvName_[size_t(g[k].first)] : "?";
                const size_t sl = nm.find_last_of('/');
                std::printf("  %s %.1f", sl == std::string::npos ? nm.c_str() : nm.c_str() + sl + 1, double(g[k].second));
            }
            std::printf("\n");
        }
    }
    // WHERE THE TIME OVER BUDGET ACTUALLY WENT, summed over the bad frames
    // only. This is the number that says what to fix: the total bill from
    // --stats counts the cheap frames too, and they are not the problem.
    double bt = 0.0, bs = 0.0, bb = 0.0, bl = 0.0, bp = 0.0, br = 0.0;
    for (const HitchFrame &h : f) {
        if (h.total <= budget) continue;
        bt += h.total;
        bs += h.stream;
        bb += h.blas;
        bl += h.tlas;
        bp += h.pool;
        br += h.rering;
    }
    if (over) {
        std::printf("\n  across the %zu frames over budget, %.0f ms total:\n", over, bt);
        double bd = 0.0;
        for (const HitchFrame &h : f)
            if (h.total > budget) bd += h.drain;
        std::printf("    streaming %.0f ms (%.0f%%)  -- of which blas %.0f, tlas %.0f, "
                    "pool %.0f, rering %.0f, drain %.0f\n",
                    bs, 100.0 * bs / bt, bb, bl, bp, br, bd);
        double bph = 0.0, bl2 = 0.0, bpb = 0.0;
        for (const HitchFrame &h : f) {
            if (h.total <= budget) continue;
            bph += h.phys;
            bl2 += h.life;
            bpb += h.pub;
        }
        std::printf("    physics     %.0f ms (%.0f%%)\n", bph, 100.0 * bph / bt);
        std::printf("    life        %.0f ms (%.0f%%)\n", bl2, 100.0 * bl2 / bt);
        std::printf("    publish     %.0f ms (%.0f%%)\n", bpb, 100.0 * bpb / bt);
        // WHAT IS LEFT IS THE RENDER DISPATCH AND ANYTHING NOT YET
        // TIMED. A big number here is not an answer, it is the next
        // place to put a clock.
        std::printf("    unaccounted %.0f ms (%.0f%%)\n", bt - bs - bph - bl2 - bpb,
                    100.0 * (bt - bs - bph - bl2 - bpb) / bt);
    }
    std::fflush(stdout);
}

void ForestApp::printProfile() {
    if (frameMs_.empty()) return;
    // The first frames of a run are the prime finishing and the first
    // structure builds landing, and they are not what the engine does when
    // it is running. Dropped so a steady-state number is a steady-state
    // number.
    const size_t warm = mini(size_t(30), frameMs_.size() / 4);
    std::vector<float> f(frameMs_.begin() + warm, frameMs_.end());
    std::vector<float> u(streamMs_.begin() + warm, streamMs_.end());
    const size_t n = f.size();
    if (n == 0) return;

    double sum = 0.0, streamSum = 0.0;
    for (size_t i = 0; i < n; ++i) { sum += f[i]; streamSum += u[i]; }

    std::vector<float> sorted = f;
    std::sort(sorted.begin(), sorted.end());
    auto pct = [&](double q) { return sorted[mini(n - 1, size_t(q * double(n)))]; };
    const float med = pct(0.50);

    size_t hitches = 0, streamHitches = 0;
    float worstStream = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        if (f[i] > 2.0f * med) {
            ++hitches;
            // Attributed to the streamer when the streamer accounts for
            // most of the overshoot -- which is a claim the numbers can
            // support, unlike "it felt like loading".
            if (u[i] > 0.5f * (f[i] - med)) ++streamHitches;
        }
        worstStream = maxf(worstStream, u[i]);
    }

    // The device-side breakdown, if the profiler collected one.
    //
    // EVERY EVENT, NOT A LIST OF NAMES (2026-09-23). This used to keep five
    // leaves it knew about and drop the rest, which is how "probes" and
    // "fog" were silently missing for weeks and how "atmosphere" and
    // "cloudfill" still were -- a profile that filters by name can only
    // ever confirm what its author already suspected. Printed as the tree
    // Falcor records, indented by depth, CPU beside GPU: the CPU column is
    // the cost of RECORDING the scope, which is what the frame loop pays.
    if (Falcor::Profiler *prof = getDevice()->getProfiler()) {
        std::printf("\n  %-44s %9s %9s\n", "gpu scope", "gpu ms", "cpu ms");
        for (Falcor::Profiler::Event *e : prof->getEvents()) {
            if (!e) continue;
            const std::string path = e->getName();
            int depth = 0;
            for (char ch : path) depth += ch == '/' ? 1 : 0;
            const size_t slash = path.find_last_of('/');
            const std::string leaf =
                slash == std::string::npos ? path : path.substr(slash + 1);
            const std::string label =
                std::string(size_t(maxi(0, depth - 1) * 2), ' ') + leaf;
            std::printf("  %-44s %9.3f %9.3f\n", label.c_str(),
                        double(e->getGpuTimeAverage()), double(e->getCpuTimeAverage()));
        }
    }

    // -- ...AND WHAT EACH FEATURE COSTS THE TRACE -- see kAblFirst ---------
    if (ablateOn()) {
        std::printf("\n  %-26s %11s %9s %10s %7s\n", "ablation (standing)", "camera ms",
                    "fog ms", "frame gpu", "frames");
        const double base = ablN_[kAblBase] ? ablSum_[kAblBase] / ablN_[kAblBase] : 0.0;
        for (int k = 0; k < kAblCount; ++k) {
            if (!ablN_[k]) continue;
            const double cam = ablSum_[k] / ablN_[k];
            std::printf("  %-26s %8.3f %+5.0f%% %9.3f %10.3f %7d\n", kAblName[k], cam,
                        base > 0.0 ? 100.0 * (cam - base) / base : 0.0,
                        ablFog_[k] / ablN_[k], ablAll_[k] / ablN_[k], ablN_[k]);
        }
    }

    // -- ...AND THE MAIN THREAD, CUT AT ITS OWN BLOCKS -- see CpuSeg --------
    //
    // Over EVERY frame since launch, prime included, so it is read against
    // the period line under it as shares rather than as absolute steady-state
    // costs. The row that matters is the one that is big for no reason.
    if (segFrames_ > 0) {
        double inside = 0.0;
        std::printf("\n  %-34s %9s %9s\n", "cpu segment", "mean ms", "worst ms");
        for (int k = 0; k < kSegCount; ++k) {
            const double mean = segSum_[k] / double(segFrames_);
            inside += mean;
            std::printf("  %-34s %9.3f %9.2f\n", kSegName[k], mean, segWorst_[k]);
        }
        std::printf("  %-34s %9.3f\n", "= onFrameRender", inside);
        for (int k = 0; k < kLapCount; ++k)
            std::printf("    %-30s %9.3f %9.2f\n", kLapName[k],
                        lapSum_[k] / double(segFrames_), lapWorst_[k]);
        std::printf("  %-34s %9.3f   (the frame period minus the above: present, Falcor)\n",
                    "outside it", sum / double(n) - inside);
    }

    const World::Profile w = world_.profile();
    std::printf(
        "\nv2 profile -- %zu frames at %dx%d -> %dx%d, %s\n"
        "  frame     mean %.2f ms (%.0f fps)   median %.2f   p95 %.2f   p99 %.2f   max %.2f\n"
        "  hitches   %zu over 2x median (%.2f%%), %zu of them streaming\n"
        "  stream    %.3f ms/frame average, worst frame %.2f ms\n",
        n, tracer_.width(), tracer_.height(), tracer_.outWidth(), tracer_.outHeight(),
        tracer_.denoising() ? dlssQualityName(opt_.dlssQuality) : "accumulate",
        sum / double(n), 1000.0 * double(n) / maxf(1e-6f, float(sum)), med, pct(0.95),
        pct(0.99), sorted[n - 1], hitches, 100.0 * double(hitches) / double(n), streamHitches,
        streamSum / double(n), worstStream);
    std::printf(
        "  chunks    %zu meshed on workers, %zu adopted on the main thread\n"
        "  mesh      %.1f ms/chunk (off-thread)\n"
        "  blas      %.2f ms/batch over %zu batches   %.1f ms total (MAIN THREAD)\n"
        "  pool      %.2f ms/chunk   %.1f ms total    (MAIN THREAD)\n"
        "  tlas      %.2f ms/rebuild over %zu rebuilds  %.1f ms total (MAIN THREAD)\n",
        w.meshed, w.adopted, w.meshed ? w.meshMs / double(w.meshed) : 0.0,
        w.blasCalls ? w.blasMs / double(w.blasCalls) : 0.0, w.blasCalls, w.blasMs,
        w.adopted ? w.poolMs / double(w.adopted) : 0.0, w.poolMs,
        w.tlasCalls ? w.tlasMs / double(w.tlasCalls) : 0.0, w.tlasCalls, w.tlasMs);
    {
        const size_t nearMeshed = w.meshed - w.meshedFar;
        std::printf("  meshsplit near %zu (%.1f ms each, %zu dropped)   far %zu (%.1f ms each, %zu adopted, %zu dropped)\n",
                    nearMeshed, nearMeshed ? (w.meshMs - w.meshMsFar) / double(nearMeshed) : 0.0,
                    w.nearDropped, w.meshedFar, w.meshedFar ? w.meshMsFar / double(w.meshedFar) : 0.0,
                    w.farAdopted, w.farDropped);
        if (nearMeshed)
            std::printf("  meshstage near: bricks %.1f  expand %.1f  scatter %.1f ms each\n",
                        w.stageMs[0] / double(nearMeshed), w.stageMs[1] / double(nearMeshed),
                        w.stageMs[2] / double(nearMeshed));
        if (nearMeshed)
            std::printf("  meshstage bricks: gather %.1f  ground %.1f  water %.1f  grass %.1f ms each\n",
                        w.brickMs[0] / double(nearMeshed), w.brickMs[1] / double(nearMeshed),
                        w.brickMs[2] / double(nearMeshed), w.brickMs[3] / double(nearMeshed));
        sampleprof::report();
    }
    if (w.tlasCalls)
        std::printf("  tlas      split: list %.2f  upload %.2f  build %.2f ms/rebuild, %zu instances at the last\n",
                    w.tlasAsmMs / double(w.tlasCalls), w.tlasUpMs / double(w.tlasCalls),
                    w.tlasBuildMs / double(w.tlasCalls), w.tlasInstances);
    if (w.tlasFarBuilds)
        std::printf("  tlas      far trees: %u build(s) of their own structure, %u instances at the last, %u near copies\n",
                    w.tlasFarBuilds, w.tlasFarInstances, w.tlasFarHeld);
    if (w.tlasCalls)
        std::printf("  tlas      list: bands %.2f  plan %.2f  copy %.2f ms/rebuild%s",
                    w.tlasBandMs / double(w.tlasCalls), w.tlasPlanMs / double(w.tlasCalls),
                    w.tlasCopyMs / double(w.tlasCalls), "\n");
    if (opt_.sharcStats && sharc_.available()) {
        const Sharc::Stats st = sharc_.readStats();
        const double cap = double(sharc_.capacity());
        std::printf(
            "  cache     %u of %u entries live (%.1f%% occupancy)\n"
            "  cache     %u queries, %u hit (%.1f%%), %u inserts dropped (bucket full)\n",
            st.live, sharc_.capacity(), 100.0 * double(st.live) / cap,
            st.queries, st.hits,
            st.queries ? 100.0 * double(st.hits) / double(st.queries) : 0.0,
            st.insertFails);
    }
    std::printf("  drain     %.1f ms over %zu drains (%zu forced)   take %.1f   rering %.1f   far held %zu frames, near held %zu\n",
                w.drainMs, w.drains, w.forcedDrains, w.takeMs, w.reringMs, w.farHeld, w.nearHeld);
    vramCensus(true);
    {
        size_t ph = 0, pm = 0;
        double pms = 0.0, pmb = 0.0;
        world_.poolMisses(&ph, &pm, &pms, &pmb);
        std::printf("  bpools    %zu hits, %zu misses (%.1f ms creating buffers), %.0f MB held now\n", ph, pm, pms,
                    pmb);
        world_.poolBreakdown();
    }
    // THE TRIANGLE POOL'S HIGH-WATER MARK -- what the ring really needed, against
    // what kChunkUnits and kPoolSlack made room for (2026-10-05, the VRAM pass)
    std::printf("  tripool   %s\n", world_.triPoolReport().c_str());
    std::printf("  read      %.1f ms over %zu compacted-size reads, worst %.2f ms\n",
                w.compactReadMs, w.compactReads, w.compactReadWorst);
    std::printf("  rering    worst evict %.2f ms (%zu chunks evicted in all), worst ask %.2f ms\n",
                w.evictWorst, w.evicted, w.askWorst);
    // Nonzero on a walk would mean a frame recorded far more than a frame
    // does -- see World::endDeviceFrameIfDue.
    std::printf("  stale     %zu compactions dropped for a chunk rebuilt since, %zu for one evicted\n",
                w.staleCompactions, w.evictedCompactions);
    std::printf("  devframe  %zu ended by the streamer itself: %zu loading, %zu in frames\n",
                world_.deviceFramesForced(), world_.deviceFramesAtLoad(),
                world_.deviceFramesForced() - world_.deviceFramesAtLoad());
    std::printf("  compact   %.0f MB built -> %.0f MB kept (%.0f%%), %zu still pending\n"
                "  pools     %.0f MB in %zu recycled buffers\n",
                w.uncompactedMb, w.compactedMb,
                w.uncompactedMb > 0.0 ? 100.0 * w.compactedMb / w.uncompactedMb : 0.0,
                w.pendingCompactions, w.poolMb, w.poolBuffers);
    if (const AsSlabHeap *ah = world_.asHeap()) {
        const AsSlabHeap::Cost &c = ah->cost;
        std::printf("  asheap    %zu slabs (%.0f MB live); %zu allocs, scan %.1f ms (worst %.2f); "
                    "%zu slabs made in-frame, %.1f ms (worst %.1f); %zu taken ready-made%c",
                    ah->slabs.size(), double(ah->live) / (1024.0 * 1024.0), c.allocs, c.scanMs, c.scanWorstMs,
                    c.creates, c.createMs, c.createWorstMs, c.spares, 10);
        // ...AND THE SHAPE OF ITS FREE SPACE (2026-10-06 VRAM census): whole
        // empty slabs could be handed back; holes scattered across full ones
        // could not without moving structures
        int bucket[5] = {0, 0, 0, 0, 0};   // free: <10%, 10-25%, 25-50%, 50-90%, >90%
        uint64_t freeAll = 0, biggest = 0, inSparse = 0;
        int nTransient = 0, nGone = 0;
        for (const AsSlabHeap::Slab &sl : ah->slabs) {
            if (!sl.buf) { ++nGone; continue; }   // handed back -- see releaseEmpty
            nTransient += sl.transient;
            uint64_t sf = 0;
            for (const auto &kv : sl.free) sf += kv.second, biggest = std::max(biggest, kv.second);
            freeAll += sf;
            const double fr = sl.size ? double(sf) / double(sl.size) : 0.0;
            const int k = fr < 0.10 ? 0 : fr < 0.25 ? 1 : fr < 0.50 ? 2 : fr < 0.90 ? 3 : 4;
            ++bucket[k];
            if (fr >= 0.50) inSparse += sf;
        }
        uint64_t pend = 0;
        for (const auto &pp : ah->pending) pend += pp.len;
        std::printf("  asfree    %.0f MB free in slabs (%.0f MB still pending release), biggest hole %.1f MB; "
                    "slabs by free share: <10%% %d, 10-25%% %d, 25-50%% %d, 50-90%% %d, >90%% %d "
                    "(%.0f MB free in the half-empty ones)%c",
                    double(freeAll) / 1048576.0, double(pend) / 1048576.0, double(biggest) / 1048576.0, bucket[0],
                    bucket[1], bucket[2], bucket[3], bucket[4], double(inSparse) / 1048576.0, 10);
        std::printf("  asslabs   %zu live (%d transient), %d handed back%c", ah->slabs.size() - size_t(nGone),
                    nTransient, nGone, 10);
        // ...BY CLASS, and what the defragmenter did (2026-10-08 -- see World::defragAs)
        {
            static const char *kCls[AsSlabHeap::kClasses] = {"lasting", "transient", "near", "far", "grass"};
            int nCls[AsSlabHeap::kClasses] = {};
            uint64_t frCls[AsSlabHeap::kClasses] = {};
            for (const AsSlabHeap::Slab &sl : ah->slabs)
                if (sl.buf && sl.cls < AsSlabHeap::kClasses) ++nCls[sl.cls], frCls[sl.cls] += sl.freeBytes();
            std::printf("  asclass  ");
            for (int k = 0; k < AsSlabHeap::kClasses; ++k)
                std::printf(" %s %d (%.0f MB free)", kCls[k], nCls[k], double(frCls[k]) / 1048576.0);
            std::printf("%c  asdefrag  %zu moved (%.0f MB), %zu slabs handed back (%.0f MB), %.1f ms (worst %.2f)%c", 10,
                        c.moved, double(c.movedBytes) / 1048576.0, c.handedBack, double(c.handedBackBytes) / 1048576.0,
                        c.defragMs, c.defragWorstMs, 10);
        }
    }
    std::fflush(stdout);
}

auto ForestApp::keyBriefText() const -> const char * {
    static const std::string player = [] {
        std::string s = keyBriefAll();
        for (const char *dev : {"f            = fly\n", "shift+wheel  = fly speed\n", "x + wheel    = day speed\n",
                                "t            = console\n", "o            = arcade\n"}) {
            const size_t at = s.find(dev);
            if (at != std::string::npos) s.erase(at, std::strlen(dev));
        }
        return s;
    }();
    return opt_.playerBuild ? player.c_str() : keyBriefAll();
}

auto ForestApp::keyBriefAll() -> const char * {
    return
        "left click   = look\n"
        "right-drag   = look, free\n"
        "w a s d      = walk\n"
        "shift        = sprint\n"
        "space        = jump\n"
        "caps lock    = crouch\n"
        "f            = fly\n"
        "shift+wheel  = fly speed\n"
        "x + wheel    = day speed\n"
        "k            = stack count\n"
        "t            = console\n"
        "i            = asset editor\n"
        "ctrl+g       = refresh\n"
        "enter        = record\n"
        "f1           = help\n"
        "f3           = coordinates\n"
        "o            = arcade\n"
        "esc          = settings\n";   // ("remove the again to close text"; the settings panel on Esc, off Y -- user 2026-11-19)
}

auto ForestApp::keyHelpText() -> const char * {
    return
        "\ncontrols:\n"
        "  click the window first  -- it needs focus, the console steals it on launch\n"
        "\n"
        "  left click            capture the mouse and look freely\n"
        "  right-drag            look around without capturing\n"
        "  W A S D               walk (hold shift to sprint)\n"
        "  space                 jump\n"
        "  caps lock             crouch -- and descend, in fly mode\n"
        "  F                     toggle fly mode\n"
        "  shift + scroll wheel  flight speed, while flying (the bare wheel\n"
        "                        still changes the item in your hand)\n"
        "  C                     CINEMA -- no interface, no hand; left click a\n"
        "                        creature to follow it, right click to let go,\n"
        "                        scroll wheel to pull the camera back or in,\n"
        "                        A/D to swing round it, W/S to raise or lower\n"
        "  X + scroll wheel      day/night speed -- scroll down past 0.25x to REWIND\n"
        "  Y                     SETTINGS MENU\n"
        // The console had never been listed here at all, which is most of
        // why /locate needed telling about twice.
        "  K                     the stack count beside the hand -- size, place, tilt\n"
        "                        (it is the AMMO count with the rifle up)\n"
        "  T                     CONSOLE -- /tp x y z goes to coordinates,\n"
        "                        /tp <animal|biome|water> takes you to the\n"
        "                        nearest one, /where says where you\n"
        "                        are, /help lists them. ENTER runs, ESC cancels\n"
        "  I                    ASSET EDITOR -- a deck in the sky, with the\n"
        "                        frog in the middle of it; B swaps in the bonsai\n"
        "  TAB                   replay the last discovery\n"
        "  G                     in the arena level: reset the map\n"
        "  ctrl+G                REFRESH -- the wood as it was generated: every\n"
        "                        pit filled in, every tilled bed turned back,\n"
        "                        the life re-scattered. Not a rebuild -- a\n"
        "                        changed constant still wants one of those\n"
        "  ENTER / F9            RECORD -- press again to stop and save. Always\n"
        "                        the recorder, in every mode and with anything\n"
        "                        in your hands\n"
        "  ctrl+R                the same recorder\n"
        "  R                     RELOAD the gun in your hand\n"
        "  - / =                 exposure down / up\n"
        "  [ / ]                 bounces down / up (6 is the default)\n"
        "  F1                    this help\n"
        "  F3                    coordinates -- x y z at your feet\n"
        // The water panel had this line and no longer has a key at all --
        // it is `--water-ui` now. See onKeyEvent, where L used to be.
        "  O                     NUKETOWN -- a level in its own sky, and the\n"
        "                        only place the assault rifle exists;\n"
        "                        press again to come back to the wood\n"
        "  ESC                the menu -- again to close it and play on\n"
        "                        red quits, green returns, purple is Discord\n\n";
}

void ForestApp::printHelp() const {
    std::printf("%s", keyHelpText());
    // THE EDITOR'S OWN, out of the class that binds them, so this list
    // cannot go on describing a key after it has moved.
    std::printf("  ...and on the asset editor\'s deck:\n");
    int nh = 0;
    const char *const *hr = AssetEdit::help(&nh);
    for (int i = 0; i < nh; ++i) std::printf("%s\n", hr[i]);
    std::printf("\n");
    std::fflush(stdout);
}

std::string ForestApp::bakeDefaults() {
#ifndef V2_SOURCE_DIR
    return "bake unavailable: built without V2_SOURCE_DIR";
#else
    // V2_SOURCE_DIR is "<engine>/src", so the engine root -- and the
    // rebuild script the user is about to be told to run -- is one level up.
    // Derived rather than hardcoded so a copy of this tree elsewhere still
    // reports its own path.
    const std::string srcDir = V2_SOURCE_DIR;
    const std::string root =
        srcDir.size() > 4 ? srcDir.substr(0, srcDir.size() - 4) : srcDir;
    const std::string path = srcDir + "/core/defaults.h";
    char clockText[16];
    clock_.clock(clockText, sizeof(clockText));
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return "could not write " + path;

    std::fprintf(f,
        "// ---------------------------------------------------------------------------\n"
        "// defaults.h -- the settings v2 starts with.\n"
        "//\n"
        "// GENERATED FILE. Everything below is rewritten wholesale by \"Bake as\n"
        "// default\" in the in-viewer settings menu (Y), so hand edits survive only\n"
        "// until the next bake -- but hand edits are perfectly fine, the format is just\n"
        "// constants and the file is checked in.\n"
        "//\n"
        "// The point of it is that the settings menu and the command line stop being\n"
        "// separate universes: fly around, tune the picture until it looks right, bake,\n"
        "// rebuild, and the thing you tuned is what v2 opens with.\n"
        "// ---------------------------------------------------------------------------\n"
        "#pragma once\n"
        "\n"
        "namespace v2 {\n"
        "namespace defaults {\n"
        "\n"
        "constexpr float kScale = %.2ff;\n"
        "constexpr int kDepth = %d;\n"
        "constexpr int kMovingDepth = %d;\n"
        "constexpr float kExposure = %.2ff;\n"
        "constexpr float kShadowLift = %.3ff;\n"
        "constexpr float kSpeed = %.1ff;\n"
        "constexpr float kSensitivity = %.3ff;\n"
        "constexpr float kEye = %.2ff;\n"
        "constexpr float kFov = %.1ff;\n"
        "constexpr float kSunAz = %.1ff;\n"
        "constexpr float kSunEl = %.1ff;\n"
        "constexpr int kWidth = %d;\n"
        "constexpr int kHeight = %d;\n"
        "constexpr int kTrees = %d;\n"
        "constexpr float kTimeOfDay = %.6ff;  // %s\n"
        "constexpr float kCycleSpeed = %.2ff;\n"
        "constexpr bool kAtmosphere = %s;\n"
        "constexpr float kNightBrightness = %.2ff;\n"
        "constexpr bool kBlueNoise = %s;\n"
        "constexpr bool kAutoExposure = %s;\n"
        "constexpr float kBloom = %.2ff;\n"
        "\n"
        "// HOW LOUD THE WOOD IS, as a master gain over the ambience bed -- what\n"
        "// actually reaches the voice is this times the canopy closure at your feet.\n"
        "// 1.00 is the bed at the level it was baked; a quarter of that is a\n"
        "// background rather than a foreground, and it is where the Volume slider\n"
        "// sits at its MIDPOINT. Menu row \"Volume\", or --ambience.\n"
        "constexpr float kAmbience = %.2ff;\n"
        "\n"
        "// HOW MUCH THE THING IN YOUR HAND MOVES as you walk -- a gain over the\n"
        "// stride and the breath in render/helditem.h, not a speed and not a shape.\n"
        "// 1.00 is the look those constants describe, so 2.00 is twice it; 0 nails\n"
        "// the tool to its pose for a reference screenshot. No menu row -- this one\n"
        "// is --hand-sway and a bake, as kBloom and kAutoExposure are.\n"
        "constexpr float kHandSway = %.2ff;\n"
        "\n"
        "}  // namespace defaults\n"
        "}  // namespace v2\n",
        opt_.scale, opt_.r.maxDepth, opt_.movingDepth, opt_.r.exposure, opt_.r.shadowLift,
        player_.walk,
        opt_.sensitivity, player_.eye, fov_,
        // THE BASE, NOT THE DERIVED AZIMUTH. kSunAz is loaded straight
        // into clock_.azimuthBase, but this used to bake sunAz_, which is
        // what azimuthDeg() computed for the CURRENT hour -- so every bake
        // folded that hour's offset into the base and the sun walked east
        // a little further each time. Baking at 23:50 on 2026-09-06 moved
        // it from 6.9 to 95.7 in one go.
        clock_.azimuthBase, sunEl_,
        int(getTargetFbo()->getWidth()),
        int(getTargetFbo()->getHeight()), defaults::kTrees, clock_.tday, clockText,
        clock_.cycleSpeed, atmo_.enabled ? "true" : "false", nightLevel_,
        // BAKED FROM THE LIVE OBJECTS, not from opt_. The menu writes
        // straight to tracer_ and post(), so opt_ still holds whatever the
        // command line said at start-up -- baking that would quietly
        // discard the thing just tuned, which is the one job this has.
        tracer_.blueNoise ? "true" : "false",
        tracer_.post().autoExposure ? "true" : "false", tracer_.post().bloom,
        // opt_.ambience, WHICHEVER WAY THE SOUND WENT. This used to prefer
        // ambience_.masterGain() and fall back to the option, because the
        // slider wrote the voice and never the option -- and a bake under
        // --no-sound or --background would otherwise have written back the
        // 1.0 the object was constructed with, turning the wood up fourfold
        // for having tuned the picture in silence.
        //
        // THAT INVERTED WHEN THE MASTER FADER LANDED. masterGain() now holds
        // opt_.ambience TIMES opt_.volume (see applyVolumes), so reading it
        // would bake the room's own volume into the wood's level: turn the
        // game down to type, bake, and the bed is permanently quieter. The
        // option is the number the player actually set, in both states, so
        // there is no longer a fallback to choose between.
        opt_.ambience,
        // Straight off the live object, like the two above it: the menu
        // row writes into held_ and never into opt_, so opt_ still holds
        // whatever the command line said at start-up.
        held_.sway);
    std::fclose(f);
    // The FULL PATH, not just the file name. "run rebuild.bat" is only
    // useful if you already know which of the engine trees it lives in,
    // and the exe is launched from the repo root rather than from beside
    // its own source -- so the obvious place to look is the wrong one.
    return "baked. now run " + root + "/rebuild.bat";
#endif
}

// -- THE MAP (see minimapOn_) -----------------------------------------------------------------------------------------
// One RGBA8 square, kMapPx a side, over world [-half, half]^2 -- north up (world z runs south, like the DEM's rows):
// the DEM at 32 m (DemTiles level 5) sampled at each pixel's middle; land tinted by height across the block's own
// range (the low sage flats tan, the forest green, the high ground grey, the tops snow) and shaded from the north-west
// (the slope exaggerated x3, a pixel being ~170 m); lakes blue; past the data's edge (the circle's corners) dark.
// (THE SHARP NEAR MAP -- user 2026-11-19: "the quality of the map is very poor when zoomed in.. keep the quality high even
//  when zooming in on the mini map": the whole map is one 512 px bake, ~100 m a pixel. The bake now takes a CENTRE, a DEM
//  level and the whole map's height range (gMapLo/Hi, so its colours are the whole map's): drawMinimap bakes a finer
//  square round what the zoomed map shows, and draws it over the coarse one)
static float gMapLo = 0.0f, gMapHi = 0.0f;   // (the whole map's ground range, from its bake)
static std::vector<uint8_t> bakeMapPixelsAt(DemTiles *dt, double cx, double cz, double half, int N, int lvl, bool whole);
static std::vector<uint8_t> bakeMapPixels(DemTiles *dt, double half, int N) {
    return bakeMapPixelsAt(dt, 0.0, 0.0, half, N, 5, true);
}
static std::vector<uint8_t> bakeMapPixelsAt(DemTiles *dt, double cx, double cz, double half, int N, int lvl, bool whole) {
    std::vector<uint8_t> px(size_t(N) * size_t(N) * 4, 0);
    if (!dt || dt->w0 <= 0 || dt->h0 <= 0) return px;
    const double hx = 0.5 * double(dt->w0), hz = 0.5 * double(dt->h0);
    DemTiles::View v = whole ? dt->view(lvl, -hx, -hz, hx, hz)
                             : dt->view(lvl, std::max(-hx, cx - half - 64.0), std::max(-hz, cz - half - 64.0),
                                        std::min(hx, cx + half + 64.0), std::min(hz, cz + half + 64.0));
    const double step = 2.0 * half / double(N);
    std::vector<float> h(size_t(N) * size_t(N), 0.0f);
    std::vector<uint8_t> wet(size_t(N) * size_t(N), 0), in(size_t(N) * size_t(N), 0);
    float lo = 1e30f, hi = -1e30f;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const double wx = cx - half + (double(i) + 0.5) * step, wz = cz - half + (double(j) + 0.5) * step;
            const size_t k = size_t(j) * size_t(N) + size_t(i);
            h[k] = v.heightM(wx, wz);
            in[k] = std::abs(wx) <= hx && std::abs(wz) <= hz;
            wet[k] = in[k] && (v.cover(wx, wz) >> 4) == 5;
            if (in[k] && !wet[k]) lo = std::min(lo, h[k]), hi = std::max(hi, h[k]);
        }
    if (hi <= lo) hi = lo + 1.0f;
    if (whole) gMapLo = lo, gMapHi = hi;                    // (the whole map's range...)
    else if (gMapHi > gMapLo) lo = gMapLo, hi = gMapHi;     // (...a near bake's colours by it)
    struct Stop { float t, r, g, b; };
    static const Stop kRamp[] = {{0.00f, 150, 142, 96},  {0.18f, 128, 132, 84}, {0.30f, 62, 98, 56},
                                 {0.55f, 48, 84, 50},    {0.72f, 104, 108, 88}, {0.86f, 150, 146, 138},
                                 {0.93f, 226, 230, 236}, {1.00f, 248, 250, 252}};
    static constexpr int kStops = int(sizeof kRamp / sizeof kRamp[0]);
    auto ramp = [&](float t, float *c) {
        t = std::min(1.0f, std::max(0.0f, t));
        int s = 0;
        while (s + 2 < kStops && t > kRamp[s + 1].t) ++s;
        const Stop &a = kRamp[s], &b = kRamp[s + 1];
        const float u = std::min(1.0f, std::max(0.0f, (t - a.t) / std::max(1e-6f, b.t - a.t)));
        c[0] = a.r + (b.r - a.r) * u, c[1] = a.g + (b.g - a.g) * u, c[2] = a.b + (b.b - a.b) * u;
    };
    const float L[3] = {-0.577f, 0.577f, -0.577f};   // the light from the north-west and above (x east, y up, z south)
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const size_t k = size_t(j) * size_t(N) + size_t(i);
            const int i0 = std::max(0, i - 1), i1 = std::min(N - 1, i + 1), j0 = std::max(0, j - 1), j1 = std::min(N - 1, j + 1);
            const float dx = (h[size_t(j) * N + i1] - h[size_t(j) * N + i0]) / float(double(i1 - i0) * step) * 3.0f;
            const float dz = (h[size_t(j1) * N + i] - h[size_t(j0) * N + i]) / float(double(j1 - j0) * step) * 3.0f;
            const float nl = 1.0f / std::sqrt(dx * dx + 1.0f + dz * dz);
            const float lit = std::max(0.0f, (-dx * L[0] + L[1] - dz * L[2]) * nl);
            const float shade = 0.45f + 0.75f * lit;
            float c[3];
            const double wx = cx - half + (double(i) + 0.5) * step, wz = cz - half + (double(j) + 0.5) * step;
            if (wet[k]) {
                c[0] = 34, c[1] = 82, c[2] = 136;   // a lake, flat
            } else {
                ramp((h[k] - lo) / (hi - lo), c);
                // THE GROUND'S OWN COLOURS (user 2026-10-31: "update map to reflect the smooth blend of the terrain. the
                // minimap should represent the terrain"): the photograph's palette the ground is drawn with (DemTiles'
                // ramp -- the texel's bits 29..31), averaged over a 4 x 4 of the pixel's own metres, so a wood fades into
                // its meadow and the desert into the canyon as they do on the ground; the height ramp only where there is
                // no photograph. Then the peaks' snow by height (the canyon by its own -- place.h canyonShift)
                if (in[k] && dt->rampCount >= 8) {
                    float acc[3] = {0, 0, 0};
                    int got = 0;
                    for (int sj = 0; sj < 4; ++sj)
                        for (int si = 0; si < 4; ++si) {
                            const double qx = wx + (double(si) - 1.5) * 0.25 * step, qz = wz + (double(sj) - 1.5) * 0.25 * step;
                            const uint8_t cb = v.cover(qx, qz);
                            if ((cb >> 4) == 5) continue;   // (a lake's metres: its blue is the lake's own, below)
                            const int pi = std::min(7, int(cb & 15));
                            // (NOT A HOLE IN THE PHOTOGRAPH -- user 2026-11-14, the Smokies: "FIX THE MAP in the top right on
                            //  the smokies. theres black squares": its aerials have missing tiles, black, and the palette
                            //  kept a near-black colour for them (32, 27, 33) -- squares of it on the map. Such a colour is
                            //  skipped; a pixel with nothing else keeps the height ramp's)
                            if (int(dt->ramp[pi * 3]) + int(dt->ramp[pi * 3 + 1]) + int(dt->ramp[pi * 3 + 2]) < 120) continue;
                            for (int q = 0; q < 3; ++q) acc[q] += float(dt->ramp[pi * 3 + q]);
                            ++got;
                        }
                    if (got) for (int q = 0; q < 3; ++q) c[q] = acc[q] / float(got);
                }
                {
                    const float asl = h[k] + dt->datum - place().canyonShift * canyonWeight(wx, wz);
                    const float sn = std::clamp((asl - (place().snowLineAsl - 60.0f)) / 120.0f, 0.0f, 1.0f);
                    for (int q = 0; q < 3; ++q) c[q] += (240.0f - c[q]) * sn * 0.85f;
                }
                // THE BIOMES AS THEY ARE DRAWN (user 2026-10-31: "make the minimap reflect the biomes. it currently doesnt
                // show the right colors"): a beach's sand, Antarctica's snow, the canyon's orange to maroon by its own
                // height (place.h's weights -- the same eases the world uses)
                if (in[k] && (v.cover(wx, wz) >> 4) == 9) c[0] = 226, c[1] = 212, c[2] = 168;
                if (const float aw = arcticWeight(wx, wz); aw > 0.0f) {
                    const float snow[3] = {238, 243, 250};
                    for (int q = 0; q < 3; ++q) c[q] += (snow[q] - c[q]) * aw;
                }
                if (const float cw = canyonWeight(wx, wz); cw > 0.0f && (v.cover(wx, wz) >> 4) != 9) {
                    const float t = std::clamp((h[k] - place().canyonShift - 750.0f) / 1550.0f, 0.0f, 1.0f);
                    const float org[3] = {206, 112, 46}, mar[3] = {118, 44, 32};
                    for (int q = 0; q < 3; ++q) c[q] += (org[q] + (mar[q] - org[q]) * t - c[q]) * cw;
                }
                for (float &q : c) q *= shade;
            }
            if (!in[k]) {
                if (place().hasSea) c[0] = 34, c[1] = 82, c[2] = 136;   // an island's map: the sea runs on (place.h sea)
                else for (float &q : c) q = q * 0.22f + 6.0f;                   // past the data: the dark round the map
            }
            uint8_t *o = &px[k * 4];
            for (int q = 0; q < 3; ++q) o[q] = uint8_t(std::min(255.0f, std::max(0.0f, c[q])));
            o[3] = 255;
        }
    // (NORTH UP, checked: the lake down the map's middle runs from Crystal Bay ~15 km north of the middle to Stateline
    //  ~17 km south -- so its wet rows should span about z -15 .. +17 km)
    // (the one stretch of water through the map's middle, walked out both ways from it)
    double wz0 = 0.0, wz1 = 0.0;
    if (!whole) return px;   // (a near bake says nothing)
    {
        const int mj = N / 2, mi = N / 2;
        auto wetAt = [&](int j) { return j >= 0 && j < N && wet[size_t(j) * size_t(N) + size_t(mi)]; };
        if (wetAt(mj)) {
            int j0 = mj, j1 = mj;
            while (wetAt(j0 - 1)) --j0;
            while (wetAt(j1 + 1)) ++j1;
            wz0 = -half + (j0 + 0.5) * step, wz1 = -half + (j1 + 0.5) * step;
        }
    }
    std::printf("v2: map: %d x %d over +-%.1f km (the data +-%.1f x %.1f km), ground %.0f..%.0f m, lake on the middle "
                "column z %.1f .. %.1f km%c",
                N, N, half * 0.001, hx * 0.001, hz * 0.001, double(lo + dt->datum), double(hi + dt->datum),
                wz0 * 0.001, wz1 * 0.001, 10);
    std::fflush(stdout);
    return px;
}

// -- [M], THE MAP VIEW ON AND OFF (see mapView_) -----------------------------------------------------------------------
void ForestApp::setMapView(bool on) {
    if (on == mapView_) return;
    mapView_ = on;
    // (the rise and the fall themselves are app_frame's: mapBlend_ -- only the switches are here)
    if (on) {
        if (!mapViewHeld_) mapPrevView_ = view_, mapViewHeld_ = true;   // (not again if pressed mid-fall)
        // (THE CLOUDS STAY since 2026-10-30, user: "when pressing m for map, the clouds dissapear. keep the clouds now" --
        //  they were switched off here on 10-25's "remove the clouds for this")
        setCapture(false);         // (the cursor, not the look: no control of the player's while it is up)
    } else {
        if (!menuOpen_) setCapture(true);   // the look again
    }
}

// ...AND THE PLAYER ON IT, A RED DOT ON THE GROUND (user 2026-10-25): the feet projected through this frame's camera
// (gViewPos / gViewDir, the camera app_frame built), a red disc ringed white with a soft shadow -- a few pixels across
// whatever the height, as a mark on a map is. Over the frame, under every window.
void ForestApp::drawMapDot() {
    if (mapBlend_ < 0.6f || cinema_ || bootLoading_ || world_.levelOn() || deathAtMs_ >= 0.0) return;
    const int al = int(255.0f * std::min(1.0f, (mapBlend_ - 0.6f) / 0.3f));   // (in as the camera arrives)
    const Vec3 f = gViewDir;
    Vec3 r = cross(f, Vec3(0.0f, 1.0f, 0.0f));
    const float rl = length(r);
    if (rl < 1e-6f) return;
    r = r * (1.0f / rl);
    const Vec3 u = cross(r, f);
    const float W = ImGui::GetIO().DisplaySize.x, H = ImGui::GetIO().DisplaySize.y;
    const float t = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f);   // (the vertical field, as Camera reads it)
    const float s = std::max(1.0f, H / 1080.0f);
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const auto dot_ = [&](const Vec3 &at, ImU32 fill) {
        const Vec3 v = at - gViewPos;
        const float z = dot(v, f);
        if (z <= 1.0f) return;
        const ImVec2 c(0.5f * W + dot(v, r) / z / t * 0.5f * H, 0.5f * H - dot(v, u) / z / t * 0.5f * H);
        dl->AddCircleFilled(ImVec2(c.x + 1.5f * s, c.y + 2.0f * s), 8.0f * s, IM_COL32(0, 0, 0, 90 * al / 255), 24);
        dl->AddCircleFilled(c, 8.0f * s, IM_COL32(255, 255, 255, 235 * al / 255), 24);
        dl->AddCircleFilled(c, 6.0f * s, fill, 24);
    };
    // ...AND HOME, A BLUE DOT (user 2026-11-02: "on the map on keybind m, add a blue dot for the home, which is the
    // cabin"): /home's own answer (homeSpot -- the cabin first), drawn first so the player's red sits over it when
    // you stand there. (Its height when it has none: yours -- looking straight down from 1.5 km it moves nothing.)
    if (HomeSpot hs; homeSpot(&hs))
        dot_(Vec3(hs.feet.x, hs.hasY ? hs.feet.y : player_.pos.y, hs.feet.z), IM_COL32(40, 120, 255, al));
    dot_(player_.pos, IM_COL32(225, 30, 30, al));
}

static float gMiniZoom = 1.5f;   // (the minimap's zoom: 1 the whole map -- see drawMinimap; the wheel over it moves it)
// (the sharp near map -- drawMinimap: its bake in flight, its texture, the square it holds and the one asked for)
static std::future<std::vector<uint8_t>> gNearJob;
static Falcor::ref<Falcor::Texture> gNearTex;
static double gNearX = 0.0, gNearZ = 0.0, gNearHalf = 0.0, gNearAskX = 0.0, gNearAskZ = 0.0, gNearAskHalf = 0.0;

void ForestApp::drawMinimap() {
    // V2_MAP_WHY: a TEST knob -- why the map is not up, once a second (2026-11-01: "I still didnt see it")
    static const bool kWhy = std::getenv("V2_MAP_WHY") != nullptr;
    if (kWhy) {
        static double at = 0.0;
        if (nowSeconds() - at > 1.0) {
            at = nowSeconds();
            DemTiles *dt = clip_.ok ? clip_.demTilesForMesh() : nullptr;
            std::printf("map why: on %d player %d clip %d cinema %d boot %d level %d dead %d asked %d tex %d tiles w0 %d\n",
                        int(minimapOn_), int(opt_.playerBuild), int(clip_.ok), int(cinema_), int(bootLoading_),
                        int(world_.levelOn()), int(deathAtMs_ >= 0.0), int(mapAsked_), int(bool(mapTex_)), dt ? dt->w0 : -1);
            std::fflush(stdout);
        }
    }
    // (THE SAVED SWITCH, read once -- "minimap" in the settings file, saveSettings; a run that skips the file keeps its own)
    {
        static bool minimapRead = false;
        if (!minimapRead && !opt_.settingsSkipped) {
            minimapRead = true;
            const std::string sf = settingsFile();
            if (FILE *mf = sf.empty() ? nullptr : std::fopen(sf.c_str(), "rb")) {
                char k[64], v[64];
                while (std::fscanf(mf, " %63s %63s", k, v) == 2)
                    if (std::string(k) == "minimap") minimapOn_ = std::atoi(v) != 0;
                std::fclose(mf);
            }
        }
        // ...AND FREEZE TIME, ITS HOUR, THE SNOW (user 2026-12-01 -- saveSettings): once the world is up, so nothing in the
        // load sets the clock after it. A frozen clock comes back frozen at the hour it was frozen at
        static bool worldRead = false;
        if (!worldRead && !bootLoading_ && !opt_.settingsSkipped) {
            worldRead = true;
            const std::string sf = settingsFile();
            if (FILE *mf = sf.empty() ? nullptr : std::fopen(sf.c_str(), "rb")) {
                char k[64], v[64];
                int frz = -1, snw = -1;
                float tod = -1.0f;
                while (std::fscanf(mf, " %63s %63s", k, v) == 2) {
                    const std::string ks(k);
                    if (ks == "freeze_time") frz = std::atoi(v);
                    else if (ks == "time_of_day") tod = float(std::atof(v));
                    else if (ks == "snow") snw = std::atoi(v);
                }
                std::fclose(mf);
                if (frz == 1) {
                    clock_.paused = true;
                    if (tod >= 0.0f && tod < 1.0f) clock_.tday = tod;
                    invalidate();
                }
                if (snw >= 0 && (snw != 0) != snowOn_) {
                    snowOn_ = snw != 0;
                    if (snowOn_) snowFallClock_ = snowLayClock_ = 0.0f;
                }
                if (frz == 1 || snw >= 0)
                    std::printf("v2: settings: time %s%s, snow %s\n", frz == 1 ? "frozen at " : "running",
                                frz == 1 ? std::to_string(clock_.tday * 24.0f).substr(0, 5).c_str() : "", snowOn_ ? "on" : "off"),
                        std::fflush(stdout);
            }
        }
    }
    if (!minimapOn_ || opt_.playerBuild || cinema_ || bootLoading_ || world_.levelOn() || deathAtMs_ >= 0.0 || quitting_)   // (quitting: the interface goes first -- beginQuit)
        return;
    // NO MAP LOADED, THE MINIMAP'S FRAME ALL THE SAME (user 2026-11-19, in ui.bat's empty world: "the minimap isnt showing
    // when its on"): the map is baked from the loaded ground, and the empty world has none -- so the square shows, where
    // and as large as the real one, as dark glass with a faint grid, your arrow at its middle and "no map" under it
    if (!clip_.ok) {
        ImDrawList *dl = ImGui::GetBackgroundDrawList();
        const float W = ImGui::GetIO().DisplaySize.x, H = ImGui::GetIO().DisplaySize.y;
        const float u = std::max(1.0f, H / 1080.0f);
        const float R = std::round(H * 0.13f), m = std::round(H * 0.025f), rr = std::round(0.2f * R);
        const ImVec2 c(W - m - R, m + R), a(c.x - R, c.y - R), b(c.x + R, c.y + R);
        dl->AddRectFilled(ImVec2(a.x + 2 * u, a.y + 3 * u), ImVec2(b.x + 2 * u, b.y + 3 * u), IM_COL32(0, 0, 0, 90), rr);
        dl->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4(0.004f, 0.005f, 0.008f, 0.80f)), rr);
        for (int k = 1; k < 4; ++k) {
            const float t = float(k) / 4.0f;
            dl->AddLine(ImVec2(a.x + 2.0f * R * t, a.y + rr * 0.5f), ImVec2(a.x + 2.0f * R * t, b.y - rr * 0.5f), IM_COL32(255, 255, 255, 16), 1.0f);
            dl->AddLine(ImVec2(a.x + rr * 0.5f, a.y + 2.0f * R * t), ImVec2(b.x - rr * 0.5f, a.y + 2.0f * R * t), IM_COL32(255, 255, 255, 16), 1.0f);
        }
        const float s = 7.0f * u;
        dl->AddCircleFilled(c, s * 0.75f, IM_COL32(230, 40, 40, 255), 24);   // (the player: a red dot -- 2026-11-20, was a white arrow)
        const char *t = "no map";
        const ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(c.x - 0.5f * ts.x, b.y - ts.y - R * 0.15f), IM_COL32(255, 255, 255, 120), t);
        return;
    }
    // THE BAKE, once, off the main thread; the texture the frame it is done
    if (!mapAsked_) {
        // (ASKED ONLY ONCE THE GROUND'S TILES ARE UP -- 2026-11-01, user: "I dont see it": on tahoe80OA the first frame
        //  here came before them, and marking it asked first gave up on the map for the whole session)
        DemTiles *dt = clip_.demTilesForMesh();
        if (!dt || dt->w0 <= 0) return;
        mapAsked_ = true;
        // (the data's own square -- user 2026-10-24: "remove the circle around the square map"; it was the circle round
        // it, every corner inside, x sqrt 2)
        mapHalfM_ = 0.5 * double(std::max(dt->w0, dt->h0));
        const double half = mapHalfM_;
        mapJob_ = std::async(std::launch::async, [dt, half] { return bakeMapPixels(dt, half, kMapPx); });
    }
    if (!mapTex_) {
        if (!mapJob_.valid() || mapJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const std::vector<uint8_t> px = mapJob_.get();
        // V2_MAP_DUMP=<file.ppm>: a TEST knob -- the baked minimap written out (the --shot capture has no ImGui)
        if (const char *dump = std::getenv("V2_MAP_DUMP")) {
            if (FILE *f = std::fopen(dump, "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", kMapPx, kMapPx);
                for (size_t q = 0; q + 3 < px.size(); q += 4) std::fwrite(&px[q], 1, 3, f);
                std::fclose(f);
                std::printf("v2: minimap written to %s\n", dump);
            }
        }
        mapTex_ = getDevice()->createTexture2D(uint32_t(kMapPx), uint32_t(kMapPx), Falcor::ResourceFormat::RGBA8UnormSrgb,
                                               1, 1, px.data(), Falcor::ResourceBindFlags::ShaderResource);
        if (!mapTex_) return;
    }
    // UNDER THE PANELS (user 2026-10-24: "when pressing k, let the k settings display over the map"): the background
    // list -- over the frame, under every window -- not the foreground one, which is drawn over all of them
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const float W = ImGui::GetIO().DisplaySize.x, H = ImGui::GetIO().DisplaySize.y;
    const float u = std::max(1.0f, H / 1080.0f);   // a pixel at 1080p
    const float R = std::round(H * 0.13f), m = std::round(H * 0.025f);
    const ImVec2 c(W - m - R, m + R);
    // the square: a shadow, the map (no disc round it any more)
    // (THE [Y] PANEL'S CURVED CORNERS -- user 2026-11-19: "make the minimap have the same curved edges": the card's corner is
    //  ~a tenth of its width, so the map's is a tenth of its own, its shadow the same)
    const float mapRound = std::round(0.2f * R);
    dl->AddRectFilled(ImVec2(c.x - R + 2 * u, c.y - R + 3 * u), ImVec2(c.x + R + 2 * u, c.y + R + 3 * u), IM_COL32(0, 0, 0, 90),
                      mapRound);
    // ZOOMED IN ON YOU (user 2026-11-19: "on the minimap... can you zoom in more by default... zoom in 50%"): a window of
    // the whole map's texture, 1/zoom of it across, centred on where you stand -- held inside the map at its edges (the
    // arrow then moves off the middle). gMiniZoom 1.5 at the start; 1 is the whole map, as it was
    // ...AND THE WHEEL ZOOMS IT (the same ask: "when the cursor is hovering over the minimap ... the player can zoom in and
    // out of the minimap with the scroll wheel ... from the settings menu"): with the settings panel up (the mouse free)
    // and the pointer over the map, each notch x1.15 in or out, 1 to 8
    {
        const ImGuiIO &io = ImGui::GetIO();
        const bool over = io.MousePos.x >= c.x - R && io.MousePos.x <= c.x + R && io.MousePos.y >= c.y - R && io.MousePos.y <= c.y + R;
        if (gCapPanelOpen && over && io.MouseWheel != 0.0f)
            gMiniZoom = std::clamp(gMiniZoom * std::pow(1.15f, io.MouseWheel), 1.0f, 8.0f);
    }
    const double viewHalf = mapHalfM_ / double(gMiniZoom);
    double vcx = clip_.originX + double(pos_.x), vcz = clip_.originZ + double(pos_.z);
    vcx = std::clamp(vcx, -mapHalfM_ + viewHalf, mapHalfM_ - viewHalf);
    vcz = std::clamp(vcz, -mapHalfM_ + viewHalf, mapHalfM_ - viewHalf);
    {
        const float u0 = float((vcx - viewHalf + mapHalfM_) / (2.0 * mapHalfM_)), u1 = float((vcx + viewHalf + mapHalfM_) / (2.0 * mapHalfM_));
        const float v0 = float((vcz - viewHalf + mapHalfM_) / (2.0 * mapHalfM_)), v1 = float((vcz + viewHalf + mapHalfM_) / (2.0 * mapHalfM_));
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(mapTex_.get()), ImVec2(c.x - R, c.y - R), ImVec2(c.x + R, c.y + R),
                            ImVec2(u0, v0), ImVec2(u1, v1), IM_COL32(255, 255, 255, 255), mapRound);
    }
    // THE SHARP NEAR MAP (see bakeMapPixelsAt): zoomed in past 1.15, a 1024 px bake of a square kNearPad x the shown one
    // round its middle, at the DEM level matching its metres a pixel -- baked off the main thread, again when the shown
    // square leaves it or the zoom takes it out of 1.15..2 x the shown size; drawn over the coarse map whenever it holds
    // all of the shown square (until then, and while one bakes, the coarse map shows)
    if (gMiniZoom > 1.15f) {
        constexpr int kNearPx = 1024;
        constexpr double kNearPad = 1.4;
        if (gNearJob.valid() && gNearJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const std::vector<uint8_t> px = gNearJob.get();
            gNearTex = getDevice()->createTexture2D(uint32_t(kNearPx), uint32_t(kNearPx), Falcor::ResourceFormat::RGBA8UnormSrgb, 1, 1,
                                                    px.data(), Falcor::ResourceBindFlags::ShaderResource);
            gNearX = gNearAskX, gNearZ = gNearAskZ, gNearHalf = gNearAskHalf;
        }
        const bool holds = gNearTex && vcx - viewHalf >= gNearX - gNearHalf && vcx + viewHalf <= gNearX + gNearHalf &&
                           vcz - viewHalf >= gNearZ - gNearHalf && vcz + viewHalf <= gNearZ + gNearHalf;
        const bool sized = gNearHalf >= viewHalf * 1.15 && gNearHalf <= viewHalf * 2.0;
        if ((!holds || !sized) && !gNearJob.valid()) {
            if (DemTiles *dt = clip_.demTilesForMesh()) {
                gNearAskX = vcx, gNearAskZ = vcz, gNearAskHalf = viewHalf * kNearPad;
                const double step = 2.0 * gNearAskHalf / double(kNearPx);
                const int lvl = std::clamp(int(std::floor(std::log2(std::max(1.0, step)))), 0, 5);
                const double ax = gNearAskX, az = gNearAskZ, ah = gNearAskHalf;
                gNearJob = std::async(std::launch::async, [dt, ax, az, ah, lvl] { return bakeMapPixelsAt(dt, ax, az, ah, 1024, lvl, false); });   // (1024: kNearPx)
            }
        }
        if (holds && sized) {
            const double s2 = 2.0 * gNearHalf;
            const float n0 = float((vcx - viewHalf - (gNearX - gNearHalf)) / s2), n1 = float((vcx + viewHalf - (gNearX - gNearHalf)) / s2);
            const float m0 = float((vcz - viewHalf - (gNearZ - gNearHalf)) / s2), m1 = float((vcz + viewHalf - (gNearZ - gNearHalf)) / s2);
            dl->AddImageRounded(reinterpret_cast<ImTextureID>(gNearTex.get()), ImVec2(c.x - R, c.y - R), ImVec2(c.x + R, c.y + R),
                                ImVec2(n0, m0), ImVec2(n1, m1), IM_COL32(255, 255, 255, 255), mapRound);
        }
    }
    auto toMap = [&](double wx, double wz) {
        return ImVec2(c.x + float((wx - vcx) / viewHalf) * R, c.y + float((wz - vcz) / viewHalf) * R);
    };

    // -- THE OLD 40 km MAP, A HOLOGRAM: faint blue scan lines drifting down inside it, a bright band sweeping through,
    //    and its edge as blue voxels that shimmer, each with a glow behind it
    // ...BACK 2026-10-31 (user: "can you also put back the 40km blue line square on the minimap"), ON TAHOE ONLY and only
    //    on a block bigger than it (removed 10-29: drawn over Trinity Lake's 20 km map it was twice the map and painted
    //    all of it blue). No 60 km edge since 10-28.
    // ...REMOVED AGAIN 2026-11-03 (user: "remove the 40km blue square on the minimap"): kShowOld40 false; true brings it back
    constexpr bool kShowOld40 = false;
    if (kShowOld40 && place().name == "tahoe" && mapHalfM_ > kMap40HalfM + 500.0) {
        const float t = float(simMs_ * 0.001);
        const ImVec2 a = toMap(-kMap40HalfM, -kMap40HalfM), b = toMap(kMap40HalfM, kMap40HalfM);
        dl->AddRectFilled(a, b, IM_COL32(40, 140, 255, 14));
        const float gap = std::max(3.0f, 3.0f * u);
        const float drift = std::fmod(t * 6.0f * u, gap);
        for (float y = a.y + drift; y < b.y; y += gap) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), IM_COL32(90, 180, 255, 26), u);
        {
            const float sy = a.y + std::fmod(t * 0.35f, 1.0f) * (b.y - a.y);
            dl->AddRectFilledMultiColor(ImVec2(a.x, std::max(a.y, sy - 6 * u)), ImVec2(b.x, sy), IM_COL32(90, 190, 255, 0),
                                        IM_COL32(90, 190, 255, 0), IM_COL32(110, 200, 255, 60), IM_COL32(110, 200, 255, 60));
        }
        const float vox = std::max(2.0f, std::round(2.0f * u));
        const float pitch = vox + std::max(1.0f, std::round(u));
        auto voxelEdge = [&](ImVec2 p0, ImVec2 p1, int seed) {
            const float len = std::sqrt((p1.x - p0.x) * (p1.x - p0.x) + (p1.y - p0.y) * (p1.y - p0.y));
            const int n = std::max(1, int(len / pitch));
            for (int k = 0; k <= n; ++k) {
                const float f = float(k) / float(n);
                const float x = std::round(p0.x + (p1.x - p0.x) * f), y = std::round(p0.y + (p1.y - p0.y) * f);
                const float fl = 0.70f + 0.30f * std::sin(t * 5.3f + float(k + seed) * 0.61f);
                dl->AddRectFilled(ImVec2(x - vox * 1.5f, y - vox * 1.5f), ImVec2(x + vox * 1.5f, y + vox * 1.5f),
                                  IM_COL32(60, 160, 255, int(40.0f * fl)));   // the glow
                dl->AddRectFilled(ImVec2(x - vox * 0.5f, y - vox * 0.5f), ImVec2(x + vox * 0.5f, y + vox * 0.5f),
                                  IM_COL32(120, 205, 255, int(235.0f * fl)));
            }
        };
        voxelEdge(a, ImVec2(b.x, a.y), 0);
        voxelEdge(ImVec2(b.x, a.y), b, 97);
        voxelEdge(b, ImVec2(a.x, b.y), 211);
        voxelEdge(ImVec2(a.x, b.y), a, 353);
        {
            const char *lab = "40 km";
            const float fs = std::max(10.0f, 11.0f * u);
            ImFont *f = ImGui::GetFont();
            const ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0.0f, lab);
            dl->AddText(f, fs, ImVec2(std::round(a.x + 3 * u), std::round(a.y - ts.y - 2 * u)), IM_COL32(130, 210, 255, 230), lab);
        }
    }

    // -- WHERE YOU ARE: an arrow the way you face, outlined (off the map: held on its edge)
    {
        const double gx = clip_.originX + double(pos_.x), gz = clip_.originZ + double(pos_.z);
        ImVec2 p = toMap(gx, gz);
        p.x = std::clamp(p.x, c.x - R + 6 * u, c.x + R - 6 * u), p.y = std::clamp(p.y, c.y - R + 6 * u, c.y + R - 6 * u);
        const Vec3 f = forward();
        float fx = f.x, fz = f.z;
        const float fl = std::sqrt(fx * fx + fz * fz);
        if (fl > 1e-4f) fx /= fl, fz /= fl;
        else fx = 0.0f, fz = -1.0f;
        const float s = 7.0f * u;
        auto rot = [&](float ang, float len) {
            const float ca = std::cos(ang), sa = std::sin(ang);
            return ImVec2(p.x + (fx * ca - fz * sa) * len, p.y + (fx * sa + fz * ca) * len);
        };
        // (A RED DOT, NOT AN ARROW -- user 2026-11-20: "on the minimap... make the player a red dot, not a white arrow": a dot
        //  with a thin dark ring so it reads on the snow and the sand too)
        (void)rot;
        dl->AddCircleFilled(p, s * 0.55f, IM_COL32(230, 40, 40, 255), 24);
        dl->AddCircle(p, s * 0.55f, IM_COL32(10, 14, 22, 220), 24, 1.2f * u);
    }
    // its edge, and north
    // (rounded as the map -- user 2026-11-19: "the minimap has sharp corners still": this edge was a square over it)
    // (...AND NOW NONE -- user 2026-11-19: "can you remove the outline on the minimap": the dark edge line is gone)
    {
        const float fs = std::max(10.0f, 12.0f * u);
        ImFont *f = ImGui::GetFont();
        const ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0.0f, "N");
        const ImVec2 at(std::round(c.x - ts.x * 0.5f), std::round(c.y - R + 3 * u));
        dl->AddRectFilled(ImVec2(at.x - 3 * u, at.y - 1 * u), ImVec2(at.x + ts.x + 3 * u, at.y + ts.y + 1 * u),
                          IM_COL32(10, 14, 22, 200), 3 * u);
        dl->AddText(f, fs, at, IM_COL32(235, 240, 248, 255), "N");
    }
}

// ---- THE COMPASS ABOVE THE COORDS (see ui/compass.h) ----------------------
bool gCompassInverted = false;

float compassLayout(float cx, float top, float U, float yaw, ImFont *face, std::vector<CompassQuad> *out) {
    out->clear();
    const float halfW = 210.0f * U, arc = 60.0f, tickB = top + 30.0f * U;
    const float lw = maxf(1.0f, 1.0f * U);
    auto wrap180c = [](float d) {
        while (d > 180.0f) d -= 360.0f;
        while (d < -180.0f) d += 360.0f;
        return d;
    };
    auto fade = [&](float off) {   // 1 in the middle, 0 at the ends
        const float e = clampf((std::fabs(off) / arc - 0.55f) / 0.45f, 0.0f, 1.0f);
        return 1.0f - e * e * (3.0f - 2.0f * e);
    };
    auto tick = [&](float x, float h, float a) {
        const float x0 = floorf(x - 0.5f * lw);
        out->push_back({x0, tickB - h, x0 + lw, tickB, 0, 0, 0, 0, a, true, false});
    };
    // a word's letters, CENTRED ON ITS INK (user 2026-11-22: "center the compass letters better on the tick")
    auto word = [&](const char *t, float x, float y, float size, float a, bool north) {
        if (!face) return;
        const float gk = size / maxf(1.0f, face->FontSize);
        float pen = 0.0f, ink0 = 1e9f, ink1 = -1e9f;
        for (const char *p = t; *p; ++p) {
            const ImFontGlyph *g = face->FindGlyph(ImWchar(*p));
            if (!g) continue;
            ink0 = std::min(ink0, pen + g->X0 * gk), ink1 = std::max(ink1, pen + g->X1 * gk);
            pen += g->AdvanceX * gk;
        }
        if (ink1 < ink0) return;
        const float ox = floorf(x - 0.5f * (ink0 + ink1) + 0.5f), oy = floorf(y);
        pen = 0.0f;
        for (const char *p = t; *p; ++p) {
            const ImFontGlyph *g = face->FindGlyph(ImWchar(*p));
            if (!g) continue;
            if (g->Visible)
                out->push_back({ox + pen + g->X0 * gk, oy + g->Y0 * gk, ox + pen + g->X1 * gk, oy + g->Y1 * gk, g->U0, g->V0,
                                g->U1, g->V1, a, false, north});
            pen += g->AdvanceX * gk;
        }
    };
    static const char *kPts[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    for (int b = 0; b < 360; b += 5) {
        const float off = wrap180c(float(b) - yaw);
        if (std::fabs(off) > arc) continue;
        const float x = cx + off / arc * halfW, a = fade(off);
        if (b % 45 == 0) {
            const int k = b / 45;
            const bool card = k % 2 == 0;
            word(kPts[k], x, card ? top : top + 5.0f * U, (card ? 22.0f : 15.0f) * U, (card ? 0.95f : 0.7f) * a, k == 0);
            tick(x, 5.0f * U, 0.8f * a);
        } else {
            tick(x, (b % 15 == 0 ? 6.0f : 3.0f) * U, (b % 15 == 0 ? 0.6f : 0.3f) * a);
        }
    }
    return tickB;
}

// THE INVERTING DRAW -- the crosshair's own blend (dst' = src * (1 - dst) + dst * (1 - src)), so every tick and letter is
// the inverse of what is under it, part way at its soft edges. One pass, cut to the strip; the font's atlas copied once
// from ImGui's own (Falcor's is private to its Gui), again whenever the atlas changes
bool drawCompassPass(Falcor::Device *device, Falcor::RenderContext *ctx, Falcor::Fbo *target, float yaw, float U,
                     ImFont *face, bool on) {
    gCompassInverted = false;
    if (!on || !device || !ctx || !target || !face) return false;
    static Falcor::ref<Falcor::FullScreenPass> pass;
    static Falcor::ref<Falcor::Texture> atlas;
    static Falcor::ref<Falcor::Sampler> samp;
    static const void *atlasPx = nullptr;
    static int atlasW = 0, atlasH = 0;
    static bool failed = false;
    if (failed) return false;
    ImFontAtlas *fa = ImGui::GetIO().Fonts;
    if (!fa || !fa->TexPixelsAlpha8 || fa->TexWidth <= 0 || fa->TexHeight <= 0) return false;
    if (!pass) {
        try {
            pass = Falcor::FullScreenPass::create(Falcor::ref<Falcor::Device>(device), "v1/shaders/Compass.ps.slang");
        } catch (...) {
            failed = true;
            std::printf("  compass  its pass would not build -- the compass is drawn by ImGui instead%c", 10);
            return false;
        }
        Falcor::BlendState::Desc bd;
        bd.setRtBlend(0, true).setRtParams(0, Falcor::BlendState::BlendOp::Add, Falcor::BlendState::BlendOp::Add,
                                           Falcor::BlendState::BlendFunc::OneMinusDstColor,
                                           Falcor::BlendState::BlendFunc::OneMinusSrcColor,
                                           Falcor::BlendState::BlendFunc::Zero, Falcor::BlendState::BlendFunc::One);
        pass->getState()->setBlendState(Falcor::BlendState::create(bd));
        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Point);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Clamp, Falcor::TextureAddressingMode::Clamp,
                             Falcor::TextureAddressingMode::Clamp);
        samp = device->createSampler(sd);
    }
    if (!atlas || atlasPx != fa->TexPixelsAlpha8 || atlasW != fa->TexWidth || atlasH != fa->TexHeight) {
        atlas = device->createTexture2D(uint32_t(fa->TexWidth), uint32_t(fa->TexHeight), Falcor::ResourceFormat::R8Unorm, 1, 1,
                                        fa->TexPixelsAlpha8);
        atlasPx = fa->TexPixelsAlpha8, atlasW = fa->TexWidth, atlasH = fa->TexHeight;
    }
    const float w = float(target->getWidth()), h = float(target->getHeight());
    static std::vector<CompassQuad> qs;
    compassLayout(w * 0.5f, 12.0f, U, yaw, face, &qs);
    constexpr int kMax = 64;   // (Compass.ps.slang's gRect[]: 25 ticks and ~8 letters at most)
    auto var = pass->getRootVar();
    int n = 0;
    float bx0 = w, by0 = h, bx1 = 0.0f, by1 = 0.0f;
    for (const CompassQuad &q : qs) {
        if (q.north || n >= kMax) continue;
        var["gCompassCB"]["gRect"][n] = Falcor::float4(q.x0, q.y0, q.x1, q.y1);
        var["gCompassCB"]["gUv"][n] = Falcor::float4(q.u0, q.v0, q.u1, q.v1);
        var["gCompassCB"]["gInfo"][n] = Falcor::float4(q.a, q.solid ? 1.0f : 0.0f, 0.0f, 0.0f);
        bx0 = minf(bx0, q.x0), by0 = minf(by0, q.y0), bx1 = maxf(bx1, q.x1), by1 = maxf(by1, q.y1);
        ++n;
    }
    if (n == 0) {
        gCompassInverted = true;   // (nothing but the N in view -- ImGui draws it)
        return true;
    }
    var["gCompassCB"]["gCount"] = uint32_t(n);
    var["gAtlas"] = atlas;
    var["gSamp"] = samp;
    bx0 = maxf(0.0f, floorf(bx0) - 1.0f), by0 = maxf(0.0f, floorf(by0) - 1.0f);
    bx1 = minf(w, ceilf(bx1) + 1.0f), by1 = minf(h, ceilf(by1) + 1.0f);
    if (bx1 <= bx0 || by1 <= by0) return false;
    auto st = pass->getState();
    st->setFbo(Falcor::ref<Falcor::Fbo>(target), false);
    st->setViewport(0, Falcor::GraphicsState::Viewport(bx0, by0, bx1 - bx0, by1 - by0, 0.0f, 1.0f), true);
    pass->execute(ctx, Falcor::ref<Falcor::Fbo>(target), /*autoSetVpSc=*/false);
    gCompassInverted = true;
    static bool said = false;
    if (!said) {
        said = true;
        std::printf("  compass  inverting pass on: %d quads, atlas %dx%d%c", n, atlasW, atlasH, 10);
    }
    return true;
}

}  // namespace v2
