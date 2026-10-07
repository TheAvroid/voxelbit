// ---------------------------------------------------------------------------
// SurfSim.cs.slang -- the water near the eye as a real wave model (water v4).
//
// (2026-10-06, user: "I want realisitic voxelized waves that brush against
// the shore like natural waves do. then add the foam" and "the ocean waves are
// different then lake waves, and a pond is still".)
//
// The extended Boussinesq equations of Celeris (Tavakkol & Lynett; the MIT
// WebGPU edition, github.com/cwedk/celeris -- see the `license` file), ported
// pass for pass from its WGSL: a hybrid finite-volume / finite-difference
// scheme with a moving shoreline, so the waves feel the real bed -- they slow
// and steepen in the shallows, turn to face the beach, break (Kennedy's
// eddy-viscosity model) and run up the sand and back. Its turbulence scalar is
// the foam. The state is eta (the surface, metres above the domain's still
// line, the "datum"), P and Q (the depth-integrated flow, m^2/s) and the foam.
// render/surfsim.h drives it; shaders/WaterGrid.cs.slang lays it on the 10 cm
// columns.
//
// What differs from Celeris: the tridiagonal solve is one dispatch a direction
// (parallel cyclic reduction in group-shared memory, not a pass per level);
// Pass0 is folded into the fluxes; waves come in through a RELAXATION ZONE
// round the edge (the sea state's components, render/surfsim.h) rather than
// a wavemaker on one side; the domain moves with the eye (`shift`).
// ---------------------------------------------------------------------------

#ifndef SURF_N
#define SURF_N 512
#endif

static const float kG = 9.81f;
static const int kMaxWaves = 16;

cbuffer SurfCB
{
    int gN;              // cells a side
    float gDx;           // metres a cell
    float gDt;           // seconds a step
    float gTime;         // the model's clock (wrapped), for the breaking model's ages
    float2 gOrigin;      // the domain's corner, world metres
    int gPred;           // 1 predictor, 2 corrector
    int gWaves;          // the sea state's components in gWave
    float gBcoef;        // dispersion parameter, 1/15
    float gDelta;        // the depth a cell counts as dry under
    float gEps;          // delta^2
    float gBaseDepth;    // the depth the limiter ramps against
    float gTwoTheta;     // 2 x the minmod theta
    float gFoamDecay;    // foam's decay, 1/s
    float gFoamDisp;     // foam's spreading, m^2/s
    float gDmax;         // the deepest the model's bed goes (render/surfsim.h)
    float gDeltaBreak;   // breaking eddy-viscosity coefficient
    float gTStar;        // how long breaking takes to develop, x sqrt(h/g)
    float gDzdtI;        // breaking starts when deta/dt passes this x sqrt(gh)
    float gDzdtF;        //   and stops under this
    int gRelax;          // the relaxation zone's width, cells
    int2 gShift;         // shift: cells the domain moved
    int gShiftMode;      // shift: 0 history (zeros), 1 water state
    float gInfil;        // how fast dry sand drinks the swash, m/s
    float4 gWave[kMaxWaves];   // amplitude m, omega rad/s, direction rad, phase at gTime rad
};

Texture2D<float4> gState;      // eta, P, Q, foam
Texture2D<float4> gBottom;     // bed at the north face, east face, centre; near-dry +99 / -99
Texture2D<float4> gH;          // face depths     N, E, S, W
Texture2D<float4> gU;          // face u
Texture2D<float4> gV;          // face v
Texture2D<float4> gC;          // face foam
Texture2D<float4> gXFlux;      // flux through the east face
Texture2D<float4> gYFlux;      // flux through the north face
Texture2D<float4> gBreak;      // breaking: start time, nu, B, 0
Texture2D<float4> gDiss;       // nu dP/dx, nu dP/dy, nu dQ/dx, nu dQ/dy
Texture2D<float4> gDudt;       // the last step's d/dt (x = deta/dt)
Texture2D<float4> gOld;        // d/dt one step back
Texture2D<float4> gOldOld;     //   two steps back
Texture2D<float4> gPredicted;  //   the predictor's, this step
Texture2D<float4> gFGOldOld;   // F*, G* two steps back (y, z)
Texture2D<float4> gUVStar;     // the integrated state: eta, U*, V*, foam
Texture2D<float4> gCoef;       // tridiagonal a, b, c
RWTexture2D<float4> gOut0;
RWTexture2D<float4> gOut1;
RWTexture2D<float4> gOut2;
RWTexture2D<float4> gOut3;

int2 clampIdx(int2 i) { return clamp(i, int2(0, 0), int2(gN - 1, gN - 1)); }

// ---------------------------------------------------------------------------
// THE SEA STATE coming in: the sum of the components, linear theory at depth d
// (Celeris's sineWave, phases taken against world metres so the field does not
// jump when the domain moves)
float3 incident(float2 pw, float d)
{
    float3 r = float3(0.0f);
    const float dd = clamp(d, 0.3f, gDmax);
    for (int w = 0; w < gWaves; ++w)
    {
        const float4 c = gWave[w];
        const float om = c.y;
        const float k = om * om / (kG * sqrt(tanh(om * om * dd / kG)));
        const float2 dir = float2(cos(c.z), sin(c.z));
        const float eta = c.x * sin(c.w - k * dot(dir, pw));
        const float speed = kG * eta / ((om / k) * k) * tanh(k * dd);
        r += float3(eta, speed * dir.x, speed * dir.y);
    }
    return r;
}

// the still water a cell holds, or its bare bed if it stands above the line
float4 stillAt(float B) { return float4(max(0.0f, B), 0.0f, 0.0f, 0.0f); }

// ---------------------------------------------------------------------------
// PASS 1: each cell's four face values (minmod reconstruction, Celeris Pass1)
float minMod(float a, float b, float c)
{
    if (a > 0.0f && b > 0.0f && c > 0.0f) return min(min(a, b), c);
    if (a < 0.0f && b < 0.0f && c < 0.0f) return max(max(a, b), c);
    return 0.0f;
}
float2 reconstruct(float west, float here, float east, float tt)
{
    const float g = 0.25f * minMod(tt * (here - west), east - west, tt * (east - here));
    return float2(here - g, here + g);
}

[numthreads(16, 16, 1)]
void faces(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    const int2 r = clampIdx(idx + int2(1, 0)), u = clampIdx(idx + int2(0, 1));
    const int2 l = clampIdx(idx - int2(1, 0)), dn = clampIdx(idx - int2(0, 1));
    const float4 sH = gState[idx], sS = gState[dn], sN = gState[u], sW = gState[l], sE = gState[r];
    const float bH = gBottom[idx].z, bS = gBottom[dn].z, bN = gBottom[u].z, bW = gBottom[l].z, bE = gBottom[r].z;
    const float hH = sH.x - bH, hS = sS.x - bS, hN = sN.x - bN, hW = sW.x - bW, hE = sE.x - bE;
    if (hH <= gDelta && hN <= gDelta && hE <= gDelta && hS <= gDelta && hW <= gDelta)
    {
        gOut0[idx] = float4(0.0f);
        gOut1[idx] = float4(0.0f);
        gOut2[idx] = float4(0.0f);
        gOut3[idx] = float4(0.0f);
        return;
    }
    const float4 B = float4(gBottom[idx].xy, gBottom[dn].x, gBottom[l].y);
    float4 dBmax = float4(0.0f);
    const float wetdry = min(hH, min(hS, min(hN, min(hW, hE))));
    const float ramp = saturate(wetdry / (0.02f * gBaseDepth));
    const float tt = gTwoTheta * ramp + 2.0f * (1.0f - ramp);
    if (wetdry <= gEps) dBmax = 0.5f * float4(abs(bH - bN), abs(bH - bE), abs(bH - bS), abs(bH - bW));

    const float2 wwy = reconstruct(sW.x, sH.x, sE.x, tt), huwy = reconstruct(sW.y, sH.y, sE.y, tt);
    const float2 hvwy = reconstruct(sW.z, sH.z, sE.z, tt), hcwy = reconstruct(sW.w, sH.w, sE.w, tt);
    const float2 wzx = reconstruct(sS.x, sH.x, sN.x, tt), huzx = reconstruct(sS.y, sH.y, sN.y, tt);
    const float2 hvzx = reconstruct(sS.z, sH.z, sN.z, tt), hczx = reconstruct(sS.w, sH.w, sN.w, tt);
    const float4 w = float4(wzx.y, wwy.y, wzx.x, wwy.x);
    const float4 h = max(w - B, float4(0.0f));
    const float4 hu = float4(huzx.y, huwy.y, huzx.x, huwy.x);
    const float4 hv = float4(hvzx.y, hvwy.y, hvzx.x, hvwy.x);
    const float4 hc = float4(hczx.y, hcwy.y, hczx.x, hcwy.x);
    const float4 h2 = h * h;
    const float4 epsC = max(float4(gEps), dBmax);
    const float4 byH = 2.0f * h / (h2 + max(h2, epsC));
    float4 uu = byH * hu, vv = byH * hv;
    const float4 cc = byH * hc;
    // the Froude limiter: no flow faster than three times its wave speed
    const float4 Fr = sqrt(uu * uu + vv * vv) / sqrt(kG / max(byH, float4(1e-6f)));
    const float frMax = max(max(Fr.x, Fr.y), max(Fr.z, Fr.w));
    const float slope = max(abs(bE - bW), abs(bN - bS)) / (2.0f * gDx);
    const float frAllowed = 3.0f / max(1.0f, slope);
    if (frMax > frAllowed)
    {
        uu *= frAllowed / frMax;
        vv *= frAllowed / frMax;
    }
    gOut0[idx] = h;
    gOut1[idx] = uu;
    gOut2[idx] = vv;
    gOut3[idx] = cc;
}

// ---------------------------------------------------------------------------
// PASS 2: the fluxes through each cell's east and north faces (central-upwind,
// Celeris Pass2, its Pass0 folded in)
float numFlux(float ap, float am, float Fp, float Fm, float dU)
{
    return ap - am != 0.0f ? (ap * Fm - am * Fp + ap * am * dU) / (ap - am) : 0.0f;
}

[numthreads(16, 16, 1)]
void fluxes(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    const int2 r = clampIdx(idx + int2(1, 0)), u = clampIdx(idx + int2(0, 1));
    const int2 l = clampIdx(idx - int2(1, 0)), dn = clampIdx(idx - int2(0, 1));
    // Pass0: the neighbours' depths
    const float minH = min(min(gState[u].x - gBottom[u].z, gState[r].x - gBottom[r].z),
                           min(gState[dn].x - gBottom[dn].z, gState[l].x - gBottom[l].z));
    const float2 hHere = gH[idx].xy;
    const float hWE = gH[r].w, hSN = gH[u].z;
    const float2 uHere = gU[idx].xy;
    const float uWE = gU[r].w, uSN = gU[u].z;
    const float2 vHere = gV[idx].xy;
    const float vWE = gV[r].w, vSN = gV[u].z;
    const float2 cHere = gC[idx].xy;
    const float cWE = gC[r].w, cSN = gC[u].z;
    const float2 cNE = sqrt(kG * hHere);
    const float cW = sqrt(kG * hWE), cS = sqrt(kG * hSN);
    const float ap = max(max(uHere.y + cNE.y, uWE + cW), 0.0f);
    const float am = min(min(uHere.y - cNE.y, uWE - cW), 0.0f);
    const float bp = max(max(vHere.x + cNE.x, vSN + cS), 0.0f);
    const float bm = min(min(vHere.x - cNE.x, vSN - cS), 0.0f);
    float phix = 0.5f, phiy = 0.5f;
    float massX = hWE - hHere.y, massY = hSN - hHere.x;
    if (minH <= gDelta)
    {
        massX = 0.0f;
        massY = 0.0f;
        phix = 1.0f;
        phiy = 1.0f;
    }
    gOut0[idx] = float4(numFlux(ap, am, hWE * uWE, hHere.y * uHere.y, massX),
                        numFlux(ap, am, hWE * uWE * uWE, hHere.y * uHere.y * uHere.y, hWE * uWE - hHere.y * uHere.y),
                        numFlux(ap, am, hWE * uWE * vWE, hHere.y * uHere.y * vHere.y, hWE * vWE - hHere.y * vHere.y),
                        numFlux(ap, am, hWE * uWE * cWE, hHere.y * uHere.y * cHere.y, phix * (hWE * cWE - hHere.y * cHere.y)));
    gOut1[idx] = float4(numFlux(bp, bm, hSN * vSN, hHere.x * vHere.x, massY),
                        numFlux(bp, bm, hSN * uSN * vSN, hHere.x * uHere.x * vHere.x, hSN * uSN - hHere.x * uHere.x),
                        numFlux(bp, bm, hSN * vSN * vSN, hHere.x * vHere.x * vHere.x, hSN * vSN - hHere.x * vHere.x),
                        numFlux(bp, bm, hSN * cSN * vSN, hHere.x * cHere.x * vHere.x, phiy * (hSN * cSN - hHere.x * cHere.x)));
}

// ---------------------------------------------------------------------------
// BREAKING (Kennedy et al., Celeris Pass_Breaking): a crest whose surface rises
// faster than a share of its wave speed is breaking; it then carries an eddy
// viscosity that takes the energy out of it
[numthreads(16, 16, 1)]
void breaking(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    const int2 l = clampIdx(idx - int2(1, 0)), r = clampIdx(idx + int2(1, 0));
    const int2 dn = clampIdx(idx - int2(0, 1)), u = clampIdx(idx + int2(0, 1));
    const int2 ul = clampIdx(idx + int2(-1, 1)), ur = clampIdx(idx + int2(1, 1));
    const int2 dl = clampIdx(idx + int2(-1, -1)), dr = clampIdx(idx + int2(1, -1));
    const float P = gState[idx].y, Q = gState[idx].z;
    float tHere = gBreak[idx].x;
    float t1, t2, t3;
    if (abs(P) > abs(Q))
    {
        const int2 a = P > 0.0f ? l : r, b = P > 0.0f ? ul : ur, c = P > 0.0f ? dl : dr;
        t1 = gBreak[a].x;
        t2 = gBreak[b].x;
        t3 = gBreak[c].x;
    }
    else
    {
        const int2 a = Q > 0.0f ? dn : u, b = Q > 0.0f ? dr : ur, c = Q > 0.0f ? dl : ul;
        t1 = gBreak[a].x;
        t2 = gBreak[b].x;
        t3 = gBreak[c].x;
    }
    tHere = max(tHere, max(t1, max(t2, t3)));
    const float dPdx = (gXFlux[idx].x - gXFlux[l].x) / gDx;
    const float dPdy = 0.5f * (gState[u].y - gState[dn].y) / gDx;
    const float dQdx = 0.5f * (gState[r].z - gState[l].z) / gDx;
    const float dQdy = (gYFlux[idx].x - gYFlux[dn].x) / gDx;
    const float detadt = gDudt[idx].x;
    const float h = max(gState[idx].x - gBottom[idx].z, 0.0f);
    const float c = sqrt(kG * h);
    const float Tstar = gTStar * sqrt(h / kG);
    const float dzI = gDzdtI * c, dzF = gDzdtF * c;
    float dz;
    if (tHere <= gDt) dz = dzI;
    else if (gTime - tHere <= Tstar) dz = dzI + (gTime - tHere) / max(Tstar, 1e-6f) * (dzF - dzI);
    else dz = dzF;
    float Bb = 0.0f;
    if (h <= gDelta || detadt < dz) tHere = 0.0f;   // (a dry cell is not breaking: Celeris took a NaN there)
    else
    {
        Bb = detadt > 2.0f * dz ? 1.0f : detadt / max(dz, 1e-6f) - 1.0f;
        if (tHere <= gDt) tHere = gTime;
    }
    const float nu = min(gDx * gDx / gDt, Bb * gDeltaBreak * h * detadt);
    gOut0[idx] = float4(nu * dPdx, nu * dPdy, nu * dQdx, nu * dQdy);
    gOut1[idx] = float4(tHere, nu, Bb, 0.0f);
}

// ---------------------------------------------------------------------------
// PASS 3: the step (Celeris Pass3_Bous) -- flux divergence, the surface slope,
// the dispersive terms where the water is deep enough, breaking, foam; Adams-
// Bashforth predictor / Adams-Moulton corrector on the integrated state U*
[numthreads(16, 16, 1)]
void advance(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    if (idx.x >= gN - 2 || idx.y >= gN - 2 || idx.x <= 1 || idx.y <= 1)
    {
        gOut0[idx] = gUVStar[idx];   // the edge cells are the boundary's
        gOut1[idx] = float4(0.0f);
        gOut2[idx] = float4(0.0f);
        return;
    }
    const int2 l = idx - int2(1, 0), r = idx + int2(1, 0), dn = idx - int2(0, 1), u = idx + int2(0, 1);
    const int2 ul = idx + int2(-1, 1), ur = idx + int2(1, 1), dl = idx + int2(-1, -1), dr = idx + int2(1, -1);
    const float4 bHere = gBottom[idx];
    const float B = bHere.z;
    const float4 s = gState[idx];
    const float4 suv = gUVStar[idx];
    const float h = s.x - B;
    const float bS = gBottom[dn].z, bN = gBottom[u].z, bW = gBottom[l].z, bE = gBottom[r].z;
    const float eW = gState[l].x, eE = gState[r].x, eS = gState[dn].x, eN = gState[u].x;
    const float hW = eW - bW, hE = eE - bE, hN = eN - bN, hS = eS - bS;
    if (h <= gDelta && hN <= gDelta && hE <= gDelta && hS <= gDelta && hW <= gDelta)
    {
        gOut0[idx] = float4(s.x, 0.0f, 0.0f, 0.0f);
        gOut1[idx] = float4(0.0f);
        gOut2[idx] = float4(0.0f);
        return;
    }
    const float4 hMin = float4(min(h, hN), min(h, hE), min(h, hS), min(h, hW));
    const float nearDry = bHere.w;
    const float4 xfH = gXFlux[idx], xfW = gXFlux[l], yfH = gYFlux[idx], yfS = gYFlux[dn];
    float detadx = 0.5f * (eE - eW) / gDx;
    float detady = 0.5f * (eN - eS) / gDx;
    float Fs = 0.0f, Gs = 0.0f, P1x = 0.0f, P2x = 0.0f, P1y = 0.0f, P2y = 0.0f;
    const float d = -B;
    if (nearDry > 0.0f)
    {
        // DISPERSION: only away from any shore (Celeris's near-dry rule)
        const float d2 = d * d, d3 = d2 * d;
        const float inv = 1.0f / gDx, inv2 = inv * inv, inv3 = inv2 * inv;
        const int2 ll = idx - int2(2, 0), rr = idx + int2(2, 0), dd = idx - int2(0, 2), uu = idx + int2(0, 2);
        const float3 sR = gState[r].xyz, sL = gState[l].xyz, sU = gState[u].xyz, sD = gState[dn].xyz;
        const float3 sUL = gState[ul].xyz, sUR = gState[ur].xyz, sDL = gState[dl].xyz, sDR = gState[dr].xyz;
        const float3 fgOO = gFGOldOld[idx].xyz;
        const float dL = -bW, dR = -bE, dD = -bS, dU = -bN;
        const float dLL = max(0.0f, -gBottom[ll].z), dRR = max(0.0f, -gBottom[rr].z);
        const float dDD = max(0.0f, -gBottom[dd].z), dUU = max(0.0f, -gBottom[uu].z);
        const float eH = s.x, eL = sL.x, eR = sR.x, eD = sD.x, eU = sU.x;
        const float eLL = gState[ll].x, eRR = gState[rr].x, eDD = gState[dd].x, eUU = gState[uu].x;
        detadx = (eLL - 8.0f * eL + 8.0f * eR - eRR) * inv / 12.0f;
        detady = (eDD - 8.0f * eD + 8.0f * eU - eUU) * inv / 12.0f;
        const float ddx = (-dRR + 8.0f * dR - 8.0f * dL + dLL) * inv / 12.0f;
        const float ddy = (-dUU + 8.0f * dU - 8.0f * dD + dDD) * inv / 12.0f;
        const float eXY = 0.25f * inv2 * (sUR.x - sDR.x - sUL.x + sDL.x);
        const float eXX = inv2 * (eR - 2.0f * eH + eL);
        const float eYY = inv2 * (eU - 2.0f * eH + eD);
        Fs = (1.0f / 6.0f) * d * (ddx * (0.5f * inv) * (sU.z - sD.z) + ddy * (0.5f * inv) * (sR.z - sL.z)) +
             (gBcoef + 1.0f / 3.0f) * d2 * (inv2 * 0.25f) * (sUR.z - sDR.z - sUL.z + sDL.z);
        Gs = (1.0f / 6.0f) * d * (ddx * (0.5f * inv) * (sU.y - sD.y) + ddy * (0.5f * inv) * (sR.y - sL.y)) +
             (gBcoef + 1.0f / 3.0f) * d2 * (inv2 * 0.25f) * (sUR.y - sDR.y - sUL.y + sDL.y);
        const float Bg = gBcoef * kG;
        P1x = Bg * d3 * ((eRR - 2.0f * eR + 2.0f * eL - eLL) * (0.5f * inv3) +
                         (sUR.x - sUL.x - 2.0f * eR + 2.0f * eL + sDR.x - sDL.x) * (0.5f * inv * inv2));
        P2x = Bg * d2 * (ddx * (2.0f * eXX + eYY) + ddy * eXY) + (Fs - fgOO.y) / gDt * 0.5f;
        P1y = Bg * d3 * ((eUU - 2.0f * eU + 2.0f * eD - eDD) * (0.5f * inv3) +
                         (sUR.x + sUL.x - 2.0f * eU + 2.0f * eD - sDR.x - sDL.x) * (0.5f * inv * inv2));
        P2y = Bg * d2 * (ddy * (2.0f * eYY + eXX) + ddx * eXY) + (Gs - fgOO.z) / gDt * 0.5f;
    }
    // FOAM: carried with the water, spreading, fading
    const float cH = s.w, cR = gState[r].w, cL = gState[l].w, cU = gState[u].w, cD = gState[dn].w;
    const float cUL = gState[ul].w, cUR = gState[ur].w, cDL = gState[dl].w, cDR = gState[dr].w;
    const float inv2 = 1.0f / (gDx * gDx);
    const float foamSrc = gFoamDisp * inv2 * (cR - 2.0f * cH + cL) + gFoamDisp * inv2 * (cU - 2.0f * cH + cD) +
                          2.0f * 0.25f * gFoamDisp * inv2 * (cUR - cUL - cDR + cDL) - gFoamDecay * cH;
    // BREAKING takes momentum out where the crest has broken
    float brX = 0.0f, brY = 0.0f;
    const float Bbreak = gBreak[idx].z;
    if (nearDry > 0.0f)
    {
        const float4 nR = gDiss[r], nL = gDiss[l], nU = gDiss[u], nD = gDiss[dn];
        const float dPdxx = 0.5f * (nR.x - nL.x) / gDx, dPdyx = 0.5f * (nR.y - nL.y) / gDx;
        const float dPdyy = 0.5f * (nU.y - nD.y) / gDx, dQdxx = 0.5f * (nR.z - nL.z) / gDx;
        const float dQdxy = 0.5f * (nU.z - nD.z) / gDx, dQdyy = 0.5f * (nU.w - nD.w) / gDx;
        brX = dPdxx + 0.5f * dPdyy + 0.5f * dQdxy;
        brY = dQdyy + 0.5f * dPdyx + 0.5f * dQdxx;
    }
    // one-sided slopes against a dry neighbour
    if (hMin.x <= gDelta && hMin.z <= gDelta) detady = 0.0f;
    else if (hMin.x <= gDelta) detady = (s.x - eS) / gDx;
    else if (hMin.z <= gDelta) detady = (eN - s.x) / gDx;
    if (hMin.y <= gDelta && hMin.w <= gDelta) detadx = 0.0f;
    else if (hMin.y <= gDelta) detadx = (s.x - eW) / gDx;
    else if (hMin.w <= gDelta) detadx = (eE - s.x) / gDx;
    // THE SAND DRINKS: water on ground that is dry at rest soaks in (Celeris's
    // infiltration) -- the swash drains back into the beach instead of
    // standing on it, and a wave that tops a low bar does not drown the island
    const float infil = B > 0.0f ? -min(gInfil, h / gDt) : 0.0f;
    const float4 src = float4(infil, -kG * h * detadx + brX + P1x + P2x, -kG * h * detady + brY + P1y + P2y, foamSrc);
    const float4 dUdt = (xfW - xfH) / gDx + (yfS - yfH) / gDx + src;
    float4 ns;
    if (gPred == 1) ns = suv + gDt / 12.0f * (23.0f * dUdt - 16.0f * gOld[idx] + 5.0f * gOldOld[idx]);
    else ns = suv + gDt / 24.0f * (9.0f * dUdt + 19.0f * gPredicted[idx] - 5.0f * gOld[idx] + gOldOld[idx]);
    ns.w = clamp(max(ns.w, Bbreak), 0.0f, 4.0f);   // the breaking front IS foam
    gOut0[idx] = ns;
    gOut1[idx] = dUdt;
    gOut2[idx] = float4(0.0f, Fs, Gs, 0.0f);
}

// ---------------------------------------------------------------------------
// THE BOUNDARY: the sea state relaxed in round the edge, then Celeris's
// shoreline clean-up (a lone wet cell freezes, a dry one holds its bed)
[numthreads(16, 16, 1)]
void boundary(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    float4 st = gState[idx];
    const float B = gBottom[idx].z;
    const int edge = min(min(idx.x, gN - 1 - idx.x), min(idx.y, gN - 1 - idx.y));
    if (edge < gRelax)
    {
        // WAVES IN, REFLECTIONS OUT: the outer cells are the sea state itself,
        // the zone inside them eases from it to the model's own water
        const float2 pw = gOrigin + (float2(idx) + 0.5f) * gDx;
        const float d = -B;
        float4 target = stillAt(B);
        if (d > 0.05f)
        {
            const float3 w = incident(pw, d) * saturate((d - 0.05f) / 0.5f);
            target = float4(max(w.x, B), w.y, w.z, st.w);
        }
        const float x = float(edge) / float(gRelax);
        const float a = edge < 2 ? 1.0f : (1.0f - x) * (1.0f - x);
        st = lerp(st, target, a);
    }
    const int2 l = clampIdx(idx - int2(1, 0)), r = clampIdx(idx + int2(1, 0));
    const int2 dn = clampIdx(idx - int2(0, 1)), u = clampIdx(idx + int2(0, 1));
    const float bS = gBottom[dn].z, bN = gBottom[u].z, bW = gBottom[l].z, bE = gBottom[r].z;
    const float eW = gState[l].x, eE = gState[r].x, eS = gState[dn].x, eN = gState[u].x;
    float h = st.x - B;
    const int wW = (eW - bW) > max(gDelta, abs(B - bW)) ? 1 : 0;
    const int wE = (eE - bE) > max(gDelta, abs(B - bE)) ? 1 : 0;
    const int wS = (eS - bS) > max(gDelta, abs(B - bS)) ? 1 : 0;
    const int wN = (eN - bN) > max(gDelta, abs(B - bN)) ? 1 : 0;
    const int wet = wW + wE + wS + wN;
    if (h > gDelta && edge >= 2)
    {
        if (wet == 0) st = float4(max(st.x, B), 0.0f, 0.0f, 0.0f);   // a lone wet cell freezes
        else if (wet == 1 && min(B, min(bS, min(bN, min(bW, bE)))) <= gDelta)
            st = float4((wW * eW + wE * eE + wS * eS + wN * eN) / float(wet), 0.0f, 0.0f, 0.0f);
    }
    h = st.x - B;
    if (h <= gDelta) st = float4(B <= 0.0f ? max(st.x, B) : B, 0.0f, 0.0f, 0.0f);
    else
    {
        // NO FLOW FASTER THAN THREE TIMES ITS OWN WAVE SPEED, cell by cell.
        // Celeris limits the faces only; on a 10 cm voxel staircase (beds
        // stepping 60 cm in a cell at a rocky shore) a thin cell's momentum
        // ran away on its own -- 30 m/s in 20 cm of water, then hundreds
        const float umax = 3.0f * sqrt(kG * max(h, 0.05f));
        const float sp = length(st.yz) / h;
        if (sp > umax) st.yz *= umax / sp;
    }
    gOut0[idx] = st;
}

// ---------------------------------------------------------------------------
// THE IMPLICIT DISPERSIVE SOLVE: each row's tridiagonal system by parallel
// cyclic reduction, all of it in group-shared memory -- one group a row
groupshared float sA[SURF_N];
groupshared float sC[SURF_N];
groupshared float sD[SURF_N];

float pcr(int i, float a, float c, float d)
{
    for (int s = 1; s < SURF_N; s <<= 1)
    {
        sA[i] = a;
        sC[i] = c;
        sD[i] = d;
        GroupMemoryBarrierWithGroupSync();
        float aL = 0.0f, cL = 0.0f, dL = 0.0f, aR = 0.0f, cR = 0.0f, dR = 0.0f;
        if (i - s >= 0)
        {
            aL = sA[i - s];
            cL = sC[i - s];
            dL = sD[i - s];
        }
        if (i + s < SURF_N)
        {
            aR = sA[i + s];
            cR = sC[i + s];
            dR = sD[i + s];
        }
        const float rr = 1.0f / (1.0f - a * cL - c * aR);
        const float na = -rr * a * aL, nc = -rr * c * cR, nd = rr * (d - a * dL - c * dR);
        GroupMemoryBarrierWithGroupSync();
        a = na;
        c = nc;
        d = nd;
    }
    return d;
}

[numthreads(SURF_N, 1, 1)]
void solveX(uint3 gt: SV_GroupThreadID, uint3 gid: SV_GroupID)
{
    const int i = int(gt.x);
    const int2 idx = int2(i, int(gid.y));
    const float4 cf = gCoef[idx];
    const float4 st = gUVStar[idx];
    const float P = pcr(i, cf.x / cf.y, cf.z / cf.y, st.y / cf.y);
    gOut0[idx] = float4(st.x, P, st.z, st.w);
}

[numthreads(SURF_N, 1, 1)]
void solveY(uint3 gt: SV_GroupThreadID, uint3 gid: SV_GroupID)
{
    const int i = int(gt.x);
    const int2 idx = int2(int(gid.y), i);
    const float4 cf = gCoef[idx];
    const float Q = pcr(i, cf.x / cf.y, cf.z / cf.y, gUVStar[idx].z / cf.y);
    float4 st = gOut0[idx];
    st.z = Q;
    gOut0[idx] = st;
}

// ---------------------------------------------------------------------------
// THE DOMAIN MOVED by gShift cells: carry what it held; what is new is still
// water with the sea state on it (mode 1) or nothing (mode 0, the histories)
[numthreads(16, 16, 1)]
void shift(uint3 id: SV_DispatchThreadID)
{
    const int2 idx = int2(id.xy);
    if (any(idx >= gN)) return;
    const int2 src = idx + gShift;
    if (all(src >= 0) && all(src < gN))
    {
        gOut0[idx] = gState[src];
        return;
    }
    if (gShiftMode == 0)
    {
        gOut0[idx] = float4(0.0f);
        return;
    }
    const float B = gBottom[idx].z;
    float4 st = stillAt(B);
    if (-B > 1.0f)
    {
        const float2 pw = gOrigin + (float2(idx) + 0.5f) * gDx;
        const float3 w = incident(pw, -B) * saturate((-B - 1.0f) / 1.0f);
        st = float4(max(w.x, B), w.y, w.z, 0.0f);
    }
    gOut0[idx] = st;
}
