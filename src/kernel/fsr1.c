// Fire Loom FSR1 - port CPU di EASU + RCAS da AMD FidelityFX SR 1
// (MIT, (c) 2021 Advanced Micro Devices, Inc. - licenza sotto).
//
// Dalle intestazioni originali ffx-fsr/ffx_fsr1.h (F-version 32-bit):
// EASU = upscaler spaziale edge-adaptive (lanczos radiale anisotropo +
// deringing su 2x2); RCAS = sharpening contrast-adaptive robusto.
// Qui senza gather4 (i 12 tap sono campionati diretti: equivalente) e
// con matematica esatta invece delle approssimazioni GPU.
//
// Permission is hereby granted, free of charge, to any person obtaining a
// copy of this software and associated documentation files (the
// "Software"), to deal in the Software without restriction, including
// without limitation the rights to use, copy, modify, merge, publish,
// distribute, sublicense, and/or sell copies of the Software, and to
// permit persons to whom the Software is furnished to do so, subject to
// the following conditions: The above copyright notice and this permission
// notice shall be included in all copies or substantial portions of the
// Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
// KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
// OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
// LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
// OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
// WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
#include "sw3d.h"
#include "malloc.h"
#include "string.h"

static float fsat(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
static float fmin(float a, float b) { return a < b ? a : b; }
static float fmax(float a, float b) { return a > b ? a : b; }

// Campionamento con clamp ai bordi, canali [0,1].
static void samp(const uint32_t *px, int w, int h, int x, int y,
                 float *r, float *g, float *b)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= w) x = w - 1;
    if (y >= h) y = h - 1;
    uint32_t c = px[(size_t)y * w + x];
    *r = (float)((c >> 16) & 0xFFu) * (1.0f / 255.0f);
    *g = (float)((c >> 8) & 0xFFu) * (1.0f / 255.0f);
    *b = (float)(c & 0xFFu) * (1.0f / 255.0f);
}

static uint32_t pack(float r, float g, float b)
{
    int ri = (int)(fsat(r) * 255.0f + 0.5f);
    int gi = (int)(fsat(g) * 255.0f + 0.5f);
    int bi = (int)(fsat(b) * 255.0f + 0.5f);
    return ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
}

static float luma2(float r, float g, float b)
{
    return b * 0.5f + (r * 0.5f + g); // luma x2, come AMD
}

// Un accumulo direzionale (FsrEasuSetF): stencil '+' attorno al centro.
static void easu_set(float *dirx, float *diry, float *len,
                     float ppx, float ppy, float w,
                     float lA, float lB, float lC, float lD, float lE)
{
    float dc = lD - lC, cb = lC - lB;
    float m = fmax(dc < 0 ? -dc : dc, cb < 0 ? -cb : cb);
    float dx = lD - lB;
    float r = m > 1e-9f ? 1.0f / m : 1e9f;
    float lx = dx * r;
    lx = lx < 0 ? -lx : lx;
    if (lx > 1) lx = 1;
    *dirx += dx * w;
    *len += lx * lx * w;
    float ec = lE - lC, ca = lC - lA;
    m = fmax(ec < 0 ? -ec : ec, ca < 0 ? -ca : ca);
    float dy = lE - lA;
    r = m > 1e-9f ? 1.0f / m : 1e9f;
    float ly = dy * r;
    ly = ly < 0 ? -ly : ly;
    if (ly > 1) ly = 1;
    *diry += dy * w;
    *len += ly * ly * w;
}

// Un tap del filtro (FsrEasuTapF): lanczos radiale anisotropo.
static void easu_tap(float *aCr, float *aCg, float *aCb, float *aW,
                     float ox, float oy, float dx, float dy,
                     float lenx, float leny, float lob, float clp,
                     float cr, float cg, float cb)
{
    float vx = ox * dx + oy * dy;
    float vy = ox * -dy + oy * dx;
    vx *= lenx;
    vy *= leny;
    float d2 = vx * vx + vy * vy;
    if (d2 > clp) d2 = clp;
    float wB = (2.0f / 5.0f) * d2 - 1.0f;
    float wA = lob * d2 - 1.0f;
    wB *= wB;
    wA *= wA;
    wB = (25.0f / 16.0f) * wB - (25.0f / 16.0f - 1.0f);
    float wgt = wB * wA;
    *aCr += cr * wgt;
    *aCg += cg * wgt;
    *aCb += cb * wgt;
    *aW += wgt;
}

bool sw3d_pixels(int id, uint32_t **px, int *w, int *h);

// EASU: upscale src in dst (dimensioni qualunque). Ritorna False se id
// non validi o dst piu' piccolo di 8x8.
bool fsr_easu(int src_id, int dst_id)
{
    uint32_t *spx, *dpx;
    int sw, sh, dw, dh;
    if (!sw3d_pixels(src_id, &spx, &sw, &sh)) return false;
    if (!sw3d_pixels(dst_id, &dpx, &dw, &dh)) return false;
    if (dw < 8 || dh < 8 || sw < 4 || sh < 4) return false;
    float in_vx = (float)sw, in_vy = (float)sh;
    float in_sx = (float)sw, in_sy = (float)sh;
    float out_sx = (float)dw, out_sy = (float)dh;
    // FsrEasuCon.
    float c0x = in_vx / out_sx, c0y = in_vy / out_sy;
    float c0z = 0.5f * in_vx / out_sx - 0.5f;
    float c0w = 0.5f * in_vy / out_sy - 0.5f;
    float c1x = 1.0f / in_sx, c1y = 1.0f / in_sy;
    for (int oy = 0; oy < dh; oy++)
    {
        for (int ox = 0; ox < dw; ox++)
        {
            float ppx = (float)ox * c0x + c0z;
            float ppy = (float)oy * c0y + c0w;
            int fx = (int)ppx, fy = (int)ppy; // floor (pp >= ~0 qui)
            if (ppx < 0) fx--;
            if (ppy < 0) fy--;
            float frx = ppx - fx, fry = ppy - fy;
            float bR, bG, bB, cR, cG, cB, eR, eG, eB, fR, fG, fB;
            float gR, gG, gB, hR, hG, hB, iR, iG, iB, jR, jG, jB;
            float kR, kG, kB, lR, lG, lB, nR, nG, nB, oR, oG, oB;
            samp(spx, sw, sh, fx + 0, fy - 1, &bR, &bG, &bB);
            samp(spx, sw, sh, fx + 1, fy - 1, &cR, &cG, &cB);
            samp(spx, sw, sh, fx - 1, fy + 0, &eR, &eG, &eB);
            samp(spx, sw, sh, fx + 0, fy + 0, &fR, &fG, &fB);
            samp(spx, sw, sh, fx + 1, fy + 0, &gR, &gG, &gB);
            samp(spx, sw, sh, fx + 2, fy + 0, &hR, &hG, &hB);
            samp(spx, sw, sh, fx - 1, fy + 1, &iR, &iG, &iB);
            samp(spx, sw, sh, fx + 0, fy + 1, &jR, &jG, &jB);
            samp(spx, sw, sh, fx + 1, fy + 1, &kR, &kG, &kB);
            samp(spx, sw, sh, fx + 2, fy + 1, &lR, &lG, &lB);
            samp(spx, sw, sh, fx + 0, fy + 2, &nR, &nG, &nB);
            samp(spx, sw, sh, fx + 1, fy + 2, &oR, &oG, &oB);
            float bL = luma2(bR, bG, bB), cL = luma2(cR, cG, cB);
            float eL = luma2(eR, eG, eB), fL = luma2(fR, fG, fB);
            float gL = luma2(gR, gG, gB), hL = luma2(hR, hG, hB);
            float iL = luma2(iR, iG, iB), jL = luma2(jR, jG, jB);
            float kL = luma2(kR, kG, kB), lL = luma2(lR, lG, lB);
            float nL = luma2(nR, nG, nB), oL = luma2(oR, oG, oB);
            float dirx = 0, diry = 0, len = 0, wgt;
            wgt = (1 - frx) * (1 - fry);
            easu_set(&dirx, &diry, &len, frx, fry, wgt, bL, eL, fL, gL, jL);
            wgt = frx * (1 - fry);
            easu_set(&dirx, &diry, &len, frx, fry, wgt, cL, fL, gL, hL, kL);
            wgt = (1 - frx) * fry;
            easu_set(&dirx, &diry, &len, frx, fry, wgt, fL, iL, jL, kL, nL);
            wgt = frx * fry;
            easu_set(&dirx, &diry, &len, frx, fry, wgt, gL, jL, kL, lL, oL);
            float dirR = dirx * dirx + diry * diry;
            if (dirR < 1.0f / 32768.0f)
            {
                dirR = 1;
                dirx = 1;
            }
            else
            {
                // 1/sqrt esatto via Newton con seme sicuro.
                float x = dirR > 1.0f ? 1.0f / dirR : 1.0f;
                for (int it = 0; it < 6; it++)
                    x = x * (1.5f - 0.5f * dirR * x * x);
                dirR = x;
            }
            dirx *= dirR;
            diry *= dirR;
            len *= 0.5f;
            len *= len;
            float adx = dirx < 0 ? -dirx : dirx;
            float ady = diry < 0 ? -diry : diry;
            float stretch = (dirx * dirx + diry * diry) /
                            (adx > ady ? adx : ady);
            float lenx = 1 + (stretch - 1) * len;
            float leny = 1 - 0.5f * len;
            float lob = 0.5f + ((0.25f - 0.04f) - 0.5f) * len;
            float clp = 1.0f / lob;
            float mnR = fmin(fmin(fR, gR), fmin(jR, kR));
            float mnG = fmin(fmin(fG, gG), fmin(jG, kG));
            float mnB = fmin(fmin(fB, gB), fmin(jB, kB));
            float mxR = fmax(fmax(fR, gR), fmax(jR, kR));
            float mxG = fmax(fmax(fG, gG), fmax(jG, kG));
            float mxB = fmax(fmax(fB, gB), fmax(jB, kB));
            float aCr = 0, aCg = 0, aCb = 0, aW = 0;
            easu_tap(&aCr, &aCg, &aCb, &aW, -frx, -1 - fry,
                     dirx, diry, lenx, leny, lob, clp, bR, bG, bB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 1 - frx, -1 - fry,
                     dirx, diry, lenx, leny, lob, clp, cR, cG, cB);
            easu_tap(&aCr, &aCg, &aCb, &aW, -1 - frx, 1 - fry,
                     dirx, diry, lenx, leny, lob, clp, iR, iG, iB);
            easu_tap(&aCr, &aCg, &aCb, &aW, -frx, 1 - fry,
                     dirx, diry, lenx, leny, lob, clp, jR, jG, jB);
            easu_tap(&aCr, &aCg, &aCb, &aW, -frx, -fry,
                     dirx, diry, lenx, leny, lob, clp, fR, fG, fB);
            easu_tap(&aCr, &aCg, &aCb, &aW, -1 - frx, -fry,
                     dirx, diry, lenx, leny, lob, clp, eR, eG, eB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 1 - frx, 1 - fry,
                     dirx, diry, lenx, leny, lob, clp, kR, kG, kB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 2 - frx, 1 - fry,
                     dirx, diry, lenx, leny, lob, clp, lR, lG, lB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 2 - frx, -fry,
                     dirx, diry, lenx, leny, lob, clp, hR, hG, hB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 1 - frx, -fry,
                     dirx, diry, lenx, leny, lob, clp, gR, gG, gB);
            easu_tap(&aCr, &aCg, &aCb, &aW, 1 - frx, 2 - fry,
                     dirx, diry, lenx, leny, lob, clp, oR, oG, oB);
            easu_tap(&aCr, &aCg, &aCb, &aW, -frx, 2 - fry,
                     dirx, diry, lenx, leny, lob, clp, nR, nG, nB);
            float rW = aW != 0.0f ? 1.0f / aW : 0.0f;
            float resR, resG, resB;
            if (aW != 0.0f)
            {
                resR = aCr * rW;
                resG = aCg * rW;
                resB = aCb * rW;
            }
            else
            {
                resR = fR;
                resG = fG;
                resB = fB; // pesi degeneri: ripiega sul centro
            }
            if (resR < mnR) resR = mnR;
            if (resR > mxR) resR = mxR;
            if (resG < mnG) resG = mnG;
            if (resG > mxG) resG = mxG;
            if (resB < mnB) resB = mnB;
            if (resB > mxB) resB = mxB;
            dpx[(size_t)oy * dw + ox] = pack(resR, resG, resB);
        }
    }
    (void)c1x;
    (void)c1y;
    return true;
}

// RCAS in-place (FsrRcasF): sharp in decimi di stop (0 = massimo,
// come il sample: 0.0 = max). Con DENOISE spento come nel sample base.
bool fsr_rcas(int id, int sharp_tenths)
{
    uint32_t *px;
    int w, h;
    if (!sw3d_pixels(id, &px, &w, &h)) return false;
    if (w < 3 || h < 3) return false;
    float stops = (float)(sharp_tenths < 0 ? 0 : sharp_tenths) / 10.0f;
    if (stops > 4.0f) stops = 4.0f;
    int ip = (int)stops;
    float fp = stops - (float)ip;
    float p2 = 1.0f + fp * 0.6931f + fp * fp * 0.2402f +
               fp * fp * fp * 0.0555f; // ~2^fp
    float sharp = 1.0f / (p2 * (float)(1 << ip)); // 2^-stops
    const float lim = 0.25f - 1.0f / 16.0f;
    // Doppio buffer riga per riga? Piu' semplice: copia intera (320x200
    // = 256KB, heap ok). Serve perche' i tap leggono i vicini originali.
    size_t n = (size_t)w * h;
    uint32_t *src = px; // leggiamo da copia? No: alloca riga? Serve tutto.
    // Copia su heap kernel (libera subito dopo).
    uint32_t *cp = malloc(n * sizeof(uint32_t));
    if (!cp) return false;
    for (size_t i = 0; i < n; i++) cp[i] = src[i];
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            float bR, bG, bB, dR, dG, dB, eR, eG, eB;
            float fR, fG, fB, hR, hG, hB;
            samp(cp, w, h, x, y - 1, &bR, &bG, &bB);
            samp(cp, w, h, x - 1, y, &dR, &dG, &dB);
            samp(cp, w, h, x, y, &eR, &eG, &eB);
            samp(cp, w, h, x + 1, y, &fR, &fG, &fB);
            samp(cp, w, h, x, y + 1, &hR, &hG, &hB);
            float bL = luma2(bR, bG, bB), dL = luma2(dR, dG, dB);
            float eL = luma2(eR, eG, eB), fL = luma2(fR, fG, fB);
            float hL = luma2(hR, hG, hB);
            float mnR = fmin(fmin(bR, dR), fmin(fR, hR));
            float mnG = fmin(fmin(bG, dG), fmin(fG, hG));
            float mnB = fmin(fmin(bB, dB), fmin(fB, hB));
            float mxR = fmax(fmax(bR, dR), fmax(fR, hR));
            float mxG = fmax(fmax(bG, dG), fmax(fG, hG));
            float mxB = fmax(fmax(bB, dB), fmax(fB, hB));
            // Su aree piatte sature i denominatori si annullano (0/0 =
            // NaN -> nero): lì non c'e' contrasto, sharpening = 0.
            float hitMinR = mxR > 0 ? (mnR < eR ? mnR : eR) / (4 * mxR) : 0;
            float hitMinG = mxG > 0 ? (mnG < eG ? mnG : eG) / (4 * mxG) : 0;
            float hitMinB = mxB > 0 ? (mnB < eB ? mnB : eB) / (4 * mxB) : 0;
            float hitMaxR = mnR < 1 ? (1 - (mxR > eR ? mxR : eR)) / (4 * mnR - 4) : 0;
            float hitMaxG = mnG < 1 ? (1 - (mxG > eG ? mxG : eG)) / (4 * mnG - 4) : 0;
            float hitMaxB = mnB < 1 ? (1 - (mxB > eB ? mxB : eB)) / (4 * mnB - 4) : 0;
            float lobeR = -hitMinR > hitMaxR ? -hitMinR : hitMaxR;
            float lobeG = -hitMinG > hitMaxG ? -hitMinG : hitMaxG;
            float lobeB = -hitMinB > hitMaxB ? -hitMinB : hitMaxB;
            float lobe = lobeR;
            if (lobeG > lobe) lobe = lobeG;
            if (lobeB > lobe) lobe = lobeB;
            if (lobe > 0) lobe = 0;
            if (lobe < -lim) lobe = -lim;
            lobe *= sharp;
            float rcpL = 1.0f / (4 * lobe + 1);
            float oR = (lobe * bR + lobe * dR + lobe * hR + lobe * fR + eR) * rcpL;
            float oG = (lobe * bG + lobe * dG + lobe * hG + lobe * fG + eG) * rcpL;
            float oB = (lobe * bB + lobe * dB + lobe * hB + lobe * fB + eB) * rcpL;
            px[(size_t)y * w + x] = pack(oR, oG, oB);
        }
    }
    free(cp);
    return true;
}

// Bilineare di riferimento (per mostrare la differenza nella demo).
bool fsr_bilinear(int src_id, int dst_id)
{
    uint32_t *spx, *dpx;
    int sw, sh, dw, dh;
    if (!sw3d_pixels(src_id, &spx, &sw, &sh)) return false;
    if (!sw3d_pixels(dst_id, &dpx, &dw, &dh)) return false;
    for (int y = 0; y < dh; y++)
    {
        float sy = ((float)y + 0.5f) * sh / dh - 0.5f;
        int y0 = (int)sy;
        float fy = sy - y0;
        if (sy < 0) { y0--; fy = sy - y0; }
        for (int x = 0; x < dw; x++)
        {
            float sx = ((float)x + 0.5f) * sw / dw - 0.5f;
            int x0 = (int)sx;
            float fx = sx - x0;
            if (sx < 0) { x0--; fx = sx - x0; }
            float r00, g00, b00, r10, g10, b10, r01, g01, b01, r11, g11, b11;
            samp(spx, sw, sh, x0, y0, &r00, &g00, &b00);
            samp(spx, sw, sh, x0 + 1, y0, &r10, &g10, &b10);
            samp(spx, sw, sh, x0, y0 + 1, &r01, &g01, &b01);
            samp(spx, sw, sh, x0 + 1, y0 + 1, &r11, &g11, &b11);
            float r = (r00 * (1 - fx) + r10 * fx) * (1 - fy) +
                      (r01 * (1 - fx) + r11 * fx) * fy;
            float g = (g00 * (1 - fx) + g10 * fx) * (1 - fy) +
                      (g01 * (1 - fx) + g11 * fx) * fy;
            float b = (b00 * (1 - fx) + b10 * fx) * (1 - fy) +
                      (b01 * (1 - fx) + b11 * fx) * fy;
            dpx[(size_t)y * dw + x] = pack(r, g, b);
        }
    }
    return true;
}
