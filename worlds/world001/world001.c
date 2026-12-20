/*
 * World 001: the grazing plain — video renderer for Worlds Left Running.
 * Writes raw RGB24 frames to stdout; pipe into ffmpeg (see render.sh).
 * Also writes chapters.txt (YouTube chapter list) and events.txt (all field notes).
 *
 * Build: gcc -O3 -march=native -ffast-math -o world001 world001.c $(pkg-config --cflags --libs cairo) -lm
 * Usage: ./world001 SEED HOURS [TICKS_PER_FRAME] [WIDTH HEIGHT]
 */
#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define W 1000.0
#define H 600.0
#define CS 20
#define GX 50
#define GY 30
#define MAXC 4000
#define FPS 30

typedef struct { double spd, size, sense, hue; } Gen;
typedef struct { int kind; double x, y, a, e; int age, last, gen, full; Gen g; } Cr;

static uint32_t rs;
static double rnd(void) {
  uint32_t a = rs += 0x6D2B79F5u;
  uint32_t x = (a ^ (a >> 15)) * (1u | a);
  x = (x + ((x ^ (x >> 7)) * (61u | x))) ^ x;
  return ((x ^ (x >> 14))) / 4294967296.0;
}
static double clampd(double v, double a, double b) { return v < a ? a : v > b ? b : v; }
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static double mut(double v, double s, double a, double b) { return clampd(v + (rnd() - .5) * s, a, b); }

static float grass[GX * GY];
static Cr G[MAXC], Hn[MAXC], tmp[MAXC];
static int nG, nH, t, genMax, huntersGone, g0, recG, recH, peakG, peakH;
static int seenBins[16], binsNow[16];
static Gen lastHunter; static int haveLast, hExt;
static const char *ORD[] = {"", "", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth"};

static const int NB = 10;
static const double NBH[] = {15, 45, 70, 160, 195, 225, 255, 285, 330, 360};
static const char *NBN[] = {"crimson", "amber", "gold", "jade", "teal", "sky", "indigo", "violet", "rose", "crimson"};
static int hbin(double h) { for (int i = 0; i < NB; i++) if (h < NBH[i]) return i == NB - 1 ? 0 : i; return 0; }

/* ---------- events ---------- */
#define MAXEV 4000
static char evText[MAXEV][160];
static int evTick[MAXEV], nEv;
/* per-frame sound cues, filled by tick(), drained by the audio renderer */
#define MAXCUE 64
static double birthX[MAXCUE], killX[MAXCUE]; static int nBirth, nKill;
static void note(const char *s) {
  if (nEv >= MAXEV) return;
  snprintf(evText[nEv], 160, "%s", s);
  evTick[nEv++] = t;
}
static void clockstr(int tk, char *out) {
  int d = tk / 1440, m = tk % 1440;
  sprintf(out, "Day %d, %02d:%02d", d + 1, m / 60, m % 60);
}

static Gen genome(int kind) {
  Gen g;
  if (kind) { g.spd = 1.2; g.size = 5; g.sense = 55; g.hue = 12; }
  else { g.spd = 1; g.size = 3; g.sense = 40; g.hue = 200 + rnd() * 20; }
  return g;
}
static Cr make(int kind, double x, double y, Gen g, int gen) {
  Cr c; memset(&c, 0, sizeof c);
  c.kind = kind; c.x = x; c.y = y; c.a = rnd() * 6.28; c.e = kind ? 2.5 : 1; c.gen = gen; c.g = g;
  return c;
}
static Cr child(Cr *p) {
  Gen g;
  if (p->kind) {
    g.spd = mut(p->g.spd, .3, .5, 3.5); g.size = mut(p->g.size, .6, 3, 9);
    g.sense = mut(p->g.sense, 10, 20, 160); g.hue = mut(p->g.hue, 6, 0, 40);
  } else {
    g.spd = mut(p->g.spd, .2, .3, 2.5); g.size = mut(p->g.size, .4, 1.5, 6);
    g.sense = mut(p->g.sense, 8, 10, 120); g.hue = fmod(p->g.hue + (rnd() - .5) * 22 + 360, 360);
  }
  p->e /= 2; p->last = p->age;
  Cr c = make(p->kind, p->x, p->y, g, p->gen + 1); c.e = p->e;
  if (c.gen > genMax) genMax = c.gen;
  return c;
}
static void steer(Cr *c, double tx, double ty, int away) {
  double a = atan2(ty - c->y, tx - c->x); if (away) a += M_PI;
  double d = a - c->a; d = atan2(sin(d), cos(d));
  c->a += clampd(d, -.25, .25);
}
static void move(Cr *c) {
  c->a += (rnd() - .5) * .3;
  c->x += cos(c->a) * c->g.spd; c->y += sin(c->a) * c->g.spd;
  if (c->x < 0 || c->x > W) { c->a = M_PI - c->a; c->x = clampd(c->x, 0, W); }
  if (c->y < 0 || c->y > H) { c->a = -c->a; c->y = clampd(c->y, 0, H); }
}

static void start(uint32_t seed) {
  rs = seed;
  for (int i = 0; i < GX * GY; i++) grass[i] = .2 + rnd() * .5;
  hExt = 0; nG = nH = t = genMax = huntersGone = g0 = recG = recH = peakG = peakH = 0;
  memset(seenBins, 0, sizeof seenBins);
  for (int i = 0; i < 120; i++) G[nG++] = make(0, rnd() * W, rnd() * H, genome(0), 0);
  for (int i = 0; i < 8; i++) Hn[nH++] = make(1, rnd() * W, rnd() * H, genome(1), 0);
  for (int i = 0; i < nG; i++) seenBins[hbin(G[i].g.hue)] = 1;
  note("The plain opens: 120 grazers, 8 hunters, grass everywhere.");
}

static void events(void) {
  char s[160];
  if (nG > peakG) peakG = nG;
  if (nH > peakH) peakH = nH;
  if (nG > recG + 40 && nG > 200) { recG = nG; snprintf(s, 160, "Grazers reach a new high of %d.", nG); note(s); }
  if (nH > recH + 10 && nH > 20) { recH = nH; snprintf(s, 160, "The hunters number %d now, the most yet.", nH); note(s); }
  if (!nH && !huntersGone) {
    huntersGone = t; hExt++;
    if (hExt == 1) note("The last hunter dies. The plain belongs to the grazers.");
    else if (hExt <= 10) { snprintf(s, 160, "The hunters are gone again, for the %s time.", ORD[hExt]); note(s); }
    else { snprintf(s, 160, "The hunters are gone again. That makes %d times.", hExt); note(s); }
  }
  if (huntersGone && t - huntersGone == 2880) {
    for (int i = 0; i < 5; i++) { Gen g = haveLast ? lastHunter : genome(1); g.spd = mut(g.spd, .3, .5, 3.5); Hn[nH++] = make(1, W - 5, rnd() * H, g, 0); }
    huntersGone = 0; note(haveLast ? "Five hunters wander in from the east, built much like the last ones." : "Five hunters wander in from the east.");
  }
  if (nG < 6 && !g0) {
    g0 = t;
    if (nG) { snprintf(s, 160, "Only %d grazers left alive.", nG); note(s); } else note("The grazers are gone from the plain.");
  }
  if (g0 && t - g0 == 1440) {
    for (int i = 0; i < 12 && nG < MAXC; i++) G[nG++] = make(0, 5, rnd() * H, genome(0), 0);
    g0 = 0; note("A small herd of grazers drifts in from the west.");
  }
  if (t % 300 == 0) {
    memset(binsNow, 0, sizeof binsNow);
    for (int i = 0; i < nG; i++) binsNow[hbin(G[i].g.hue)]++;
    for (int b = 0; b < NB - 1; b++) {
      if (binsNow[b] >= 25 && !seenBins[b]) { seenBins[b] = 1; snprintf(s, 160, "%s %s lineage of grazers has taken hold.", strchr("aeiou", NBN[b][0]) ? "An" : "A", NBN[b]); note(s); }
      if (seenBins[b] && !binsNow[b] && t > 600) { seenBins[b] = 0; snprintf(s, 160, "The %s grazers have died out.", NBN[b]); note(s); }
    }
  }
}

static void tick(void) {
  t++;
  for (int i = 0; i < GX * GY; i++) if (grass[i] < 1) grass[i] += .00045f;
  int nb = 0, n0 = nG;
  for (int i = 0; i < n0; i++) {
    Cr *c = &G[i];
    Cr *threat = NULL; double td = c->g.sense;
    for (int j = 0; j < nH; j++) { double d = hypot(Hn[j].x - c->x, Hn[j].y - c->y); if (d < td) { td = d; threat = &Hn[j]; } }
    if (threat) steer(c, threat->x, threat->y, 1);
    else {
      int gx = clampi((int)(c->x / CS), 0, GX - 1), gy = clampi((int)(c->y / CS), 0, GY - 1);
      if (grass[gy * GX + gx] < .3) {
        int r = (int)(c->g.sense / CS); if (r < 1) r = 1;
        double best = 0; int bx = 0, by = 0;
        for (int k = 0; k < 4; k++) {
          int ox = clampi(gx + (int)((rnd() * 2 - 1) * r), 0, GX - 1), oy = clampi(gy + (int)((rnd() * 2 - 1) * r), 0, GY - 1);
          double v = grass[oy * GX + ox]; if (v > best) { best = v; bx = ox; by = oy; }
        }
        if (best > .4) steer(c, bx * CS + 10, by * CS + 10, 0);
      }
    }
    move(c);
    int gi = clampi((int)(c->y / CS), 0, GY - 1) * GX + clampi((int)(c->x / CS), 0, GX - 1);
    double bite = fmin(grass[gi], .005 * c->g.size);
    grass[gi] -= bite; c->e += bite * 1.2;
    c->e -= .0015 + .0009 * c->g.spd * c->g.spd * c->g.size / 3 + c->g.sense * .00002; c->age++;
    if (c->age > c->last + 400 && c->e > c->g.size * .6 && nG + nb < 700 && nG + nb < MAXC) { G[nG + nb++] = child(c); if (nBirth < MAXCUE) birthX[nBirth++] = c->x / W; }
  }
  nG += nb;
  int k = 0;
  for (int i = 0; i < nG; i++) if (G[i].e > 0 && G[i].age < 9000) tmp[k++] = G[i];
  memcpy(G, tmp, k * sizeof(Cr)); nG = k;

  int hb = 0, h0 = nH;
  for (int i = 0; i < h0; i++) {
    Cr *h = &Hn[i];
    Cr *prey = NULL; double pd = h->full > t ? 0 : h->g.sense;
    for (int j = 0; j < nG; j++) { if (G[j].e <= 0) continue; double d = hypot(G[j].x - h->x, G[j].y - h->y); if (d < pd) { pd = d; prey = &G[j]; } }
    if (prey) {
      steer(h, prey->x, prey->y, 0);
      if (pd < h->g.size + prey->g.size && rnd() < .5) { h->e += .8 + prey->e * .4; prey->e = -1; h->full = t + 150; if (nKill < MAXCUE) killX[nKill++] = h->x / W; }
    }
    move(h);
    h->e -= .002 + .0008 * h->g.spd * h->g.spd * h->g.size / 5 + h->g.sense * .000015; h->age++;
    if (h->age > h->last + 900 && h->e > h->g.size * .7 && nH + hb < nG / 5.0 && nH + hb < MAXC) Hn[nH + hb++] = child(h);
  }
  nH += hb;
  k = 0; for (int i = 0; i < nG; i++) if (G[i].e > 0) tmp[k++] = G[i];
  memcpy(G, tmp, k * sizeof(Cr)); nG = k;
  k = 0; for (int i = 0; i < nH; i++) { if (Hn[i].e > 0 && Hn[i].age < 12000) tmp[k++] = Hn[i]; else { lastHunter = Hn[i].g; haveLast = 1; } }
  memcpy(Hn, tmp, k * sizeof(Cr)); nH = k;
  events();
}

/* ---------- drawing ---------- */
static int VW = 1920, VH = 1080;
static void hsl(double h, double s, double l, double *r, double *g, double *b) {
  h = fmod(h, 360) / 360;
  double q = l < .5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q, tc[3] = {h + 1. / 3, h, h - 1. / 3}, o[3];
  for (int i = 0; i < 3; i++) {
    double x = tc[i]; if (x < 0) x += 1; if (x > 1) x -= 1;
    o[i] = x < 1. / 6 ? p + (q - p) * 6 * x : x < .5 ? q : x < 2. / 3 ? p + (q - p) * (2. / 3 - x) * 6 : p;
  }
  *r = o[0]; *g = o[1]; *b = o[2];
}
static void text(cairo_t *cr, const char *s, double x, double y, double size, int weight, double alpha, int center) {
  cairo_select_font_face(cr, "Inter", CAIRO_FONT_SLANT_NORMAL, weight ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, size);
  cairo_text_extents_t e; cairo_text_extents(cr, s, &e);
  if (center) x -= e.width / 2 + e.x_bearing;
  cairo_set_source_rgba(cr, .9, .93, .91, alpha);
  cairo_move_to(cr, x, y); cairo_show_text(cr, s);
}
static void caption(cairo_t *cr, const char *s, double alpha) {
  if (alpha <= 0) return;
  double size = VH * .032;
  cairo_select_font_face(cr, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, size);
  cairo_text_extents_t e; cairo_text_extents(cr, s, &e);
  double pw = e.x_advance + size * 1.2, ph = size * 1.7, px = (VW - pw) / 2, py = VH * .9 - ph;
  cairo_set_source_rgba(cr, .02, .03, .025, .72 * alpha);
  cairo_rectangle(cr, px, py, pw, ph); cairo_fill(cr);
  text(cr, s, VW / 2.0, py + ph * .68, size, 0, alpha, 1);
}

static cairo_surface_t *gsurf;
static void draw_world(cairo_t *cr) {
  unsigned char *d = cairo_image_surface_get_data(gsurf); int st = cairo_image_surface_get_stride(gsurf);
  cairo_surface_flush(gsurf);
  for (int y = 0; y < GY; y++) for (int x = 0; x < GX; x++) {
    double v = grass[y * GX + x]; uint32_t *px = (uint32_t *)(d + y * st) + x;
    int r = 14 + v * 34, g = 22 + v * 100, b = 16 + v * 30;
    *px = 0xff000000u | (r << 16) | (g << 8) | b;
  }
  cairo_surface_mark_dirty(gsurf);
  double sx = VW / W, sy = VH / H;
  cairo_save(cr); cairo_scale(cr, VW / (double)GX, VH / (double)GY);
  cairo_set_source_surface(cr, gsurf, 0, 0);
  cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
  cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
  cairo_paint(cr); cairo_restore(cr);
  double r, g, b;
  for (int i = 0; i < nG; i++) {
    hsl(G[i].g.hue, .75, .74, &r, &g, &b); cairo_set_source_rgb(cr, r, g, b);
    cairo_arc(cr, G[i].x * sx, G[i].y * sy, G[i].g.size * sx * 1.6, 0, 6.2832); cairo_fill(cr);
  }
  for (int i = 0; i < nH; i++) {
    Cr *h = &Hn[i]; double s = h->g.size * sx * 1.4;
    hsl(h->g.hue, .85, .6, &r, &g, &b); cairo_set_source_rgb(cr, r, g, b);
    cairo_save(cr); cairo_translate(cr, h->x * sx, h->y * sy); cairo_rotate(cr, h->a);
    cairo_move_to(cr, s * 1.6, 0); cairo_line_to(cr, -s, s); cairo_line_to(cr, -s, -s); cairo_close_path(cr); cairo_fill(cr);
    cairo_restore(cr);
  }
}
static void dim(cairo_t *cr, double a) { cairo_set_source_rgba(cr, .03, .05, .04, a); cairo_paint(cr); }

/* ---------- sound ----------
 * Quiet generative score driven by the world:
 *   drone   D and A, fuller when the grass is lush, brighter when grazers are many
 *   grains  soft high notes in D minor pentatonic when grazers are born, panned to where
 *   knocks  low muted notes when a hunter catches a grazer
 *   pulse   a slow low heartbeat whose pace follows the number of hunters
 *   bells   a three-note bell for every caption
 * Output: raw s16le stereo, 48 kHz, 1600 samples per video frame, to stdout.
 */
#define SR 48000
#define SPF (SR / FPS)
typedef struct { double f, ph, amp, dec, pan, att; int on; } Voice;
#define NV 48
static Voice vo[NV];
static void trig(double f, double amp, double secs, double pan) {
  int k = 0; double q = 1e9;
  for (int i = 0; i < NV; i++) { if (!vo[i].on) { k = i; break; } if (vo[i].amp < q) { q = vo[i].amp; k = i; } }
  vo[k].f = f; vo[k].ph = 0; vo[k].amp = amp; vo[k].dec = exp(-6.9 / (secs * SR)); vo[k].pan = pan; vo[k].att = 0; vo[k].on = 1;
}
static const double PENTA[] = {293.66, 349.23, 392.00, 440.00, 523.25, 587.33, 698.46, 783.99};
#define NC 4
static const int CL[NC] = {1557, 1617, 1491, 1422}, CR[NC] = {1580, 1640, 1514, 1445};
static float cbl[NC][1700], cbr[NC][1700]; static int cil[NC], cir[NC]; static float cfl[NC], cfr[NC];
static double reverb(float x, float *bufs, int *idx, float *filt, const int *len, float b[][1700]) {
  (void)bufs; double out = 0;
  for (int i = 0; i < NC; i++) {
    float y = b[i][idx[i]]; filt[i] = y * .6f + filt[i] * .4f;
    b[i][idx[i]] = x + filt[i] * .8f; if (++idx[i] >= len[i]) idx[i] = 0; out += y;
  }
  return out / NC;
}
static int render_audio(double hours, int tpf) {
  int titleF = 5 * FPS, rulesF = 28 * FPS, endF = 15 * FPS;
  long runF = (long)(hours * 3600 * FPS) - titleF - rulesF - endF; if (runF < FPS) runF = FPS;
  long total = titleF + rulesF + runF + endF, runStart = titleF + rulesF;
  short *buf = malloc(SPF * 2 * sizeof(short));
  double p1 = 0, p2 = 0, p3 = 0, lp = 0, lpr = 0, dAmp = 0, cut = 300, pulseT = 0, lfo = 0;
  int lastEv = 0; uint32_t keep = rs; rs = 0x5eed1234u ^ keep; double rr; (void)rr;
  uint32_t simrs = keep; (void)simrs;
  for (long f = 0; f < total; f++) {
    nBirth = nKill = 0;
    if (f >= runStart && f < runStart + runF) { rs = simrs; for (int i = 0; i < tpf; i++) tick(); simrs = rs; }
    rs ^= (uint32_t)f * 2654435761u; /* audio randomness, kept apart from the world's */
    double lush = 0; for (int i = 0; i < GX * GY; i++) lush += grass[i]; lush /= GX * GY;
    double gN = fmin(nG / 400.0, 1.5), hN = fmin(nH / 50.0, 1.2);
    double tgtAmp = .07 + .09 * lush, tgtCut = 250 + 1400 * gN;
    double fade = 1;
    if (f < 3 * FPS) fade = f / (3.0 * FPS);
    if (f > total - 8 * FPS) fade = (total - f) / (8.0 * FPS);
    int inRun = f >= runStart && f < runStart + runF;
    if (inRun) {
      for (int i = 0, b = 0; i < nBirth && b < 2; i++) if (rnd() < .12 && ++b) trig(PENTA[(int)(rnd() * 8)] * (rnd() < .3 ? 2 : 1), .035, .9 + rnd(), birthX[i]);
      for (int i = 0; i < nKill && i < 1; i++) trig(73.42 * (rnd() < .5 ? 1 : 1.5), .10, 1.4, killX[i]);
      while (lastEv < nEv) {
        if (lastEv > 0) { trig(587.33, .05, 7, .35); trig(880.0, .035, 6, .65); trig(1396.9, .02, 5, .5); }
        lastEv++;
      }
    }
    for (int n = 0; n < SPF; n++) {
      dAmp += (tgtAmp - dAmp) * .00002; cut += (tgtCut - cut) * .00002;
      lfo += 2 * M_PI * .03 / SR;
      p1 += 2 * M_PI * 73.42 / SR; p2 += 2 * M_PI * 110.0 / SR; p3 += 2 * M_PI * 147.2 * (1 + .002 * sin(lfo * 3)) / SR;
      double dr = sin(p1) + .55 * sin(p2) + .35 * sin(p3) + .15 * sin(3 * p1);
      double a = 1 - exp(-2 * M_PI * cut / SR);
      lp += (dr - lp) * a; lpr += (dr * (.9 + .1 * sin(lfo)) - lpr) * a;
      double L = lp * dAmp * (.85 + .15 * sin(lfo)), R = lpr * dAmp * (.85 + .15 * cos(lfo));
      if (inRun && nH > 0) {
        pulseT += (0.35 + 0.9 * hN) / SR;
        if (pulseT >= 1) { pulseT -= 1; trig(55.0, .07 * fmin(1, hN * 2), .35, .5); }
      }
      double vl = 0, vr = 0;
      for (int i = 0; i < NV; i++) if (vo[i].on) {
        Voice *v = &vo[i]; v->ph += 2 * M_PI * v->f / SR;
        if (v->att < 1) v->att += 1.0 / 480; double x = sin(v->ph) * v->amp * v->att * v->att; v->amp *= v->dec; if (v->amp < 1e-5) v->on = 0;
        vl += x * (1 - v->pan); vr += x * v->pan;
      }
      double wl = reverb((float)(vl + L * .3), 0, cil, cfl, CL, cbl), wr = reverb((float)(vr + R * .3), 0, cir, cfr, CR, cbr);
      double ol = (L + vl * .8 + wl * .9) * fade, orr = (R + vr * .8 + wr * .9) * fade;
      buf[2 * n] = (short)(tanh(ol * 1.4) * 26000); buf[2 * n + 1] = (short)(tanh(orr * 1.4) * 26000);
    }
    if (fwrite(buf, sizeof(short), SPF * 2, stdout) != SPF * 2) return 2;
  }
  return 0;
}

static const char *RULES[] = {
  "The rules of this world",
  "Grass covers the plain and grows back slowly where it is eaten.",
  "Grazers eat grass. Hunters eat grazers.",
  "Every creature carries genes for speed, size, sense range and colour.",
  "Fast, large or far-sighted creatures burn energy faster.",
  "Well-fed creatures breed, passing on their genes with small mutations.",
  "Hunters only breed while there are at least five grazers per hunter.",
  "If either kind is nearly wiped out, a few newcomers wander in later.",
  "Nothing else is scripted. One frame is one simulated minute.",
};

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s SEED HOURS [TICKS_PER_FRAME] [W H]\n", argv[0]); return 1; }
  uint32_t seed = strtoul(argv[1], 0, 10);
  double hours = atof(argv[2]);
  int tpf = argc > 3 ? atoi(argv[3]) : 1;
  if (argc > 5) { VW = atoi(argv[4]); VH = atoi(argv[5]); }
  int titleF = 5 * FPS, rulesF = 28 * FPS, endF = 15 * FPS;
  long runF = (long)(hours * 3600 * FPS) - titleF - rulesF - endF;
  if (runF < FPS) runF = FPS;
  long total = titleF + rulesF + runF + endF;

  cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, VW, VH);
  gsurf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, GX, GY);
  cairo_t *cr = cairo_create(surf);
  unsigned char *rgb = malloc((size_t)VW * VH * 3);
  start(seed);
  if (getenv("AUDIO")) return render_audio(hours, tpf);
  if (getenv("THUMB")) { /* still for thumbnails: first busy moment after day 5 */
    while (t < 1440 * 5 || nH < 25 || nG < 250) { tick(); if (t > 864000) break; }
    cairo_surface_t *ts = cairo_image_surface_create(CAIRO_FORMAT_RGB24, VW, VH);
    gsurf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, GX, GY);
    cairo_t *tc = cairo_create(ts); draw_world(tc);
    cairo_surface_write_to_png(ts, getenv("THUMB"));
    fprintf(stderr, "thumb at tick %d: %d grazers, %d hunters\n", t, nG, nH); return 0;
  }
  if (getenv("SIMONLY")) { long n = (long)(hours * 3600 * FPS) * tpf; for (long i = 0; i < n; i++) { tick(); if (i % 43200 == 0) fprintf(stderr, "day %ld G %d H %d gen %d\n", i / 1440, nG, nH, genMax); } for (int i = 0; i < nEv; i++) { char c[64]; clockstr(evTick[i], c); fprintf(stderr, "%s %s\n", c, evText[i]); } return 0; }
  long runStart = titleF + rulesF;
  int lastShown = -1; long capFrame = -100000;
  FILE *chap = fopen("chapters.txt", "w"), *evf = fopen("events.txt", "w");
  if (chap) fprintf(chap, "0:00 The rules\n");
  long lastChap = 0; int chapN = 1;
  char cl[64], buf[200];

  for (long f = 0; f < total; f++) {
    long rf = f - runStart;
    if (f >= runStart && f < runStart + runF) for (int i = 0; i < tpf; i++) tick();
    draw_world(cr);
    if (f < titleF) {
      double a = f < titleF - FPS ? 1 : (titleF - f) / (double)FPS;
      dim(cr, .82 * fmax(a, .5));
      text(cr, "World 001", VW / 2.0, VH * .44, VH * .05, 0, a, 1);
      text(cr, "The grazing plain", VW / 2.0, VH * .56, VH * .09, 1, a, 1);
    } else if (f < runStart) {
      long k = f - titleF; double a = k < FPS ? k / (double)FPS : k > rulesF - FPS ? (rulesF - k) / (double)FPS : 1;
      dim(cr, .5 + .32 * a);
      text(cr, RULES[0], VW * .1, VH * .2, VH * .055, 1, a, 0);
      for (int i = 1; i < 9; i++) text(cr, RULES[i], VW * .1, VH * (.3 + i * .065), VH * .03, 0, a, 0);
      if (chap && f == titleF) { /* rules chapter already written at 0:00 */ }
    } else if (rf < runF) {
      if (rf == 0 && chap) { long s = runStart / FPS; fprintf(chap, "%ld:%02ld The plain opens\n", s / 60, s % 60); lastChap = runStart; chapN++; }
      while (lastShown + 1 < nEv) {
        lastShown++; capFrame = f;
        clockstr(evTick[lastShown], cl);
        long s = f / FPS;
        if (evf) fprintf(evf, "%ld:%02ld:%02ld\t%s\t%s\n", s / 3600, (s / 60) % 60, s % 60, cl, evText[lastShown]);
        int notable = !strstr(evText[lastShown], "new high") && !strstr(evText[lastShown], "most yet");
        if (chap && lastShown > 0 && notable && f - lastChap > 5L * 60 * FPS) {
          fprintf(chap, "%ld:%02ld:%02ld %s\n", s / 3600, (s / 60) % 60, s % 60, evText[lastShown]);
          lastChap = f; chapN++;
        }
      }
      clockstr(t, cl); text(cr, cl, VW * .025, VH * .05, VH * .022, 0, .7, 0);
      long age = f - capFrame;
      if (lastShown >= 0 && age < 9 * FPS) caption(cr, evText[lastShown], age < FPS / 2 ? age / (FPS / 2.0) : age > 8 * FPS ? (9 * FPS - age) / (double)FPS : 1);
    } else {
      long k = f - runStart - runF; double a = k < FPS ? k / (double)FPS : 1;
      dim(cr, .82 * a);
      clockstr(t, cl);
      snprintf(buf, 200, "%s. %s", cl, nH ? "Both kinds still share the plain." : "The grazers have the plain to themselves.");
      text(cr, "What happened", VW / 2.0, VH * .32, VH * .06, 1, a, 1);
      text(cr, buf, VW / 2.0, VH * .45, VH * .032, 0, a, 1);
      snprintf(buf, 200, "Most grazers at once: %d. Most hunters at once: %d.", peakG, peakH);
      text(cr, buf, VW / 2.0, VH * .53, VH * .032, 0, a, 1);
      snprintf(buf, 200, "%d field notes, %d generations deep.", nEv, genMax);
      text(cr, buf, VW / 2.0, VH * .61, VH * .032, 0, a, 1);
    }
    cairo_surface_flush(surf);
    unsigned char *d = cairo_image_surface_get_data(surf); int st = cairo_image_surface_get_stride(surf);
    for (int y = 0; y < VH; y++) {
      uint32_t *row = (uint32_t *)(d + y * st); unsigned char *o = rgb + (size_t)y * VW * 3;
      for (int x = 0; x < VW; x++) { uint32_t p = row[x]; o[3 * x] = p >> 16; o[3 * x + 1] = p >> 8; o[3 * x + 2] = p; }
    }
    if (fwrite(rgb, 1, (size_t)VW * VH * 3, stdout) != (size_t)VW * VH * 3) return 2;
  }
  if (chap) { fprintf(chap, "%ld:%02ld:%02ld What happened\n", (runStart + runF) / FPS / 3600, ((runStart + runF) / FPS / 60) % 60, ((runStart + runF) / FPS) % 60); fclose(chap); }
  if (evf) fclose(evf);
  fprintf(stderr, "done: %ld frames, %d events, %d chapters\n", total, nEv, chapN + 1);
  return 0;
}
