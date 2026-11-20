// ---------------------------------------------------------------------------
// Crosshair.ps.slang -- the mark in the middle of the screen. v2's, ported.
//
// THE MARK INVERTS THE FRAME UNDER IT rather than being drawn in a colour, and
// that is the whole design. A white crosshair goes blind against a bright sky,
// a white flower or a sunlit trunk, which in this world is most of what you
// would be pointing at; `1 - backdrop` is visible against all three, and
// against itself. There is no backdrop it can match.
//
// v2 got this from glLogicOp(GL_XOR) against white on a fixed-function
// pipeline, because on eight-bit channels XOR with white IS a bitwise NOT.
// There is no logic-op state here and none is needed: a blend of
// OneMinusDstColor against a source of pure white is `1 * (1 - dst)`, which is
// the same pixels through the ordinary blender. See makeCrosshair() in app.h.
//
// WHERE IT RUNS IS LOAD-BEARING, and it runs on the WINDOW's own pixels, after
// the frame has been blitted there. Three things follow, and all three are the
// reason:
//
//   IT IS NEVER FED TO THE DENOISER. Ray Reconstruction is a temporal model; a
//   mark drawn before it would be taken for part of the scene and would ghost
//   across the screen as the camera turned.
//
//   IT IS ALWAYS 32 PIXELS. Drawn into the traced frame it would be stretched
//   with it, so dropping the Resolution slider to 50% would leave a soft,
//   oversized cross -- exactly in the setting where the picture is already
//   softer and the mark is needed most.
//
//   IT SITS UNDER THE MENU, because Falcor draws the GUI after onFrameRender.
//   Moot in practice: the mark is hidden while the menu is up, since the
//   settings panel owns the middle of the screen.
// ---------------------------------------------------------------------------

cbuffer gCrossCB
{
    // The framebuffer size in pixels. Passed in rather than derived from the
    // texture coordinate, because the centre has to land ON a pixel and a
    // divide would put it half a pixel off at odd resolutions.
    float2 gSize;
    float gArm;   // the RING's outer radius: 12 px at 1080p (a bar's half length while it was a cross)
    float gHalf;  // half the ring's line: 1.5 px at 1080p, so 3 through
};

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    // A RING NOW, NOT A CROSS (user 2026-11-19: "also make the cursor in game the circle as well" -- the menu pointer's
    // ring, ForestApp::menuRingCursor): still inverting what is under it, and with a SMOOTH edge -- the line's coverage
    // of the pixel (`cov`, 0..1) is what the blend inverts by, so an edge pixel goes part way: the blend is
    // src x (1 - dst) + dst x (1 - src), which with src = cov is dst + cov x (1 - 2 dst) -- the backdrop at 0, its inverse
    // at 1 (makeCrosshair). The cross's test is kept below, unused
    {
        const float d = length(posH.xy - gSize * 0.5f);
        const float cov = saturate(gHalf + 0.5f - abs(d - (gArm - gHalf)));
        if (cov <= 0.0f)
            discard;
        return float4(cov, cov, cov, 1.0f);
    }

    // Distance from the centre, folded into one quadrant: the plus is
    // symmetric, so one comparison per axis does all four arms.
    const float2 p = abs(posH.xy - gSize * 0.5f);

    // The union of the two bars. v2 had to emit the vertical as a stub above
    // and one below, because XOR applied twice to the shared centre punched a
    // hole clean through the middle of the mark. Here the test is a boolean and
    // the inversion happens once, so the overlap is free.
    const bool inside = (p.x < gArm && p.y < gHalf) || (p.y < gArm && p.x < gHalf);
    if (!inside)
        discard;

    // White. The blend state turns it into one minus what is already there.
    return float4(1.0f, 1.0f, 1.0f, 1.0f);
}
