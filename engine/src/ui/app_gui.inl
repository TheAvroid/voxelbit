// app_gui.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: onGuiRender: every ImGui panel
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // The readout, and the settings menu on Y.
    //
    // Every knob here is also a launch flag, and that is deliberate: the flags
    // were unusable as a way to FIND a setting, because choosing between them
    // meant knowing the answer already. Quitting, editing a command line and
    // reloading a scene of tens of millions of triangles to try one number is
    // not a way to learn what the number does. In here the change lands on the
    // next frame and the frame rate two lines above it reacts, so the trade is
    // visible while you make it.
    //
    // Rows that would need the world rebuilt -- the seed, the ring radius, the
    // densities -- are deliberately absent. A menu that silently does nothing
    // is worse than one that does not offer the control.
    // -----------------------------------------------------------------------
    // =======================================================================
    // A SETTINGS CATEGORY, IN ITS OWN BOX.
    // =======================================================================
    //
    // (user 2026-09-20: "I want you to also give each category in the settings
    //  its own box. so there should be 3 boxes that make up the settings. can
    //  you use clean ui practices" -- with a card-based dashboard for
    //  reference.)
    //
    // THE THREE WERE TABS, AND A TAB HIDES TWO THIRDS OF ITSELF. That is the
    // right trade when the categories compete for one screen and the wrong one
    // here: this panel already scrolls, so the tabs bought nothing and cost the
    // player a click to find out whether a setting even exists. Three cards
    // down the panel show all of it and read as three things rather than one
    // long list.
    //
    // STACKED, NOT IN A ROW. The reference is a dashboard of small tiles; these
    // hold sliders with labels beside them, and three columns of those at this
    // width would wrap every row. Full-width cards are the same idea applied to
    // the content that is actually here.
    //
    // WHAT MAKES IT A CARD: a rounded fill a shade off the panel, a one-pixel
    // edge in the wood's green, a title in the same green, and air inside it.
    // Nothing else -- no shadow (ImGui has none to give that is not a second
    // draw) and no second background behind the widgets.
    static constexpr float kCardPadX = 12.0f, kCardPadY = 10.0f;
    // THE GAP BETWEEN COLUMNS, IN CHARACTERS RATHER THAN PIXELS. A raw 14 px
    // is what this was, and on a 3820-wide capture it came to four tenths of
    // one percent of the panel -- so the three fills sat flush against each
    // other and read as ONE box again, which is the thing the whole layout
    // exists to avoid. Measured against the font, it holds at any size.
    static constexpr float kCardGapCh = 4.0f;
    float cardGap_ = 14.0f;
    // HOW MANY BOXES THE SETTINGS ARE. Four since 2026-09-22 -- controls,
    // visuals, general and sound -- and it is written once because the three
    // arrays below and the placement loop all have to agree about it. They
    // disagreed for a while when there were three and it was spelled out in
    // five places.
    // FIVE SINCE 2026-10-07: the keybinds left controls for a box of their own
    // (user: "seperate the keybinds from the controls menu"), index 4, stacked
    // under controls in the left column.
    static constexpr int kCards = 5;
    // Each box's height as it was LAST frame -- see the placement block.
    float cardH_[kCards] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    // ...AND HOW WIDE, for the same reason and read the same way.
    //
    // (user 2026-09-22: "bring the right side of the ui boxes over to the left
    //  more. have it hug the text just as much as the left side hugs the text".)
    //
    // THE WIDTH USED TO BE PINNED and that is what left the slack. colW is
    // `sliderW + 26 characters + 32`, and twenty-six characters is a guess at
    // the longest label in the panel -- the real longest is "time of day",
    // eleven. Everything past it was empty box. The constraint is a CEILING now
    // rather than a fixed size, so AlwaysAutoResize fits each card to its own
    // widest row and the placement reads the result back here.
    float cardW_[kCards] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float cardHWas_[kCards] = {-1.0f, -1.0f, -1.0f, -1.0f, -1.0f};   // ...and the frame before
    // THE SCREEN THE PLACEMENT WAS WORKED OUT FOR. A latched placement is four
    // absolute positions derived from these two numbers, so they are part of
    // it -- see the re-place test in the panel.
    float menuFbW_ = -1.0f, menuFbH_ = -1.0f;
    // Where each box's top edge was, and how tall the heading is -- the two
    // things that let the word sit on the boxes. See the header placement.
    float cardY_[kCards] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float headH_ = 0.0f;

    // -- A LINE THAT READS WITH NOTHING BEHIND IT ---------------------
    //
    // The three cards carry their own fill, so everything inside them is
    // legible. The READOUT above them is not in a card -- it is the price the
    // rows below are a trade against, not a category -- and with the panel's
    // own box gone it sits directly on a sunlit wood, where grey-on-green at
    // this size is unreadable.
    //
    // AN OUTLINE RATHER THAN A FOURTH BOX. The ask was three boxes; boxing
    // the header to make it readable would answer a legibility problem with
    // the one layout the ask rules out.
    //
    // A DROP SHADOW WAS TRIED FIRST AND WAS NOT ENOUGH -- captured and looked
    // at. A shadow only helps where the text is lighter than what is behind
    // it, and this panel opens over a sunlit wood: dim grey on light green
    // stays invisible whatever is drawn under it at ONE offset. An outline
    // works in every direction at once, which is why any HUD that has to
    // survive an arbitrary background uses one.
    //
    // DRAWN BEFORE THE TEXT, because the window draw list paints in order and
    // the outline has to be under it. TextUnformatted is what advances the
    // layout, so none of this costs space.
    void shadowLine(const char *t, const ImVec4 &col);

    // -- THREE COLUMNS, NOT THREE ROWS --------------------------------
    //
    // (user 2026-09-20: "take the boxes out of the same scroll line. I dont
    //  want to scroll. Have them be next to eachother like on v1.")
    //
    // STACKED WAS THE WRONG CALL and the reason it was made is worth keeping:
    // the reference was a dashboard of small tiles, these cards hold sliders
    // with labels beside them, and three of THOSE at the panel's old width
    // would wrap every row. The answer was not to stack them -- it was to
    // make the panel three columns WIDE. Stacking bought a narrow panel and
    // paid for it in the one currency a settings screen cannot spend: you had
    // to scroll to find out whether a setting existed.
    //
    // `width` IS THE COLUMN and the caller owns it, because only the caller
    // knows how many columns there are and what the troughs had to give up to
    // fit them.
    // -- EACH BOX IS ITS OWN WINDOW NOW -------------------------------
    //
    // (user 2026-09-20: "have the ui boxes seperate from each other still.
    //  they drag together which is wrong.")
    //
    // THREE CARDS IN ONE WINDOW CAN ONLY EVER DRAG AS ONE. Everything the
    // last two rounds built -- the channel-split fills, the per-column clip
    // rect, the arithmetic that placed each column, the card-width rule --
    // existed to make three boxes out of one window, and all of it is gone.
    // A window is already a box that drags, remembers where it was put, and
    // clips its own contents; three of them are three boxes by construction
    // and the work is in deleting rather than adding.
    //
    // THE TITLE BAR IS THE CARD'S LABEL. It is also the handle, which is the
    // reason this reads right: a box you can pick up should say where to pick
    // it up, and a heading that is also a grip is the oldest answer there is.
    //
    // AUTO-SIZED, so nothing scrolls -- the other half of the same ask. A
    // window that fits its rows has no scrollbar to find and no content
    // hidden under the fold.
    // -- NO ARROW, WHICH MEANS DRIVING Begin OURSELVES -----------------
    //
    // (user 2026-09-20: "remove the arrows from the top of the settings
    //  boxes.")
    //
    // THE ARROW IS ImGui's COLLAPSE TOGGLE and the only way to be rid of it
    // is ImGuiWindowFlags_NoCollapse -- which Falcor's Gui::WindowFlags has
    // no member for and its pushWindow therefore cannot pass. There are four
    // flags in that translation and NoCollapse is not one of them.
    //
    // SO THE WINDOW IS OURS AND THE WIDGETS ARE STILL FALCOR'S. Gui::Widgets
    // has a protected default constructor and one member, `mpGui`, and every
    // widget method is `return mpGui ? mpGui->mpWrapper->add...` -- it needs
    // the Gui and nothing about the window. A two-line subclass that fills in
    // that pointer lets Begin be called with any flags we like while every
    // row below goes on being w.slider().
    //
    // IT ALSO DROPS Falcor's OWN PushFont. pushWindow pushes mpActiveFont
    // immediately after Begin, which is what made the pixel face need pushing
    // twice; driving Begin ourselves means the face we push is the face that
    // draws, once.
    struct cardWidgets : Gui::Widgets {
        explicit cardWidgets(Gui *g) { mpGui = g; }
    };

    // NoTitleBar IS NEW AND IT IS WHAT LETS THE NAME BE GOLD -- see cardHead.
    // ImGui draws a title bar in ONE flat colour and offers no way to reach the
    // glyphs it emitted, so a gradient on the card's name is only possible if
    // the name is a widget. Dragging survives: ImGui moves a window from
    // anywhere in its body unless io.ConfigWindowsMoveFromTitleBarOnly is set,
    // and nothing in this engine or in Falcor sets it.
    // THE BUY PANEL over the running world while the game is not yet paid for -- true when it drew (and nothing else
    // should); see LicenseUnlock in platform/license.h
    bool drawBuyPanel(Gui *pGui, float fbW, float fbH);
    // [M] IN ui.bat ONLY (V2_SERVER_KEY): the server dashboard -- see drawServerPanel; state gSrvPanelOpen (app_capture.cpp)
    void drawServerPanel(Gui *pGui, float fbW, float fbH);
    void setServerPanelOpen(bool on);

    static ImGuiWindowFlags cardWinFlags() {
        return ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
               ImGuiWindowFlags_NoTitleBar;
    }

    // -----------------------------------------------------------------------
    // SHADE EVERYTHING DRAWN SINCE v0 WITH THE PANEL'S GOLD.
    //
    // (user 2026-09-22: "a gold gradient ... lighter color on top".)
    //
    // A GRADIENT IS A SHADE OF THE VERTICES, which is the same trick the slider
    // handle already uses -- ImDrawList has AddRectFilledMultiColor and nothing
    // of the kind for a rounded rect, a circle, a stroke or a glyph. Emitting
    // the shape in any colour and then interpolating what came out covers all
    // four, which is why every gold thing in the panel can share one call.
    //
    // PER ELEMENT, NOT PER PANEL. y0/y1 are the band being shaded, so a slider
    // fill gets the whole ramp across its own height and so does a card's
    // outline across its own. One ramp over the whole panel would leave the
    // bottom card flat dark and the top one flat light, which is a tint, not a
    // gradient.
    //
    // THE AXIS IS VERTICAL, so x is zero in both points: ShadeVerts projects
    // each vertex onto p1 - p0, and only the y term may contribute.
    // -----------------------------------------------------------------------
    static void goldGradient(ImDrawList *dl, int v0, float y0, float y1) {
        if (dl->VtxBuffer.Size <= v0 || !(y1 > y0)) return;
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(
            dl, v0, dl->VtxBuffer.Size, ImVec2(0.0f, y0), ImVec2(0.0f, y1),
            ImGui::GetColorU32(ui::kGoldTop()), ImGui::GetColorU32(ui::kGoldBot()));
    }

    // The card's name, as a widget -- see cardWinFlags for why it is not a
    // title bar any more.
    void cardHead(const char *title) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const int v0 = dl->VtxBuffer.Size;
        ImGui::TextUnformatted(title);
        goldGradient(dl, v0, at.y, at.y + ImGui::GetTextLineHeight());
    }

    // ...AND ITS OUTLINE, DRAWN LAST so it lies over the rows rather than under
    // them, which is what an edge has to do at four pixels.
    //
    // INSET BY HALF THE STROKE. AddRect centres a stroke on its path and a
    // window's draw list is clipped to the window, so an edge drawn exactly on
    // the rectangle loses its outer half and reads two pixels thin.
    //
    // THE SIZE IS LAST FRAME'S, which is what an AlwaysAutoResize window can
    // offer and is the same lag the card placement already lives with: the
    // boxes settle in two or three frames and then never move again.
    void cardEdge();
    // HOW THICK THAT EDGE IS. It was WindowBorderSize and is drawn by hand now,
    // so the number moved here with the drawing.
    static constexpr float kCardEdgePx = 4.0f;

    // The fill, the edge and the title strip -- pushed around the three and
    // popped after them, because styleV2 is shared with the water panel, the
    // stack and the HUD, which are each one box and want the panel colour.
    struct cardSkin {
        cardSkin() {
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::kCard());
            ImGui::PushStyleColor(ImGuiCol_TitleBg, ui::kCard());
            ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ui::kCard());
            ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, ui::kCard());
            ImGui::PushStyleColor(ImGuiCol_Border, ui::kCardEdge());
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kGreen());
            // -- THE TITLE STARTS WHERE THE ROWS DO --------------------------
            //
            // (user 2026-09-22: "can you align the title of each of the
            //  settings boxes to the rest of the text. it needs to be nudged to
            //  the right a little bit".)
            //
            // TWO DIFFERENT PADDINGS WERE DOING IT, and neither is wrong on its
            // own. ImGui insets a window's CONTENT by WindowPadding.x -- 16
            // here, set in styleV2 -- and insets the TITLE BAR's text by
            // FramePadding.x, which is a different number and a smaller one.
            // So every card's name sat a few pixels left of the first letter of
            // every row under it, which is exactly the report.
            //
            // MATCHED RATHER THAN NUDGED. A hand-picked offset is a number that
            // stops being right the moment either padding moves; reading the
            // one the content uses means they cannot disagree again.
            //
            // ONLY THE x. FramePadding.y is what decides GetFrameHeight, which
            // is the row height, which is the slider handle's diameter -- see
            // hoverSlider. Touching it would resize every control in the panel.
            //
            // WHAT ELSE READS FramePadding.x here: the dropdown's inner text
            // inset, and a button's. Both move by the same few pixels and both
            // are inside a box whose content now starts in one place.
            {
                const ImGuiStyle &st = ImGui::GetStyle();
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                                    ImVec2(st.WindowPadding.x, st.FramePadding.y));
            }
            // -- FOUR PIXELS NOW (user 2026-09-22: "make the settings gold
            //    outline 2x thicker", then "double the gold outline thickness
            //    again around the ui boxes"). One, then two, now four.
            //
            //    IT IS A WINDOW BORDER AND NOTHING ELSE DRAWS IT, so the
            //    thickness is one number: ImGui passes WindowBorderSize
            //    straight to AddRect as the stroke width. No padding moves
            //    with it -- the border is drawn INSIDE the window rect, so a
            //    fatter edge eats a pixel of the fill rather than growing the
            //    box or shifting anything under it.
            //
            //    STILL SCOPED TO THE CARDS. styleV2 is shared with the water
            //    panel, the stack and the HUD; this struct is pushed around
            //    the settings boxes only, which is what "the settings gold
            //    outline" names.
            // ZERO, BECAUSE THE EDGE IS DRAWN BY HAND NOW -- see cardEdge.
            // ImGui strokes a border in one flat colour; the gradient needs the
            // vertices, so the stroke has to be ours. The push stays so the
            // pop count in the destructor is unchanged.
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        }
        ~cardSkin() {
            ImGui::PopStyleVar(2);   // FramePadding, WindowBorderSize
            ImGui::PopStyleColor(6);
        }
    };

    // A RULE ACROSS THE CARD -- which is a plain separator again, now that
    // the card IS a window. It was drawn by hand against a column's own x for
    // two rounds because ImGui sizes a separator from the WINDOW, and the
    // window was all three columns. One box per window makes the library's
    // answer the right one.
    // -- THE HANDLE THE CURSOR IS ON GROWS ----------------------------
    //
    // (user 2026-09-20: "the circle expands when the cursor hovers.")
    //
    // IMGUI HAS NO PER-WIDGET GRAB SIZE and no hover state until AFTER the
    // widget has been drawn, which is one frame too late to size it. So the
    // answer is the same one the equal-height cards used: remember which one
    // was hovered LAST frame and draw that one bigger. A frame of lag on a
    // mouse-over is below noticing -- the cursor is still travelling -- and
    // the alternative is drawing every slider twice.
    //
    // ONE INDEX, NOT A SET, because exactly one widget can be hovered. The
    // counter is reset at the top of the panel, so a row's identity is its
    // POSITION in the draw order -- which is stable as long as the panel does
    // not reorder itself mid-frame, and it does not.
    //
    // A TEMPLATE because Gui::Window::slider is one, over the value type and
    // over five optional arguments. Forwarding is the only way to wrap it
    // without writing the overload set out again.
    // -- ...AND IT GROWS AS A CIRCLE, WHICH GrabMinSize CANNOT DO ------
    //
    // (user 2026-09-20: "make it expand outwards making a bigger circle, not
    //  an oval as it is currently.")
    //
    // GrabMinSize IS THE GRAB'S WIDTH AND ITS HEIGHT IS THE ROW'S. That is
    // the whole of the bug: the handle is a circle only while the two happen
    // to be equal, and growing the one ImGui exposes stretches it sideways
    // into exactly the oval that was reported. The height comes from
    // FramePadding, and pushing THAT for one row makes the row taller and
    // shunts every row under it down as the cursor passes -- a worse artefact
    // than the one being fixed.
    //
    // SO THE BIG ONE IS DRAWN, not styled. The grab keeps its circle at all
    // times and a larger filled circle goes over it at the same centre, which
    // is a true circle at any radius and moves no layout at all.
    //
    // THE CENTRE IS COMPUTED FROM THE CURSOR, NOT FROM GetItemRect. Falcor
    // draws the trough and then the label beside it, so the last item after
    // the call is the TEXT -- asking the item rect gives the label's box and
    // puts the circle in the wrong place entirely. The cursor before the call
    // plus CalcItemWidth is the trough, whatever is drawn afterwards.
    //
    // `label, value, lo, hi` ARE NAMED rather than swallowed by the pack,
    // because the fraction along the trough is the one thing a wrapper cannot
    // get any other way. Everything past them still forwards.
    template <typename T, typename... R>
    bool hoverSlider(Gui::Widgets &w, const char *label, T &v, T lo, T hi, R &&...r) {
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float tw = ImGui::CalcItemWidth();
        const float th = ImGui::GetFrameHeight();
        // -- A PERFECT CIRCLE AT REST (user 2026-09-21: "make the slider
        //    circles perfect circles").
        //
        //    THE RESTING GRAB WAS NOT A CIRCLE AND NOT EVEN AN OVAL -- it was
        //    a RECTANGLE. GrabRounding defaults to 0 and nothing here ever set
        //    it, so what ImGui drew was a 12 px bar as tall as the row. Only
        //    the hovered handle was round, because that one is drawn by hand a
        //    few lines down; the other dozen rows in the panel were oblongs.
        //
        //    TWO VARS, AND BOTH ARE NEEDED. Rounding alone on a 12 x 20 grab
        //    gives a vertical stadium, not a circle -- the shape has to be
        //    SQUARE first. So GrabMinSize is pinned to the row height and the
        //    rounding to half of it, which is a circle by construction at any
        //    font scale.
        //
        //    PUSHED HERE RATHER THAN IN cardSkin: the row height is only known
        //    once the window's font scale has been applied, and cardSkin runs
        //    before Begin. GetFrameHeight() at this point is the real one.
        //
        //    -- AND IT STILL WAS NOT ONE (user 2026-09-22: "also make the
        //       circle slider handles perfect circles, they dont look like
        //       perfect circles").
        //
        //       THE GRAB IS NOT AS TALL AS THE ROW. That is the miss above,
        //       and it is four pixels: SliderBehaviorT insets the handle by a
        //       hardcoded `grab_padding = 2.0f` at the top AND the bottom of
        //       the frame (imgui_widgets.cpp:2770, 2920), so a grab in a row
        //       `th` high is only `th - 4` tall however wide GrabMinSize makes
        //       it. Pinning the width to `th` therefore made it four pixels
        //       WIDER than it was tall -- and AddRectFilled clamps a rounding
        //       that big to half the SHORT side, which turns the shape into a
        //       horizontal stadium: two semicircles with a four-pixel straight
        //       run welded between them. At the 20-odd pixel row this panel
        //       uses that is a fifth of the handle, and it reads as exactly
        //       what was reported -- a circle that is slightly not one.
        //
        //       kGrabPad IS ImGui's CONSTANT, WRITTEN DOWN. It is not exposed
        //       through ImGuiStyle, so the only alternatives were to guess the
        //       height or to patch the library; naming it here keeps the one
        //       number in one place and says where it came from.
        const float gd = maxf(1.0f, th - kGrabPad * 2.0f);
        // =====================================================================
        // THE TROUGH, THE FILL AND THE HANDLE ARE ALL DRAWN HERE NOW.
        // =====================================================================
        //
        // (user 2026-09-22: "keep the circle sliders the same, but make the
        //  slider bars 25% thinner from top to bottom. then, to the left of the
        //  slider have the gold color fill in the bar. then make the circle
        //  slider handle white instead of gold. then put a white/light grey
        //  gradient on the circle handle from top to bottom. white at the top,
        //  grey at the bottom.")
        //
        // NOT ONE OF THE FOUR IS A STYLE COLOUR. ImGui gives a slider one fill
        // for the whole trough, one for the grab, and no notion of a filled
        // PORTION at all -- so a bar that is gold up to the handle and grey
        // past it cannot be asked for, and neither can a handle with two
        // colours in it. The widget still runs, and still owns the hit test,
        // the drag, the keyboard and the value text; what it draws is turned
        // off and replaced.
        //
        // WHY THE BAR COULD NOT SIMPLY BE MADE SHORTER. Its height is
        // GetFrameHeight, which is the ROW height -- the same number that sets
        // the handle's diameter and the spacing of every row under it. Thinning
        // it through FramePadding would shrink the circles and close up the
        // panel. Drawn by hand the bar is any height we like and the layout
        // does not move at all.
        //
        // A SPLITTER, BECAUSE ORDER MATTERS AND WE ARE ON THE WRONG SIDE OF IT.
        // ImGui draws the frame, then the grab, then the VALUE TEXT over both.
        // Anything drawn after the call lands on top of that number. Channel 0
        // is under everything the widget emitted, so the bar and the handle sit
        // beneath the text exactly where ImGui's own grab used to.
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImDrawListSplitter sp;
        sp.Split(dl, 2);
        sp.SetCurrentChannel(dl, 1);
        ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, gd);
        ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, gd * 0.5f);
        // Transparent, not removed: the widget still lays the rects out and
        // still reports hover and drag off them. See ImGuiCol_FrameBg read back
        // below, which is why these are popped before anything is drawn.
        const ImVec4 clear(0.0f, 0.0f, 0.0f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, clear);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, clear);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, clear);
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, clear);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, clear);
        const bool changed = w.slider(label, v, lo, hi, std::forward<R>(r)...);
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(2);

        sp.SetCurrentChannel(dl, 0);
        {
            // -- 1. THE BAR, A QUARTER THINNER --------------------------
            //
            //    kTroughFrac of the row rather than all of it. Centred on the
            //    row, so the rows do not move and the handle -- which is still
            //    the full gd across -- now stands proud of the bar rather than
            //    filling it. That overhang is the look: a knob ON a track.
            const float bh = maxf(2.0f, floorf(th * kTroughFrac));
            const float by = floorf(p0.y + (th - bh) * 0.5f);
            const float span = maxf(1e-6f, float(hi) - float(lo));
            const float f = clampf((float(v) - float(lo)) / span, 0.0f, 1.0f);
            // THE HANDLE'S CENTRE, and the travel is inset by kGrabPad at both
            // ends -- slider_usable_pos_min/max are bb.Min.x + pad + gd/2 and
            // bb.Max.x - pad - gd/2. The bar is drawn across the FULL width,
            // because a track that stops where the handle stops reads as a
            // track that is too short.
            const ImVec2 c(p0.x + kGrabPad + gd * 0.5f +
                               f * maxf(0.0f, tw - kGrabPad * 2.0f - gd),
                           p0.y + th * 0.5f);
            dl->AddRectFilled(ImVec2(p0.x, by), ImVec2(p0.x + tw, by + bh),
                              ImGui::GetColorU32(ImGuiCol_FrameBg), bh * 0.5f);
            // -- 2. ...AND GOLD UP TO THE HANDLE ------------------------
            //
            //    HOW FAR ALONG YOU ARE, which is the one thing the number
            //    beside a slider tells you and the bar never did. Clipped to
            //    the handle's centre rather than its left edge: the fill is
            //    read against the middle of the knob, and stopping it at the
            //    edge leaves a grey gap under a handle sitting at the top of
            //    its travel.
            //
            //    THE SAME ROUNDING AS THE BAR. At f near 0 the rounded left cap
            //    is the whole of the fill, which is what a pill-shaped track
            //    wants; AddRectFilled clamps the radius to half the short side,
            //    so a sliver never renders as a lozenge wider than itself.
            //    AND IT IS A GRADIENT, lighter at the top -- see goldGradient.
            //    Shaded rather than drawn with AddRectFilledMultiColor, because
            //    that one cannot round its corners and this bar is a pill.
            if (c.x > p0.x + 1.0f) {
                const int gv = dl->VtxBuffer.Size;
                dl->AddRectFilled(ImVec2(p0.x, by), ImVec2(c.x, by + bh),
                                  IM_COL32_WHITE, bh * 0.5f);
                goldGradient(dl, gv, by, by + bh);
            }
            // -- 3. THE HANDLE, WHITE AND LIT FROM ABOVE ----------------
            //
            //    `sliderGrow_` is 0..1 and eased in onGuiRender; SMOOTHSTEPPED
            //    here rather than there because the curve belongs to the look
            //    and the easing belongs to the clock. A linear ramp on a radius
            //    reads as a pop at both ends -- the eye sees the first and last
            //    frames of it, and those are exactly where a linear ramp has
            //    its corners. Unchanged: the growth was asked for and kept.
            const float e = (sliderN_ == sliderShown_)
                                ? sliderGrow_ * sliderGrow_ * (3.0f - 2.0f * sliderGrow_)
                                : 0.0f;
            const float rad = gd * 0.5f * (1.0f + (kGrabGrow - 1.0f) * e);
            // A GRADIENT IS A SHADE OF THE VERTICES, NOT A PRIMITIVE. ImDrawList
            // has AddRectFilledMultiColor and nothing of the kind for a circle,
            // so the circle is emitted flat white and its vertex colours are
            // then interpolated down its own bounding height. That is what
            // imgui_internal's ShadeVertsLinearColorGradientKeepAlpha is for,
            // and it is why this file includes that header.
            //
            // 0 SEGMENTS = LET ImGui TESSELLATE FOR THE RADIUS. It was 24, which
            // is enough for a small knob and visibly faceted once the hover has
            // grown it by half again.
            const int v0 = dl->VtxBuffer.Size;
            dl->AddCircleFilled(c, rad, IM_COL32_WHITE, 0);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(
                dl, v0, dl->VtxBuffer.Size, ImVec2(c.x, c.y - rad), ImVec2(c.x, c.y + rad),
                kGrabTop, kGrabBottom);
        }
        sp.Merge(dl);
        if (ImGui::IsItemHovered()) sliderHotNext_ = sliderN_;
        ++sliderN_;
        return changed;
    }
    // A QUARTER THINNER THAN THE ROW (user 2026-09-22). The row height is
    // GetFrameHeight and is load-bearing -- it sets the handle's diameter and
    // the spacing of the rows -- so the bar is a FRACTION of it that only the
    // drawing reads.
    static constexpr float kTroughFrac = 0.75f;
    // THE HANDLE'S TWO ENDS. White at the top, a light grey at the bottom: it
    // reads as a round thing lit from above, which is the only reason a flat
    // circle needs a gradient at all. The bottom is deliberately light -- a
    // dark foot would read as a shadow UNDER the knob rather than shading ON
    // it, and the panel already has a drop shadow language it is not part of.
    static constexpr ImU32 kGrabTop = IM_COL32(255, 255, 255, 255);
    static constexpr ImU32 kGrabBottom = IM_COL32(176, 180, 188, 255);
    static constexpr float kGrabGrow = 1.45f;
    // ImGui's own `grab_padding`, which is a local in SliderBehaviorT marked
    // "FIXME: Should be part of style." and is not readable from ImGuiStyle.
    // It is what makes a slider grab shorter than the row it sits in; see
    // hoverSlider, which is the only thing that needs to know.
    static constexpr float kGrabPad = 2.0f;
    // HOW LONG THE GROWTH TAKES. Short enough to feel like a response to the
    // cursor rather than an animation playing at you; long enough that the
    // eye reads it as a move rather than a cut.
    static constexpr float kGrabGrowSec = 0.11f;
    int sliderN_ = 0;         // this frame's running index
    int sliderHot_ = -1;      // which one the cursor was on LAST frame
    int sliderHotNext_ = -1;  // ...and which it is on now
    // WHICH ROW THE BIG CIRCLE IS ON, AND HOW FAR OUT IT IS (0..1).
    //
    // `sliderShown_` is NOT the same as `sliderHot_`, and that is the whole of
    // the handoff: moving the cursor straight from one slider to the next has
    // to shrink the first before it grows the second, or the circle teleports
    // -- which is the instant jump this replaced, just moved sideways.
    int sliderShown_ = -1;
    float sliderGrow_ = 0.0f;

    void cardRule() {
        ImGui::PushStyleColor(ImGuiCol_Separator, ui::kGreenDim(0.35f));
        ImGui::Separator();
        ImGui::PopStyleColor();
    }


    void onGuiRender(Gui *pGui) override;

    #include "platform/app_input.inl"
