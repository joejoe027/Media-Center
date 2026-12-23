/****************************************************************************
 * 2048 for the LPC1768 / MCB1700
 *
 * Non-animated version with incremental cell rendering.
 * The full screen is composed once at game start; ordinary moves redraw
 * only tile cells that changed and the score digits when the score changes.
 *
 * Controls:
 *   UP / DOWN / LEFT / RIGHT : move the tiles
 *   Hold a direction         : auto-repeat after a short delay
 *   SELECT                   : start / return to main menu
 *
 * Dependencies (unchanged): GLCD.h (GLCD_Init, GLCD_Clear, GLCD_Bitmap),
 * Peripheral.h (Joystick_Init, read_Joystick_state, KBD_*), and the
 * 10 ms SysTick counter in IRQ.c (ticks, ClockANI).
 * No second SysTick_Handler is defined here.
 *
 * Fixes compared with the previous version:
 *  - All large pixel buffers are static. The old 320-byte text row buffer
 *    lived on the stack; with Keil's default 512-byte stack
 *    (Stack_Size 0x200 in startup_LPC17xx.s) the nested drawing calls plus
 *    the SysTick interrupt frame could overflow it and corrupt the board,
 *    score or other globals, or hard-fault.
 *  - Every pixel now goes through one solid-colour rectangle routine, so
 *    text never depends on which way the GLCD driver walks a bitmap row
 *    (Keil's GLCD_Bitmap reverses rows on some LCD versions and would
 *    mirror the text otherwise).
 *  - Solid rectangles are sent in multi-row blocks instead of one
 *    GLCD_Bitmap call per row, which makes moves several times faster.
 *  - wait_tick() has a timeout, so the game cannot freeze if the SysTick
 *    counter is not running.
 *  - The random generator is seeded from how long the player waits on the
 *    title screen, so every game is no longer identical.
 *  - The final board stays visible for a moment before the game-over
 *    screen appears.
 ****************************************************************************/
#include <LPC17xx.H>
#include <string.h>
#include "GLCD.h"
#include "Peripheral.h"

/* ---- Orientation switches: set to 1 only if your board needs it ---- */
#define LCD_MIRROR_X         0   /* whole picture appears left/right mirrored */
#define LCD_MIRROR_Y         0   /* whole picture appears upside down          */
#define JOY_SWAP_UP_DOWN     0   /* UP moves tiles down                        */
#define JOY_SWAP_LEFT_RIGHT  0   /* LEFT moves tiles right                     */

#define SCREEN_W       320
#define SCREEN_H       240

#define HEADER_H       40
#define BOARD_X        27
#define BOARD_Y        48
#define TILE_W         60
#define TILE_H         40
#define TILE_GAP       5
#define PANEL_X        22
#define PANEL_Y        43
#define PANEL_W        276
#define PANEL_H        195

#define DIR_NONE       -1
#define DIR_LEFT        0
#define DIR_RIGHT       1
#define DIR_UP          2
#define DIR_DOWN        3

#define REPEAT_DELAY    18      /* 180 ms before repeating a held direction */
#define REPEAT_INTERVAL 7       /* 70 ms between repeated moves */
#define GAME_OVER_PAUSE 120     /* 1.2 s showing the final board */

/* Upper bound on polling loops inside wait_tick() before giving up on the
   timer (a few tens of milliseconds at 100 MHz). Only matters if the
   SysTick counter is not running. */
#define TICK_SPIN_LIMIT 400000UL

/* Pixels in the solid-fill buffer. A rectangle is sent in blocks of
   FILL_BUF_PIXELS / width rows per GLCD_Bitmap call. */
#define FILL_BUF_PIXELS 640

#define RGB565(r,g,b) ((unsigned short)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Warm 2048 palette on a clean charcoal and cream interface. */
#define COLOR_BG           RGB565(247, 244, 237)
#define COLOR_HEADER       RGB565(39, 37, 34)
#define COLOR_HEADER_BOX   RGB565(69, 64, 58)
#define COLOR_ACCENT       RGB565(238, 174, 55)
#define COLOR_PANEL        RGB565(183, 169, 153)
#define COLOR_PANEL_SHADOW RGB565(151, 137, 122)
#define COLOR_EMPTY        RGB565(205, 193, 180)
#define COLOR_TEXT         RGB565(112, 102, 91)
#define COLOR_LIGHT_TEXT   RGB565(250, 247, 242)
#define COLOR_MUTED        RGB565(211, 202, 190)

extern volatile unsigned long ticks;    /* IRQ.c increments every 10 ms, wraps at 15 */
extern volatile unsigned char ClockANI; /* IRQ.c sets this after each 15-tick wrap */

static unsigned long board[4][4];
static unsigned long score;
static unsigned long best_score;        /* retained during the current power session */
static unsigned long rng_state = 0x6D2B79F5UL;
static unsigned long last_tick;
static unsigned long tick_counter;      /* counts wait_tick() calls; used for seeding */
static int reached_2048;

/* Static work buffers (kept off the small default stack). */
static unsigned short fill_buf[FILL_BUF_PIXELS];
static unsigned short fill_color;
static int fill_count;                  /* entries of fill_buf holding fill_color */
static unsigned long move_old_board[4][4];
static unsigned long move_next_board[4][4];

/* 5 x 7 pixel digit font, most significant pixel in bit 4. */
static const unsigned char digit_font[10][7] = {
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },
    { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },
    { 0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E },
    { 0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E },
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E }
};

/* Uppercase letters for the custom 5 x 7 text renderer. */
static const unsigned char letter_font[26][7] = {
    { 0x0E,0x11,0x11,0x1F,0x11,0x11,0x11 },
    { 0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E },
    { 0x0E,0x11,0x10,0x10,0x10,0x11,0x0E },
    { 0x1C,0x12,0x11,0x11,0x11,0x12,0x1C },
    { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F },
    { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x10 },
    { 0x0E,0x11,0x10,0x17,0x11,0x11,0x0F },
    { 0x11,0x11,0x11,0x1F,0x11,0x11,0x11 },
    { 0x0E,0x04,0x04,0x04,0x04,0x04,0x0E },
    { 0x07,0x02,0x02,0x02,0x12,0x12,0x0C },
    { 0x11,0x12,0x14,0x18,0x14,0x12,0x11 },
    { 0x10,0x10,0x10,0x10,0x10,0x10,0x1F },
    { 0x11,0x1B,0x15,0x15,0x11,0x11,0x11 },
    { 0x11,0x19,0x15,0x13,0x11,0x11,0x11 },
    { 0x0E,0x11,0x11,0x11,0x11,0x11,0x0E },
    { 0x1E,0x11,0x11,0x1E,0x10,0x10,0x10 },
    { 0x0E,0x11,0x11,0x11,0x15,0x12,0x0D },
    { 0x1E,0x11,0x11,0x1E,0x14,0x12,0x11 },
    { 0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E },
    { 0x1F,0x04,0x04,0x04,0x04,0x04,0x04 },
    { 0x11,0x11,0x11,0x11,0x11,0x11,0x0E },
    { 0x11,0x11,0x11,0x11,0x11,0x0A,0x04 },
    { 0x11,0x11,0x11,0x15,0x15,0x15,0x0A },
    { 0x11,0x11,0x0A,0x04,0x0A,0x11,0x11 },
    { 0x11,0x11,0x0A,0x04,0x04,0x04,0x04 },
    { 0x1F,0x01,0x02,0x04,0x08,0x10,0x1F }
};

/* ------------------------------------------------------------------------
 * Timing
 * ---------------------------------------------------------------------- */

/* Wait for the next 10 ms timer event. IRQ.c resets ticks to zero every 15
   interrupts and sets ClockANI on each wrap, so a change of either one
   counts as a tick even if LCD drawing took longer than 150 ms. If the
   timer never changes, give up after TICK_SPIN_LIMIT polls instead of
   hanging forever. */
static void wait_tick(void) {
    unsigned long current;
    unsigned long spins;

    tick_counter++;
    spins = 0;
    for (;;) {
        current = ticks;
        if (current != last_tick) {
            last_tick = current;
            ClockANI = 0;
            return;
        }
        if (ClockANI != 0) {
            ClockANI = 0;
            last_tick = current;
            return;
        }
        if (++spins >= TICK_SPIN_LIMIT) {
            last_tick = current;
            return;
        }
    }
}

static void wait_ticks(int count) {
    while (count-- > 0) wait_tick();
}

static void reset_tick_sync(void) {
    last_tick = ticks;
    ClockANI = 0;
}

/* ------------------------------------------------------------------------
 * Random numbers (32-bit xorshift)
 * ---------------------------------------------------------------------- */

static unsigned long random_value(void) {
    rng_state ^= (rng_state << 13) & 0xFFFFFFFFUL;
    rng_state ^= rng_state >> 17;
    rng_state ^= (rng_state << 5) & 0xFFFFFFFFUL;
    rng_state &= 0xFFFFFFFFUL;
    if (rng_state == 0) rng_state = 1;
    return rng_state;
}

static void mix_seed(unsigned long value) {
    rng_state ^= (value * 2654435761UL) & 0xFFFFFFFFUL;
    if (rng_state == 0) rng_state = 0x6D2B79F5UL;
    (void)random_value();
}

/* ------------------------------------------------------------------------
 * Low-level drawing: everything is built from solid rectangles
 * ---------------------------------------------------------------------- */

static void fill_solid_rect(int x, int y, int w, int h, unsigned short color) {
    int i;
    int rows_per_call;
    int rows;
    int needed;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;

#if LCD_MIRROR_X
    x = SCREEN_W - x - w;
#endif
#if LCD_MIRROR_Y
    y = SCREEN_H - y - h;
#endif

    rows_per_call = FILL_BUF_PIXELS / w;
    if (rows_per_call > h) rows_per_call = h;
    needed = rows_per_call * w;

    /* Refill only what is needed: the buffer is shared by every colour. */
    if (color != fill_color) {
        fill_color = color;
        fill_count = 0;
    }
    for (i = fill_count; i < needed; i++) fill_buf[i] = color;
    if (needed > fill_count) fill_count = needed;

    while (h > 0) {
        rows = (h < rows_per_call) ? h : rows_per_call;
        GLCD_Bitmap((unsigned short)x, (unsigned short)y,
                    (unsigned short)w, (unsigned short)rows,
                    (unsigned char *)fill_buf);
        y += rows;
        h -= rows;
    }
}

static unsigned char glyph_row(char ch, int row) {
    if (row < 0 || row >= 7) return 0;
    if (ch >= '0' && ch <= '9') return digit_font[ch - '0'][row];
    if (ch >= 'A' && ch <= 'Z') return letter_font[ch - 'A'][row];
    if (ch >= 'a' && ch <= 'z') return letter_font[ch - 'a'][row];
    if (ch == '-') return (row == 3) ? 0x0E : 0;
    if (ch == ':') return (row == 2 || row == 5) ? 0x04 : 0;
    if (ch == '.') return (row == 6) ? 0x04 : 0;
    return 0;
}

static int text_width(const char *text, int scale) {
    int length = (int)strlen(text);
    if (length <= 0 || scale <= 0) return 0;
    return length * 6 * scale - scale;
}

/* Draw only the lit pixels of a string; each horizontal run of lit pixels
   in a glyph row becomes one small solid rectangle. */
static void draw_glyphs(int x, int y, const char *text, int scale,
                        unsigned short foreground) {
    int ci;
    int row;
    int col;
    int start;
    unsigned char bits;

    if (scale <= 0) return;
    for (ci = 0; text[ci] != '\0'; ci++) {
        for (row = 0; row < 7; row++) {
            bits = glyph_row(text[ci], row);
            col = 0;
            while (col < 5) {
                if (bits & (1U << (4 - col))) {
                    start = col;
                    while (col < 5 && (bits & (1U << (4 - col)))) col++;
                    fill_solid_rect(x + ci * 6 * scale + start * scale,
                                    y + row * scale,
                                    (col - start) * scale, scale, foreground);
                } else {
                    col++;
                }
            }
        }
    }
}

/* Text on a solid background box exactly covering the string. */
static void draw_text_5x7(int x, int y, const char *text, int scale,
                          unsigned short foreground, unsigned short background) {
    int width = text_width(text, scale);
    if (width <= 0) return;
    fill_solid_rect(x, y, width, 7 * scale, background);
    draw_glyphs(x, y, text, scale, foreground);
}

static void make_score_text(char *dest, unsigned long value) {
    int i;
    if (value > 999999UL) value = 999999UL;
    dest[6] = '\0';
    for (i = 5; i >= 0; i--) {
        dest[i] = (char)('0' + (value % 10UL));
        value /= 10UL;
    }
}

/* ------------------------------------------------------------------------
 * Tiles
 * ---------------------------------------------------------------------- */

static unsigned short tile_color(unsigned long value) {
    switch (value) {
        case 2UL:    return RGB565(238, 228, 218);
        case 4UL:    return RGB565(237, 224, 200);
        case 8UL:    return RGB565(242, 177, 121);
        case 16UL:   return RGB565(245, 149, 99);
        case 32UL:   return RGB565(246, 124, 95);
        case 64UL:   return RGB565(246, 94, 59);
        case 128UL:  return RGB565(237, 207, 114);
        case 256UL:  return RGB565(237, 204, 97);
        case 512UL:  return RGB565(237, 200, 80);
        case 1024UL: return RGB565(237, 197, 63);
        case 2048UL: return RGB565(237, 194, 46);
        default:     return RGB565(60, 58, 50);
    }
}

static void draw_tile_number(int x, int y, int w, int h, unsigned long value) {
    char text[12];
    char reversed[12];
    int count;
    int i;
    int scale;
    int width;
    unsigned short text_color;

    if (value == 0) return;
    count = 0;
    while (value > 0 && count < 11) {
        reversed[count++] = (char)('0' + (value % 10UL));
        value /= 10UL;
    }
    for (i = 0; i < count; i++) text[i] = reversed[count - 1 - i];
    text[count] = '\0';

    if (count == 1) scale = 4;
    else if (count == 2) scale = 3;
    else if (count <= 4) scale = 2;
    else scale = 1;
    while (scale > 1 && (text_width(text, scale) > w - 4 || 7 * scale > h - 4)) scale--;
    width = text_width(text, scale);

    text_color = (text[0] == '2' || text[0] == '4') && count == 1
                 ? COLOR_TEXT : COLOR_LIGHT_TEXT;
    draw_glyphs(x + (w - width) / 2, y + (h - 7 * scale) / 2, text, scale, text_color);
}

static void draw_tile_at(int x, int y, unsigned long value) {
    unsigned short color;
    if (value == 0) return;
    color = tile_color(value);
    /* A one-pixel darker edge gives the tiles more definition. */
    fill_solid_rect(x, y, TILE_W, 1, COLOR_PANEL_SHADOW);
    fill_solid_rect(x, y + TILE_H - 1, TILE_W, 1, COLOR_PANEL_SHADOW);
    fill_solid_rect(x, y + 1, 1, TILE_H - 2, COLOR_PANEL_SHADOW);
    fill_solid_rect(x + TILE_W - 1, y + 1, 1, TILE_H - 2, COLOR_PANEL_SHADOW);
    fill_solid_rect(x + 1, y + 1, TILE_W - 2, TILE_H - 2, color);
    draw_tile_number(x + 1, y + 1, TILE_W - 2, TILE_H - 2, value);
}

/* ------------------------------------------------------------------------
 * Game screen
 * ---------------------------------------------------------------------- */

static void draw_score_values(void) {
    char score_text[7];
    char best_text[7];

    make_score_text(score_text, score);
    make_score_text(best_text, best_score);
    /* Only repaint the numeric portions of the two score panels. */
    draw_text_5x7(122, 18, score_text, 1, COLOR_LIGHT_TEXT, COLOR_HEADER_BOX);
    draw_text_5x7(220, 18, best_text, 1, COLOR_LIGHT_TEXT, COLOR_HEADER_BOX);
}

static void draw_win_badge(void) {
    fill_solid_rect(88, 10, 23, 16, COLOR_ACCENT);
    draw_glyphs(97, 14, "W", 1, COLOR_HEADER);
}

static void draw_header(void) {
    fill_solid_rect(0, 0, SCREEN_W, HEADER_H, COLOR_HEADER);
    fill_solid_rect(0, HEADER_H - 2, SCREEN_W, 2, COLOR_ACCENT);
    draw_glyphs(14, 10, "2048", 3, COLOR_LIGHT_TEXT);

    fill_solid_rect(116, 4, 88, 27, COLOR_HEADER_BOX);
    fill_solid_rect(214, 4, 92, 27, COLOR_HEADER_BOX);
    draw_glyphs(122, 7, "SCORE", 1, COLOR_MUTED);
    draw_glyphs(220, 7, "BEST", 1, COLOR_MUTED);
    draw_score_values();

    if (reached_2048) draw_win_badge();
}

static int cell_x(int c) { return BOARD_X + TILE_GAP + c * (TILE_W + TILE_GAP); }
static int cell_y(int r) { return BOARD_Y + TILE_GAP + r * (TILE_H + TILE_GAP); }

static void draw_board_frame_background(void) {
    int r;
    int c;

    fill_solid_rect(PANEL_X + 2, PANEL_Y + 2, PANEL_W, PANEL_H, COLOR_PANEL_SHADOW);
    fill_solid_rect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, COLOR_PANEL);
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            fill_solid_rect(cell_x(c), cell_y(r), TILE_W, TILE_H, COLOR_EMPTY);
        }
    }
}

/* Draw one cell only: empty cells go back to the empty-slot colour. */
static void draw_board_cell(int r, int c) {
    if (board[r][c] == 0) {
        fill_solid_rect(cell_x(c), cell_y(r), TILE_W, TILE_H, COLOR_EMPTY);
    } else {
        draw_tile_at(cell_x(c), cell_y(r), board[r][c]);
    }
}

/* Draw the complete game layout once. Ordinary moves never call this. */
static void draw_board(void) {
    int r;
    int c;

    GLCD_Clear(COLOR_BG);
    draw_header();
    draw_board_frame_background();
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (board[r][c] != 0) draw_board_cell(r, c);
        }
    }
}

/* ------------------------------------------------------------------------
 * Game logic
 * ---------------------------------------------------------------------- */

static int add_random_tile(void) {
    int empty_count;
    int target;
    int r;
    int c;
    unsigned long new_value;

    empty_count = 0;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (board[r][c] == 0) empty_count++;
        }
    }
    if (empty_count == 0) return 0;

    target = (int)(random_value() % (unsigned long)empty_count);
    new_value = ((random_value() % 10UL) == 0UL) ? 4UL : 2UL;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (board[r][c] == 0) {
                if (target == 0) {
                    board[r][c] = new_value;
                    return 1;
                }
                target--;
            }
        }
    }
    return 0;
}

/* Map position 'pos' (0 = the edge tiles slide towards) of line 'line'
   to a board row and column for the given direction. */
static void line_cell(int direction, int line, int pos, int *row, int *col) {
    switch (direction) {
        case DIR_LEFT:  *row = line;    *col = pos;     break;
        case DIR_RIGHT: *row = line;    *col = 3 - pos; break;
        case DIR_UP:    *row = pos;     *col = line;    break;
        default:        *row = 3 - pos; *col = line;    break; /* DIR_DOWN */
    }
}

/* Standard 2048 movement. Build the complete next board first, then copy
   it over the live board. A tile can merge only once per move. */
static int move_board(int direction) {
    unsigned long input[4];
    unsigned long output[4];
    unsigned long value;
    unsigned long next_score;
    int line;
    int pos;
    int count;
    int out_count;
    int i;
    int row;
    int col;
    int changed;

    memset(move_next_board, 0, sizeof(move_next_board));
    next_score = score;

    for (line = 0; line < 4; line++) {
        count = 0;
        for (pos = 0; pos < 4; pos++) {
            line_cell(direction, line, pos, &row, &col);
            value = board[row][col];
            if (value != 0) input[count++] = value;
        }

        out_count = 0;
        i = 0;
        while (i < count) {
            if ((i + 1 < count) && (input[i] == input[i + 1])) {
                value = input[i] * 2UL;
                output[out_count++] = value;
                next_score += value;
                i += 2;
            } else {
                output[out_count++] = input[i];
                i++;
            }
        }
        while (out_count < 4) output[out_count++] = 0;

        for (pos = 0; pos < 4; pos++) {
            line_cell(direction, line, pos, &row, &col);
            move_next_board[row][col] = output[pos];
        }
    }

    changed = (memcmp(board, move_next_board, sizeof(board)) != 0);
    if (changed) {
        memcpy(board, move_next_board, sizeof(board));
        score = next_score;
        if (score > best_score) best_score = score;
    }
    return changed;
}

static int board_has_moves(void) {
    int r;
    int c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (board[r][c] == 0) return 1;
            if (c < 3 && board[r][c] == board[r][c + 1]) return 1;
            if (r < 3 && board[r][c] == board[r + 1][c]) return 1;
        }
    }
    return 0;
}

static int board_reached_2048(void) {
    int r;
    int c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (board[r][c] >= 2048UL) return 1;
        }
    }
    return 0;
}

static void perform_move(int direction) {
    unsigned long old_score;
    unsigned long old_best;
    int r;
    int c;

    memcpy(move_old_board, board, sizeof(move_old_board));
    old_score = score;
    old_best = best_score;

    if (!move_board(direction)) return;

    /* The logical array is fully updated. Add the new tile, then redraw
       only the LCD cells whose final value differs from before. */
    add_random_tile();

    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (move_old_board[r][c] != board[r][c]) draw_board_cell(r, c);
        }
    }

    if (score != old_score || best_score != old_best) draw_score_values();

    if (!reached_2048 && board_reached_2048()) {
        reached_2048 = 1;
        draw_win_badge();
    }
}

/* ------------------------------------------------------------------------
 * Input
 * ---------------------------------------------------------------------- */

static int direction_from_joystick(unsigned long joy) {
    int direction = DIR_NONE;
    if (joy & KBD_UP) direction = DIR_UP;
    else if (joy & KBD_DOWN) direction = DIR_DOWN;
    else if (joy & KBD_LEFT) direction = DIR_LEFT;
    else if (joy & KBD_RIGHT) direction = DIR_RIGHT;

#if JOY_SWAP_UP_DOWN
    if (direction == DIR_UP) direction = DIR_DOWN;
    else if (direction == DIR_DOWN) direction = DIR_UP;
#endif
#if JOY_SWAP_LEFT_RIGHT
    if (direction == DIR_LEFT) direction = DIR_RIGHT;
    else if (direction == DIR_RIGHT) direction = DIR_LEFT;
#endif
    return direction;
}

/* Wait for a fresh SELECT press. The release checks stop a held button
   from counting as both this screen's acknowledgement and the next
   screen's command. The number of ticks waited is mixed into the random
   generator so every game starts differently. */
static void wait_for_select_press(void) {
    unsigned long start = tick_counter;

    reset_tick_sync();
    while (read_Joystick_state() & KBD_SELECT) wait_tick();
    while (!(read_Joystick_state() & KBD_SELECT)) wait_tick();
    while (read_Joystick_state() & KBD_SELECT) wait_tick();
    mix_seed((tick_counter - start) ^ (ticks << 16));
}

/* ------------------------------------------------------------------------
 * Title and game-over screens
 * ---------------------------------------------------------------------- */

static void draw_centered(int y, const char *text, int scale,
                          unsigned short foreground, unsigned short background) {
    draw_text_5x7((SCREEN_W - text_width(text, scale)) / 2, y, text, scale,
                  foreground, background);
}

static void draw_title_screen(void) {
    GLCD_Clear(COLOR_BG);
    fill_solid_rect(0, 0, SCREEN_W, 70, COLOR_HEADER);
    fill_solid_rect(0, 67, SCREEN_W, 3, COLOR_ACCENT);
    draw_centered(20, "2048", 4, COLOR_LIGHT_TEXT, COLOR_HEADER);

    draw_centered(86, "JOIN THE NUMBERS", 1, COLOR_TEXT, COLOR_BG);
    draw_tile_at(56, 111, 2UL);
    draw_tile_at(130, 111, 4UL);
    draw_tile_at(204, 111, 8UL);
    draw_centered(174, "USE JOYSTICK TO MOVE", 1, COLOR_HEADER, COLOR_BG);
    draw_centered(193, "PRESS SELECT TO START", 1, COLOR_TEXT, COLOR_BG);
    draw_centered(216, "COMBINE MATCHING TILES", 1, COLOR_TEXT, COLOR_BG);
}

static void draw_game_over_screen(void) {
    char score_text[7];
    make_score_text(score_text, score);

    GLCD_Clear(COLOR_BG);
    fill_solid_rect(0, 0, SCREEN_W, 66, COLOR_HEADER);
    fill_solid_rect(0, 63, SCREEN_W, 3, COLOR_ACCENT);
    draw_centered(18, "2048", 4, COLOR_LIGHT_TEXT, COLOR_HEADER);

    draw_centered(91, "NO MORE MOVES", 1, COLOR_TEXT, COLOR_BG);
    fill_solid_rect(87, 117, 146, 49, COLOR_HEADER);
    draw_centered(124, "SCORE", 1, COLOR_MUTED, COLOR_HEADER);
    draw_centered(141, score_text, 2, COLOR_LIGHT_TEXT, COLOR_HEADER);
    draw_centered(190, "SELECT TO MAIN MENU", 1, COLOR_TEXT, COLOR_BG);
}

/* ------------------------------------------------------------------------
 * Main loop
 * ---------------------------------------------------------------------- */

/* Returns 1 when no legal move remains, or 0 when the player presses
   SELECT to go back to the title screen. */
static int play_game(void) {
    unsigned long joy;
    int direction;
    int previous_direction;
    int held_ticks;

    memset(board, 0, sizeof(board));
    score = 0;
    reached_2048 = 0;
    add_random_tile();
    add_random_tile();

    /* One complete draw at game start. Moves only touch changed cells. */
    draw_board();

    reset_tick_sync();
    previous_direction = DIR_NONE;
    held_ticks = 0;

    for (;;) {
        if (!board_has_moves()) {
            wait_ticks(GAME_OVER_PAUSE);    /* let the player see the final board */
            return 1;
        }

        wait_tick();
        joy = read_Joystick_state();

        if (joy & KBD_SELECT) {
            while (read_Joystick_state() & KBD_SELECT) wait_tick();
            return 0;
        }

        direction = direction_from_joystick(joy);
        if (direction == DIR_NONE) {
            previous_direction = DIR_NONE;
            held_ticks = 0;
            continue;
        }

        if (direction != previous_direction) {
            perform_move(direction);
            previous_direction = direction;
            held_ticks = 0;
        } else {
            held_ticks++;
            if (held_ticks >= REPEAT_DELAY) {
                perform_move(direction);
                held_ticks = REPEAT_DELAY - REPEAT_INTERVAL;
            }
        }
    }
}

void Game2048_Run(void) {
    reset_tick_sync();
    draw_title_screen();
    wait_for_select_press();

    /* play_game returns 0 when SELECT is pressed during play, or 1 when
       no legal moves remain. In either case this mode eventually returns
       to the launcher rather than restarting itself forever. */
    if (play_game()) {
        draw_game_over_screen();
        wait_for_select_press();
    }
}
