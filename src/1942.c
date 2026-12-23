/*****************************************************************************
 *  1942-style vertical shooter for the LPC1768 (MCB1700) + GLCD
 *
 *  Files in the project:
 *     Game1942.c, Peripheral.c/.h, Player.c, Enemy.c, Player_Bullet.c, Enemy_Bullet.c
 *
 *  Controls : Joystick moves the plane anywhere on screen.
 *             Player fires paired bullets continuously at a steady rate.
 *             SELECT starts / exits.
 *
 *  Rendering: there is no frame buffer (not enough RAM), so every object
 *             remembers where it was last drawn. Each update erases only
 *             the pixels an object has left, then redraws active objects.
 *             Sprite pixels equal to 0x0000 are treated as transparent.
 *
 *  Background: a procedural ocean (vertical gradient + islands + clouds +
 *             wave marks).  It is described by a small shape table and can be
 *             regenerated for any rectangle, so erasing a sprite simply
 *             repaints the scenery underneath it.
 *****************************************************************************/
#include <LPC17xx.H>
#include <string.h>
#include "GLCD.h"
#include "Peripheral.h"

extern const unsigned char player[];        /* 48 x 48 */
extern const unsigned char enemy[];         /* 40 x 40 */
extern const unsigned char player_bullet[]; /*  6 x 24 */
extern const unsigned char enemy_bullet[];  /*  8 x 16 */

/* ------------------------------------------------------------------------- */
/*  Configuration                                                            */
/* ------------------------------------------------------------------------- */
#define SCREEN_W        320
#define SCREEN_H        240
#define HUD_H           28              /* HUD panel height in pixels         */
#define PLAY_TOP        HUD_H

#define RGB565(r, g, b) ((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3))

#define FPS             33              /* approximately 33 updates per second */
#define TICKS_PER_FRAME 3               /* 3 x 10 ms = approximately 30 ms */

#define PLAYER_W        48
#define PLAYER_H        48
#define ENEMY_W         40
#define ENEMY_H         40
#define PBUL_W          6
#define PBUL_H          24
#define EBUL_W          8
#define EBUL_H          16

#define MAX_ENEMIES     5               /* never more than 5 planes at once   */
#define MAX_EBUL        48
#define MAX_PBUL        24

#define START_LIVES     3
#define INVULN_FRAMES   (2 * FPS)       /* approximately 2 seconds             */
#define KILL_SCORE      100

/* Player */
#define PLAYER_SPEED16       68          /* 4.25 pixels/update */
#define PLAYER_DIAG_SPEED16  48          /* diagonal component: about 3 px/update */
#define PLAYER_BULLET_SPEED16 48         /* 3.0 pixels/update */
#define PFIRE_INTERVAL       26          /* two bullets about every 0.78 seconds */

/* Enemy gun positions (x offsets of the 4 engine pods, y offset below) */
#define GUN_Y           31
static const int gun_x[4] = { 5, 13, 27, 35 };

/* Three explicit stages, measured in game updates (about 33 per second). */
#define LEVEL_2_FRAME   (8 * FPS)       /* Level 2 begins after about 8 s */
#define LEVEL_3_FRAME   (20 * FPS)      /* Level 3 begins after about 20 s */

/* Hit boxes (x offset, y offset, width, height) - tighter than the sprites */
#define PHB_X 12
#define PHB_Y 10
#define PHB_W 24
#define PHB_H 30
#define EHB_X 2
#define EHB_Y 4
#define EHB_W 36
#define EHB_H 34
#define PBHB_X 0
#define PBHB_Y 1
#define PBHB_W 6
#define PBHB_H 21
#define EBHB_X 2
#define EBHB_Y 2
#define EBHB_W 4
#define EBHB_H 12

/* ------------------------------------------------------------------------- */
/*  Colour palette                                                           */
/* ------------------------------------------------------------------------- */
/* HUD */
#define HUD_BG      RGB565(8, 16, 48)
#define HUD_LINE    RGB565(255, 200, 40)
#define HUD_DIVIDER RGB565(40, 56, 110)
#define HUD_LABEL   RGB565(130, 170, 230)
#define HUD_VALUE   RGB565(255, 255, 255)
#define HUD_GOLD    RGB565(255, 200, 40)
#define HUD_CYAN    RGB565(80, 230, 255)
#define HUD_ICON_BG RGB565(26, 44, 96)
#define HUD_PIP_OFF RGB565(40, 56, 110)

/* Ocean scenery */
#define SEA_TOP_R   24
#define SEA_TOP_G   120
#define SEA_TOP_B   200
#define SEA_BOT_R   0
#define SEA_BOT_G   64
#define SEA_BOT_B   150

#define C_WAVE      RGB565(110, 185, 235)
#define C_SHALLOW   RGB565(70, 170, 205)
#define C_SAND      RGB565(232, 214, 150)
#define C_GRASS     RGB565(70, 155, 70)
#define C_FOREST    RGB565(34, 110, 48)
#define C_CSHADOW   RGB565(0, 45, 115)
#define C_CLOUD_LO  RGB565(196, 214, 236)
#define C_CLOUD     RGB565(230, 240, 250)

/* Menu-style panels for the title / game-over screens */
#define PANEL_FILL  RGB565(8, 16, 48)
#define PANEL_EDGE  RGB565(255, 200, 40)
#define PANEL_MUTED RGB565(170, 195, 235)

/* ------------------------------------------------------------------------- */
/*  Types and state                                                          */
/* ------------------------------------------------------------------------- */
typedef struct {
    int x16, y16;           /* position, 1/16 pixel units (smooth slow speeds) */
    int vx16, vy16;         /* velocity, 1/16 pixel per frame                  */
    int ox, oy;             /* where it was last drawn on the LCD              */
    unsigned char active;
    unsigned char drawn;    /* 1 = pixels currently on screen at (ox,oy)       */
    int timer;              /* enemy: frames until next volley                 */
} Obj;

static Obj plane;
static Obj enemies[MAX_ENEMIES];
static Obj ebul[MAX_EBUL];
static Obj pbul[MAX_PBUL];

static int  score, lives, invuln, frame;
static int  spawn_cd, pfire_cd;
static int  high_score;                 /* kept while the board stays powered */
static int  best_at_start;
static int  shown_score, shown_high, shown_lives, shown_level;
static unsigned long tick_accumulator;

extern volatile unsigned long ticks;   /* IRQ.c increments every 10 ms, wraps at 15 */
extern volatile unsigned char ClockANI; /* retained for IRQ.c compatibility */
static unsigned long last_tick;
static unsigned int rng_state = 2463534242u;

#define PX(o) ((o)->x16 >> 4)
#define PY(o) ((o)->y16 >> 4)

#define ROWBUF 48
static unsigned short rowbuf[ROWBUF];       /* scratch row for sprite drawing   */
static unsigned short linebuf[SCREEN_W];    /* scratch row for backgrounds/text */
static unsigned short rowcolor[SCREEN_H];   /* sea gradient colour per scanline */

/* ------------------------------------------------------------------------- */
/*  Small helpers                                                            */
/* ------------------------------------------------------------------------- */
static unsigned int rnd(void) {         /* xorshift32 */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static unsigned int isqrt(unsigned int n) {
    unsigned int r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b) {
        if (n >= r + b) { n -= r + b; r = (r >> 1) + b; }
        else            { r >>= 1; }
        b >>= 2;
    }
    return r;
}

static int overlap(int ax, int ay, int aw, int ah,
                   int bx, int by, int bw, int bh) {
    return (ax < bx + bw) && (bx < ax + aw) && (ay < by + bh) && (by < ay + ah);
}

static void put_num(unsigned char *d, int digits, int v) {
    int i;
    for (i = digits - 1; i >= 0; i--) {
        d[i] = (unsigned char)('0' + (v % 10));
        v /= 10;
    }
}

/* ------------------------------------------------------------------------- */
/*  Levels and movement speeds                                               */
/* ------------------------------------------------------------------------- */
static int level_now(void) {
    if (frame < LEVEL_2_FRAME) return 1;
    if (frame < LEVEL_3_FRAME) return 2;
    return 3;
}

static int guns_now(void) {
    int level = level_now();
    if (level == 1) return 0;
    if (level == 2) return 2;
    return 4;
}

/* Speeds are in sixteenths of a pixel per update. */
static int enemy_speed16(void) {
    int level = level_now();
    if (level == 1) return 19;           /* 1.19 px/update */
    if (level == 2) return 27;           /* 1.69 px/update */
    return 34;                           /* 2.125 px/update */
}

static int bullet_speed16(void) {
    int level = level_now();
    if (level == 2) return 56;           /* 3.5 px/update */
    return 72;                           /* 4.5 px/update in Level 3 */
}

static int player_bullet_speed16(void) {
    return PLAYER_BULLET_SPEED16;
}

static int spawn_interval(void) {
    int level = level_now();
    if (level == 1) return 70;           /* one spawn about every 2.1 s */
    if (level == 2) return 48;           /* about every 1.44 s */
    return 34;                           /* about every 1.02 s */
}

/* ------------------------------------------------------------------------- */
/*  Procedural ocean background                                              */
/* ------------------------------------------------------------------------- */
/* Each shape is an ellipse (rect = 0) or a rectangle (rect = 1) given by its
   centre and half-sizes.  Later entries are painted on top of earlier ones. */
typedef struct {
    short cx, cy, rx, ry;
    unsigned short color;
    unsigned char rect;
} Scene;

static const Scene scenery[] = {
    /* ---- wave marks (1 pixel high dashes) ---- */
    {  30,  45, 5, 0, C_WAVE, 1 }, { 120,  38, 6, 0, C_WAVE, 1 },
    { 210,  52, 5, 0, C_WAVE, 1 }, { 285,  40, 6, 0, C_WAVE, 1 },
    {  70, 128, 5, 0, C_WAVE, 1 }, { 150, 112, 6, 0, C_WAVE, 1 },
    { 215, 120, 5, 0, C_WAVE, 1 }, { 300,  98, 6, 0, C_WAVE, 1 },
    {  20, 170, 6, 0, C_WAVE, 1 }, { 105, 165, 5, 0, C_WAVE, 1 },
    { 185, 182, 6, 0, C_WAVE, 1 }, { 285, 205, 5, 0, C_WAVE, 1 },
    {  55, 218, 6, 0, C_WAVE, 1 }, { 120, 230, 5, 0, C_WAVE, 1 },
    { 235, 226, 6, 0, C_WAVE, 1 }, { 305, 232, 5, 0, C_WAVE, 1 },
    { 180,  80, 5, 0, C_WAVE, 1 }, {  12, 100, 5, 0, C_WAVE, 1 },

    /* ---- island 1 (left) ---- */
    {  58,  96, 40, 22, C_SHALLOW, 0 },
    {  58,  96, 32, 16, C_SAND,    0 },
    {  56,  95, 24, 11, C_GRASS,   0 },
    {  52,  93, 12,  6, C_FOREST,  0 },
    {  66,  98,  9,  5, C_FOREST,  0 },

    /* ---- island 2 (right) ---- */
    { 262, 168, 46, 25, C_SHALLOW, 0 },
    { 262, 168, 38, 19, C_SAND,    0 },
    { 260, 167, 29, 13, C_GRASS,   0 },
    { 254, 165, 14,  7, C_FOREST,  0 },
    { 272, 171, 10,  5, C_FOREST,  0 },

    /* ---- island 3 (bottom middle) ---- */
    { 178, 222, 26, 14, C_SHALLOW, 0 },
    { 178, 222, 20,  9, C_SAND,    0 },
    { 178, 221, 14,  6, C_GRASS,   0 },

    /* ---- cloud 1: shadow, underside, top ---- */
    { 146,  74, 30, 9, C_CSHADOW, 0 }, { 126,  78, 18, 7, C_CSHADOW, 0 }, { 168,  79, 20, 7, C_CSHADOW, 0 },
    { 132,  60, 30, 9, C_CLOUD_LO, 0 }, { 112,  64, 18, 7, C_CLOUD_LO, 0 }, { 154,  65, 20, 7, C_CLOUD_LO, 0 }, { 136, 55, 18, 6, C_CLOUD_LO, 0 },
    { 132,  58, 30, 9, C_CLOUD,    0 }, { 112,  62, 18, 7, C_CLOUD,    0 }, { 154,  63, 20, 7, C_CLOUD,    0 }, { 136, 53, 18, 6, C_CLOUD,    0 },

    /* ---- cloud 2 ---- */
    { 254, 116, 28, 8, C_CSHADOW, 0 }, { 236, 120, 16, 6, C_CSHADOW, 0 }, { 272, 120, 18, 6, C_CSHADOW, 0 },
    { 240, 102, 28, 8, C_CLOUD_LO, 0 }, { 222, 106, 16, 6, C_CLOUD_LO, 0 }, { 258, 106, 18, 6, C_CLOUD_LO, 0 }, { 244, 97, 16, 5, C_CLOUD_LO, 0 },
    { 240, 100, 28, 8, C_CLOUD,    0 }, { 222, 104, 16, 6, C_CLOUD,    0 }, { 258, 104, 18, 6, C_CLOUD,    0 }, { 244, 95, 16, 5, C_CLOUD,    0 },

    /* ---- cloud 3 ---- */
    {  84, 206, 26, 8, C_CSHADOW, 0 }, {  68, 210, 14, 6, C_CSHADOW, 0 }, { 100, 210, 16, 6, C_CSHADOW, 0 },
    {  70, 192, 26, 8, C_CLOUD_LO, 0 }, {  54, 196, 14, 6, C_CLOUD_LO, 0 }, {  86, 196, 16, 6, C_CLOUD_LO, 0 }, {  74, 187, 14, 5, C_CLOUD_LO, 0 },
    {  70, 190, 26, 8, C_CLOUD,    0 }, {  54, 194, 14, 6, C_CLOUD,    0 }, {  86, 194, 16, 6, C_CLOUD,    0 }, {  74, 185, 14, 5, C_CLOUD,    0 },

    /* ---- cloud 4 (small) ---- */
    { 202, 156, 20, 6, C_CSHADOW, 0 }, { 188, 159, 12, 5, C_CSHADOW, 0 }, { 216, 159, 12, 5, C_CSHADOW, 0 },
    { 190, 142, 20, 6, C_CLOUD_LO, 0 }, { 176, 145, 12, 5, C_CLOUD_LO, 0 }, { 204, 145, 12, 5, C_CLOUD_LO, 0 },
    { 190, 140, 20, 6, C_CLOUD,    0 }, { 176, 143, 12, 5, C_CLOUD,    0 }, { 204, 143, 12, 5, C_CLOUD,    0 }
};

#define SCENE_COUNT ((int)(sizeof(scenery) / sizeof(scenery[0])))

/* Pre-compute the vertical sea gradient, one colour per scanline. */
static void bg_init(void) {
    int y, r, g, b;
    for (y = 0; y < SCREEN_H; y++) {
        r = SEA_TOP_R + (SEA_BOT_R - SEA_TOP_R) * y / (SCREEN_H - 1);
        g = SEA_TOP_G + (SEA_BOT_G - SEA_TOP_G) * y / (SCREEN_H - 1);
        b = SEA_TOP_B + (SEA_BOT_B - SEA_TOP_B) * y / (SCREEN_H - 1);
        rowcolor[y] = (unsigned short)RGB565(r, g, b);
    }
}

/* Fill buf[0..w-1] with the background pixels of scanline y, columns x..x+w-1 */
static void bg_fill_row(int x, int y, int w, unsigned short *buf) {
    int i, k, dy, half, x0, x1;
    const Scene *s;
    unsigned short base = rowcolor[y];

    for (i = 0; i < w; i++) buf[i] = base;
    for (k = 0; k < SCENE_COUNT; k++) {
        s = &scenery[k];
        dy = y - s->cy;
        if (dy < 0) dy = -dy;
        if (dy > s->ry) continue;
        if (s->rect || s->ry == 0)
            half = s->rx;
        else
            half = (int)isqrt((unsigned int)((s->rx * s->rx * (s->ry * s->ry - dy * dy))
                                              / (s->ry * s->ry)));
        x0 = s->cx - half;
        x1 = s->cx + half;
        if (x0 < x) x0 = x;
        if (x1 > x + w - 1) x1 = x + w - 1;
        for (i = x0; i <= x1; i++) buf[i - x] = s->color;
    }
}

/* Paint scanlines y0 .. y1-1 across the full screen width. */
static void bg_draw(int y0, int y1) {
    int y;
    if (y0 < 0) y0 = 0;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    for (y = y0; y < y1; y++) {
        bg_fill_row(0, y, SCREEN_W, linebuf);
        GLCD_Bitmap(0, y, SCREEN_W, 1, (unsigned char *)linebuf);
    }
}

/* ------------------------------------------------------------------------- */
/*  Drawing primitives                                                       */
/* ------------------------------------------------------------------------- */
/* Flat-colour rectangle (used for panels and the HUD). */
static void fill_flat(int x, int y, int w, int h, unsigned short color) {
    int r, i;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    for (i = 0; i < w; i++) linebuf[i] = color;
    for (r = y; r < y + h; r++)
        GLCD_Bitmap(x, r, w, 1, (unsigned char *)linebuf);
}

/* Restore the ocean under a rectangle (gameplay area only: never the HUD). */
static void fill_rect(int x, int y, int w, int h) {
    int x1 = x + w, y1 = y + h, r;
    if (x < 0) x = 0;
    if (y < PLAY_TOP) y = PLAY_TOP;    /* never erase the HUD */
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (x >= x1 || y >= y1) return;
    for (r = y; r < y1; r++) {
        bg_fill_row(x, r, x1 - x, linebuf);
        GLCD_Bitmap(x, r, x1 - x, 1, (unsigned char *)linebuf);
    }
}

/* Draw a sprite with clipping; transparent (0x0000) pixels show the ocean so
   the whole rectangle is written in one pass (no flicker inside the sprite). */
static void draw_sprite(int x, int y, int w, int h, const unsigned char *spr) {
    int r, c, sy;
    int x0 = (x < 0) ? -x : 0;
    int x1 = (x + w > SCREEN_W) ? (SCREEN_W - x) : w;
    const unsigned char *p;
    unsigned short v;

    if (x0 >= x1) return;
    for (r = 0; r < h; r++) {
        sy = y + r;
        if (sy < PLAY_TOP || sy >= SCREEN_H) continue; /* gameplay only */
        bg_fill_row(x + x0, sy, x1 - x0, rowbuf);      /* ocean underneath  */
        p = spr + (r * w + x0) * 2;
        for (c = x0; c < x1; c++) {
            v = (unsigned short)(p[0] | (p[1] << 8));
            p += 2;
            if (v) rowbuf[c - x0] = v;
        }
        GLCD_Bitmap(x + x0, sy, x1 - x0, 1, (unsigned char *)rowbuf);
    }
}

/* Erase only the part of the old rectangle that the new one doesn't cover. */
static void erase_moved(int ox, int oy, int nx, int ny, int w, int h) {
    int dx = nx - ox, dy = ny - oy, ry, rh;
    if (dx == 0 && dy == 0) return;
    if (dx >= w || -dx >= w || dy >= h || -dy >= h) {   /* no overlap */
        fill_rect(ox, oy, w, h);
        return;
    }
    if (dy > 0)      fill_rect(ox, oy, w, dy);              /* top strip    */
    else if (dy < 0) fill_rect(ox, oy + h + dy, w, -dy);    /* bottom strip */
    ry = (dy > 0) ? oy + dy : oy;
    rh = h - ((dy < 0) ? -dy : dy);
    if (dx > 0)      fill_rect(ox, ry, dx, rh);             /* left strip   */
    else if (dx < 0) fill_rect(ox + w + dx, ry, -dx, rh);   /* right strip  */
}

static void erase_obj(Obj *o, int w, int h, int shown) {
    if (!o->drawn) return;
    if (shown) {
        erase_moved(o->ox, o->oy, PX(o), PY(o), w, h);
    } else {
        fill_rect(o->ox, o->oy, w, h);
        o->drawn = 0;
    }
}

static void draw_obj(Obj *o, int w, int h, const unsigned char *spr, int shown) {
    if (!shown) return;
    o->ox = PX(o);
    o->oy = PY(o);
    o->drawn = 1;
    draw_sprite(o->ox, o->oy, w, h, spr);
}

/* ------------------------------------------------------------------------- */
/*  Small bitmap font (5x7, scalable) for the HUD and menus                  */
/* ------------------------------------------------------------------------- */
static const char font_chars[] = "0123456789SCOREHILVGAM- ";

static const unsigned char font_rows[24][7] = {
    { 0x0E,0x11,0x13,0x15,0x19,0x11,0x0E },  /* 0 */
    { 0x04,0x0C,0x04,0x04,0x04,0x04,0x0E },  /* 1 */
    { 0x0E,0x11,0x01,0x02,0x04,0x08,0x1F },  /* 2 */
    { 0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E },  /* 3 */
    { 0x02,0x06,0x0A,0x12,0x1F,0x02,0x02 },  /* 4 */
    { 0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E },  /* 5 */
    { 0x06,0x08,0x10,0x1E,0x11,0x11,0x0E },  /* 6 */
    { 0x1F,0x01,0x02,0x04,0x08,0x08,0x08 },  /* 7 */
    { 0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E },  /* 8 */
    { 0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C },  /* 9 */
    { 0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E },  /* S */
    { 0x0E,0x11,0x10,0x10,0x10,0x11,0x0E },  /* C */
    { 0x0E,0x11,0x11,0x11,0x11,0x11,0x0E },  /* O */
    { 0x1E,0x11,0x11,0x1E,0x14,0x12,0x11 },  /* R */
    { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F },  /* E */
    { 0x11,0x11,0x11,0x1F,0x11,0x11,0x11 },  /* H */
    { 0x0E,0x04,0x04,0x04,0x04,0x04,0x0E },  /* I */
    { 0x10,0x10,0x10,0x10,0x10,0x10,0x1F },  /* L */
    { 0x11,0x11,0x11,0x11,0x11,0x0A,0x04 },  /* V */
    { 0x0E,0x11,0x10,0x17,0x11,0x11,0x0F },  /* G */
    { 0x0E,0x11,0x11,0x1F,0x11,0x11,0x11 },  /* A */
    { 0x11,0x1B,0x15,0x15,0x11,0x11,0x11 },  /* M */
    { 0x00,0x00,0x00,0x1F,0x00,0x00,0x00 },  /* - */
    { 0x00,0x00,0x00,0x00,0x00,0x00,0x00 }   /* space */
};

static int font_index(char ch) {
    int i;
    for (i = 0; font_chars[i]; i++)
        if (font_chars[i] == ch) return i;
    return 23;                                   /* unknown -> space */
}

/* Opaque text: each character cell is 6*scale pixels wide, 7*scale tall. */
static void draw_text(int x, int y, int scale, const char *s,
                      unsigned short fg, unsigned short bg) {
    int n = (int)strlen(s);
    int cw = 6 * scale;
    int w = n * cw;
    int gy, sy, i, gx, k, bits, py;
    unsigned short c;

    if (x < 0 || x + w > SCREEN_W) return;
    for (gy = 0; gy < 7; gy++) {
        for (i = 0; i < n; i++) {
            bits = font_rows[font_index(s[i])][gy];
            for (gx = 0; gx < 6; gx++) {
                c = (gx < 5 && (bits & (0x10 >> gx))) ? fg : bg;
                for (k = 0; k < scale; k++)
                    linebuf[i * cw + gx * scale + k] = c;
            }
        }
        for (sy = 0; sy < scale; sy++) {
            py = y + gy * scale + sy;
            if (py >= 0 && py < SCREEN_H)
                GLCD_Bitmap(x, py, w, 1, (unsigned char *)linebuf);
        }
    }
}

/* Panel with a coloured border. */
static void draw_panel(int x, int y, int w, int h,
                       unsigned short fill, unsigned short edge) {
    fill_flat(x, y, w, h, edge);
    fill_flat(x + 2, y + 2, w - 4, h - 4, fill);
}

/* ------------------------------------------------------------------------- */
/*  HUD: SCORE | HI-SCORE | LEVEL (with pips) | LIVES (plane icons)          */
/* ------------------------------------------------------------------------- */
#define HUD_X_SCORE   8
#define HUD_X_HIGH    100
#define HUD_X_LEVEL   192
#define HUD_X_LIVES   248

static void draw_life_icon(int x, int y, int visible) {
    int r, c;
    const unsigned char *p;
    unsigned short v;

    for (r = 0; r < 16; r++) {
        /* 3x nearest-neighbour downscale of the 48x48 player sprite */
        p = player + (((3 * r + 1) * PLAYER_W) + 1) * 2;
        for (c = 0; c < 16; c++, p += 6) {
            v = visible ? (unsigned short)(p[0] | (p[1] << 8)) : 0;
            linebuf[c] = v ? v : HUD_ICON_BG;
        }
        GLCD_Bitmap(x, y + r, 16, 1, (unsigned char *)linebuf);
    }
}

/* Static parts of the HUD: panel, gold edge, dividers, labels. */
static void hud_frame(void) {
    fill_flat(0, 0, SCREEN_W, HUD_H - 2, HUD_BG);
    fill_flat(0, HUD_H - 2, SCREEN_W, 2, HUD_LINE);
    fill_flat(92, 4, 1, 19, HUD_DIVIDER);
    fill_flat(184, 4, 1, 19, HUD_DIVIDER);
    fill_flat(240, 4, 1, 19, HUD_DIVIDER);

    draw_text(HUD_X_SCORE, 2, 1, "SCORE",    HUD_LABEL, HUD_BG);
    draw_text(HUD_X_HIGH,  2, 1, "HI-SCORE", HUD_LABEL, HUD_BG);
    draw_text(HUD_X_LEVEL, 2, 1, "LEVEL",    HUD_LABEL, HUD_BG);
    draw_text(HUD_X_LIVES, 2, 1, "LIVES",    HUD_LABEL, HUD_BG);
}

/* Redraws only the HUD fields whose value changed (force = redraw all). */
static void hud_update(int force) {
    char buf[8];
    int i, level = level_now();

    if (force) {
        shown_score = -1;
        shown_high  = -1;
        shown_level = 0;
        shown_lives = -1;
    }

    if (score != shown_score) {
        put_num((unsigned char *)buf, 6, score > 999999 ? 999999 : score);
        buf[6] = 0;
        draw_text(HUD_X_SCORE, 10, 2, buf, HUD_VALUE, HUD_BG);
        shown_score = score;
    }

    if (high_score != shown_high) {
        put_num((unsigned char *)buf, 6, high_score > 999999 ? 999999 : high_score);
        buf[6] = 0;
        draw_text(HUD_X_HIGH, 10, 2, buf, HUD_GOLD, HUD_BG);
        shown_high = high_score;
    }

    if (level != shown_level) {
        buf[0] = (char)('0' + level);
        buf[1] = 0;
        draw_text(HUD_X_LEVEL, 10, 2, buf, HUD_CYAN, HUD_BG);
        for (i = 0; i < 3; i++)                      /* progress pips */
            fill_flat(HUD_X_LEVEL + 20 + i * 11, 14, 8, 8,
                      (i < level) ? HUD_GOLD : HUD_PIP_OFF);
        shown_level = level;
    }

    if (lives != shown_lives) {
        for (i = 0; i < START_LIVES; i++)
            draw_life_icon(HUD_X_LIVES + i * 18, 9, i < lives);
        shown_lives = lives;
    }
}

/* ------------------------------------------------------------------------- */
/*  Spawning                                                                 */
/* ------------------------------------------------------------------------- */
static void spawn_enemy(void) {
    int i;
    Obj *e;
    for (i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) {
            e = &enemies[i];
            e->active = 1;
            e->x16 = (int)(rnd() % (SCREEN_W - ENEMY_W)) << 4;
            e->y16 = (PLAY_TOP - ENEMY_H) * 16;
            e->vx16 = ((int)(rnd() % 3) - 1) * (12 + level_now() * 5); /* faster side drift each level */
            e->timer = 18 + (int)(rnd() % 12); /* first volley after about 0.55-0.9 s */
            return;
        }
    }
}

static void spawn_ebul(int x, int y, int vx16, int vy16) {
    int i;
    for (i = 0; i < MAX_EBUL; i++) {
        if (!ebul[i].active) {
            ebul[i].active = 1;
            ebul[i].x16 = x << 4;
            ebul[i].y16 = y << 4;
            ebul[i].vx16 = vx16;
            ebul[i].vy16 = vy16;
            return;
        }
    }
}

static void spawn_pbul(int x, int y) {
    int i;
    for (i = 0; i < MAX_PBUL; i++) {
        if (!pbul[i].active) {
            pbul[i].active = 1;
            pbul[i].x16 = x << 4;
            pbul[i].y16 = y << 4;
            pbul[i].vx16 = 0;
            pbul[i].vy16 = -player_bullet_speed16();
            return;
        }
    }
}

/* Enemy bullets travel vertically downward and never track the player. */
static void enemy_fire(Obj *e, int guns) {
    int ex = PX(e), ey = PY(e), g;
    int sx, sy;
    int spd = bullet_speed16();

    /* Enemy bullets travel straight down, independent of player position. */
    if (guns == 0) return;

    for (g = 0; g < 4; g++) {
        /* At the 2-shot stage, use only the two inner gun positions. */
        if (guns == 2 && (g == 0 || g == 3)) continue;

        sx = ex + gun_x[g];
        sy = ey + GUN_Y;

        /* Non-homing crossfire: bullets keep their chosen direction and never
           steer toward the player. The spread makes standing still unsafe. */
        if (guns == 2) {
            spawn_ebul(sx - EBUL_W / 2, sy,
                       (g == 1) ? -8 : 8, spd);
        } else {
            static const int spread_vx[4] = { -18, -8, 8, 18 };
            spawn_ebul(sx - EBUL_W / 2, sy, spread_vx[g], spd);
        }
    }
}

/* ------------------------------------------------------------------------- */
/*  Game logic                                                               */
/* ------------------------------------------------------------------------- */
static void player_hit(void) {
    if (invuln > 0) return;
    lives--;
    invuln = INVULN_FRAMES;
}

static void update(void) {
    int i, j, guns, espd, level;
    int px, py, ex, ey, bx, by;
    int move_x, move_y, move_speed;
    uint32_t joy;
    Obj *e, *b;

    frame++;
    level = level_now();
    guns = guns_now();
    espd = enemy_speed16();

    /* ---- Player movement: consistent speed, including diagonals ---- */
    joy = read_Joystick_state();
    move_x = 0;
    move_y = 0;
    if (joy & KBD_LEFT)  move_x--;
    if (joy & KBD_RIGHT) move_x++;
    if (joy & KBD_UP)    move_y--;
    if (joy & KBD_DOWN)  move_y++;
    move_speed = (move_x != 0 && move_y != 0) ? PLAYER_DIAG_SPEED16 : PLAYER_SPEED16;
    plane.x16 += move_x * move_speed;
    plane.y16 += move_y * move_speed;
    if (plane.x16 < 0) plane.x16 = 0;
    if (plane.y16 < PLAY_TOP * 16) plane.y16 = PLAY_TOP * 16;
    if (plane.x16 > (SCREEN_W - PLAYER_W) * 16) plane.x16 = (SCREEN_W - PLAYER_W) * 16;
    if (plane.y16 > (SCREEN_H - PLAYER_H) * 16) plane.y16 = (SCREEN_H - PLAYER_H) * 16;
    px = PX(&plane);
    py = PY(&plane);
    if (invuln > 0) invuln--;

    /* ---- Player always shoots 2 bullets ---- */
    if (--pfire_cd <= 0) {
        spawn_pbul(px + 10 - PBUL_W / 2,           py - 16);
        spawn_pbul(px + PLAYER_W - 10 - PBUL_W / 2, py - 16);
        pfire_cd = PFIRE_INTERVAL;
    }

    /* ---- Spawn enemies (max 5 on screen) ---- */
    if (--spawn_cd <= 0) {
        for (i = 0, j = 0; i < MAX_ENEMIES; i++) if (enemies[i].active) j++;
        if (j < MAX_ENEMIES) {
            spawn_enemy();
            spawn_cd = spawn_interval();
        } else {
            spawn_cd = 0;               /* try again as soon as one leaves */
        }
    }

    /* ---- Enemies ---- */
    for (i = 0; i < MAX_ENEMIES; i++) {
        e = &enemies[i];
        if (!e->active) continue;
        e->y16 += espd;
        e->x16 += e->vx16;
        if (e->x16 < 0) { e->x16 = 0; e->vx16 = -e->vx16; }
        if (e->x16 > (SCREEN_W - ENEMY_W) * 16) {
            e->x16 = (SCREEN_W - ENEMY_W) * 16;
            e->vx16 = -e->vx16;
        }
        ex = PX(e);
        ey = PY(e);
        if (ey >= SCREEN_H) { e->active = 0; continue; }

        /* shoot only when fully visible and the player is below the guns */
        if (guns != 0 && ey >= PLAY_TOP) {
            if (--e->timer <= 0) {
                enemy_fire(e, guns);
                if (level == 2)
                    e->timer = 36 + (int)(rnd() % 13);  /* about 1.1-1.45 s */
                else
                    e->timer = 22 + (int)(rnd() % 9);   /* about 0.67-0.91 s */
            }
        }

        /* plane-to-plane collision */
        if (overlap(ex + EHB_X, ey + EHB_Y, EHB_W, EHB_H,
                    px + PHB_X, py + PHB_Y, PHB_W, PHB_H) && invuln == 0) {
            e->active = 0;
            player_hit();
        }
    }

    /* ---- Player bullets ---- */
    for (i = 0; i < MAX_PBUL; i++) {
        b = &pbul[i];
        if (!b->active) continue;
        b->y16 += b->vy16;
        bx = PX(b);
        by = PY(b);
        if (by + PBUL_H <= PLAY_TOP) { b->active = 0; continue; }
        for (j = 0; j < MAX_ENEMIES; j++) {
            e = &enemies[j];
            if (!e->active) continue;
            if (overlap(bx + PBHB_X, by + PBHB_Y, PBHB_W, PBHB_H,
                        PX(e) + EHB_X, PY(e) + EHB_Y, EHB_W, EHB_H)) {
                e->active = 0;
                b->active = 0;
                score += KILL_SCORE;
                if (score > high_score) high_score = score;
                break;
            }
        }
    }

    /* ---- Enemy bullets (straight down) ---- */
    for (i = 0; i < MAX_EBUL; i++) {
        b = &ebul[i];
        if (!b->active) continue;
        b->x16 += b->vx16;
        b->y16 += b->vy16;
        bx = PX(b);
        by = PY(b);
        if (bx + EBUL_W <= 0 || bx >= SCREEN_W || by >= SCREEN_H || by + EBUL_H <= 0) {
            b->active = 0;
            continue;
        }
        if (invuln == 0 &&
            overlap(bx + EBHB_X, by + EBHB_Y, EBHB_W, EBHB_H,
                    px + PHB_X, py + PHB_Y, PHB_W, PHB_H)) {
            b->active = 0;
            player_hit();
        }
    }
}

/* ------------------------------------------------------------------------- */
/*  Rendering                                                                */
/* ------------------------------------------------------------------------- */
static void render(void) {
    int i;
    int plane_shown = !(invuln > 0 && (invuln & 4));    /* blink when hit */

    /* 1) erase everything that moved / disappeared */
    for (i = 0; i < MAX_ENEMIES; i++) erase_obj(&enemies[i], ENEMY_W, ENEMY_H, enemies[i].active);
    for (i = 0; i < MAX_EBUL;    i++) erase_obj(&ebul[i],    EBUL_W,  EBUL_H,  ebul[i].active);
    for (i = 0; i < MAX_PBUL;    i++) erase_obj(&pbul[i],    PBUL_W,  PBUL_H,  pbul[i].active);
    erase_obj(&plane, PLAYER_W, PLAYER_H, plane_shown);

    /* 2) draw back to front */
    for (i = 0; i < MAX_ENEMIES; i++) draw_obj(&enemies[i], ENEMY_W, ENEMY_H, enemy,         enemies[i].active);
    for (i = 0; i < MAX_EBUL;    i++) draw_obj(&ebul[i],    EBUL_W,  EBUL_H,  enemy_bullet,  ebul[i].active);
    for (i = 0; i < MAX_PBUL;    i++) draw_obj(&pbul[i],    PBUL_W,  PBUL_H,  player_bullet, pbul[i].active);
    draw_obj(&plane, PLAYER_W, PLAYER_H, player, plane_shown);

    /* 3) Refresh only the HUD fields that changed. */
    hud_update(0);
}

/* ------------------------------------------------------------------------- */
/*  Game flow                                                                */
/* ------------------------------------------------------------------------- */
static void wait_frame(void) {
    unsigned long current;
    unsigned long delta;

    /* IRQ.c advances ticks every 10 ms and wraps from 14 back to 0.
       ClockANI marks that a complete 15-tick cycle occurred while rendering. */
    while (tick_accumulator < TICKS_PER_FRAME) {
        current = ticks;
        if (current != last_tick) {
            if (current > last_tick) {
                delta = current - last_tick;
                if (ClockANI != 0) {
                    delta += 15;
                    ClockANI = 0;
                }
            } else {
                delta = (15 - last_tick) + current;
                ClockANI = 0;
            }
            tick_accumulator += delta;
            last_tick = current;
        } else if (ClockANI != 0) {
            /* ticks returned to the same value after one complete wrap */
            tick_accumulator += 15;
            ClockANI = 0;
        }
    }
    tick_accumulator -= TICKS_PER_FRAME;

    /* If LCD rendering missed several deadlines, discard excess backlog
       instead of producing a burst of rapid updates. */
    if (tick_accumulator >= TICKS_PER_FRAME)
        tick_accumulator = 0;
}

static void wait_select(void) {
    while (read_Joystick_state() & KBD_SELECT) { }          /* let go first  */
    while (!(read_Joystick_state() & KBD_SELECT)) {         /* then press    */
        rng_state ^= ticks * 2654435761u;                   /* seed the RNG  */
        if (rng_state == 0) rng_state = 1;
    }
    while (read_Joystick_state() & KBD_SELECT) { }
}

static void init_game(void) {
    memset(enemies, 0, sizeof(enemies));
    memset(ebul, 0, sizeof(ebul));
    memset(pbul, 0, sizeof(pbul));
    memset(&plane, 0, sizeof(plane));
    plane.active = 1;
    plane.x16 = ((SCREEN_W - PLAYER_W) / 2) << 4;
    plane.y16 = (SCREEN_H - PLAYER_H - 10) << 4;
    score = 0;
    best_at_start = high_score;
    lives = START_LIVES;
    invuln = 0;
    frame = 0;
    spawn_cd = 60;                 /* first enemy after about 1.8 seconds */
    pfire_cd = 1;
    tick_accumulator = 0;
}

/* "HI-SCORE 000000" helper used by the title and game-over screens. */
static void draw_hi_line(int x, int y, unsigned short fg, unsigned short bg) {
    char buf[20];
    strcpy(buf, "HI-SCORE ");
    put_num((unsigned char *)buf + 9, 6, high_score > 999999 ? 999999 : high_score);
    buf[15] = 0;
    draw_text(x, y, 2, buf, fg, bg);
}

static void title_screen(void) {
    bg_draw(0, SCREEN_H);                               /* full ocean scene */

    /* Big "1942" title */
    draw_panel(40, 32, 240, 96, PANEL_FILL, PANEL_EDGE);
    draw_text(68, 52, 8, "1942", HUD_GOLD, PANEL_FILL);

    /* Prompt panel (built-in 16x24 font) */
    draw_panel(32, 138, 256, 56, PANEL_FILL, PANEL_EDGE);
    GLCD_SetBackColor(PANEL_FILL);
    GLCD_SetTextColor(HUD_VALUE);
    GLCD_DisplayString(6, 4, 1, (unsigned char *)"PRESS SELECT");
    GLCD_SetTextColor(PANEL_MUTED);
    GLCD_DisplayString(7, 3, 1, (unsigned char *)"JOYSTICK: MOVE");

    /* Best score so far */
    draw_panel(60, 204, 200, 22, PANEL_FILL, HUD_DIVIDER);
    draw_hi_line(70, 208, HUD_GOLD, PANEL_FILL);

    wait_select();
}

static void game_over_screen(void) {
    char buf[20];

    bg_draw(0, SCREEN_H);
    draw_panel(8, 28, 304, 200, PANEL_FILL, PANEL_EDGE);

    draw_text(54, 44, 4, "GAME OVER", RGB565(255, 90, 60), PANEL_FILL);

    strcpy(buf, "SCORE ");
    put_num((unsigned char *)buf + 6, 6, score > 999999 ? 999999 : score);
    buf[12] = 0;
    draw_text(88, 92, 2, buf, HUD_VALUE, PANEL_FILL);

    draw_hi_line(70, 120, HUD_GOLD, PANEL_FILL);

    GLCD_SetBackColor(PANEL_FILL);
    if (score > best_at_start) {
        GLCD_SetTextColor(HUD_CYAN);
        GLCD_DisplayString(6, 2, 1, (unsigned char *)"NEW HIGH SCORE!");
    }
    GLCD_SetTextColor(PANEL_MUTED);
    GLCD_DisplayString(8, 1, 1, (unsigned char *)"SELECT: MAIN MENU");

    wait_select();
}

static int play_game(void) {
    init_game();
    hud_frame();                      /* navy status bar with labels */
    bg_draw(PLAY_TOP, SCREEN_H);      /* ocean gameplay area */
    hud_update(1);
    ClockANI = 0;
    last_tick = ticks;
    tick_accumulator = 0;
    while (lives > 0) {
        wait_frame();

        /* SELECT exits the shooter and returns to the main menu. */
        if (read_Joystick_state() & KBD_SELECT) {
            while (read_Joystick_state() & KBD_SELECT) { }
            return 0;
        }

        update();
        render();
    }
    return 1;                         /* game over */
}

void Game1942_Run(void) {
    bg_init();                        /* sea gradient table */
    title_screen();                   /* SELECT starts the game */
    if (play_game())
        game_over_screen();            /* SELECT on game-over returns to menu */
}