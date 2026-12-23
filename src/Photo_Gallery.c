/*****************************************************************************/
/* Soccer Legends Gallery for LPC1768 / MCB1700                              */
/* Uses the existing GLCD, joystick, and IRQ/SysTick support.                */
/*****************************************************************************/
#include <LPC17xx.H>
#include <string.h>
#include "GLCD.h"
#include "LED.h"
#include "Peripheral.h"

extern volatile unsigned char ClockANI;
extern const unsigned char messi[];
extern const unsigned char ronaldo[];

typedef struct {
    int x;
    int y;
    int image_width;
    int image_height;
    const unsigned char *frames;
    int frame_count;
    int current_frame;
    const unsigned char *name;
    const unsigned char *details;
} SoccerPlayer;

/* RGB565 colours chosen for a broadcast-style football presentation. */
#define COLOUR_GRASS_1   0x1E65
#define COLOUR_GRASS_2   0x2686
#define COLOUR_NAVY_DARK 0x0421
#define COLOUR_GOLD      0xFEA0
#define COLOUR_WHITE     0xFFFF
#define COLOUR_FRAME     0xBDF7

#define SCREEN_WIDTH     320
#define SCREEN_HEIGHT    240

static void fill_rect(int x, int y, int width, int height, unsigned short colour) {
    GLCD_SetTextColor(colour);
    GLCD_Bargraph(x, y, width, height, 1024);
}

static void draw_pitch_markings(void) {
    /* Outer touchlines and halfway line. */
    fill_rect(7, 52, 306, 2, COLOUR_WHITE);
    fill_rect(7, 52, 2, 127, COLOUR_WHITE);
    fill_rect(311, 52, 2, 127, COLOUR_WHITE);
    fill_rect(7, 177, 306, 2, COLOUR_WHITE);
    fill_rect(7, 114, 306, 2, COLOUR_WHITE);

    /* Penalty-box markings visible to the left and right of the portrait. */
    fill_rect(9, 79, 34, 2, COLOUR_WHITE);
    fill_rect(9, 79, 2, 68, COLOUR_WHITE);
    fill_rect(9, 145, 34, 2, COLOUR_WHITE);
    fill_rect(277, 79, 34, 2, COLOUR_WHITE);
    fill_rect(309, 79, 2, 68, COLOUR_WHITE);
    fill_rect(277, 145, 34, 2, COLOUR_WHITE);
}

/* The "PLAYER 01 / 02" label. Drawn on its own so switching players
   only repaints this one line instead of the whole screen. */
static void draw_gallery_label(int player_number) {
    const unsigned char *gallery_label;

    if (player_number == 0)
        gallery_label = (const unsigned char *)"PLAYER  01 / 02";
    else
        gallery_label = (const unsigned char *)"PLAYER  02 / 02";

    GLCD_SetTextColor(COLOUR_GOLD);
    GLCD_SetBackColor(COLOUR_NAVY_DARK);
    GLCD_DisplayString(1, 3, 1, (unsigned char *)gallery_label);
}

static void draw_background(int player_number) {
    int y;

    GLCD_Clear(COLOUR_GRASS_1);

    /* Alternating mowing stripes across the visible pitch. */
    for (y = 50; y < SCREEN_HEIGHT; y += 24) {
        if (((y - 50) / 24) & 1)
            fill_rect(0, y, SCREEN_WIDTH, 24, COLOUR_GRASS_2);
        else
            fill_rect(0, y, SCREEN_WIDTH, 24, COLOUR_GRASS_1);
    }

    /* Broadcast-style header. Font 1 is 16 x 24, so it has 10 text rows. */
    fill_rect(0, 0, SCREEN_WIDTH, 50, COLOUR_NAVY_DARK);
    fill_rect(0, 48, SCREEN_WIDTH, 2, COLOUR_GOLD);
    GLCD_SetTextColor(COLOUR_WHITE);
    GLCD_SetBackColor(COLOUR_NAVY_DARK);
    GLCD_DisplayString(0, 3, 1, (unsigned char *)"SOCCER LEGENDS");

    draw_gallery_label(player_number);

    draw_pitch_markings();
}

static void draw_player_frame(void) {
    /* Double border around the animated player image. */
    fill_rect(72, 50, 176, 130, COLOUR_NAVY_DARK);
    fill_rect(74, 52, 172, 126, COLOUR_GOLD);
    fill_rect(77, 55, 166, 120, COLOUR_FRAME);
}

static void draw_player_info(const SoccerPlayer *player) {
    int name_col;

    /* Lower-third player card. The two text rows fit the 16 x 24 font. */
    fill_rect(20, 181, 280, 59, COLOUR_NAVY_DARK);
    fill_rect(20, 181, 280, 2, COLOUR_GOLD);

    name_col = (20 - (int)strlen((const char *)player->name)) / 2;
    if (name_col < 0) name_col = 0;

    GLCD_SetTextColor(COLOUR_GOLD);
    GLCD_SetBackColor(COLOUR_NAVY_DARK);
    GLCD_DisplayString(8, name_col, 1, (unsigned char *)player->name);

    GLCD_SetTextColor(COLOUR_WHITE);
    GLCD_DisplayString(9, 1, 1, (unsigned char *)player->details);
}

/* Full screen draw: used once, when the gallery is first opened. */
static void draw_gallery_screen(const SoccerPlayer *player, int player_number) {
    draw_background(player_number);
    draw_player_frame();
    draw_player_info(player);
}

static void draw_current_frame(SoccerPlayer *player) {
    int frame_bytes;
    frame_bytes = player->image_width * player->image_height * 2;
    GLCD_Bitmap(
        player->x,
        player->y,
        player->image_width,
        player->image_height,
        (unsigned char *)&player->frames[player->current_frame * frame_bytes]
    );
}

/* Swap players without touching the background, pitch, or frame. */
static void show_player(SoccerPlayer *player, int player_number) {
    player->current_frame = 0;
    draw_current_frame(player);                 /* new photo overwrites the old one in place */
    player->current_frame = 1 % player->frame_count;
    draw_gallery_label(player_number);          /* opaque text, no clear needed */
    draw_player_info(player);                   /* small card only */
}

void PhotoGallery_Run(void) {
    int selected_player;
    int previous_joystick;
    int joystick_state;
    SoccerPlayer gallery[2] = {
        {80, 55, 160, 120, messi,   4, 0,
         (const unsigned char *)"LIONEL MESSI",
         (const unsigned char *)"ARGENTINA  FORWARD"},
        {80, 55, 160, 120, ronaldo, 6, 0,
         (const unsigned char *)"CRISTIANO RONALDO",
         (const unsigned char *)"PORTUGAL  FORWARD"}
    };

    selected_player = 0;
    previous_joystick = 0;

    /* The only full-screen draw. */
    draw_gallery_screen(&gallery[selected_player], selected_player);

    /* Display the first frame immediately, then advance on ClockANI. */
    gallery[selected_player].current_frame = 0;
    draw_current_frame(&gallery[selected_player]);
    gallery[selected_player].current_frame = 1 % gallery[selected_player].frame_count;

    while (1) {
        joystick_state = (int)read_Joystick_state();

        /* SELECT exits the gallery and returns to the main menu. */
        if (joystick_state & KBD_SELECT) {
            while (read_Joystick_state() & KBD_SELECT) { }
            return;
        }

        /* Left and right switch players on the joystick's press edge. */
        if (((joystick_state & KBD_RIGHT) && !(previous_joystick & KBD_RIGHT)) ||
            ((joystick_state & KBD_LEFT)  && !(previous_joystick & KBD_LEFT))) {
            selected_player = (selected_player + 1) % 2;
            show_player(&gallery[selected_player], selected_player);
        }

        previous_joystick = joystick_state;

        /* Advance the selected player's animation without clearing the screen. */
        if (ClockANI) {
            ClockANI = 0;
            draw_current_frame(&gallery[selected_player]);
            gallery[selected_player].current_frame++;
            if (gallery[selected_player].current_frame >= gallery[selected_player].frame_count)
                gallery[selected_player].current_frame = 0;
        }
    }
}