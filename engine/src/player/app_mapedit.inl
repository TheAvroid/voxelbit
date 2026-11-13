// app_mapedit.inl
//
// #included INSIDE the body of ForestApp (world/app_ground.inl, after app_car.inl). Not a standalone header and has no
// include guard. The bodies are in player/app_mapedit.cpp.
//
// THE MAP EDITOR (fps.bat, user 2026-11-12: "make fps.bat designed to be a level editor when pressing a certain key. it
// takes me out of the gameplay element and puts me into map design mode where I can select objects, and move them around
// the map and rotate them"). [Tab] in a level turns it on and off -- deliberately NOT on the keybind list.
//
// In it: you FLY (WASD, Space up, Ctrl down, the wheel sets the speed while nothing is held), no gun, no shots. The
// crosshair names what it is on. LEFT CLICK picks an object up -- it rides the crosshair over the floor -- and left click
// again sets it down; RIGHT CLICK puts it back where it was. While held: the WHEEL turns it 15 degrees a notch, Q / E turn
// it smoothly. [1]-[9] make a new one from the catalog (<level dir>/editor.txt), already in hand. [Delete] / [Backspace]
// remove the held or aimed-at one. Ctrl+Z undoes the last change.
//
// THE OBJECTS ARE THE LEVEL'S: <level>.props beside the .vox ("kind map x z yawdeg", metres from that map's corner),
// written on every change, read when the level first ticks -- they are there in play as well, drawn in kEditSlots. The
// level's car (the bus) is one of them to the editor: picked up and turned like the rest, written back to <level>.car.
// They have no collider yet: you walk and shoot through them.
// -----------------------------------------------------------------------------
    struct EditKind {
        std::string name, file;
        int model = -1, sx = 0, sy = 0, sz = 0;   // (loaded the first time one is needed)
        bool tried = false;
    };
    struct EditObj {
        int kind = 0;
        Vec3 pos{0.0f, 0.0f, 0.0f};   // the floor under its middle (local metres)
        float yaw = 0.0f;             // forward = (sin yaw, 0, cos yaw)
    };
    struct EditSnap {
        std::vector<EditObj> objs;
        Vec3 carPos{0.0f, 0.0f, 0.0f};
        float carYaw = 0.0f;
    };
    static constexpr int kEditNone = -1, kEditCar = -2;   // (editHeld_ / editHover_: nothing, or the level's car)
    bool editOn_ = false;
    bool editTried_ = false;               // the catalog and the .props read
    std::vector<EditKind> editKinds_;
    std::vector<EditObj> editObjs_;
    std::vector<EditSnap> editUndo_;
    int editHeld_ = kEditNone, editHover_ = kEditNone;
    Vec3 editHeldWasPos_{0.0f, 0.0f, 0.0f};
    float editHeldWasYaw_ = 0.0f;
    bool editHeldNew_ = false;             // the held one was made from the catalog this pick (right click removes it)
    Vec3 editGrabOff_{0.0f, 0.0f, 0.0f};   // where it sat from the point the crosshair took it by
    float editGrabD_ = 6.0f;               // ...and how far ahead of you (level) that point was: it is CARRIED there
    int editShownN_ = 0;                   // slots drawn last frame
    float editFlyMulWas_ = 1.0f;
    std::string editNote_;
    double editNoteAtMs_ = -1e12;
    void loadEditor();                     // the catalog and <level>.props (the first tick in a level)
    void saveEditor();                     // <level>.props and <level>.car
    bool editLoadKind(int k);
    void toggleEditor();
    bool editKey(const Falcor::KeyboardEvent &e);   // the editor's keys (and Tab) -- true: taken
    bool editMouse(const Falcor::MouseEvent &e);    // its buttons and wheel while it is on -- true: taken
    void tickEditor(float dt);             // the held one follows the crosshair; every object drawn (in play too)
    void drawEditorHud(Gui *pGui, float cw, float ch);
    bool editAim(Vec3 *floor) const;       // the crosshair's point on the level's floor
    int editPick(float *tOut = nullptr) const;   // the object the crosshair is on (kEditCar, an index, or kEditNone)
    bool editDragAim(Vec3 *at) const;      // where the held one's grab point is carried to: editGrabD_ ahead along your look
    void editSnap();                       // the state before a change, for Ctrl+Z
    void editSay(const std::string &s);
    EditObj *editObjAt(int i);             // (nullptr for the car / none)
    std::string editLevelBase() const;     // V2_LEVEL_VOX less its extension

    // THEIR HITBOXES (user 2026-11-12: "give the bus hitbox. everything should have a hitbox on fps.bat"): each object's
    // model voxels, turned to its yaw and laid into a WORLD-AXIS grid (a Solid only turns by quarter turns), so the walk,
    // the rounds and the car meet the voxels themselves -- a bus you walk into by its doors and stand in, a barrel that
    // stops a round. Built when one is set down (and every frame the car moves); a held one has none (the editor flies
    // through everything). editSolids adds them beside the level's solid (app_ground.cpp: walkWorld, walkWorldRound).
    struct EditCollider {
        std::vector<uint8_t> vol;          // x + z*sx + y*sx*sz, the model's own material ids
        std::vector<int16_t> col;          // a column's top voxel + 1 (0: empty)
        int sx = 0, sy = 0, sz = 0;
        float tx = 0.0f, tz = 0.0f, baseY = 0.0f;   // the grid's corner (local metres) and its row zero
        int model = -1;
        Vec3 pos{0.0f, 0.0f, 0.0f};
        float yaw = 1e9f;
        bool ok = false;
    };
    std::vector<EditCollider> editCol_;    // one an object (index for index with editObjs_)
    EditCollider carCol_;                  // the level's car
    void editBuildCollider(EditCollider *c, int model, int msx, int msy, int msz, const Vec3 &pos, float yaw, float bottomY);
    void editRefreshColliders();           // (tickEditor, once a frame: rebuilt only what moved)
    void editSolids(std::vector<Solid> *out, float reachM, const Vec3 &at, bool withCar) const;
    bool editSolidAtM(const Vec3 &p, bool withCar) const;
