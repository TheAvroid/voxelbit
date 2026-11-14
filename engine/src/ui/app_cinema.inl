// ---------------------------------------------------------------------------
// app_cinema.inl -- CINEMA MODE, on [C].
//
// (user 2026-09-23: "add a cinema mode on the c key. when pressing c, all ui
//  dissapears. the tool in hand dissapears. its just the game itself. when in
//  cinema mode, display cinema in red at the top of the screen. when recording
//  the screen, dont display the recording text in the recording playback. also
//  when in cinema mode, then left clicking on a peice of life, have the camera
//  follow the life in a cinematic, smooth way. press right click to free up
//  the camera from the life.")
//
// WHAT IT HIDES, AND WHERE:
//   * the interface -- onGuiRender draws the CINEMA label and returns, so the
//     readout, REC badge, notices, console reply, panels and watermark all go;
//   * the crosshair and the vitals rim -- skipped in the blit+hud block;
//   * the tool in hand -- hidden where it is DRAWN; the kit is not touched
//     (see toggleCinema for why hiding it through held_.shown doubled tools);
//   The pause menu and the console still draw if you open them: something you
//   are typing into or clicking on has to be seen.
//
// THE RECORDING. The recorder reads the tracer's display texture, upstream of
// every one of these (see the note over recorder_.tick), so a take never had
// the REC badge in it and never has the CINEMA label either -- checked against
// recordings/v2_take_019.mp4. What cinema adds is that the REC badge is gone
// from the SCREEN too, so a capture of the window is as clean as the take.
//
// THE FOLLOW. Every creature in this engine is a slot in one instance band
// (see lifehit.h) and World::flyerBox hands over the box it is drawn in, this
// frame. A click picks the slot the view ray passes through -- aim() without
// its reach, with a forgiveness that grows with distance so a bird at 60 m can
// be clicked -- and the rig then chases that box: three-quarters behind it when
// it moves, a slow orbit when it stops, every quantity eased by a critically
// damped spring so nothing snaps. Right click hands the camera back, and it
// eases back to the eye rather than cutting there.
//
// THE PLAYER DOES NOT MOVE while the camera is away -- streaming, life and the
// birth gate all stay centred on the body, and moving a body you cannot see is
// only confusing. A follow ends by itself if the animal stops being drawn (it
// died, or was recycled out of range) or the camera is dragged past
// kCineLeashM from the body, where the world stops being streamed.
// ---------------------------------------------------------------------------

static constexpr float kCinePickM = 250.0f;      // how far a click can reach
static constexpr float kCineLeashM = 160.0f;     // the rig's longest way from the body
static constexpr float kCineCamSmooth = 0.35f;   // s -- the camera's spring
static constexpr float kCineLookSmooth = 0.18f;  // s -- where it points
static constexpr float kCineAzSmooth = 1.2f;     // s -- swinging round behind
static constexpr float kCineReturnSmooth = 0.3f; // s -- flying back to the eye
static constexpr float kCineOrbitRad = 0.12f;    // rad/s round a still animal
static constexpr float kCineElev = 0.28f;        // rad above it, ~16 degrees

bool cinema_ = false;

// -- THE WHEEL PULLS THE CAMERA BACK (user 2026-09-23: "let me zoom out in
// cinema mode with the scroll wheel. creating more distance from the life") --
// A multiplier on the follow distance, 20% a notch: down is further out, up is
// closer, as every map and editor does it. Kept for the session, so a second
// animal is filmed from where you liked the first. The spring already under the
// camera turns each notch into a glide rather than a jump.
static constexpr float kCineZoomStep = 1.2f;
static constexpr float kCineZoomMin = 0.6f, kCineZoomMax = 10.0f;
float cineZoom_ = 1.0f;
// The follow's own state -- see "NOTHING HERE CHANGES THE DISTANCE BUT YOU".
float cineBaseDist_ = 2.0f;               // set at the click, from the box then
float cineLookUp_ = 0.0f;                 // ...and how far above its middle to look
Vec3 cineAnchor_{0, 0, 0}, cineAnchorVel_{0, 0, 0};
float cineZoomSm_ = 1.0f, cineZoomVel_ = 0.0f;
float cineLift_ = 0.0f, cineLiftVel_ = 0.0f;
bool cineArrived_ = false;
Vec3 cineCamOff_{0, 0, 0};   // what was left of the swoop's gap at arrival
// -- ...AND WASD PUTS IT WHERE YOU WANT IT (user 2026-09-23: "let me adjust
// where the camera is in cinema mode using the wasds. for example being able to
// move right and left with the a and d keys. but also up and down.") --
// While following, A/D swing the camera round the creature and W/S raise and
// lower it; the wheel above is already in-and-out, so the four keys and the
// wheel are the three axes between them. Both are OFFSETS on the automatic
// framing, measured against the animal's heading, so a side-on shot stays
// side-on when it turns -- and kept for the session, like the zoom. Once you
// have steered, the idle orbit stops for that follow: a camera you placed that
// then wanders off on its own is a camera you are fighting.
static constexpr float kCineSteerRad = 1.2f;   // rad/s round it on A/D, ~70 deg
static constexpr float kCineLiftRad = 0.7f;    // rad/s up and down on W/S, ~40 deg
static constexpr float kCineElevMin = -0.05f, kCineElevMax = 1.35f;
float cineAzUser_ = 0.0f;
float cineElevGoal_ = kCineElev, cineElev_ = kCineElev, cineElevVel_ = 0.0f;
bool cineSteered_ = false;
float cineAzAuto_ = 0.0f;   // the automatic part: behind the heading, or the idle orbit
uint32_t cineTestKeys_ = 0; // V2_CINEMA_TEST's held keys: 1 A, 2 D, 4 W, 8 S
bool cineKey(Input::Key k, uint32_t bit) {   // not const: getInputState() is not
    return (cineTestKeys_ & bit) != 0 ||
           (!consoleOpen_ && !menuOpen_ && getInputState().isKeyDown(k));   // (vr.bat's showcase too since 2026-11-06: WASD is its way round)
}
void cinemaZoom(float wheel) {
    if (wheel == 0.0f) return;
    cineZoom_ = clampf(wheel > 0.0f ? cineZoom_ / kCineZoomStep : cineZoom_ * kCineZoomStep,
                       kCineZoomMin, kCineZoomMax);
}
int cineSlot_ = -1;          // the band slot being followed; -1 is none
bool cineRig_ = false;       // the rig owns the frame camera (following or returning)
float cineHomeT_ = 0.0f;     // seconds on the way home -- see tickCinema
Vec3 cineCam_{0, 0, 0}, cineCamVel_{0, 0, 0};
Vec3 cineLook_{0, 0, 0}, cineLookVel_{0, 0, 0};
Vec3 cinePrev_{0, 0, 0}, cineVel_{0, 0, 0};
float cineAz_ = 0.0f, cineAzVel_ = 0.0f, cineAzGoal_ = 0.0f;

// A critically damped spring -- Game Programming Gems 4's SmoothDamp. It
// never overshoots, and a target that jumps is chased rather than snapped to.
static float cineDamp(float cur, float goal, float *vel, float smooth, float dt) {
    const float w = 2.0f / maxf(1e-4f, smooth);
    const float x = w * dt;
    const float e = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float c = cur - goal;
    const float t = (*vel + w * c) * dt;
    *vel = (*vel - w * t) * e;
    return goal + (c + t) * e;
}
static Vec3 cineDamp(const Vec3 &cur, const Vec3 &goal, Vec3 *vel, float smooth, float dt) {
    return Vec3(cineDamp(cur.x, goal.x, &vel->x, smooth, dt),
                cineDamp(cur.y, goal.y, &vel->y, smooth, dt),
                cineDamp(cur.z, goal.z, &vel->z, smooth, dt));
}
// ...and on an ANGLE, which has to go the short way round.
static float cineDampAngle(float cur, float goal, float *vel, float smooth, float dt) {
    float d = fmodf(goal - cur + PI, 2.0f * PI);
    if (d < 0.0f) d += 2.0f * PI;
    return cineDamp(cur, cur + d - PI, vel, smooth, dt);
}

// -- THE KIT IS NOT TOUCHED ---------------------------------------------------
//
// (user 2026-09-23: "when going in cinema mode then coming back to regular
//  survival, my tools double and are stacked. prevent that from happening.")
//
// THIS HID THE TOOL BY SETTING held_.shown = false, and in HeldItem that flag
// does not mean "not drawn" -- it means AN EMPTY HAND. give() reads it: a
// pickup that lands while the hand is "empty" takes the hand, selects itself
// and sets shown back to true. So everything that flew to you during a take --
// a thrown tool walked back over, wheat (collected from any distance), seeds,
// a steak -- went through the empty-hand path, the hand filled up behind the
// camera's back, and the restore on the way out wrote the saved flag over a kit
// that no longer matched it. Three scripted runs with nothing arriving never
// reproduced it, which is itself the tell: it needs a pickup mid-take.
//
// So cinema changes nothing about the hand. The tool is hidden where it is
// DRAWN (handDrawn in app_frame.inl, and the stack badge in setStackBadge), the
// kit carries on exactly as in play, and leaving cinema has nothing to restore.
void toggleCinema();

// -- THE CLICK --------------------------------------------------------------
// The ray is the view's, from the eye: the crosshair is hidden in cinema, but
// the centre of the screen is still where you are looking.
// The slot the centre of the view is on, or -1 -- the click's test.
int cinemaAimSlot();

// -- THE PLANE IS FOLLOWED LIKE LIFE (user 2026-11-13: "give me cinematic mode for the airplane. when Im pressing c then
//    select the plane. it does the same thing for the other life when in cinema mode") ---------------------------------
// The vehicle's body is drawn in the same band, at kCarSlot0, so the click, the rig, the zoom, WASD and the Right Shift
// name all work on it as they do on an animal. What differs: it is filmed from further back (its size, up to 90 m for
// the A320), its jumps are the clip's re-base and move the rig with it, and when you are IN it the body is not carried
// or leashed -- you are with it already. In it, the plane holds the line it had (the look is held, as for an animal),
// and the throttle where it was; the nose is levelled at the click so a long shot does not end in the ground.
bool cineFollowable(int slot) const {
    if (slot == kCarSlot0) return car_.placed && car_.shown;
    return lifeAtSlot(slot).alive();
}
std::string cineName(int slot) const {
    if (slot == kCarSlot0) return carSpec_.name;
    return lifeKindAt(slot).name;
}

bool cinemaPick() {
    const int best = cinemaAimSlot();
    if (best < 0) return false;
    return cinemaFollow(best);
}

// -- /tp IN CINEMA FOLLOWS WHAT IT FINDS (user 2026-10-02: "when Im in cinema
//    mode hovering over a life form, when I type /tp (animal) it teleports me
//    to the nearest animal in cinema mode still while hovering. so I can go from
//    animal to animal") -----------------------------------------------------------
// teleportToLife arms this with where the animal stood; for a couple of seconds
// the frame looks for the drawn life nearest that point (it walks on as the
// world settles round the arrival) and follows it -- from the NEW eye, a cut,
// not a swoop across the map from the last one.
Vec3 cineRetargetAt_{0, 0, 0};
int cineRetargetFrames_ = 0;
void armCinemaRetarget(const Vec3 &at) {
    if (!cinema_) return;
    cinemaRelease();
    cineRig_ = false;
    cineRetargetAt_ = at;
    cineRetargetFrames_ = 120;
}
void tickCinemaRetarget();

// Follow band slot `best` (the click, or /tp's retarget).
bool cinemaFollow(int best);

// Let go: the rig flies back to the eye on its own spring (see tickCinema),
// and hands the camera over once it is there.
void cinemaRelease() {
    if (cineSlot_ >= 0) {
        std::printf("v2: cinema -- let go\n");
        std::fflush(stdout);
    }
    cineSlot_ = -1;
}

// -- THE NAME OVER IT, ON RIGHT SHIFT ------------------------------------------
//
// (user 2026-10-01: "if I am in cinema with a life selected.. if the user
//  presses right shift, the name of the life pops up above the life in the game
//  itself. similar to the stack count does")
//
// THE STACK COUNT'S OWN MACHINERY: the same holo glyphs in the traced scene,
// the same white, the same sin(pi*u) pop as the badge (kStackPopSec,
// kStackPopSwell), so it is IN the world -- behind a trunk it is behind the
// trunk -- and never in a take's interface layer, because there is none.
//
// A TOGGLE, kept for the session like the zoom: on, every animal you follow
// wears its name, and each new one pops it up; Right Shift again takes it
// down. Only while following -- with nothing picked the key does nothing.
//
// FACING THE RIG'S CAMERA, not the player's: camRight()/camUp() are the body's
// look, which in cinema is pointed somewhere else entirely. And sized to the
// distance from that camera, so it reads the same at the zoom's near stop and
// its far one -- a fixed cell is a smudge at 20 m and a billboard at 1.4.
static constexpr float kCineNameCellPerM = 0.0055f;   // ~6 px a glyph cell at 1080p
static constexpr float kCineNameGapM = 0.12f;         // over the top of the box
bool cineNameOn_ = false;
int cineNameSlot_ = -1;          // the slot last labelled -- a new one pops
double cineNamePopT0_ = -1e9;
float cineNameTop_ = 0.0f, cineNameTopVel_ = 0.0f;

void toggleCineName() {
    cineNameOn_ = !cineNameOn_;
    cineNameSlot_ = -1;          // so turning it on pops, like a new animal
    std::printf("v2: cinema -- name label %s\n", cineNameOn_ ? "on" : "off");
    std::fflush(stdout);
}

void setCineName(const Vec3 &camPos, const Vec3 &camDir, float dt);

// -- ONE FRAME OF THE RIG ------------------------------------------------------
// Called after life has published this frame's boxes and before the camera is
// built. Writes the frame camera through *camPos / *camDir when the rig owns it.
void tickCinema(float dt, Vec3 *camPos, Vec3 *camDir);

// The rig holds the player still: no walking, no looking, while it is away.
bool cinemaHoldsPlayer() const { return cineRig_; }

// -- V2_WHEEL_TEST=1 -- THE FLIGHT-SPEED WHEEL, WITH NO MOUSE -----------------
// Run with --fly --shot-walk. From frame 200, one notch up every 15 frames
// (x6), then down (x10), each sent the way GLFW sends it: through the
// window's callbacks, so Falcor's Gui sees it first exactly as a real scroll.
// Every notch prints whether the Gui swallowed it, the multiplier and the
// flight speed.
int wheelTestFrame_ = 0;
void tickWheelTest();

// -- V2_HUNT_TEST=1 -- THE HUNTING RIFLE AT THE NEAREST ANIMAL, WITH NO MOUSE --
// Frame 240 prints what the wheel holds and takes the hunting rifle; from then
// on, every 90 frames, it aims at the nearest living creature within 80 m and
// fires -- five rounds. Each kill prints from arrowKill ("a round killed the").
// -- V2_CUB_CRY_TEST=1 -- a mother bear killed at frame 600 (the nearest one
// with a cub), then every orphan tear counted for six seconds. The cubs'
// crying is Bunnies::orphanCubs / cubCryTick (user 2026-09-30).
void tickCubCryTest();

// -- V2_HITBOX_AUDIT=<frame> -- IS EVERY ANIMAL HIT WHERE IT IS DRAWN (user
// 2026-09-30: "make sure all of the lifes hitboxes are accurate") -- on that
// frame, for every living thing within 60 m: up to 16 of its own voxels as
// drawn, and the hit test the gun and the bow use (LifeHits::along) asked along
// the line from the eye through each one. A voxel counts if the answer is that
// animal, "blocked" if something alive is in front of it; anything else is a
// voxel you could see and not hit. Printed per species. It also names every
// slot that is DRAWN but that the hit test calls not alive -- life that cannot
// be shot at all.
void tickHitboxAudit();

void tickHuntTest();

// -- V2_SHORE_PROBE=<x>,<z>,<metres> -- A LINE OF COLUMNS ACROSS A SHORE --------
// Once, at frame 5: every half metre east from (x, z), the ground height, the
// lake line, whether the column is mapped water, the shore distance (warped and
// raw) and the top material -- what a bank is actually made of, column by
// column. A TEST knob (user 2026-10-01: the bank at 13058 -1020).
void tickShoreProbe();

// -- V2_SPIKE_SCAN=<half-width m> -- A GROUND COLUMN FAR ABOVE ITS NEIGHBOURS --
// At frame 60 (after a --cmd-at /tp), every 10 cm column in the square around
// the player is asked heightM, and one more than 3 m above all four of its
// neighbours is reported. A TEST knob for the "spikes in the pine forest".
void tickSpikeScan();

// -- V2_CINEMA_TEST=<dir> -- THE WHOLE THING, WITH NO KEYS -------------------
// Frame 200 enters cinema; 260 turns to the nearest creature within 40 m and
// clicks it; every 20th frame of the follow is written to <dir>; 520 lets go;
// the return is written every 10th frame. Pair it with --shot-ui <png>
// --shot-frame 640 to capture the WINDOW -- the label, and nothing else on it.
int cineTestFrame_ = 0;
int cineTestArrive_ = -1;
void tickCinemaTest(Falcor::RenderContext *ctx);

// -- THE LABEL ----------------------------------------------------------------
// CINEMA, red, top centre, in the interface's own 3x3 face. Drawn on the
// window after the recorder has read the frame, so it is never in a take.
void drawCinemaLabel(Gui *pGui, float fbW, float fbH);
