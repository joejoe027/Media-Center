/****************************************************************************
 * LPC1768 / MCB1700 Multi-Mode Launcher
 *
 * Main menu for:
 *   1. Photo Gallery
 *   2. Audio Player
 *   3. 2048
 *   4. 1942 Shooter
 *
 * The shared GLCD, joystick, and 10 ms SysTick are initialized once here.
 * Each mode is a separate source file with an exported Run() function.
 ****************************************************************************/
#include <LPC17xx.H>
#include "GLCD.h"
#include "Peripheral.h"

extern volatile unsigned char ClockANI;
extern volatile unsigned long ticks;

extern void PhotoGallery_Run(void);
extern void Audio_Run(void);
extern void Game2048_Run(void);
extern void Game1942_Run(void);

#define MENU_BG       0x0841
#define MENU_NAVY     0x000F
#define MENU_PANEL    0x2124
#define MENU_SELECTED 0xFD20
#define MENU_WHITE    0xFFFF
#define MENU_MUTED    0xBDF7
#define MENU_CYAN     0x07FF
#define MENU_GOLD     0xFEA0

static const unsigned char *menu_labels[4] = {
    (const unsigned char *)"PHOTO GALLERY",
    (const unsigned char *)"AUDIO PLAYER",
    (const unsigned char *)"2048 PUZZLE",
    (const unsigned char *)"1942 SHOOTER"
};

static void menu_fill(int x, int y, int w, int h, unsigned short colour) {
    GLCD_SetTextColor(colour);
    GLCD_Bargraph(x, y, w, h, 1024);
}

static void draw_menu_option(int index, int selected) {
    int row;
    int y;
    unsigned short panel;
    unsigned short foreground;

    row = 2 + index * 2;       /* rows 2, 4, 6 and 8 */
    y = row * 24 - 2;
    panel = selected ? MENU_SELECTED : MENU_PANEL;
    foreground = selected ? MENU_NAVY : MENU_WHITE;

    /* Selected option gets a gold panel and a slim accent marker. */
    menu_fill(22, y, 276, 27, panel);
    if (selected)
        menu_fill(22, y, 5, 27, MENU_WHITE);

    GLCD_SetBackColor(panel);
    GLCD_SetTextColor(foreground);
    GLCD_DisplayString(row, 4, 1, (unsigned char *)menu_labels[index]);
}

/* Draws everything that never changes while you move the highlight. */
static void draw_main_menu(int selected) {
    int i;

    GLCD_Clear(MENU_BG);
    menu_fill(0, 0, 320, 48, MENU_NAVY);
    menu_fill(0, 46, 320, 2, MENU_GOLD);

    GLCD_SetBackColor(MENU_NAVY);
    GLCD_SetTextColor(MENU_GOLD);
    GLCD_DisplayString(0, 2, 1, (unsigned char *)"MEDIA CENTER");

    GLCD_SetTextColor(MENU_MUTED);
    GLCD_DisplayString(1, 2, 1, (unsigned char *)"CHOOSE YOUR MODE");

    for (i = 0; i < 4; i++)
        draw_menu_option(i, i == selected);

    menu_fill(0, 224, 320, 16, MENU_NAVY);
    GLCD_SetBackColor(MENU_NAVY);
    GLCD_SetTextColor(MENU_CYAN);
    GLCD_DisplayString(9, 0, 1, (unsigned char *)"UP/DOWN MOVE SELECT");
}

/* Moves the highlight by repainting only the two rows that changed. */
static void move_selection(int *selected, int step) {
    int old = *selected;
    *selected = (*selected + step + 4) % 4;
    draw_menu_option(old, 0);
    draw_menu_option(*selected, 1);
}

static void wait_for_joystick_release(void) {
    while (read_Joystick_state() != 0) { }
}

static void launch_mode(int selected) {
    /* Do not let the menu's SELECT press become the mode's first command. */
    wait_for_joystick_release();

    switch (selected) {
        case 0:
            PhotoGallery_Run();
            break;
        case 1:
            Audio_Run();
            break;
        case 2:
            Game2048_Run();
            break;
        case 3:
            Game1942_Run();
            break;
        default:
            break;
    }

    /* Ensure the returning mode's final button press is released before
       the menu starts accepting navigation again. */
    wait_for_joystick_release();
}

int main(void) {
    int selected;
    uint32_t joystick;
    uint32_t previous;

    selected = 0;
    previous = 0;

    GLCD_Init();
    Joystick_Init();
    SysTick_Config(SystemCoreClock / 100);  /* 10 ms IRQ tick used by all modes */

    draw_main_menu(selected);

        for (;;) {
        joystick = read_Joystick_state();

        if (((joystick & KBD_UP)   && !(previous & KBD_UP)) ||
            ((joystick & KBD_LEFT) && !(previous & KBD_LEFT))) {
            move_selection(&selected, -1);
            wait_for_joystick_release();
            previous = 0;
            continue;
        }

        if (((joystick & KBD_DOWN)  && !(previous & KBD_DOWN)) ||
            ((joystick & KBD_RIGHT) && !(previous & KBD_RIGHT))) {
            move_selection(&selected, 1);
            wait_for_joystick_release();
            previous = 0;
            continue;
        }

        if ((joystick & KBD_SELECT) && !(previous & KBD_SELECT)) {
            launch_mode(selected);
            draw_main_menu(selected);     /* full redraw only when returning */
            previous = 0;
            continue;
        }

        previous = joystick;
    }
}