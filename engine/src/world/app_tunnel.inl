// app_tunnel.inl
//
// Lifted out of app.h's way: #included INSIDE the body of ForestApp (world/app_ground.inl, after app_cave.inl). Not a
// standalone header and has no include guard. The bodies are in world/app_tunnel.cpp.
//
// Contents: THE ROAD TUNNELS (user 2026-11-14: "theres a tunnel, but its painted. create an actual tunnel through the
// mountains where the roads are supposed to go. make this a rule in the terrain generation. detect cave entrances where
// roads meet and create tunnels").
// -----------------------------------------------------------------------------
    // THE RULE: every drivable road OpenStreetMap tags a tunnel is one (tools/osm_tunnels.py bakes their centrelines into
    // <map>.vbtunnels -> ClipGround::tunnels; the asphalt stops at their portals). The one within kTunnelNearM of you is
    // dug out of the ground with the caves' own machinery (one hollow at a time: a live cave keeps it):
    //   * its FLOOR on a grade between the road just outside its two portals (the DEM there -- osm_roads.py graded it);
    //   * an ARCHED BORE over it, kTunnelWallM of wall rising to the line's crown at the middle, `width` across;
    //   * where the hill over a column holds at least kTunnelCoverM of rock, the bore is a HOLLOW in it (ClipGround's
    //     hollow -- the ground tracer draws its rock, the spans' runs as a cave's: gClip19); where it holds less (the
    //     portals' approaches) the column is DUG down to the floor -- an open cut into the hill (carveColumns, undone);
    //   * the walk inside stands on the floor (setWalkCut, on only while you are in it); a car rides it (carGroundY).
    // Leaving past kTunnelFarM puts the ground back. V2_NO_TUNNELS=1: none.
    static constexpr float kTunnelNearM = 320.0f, kTunnelFarM = 460.0f;
    static constexpr float kTunnelWallM = 4.6f, kTunnelCoverM = 1.6f;
    struct TunnelLive {
        int idx = -1;                     // ClipGround::tunnels' index (-1: none dug)
        int64_t i0 = 0, j0 = 0;           // its box, WORLD columns
        int w = 0, d = 0;
        std::vector<uint8_t> kind;        // a column: 0 the hill as it is, 1 the bore's hollow, 2 the open cut
        std::vector<int32_t> floorV, roofV;   // ...its floor's top and roof, voxels above the datum
        std::vector<std::pair<uint64_t, int64_t>> undo;   // the cut's columns as they were (uncarveColumns)
        bool inside = false;
        double floor0V = 0.0, floor1V = 0.0, crownM = 0.0, halfM = 0.0;   // (its floor at each mouth, its crown, half width)
    };
    TunnelLive tunnel_;
    double tunnelCheckMs_ = -1e9;
    void tickTunnels();                                  // each frame (app_capture, beside tickCaves)
    bool tunnelLoad(int idx);
    void tunnelUnload();
    // a road tunnel's floor under LOCAL (x, z), its top's local y in *y -- when the point is in the dug one's bore and
    // `nearY` is under its roof (a car in it rides the floor, not the hill's top over it)
    bool tunnelFloorAt(float x, float z, float nearY, float *y) const;
