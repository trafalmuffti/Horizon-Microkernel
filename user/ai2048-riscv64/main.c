/*
 * ai2048 - a 2048 game that plays itself.
 *
 * No input: an AI picks the move each step, the game runs for ten
 * steps, and the board is printed after each one. Randomness (tile
 * spawns) comes from util's librand.h, the xorshift32 shared by all
 * Horizon user programs - libh itself has no RNG.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../util-i586/librand.h"   /* librand32() */

/* ── Board ────────────────────────────────────────────────────────── */

static int board[4][4];

static void spawn_tile(void)
{
    int empty[16];
    int n = 0;

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (board[r][c] == 0)
                empty[n++] = r * 4 + c;

    if (n == 0)
        return;

    int cell = empty[librand32() % (uint32_t)n];
    board[cell / 4][cell % 4] = (librand32() % 10 == 0) ? 4 : 2;
}

static void print_board(void)
{
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int v = board[r][c];
            if (v == 0) {
                printf("   .");
            } else {
                int digits = (v >= 1000) ? 4 : (v >= 100) ? 3
                           : (v >= 10) ? 2 : 1;
                for (int s = 0; s < 4 - digits; ++s)
                    putchar(' ');
                printf("%i", v);
            }
        }
        putchar('\n');
    }
}

/* ── Moves ────────────────────────────────────────────────────────── */

/* Slide one line of four toward index 0, merging each pair once.
 * Returns the points gained from merges. */
static int slide_line(int line[4])
{
    int tmp[4] = {0, 0, 0, 0};
    int out[4] = {0, 0, 0, 0};
    int n = 0;
    int gained = 0;

    for (int i = 0; i < 4; ++i)
        if (line[i])
            tmp[n++] = line[i];

    for (int i = 0; i < 3; ++i) {
        if (tmp[i] && tmp[i] == tmp[i + 1]) {
            tmp[i] *= 2;
            gained += tmp[i];
            tmp[i + 1] = 0;
            ++i; /* a tile made by a merge cannot merge again this move */
        }
    }

    n = 0;
    for (int i = 0; i < 4; ++i)
        if (tmp[i])
            out[n++] = tmp[i];

    for (int i = 0; i < 4; ++i)
        line[i] = out[i];

    return gained;
}

/* Directions: 0 left, 1 up, 2 right, 3 down. */
static void cell_for(int dir, int line, int i, int* r, int* c)
{
    switch (dir) {
    case 0:  *r = line;     *c = i;         break; /* left  */
    case 1:  *r = i;        *c = line;      break; /* up    */
    case 2:  *r = line;     *c = 3 - i;     break; /* right */
    default: *r = 3 - i;    *c = line;      break; /* down  */
    }
}

/* Apply a move to b; returns merge points, or -1 if nothing moved. */
static int apply_move(int b[4][4], int dir)
{
    int before[4][4];
    int gained = 0;

    memcpy(before, b, sizeof(before));

    for (int line = 0; line < 4; ++line) {
        int cells[4];
        int r, c;

        for (int i = 0; i < 4; ++i) {
            cell_for(dir, line, i, &r, &c);
            cells[i] = b[r][c];
        }
        gained += slide_line(cells);
        for (int i = 0; i < 4; ++i) {
            cell_for(dir, line, i, &r, &c);
            b[r][c] = cells[i];
        }
    }

    /* libh's memcmp takes a const char* second argument, so compare
     * the cells directly. */
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (before[r][c] != b[r][c])
                return gained;
    return -1;
}

/* ── The AI: greedy one-move lookahead ────────────────────────────── */

/* Score a position: merge points dominate, then keeping the board
 * open, then a small bonus for the largest tile sitting in a corner
 * (the usual 2048 survival shape). */
static int evaluate(int b[4][4], int gained)
{
    int empty = 0;
    int maxv = 0;

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            if (b[r][c] == 0)
                ++empty;
            else if (b[r][c] > maxv)
                maxv = b[r][c];
        }

    int score = gained * 10 + empty * 5;
    if (b[0][0] == maxv || b[0][3] == maxv ||
        b[3][0] == maxv || b[3][3] == maxv)
        score += 3;

    return score;
}

static const char* dir_names[4] = { "left", "up", "right", "down" };

int main(void)
{
    int score = 0;

    spawn_tile();
    spawn_tile();

    printf("2048, AI playing - ten steps.\n");
    print_board();

    for (int step = 1; step <= 10; ++step) {
        int best_dir = -1;
        int best_value = -1;
        int best_gain = 0;

        /* Try every direction on a copy; keep the best-scoring one.
         * Ties go to the earliest direction (left, up, right, down). */
        for (int dir = 0; dir < 4; ++dir) {
            int trial[4][4];
            memcpy(trial, board, sizeof(trial));
            int gain = apply_move(trial, dir);
            if (gain < 0)
                continue;
            int value = evaluate(trial, gain);
            if (value > best_value) {
                best_value = value;
                best_dir = dir;
                best_gain = gain;
            }
        }

        if (best_dir < 0) {
            printf("Step %i: no moves left. Game over.\n", step);
            break;
        }

        apply_move(board, best_dir);
        score += best_gain;
        spawn_tile();

        printf("Step %i: %s (+%i)\n", step, dir_names[best_dir], best_gain);
        print_board();
    }

    int maxv = 0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (board[r][c] > maxv)
                maxv = board[r][c];

    printf("Final score: %i, largest tile: %i\n", score, maxv);
    return 0;
}
