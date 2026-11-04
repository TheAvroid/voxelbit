#pragma once
// ---------------------------------------------------------------------------
// THE ASSET EDITOR'S TOOLS, PORTED FROM v1.
//
// The deck itself is older than this file -- World::buildStage makes the white
// floor and app.h's [I] is the door -- and what stood on it was a cardinal that
// you could look at and nothing else. That is a VIEWER. v1's asset editor is a
// tool, and the difference is that you HANDLE the thing on the stage and the
// output is a block of code:
//
//   ui/input.js:   "asset editor: , / . scrub frames, E move the frame,
//                   R rotate it, <- / -> reorder"
//   ui/input.js:   "left-click the stamped cardinal to SELECT it (pause) /
//                   click again to resume"
//   ...and one button whose tooltip is the whole design:
//                  "copy the per-frame offsets so you can paste them back to
//                   be baked into the code"
//
// THE SUBJECT IS THE PORCUPINE (user 2026-09-14: "put the porcupine on the
// asset editor in the middle and remove the bunny from it"). It was the bunny
// from 2026-09-13 until then, and v1's editor stages two subjects in two lanes
// with [b] to swap which the tools operate on. The list is kEditSubjects
// below, which is one row now, and [B] steps round it.
//
// WHAT THE TOOLS EDIT IS A BunnyBake, NOT THE .vox FILES. See the long note
// over that struct in bunnies.h for why alignment cannot live in the art. This
// class holds a WORKING COPY of the compiled-in table, draws the strip through
// it, and hands the result back as C++ you paste over the rows in bunnies.h.
// Nothing here writes a file and nothing here changes what the animals in the
// wood are doing until you paste.
//
// THE NAME `BunnyBake` OUTLIVED THE BUNNY and is worth not being confused by:
// the struct, poseOf, and the whole strip/slot/src machinery never knew what
// animal they were holding -- bunnies.h says so itself, over poseOf, in a note
// written when the SKUNK was the second thing to need it. A porcupine on the
// deck is that generality being used, not a rabbit in disguise.
//
// AND IT DRAWS THROUGH Bunnies::pose. That is the one rule that makes the tool
// worth trusting: the deck and the wood run the same arithmetic over the same
// table, so a bake that looks right here cannot look different out there.
// ---------------------------------------------------------------------------
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifdef _WIN32
#include <windows.h>
#endif

#include "Utils/UI/InputTypes.h"

#include "world/world.h"
#include "ai/bunnies.h"
#include "render/camera.h"

namespace v2 {

// Falcor's, so the key names below read the way app.h's do. A redefinition
// of the same alias in the same namespace is legal, which is what lets app.h
// keep its own copy of this line.
namespace Input = Falcor::Input;

// The strip plays at the rate everything else in this engine does; the editor
// only ever pauses it, never speeds it up. A scrub tool whose PLAY speed is
// also a setting is a tool that can show you a timing the game will not.
inline constexpr float kEditFps = 12.0f;

// ---------------------------------------------------------------------------
// THE GIZMOS -- v1'S, AS REAL VOXELS.
//
// "you left click the object to select it. then arrows pop up to move the
// object. press r to bring up the rotation arrows." That is v1's asset editor
// exactly, and its shapes are worth copying rather than inventing:
//
//   THREE STUBBY ARROWS off the model's + faces, one per axis, in the colours
//   every 3D tool uses -- X red, Y green, Z blue. A one-voxel shaft with a
//   DIAMOND pyramidal head over its last three voxels, widest at the head's
//   base and a single voxel at the tip.
//
//   TWO RINGS for rotation: a FLAT one round the waist (yaw, amber) and an
//   UPRIGHT one (pitch, violet). A ring rather than an arrow because the thing
//   you are dragging is an angle, and the shape says which angle.
//
// THEY ARE GEOMETRY, NOT AN OVERLAY, and that is the one decision worth
// defending. v1 stamps them into its voxel grid, so they are lit, shadowed and
// occluded like everything else -- you can tell an arrow is BEHIND the rabbit
// because the rabbit is in front of it. An ImGui overlay would have been far
// less code and would have floated on the glass with no depth at all, which in
// a tool whose entire job is judging where things are in space is the wrong
// trade. v2 says the same thing about the pause room's labels: "a place the
// player is standing in, and text pasted on the glass is not in it".
//
// v1'S NUMBERS, IN VOXELS. Both engines are 10 cm voxels and the rabbit is the
// same size in both, so the proportions carry over unchanged.
// ---------------------------------------------------------------------------
// -- ...BUT NOT v1'S SIZES, AND THE RENDER IS WHY ---------------------------
//
// v1 uses GIZ_LEN 13 and a ring pad of 4. Built to those numbers and
// photographed, the handles BURIED THE RABBIT: an arrow 1.3 m long off a body
// half a metre tall, and a ring 1.8 m across with the subject a pale speck in
// the middle of it. v1's exhibits are birches, flamingos and armadillos, and
// 13 is a sensible handle on those; this deck's subject is the smallest animal
// either engine has. A handle that is twice the height of the thing it handles
// has stopped being a handle.
//
// The pick slabs are deliberately NOT cut with them. Generous picking costs
// nothing on a deck with two objects on it, and a thin shaft you have to hit
// exactly is the one way a gizmo can feel broken while working perfectly.
inline constexpr int kGizLen = 9;     // how far an arrow reaches
inline constexpr int kGizGap = 2;     // ...starting this far off the model's face
inline constexpr int kGizHead = 3;    // the head's length, and its widest half-width is 2
inline constexpr int kGizPickVox = 3; // the pick slab's half-thickness across the shaft
inline constexpr int kRingPad = 3;    // the ring stands this far outside the model
inline constexpr int kRingPickVox = 3;   // ...and its slab is this thin through the plane
inline constexpr int kRingSteps = 96;    // points round the circle, before rounding to voxels

// HOW FAR A DRAG GOES. v1's, and both are a feel rather than a derivation:
// 0.05 voxels per pixel along the axis' own screen direction, and 55 pixels per
// quarter turn.
inline constexpr float kDragVoxPerPx = 0.05f;
inline constexpr float kDragPxPerQuarter = 55.0f;

enum GizmoKind { kGizNone = 0, kGizMove = 1, kGizRot = 2 };

// HOW MANY FLYER SLOTS THE HANDLES BORROW, after the one the subject is in.
// Three arrows is the most either gizmo needs. They come out of the BUNNY band
// (kBunnySlots is 10 and the population is suppressed on the deck -- see
// App::stageSubject), so the editor costs the structure nothing it did not
// already have.
inline constexpr int kGizSlots = 3;

// THE HEADING THE SUBJECT IS STAGED AT. Zero looks down -Z in this engine and
// the deck puts the camera on the +Z side looking back, so the rabbit arrives
// face on. It is named rather than written as a literal because the axis
// mapping below depends on it -- see bakeAxis.
inline constexpr float kEditHeading = 0.0f;

// What the crosshair is on. The order is the pick order: a gizmo in front of
// the model is a gizmo, not a click on the model behind it.
enum GizHit { kHitNone = -1, kHitX = 0, kHitY = 1, kHitZ = 2, kHitYaw = 3, kHitPitch = 4,
              kHitBody = 5 };

// -- A BOX, AND A RAY AGAINST IT --------------------------------------------
// The slab test v1 runs three times over (arrows, rings, body). `tmin` starts
// just off the eye so a box the camera is standing inside still answers.
struct GizBox {
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool hit(const Vec3 &o, const Vec3 &d, float *t) const {
        float tmin = 0.02f, tmax = 1e4f;
        const float od[3] = {o.x, o.y, o.z}, dd[3] = {d.x, d.y, d.z};
        for (int a = 0; a < 3; ++a) {
            const float inv = 1.0f / (fabsf(dd[a]) < 1e-9f ? 1e-9f : dd[a]);
            float ta = (lo[a] - od[a]) * inv, tb = (hi[a] - od[a]) * inv;
            if (ta > tb) { const float sw = ta; ta = tb; tb = sw; }
            tmin = maxf(tmin, ta);
            tmax = minf(tmax, tb);
            if (tmin > tmax) return false;
        }
        *t = tmin;
        return true;
    }
};

// ---------------------------------------------------------------------------
// WHAT STANDS ON THE DECK.
//
// "put the porcupine on the asset editor in the middle and remove the bunny
// from it." (user 2026-09-14.) ONE ROW PER SUBJECT, and this is the whole of
// the answer to that -- [B] cycles THIS list, enter() takes a working copy of
// exactly these, [C] exports exactly these, and the first row is what you are
// standing in front of when the deck comes up.
//
// IT IS NOT `kBunnyStrips`, AND THAT DISTINCTION IS THE POINT. The rabbit's
// three strips are still in bunnies.h and still compiled, because THE WILD
// RABBITS ARE DRAWN FROM THEM -- removing them from the enum would take the
// hop out of the wood, which is not what was asked for. What the deck offers
// and what the animal library contains are two different lists, and until now
// there was only one of them.
//
// SO ADDING A SUBJECT IS ONE ROW HERE plus its strip in bunnies.h's enum, its
// bake table between the PASTE markers, and the two lines in bakeSource that
// name that table -- which the static_assert below will not let you forget.
// -----------------------------------------------------------------------
// THE FROG, since 2026-09-28 ("remove the current asset thats current in the
// editor and place the frog there"). The porcupine's bake stays compiled --
// the wild porcupines still read it -- it is simply not on the deck.
// ...AND THE BONSAI BESIDE IT, second, so [B] reaches it (2026-09-29).
// THE TOUCAN ALONE (user 2026-10-04: "put the jumping toucan in the voxel
// editor ... make sure to remove everything else from the editor") -- the frog
// and the bonsai were {kStripFrog, kStripBonsai}
inline constexpr int kEditSubjects[] = {kStripToucan};
inline constexpr int kEditSubjectCount =
    int(sizeof(kEditSubjects) / sizeof(kEditSubjects[0]));

// ---------------------------------------------------------------------------
class AssetEdit {
  public:
    void attach(Bunnies *b) { buns_ = b; }

    bool on() const { return on_; }

    // -----------------------------------------------------------------------
    // ONTO THE DECK. `at` is World::stageCentre() -- the middle, which is what
    // was asked for and also the only place on a square deck that needs no
    // explanation.
    //
    // THE WORKING COPY IS TAKEN ON EVERY ENTRY, from the compiled tables. So
    // leaving and coming back is a RESET, deliberately: the export is the only
    // way work leaves this tool, and a session that silently survived a trip to
    // the wood would make it easy to believe a bake had been committed when it
    // had only been typed. The console line printed on the way out is the
    // safety net -- see leave().
    // -----------------------------------------------------------------------
    void enter(World &world, const Vec3 &at);

    // -----------------------------------------------------------------------
    // OFF THE DECK, AND THE BAKE GOES TO THE CONSOLE ON THE WAY OUT.
    //
    // v1 autosaves every nudge into localStorage and its note is blunt about
    // why -- alignment work is slow and there is nothing else it is written
    // down in. This has no localStorage and deliberately no file: a tool that
    // writes into the asset tree is a tool that can disagree with the source
    // you are about to paste into. Printing the table instead costs one line of
    // console and means an hour of nudging cannot be lost to a stray [I].
    // -----------------------------------------------------------------------
    void leave() {
        if (on_ && dirty()) {
            std::printf("v2: asset editor -- unexported edits, here they are:\n%s",
                        bakeSource().c_str());
            std::fflush(stdout);
        }
        on_ = false;
    }

    // -----------------------------------------------------------------------
    // THE EDITOR OWNS THE KEYBOARD WHILE IT IS UP, which is v1's rule word for
    // word ("the asset editor owns these two keys while it is up") and the only
    // rule that works: a key cannot mean two things at once in one mode. So R
    // turns a frame here rather than starting a recording, and the arrows move
    // frames rather than scrubbing the clock. Both get their meanings back the
    // moment you step off the deck.
    //
    // Returns true when the press was the editor's, so app.h can stop.
    // -----------------------------------------------------------------------
    bool key(const Falcor::KeyboardEvent &e);

    // The strip runs unless something paused it. Every tool pauses it, exactly
    // as v1's do ("scrubbing pauses the animation"): a frame you are aligning
    // that slides out from under you a twelfth of a second later is not a frame
    // you can align.
    void update(float dt) {
        if (!on_ || !playing_) return;
        const int n = frameCount();
        if (n <= 0) return;
        clock_ += dt * kEditFps;
        while (clock_ >= float(n)) clock_ -= float(n);
        sel_ = maxi(0, mini(n - 1, int(clock_)));
    }

    // ONE INSTANCE, through the population's own pose(). Facing 0, which in
    // this engine looks down -Z -- and the deck puts the camera on the +Z side
    // looking back, so the subject arrives face on rather than showing you its
    // tail. Fade 1: nothing is materialising here.
    void publish(World &world, int slot);

    // -----------------------------------------------------------------------
    // WHERE EVERY HANDLE IS, AND WHAT PICKING IT MEANS.
    //
    // setFlyerInstance puts the model's OWN ORIGIN at the translation, so each
    // arrow is placed by its tail and centred across; the rings by their corner
    // so their middles land on the model's.
    // -----------------------------------------------------------------------
    void layout(const BunnyPose &p);

    // -----------------------------------------------------------------------
    // A LEFT CLICK ON THE DECK, which is v1's whole selection model:
    //
    //   "left-click the stamped cardinal to SELECT it (pause) / click again to
    //    resume; then , . scrub the frames"
    //
    // SELECTED AND PAUSED ARE THE SAME STATE, and that is not a shortcut. A
    // handle hanging off a model that is moving under it cannot be aimed at,
    // and a frame you are aligning has to hold still to be aligned -- so there
    // is no useful state where one is true and the other is not, and two flags
    // would only be two ways to describe the same thing wrongly.
    //
    // THE ARROWS COME UP WITH THE SELECTION (user 2026-09-13: "you left click
    // the object to select it. then, arrow pop up to move the object"). v1
    // wants an [E] after the click before its move gizmo appears; one press is
    // better and nothing is lost, since [E] still toggles them off and on.
    //
    // THE PICK ORDER IS HANDLES FIRST, and it has to be: the arrows stand
    // outside the model but a ring passes in FRONT of it from most angles, and
    // a click that fell through to the body would deselect the thing you were
    // trying to turn.
    // -----------------------------------------------------------------------
    bool click(const Vec3 &o, const Vec3 &d);

    void select(bool on) {
        playing_ = !on;
        gizmo_ = on ? kGizMove : kGizNone;
        drag_ = kHitNone;
        if (on) {
            clock_ = float(sel_);
            say("selected -- drag an arrow to move it, [R] to turn it");
        } else {
            say("playing");
        }
    }

    bool dragging() const { return on_ && drag_ != kHitNone; }

    // SELECT IT WITHOUT A MOUSE -- what --gizmo drives. The same two lines the
    // click and the [R] key take, so a capture taken this way is a capture of
    // what a hand would have produced.
    void pick(int kind) {
        if (!on_ || frameCount() == 0) return;
        select(true);
        gizmo_ = (kind == 2) ? kGizRot : kGizMove;
    }

    // -----------------------------------------------------------------------
    // THE DRAG ITSELF. `rx`/`ry` are the frame's mouse delta in pixels, +right
    // and +UP -- the same pair applyMouseLook would have turned into a look.
    //
    // AN ARROW IS DRAGGED ALONG ITS OWN SCREEN DIRECTION, not along the
    // camera's. That is v1's rule and it is the difference between a handle
    // that follows the pointer and one that fights it: the red arrow may be
    // running up-left across the screen from where you stand, so pulling
    // up-left has to be what moves it, whatever the camera's own axes are.
    // Project the world axis onto screen-right and screen-up, and the dot of
    // that with the mouse delta is the travel.
    //
    // A RING IS SIMPLER because what it drives is quantised anyway: yaw off
    // horizontal travel, pitch off vertical, one quarter turn per
    // kDragPxPerQuarter of it. v1 does exactly this.
    //
    // THE ACCUMULATOR IS DRAINED IN A LOOP RATHER THAN ROUNDED. A fast flick
    // is several voxels in one frame's delta, and a version that applied at
    // most one step per event would quietly lag behind the pointer and then
    // catch up when you stopped.
    // -----------------------------------------------------------------------
    void dragBy(float rx, float ry, float yawDeg, float pitchDeg);

    // LET GO, AND SAY WHERE IT ENDED UP. v1 autosaves here; this has nothing to
    // save to (see leave()), so what the release buys is the one line of
    // feedback that tells you the drag landed where you meant it to.
    void release() {
        if (drag_ == kHitNone) return;
        const bool moved = drag_ <= kHitZ;
        drag_ = kHitNone;
        acc_ = 0.0f;
        if (frameCount() <= 0) return;
        const BunnyBake &b = bake_[strip_][size_t(sel_)];
        if (moved)
            say("frame %d at %+d %+d %+d vox", sel_, b.ox, b.oy, b.oz);
        else
            say("frame %d at yaw %d  pitch %d", sel_, ((b.yaw % 4) + 4) % 4,
                ((b.pitch % 4) + 4) % 4);
    }

    // -----------------------------------------------------------------------
    // THE EXPORT, AND IT IS C++ RATHER THAN v1'S JSON.
    //
    // v1 copies `{"bunny_jump":[{"frame":0,"ox":0,...}]}` and somebody turns
    // that into a BUNNY_JUMP_BAKE by hand. There is no reason for that step
    // here: the destination is a C++ table in a header this tool can see, so
    // what goes on the clipboard is the table itself, formatted the way the
    // file already formats it. Paste replaces the rows between the two markers
    // in bunnies.h and the wood has the change.
    //
    // ALL THREE STRIPS, ALWAYS -- v1 exports both its lanes at once for the
    // same reason: alignment on a turn is usually done against the hop it
    // hands over to, and an export that carried only the strip you were
    // looking at would make you do the trip twice to keep them in step.
    // -----------------------------------------------------------------------
    std::string bakeSource() const;

    // Has anything been said that the compiled tables do not already say?
    // The subjects only -- the strips this deck does not offer have no working
    // copy to differ from, and enter() leaves those vectors empty.
    bool dirty() const {
        for (int k = 0; k < kEditSubjectCount; ++k) {
            const int st = kEditSubjects[k];
            const std::vector<BunnyBake> &b = bake_[st];
            const size_t lim = mini(int(b.size()), bunnyBakeCount(st));
            for (size_t i = 0; i < lim; ++i) {
                const BunnyBake &c = bunnyBake(st)[i];
                if (b[i].src != c.src || b[i].ox != c.ox || b[i].oy != c.oy || b[i].oz != c.oz ||
                    b[i].yaw != c.yaw || b[i].pitch != c.pitch)
                    return true;
            }
        }
        return false;
    }

    // -- WHAT THE PANEL SAYS ------------------------------------------------
    // Built here rather than in app.h's onGuiRender because every number on it
    // is this class's state, and a readout assembled next to the widget is a
    // readout that drifts from what the tool is actually holding.
    void hudLines(std::vector<std::string> *out) const;

    // The key list, for F1 and for the panel. One source for both, so the help
    // cannot go on describing a binding after it has moved.
    static const char *const *help(int *n) {
        static const char *const kRows[] = {
            "  LEFT CLICK IT         select the toucan -- the move arrows come up",
            "  drag an arrow         slide this frame along that axis",
            "  R                     swap to the rotation rings; drag one to turn it",
            "  E                     back to the move arrows / put them away",
            "  click it again        deselect, and the strip plays on",
            "  ,  .                  previous / next frame",
            "  left / right          reorder: this frame earlier / later",
            "  up / down             nudge one voxel -- G picks the axis",
            "  V / SHIFT+V           one quarter turn: yaw / pitch",
            "  B                     next subject -- the toucan is the only one",
            "  C                     COPY THE BAKE to the clipboard, as C++",
            "  N                     throw this strip's edits away",
        };
        *n = int(sizeof(kRows) / sizeof(kRows[0]));
        return kRows;
    }

  private:
    // -----------------------------------------------------------------------
    // THE GIZMO GEOMETRY, BUILT ONCE.
    //
    // In code rather than authored, for the reason the pause room's shell is:
    // these are fixtures of the interface and nobody will re-author them, so
    // there is nothing for a .vox file to be the source of truth about.
    //
    // FIVE MODELS RATHER THAN TWO AND A ROTATION. addFlyerModel bakes the
    // palette into the mesh, so three colours is three models whatever else is
    // shared -- and once a red arrow and a green one are separate meshes
    // anyway, building each one already pointing down its own axis costs
    // nothing and removes the orientation from the placement entirely. Every
    // gizmo instance is then a translation and an identity 3x3. The room's
    // three buttons are one file and three palettes for the same reason.
    //
    // LAZY, on the first [I], because a stage nobody opens should not have
    // paid for five BLASes.
    // -----------------------------------------------------------------------
    void buildGizmos(World &world);

    // -- ONE ARROW, POINTING DOWN WORLD AXIS `ax` --------------------------
    //
    // A .vox model is authored z-UP and toWorldWhole swaps z into world y (see
    // scene/vox.h), so everything here is written in WORLD terms and put
    // through one helper that does the swap. Getting that wrong is how a
    // green arrow ends up lying on its side, and it is worth exactly one
    // function rather than three chances to make the mistake.
    static VoxModel arrowModel(int ax, const uint8_t *rgb);

    // -- ONE RING, IN THE PLANE THE ANGLE TURNS IN -------------------------
    // kind 0 = yaw: flat, in world XZ, so dragging it spins the model about
    // the vertical. kind 1 = pitch: upright in world YZ, about the horizontal
    // X -- which is the axis bunnyQuarter's pitch actually uses.
    static VoxModel ringModel(int kind, int R, const uint8_t *rgb) {
        const int d = 2 * R + 1;
        int dim[3] = {d, d, d};
        dim[kind == 0 ? 1 : 0] = 1;   // one voxel thick through its own plane
        VoxModel mo = blank(dim, rgb);
        for (int i = 0; i < kRingSteps; ++i) {
            const float a = float(i) / float(kRingSteps) * 6.28318531f;
            const int u = int(roundf(cosf(a) * float(R)));
            const int v = int(roundf(sinf(a) * float(R)));
            if (kind == 0)
                setWorld(&mo, dim, R + u, 0, R + v);   // XZ
            else
                setWorld(&mo, dim, 0, R + u, R + v);   // YZ
        }
        return mo;
    }

    // A model of world size dim[], one palette entry, nothing in it yet.
    static VoxModel blank(const int *dim, const uint8_t *rgb) {
        VoxModel mo;
        mo.sx = dim[0];
        mo.sy = dim[2];   // world z is the model's y
        mo.sz = dim[1];   // world y is the model's z
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        mo.pal[0] = {rgb[0], rgb[1], rgb[2], 255};
        return mo;
    }
    static void setWorld(VoxModel *mo, const int *dim, int wx, int wy, int wz) {
        if (wx < 0 || wy < 0 || wz < 0 || wx >= dim[0] || wy >= dim[1] || wz >= dim[2]) return;
        mo->m[size_t(wx) + size_t(wz) * size_t(mo->sx) +
              size_t(wy) * size_t(mo->sx) * size_t(mo->sy)] = 1;
    }

    int frameCount() const { return buns_ ? buns_->frames(strip_) : 0; }

    void pause() { playing_ = false; }

    void step(int d) {
        const int n = frameCount();
        if (n <= 0) return;
        pause();
        sel_ = ((sel_ + d) % n + n) % n;
        clock_ = float(sel_);
        msg_.clear();
    }

    // -- REORDER: SWAP TWO SLOTS' src, NOT TWO FRAMES ----------------------
    //
    // v1 swaps the frame OBJECTS in its array. It can: its frames are parsed
    // voxels living in the editor. Here the strip is eleven BLASes on the
    // device that the wood is also using, so what moves is the row that says
    // WHICH of them plays WHEN -- which is the same edit, expressed where it
    // can actually be baked. The selection follows the frame, as v1's does.
    void reorder(int d) {
        const int n = frameCount();
        if (n < 2) return;
        pause();
        const int j = sel_ + d;
        if (j < 0 || j >= n) return;   // no wrap: v1's edMoveStep refuses it too
        std::vector<BunnyBake> &b = bake_[strip_];
        const BunnyBake t = b[size_t(sel_)];
        b[size_t(sel_)] = b[size_t(j)];
        b[size_t(j)] = t;
        sel_ = j;
        clock_ = float(sel_);
        say("frame %d now plays %02d.vox", sel_, b[size_t(sel_)].src);
    }

    // -- NUDGE, AND THE TAIL OF THE STRIP COMES WITH IT --------------------
    //
    // This is v1's ED_FOLLOW = 1 and it is the setting that makes offsetting a
    // strip tractable. A bound is a body travelling: frame 5 is not two voxels
    // forward of the ORIGIN, it is two voxels forward of frame 4, and every
    // frame after it inherits that. Moving one frame alone means re-typing the
    // same delta into six more rows and re-checking all of them.
    //
    // ONLY THE FRAMES AFTER IT. v1 says why in one line -- "everything before
    // it is work you have already signed off".
    //
    // PER AXIS, WHICH IS THE ONE PLACE THIS DEPARTS FROM v1. Its follow assigns
    // the whole offset (`g.ox = f.ox; g.oy = f.oy; g.oz = f.oz`), so a nudge in
    // Y also flattens X and Z down the tail -- and a bound is built by laying
    // travel into oz frame by frame and THEN adding the rise, which that would
    // undo every time. Carrying only the axis you moved leaves the other two
    // where you put them.
    void nudge(int d) { nudgeAxis(axis_, d); }

    // -- A WORLD AXIS IS NOT A BAKE COMPONENT --------------------------------
    //
    // ox/oy/oz are in the ANIMAL's frame and the animal is turned to face you:
    // pose() composes them through H = Ry(heading + pi), so at the deck's
    // heading world +X is ox DECREASING and world +Z is oz decreasing. Drag the
    // red arrow without this and the rabbit goes the other way, which is the
    // kind of bug that reads as "the gizmo is inverted" and is really two
    // frames of reference being confused for one.
    //
    // Derived from H rather than written down as three signs, because H is
    // built from kEditHeading and a staged heading that ever changes must not
    // silently invert the handles. A quarter-turn heading makes H a signed
    // permutation, so exactly one component answers and the rest are zero.
    void nudgeAxis(int worldAxis, int d) {
        int comp3 = 0, sign = 0;
        bakeAxis(worldAxis, &comp3, &sign);
        if (!sign) return;
        nudgeComp(comp3, d * sign);
    }

    static void bakeAxis(int worldAxis, int *comp3, int *sign) {
        const float c = cosf(kEditHeading + 3.14159265f), sn = sinf(kEditHeading + 3.14159265f);
        const float H[9] = {c, 0.0f, sn, 0.0f, 1.0f, 0.0f, -sn, 0.0f, c};
        // H maps bake -> world, so its TRANSPOSE maps world -> bake: the column
        // of H that this world row reads from is the row of H^T we want.
        *comp3 = 0;
        *sign = 0;
        float best = 0.5f;   // anything below this is numerical dust, not an axis
        for (int k = 0; k < 3; ++k) {
            const float v = H[worldAxis * 3 + k];
            if (fabsf(v) <= best) continue;
            best = fabsf(v);
            *comp3 = k;
            *sign = (v > 0.0f) ? 1 : -1;
        }
    }

    void nudgeComp(int comp3, int d) {
        const int n = frameCount();
        if (n <= 0) return;
        pause();
        std::vector<BunnyBake> &b = bake_[strip_];
        int *f = comp(&b[size_t(sel_)], comp3);
        *f += d;
        for (int i = sel_ + 1; i < n; ++i) {
            *comp(&b[size_t(i)], comp3) = *f;
        }
        const BunnyBake &s = b[size_t(sel_)];
        say("%+d %+d %+d vox (and the %d after it)", s.ox, s.oy, s.oz, n - 1 - sel_);
    }

    // A quarter turn of THIS frame only. v1 is explicit that rotation is not
    // carried down the strip the way an offset is -- "[r] is per-frame by
    // nature, and a sequence whose frames are rotated to a common heading is
    // exactly what the bake tables are for".
    void turn(int axis, int d) {
        if (frameCount() <= 0) return;
        pause();
        BunnyBake &b = bake_[strip_][size_t(sel_)];
        int &q = axis ? b.yaw : b.pitch;
        q = ((q + d) % 4 + 4) % 4;
        say("%s %d quarter%s", axis ? "yaw" : "pitch", q, q == 1 ? "" : "s");
    }

    void clearStrip() {
        const int n = mini(frameCount(), bunnyBakeCount(strip_));
        for (int i = 0; i < n; ++i) bake_[strip_][size_t(i)] = bunnyBake(strip_)[i];
        say("%s back to the committed bake", bunnyStripName(strip_));
    }

    // -- THE CLIPBOARD, WHICH IS THE POINT OF THE WHOLE TOOL ---------------
    //
    // ...AND THE CONSOLE AS WELL, ALWAYS. OpenClipboard fails outright when
    // another process is holding it, and it does so by returning false rather
    // than by anything the user would see -- v1 hit the same class of problem
    // from the other side (navigator.clipboard REJECTS on an unfocused page,
    // "a bare try/catch would have reported success on the one path most likely
    // to fail"). Printing it too means the copy can fail and the work still be
    // in front of you.
    void copyOut() {
        const std::string src = bakeSource();
        const bool ok = toClipboard(src);
        std::printf("v2: asset editor -- bake %s:\n%s", ok ? "copied" : "NOT copied (clipboard busy)",
                    src.c_str());
        std::fflush(stdout);
        say(ok ? "copied -- paste it into bunnies.h" : "clipboard busy -- it is in the console");
    }

    static bool toClipboard(const std::string &s);

    static int *comp(BunnyBake *b, int axis) {
        return axis == 0 ? &b->ox : axis == 1 ? &b->oy : &b->oz;
    }

    template <typename... A>
    void say(const char *f, A... a) {
        char buf[200];
        std::snprintf(buf, sizeof(buf), f, a...);
        msg_ = buf;
    }
    void say(const char *f) { msg_ = f; }

    Bunnies *buns_ = nullptr;
    bool on_ = false;
    // -- the handles: five models, built once, and where they are this frame --
    bool gizBuilt_ = false;
    int arrow_[3] = {-1, -1, -1};
    int arrowDim_[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    // ONE PAIR OF RINGS PER SUBJECT -- see buildGizmos.
    int ring_[kEditSubjectCount][2] = {};
    int ringDim_[kEditSubjectCount][2][3] = {};
    int ringR_[kEditSubjectCount] = {};
    int gizmo_ = kGizNone;
    int drag_ = kHitNone;
    float acc_ = 0.0f;
    float gizAt_[5][3] = {};
    float c_[3] = {0, 0, 0};   // the pose's middle, where the rings are hung
    GizBox arrowBox_[3], ringBox_[2], body_;
    Vec3 at_ = Vec3(0.0f, 0.0f, 0.0f);
    // WHICH SUBJECT, AND ITS STRIP. Two fields rather than one because [B]
    // steps round kEditSubjects while everything else indexes by strip -- and
    // deriving one from the other at every use is how a list with a hole in it
    // ends up editing a strip the deck does not offer.
    int subj_ = 0;
    int strip_ = kEditSubjects[0];
    int sel_ = 0;
    int axis_ = 2;            // Z, which is the one a bound travels along
    bool playing_ = true;
    float clock_ = 0.0f;
    std::string msg_;
    std::vector<BunnyBake> bake_[kBunnyStrips];
};

}  // namespace v2
