// ---------------------------------------------------------------------------
// OceanFFT.cs.slang -- the ocean, Tessendorf's way, on the GPU (water v3).
//
// (2026-10-06, user: "voxelize the sea of thieves water to the 10cm format" --
// with iamyoukou/fftWater (MIT) as the reference for the method; that one runs
// on the CPU at 0.7 s a frame, this is its algorithm moved onto the GPU.)
//
// One CASCADE per dispatch set: a kOceanN x kOceanN tile of wave vectors.
//   spectrum -- each wave's height this frame: its fixed random draw, sized by
//               the wind's spectrum, its phase run on by its own frequency
//               (kept in a texture, so a long session loses no precision);
//               packed into four complex fields, two per texture
//   fftRows / fftCols -- the inverse FFT, a row or a column per group, in
//               shared memory (Stockham, radix 2: natural order in and out)
//   assemble -- height, the choppy lean, slopes, the Jacobian, and foam
//               where the surface folds, kept and faded frame to frame
//
// THE FOUR FIELDS. A real field's spectrum is Hermitian, so two real fields
// ride one complex FFT as A + iB and come out as real and imaginary parts:
//   tex A: (h  + i Dx), (Dz    + i dh/dx)
//   tex B: (dh/dz + i dDx/dx), (dDz/dz + i dDx/dz)
// ---------------------------------------------------------------------------

static const uint kN = 256u;
static const float kTwoPi = 6.28318530718f;

RWTexture2D<float4> gOcA;      // complex pairs, spectrum in, field out
RWTexture2D<float4> gOcB;
RWTexture2D<float4> gOcXi;     // the fixed random draw: xi(k) in xy (zw unused)
RWTexture2D<float> gOcPhase;   // each wave's phase, run on every frame
RWTexture2D<float4> gOcOut0;   // lean x, height, lean z, foam
RWTexture2D<float4> gOcOut1;   // dh/dx, dh/dz, Jacobian, 0

cbuffer OceanCB
{
    float gTile;      // metres the tile spans
    float gDt;        // seconds since the last frame
    float gSpeed;     // omega = gSpeed sqrt(g k)
    float gScale;     // the spectrum's normalisation (render/oceanfft.h)
    float2 gWindDir;  // unit, the way the wind blows
    float gKp;        // the spectrum's peak wavenumber
    float gKMin;      // this cascade's band: k in [gKMin, gKMax)
    float gKMax;
    float gChop;      // the lean, lambda
    float gFoamDecay; // foam kept a frame
    float gFoamGain;  // foam made per unit of fold
    float gFoamAt;    // the Jacobian below which a crest makes foam
    float3 gPad;
};

float2 cmul(float2 a, float2 b) { return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
float2 conj2(float2 a) { return float2(a.x, -a.y); }
float2 mulI(float2 a) { return float2(-a.y, a.x); }   // i * a

int waveIndex(uint m) { return m < kN / 2u ? int(m) : int(m) - int(kN); }

// THE SPECTRUM'S SHAPE at wave vector k: directional JONSWAP, per unit area of
// the k grid -- the CPU's gScale turns it into metres (render/oceanfft.h).
float spectrumW(float2 k)
{
    const float kl = length(k);
    if (kl < gKMin || kl >= gKMax || kl < 1e-6f) return 0.0f;
    const float r = gKp / kl;
    const float pm = pow(kl, -4.0f) * exp(-1.25f * r * r);
    const float x = sqrt(kl / gKp) - 1.0f;
    const float peak = pow(3.3f, exp(-x * x / (2.0f * 0.08f * 0.08f)));
    const float c = dot(k / kl, gWindDir);                 // with the wind: 1, against: -1
    const float spread = pow(saturate(0.5f + 0.5f * c), 4.0f) + 0.03f;
    const float tiny = exp(-kl * kl * 0.0004f);            // nothing under ~1 cm
    return pm * peak * spread * tiny;
}

[numthreads(16, 16, 1)]
void spectrum(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= kN || id.y >= kN) return;
    const int2 n = int2(waveIndex(id.x), waveIndex(id.y));
    const float2 k = float2(n) * (kTwoPi / gTile);
    const float kl = length(k);
    if (kl < 1e-6f)
    {
        gOcA[id.xy] = 0.0f;
        gOcB[id.xy] = 0.0f;
        return;
    }
    // the phase runs on; the same frequency at k and -k keeps them in step
    const float omega = gSpeed * sqrt(9.8f * kl);
    float ph = gOcPhase[id.xy] + omega * gDt;
    ph -= kTwoPi * floor(ph / kTwoPi);
    gOcPhase[id.xy] = ph;

    const uint2 mk = uint2((kN - id.x) % kN, (kN - id.y) % kN);   // the texel of -k
    // A WAVE'S SHARE IS ITS SPECTRUM TIMES ITS CELL OF THE k GRID, dk^2 (2026-10-11): without
    // it every cascade's wave got the same share however fine its grid, and the 10.7 m tile's
    // chop came out ~470x too weak in energy against the 233 m tile -- a sea with no ripples.
    // render/oceanfft.h's normalise sums the same.
    const float dk = kTwoPi / gTile;
    const float2 h0 = gOcXi[id.xy].xy * (gScale * dk * sqrt(0.5f * spectrumW(k)));
    const float2 h0m = gOcXi[mk].xy * (gScale * dk * sqrt(0.5f * spectrumW(-k)));
    float s, c;
    sincos(ph, s, c);
    const float2 e = float2(c, s);
    const float2 H = cmul(h0, e) + cmul(conj2(h0m), conj2(e));

    const float2 DX = mulI(H) * (-k.x / kl);
    const float2 DZ = mulI(H) * (-k.y / kl);
    const float2 dHx = mulI(H) * k.x;
    const float2 dHz = mulI(H) * k.y;
    const float2 dDxx = H * (k.x * k.x / kl);
    const float2 dDzz = H * (k.y * k.y / kl);
    const float2 dDxz = H * (k.x * k.y / kl);

    const float2 c0 = H + mulI(DX), c1 = DZ + mulI(dHx);
    const float2 c2 = dHz + mulI(dDxx), c3 = dDzz + mulI(dDxz);
    gOcA[id.xy] = float4(c0, c1);
    gOcB[id.xy] = float4(c2, c3);
}

// ---------------------------------------------------------------------------
// THE INVERSE FFT, 256 points, one row (or column) per group of 128 threads.
// Stockham radix 2: each stage reads one buffer and writes the other, every
// thread one butterfly, natural order at both ends. Two complex numbers ride
// each float4, so both of a texture's fields go through together.
// ---------------------------------------------------------------------------
groupshared float4 sX[kN];
groupshared float4 sY[kN];

void ifft256(uint i)
{
    bool inX = true;
    [unroll]
    for (uint p = 1u; p < kN; p <<= 1u)
    {
        const uint k = i & (p - 1u);
        const float4 a = inX ? sX[i] : sY[i];
        const float4 b = inX ? sX[i + kN / 2u] : sY[i + kN / 2u];
        float s, c;
        sincos(kTwoPi * float(k) / float(2u * p), s, c);   // + for the inverse
        const float2 w = float2(c, s);
        const float4 wb = float4(cmul(w, b.xy), cmul(w, b.zw));
        const uint j = (i << 1u) - k;
        if (inX) { sY[j] = a + wb; sY[j + p] = a - wb; }
        else     { sX[j] = a + wb; sX[j + p] = a - wb; }
        GroupMemoryBarrierWithGroupSync();
        inX = !inX;
    }
    // eight stages: the result is back in sX
}

RWTexture2D<float4> gOcFft;   // the texture being transformed

[numthreads(128, 1, 1)]
void fftRows(uint3 gid: SV_GroupID, uint3 tid: SV_GroupThreadID)
{
    const uint i = tid.x, row = gid.x;
    sX[i] = gOcFft[uint2(i, row)];
    sX[i + kN / 2u] = gOcFft[uint2(i + kN / 2u, row)];
    GroupMemoryBarrierWithGroupSync();
    ifft256(i);
    gOcFft[uint2(i, row)] = sX[i];
    gOcFft[uint2(i + kN / 2u, row)] = sX[i + kN / 2u];
}

[numthreads(128, 1, 1)]
void fftCols(uint3 gid: SV_GroupID, uint3 tid: SV_GroupThreadID)
{
    const uint i = tid.x, col = gid.x;
    sX[i] = gOcFft[uint2(col, i)];
    sX[i + kN / 2u] = gOcFft[uint2(col, i + kN / 2u)];
    GroupMemoryBarrierWithGroupSync();
    ifft256(i);
    gOcFft[uint2(col, i)] = sX[i];
    gOcFft[uint2(col, i + kN / 2u)] = sX[i + kN / 2u];
}

// ---------------------------------------------------------------------------
// ASSEMBLE: the fields out of their pairs, the lean scaled by the chop, and
// FOAM -- where the Jacobian of the leaning surface drops under gFoamAt the
// crest is folding over itself; that makes foam, and foam fades slowly, so a
// breaking crest leaves a trail.
// ---------------------------------------------------------------------------
[numthreads(16, 16, 1)]
void assemble(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= kN || id.y >= kN) return;
    const float4 a = gOcA[id.xy], b = gOcB[id.xy];
    const float h = a.x, dx = a.y, dz = a.z, dhdx = a.w;
    const float dhdz = b.x, dxx = b.y, dzz = b.z, dxz = b.w;
    const float jxx = 1.0f + gChop * dxx, jzz = 1.0f + gChop * dzz, jxz = gChop * dxz;
    const float J = jxx * jzz - jxz * jxz;
    const float made = saturate((gFoamAt - J) * gFoamGain);
    const float foam = max(gOcOut0[id.xy].w * gFoamDecay, made);
    gOcOut0[id.xy] = float4(gChop * dx, h, gChop * dz, foam);
    gOcOut1[id.xy] = float4(dhdx, dhdz, J, 0.0f);
}
