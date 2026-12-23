/* Host tests for the 2048 game logic. The real 2048.c is included directly;
   the display and joystick are replaced with empty stubs. */
#include <stdio.h>
#include "../src/2048.c"

volatile unsigned long ticks;
volatile unsigned char ClockANI;
uint32_t read_Joystick_state(void) { return 0; }
void GLCD_Clear(unsigned short c) { (void)c; }
void GLCD_Bitmap(unsigned int x, unsigned int y, unsigned int w, unsigned int h,
                 unsigned char *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }

static int failures;

static void check(int ok, const char *name) {
    printf("%s: %s\n", ok ? "pass" : "FAIL", name);
    if (!ok) failures++;
}

/* Put one row on an empty board, slide it, and compare the result. */
static void slide(const char *name, int dir, unsigned long a, unsigned long b,
                  unsigned long c, unsigned long d, unsigned long e,
                  unsigned long f, unsigned long g, unsigned long h,
                  unsigned long points) {
    memset(board, 0, sizeof(board));
    score = 0;
    board[0][0] = a; board[0][1] = b; board[0][2] = c; board[0][3] = d;
    move_board(dir);
    check(board[0][0] == e && board[0][1] == f && board[0][2] == g &&
          board[0][3] == h && score == points, name);
}

int main(void) {
    int r, c, filled = 0;

    slide("tiles slide left",          DIR_LEFT,  0,2,0,4,  2,4,0,0,  0);
    slide("tiles slide right",         DIR_RIGHT, 2,0,4,0,  0,0,2,4,  0);
    slide("equal tiles merge",         DIR_LEFT,  2,2,0,0,  4,0,0,0,  4);
    slide("a tile merges only once",   DIR_LEFT,  2,2,2,2,  4,4,0,0,  8);
    slide("merge starts at the wall",  DIR_RIGHT, 2,2,2,0,  0,0,2,4,  4);
    slide("no chain merge",            DIR_LEFT,  4,2,2,0,  4,4,0,0,  4);

    memset(board, 0, sizeof(board));
    board[0][0] = 2; board[3][0] = 2;
    move_board(DIR_UP);
    check(board[0][0] == 4 && board[3][0] == 0, "columns merge upward");
    move_board(DIR_DOWN);
    check(board[3][0] == 4 && board[0][0] == 0, "columns slide downward");
    check(!move_board(DIR_DOWN), "a move that changes nothing is ignored");

    memset(board, 0, sizeof(board));
    add_random_tile(); add_random_tile();
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            if (board[r][c] == 2 || board[r][c] == 4) filled++;
    check(filled == 2, "new tiles are 2 or 4 on empty cells");

    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++) board[r][c] = ((r + c) % 2) ? 2 : 4;
    check(!board_has_moves(), "full board with no pairs is game over");
    check(!add_random_tile(), "no tile is added to a full board");
    board[3][3] = board[3][2];
    check(board_has_moves(), "full board with a pair can continue");
    board[0][0] = 2048;
    check(board_reached_2048(), "2048 tile is detected");

    if (failures) printf("%d TEST(S) FAILED\n", failures);
    else printf("ALL TESTS PASSED\n");
    return failures ? 1 : 0;
}
