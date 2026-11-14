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
        bool q = false, e = false;    // ...and Q / E: turn it on the spot (the bus, user 2026-11-12: "controls to move
                                      //  the bus around the map and rotate it")
        bool shown = false;           // its slots drawn last frame
        // /car AND /plane IN THE OPEN WORLD (user 2026-11-12: "let me spawn in a car with /car or a plane with /plane"):
        // spawned in front of you on the clip ground, not a level's -- gone when a level opens
        bool world = false;
        float pitch = 0.0f, roll = 0.0f;   // rad: nose up +, left wing down... (roll + = the right wing up)
        float vy = 0.0f;              // m/s: a car off a drop, a plane under its stall speed
        float throttle = 0.0f;        // a plane's, 0..1 (W / S)
        bool air = false;             // a plane off the ground
        float rpmHz = 0.0f;           // the engine note's fundamental the sound follows (tickVehicleSound)
        float propAngle = 0.0f;       // the propeller's turn, rad -- smooth, off the voxel grid
        float propRps = 0.0f;         // ...and how fast it turns (spools with the throttle)
        Vec3 trailAt{0.0f, 0.0f, 0.0f};   // the plane's tail last frame -- the smoke trail is laid from here (tickPlane)
        bool trailHave = false;
        float trailAcc = 0.0f;        // smoke voxels owed (a fraction carried frame to frame)
        Vec3 tipAt[2];                // the wing tips last frame (left, right) -- their one-voxel smoke (tickPlane)
        bool tipHave = false;
    } car_;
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
        bool plane() const { return kind == "plane"; }
    } carSpec_;
    static bool readVehicle(const std::string &path, CarSpec *sp);   // <name>.vehicle over *sp (app_car.cpp)
    int carRearWheelModel_ = -1;
    int carRearWheelSx_ = 0, carRearWheelSy_ = 0, carRearWheelSz_ = 0;
    std::string carScript_;         // /car's held keys ("wa", "s", "-" = none; empty = the keyboard's) -- a test's hands
    int carBodyModel_ = -1, carWheelModel_ = -1;
    int carBodySx_ = 0, carBodySy_ = 0, carBodySz_ = 0, carWheelSx_ = 0, carWheelSy_ = 0, carWheelSz_ = 0;
    void loadCar();                 // the two models and the level's .car (the first tickCar in a level)
    int loadVehicleModel(const std::string &file, const char *what, int *sx, int *sy, int *sz, bool keep);
    bool loadVehicleModels();
    void planeCrash(const Vec3 &vel, const Vec3 &at);   // the wreck: the body in tree-sized pieces, you dead (app_car.cpp)       // carSpec_'s body + wheels, once a vehicle (vehicleModels_ keeps them)
    struct VehicleModels { int body = -1, bsx = 0, bsy = 0, bsz = 0, wheel = -1, wsx = 0, wsy = 0, wsz = 0, rear = -1, rsx = 0, rsy = 0, rsz = 0,
                           prop = -1, psx = 0, psy = 0, psz = 0; };
    int carPropModel_ = -1, carPropSx_ = 0, carPropSy_ = 0, carPropSz_ = 0;
    std::map<std::string, VehicleModels> vehicleModels_;
    std::string spawnVehicle(const std::string &name);   // /car /plane: in front of you, and you in it
    float carGroundY(float x, float z, float nearY, bool water) const;   // the level's floor or the clip ground's top
    void tickPlane(float dt);       // a plane's flight, its camera and its body (from tickCar)
    void carHide();                 // its slots off
    void tickVehicleSound(float dt);   // the engine loops, pitched by rpmHz
    vb::Ambience vehLow_, vehHigh_;    // the two layers (car: Porsche 911 SC at ~1640 / ~2500 rpm; plane: Cessna low /
                                       // cruise power; the airliner: one 757 drone in vehLow_)
    std::string vehSndKind_;           // which set is open in them
    bool carClick();                // the right button's press: out of the car, or into it when you aim at it
    void carEnter();
    void carExit();
    void tickCar(float dt);         // drive and draw it; while you drive, the chase camera (after the walk, app_capture)
    bool carHits(const Vec3 &at, float yaw) const;   // would its box there run into the level?
    // ...OR, IN THE OPEN WORLD, INTO A TREE'S WOOD OR A BOULDER (user 2026-11-12: "give the car hitboxes with trees and
    // rocks") -- the walk's own colliders, gathered round the car (carSolids_)
    bool carHitsWild(const Vec3 &at, float yaw);
    std::vector<Solid> carSolids_;
    // RUN OVER (user 2026-11-12: "if I run into life with a car or plane, they instantly break apart into chunks like
    // when they die"): every animal the moving vehicle's box meets, shattered as a kill -- how many
    int vehicleRunsOverLife(float dt);
    Vec3 carForward() const { return Vec3(std::sin(car_.yaw), 0.0f, std::cos(car_.yaw)); }
