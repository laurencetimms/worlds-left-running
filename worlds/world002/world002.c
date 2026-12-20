/*
 * World 002: rain on a new continent — video renderer for Worlds Left Running.
 * A newly risen continent is worn down by rain, one drop at a time, while its centre
 * slowly rises. Writes raw RGB24 frames (or, with AUDIO=1, s16le stereo 48 kHz) to stdout;
 * see render.sh. Also writes chapters.txt and events.txt.
 *
 * Build: gcc -O3 -march=native -ffast-math -o world002 world002.c $(pkg-config --cflags --libs cairo) -lm
 * Usage: ./world002 SEED HOURS [SPEED] [WIDTH HEIGHT]
 *   SPEED multiplies simulated time per frame (1 for the release video, higher for previews).
 * Modes (environment): AUDIO=1 sound pass · SIMONLY=1 numbers only · THUMB=file.png one still
 */
#include <cairo.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NX 768
#define NY 432
#define N (NX * NY)
#define SEA 0.32f
#define METRES 3200.0
#define FPS 30
#define DROPS 160         /* raindrops per frame at speed 1 */
#define UPLIFT 1.4e-6f
#define WAVES 3.0e-6f       /* how fast waves wear a low coast, per frame */    /* rise per frame at the very centre */

static uint32_t rs;
static double rnd(void) {
  uint32_t a = rs += 0x6D2B79F5u;
  uint32_t x = (a ^ (a >> 15)) * (1u | a);
  x = (x + ((x ^ (x >> 7)) * (61u | x))) ^ x;
  return ((x ^ (x >> 14))) / 4294967296.0;
}

static float h[N], h0[N], flow[N], wet[N], upl[N], flowAvg[N], flowL[N], soil[N]; /* flowL: water remembered over longer, for drawing */
static long drops, frameN;
static float fscale = 1; /* turns raw flow into the same scale at any speed */
static double moved, yearsPerDrop = 80;
static float peak0, land0;
static int mouthsMax, marks[64];

/* ---------- events ---------- */
#define MAXEV 4000
static char evText[MAXEV][160];
static long evDrop[MAXEV];
static int nEv;
static void note(const char *s) { if (nEv < MAXEV) { snprintf(evText[nEv], 160, "%s", s); evDrop[nEv++] = drops; } }
static void clockstr(long d, char *out) {
  double y = d * yearsPerDrop;
  if (y < 1e6) sprintf(out, "%.0f thousand years", y / 1e3);
  else sprintf(out, "%.1f million years", y / 1e6);
}
static int metres(float v) { return (int)lround(fmax(0, v - SEA) / (1 - SEA) * METRES); }

/* ---------- the land ---------- */
static float G64[65 * 65];
static float sstep(float t) { return t * t * (3 - 2 * t); }
static float vnoise(float x, float y) {
  float v = 0, a = 1, f = 1 / 96.f, tot = 0;
  for (int o = 0; o < 6; o++) {
    float X = x * f, Y = y * f; int ix = (int)floorf(X) & 63, iy = (int)floorf(Y) & 63;
    float fx = sstep(X - floorf(X)), fy = sstep(Y - floorf(Y));
#define GG(i, j) G64[((iy + (j)) & 63) * 65 + ((ix + (i)) & 63)]
    v += a * ((GG(0, 0) * (1 - fx) + GG(1, 0) * fx) * (1 - fy) + (GG(0, 1) * (1 - fx) + GG(1, 1) * fx) * fy);
    tot += a; a *= .5f; f *= 2;
  }
  return v / tot;
}
static float landFrac(void) { int c = 0; for (int i = 0; i < N; i++) c += h[i] > SEA; return (float)c / N; }
static float peak(void) { float m = 0; for (int i = 0; i < N; i++) if (h[i] > m) m = h[i]; return m; }

static void start(uint32_t seed) {
  rs = seed; for (int i = 0; i < 65 * 65; i++) G64[i] = rnd();
  for (int y = 0; y < NY; y++) for (int x = 0; x < NX; x++) {
    float dx = (x - NX / 2.f) / (NX * .46f), dy = (y - NY / 2.f) / (NY * .46f), d = sqrtf(dx * dx + dy * dy);
    float v = vnoise(x, y) * 1.15f - d * d * .75f + .18f;
    float r = 1 - fabsf(vnoise(x + 300, y + 300) * 2 - 1); v += r * r * .22f * (1 - d);
    h[y * NX + x] = fmaxf(0, v);
    float u = 1 - d * 1.2f, rr = 1 - fabsf(vnoise(x * .7f + 900, y * .7f + 900) * 2 - 1);
    upl[y * NX + x] = u > 0 ? sqrtf(u) * (.06f + 2.2f * rr * rr * rr * rr) : 0; /* uplift follows a winding mountain belt */
  }
  for (int y = 0; y < NY; y++) for (int x = 0; x < NX; x++) soil[y * NX + x] = vnoise(x * 1.7f + 5000, y * 1.7f + 5000); /* patchy soils and woods */
  memcpy(h0, h, sizeof h);
  rs = seed * 2654435761u + 7;
  peak0 = peak(); land0 = landFrac();
  note("A new continent stands above the sea. The rain begins.");
}

static void grad(float x, float y, float *gx, float *gy, float *hh) {
  int ix = (int)x, iy = (int)y, i = iy * NX + ix; float fx = x - ix, fy = y - iy;
  float a = h[i], b = h[i + 1], c = h[i + NX], d = h[i + NX + 1];
  *gx = (b - a) * (1 - fy) + (d - c) * fy; *gy = (c - a) * (1 - fx) + (d - b) * fx;
  *hh = a * (1 - fx) * (1 - fy) + b * fx * (1 - fy) + c * (1 - fx) * fy + d * fx * fy;
}
static void deposit(int i, float fx, float fy, float s) {
  h[i] += s * (1 - fx) * (1 - fy); h[i + 1] += s * fx * (1 - fy); h[i + NX] += s * (1 - fx) * fy; h[i + NX + 1] += s * fx * fy;
}
static void drop(void) {
  float x = 1 + rnd() * (NX - 3), y = 1 + rnd() * (NY - 3), dx = 0, dy = 0, v = 1, w = 1, sed = 0;
  if (h[(int)y * NX + (int)x] < SEA) return;
  for (int k = 0; k < 160; k++) {
    int ix = (int)x, iy = (int)y, i = iy * NX + ix; float fx = x - ix, fy = y - iy, gx, gy, hh, nh, t1, t2;
    grad(x, y, &gx, &gy, &hh);
    dx = dx * .1f - gx * .9f; dy = dy * .1f - gy * .9f; float l = sqrtf(dx * dx + dy * dy); if (l < 1e-6f) break;
    dx /= l; dy /= l; x += dx; y += dy;
    if (x < 1 || y < 1 || x >= NX - 2 || y >= NY - 2) break;
    flow[i] += w * 4.8f;
    grad(x, y, &t1, &t2, &nh); float dh = nh - hh;
    if (hh < SEA) { deposit(i, fx, fy, sed * .5f); break; }
    float cap = fmaxf(-dh, .0005f) * v * w * 1.2f;
    if (sed > cap || dh > 0) {
      float dep = dh > 0 ? fminf(dh, sed) : (sed - cap) * .3f; sed -= dep; deposit(i, fx, fy, dep);
    } else {
      float er = fminf((cap - sed) * .08f, -dh);
      for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) h[i + oy * NX + ox] -= er * ((ox || oy) ? .08f : .36f);
      sed += er; moved += er;
    }
    v = sqrtf(fmaxf(0, v * v - dh * 4)); w *= .99247f; if (w < .05f) break;
  }
  drops++;
}

/* river mouths: coastal land cells with strong flow, grouped into separate rivers */
static int mlab[N], bigX = -1, bigY = -1;
static int mouths(void) {
  static int stack[N]; int nr = 0; float best = 0; bigX = bigY = -1;
  memset(mlab, 0, sizeof mlab);
  for (int y = 1; y < NY - 1; y++) for (int x = 1; x < NX - 1; x++) {
    int i = y * NX + x;
    if (h[i] > SEA && flow[i] * fscale > 16 && (h[i - 1] < SEA || h[i + 1] < SEA || h[i - NX] < SEA || h[i + NX] < SEA)) mlab[i] = -1;
  }
  for (int i = 0; i < N; i++) if (mlab[i] == -1) {
    nr++; int sp = 0; stack[sp++] = i; mlab[i] = nr;
    while (sp) {
      int j = stack[--sp]; if (flowAvg[j] > best) { best = flowAvg[j]; bigX = j % NX; bigY = j / NX; }
      for (int oy = -4; oy <= 4; oy++) for (int ox = -4; ox <= 4; ox++) {
        int k = j + oy * NX + ox; if (k >= 0 && k < N && mlab[k] == -1) { mlab[k] = nr; stack[sp++] = k; }
      }
    }
  }
  return nr;
}
static const char *where(int x, int y) {
  static const char *D[] = {"east", "south-east", "south", "south-west", "west", "north-west", "north", "north-east"};
  double a = atan2((y - NY / 2.0) / NY, (x - NX / 2.0) / NX);
  int k = (int)lround(a / (M_PI / 4)); k = (k + 8) % 8; return D[k];
}
static int deepestCut(void) {
  float c = 0; for (int i = 0; i < N; i++) if (h0[i] > SEA && h0[i] - h[i] > c) c = h0[i] - h[i];
  return (int)lround(c / (1 - SEA) * METRES);
}
static int lastPeak = -1;
static void events(void) {
  char s[160];
  for (int i = 0; i < N; i++) flowAvg[i] += (flow[i] * fscale - flowAvg[i]) * .01f;
  int pk = metres(peak()), m = mouths(), cut = deepestCut(); float lf = landFrac(), g = (lf - land0) / land0;
  if (m >= 1 && !marks[0]) { marks[0] = 1; note("The first river reaches the sea."); }
  static long lastRivers = -99999;
  if (m >= mouthsMax + 5 && frameN - lastRivers > 9000) { lastRivers = frameN; mouthsMax = m; snprintf(s, 160, "%d rivers now run all the way to the sea.", m); note(s); }
  static const int PT[] = {3000, 2500, 2000, 1500, 1000};
  for (int k = 0; k < 5; k++) if (pk < PT[k] && metres(peak0) >= PT[k] && !marks[1 + k]) { marks[1 + k] = 1; snprintf(s, 160, "The highest peak has worn down below %d,%03d metres.", PT[k] / 1000, PT[k] % 1000); note(s); }
  if (g > .02 && !marks[7]) { marks[7] = 1; note("Deltas are pushing the coast out to sea."); }
  if (g > .05 && !marks[8]) { marks[8] = 1; note("The continent is five percent larger than when the rain began."); }
  if (g > .10 && !marks[9]) { marks[9] = 1; note("The continent is ten percent larger than when the rain began."); }
  static const int UP[] = {4000, 4500, 5000};
  for (int k = 0; k < 3; k++) if (pk >= UP[k] && metres(peak0) < UP[k] && !marks[40 + k]) { marks[40 + k] = 1; snprintf(s, 160, "Uplift is winning: the highest peak passes %d,%03d metres.", UP[k] / 1000, UP[k] % 1000); note(s); }
  static const int CT[] = {25, 100, 250, 500, 1000, 1500, 2000};
  for (int k = 0; k < 7; k++) if (cut >= CT[k] && !marks[10 + k]) {
    marks[10 + k] = 1;
    if (!k) note("The first valleys are cut.");
    else { snprintf(s, 160, "The deepest valley is now %s metres below where the land first stood.", CT[k] == 1000 ? "1,000" : CT[k] == 1500 ? "1,500" : CT[k] == 2000 ? "2,000" : CT[k] == 500 ? "500" : CT[k] == 250 ? "250" : "100"); note(s); }
  }
  /* the balance between uplift and rain: peak height steady over a long window */
  { /* the highest mountain and the largest river can change */
    static int px = -1, py = -1, rx = -1, ry = -1; static long lastSwap = -99999;
    float mh = 0; int mi = 0; for (int i = 0; i < N; i++) if (h[i] > mh) { mh = h[i]; mi = i; }
    int x = mi % NX, y = mi / NX;
    if (px < 0) { px = x; py = y; }
    else if (hypot(x - px, y - py) > 60 && frameN - lastSwap > 9000) {
      snprintf(s, 160, "A different mountain, in the %s, is now the highest on the continent.", where(x, y)); note(s); px = x; py = y; lastSwap = frameN;
    }
    if (bigX >= 0) {
      if (rx < 0 && marks[0]) { rx = bigX; ry = bigY; }
      static int candX = -1, candY = -1, held = 0;
      if (candX >= 0 && hypot(bigX - candX, bigY - candY) < 24) held++; else { held = 0; candX = bigX; candY = bigY; }
      if (rx >= 0 && held >= 60 && hypot(bigX - rx, bigY - ry) > 80 && frameN - lastSwap > 27000) {
        snprintf(s, 160, "A different river is now the largest. It meets the sea on the %s coast.", where(bigX, bigY)); note(s); rx = bigX; ry = bigY; lastSwap = frameN;
      }
    }
    double my = drops * yearsPerDrop / 1e6; int q = (int)(my / 25);
    if (q >= 1 && q <= 6 && !marks[30 + q]) { marks[30 + q] = 1; snprintf(s, 160, "%d million years of rain.", q * 25); note(s); }
  }
  static int pkWin = -1; static long winAt = 0;
  if (frameN - winAt >= 27000) { if (pkWin >= 0 && frameN > 54000 && !marks[20] && abs(pk - pkWin) < 80) { marks[20] = 1; note("The mountains now rise about as fast as the rain wears them down."); } pkWin = pk; winAt = frameN; }
  if (0) { marks[20] = 1; note("The mountains now rise about as fast as the rain wears them down."); }
  if (marks[20] && lastPeak >= 0 && pk > lastPeak + 120 && !marks[21]) { marks[21] = 1; note("The uplift is winning: the peaks are climbing again."); }
  lastPeak = pk;
  (void)s;
}

/* one video frame of simulated time */
static void frame_step(int speed) {
  float dec = powf(.985f, DROPS * speed / 120.f);
  fscale = (1 - dec) / (DROPS * speed) * (DROPS / (1 - powf(.985f, DROPS / 120.f)));
  float lm = fminf(1, .03f * speed);
  for (int i = 0; i < N; i++) { h[i] += UPLIFT * speed * upl[i]; flowL[i] += (flow[i] * fscale - flowL[i]) * lm; flow[i] *= dec; }
  for (int k = 0; k < DROPS * speed; k++) drop();
  frameN++;
  if (frameN % 4 == 0) {
    float wr = .004f * DROPS * speed * 4 / 120.f;
    for (int i = 0; i < N; i++) { float f = fminf(1, flow[i] * fscale / 10); wet[i] += (f - wet[i]) * fminf(1, wr); }
    /* waves wear back low coasts and carry the sand away */
    for (int y = 1; y < NY - 1; y++) for (int x = 1; x < NX - 1; x++) {
      int i = y * NX + x;
      if (h[i] > SEA && h[i] < SEA + .01f && (h[i - 1] < SEA || h[i + 1] < SEA || h[i - NX] < SEA || h[i + NX] < SEA)) h[i] -= WAVES * speed * 4;
      else if (h[i] < SEA && h[i] > SEA - .03f) h[i] -= WAVES * .25f * speed * 4;
    }
  }
}

/* ---------- drawing ---------- */
static int VW = 1920, VH = 1080;
static cairo_surface_t *gsurf;
static void text(cairo_t *cr, const char *s, double x, double y, double size, int weight, double alpha, int center) {
  cairo_select_font_face(cr, "Inter", CAIRO_FONT_SLANT_NORMAL, weight ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, size);
  cairo_text_extents_t e; cairo_text_extents(cr, s, &e);
  if (center) x -= e.width / 2 + e.x_bearing;
  cairo_set_source_rgba(cr, .92, .94, .95, alpha); cairo_move_to(cr, x, y); cairo_show_text(cr, s);
}
static void caption(cairo_t *cr, const char *s, double alpha) {
  if (alpha <= 0) return;
  double size = VH * .032;
  cairo_select_font_face(cr, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL); cairo_set_font_size(cr, size);
  cairo_text_extents_t e; cairo_text_extents(cr, s, &e);
  double pw = e.x_advance + size * 1.2, ph = size * 1.7, px = (VW - pw) / 2, py = VH * .9 - ph;
  cairo_set_source_rgba(cr, .02, .025, .035, .72 * alpha); cairo_rectangle(cr, px, py, pw, ph); cairo_fill(cr);
  text(cr, s, VW / 2.0, py + ph * .68, size, 0, alpha, 1);
}
/* The land is drawn at half the video's resolution and scaled up 2x.
 * Shading comes from slightly smoothed heights, and every field is blended smoothly
 * across each cell, so ridges come out as soft curves rather than cell-sized steps. */
static int LW, LH;
static float shade[N], hs[N], fs[N], slope[N], ws[N];
static float *tex; /* fine rock grain, fixed, at drawing resolution */
static void ramp(float v, float wv, float fl, float sh, float tx, float rock, float *r, float *g, float *b) {
  if (v < SEA) {
    float dep = fminf(1, (SEA - v) / SEA), sh2 = powf(1 - dep, 6);       /* shallows glow turquoise near the coast */
    *r = 12 + 26 * (1 - dep) + 40 * sh2; *g = 34 + 56 * (1 - dep) + 80 * sh2; *b = 62 + 70 * (1 - dep) + 60 * sh2;
    if (SEA - v < .0025f) { float t = 1 - (SEA - v) / .0025f; *r += (225 - *r) * t * .6f; *g += (232 - *g) * t * .6f; *b += (235 - *b) * t * .6f; }
    return;
  }
  static const float K[6][4] = {{0, 196, 178, 132}, {.012f, 138, 128, 84}, {.25f, 128, 108, 76}, {.5f, 118, 104, 94}, {.68f, 140, 132, 128}, {.78f, 235, 237, 242}};
  float e = (v - SEA) / (1 - SEA); int k = 0; while (k < 4 && e > K[k + 1][0]) k++;
  float t = fminf(1, fmaxf(0, (e - K[k][0]) / (K[k + 1][0] - K[k][0])));
  float R = K[k][1] + (K[k + 1][1] - K[k][1]) * t, G = K[k][2] + (K[k + 1][2] - K[k][2]) * t, B = K[k][3] + (K[k + 1][3] - K[k][3]) * t;
  wv *= .9f; R = R * (1 - wv) + 70 * wv; G = G * (1 - wv) + 112 * wv; B = B * (1 - wv) + 60 * wv;
  float f = fmaxf(0, fminf(1, (fl - 17) / 9)); f = f * f * (3 - 2 * f) * .92f;
  sh *= 1 + tx * (.06f + .22f * rock) * (1 - f);                     /* rock grain on steep and high ground */
  R = R * (1 - f) + 60 * f; G = G * (1 - f) + 150 * f; B = B * (1 - f) + 220 * f;
  *r = R * sh; *g = G * sh; *b = B * sh;
}
static void make_tex(void) {
  /* value noise at three fine scales, stretched a little along a slanting grain */
  tex = malloc(sizeof(float) * LW * LH);
  uint32_t keep = rs; rs = 0xC0FFEEu;
  static float g[3][130 * 130]; for (int o = 0; o < 3; o++) for (int i = 0; i < 130 * 130; i++) g[o][i] = rnd() * 2 - 1;
  rs = keep;
  for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) {
    float v = 0, amp = .55f, sc = 6;
    for (int o = 0; o < 3; o++, amp *= .55f, sc *= .5f) {
      float X = (x * .9f + y * .25f) / sc, Y = (y * 1.1f) / sc; int ix = (int)X % 128, iy = (int)Y % 128; float fx = X - floorf(X), fy = Y - floorf(Y);
      fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
      float *G = g[o];
      v += amp * ((G[iy * 130 + ix] * (1 - fx) + G[iy * 130 + ix + 1] * fx) * (1 - fy) + (G[(iy + 1) * 130 + ix] * (1 - fx) + G[(iy + 1) * 130 + ix + 1] * fx) * fy);
    }
    tex[y * LW + x] = v;
  }
}
static void paint_land(void) {
  /* smoothed heights for shading */
  for (int y = 0; y < NY; y++) for (int x = 0; x < NX; x++) {
    float a = 0, fl2 = 0, wa = 0, n = 0;
    for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) {
      int xx = x + ox, yy = y + oy; if (xx < 0 || yy < 0 || xx >= NX || yy >= NY) continue;
      float w = (ox || oy) ? ((ox && oy) ? 1 : 2) : 4; int j = yy * NX + xx; a += h[j] * w; fl2 += flowL[j] * w; wa += wet[j] * w; n += w;
    }
    hs[y * NX + x] = a / n; fs[y * NX + x] = fl2 / n * .5f + flowL[y * NX + x] * .5f; ws[y * NX + x] = wa / n;
  }
  for (int y = 0; y < NY; y++) for (int x = 0; x < NX; x++) {
    int i = y * NX + x; float v = hs[i];
    float gx = (hs[y * NX + (x < NX - 1 ? x + 1 : x)] - hs[y * NX + (x > 0 ? x - 1 : x)]) * .5f;
    float gy = (hs[(y < NY - 1 ? y + 1 : y) * NX + x] - hs[(y > 0 ? y - 1 : y) * NX + x]) * .5f;
    shade[i] = v < SEA ? 1 : fmaxf(.32f, fminf(1.32f, 1 - (gx + gy) * 40));
    slope[i] = sqrtf(gx * gx + gy * gy) * 60;
  }
  unsigned char *d = cairo_image_surface_get_data(gsurf); int st = cairo_image_surface_get_stride(gsurf);
  cairo_surface_flush(gsurf);
  float sx = (float)NX / LW, sy = (float)NY / LH;
  for (int py = 0; py < LH; py++) {
    float cy = (py + .5f) * sy - .5f; if (cy < 0) cy = 0; if (cy > NY - 1.001f) cy = NY - 1.001f;
    int y0 = (int)cy; float ty = cy - y0;
    uint32_t *row = (uint32_t *)(d + py * st);
    for (int px = 0; px < LW; px++) {
      float cx = (px + .5f) * sx - .5f; if (cx < 0) cx = 0; if (cx > NX - 1.001f) cx = NX - 1.001f;
      int x0 = (int)cx; float tx = cx - x0; int i = y0 * NX + x0;
      float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
#define BL(A) (A[i] * w00 + A[i + 1] * w10 + A[i + NX] * w01 + A[i + NX + 1] * w11)
      float v = BL(h), wv = BL(ws) * (.75f + .5f * BL(soil)), sh = BL(shade) * (.94f + .12f * BL(soil));
      float fl = BL(fs);
      float e = (v - SEA) / (1 - SEA), rk = fminf(1, BL(slope) * .8f + fmaxf(0, e - .25f) * 1.6f);
      float r, g, b; ramp(v, wv, fl, sh, tex[py * LW + px], rk, &r, &g, &b);
      int R = r > 255 ? 255 : r < 0 ? 0 : r, G2 = g > 255 ? 255 : g < 0 ? 0 : g, B = b > 255 ? 255 : b < 0 ? 0 : b;
      row[px] = 0xff000000u | (R << 16) | (G2 << 8) | B;
    }
  }
  cairo_surface_mark_dirty(gsurf);
}
static void draw_land(cairo_t *cr) {
  cairo_save(cr); cairo_scale(cr, VW / (double)LW, VH / (double)LH);
  cairo_set_source_surface(cr, gsurf, 0, 0);
  cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
  cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
  cairo_paint(cr); cairo_restore(cr);
}
static void dim(cairo_t *cr, double a) { cairo_set_source_rgba(cr, .03, .04, .06, a); cairo_paint(cr); }

static const char *RULES[] = {
  "The rules of this world",
  "A bare continent has just risen from the sea.",
  "Rain falls on it, one drop at a time, at random places.",
  "Each drop runs downhill. Where it runs fast it picks up soil;",
  "where it slows, or reaches the sea, it drops what it carries.",
  "The middle of the continent rises very slowly, as mountain belts do.",
  "Plants grow where water often flows. Waves wear back low coasts.",
  "Rivers, valleys and deltas are not drawn in. They appear, or they don't.",
  "Each frame is about 100 years. The whole video is about 90 million years.",
};

/* ---------- sound ----------
 * rain     soft filtered noise, always there
 * drone    a low chord that sinks as the highest peak wears down and lifts as it rises
 * water    gentle drips, more of them as more rivers reach the sea
 * bells    three notes for every caption
 */
#define SR 48000
#define SPF (SR / FPS)
typedef struct { double f, ph, amp, dec, pan, att; int on; } Voice;
#define NV 40
static Voice vo[NV];
static void trig(double f, double amp, double secs, double pan) {
  int k = 0; double q = 1e9;
  for (int i = 0; i < NV; i++) { if (!vo[i].on) { k = i; break; } if (vo[i].amp < q) { q = vo[i].amp; k = i; } }
  vo[k] = (Voice){f, 0, amp, exp(-6.9 / (secs * SR)), pan, 0, 1};
}
static const double SCALE[] = {196.0, 220.0, 261.63, 293.66, 329.63, 392.0, 440.0, 523.25};
static uint32_t ars = 12345;
static double arnd(void) { ars ^= ars << 13; ars ^= ars >> 17; ars ^= ars << 5; return ars / 4294967296.0; }

static int run(double hours, int speed, int audio) {
  int titleF = 5 * FPS, rulesF = 28 * FPS, endF = 15 * FPS;
  long runF = (long)(hours * 3600 * FPS) - titleF - rulesF - endF; if (runF < FPS) runF = FPS;
  long total = titleF + rulesF + runF + endF, runStart = titleF + rulesF;
  yearsPerDrop = 150e6 / ((double)runF * DROPS * speed) * (hours >= 1 ? 1 : 1);
  if (hours < 1) yearsPerDrop = 150e6 / (8.0 * 3600 * FPS * DROPS); /* previews keep the release clock */

  cairo_surface_t *surf = NULL; cairo_t *cr = NULL; unsigned char *rgb = NULL;
  short *abuf = NULL;
  FILE *chap = NULL, *evf = NULL;
  if (!audio) {
    surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, VW, VH);
    LW = VW * 2 / 3; LH = VH * 2 / 3; make_tex(); gsurf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, LW, LH);
    cr = cairo_create(surf); rgb = malloc((size_t)VW * VH * 3);
    chap = fopen("chapters.txt", "w"); evf = fopen("events.txt", "w");
    if (chap) fprintf(chap, "0:00 The rules\n");
  } else abuf = malloc(SPF * 2 * sizeof(short));

  int lastShown = -1; long capFrame = -100000, lastChap = 0; char cl[64], buf[200];
  int lastEvA = 1; double ph[4] = {0}, lp = 0, droneF = 1, rainL = 0, rainR = 0, rl2 = 0, rr2 = 0, rl3 = 0, rr3 = 0;

  for (long f = 0; f < total; f++) {
    int inRun = f >= runStart && f < runStart + runF;
    if (inRun) { frame_step(speed); if (frameN % 30 == 0) events(); }
    if (!audio) {
      if (f % 2 == 0) paint_land(); /* the land changes slowly: repaint every other frame */
      draw_land(cr);
      if (f < titleF) {
        double a = f < titleF - FPS ? 1 : (titleF - f) / (double)FPS;
        dim(cr, .8 * fmax(a, .5));
        text(cr, "World 002", VW / 2.0, VH * .44, VH * .05, 0, a, 1);
        text(cr, "Rain on a new continent", VW / 2.0, VH * .56, VH * .085, 1, a, 1);
      } else if (f < runStart) {
        long k = f - titleF; double a = k < FPS ? k / (double)FPS : k > rulesF - FPS ? (rulesF - k) / (double)FPS : 1;
        dim(cr, .5 + .34 * a);
        text(cr, RULES[0], VW * .1, VH * .2, VH * .055, 1, a, 0);
        for (int i = 1; i < 9; i++) text(cr, RULES[i], VW * .1, VH * (.3 + i * .065), VH * .03, 0, a, 0);
      } else if (inRun) {
        if (f == runStart && chap) { long s = runStart / FPS; fprintf(chap, "%ld:%02ld The rain begins\n", s / 60, s % 60); lastChap = f; }
        while (lastShown + 1 < nEv) {
          lastShown++; capFrame = f; clockstr(evDrop[lastShown], cl); long s = f / FPS;
          if (evf) fprintf(evf, "%ld:%02ld:%02ld\t%s\t%s\n", s / 3600, (s / 60) % 60, s % 60, cl, evText[lastShown]);
          if (chap && lastShown > 0 && f - lastChap > 5L * 60 * FPS) {
            fprintf(chap, "%ld:%02ld:%02ld %.*s\n", s / 3600, (s / 60) % 60, s % 60, (int)strlen(evText[lastShown]) - 1, evText[lastShown]);
            lastChap = f;
          }
        }
        clockstr(drops, cl);
        cairo_set_source_rgba(cr, 0, 0, 0, .35); cairo_rectangle(cr, VW * .018, VH * .02, VH * .3, VH * .045); cairo_fill(cr);
        text(cr, cl, VW * .025, VH * .052, VH * .024, 0, .85, 0);
        long age = f - capFrame;
        if (lastShown >= 0 && age < 9 * FPS) caption(cr, evText[lastShown], age < FPS / 2 ? age / (FPS / 2.0) : age > 8 * FPS ? (9 * FPS - age) / (double)FPS : 1);
      } else {
        long k = f - runStart - runF; double a = k < FPS ? k / (double)FPS : 1;
        dim(cr, .82 * a); clockstr(drops, cl);
        text(cr, "What happened", VW / 2.0, VH * .32, VH * .06, 1, a, 1);
        snprintf(buf, 200, "%s of rain. Land covers %d%% of the map, from %d%% at the start.", cl, (int)lround(landFrac() * 100), (int)lround(land0 * 100)); text(cr, buf, VW / 2.0, VH * .45, VH * .032, 0, a, 1);
        snprintf(buf, 200, "Highest peak at the start: %d metres. At the end: %d metres.", metres(peak0), metres(peak())); text(cr, buf, VW / 2.0, VH * .53, VH * .032, 0, a, 1);
        snprintf(buf, 200, "Deepest valley cut: %d metres.", deepestCut()); text(cr, buf, VW / 2.0, VH * .61, VH * .032, 0, a, 1);
      }
      cairo_surface_flush(surf);
      unsigned char *d = cairo_image_surface_get_data(surf); int st = cairo_image_surface_get_stride(surf);
      for (int y = 0; y < VH; y++) {
        uint32_t *row = (uint32_t *)(d + y * st); unsigned char *o = rgb + (size_t)y * VW * 3;
        for (int x = 0; x < VW; x++) { uint32_t p = row[x]; o[3 * x] = p >> 16; o[3 * x + 1] = p >> 8; o[3 * x + 2] = p; }
      }
      if (fwrite(rgb, 1, (size_t)VW * VH * 3, stdout) != (size_t)VW * VH * 3) return 2;
    } else {
      double fade = f < 3 * FPS ? f / (3.0 * FPS) : f > total - 8 * FPS ? (total - f) / (8.0 * FPS) : 1;
      double pk = (peak() - SEA) / (1 - SEA), targetF = .85 + .3 * pk;
      int m = mouthsMax; double dripRate = inRun ? (.15 + .08 * m) / FPS : 0;
      if (arnd() < dripRate) trig(SCALE[(int)(arnd() * 8)] * 2, .03, 1.2 + arnd(), arnd());
      while (lastEvA < nEv && inRun) { trig(392, .05, 7, .35); trig(587.33, .035, 6, .65); trig(880, .02, 5, .5); lastEvA++; }
      double rainAmt = f < runStart ? .4 + .6 * (f - titleF > 0 ? (double)(f - titleF) / rulesF : 0) : 1;
      for (int n = 0; n < SPF; n++) {
        droneF += (targetF - droneF) * .000005;
        double base = 65.41 * droneF;
        ph[0] += 2 * M_PI * base / SR; ph[1] += 2 * M_PI * base * 1.5 / SR; ph[2] += 2 * M_PI * base * 2.003 / SR; ph[3] += 2 * M_PI * .05 / SR;
        double dr = sin(ph[0]) + .5 * sin(ph[1]) + .3 * sin(ph[2]);
        lp += (dr - lp) * .02; double L = lp * .09 * (.9 + .1 * sin(ph[3])), R = lp * .09 * (.9 + .1 * cos(ph[3]));
        double nl = arnd() * 2 - 1, nr = arnd() * 2 - 1;     /* rain: band-passed noise */
        rainL += (nl - rainL) * .12; rainR += (nr - rainR) * .12;          /* two gentle low-passes: soft, dark rain */
        rl3 += (rainL - rl3) * .12; rr3 += (rainR - rr3) * .12;
        rl2 += (rl3 - rl2) * .008; rr2 += (rr3 - rr2) * .008;              /* minus the rumble */
        L += (rl3 - rl2) * .09 * rainAmt; R += (rr3 - rr2) * .09 * rainAmt;
        for (int i = 0; i < NV; i++) if (vo[i].on) {
          Voice *v = &vo[i]; v->ph += 2 * M_PI * v->f / SR; if (v->att < 1) v->att += 1.0 / 480;
          double x = sin(v->ph) * v->amp * v->att * v->att; v->amp *= v->dec; if (v->amp < 1e-5) v->on = 0;
          L += x * (1 - v->pan); R += x * v->pan;
        }
        abuf[2 * n] = (short)(tanh(L * 1.4 * fade) * 26000); abuf[2 * n + 1] = (short)(tanh(R * 1.4 * fade) * 26000);
      }
      if (fwrite(abuf, sizeof(short), SPF * 2, stdout) != SPF * 2) return 2;
    }
  }
  if (chap) { long s = (runStart + runF) / FPS; fprintf(chap, "%ld:%02ld:%02ld What happened\n", s / 3600, (s / 60) % 60, s % 60); fclose(chap); }
  if (evf) fclose(evf);
  fprintf(stderr, "done: %ld frames, %d events\n", total, nEv);
  return 0;
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s SEED HOURS [SPEED] [W H]\n", argv[0]); return 1; }
  uint32_t seed = strtoul(argv[1], 0, 10); double hours = atof(argv[2]);
  int speed = argc > 3 ? atoi(argv[3]) : 1;
  if (argc > 5) { VW = atoi(argv[4]); VH = atoi(argv[5]); }
  start(seed);
  if (getenv("SIMONLY")) {
    long frames = (long)(hours * 3600 * FPS);
    yearsPerDrop = 150e6 / ((double)frames * DROPS * speed);
    for (long f = 0; f < frames; f++) {
      frame_step(speed); if (frameN % 30 == 0) events();
      if (f % (frames / 16) == 0 && getenv("FLOWSTAT")) { static float tmpf[N]; int n = 0; for (int i = 0; i < N; i++) if (h[i] > SEA) tmpf[n++] = flow[i] * fscale; int cmp(const void *x, const void *y) { float d = *(float *)x - *(float *)y; return d < 0 ? -1 : d > 0; } qsort(tmpf, n, 4, cmp); fprintf(stderr, "flow p50 %.1f p90 %.1f p99 %.1f p999 %.1f\n", tmpf[n / 2], tmpf[n * 9 / 10], tmpf[n * 99 / 100], tmpf[n * 999 / 1000]); }
      if (f % (frames / 16) == 0) fprintf(stderr, "frame %ld peak %d m cut %d m mouths %d land %.3f\n", f, metres(peak()), deepestCut(), mouths(), landFrac());
    }
    for (int i = 0; i < nEv; i++) { char c[64]; clockstr(evDrop[i], c); fprintf(stderr, "%s  %s\n", c, evText[i]); }
    return 0;
  }
  if (getenv("THUMB")) {
    long target = (long)(atof(getenv("THUMB_AT") ? getenv("THUMB_AT") : "0.3") * hours * 3600 * FPS);
    for (long f = 0; f < target; f++) frame_step(speed);
    cairo_surface_t *ts = cairo_image_surface_create(CAIRO_FORMAT_RGB24, VW, VH);
    LW = VW * 2 / 3; LH = VH * 2 / 3; make_tex(); gsurf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, LW, LH);
    cairo_t *tc = cairo_create(ts); paint_land(); draw_land(tc);
    cairo_surface_write_to_png(ts, getenv("THUMB")); return 0;
  }
  return run(hours, speed, getenv("AUDIO") != NULL);
}
