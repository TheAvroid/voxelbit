// app_car.inl
//
// #included INSIDE the body of ForestApp (world/app_ground.inl, after app_bot.inl). Not a standalone header and has no
// include guard. The bodies are in player/app_car.cpp.
//
// THE CAR (user 2026-11-10, fps.bat's race track: "let the player right click on the car to enter it. then using the
// wasds to navigate. w to go forward... a and d keys to turn and s to reverse" + "instead of the car being lime green
// make it red" + "make the wheels turn off grid"). The Desktop lambo.vox split by tools/car_parts.py into its body and one
// wheel (game/assets/vehicles); a level's <name>.car places it ("map x z dirx dirz"). Drawn as FIVE moving pieces
// (kCarSlot0..): the body, and four wheels that roll with the speed and the front two steer -- each its own turn, smooth,
// never snapped to the voxel grid. Right click on it gets you in, right click again out; in it the keys drive and the
// camera chases it.
// -----------------------------------------------------------------------------
    struct Car {
        bool tried = false;           // the models and the level's .car looked for
        bool placed = false;          // this level has one
        bool on = false;              // you are driving it
        Vec3 pos{0.0f, 0.0f, 0.0f};   // the ground under its middle (local metres)
        float yaw = 0.0f;             // heading: forward = (sin yaw, 0, cos yaw)
        float speed = 0.0f;           // m/s along the heading (- = reversing)
        float steer = 0.0f;           // the front wheels' angle, rad (+ = to the left)
        float spin = 0.0f;            // the wheels' roll, rad
        bool w = false, s = false, a = false, d = false;   // the keys this frame (app_capture's walk block)
        // SHIFT: THE BOOST (user 2026-11-14: "create a boost effect on the car when the player is pressing shift. only let
        // it last briefly. much like the slide in fps.bat") -- see tickCar's pedals
        bool boostKey = false, boostWas = false;
        // LEFT CLICK: THE JET'S GUNS (user 2026-11-14: "when pressing left click on the jet. have it shoot bullet. two at a
        // time. like a real jet") -- tickPlane
        bool fire = false;
        float gunAcc = 0.0f;
        int gunSide = 0;
        // CAPS LOCK: THE JET'S MISSILES (user 2026-11-14: "let me shoot the red and blue missles. with caps") -- tickPlane
        bool missileKey = false, missileWas = false;
        float missileCool = 0.0f;
        int missileSide = 0;
        // ...ON THEIR RAILS (user 2026-11-14: "HAVE THE MISSLE COME DIRECTLY FROM THE JET, then the missle auto
        // replensishes"): each rail's reload left, s (0: its missile hangs there), and the rail fired next
        float rackT[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        int rackNext = 0;
        int flameTick = 0;
        float susp[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // each wheel's travel along the body's up, m (+ up into the arch)   // (the afterburner's flicker -- tickPlane)
        float boostT = 0.0f, boostGap = 0.0f;   // its time left, s; and the wait before the next
        bool q = false, e = false;    // ...and Q / E: turn it on the spot (the bus, user 2026-11-12: "controls to move
                                      //  the bus around the map and rotate it")
        bool shown = false;           // its slots drawn last frame
        // /car AND /plane IN THE OPEN WORLD (user 2026-11-12: "let me spawn in a car with /car or a plane with /plane"):
        // spawned in front of you on the clip ground, not a level's -- gone when a level opens
        bool world = false;
        float pitch = 0.0f, roll = 0.0f;   // rad: nose up +, left wing down... (roll + = the right wing up)
        // A RIGID BODY'S TURNING (user 2026-11-17: "when the car is in the air, it doesnt tilt. make it tilt corresponding to
        // gravity... cant you make the car a rigid body?"): pitch and roll have a rate of their own -- springs to the ground
        // under the wheels on it, carried through the air -- and spdWas the last tick's speed (its weight shifting)
        float pitchRate = 0.0f, rollRate = 0.0f, spdWas = 0.0f;
        float vy = 0.0f;              // m/s: a car off a drop, a plane under its stall speed
        // MOMENTUM (user 2026-11-17: "add momentum to the car. it also sticks to the ground when it should at times get
        // some air off of a hill"): gvy -- its climb while its wheels are on the ground, m/s (what it takes with it over
        // a crest); air -- off the ground, flying that arc; velYaw -- where it is actually GOING, easing toward where it
        // points (the slide in a fast turn); velYawOk -- velYaw taken from the heading yet
        float gvy = 0.0f, velYaw = 0.0f;
        // THE KNOCK'S SPIN (user 2026-11-18: "add realisitc physics to the car when it bumps into something"): rad/s of
        // yaw a hit put into the body, dying away (tickCar -- carImpact)
        float hitSpin = 0.0f;
        bool air = false, velYawOk = false;
        float throttle = 0.0f;        // a plane's, 0..1 (W / S)
        // (air, above: a plane off the ground too -- the one flag for both)
        float rpmHz = 0.0f;           // the engine note's fundamental the sound follows (tickVehicleSound)
        float propAngle = 0.0f;       // the propeller's turn, rad -- smooth, off the voxel grid
        float propRps = 0.0f;         // ...and how fast it turns (spools with the throttle)
        Vec3 trailAt{0.0f, 0.0f, 0.0f};   // the plane's tail last frame -- the smoke trail is laid from here (tickPlane)
        bool trailHave = false;
        float trailAcc = 0.0f;        // smoke voxels owed (a fraction carried frame to frame)
        Vec3 tipAt[2];                // the wing tips last frame (left, right) -- their one-voxel smoke (tickPlane)
        bool tipHave = false;
        // AN AI AT THE CONTROLS (tickAiVehicles): its hands instead of the keys -- the wheel / rudder -1..1 (+ to the left),
        // the throttle 0..1 (a plane's; a car's and a boat's pedals are still w and s, pressed by the AI), and where a
        // plane's pilot looks (as your mouse aims yours)
        bool ai = false;
        float aiSteer = 0.0f, aiGas = 0.0f;
        Vec3 aiLook{0.0f, 0.0f, 1.0f};
    } car_;
    // WHERE THE VEHICLE IN car_ IS DRAWN: kCarSlot0 for yours; an AI's own five while its tick runs (swapAiVeh)
    int carSlot0_ = kCarSlot0;
    void tickCarDrive(float dt);    // a car's pedals, wheel, move and draw -- yours from tickCar, an AI's from tickAiVehicles
    void vehKnock() { if (!car_.ai) toolSfx_.knock(); }   // (a knock in YOUR ears: never an AI's, far off)
    // WHAT IS DRIVEN -- the lambo's numbers by default; a level's .car naming a vehicle ("map x z dirx dirz bus") reads
    // game/assets/vehicles/<name>.vehicle over them (tools/voxelize_bus.py writes bus.vehicle). Lengths as the file has
    // them: voxels for the model offsets, metres for the rest.
    struct CarSpec {
        std::string body = "game/assets/vehicles/lambo_body.vox";
        std::string wheel = "game/assets/vehicles/lambo_wheel.vox";
        std::string rearWheel;        // (empty: the rear ones are `wheel` too)
        float bodyUpVox = 7.5f;       // the body's middle over the ground
        struct Hub { float across, along, up; bool front; };   // voxels from the body's middle (+ = right / toward the back)
        Hub hub[4] = {{8.0f, -11.5f, 3.5f, true}, {-9.0f, -11.5f, 3.5f, true}, {8.0f, 14.5f, 3.5f, false}, {-9.0f, 14.5f, 3.5f, false}};
        float wheelR = 0.35f, wheelbase = 2.6f;
        float halfLong = 2.2f, halfWide = 1.05f, halfTall = 0.6f;
        float accel = 8.5f, top = 42.0f, brake = 16.0f, reverseAccel = 4.0f, reverseTop = 9.0f;
        float steerMax = 0.55f, steerFade = 16.0f, grip = 15.0f;
        float camBack = 6.5f, camUp = 1.4f, reach = 6.0f;
        float spinDps = 45.0f;        // Q / E's turn on the spot, degrees a second
        std::string name = "car";
        // A PLANE (kind plane, fly_m): rotate, cruise, top and stall speeds (m/s), thrust (m/s^2 at full), the most it
        // turns (rad/s), climb (the steepest it holds, rad)
        std::string kind = "car";
        float vr = 28.0f, cruise = 62.0f, flyTop = 72.0f, stall = 24.0f, thrust = 4.0f, turn = 0.9f, climb = 0.35f;
        // ITS PROPELLER (user 2026-11-12: "make the planes propeler spin off the grid"): its own model, centred on the hub
        // (voxels from the body's middle across / along, up from the ground, as a wheel's); empty = none
        std::string prop;
        float propAcross = 0.0f, propAlong = 0.0f, propUp = 0.0f;
        // (A HELICOPTER is a plane to everything but its flight -- no wheels, no ground box, a propeller: tickHeli,
        //  user 2026-11-20 "let me right click it to use it... make sure the properller works")
        bool plane() const { return kind == "plane" || kind == "heli"; }
        bool heli() const { return kind == "heli"; }
        bool boat() const { return kind == "boat"; }   // (user 2026-11-15: "/boat ... similar to how /car and /plane works")
        // A BOAT'S KEEL (draft_m: how deep it floats -- it runs aground in water shallower than most of it) and ITS SAILS
        // (user 2026-11-15: "have the sail sway in the wind like the trees"): each its own model, its middle, the point it
        // swings about and the axis it swings round -- voxels from the body's middle (across + right, along + aft, up),
        // tools/voxelize_vehicle.py's `sail` lines
        float draft = 0.3f;
        struct Sail { std::string file; float mid[3] = {0, 0, 0}, piv[3] = {0, 0, 0}, axis[3] = {0, 0, 1}; };
        Sail sails[2];
        int nSails = 0;
    } carSpec_;
    int carSailModel_[2] = {-1, -1}, carSailDims_[2][3] = {};
    float sailAngle_[2] = {0.0f, 0.0f}, sailVel_[2] = {0.0f, 0.0f};
    // THE BOAT (user 2026-11-15: "a boat with a wake" -> "let me type /boat to spawn the player in a boat"): on the water
    // only -- it floats at the line, the river's current carries it, a beach or a bank stops it -- and its trail, laid
    // every couple of metres, is the wake the water draws behind it (tracer_.wake, TraceGround's wakeEta). WORLD metres
    // THE SPEED'S DIGITS ROLL (user 2026-11-15: "give the mph speed a animation when it changes numbers ... the number would
    // slide upwards and the new number would slide in place from the bottom"): each place (ones, tens, hundreds, thousands)
    // rolls on its own, an odometer's -- the old digit up and out a pixel row at a time, the new one up from below (down
    // and in from above when it is slowing) -- setStackBadge
    struct MphRoll { char from = ' ', to = ' '; float t = 1.0f; int dir = 1; };
    MphRoll mphRoll_[4];
    int mphRollLast_ = 0;
    double mphRollMs_ = 0.0;
    struct WakePt { double x, z; float speed; double ms; };
    std::vector<WakePt> boatTrail_;
    float boatBobT_ = 0.0f;
    void tickBoat(float dt);
    void publishWake();
    static bool readVehicle(const std::string &path, CarSpec *sp);   // <name>.vehicle over *sp (app_car.cpp)
    int carRearWheelModel_ = -1;
    int carRearWheelSx_ = 0, carRearWheelSy_ = 0, carRearWheelSz_ = 0;
    std::string carScript_;         // /car's held keys ("wa", "s", "-" = none; empty = the keyboard's) -- a test's hands
    int carBodyModel_ = -1, carWheelModel_ = -1;
    int carBodySx_ = 0, carBodySy_ = 0, carBodySz_ = 0, carWheelSx_ = 0, carWheelSy_ = 0, carWheelSz_ = 0;
    void loadCar();                 // the two models and the level's .car (the first tickCar in a level)
    int loadVehicleModel(const std::string &file, const char *what, int *sx, int *sy, int *sz, bool keep);
    bool loadVehicleModels();
    void planeCrash(const Vec3 &vel, const Vec3 &at);
    // THE CAR AS A SOLID TO THE LOOSE BODIES (user 2026-11-14: "when running over life, the chunks clip through the car.
    // have the chunks bounce off the car"): a KINEMATIC box the body's size in the physics scene, put where the body is
    // drawn each frame -- the meat (and any chunk, a log, a chip) it meets bounces off it, and it shoves what it drives
    // into. Cars only: a plane's one box would be mostly air between its wings. carPhysSync(false, ...) takes it out
    int carPhys_ = -1;
    // THE CAR IS A RIGID BODY (user 2026-11-19: "improve the physics of the car.... it moves in the air terribly and
    // interacts with other objects like trees poor. can you make it a rigid body like the meat chunks for example...
    // subject to the same gravity"): yours, in the open world, is a DYNAMIC box in the same PhysX scene as the meat, the
    // logs and the chips -- one gravity (core/physrules.h kGravity), the same solver, its own weight low in it. What
    // holds it up and drives it are its four wheels, each a spring and a damper down to the ground under it and a tyre
    // that grips along and across up to its share of the weight (carRbStep, every solver step). In the air nothing but
    // gravity and what it was turning with; into a tree, a boulder, a house or the hill, the solver's own contact --
    // around it the world it can meet, its own window (World::buildSolidWindow: the trunks, the stones, the ground),
    // rebuilt as it goes. An AI's car keeps the old drive (it is far off, on roads). V2_CAR_RIGID=0: the old car
    int carRb_ = -1, carRbWin_ = -1;
    // THE BODY TAKES DENTS AND THEY HEAL (user 2026-11-19: "when the car crashes... have it have chunks taken out of it...
    // have the chunks heal over time"): a copy of the body's kept voxels with the dent cut out (carDent), meshed off the main
    // thread onto a clone of its model (drawn in its place -- carBodyDrawModel), and each voxel taken put back on its own
    // time (tickCarHurt). Yours only: an AI's vehicle never dents (car_.ai)
    struct CarHurt {
        int base = -1, model = -1;            // (the body model it was cut from; the clone drawn while dented)
        std::vector<uint8_t> vol;             // (the body's voxels as they are now -- flyerVoxels' layout)
        struct Gone { uint32_t idx; uint8_t id; double backMs; };
        std::vector<Gone> gone;               // (what a dent took, and when each comes back)
        std::future<VoxMesh> meshF;
        bool again = false, drawn = false;    // (another mesh asked while one is made; the clone has a mesh to draw)
    } carHurt_;
    void carDent(const Vec3 &dirWorld, float hard);
    void publishCarLights();
    // THE DRIFT MARKS (user 2026-11-19: "add pixelated drift marks when the car skids on the road"): each 10 cm cell of the
    // world grid a sliding tyre crossed on the asphalt, kept (world cells, oldest first, at most kSkidMax) and drawn as ONE
    // mesh of dark squares round an anchor that follows the car -- made off the main thread when they change
    struct SkidMarks {
        std::vector<int64_t> cx, cz;          // (world 10 cm cells, oldest first)
        std::vector<float> y;                 // (each one's ground top, world m above the datum -- local y)
        std::unordered_set<int64_t> have;
        double ax = 0.0, az = 0.0;            // (the anchor, world m: the mesh's middle)
        float ay = 0.0f;
        bool anchored = false, dirty = false, drawn = false;
        int model = -1;
        uint8_t mtl = 0;
        double meshAtMs = 0.0;
        std::future<VoxMesh> meshF;
    } skid_;
    void tickSkidMarks();   // (the headlights' two lights on the road ahead -- tracer_.bulbs, as a torch's)
    void tickCarHurt();
    int carBodyDrawModel() const { return (!car_.ai && carHurt_.drawn && carHurt_.model >= 0 && carHurt_.base == carBodyModel_) ? carHurt_.model : carBodyModel_; }
    int carRbBridgeWin_ = -1;   // (the bridges' barriers in the car's window -- carRbWindow; user 2026-11-19)
    Vec3 carRbWinLo_{0.0f, 0.0f, 0.0f}, carRbWinHi_{0.0f, 0.0f, 0.0f};
    double carRbWinMs_ = -1.0e9;
    Vec3 carRbPos_{0.0f, 0.0f, 0.0f}, carRbVWas_{0.0f, 0.0f, 0.0f};
    bool carRbHave_ = false, carRbGround_ = false;
    float carRbKickTo_ = 0.0f;    // (a boost's kick: the speed it is thrown to, m/s -- the next step)
    float carRbComp_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    // ...DRIVEN BY NVIDIA'S VEHICLE SDK (user 2026-11-20: "switch the car to physX vehcile SDK"): PhysX Vehicle2 on the same
    // body -- an engine, a clutch, a five-speed automatic, four-wheel drive, Ackermann steering, springs with anti-roll
    // bars, tyres that let go as they slide (player/pxcar.h). The ground under its wheels is still ours (carGroundY).
    // V2_CAR_PX=0: the hand-made wheels above (carRbStep's own springs and tyres)
    PxCar carPx_;
    PxCarOut carPxOut_;
    struct CarRbIn { int drive = 0; bool boost = false, drv = false; float spin = 0.0f, accel = 0.0f, top = 1.0f;
                     float flipRoll = 0.0f, flipPitch = 0.0f; } carRbIn_;   // (A / D, W / S: the flip -- carRbStep)
    bool carRbWanted() const;
    void carRbStart();
    void carRbRelease();
    void carRbStep(float h);      // (Physics::preStep: the wheels' springs and tyres, once a solver step)
    void carRbStepPx(float h);    // (...on NVIDIA's Vehicle SDK -- carPx_)
    void carRbSync(float dt);
    std::string carReset();       // (/reset: the vehicle upright on the ground where it is, still -- app_car.cpp)     // (the frame: the body's pose to car_, the impacts, the window)
    void carRbWindow(bool force);
    // THE JET'S TRACERS (user 2026-11-14: "I cant see the bullet and the bullet severely lag the game"): a gun's round is a
    // HIT-SCAN -- the ground along its line found once, the life on it killed once (arrowKill) -- and what you see is a
    // tracer, a 0.3 x 4 m yellow streak (a prop in kCarSlot0 + 5 + i) flying down that line at its speed to where it
    // struck, sparks there. The rifle's simulated rounds stepped 80 times a frame each, through every animal and body
    static constexpr int kJetTracers = 48;
    struct JetTracer { bool on = false; Vec3 from{0, 0, 0}, dir{0, 0, 1}; float t = 0.0f, len = 0.0f, speed = 1000.0f; bool hit = false; };
    JetTracer jetTracers_[kJetTracers];
    int jetTracerModel_ = -1, jetTracerDims_[3] = {0, 0, 0}, jetTracerNext_ = 0;
    void jetShoot(const Vec3 &from, const Vec3 &dir, float speed);
    void tickJetTracers(float dt);
    void publishJetTracer(int i);
    // THE MISSILES (user 2026-11-14: "let me shoot the red and blue missles. with caps"): Caps Lock fires one, the wings
    // in turn, red and blue in turn -- out at the jet's speed, burning to kMissileTopMs straight down its line, a smoke
    // trail behind; where it meets the ground (or a lake, or an animal) it bursts: fire and smoke, and every living thing
    // within kMissileBlastM in pieces (the run-over's shatter). Gone after kMissileLifeS if it meets nothing.
    // Its props: kCarSlot0 + 5 + kJetTracers + i
    static constexpr int kJetMissiles = 4;
    struct JetMissile { bool on = false; Vec3 pos{0, 0, 0}, vel{0, 0, 0}; float age = 0.0f; int kind = 0; };   // (kind: its rail)
    JetMissile jetMissiles_[kJetMissiles];
    // THE F-16'S OWN FOUR (its model's outer stores: a pylon and a wingtip rail each side -- the left pair blue-marked,
    // the right orange-red), cut out of the body as it loads (loadVehicleModel) and hung on the jet as their own props --
    // kCarSlot0 + 5 + kJetTracers + kJetMissiles + k. A rail's missile is the one that flies; it hangs again kRackReloadS
    // later. `right/up/into`: its middle from the body's, m, along the jet's own axes
    static constexpr int kJetRacks = 4;
    struct JetRack { int model = -1, dims[3] = {0, 0, 0}; float right = 0.0f, up = 0.0f, into = 0.0f; bool blue = false; };
    JetRack jetRacks_[kJetRacks];
    int jetRackCount_ = 0;
    void splitJetRacks(VoxModel &mo);
    void prepareJetArms();
    // THE AFTERBURNER (user 2026-11-14: "create a blueish fire our the back of the jet. inside the blue fire let there he a
    // yellow fire"): kJetFlames ragged cones out of the nozzle -- a glowing blue shell (behaviourMtl(5)) with gaps, a yellow
    // core (the sparks' material) inside it -- one drawn a frame in turn, so it flickers; slot kCarSlot0 + 5 + kJetTracers +
    // kJetMissiles + kJetRacks. Lit with the engine, longer at full throttle
    static constexpr int kJetFlames = 4;
    int jetFlameModel_[kJetFlames] = {-1, -1, -1, -1}, jetFlameDims_[kJetFlames][3] = {};
    int jetFlameN_ = 0, jetFlameFrame_ = 0;
    void publishJetFlame(bool show, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into);
    // NVIDIA FLOW'S FIRE AS VOXELS (user 2026-11-14: "I want you to implement nvidia flow for the explosion and the jets fire
    // in the back from the engine"): world/world_wind.h's fire grids, read back as cells -- each explosion's and the
    // afterburner's cells meshed again whenever a new step lands (a model a fire, its mesh replaced) and drawn: [0..2] the
    // explosions where they burn, [3] the afterburner on the jet's nozzle (tickPlane). Slots after the hand-made flame's
    static constexpr int kFireSlots = 4;
    int fireModel_[kFireSlots] = {-1, -1, -1, -1};
    bool fireHas_[kFireSlots] = {};
    float fireCorner_[kFireSlots][3] = {};
    uint64_t fireStep_ = 0;
    void tickFlowFire();
    void publishFireLights();   // ...and the explosions' light on what is round them (2026-11-20)
    void makeFireModels();
    int fireSlot(int k) const { return kCarSlot0 + 5 + kJetTracers + kJetMissiles + kJetRacks + 1 + k; }
    void publishJetRacks(bool show, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into);
    void publishJetMissile(int i);
    int missileLaunchCue_ = -1, explosionCue_ = -1;
    bool missileLoaded_ = false;
    void jetMissile(const Vec3 &from, const Vec3 &vel, int kind);
    void tickJetMissiles(float dt);
    void missileBurst(const Vec3 &at);
    void carPhysSync(bool on, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into);
    double planeSpawnAtMs_ = -1.0;   // --spawn-plane: when the next /plane is due (-1: none) -- tickCar
    bool planeSpawnArmed_ = true;     // ...a spawn (the boot, a respawn) owes one   // the wreck: the body in tree-sized pieces, you dead (app_car.cpp)       // carSpec_'s body + wheels, once a vehicle (vehicleModels_ keeps them)
    struct VehicleModels { int body = -1, bsx = 0, bsy = 0, bsz = 0, wheel = -1, wsx = 0, wsy = 0, wsz = 0, rear = -1, rsx = 0, rsy = 0, rsz = 0,
                           prop = -1, psx = 0, psy = 0, psz = 0; int sail[2] = {-1, -1}, sd[2][3] = {}; };
    int carPropModel_ = -1, carPropSx_ = 0, carPropSy_ = 0, carPropSz_ = 0;
    std::map<std::string, VehicleModels> vehicleModels_;
    std::string spawnVehicle(const std::string &name);   // /car /plane: in front of you, and you in it
    void preloadVehicle(const std::string &name);         // its models made ahead, under the loading screen (no spawn)
    std::string heliToggle();   // /helicopter: the EC135 parked in front of you, or (shown) taken away -- app_console.cpp
    void tickHeli(float dt);    // a helicopter's flight, rotor, camera and draw -- app_car.cpp
    float carGroundY(float x, float z, float nearY, bool water) const;   // the level's floor or the clip ground's top
    void tickPlane(float dt);       // a plane's flight, its camera and its body (from tickCar)
    void carHide();                 // its slots off
    void tickVehicleSound(float dt);   // the engine loops, pitched by rpmHz
    // THE JET'S CANNON (user 2026-11-14: "find a better jet sound for the bullets. high qulaity"): a held "BRRRT" -- a loop of
    // a 30 mm automatic cannon's own crack (Fascinated Sound's MK44, Sonniss GDC 2016) at 55 a second -- while the left
    // button is down, and the round's report rolling away when it is let go (tickPlane)
    vb::Ambience jetGunLoop_;
    int jetGunTailCue_ = -1;
    bool jetGunWas_ = false;
    vb::Ambience vehLow_, vehHigh_;    // the two layers (car: Porsche 911 SC at ~1640 / ~2500 rpm; plane: Cessna low /
                                       // cruise power; the airliner: one 757 drone in vehLow_)
    std::string vehSndKind_;           // which set is open in them
    bool carClick();                // the right button's press: out of the car, or into it when you aim at it
    // your crosshair on a vehicle's box within its reach (carClick's test, app_car.cpp) -- and on the canoe you are out of
    // (the E prompt over it and E's way in -- user 2026-11-28: "when the user has his mouse over the canoe, have a pop up in
    // 3d space above the canoe with has a white circle with the letter e")
    bool vehicleAimed(const Car &cc, const CarSpec &sp, float pad = 0.0f, float reach = -1.0f) const;   // (pad m round its box; reach m, -1 its own)
    bool canoeAimed() const;   // (any vehicle E would board now -- boardAimed() >= 0; the name is the canoe's, where it began)
    // WHICH VEHICLE E BOARDS (user 2026-11-28: "remove the right click function to get in a vehcile. its e now"): 0 your own
    // (car_), 1 + k the AI's k-th, -1 none -- and the point over it the prompt floats at
    int boardAimed() const;
    Vec3 boardPromptAt(int target) const;
    // GETTING INTO THE CANOE, SMOOTHLY (user 2026-11-28: "when getting in the canoe, make the transition smooth, not
    // instant"): 0 -> 1 over the boarding (smoothstep, kBoardMs -- 1 when not boarding), and where your feet were
    float boardBlend() const;
    Vec3 boardFeet() const;
    // E HELD ON THE CANOE (user 2026-11-28: "make it where the user has to hold e for a second to get it. have a led that
    // goes around the e key representing the hold down function"): the key down / up (app_input.cpp), the hold so far
    // (0..1 of kCanoeHoldS, -1 none -- the prompt's LED ring, app_hud.cpp), and its end -- in at a full second (tickCar)
    void canoeHold(bool down);
    float canoeHoldT() const;
    void tickCanoeHold();
    void carEnter();
    void carExit();
    void tickCar(float dt);         // drive and draw it; while you drive, the chase camera (after the walk, app_capture)
    bool carHits(const Vec3 &at, float yaw) const;   // would its box there run into the level?
    // ...OR, IN THE OPEN WORLD, INTO A TREE'S WOOD OR A BOULDER (user 2026-11-12: "give the car hitboxes with trees and
    // rocks") -- the walk's own colliders, gathered round the car (carSolids_)
    bool carHitsWild(const Vec3 &at, float yaw);
    // RAMMING (user 2026-11-16): at speed, a chunk out of what the bumper meets -- see kCarSmashMs (app_car.cpp)
    bool carSmash(float yaw, float dt, bool grind, int vox = 6, bool now = false);   // grind: pushed slowly, it goes on biting (a tree, a
    // boulder); vox the bite's radius in voxels; now: bite this frame whatever the gap (the stuck car's big bite)
    float carSmashT_ = 0.0f;
    Vec3 carHitAt_{0.0f, 0.0f, 0.0f};   // where carHitsWild last met something (its column's foot) -- carSmash bites there
    float carHitTop_ = 0.0f;
    bool carHitHave_ = false;
    float carStuckS_ = 0.0f, carSlipS_ = 0.0f;   // pushed against something this long; let through the wild this long
    void carBlockTrace(const char *why, const Vec3 &at);   // V2_CAR_TRACE: what stopped it
    std::vector<Solid> carSolids_;
    // THE CHASE CAMERA'S DISTANCE, x the vehicle's own cam_m (user 2026-11-17: "let me zoom out of the vehicle with the
    // scroll wheel. the cinema is setup in a similar way"): the wheel steps it 15% a notch, kCarZoomMin..kCarZoomMax
    float carZoom_ = 1.0f;
    static constexpr float kCarZoomMin = 0.5f, kCarZoomMax = 6.0f;
    // RUN OVER (user 2026-11-12: "if I run into life with a car or plane, they instantly break apart into chunks like
    // when they die"): every animal the moving vehicle's box meets, shattered as a kill -- how many
    int vehicleRunsOverLife(float dt);
    Vec3 carForward() const { return Vec3(std::sin(car_.yaw), 0.0f, std::cos(car_.yaw)); }

    // -----------------------------------------------------------------------------
    // THE AI'S VEHICLES (user 2026-11-18: "I want you to add a sailboat to north cascades... without the player having to
    // be in it... let a npc drive it.... same thing for the car.... same thing for the plane... let ai control these
    // vehicles accurately and smoothly and smartely. when I type /boat for example... spawn me in the boat... it will
    // despawn the current boat and spawn my boat... let the jet be the only vehcile thats not automatically in the sky
    // until I press /jet"). Each a whole vehicle of its own, swapped into car_ for its tick -- see app_car.cpp
    // -----------------------------------------------------------------------------
    static constexpr int kAiBoat = 0, kAiCar = 1, kAiPlane = 2;
    // WHICH KIND EACH SLOT HOLDS: 0, 3 and 4 the sailboats (user 2026-11-18: "add 2 more sailboats to the north cascades
    // lake"), 1 the car, 2 the plane
    static int aiSlotKind(int k) { return k == 1 ? kAiCar : k == 2 ? kAiPlane : kAiBoat; }
    struct AiVeh {
        bool on = false;
        double backMs = 0.0;          // (simMs_) not back before this
        Car car;
        CarSpec spec;
        int body = -1, bsx = 0, bsy = 0, bsz = 0, wheel = -1, wsx = 0, wsy = 0, wsz = 0, rear = -1, rsx = 0, rsy = 0, rsz = 0;
        int prop = -1, psx = 0, psy = 0, psz = 0;
        int sail[2] = {-1, -1}, sd[2][3] = {};
        float sailA[2] = {0.0f, 0.0f}, sailV[2] = {0.0f, 0.0f}, bob = 0.0f;
        std::vector<WakePt> trail;
        int phys = -1;
        int rb = -1, rbWin = -1;      // (yours alone has a rigid body -- swapped so an AI's tick never sees yours)
        float stuckS = 0.0f, slipS = 0.0f, smashT = 0.0f, hitTop = 0.0f;
        Vec3 hitAt{0.0f, 0.0f, 0.0f};
        bool hitHave = false;
        int slot0 = 0;
        // ITS MIND: the boat's aim (re-rolled now and then) and the way it picked; the car's road (a segment of clip_.roads,
        // which way along it, and the one it takes after); the plane's way round; and for all, the wheel eased, a look
        // every so often, stuck for how long and backing out for how long
        float goalYaw = 0.0f, pickYaw = 0.0f, ahead = 0.0f, thinkT = 0.0f, steerF = 0.0f, tgtAlt = 0.0f;
        double goalMs = 0.0;
        float stuckT = 0.0f, backT = 0.0f;
        int stucks = 0;
        int edge = -1, nextEdge = -1;
        bool fwd = true, nextFwd = true;
        float orbitDir = 1.0f;
        bool waits = false;           // (a sailboat you took: it waits while yours is out -- the other two sail on)
    };
    AiVeh aiVeh_[kAiVehMax];
    vb::Ambience aiSnd_[kAiVehMax];   // each one's engine, heard by how far it is (none for the sailboat)
    bool aiSndOpen_[kAiVehMax] = {};
    void swapAiVeh(AiVeh &v);
    void tickAiVehicles(float dt);
    bool aiVehiclesHere() const;
    static int aiKindOf(const CarSpec &sp);
    bool aiVehSpawn(int k);
    void aiVehGone(int k, double backS);
    bool aiTakeOver(const CarSpec &sp, Vec3 *at, float *yaw, float *speed, bool *air);   // spawnVehicle: yours in its place
    void aiAdopt();
    // (spawnVehicle takes the AI's one over only for a right click on it -- carClick sets this for its one call; /car /boat
    //  /plane put a new one where you stand -- user 2026-11-18: "when I type /(vehicle) let me spawn the vehicle where Im
    //  standing instead of putting me in one that already exists")
    bool spawnTakesAi_ = false;
    std::vector<Vec3> aiLakeSpots_;   // (the sailboats' lake, WORLD metres -- aiVehSpawn; found once a map)
    bool aiLakeTried_ = false;   // carExit: the vehicle you got out of, the AI's from here (user 2026-11-18: "when I get out of the car....
                      // let the ai take over... let this apply to all vehicles")
    void aiBoatBrain(AiVeh &v, float dt);
    void aiCarBrain(AiVeh &v, float dt);
    void aiPlaneBrain(AiVeh &v, float dt);
    float aiDepth(float x, float z) const;
    // (WHAT THE AI HAS ASKED OF THE GROUND, kept: surfaceAt is ~0.1 ms a call, and the boat's look ahead asked it hundreds
    //  of times a think -- a 2.5 s hitch the moment they came out, 60 ms ones after. The water's depth by its 2 m cell and
    //  the ground's top by its 40 m cell, WORLD-keyed (a re-base leaves them right))
    mutable std::map<int64_t, float> aiDepthMemo_, aiGroundMemo_;
    float aiGroundAt(float x, float z) const;
    float aiBoatFree(const Vec3 &p, float h, float maxD, float step, float need) const;
    float aiGroundAhead(const Vec3 &p, float h, float maxD, float step) const;
    void aiVehSound(int k, float dt);
    // THE ROADS AS A GRAPH (clip_.roads' segments meeting end to end): its nodes (WORLD metres) and each segment's two
    struct AiRoadNode { float x = 0.0f, z = 0.0f; std::vector<int> segs; };
    std::vector<AiRoadNode> aiRoadNode_;
    std::vector<std::array<int, 2>> aiRoadEnds_;
    bool aiRoadsBuilt_ = false;
    int aiMainRoad_ = -1;
    void buildAiRoads();
    void aiRoadNext(int e, bool fwd, int *e2, bool *fwd2) const;
    // -----------------------------------------------------------------------------
    // A CHUNK INTO THE WATER SPLASHES (user 2026-11-18: "when chunks fell into the water.. have them create a splash effect"):
    // each live piece's last height, the slot's piece (by its birth), whether it has splashed; the water's surface by its
    // 1 m cell (NaN dry), kept -- see tickChunkSplashes (app_frame.cpp)
    // -----------------------------------------------------------------------------
    std::vector<float> splashPrevY_;
    std::vector<double> splashBorn_;
    std::vector<uint8_t> splashDone_;
    std::map<int64_t, float> splashSurfMemo_;
    void tickChunkSplashes();
    // -----------------------------------------------------------------------------
    // A BOAT IS STOOD ON (user 2026-11-18: "the player is still clipping through the boat.. the player should be able to stand
    // on the boat"): every boat on the water -- the AI's three, and yours when you are out of it -- as a chain of discs along
    // its hull at its deck (standable) over walls just under it (the hull's sides: not walked through from the water); a
    // boat that moves carries you if you stand on its deck (tickAiVehicles). The walk's (walkWorld)
    // -----------------------------------------------------------------------------
    void vehicleDeckSolids(std::vector<Solid> *out, float reachM) const;
    static float boatDeckM(const CarSpec &sp) { return std::clamp(0.75f * sp.draft, 0.5f, 1.2f); }
    bool onBoatDeck(const Car &c, const CarSpec &sp) const;
    bool onAiBoatDeck() const;   // ...on any of the AI's boats' (the footfalls' wood -- 2026-11-20)
