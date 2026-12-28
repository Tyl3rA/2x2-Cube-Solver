#include <furi.h>
#include <gui/gui.h>
#include <input/input.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ====================== SOLVER CORE ======================
// One corner (Down-Back-Left) stays put, so only U, R and F moves are needed:
// 7! * 3^6 = 3,674,160 positions, none more than 11 moves from solved.
// IDA* with exact permutation and twist distance tables finds an optimal solution.

#define N_PERM 5040
#define N_TWIST 729
#define MAX_LEN 11

enum { FaceF, FaceR, FaceB, FaceL, FaceU, FaceD };

typedef enum {
    CubeOk,
    CubeUnfilled,
    CubeBadCount,
    CubeBadPiece,
    CubeBadTwist,
} CubeError;

typedef struct {
    uint16_t perm_move[N_PERM][3];
    uint16_t twist_move[N_TWIST][3];
    uint8_t perm_dist[N_PERM];
    uint8_t twist_dist[N_TWIST];
} Tables;

// Sticker indices are face * 4 + position. U/D sticker first, then clockwise.
// Order: UFR, UFL, UBL, UBR, DFR, DFL, DBR, and the fixed DBL.
static const uint8_t corner_stickers[8][3] = {
    {19, 4, 1}, {18, 0, 13}, {16, 12, 9}, {17, 8, 5},
    {21, 3, 6}, {20, 15, 2}, {23, 7, 10}, {22, 11, 14},
};

// Quarter turns U, R, F: position i receives the piece from move_from[m][i]
static const uint8_t move_from[3][7] = {
    {3, 0, 1, 2, 4, 5, 6},
    {4, 1, 2, 0, 6, 5, 3},
    {1, 5, 2, 3, 0, 4, 6},
};
static const uint8_t move_twist[3][7] = {
    {0, 0, 0, 0, 0, 0, 0},
    {2, 0, 0, 1, 1, 0, 2},
    {1, 2, 0, 0, 2, 1, 0},
};

static uint16_t perm_rank(const uint8_t p[7]) {
    uint16_t rank = 0;
    for(int i = 0; i < 7; i++) {
        int smaller = 0;
        for(int j = i + 1; j < 7; j++) smaller += p[j] < p[i];
        rank = rank * (7 - i) + smaller;
    }
    return rank;
}

static void perm_unrank(uint16_t rank, uint8_t p[7]) {
    uint8_t digit[7];
    for(int i = 6; i >= 0; i--) {
        digit[i] = rank % (7 - i);
        rank /= (7 - i);
    }
    uint8_t pool[7] = {0, 1, 2, 3, 4, 5, 6};
    for(int i = 0; i < 7; i++) {
        p[i] = pool[digit[i]];
        for(int j = digit[i]; j < 6 - i; j++) pool[j] = pool[j + 1];
    }
}

// Twist is stored for six corners; the seventh follows from the other six
static uint16_t twist_rank(const uint8_t t[7]) {
    uint16_t rank = 0;
    for(int i = 0; i < 6; i++) rank = rank * 3 + t[i];
    return rank;
}

static void twist_unrank(uint16_t rank, uint8_t t[7]) {
    int sum = 0;
    for(int i = 5; i >= 0; i--) {
        t[i] = rank % 3;
        rank /= 3;
        sum += t[i];
    }
    t[6] = (3 - sum % 3) % 3;
}

// Breadth-first distances; U, U2 and U' each count as one move
static void fill_distances(uint8_t* dist, const uint16_t (*move)[3], int size) {
    memset(dist, 0xFF, size);
    dist[0] = 0;
    bool changed = true;
    for(uint8_t depth = 0; changed; depth++) {
        changed = false;
        for(int i = 0; i < size; i++) {
            if(dist[i] != depth) continue;
            for(int m = 0; m < 3; m++) {
                uint16_t next = i;
                for(int turn = 0; turn < 3; turn++) {
                    next = move[next][m];
                    if(dist[next] == 0xFF) {
                        dist[next] = depth + 1;
                        changed = true;
                    }
                }
            }
        }
    }
}

static void tables_init(Tables* tb) {
    uint8_t cur[7], next[7];
    for(int m = 0; m < 3; m++) {
        for(int r = 0; r < N_PERM; r++) {
            perm_unrank(r, cur);
            for(int i = 0; i < 7; i++) next[i] = cur[move_from[m][i]];
            tb->perm_move[r][m] = perm_rank(next);
        }
        for(int r = 0; r < N_TWIST; r++) {
            twist_unrank(r, cur);
            for(int i = 0; i < 7; i++) next[i] = (cur[move_from[m][i]] + move_twist[m][i]) % 3;
            tb->twist_move[r][m] = twist_rank(next);
        }
    }
    fill_distances(tb->perm_dist, (const uint16_t(*)[3])tb->perm_move, N_PERM);
    fill_distances(tb->twist_dist, (const uint16_t(*)[3])tb->twist_move, N_TWIST);
}

// Turns stickers into a permutation and twist. Works with any color scheme
// and any way of holding the cube.
static CubeError parse_cube(const char st[24], uint16_t* perm, uint16_t* twist) {
    static const char colors[] = "ROYGBW";
    uint8_t c[24];
    int count[6] = {0};
    for(int i = 0; i < 24; i++) {
        const char* found = st[i] ? strchr(colors, st[i]) : NULL;
        if(!found) return CubeUnfilled;
        c[i] = found - colors;
        count[c[i]]++;
    }
    for(int i = 0; i < 6; i++)
        if(count[i] != 4) return CubeBadCount;

    // Colors that share a corner are neighbors; the one left over is opposite
    uint8_t near[6] = {0};
    for(int k = 0; k < 8; k++) {
        uint8_t mask = 0;
        for(int n = 0; n < 3; n++) mask |= 1 << c[corner_stickers[k][n]];
        for(int n = 0; n < 3; n++) near[c[corner_stickers[k][n]]] |= mask;
    }
    uint8_t opposite[6];
    for(int i = 0; i < 6; i++) {
        uint8_t left = 0x3F & ~near[i];
        if(left == 0 || (left & (left - 1))) return CubeBadPiece;
        opposite[i] = __builtin_ctz(left);
    }

    // The fixed DBL corner defines what "solved" looks like
    uint8_t solved[6];
    solved[FaceD] = c[22];
    solved[FaceB] = c[11];
    solved[FaceL] = c[14];
    solved[FaceU] = opposite[solved[FaceD]];
    solved[FaceF] = opposite[solved[FaceB]];
    solved[FaceR] = opposite[solved[FaceL]];

    uint8_t p[7], t[7];
    uint8_t used = 0;
    int twist_sum = 0;
    for(int pos = 0; pos < 7; pos++) {
        bool found = false;
        for(int piece = 0; piece < 7 && !found; piece++) {
            for(int ori = 0; ori < 3 && !found; ori++) {
                bool match = true;
                for(int n = 0; n < 3; n++) {
                    if(c[corner_stickers[pos][(n + ori) % 3]] !=
                       solved[corner_stickers[piece][n] / 4])
                        match = false;
                }
                if(match) {
                    p[pos] = piece;
                    t[pos] = ori;
                    found = true;
                }
            }
        }
        if(!found || (used & (1 << p[pos]))) return CubeBadPiece;
        used |= 1 << p[pos];
        twist_sum += t[pos];
    }
    if(twist_sum % 3) return CubeBadTwist;
    *perm = perm_rank(p);
    *twist = twist_rank(t);
    return CubeOk;
}

// Depth-first search. A move is encoded as face * 3 + (quarter turns - 1).
static bool search(
    const Tables* tb,
    uint16_t perm,
    uint16_t twist,
    int left,
    int last_face,
    uint8_t* path) {
    if(left == 0) return perm == 0 && twist == 0;
    if(tb->perm_dist[perm] > left || tb->twist_dist[twist] > left) return false;
    for(int face = 0; face < 3; face++) {
        if(face == last_face) continue;
        uint16_t p = perm, t = twist;
        for(int turn = 0; turn < 3; turn++) {
            p = tb->perm_move[p][face];
            t = tb->twist_move[t][face];
            *path = face * 3 + turn;
            if(search(tb, p, t, left - 1, face, path + 1)) return true;
        }
    }
    return false;
}

// Returns the number of moves (shortest possible), or -1 if none found
static int solve(const Tables* tb, uint16_t perm, uint16_t twist, uint8_t path[MAX_LEN]) {
    for(int len = 0; len <= MAX_LEN; len++)
        if(search(tb, perm, twist, len, -1, path)) return len;
    return -1;
}

// ====================== APP ======================
typedef enum { SceneInput, SceneSolving, SceneSolution } Scene;

enum { SelPrev = 4, SelNext = 5 };

typedef struct {
    FuriMessageQueue* queue;
    Tables* tables;
    Scene scene;
    int face;
    int sel; // 0-3 stickers, then Prev and Next
    char stickers[24];
    CubeError error;
    uint8_t path[MAX_LEN];
    int length;
} App;

static const char* const face_names[6] = {"Front", "Right", "Back", "Left", "Up", "Down"};
static const char* const face_hints[6] = {"Up on top", "Up on top", "Up on top", "Up on top", "Front on bottom", "Front on top"};

static const char* error_text(CubeError error) {
    switch(error) {
    case CubeUnfilled: return "Fill every sticker";
    case CubeBadCount: return "Need 4 of each color";
    case CubeBadPiece: return "Impossible corner";
    case CubeBadTwist: return "A corner is twisted";
    default: return "";
    }
}

static void draw_input(Canvas* canvas, const App* app) {
    char title[20];
    snprintf(title, sizeof(title), "%s %d/6", face_names[app->face], app->face + 1);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 0, 9, title);
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 0, 19, app->error ? error_text(app->error) : face_hints[app->face]);

    for(int i = 0; i < 4; i++) {
        int x = 20 + (i % 2) * 20;
        int y = 23 + (i / 2) * 20;
        char text[2] = {app->stickers[app->face * 4 + i], 0};
        canvas_draw_frame(canvas, x, y, 21, 21);
        if(app->sel == i) canvas_draw_frame(canvas, x + 2, y + 2, 17, 17);
        canvas_draw_str(canvas, x + 8, y + 14, text);
    }

    canvas_draw_str(canvas, 84, 35, "Prev");
    canvas_draw_str(canvas, 84, 55, app->face == 5 ? "Solve" : "Next");
    if(app->sel == SelPrev) canvas_draw_frame(canvas, 80, 25, 34, 14);
    if(app->sel == SelNext) canvas_draw_frame(canvas, 80, 45, 34, 14);
}

static void draw_solution(Canvas* canvas, const App* app) {
    char text[24];
    canvas_set_font(canvas, FontPrimary);
    if(app->length == 0) {
        canvas_draw_str(canvas, 0, 9, "Already solved!");
        return;
    }
    snprintf(text, sizeof(text), "Solution: %d moves", app->length);
    canvas_draw_str(canvas, 0, 9, text);
    for(int i = 0; i < app->length; i++) {
        static const char* const names[9] = {
            "U", "U2", "U'", "R", "R2", "R'", "F", "F2", "F'"};
        canvas_draw_str(canvas, 2 + (i % 6) * 21, 24 + (i / 6) * 13, names[app->path[i]]);
    }
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 0, 52, "Hold as entered:");
    canvas_draw_str(canvas, 0, 62, "Front facing you, Up on top");
}

static void draw_callback(Canvas* canvas, void* context) {
    const App* app = context;
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);
    if(app->scene == SceneInput) {
        draw_input(canvas, app);
    } else if(app->scene == SceneSolving) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 34, 35, "Solving...");
    } else {
        draw_solution(canvas, app);
    }
}

static void input_callback(InputEvent* event, void* context) {
    App* app = context;
    furi_message_queue_put(app->queue, event, FuriWaitForever);
}

static void cycle_color(App* app, int step) {
    static const char colors[] = "ROYGBW";
    char* sticker = &app->stickers[app->face * 4 + app->sel];
    const char* found = strchr(colors, *sticker);
    int i = found ? (int)(found - colors) : (step > 0 ? -1 : 0);
    *sticker = colors[(i + step + 6) % 6];
}

static void run_solver(App* app, ViewPort* view_port) {
    uint16_t perm, twist;
    app->error = parse_cube(app->stickers, &perm, &twist);
    if(app->error != CubeOk) return;
    app->scene = SceneSolving;
    view_port_update(view_port);
    app->length = solve(app->tables, perm, twist, app->path);
    app->scene = app->length < 0 ? SceneInput : SceneSolution;
}

// Returns false when the app should close
static bool handle_input(App* app, const InputEvent* event, ViewPort* view_port) {
    if(event->key == InputKeyBack && event->type == InputTypeLong) return false;

    // Long OK on a sticker cycles the colors backwards
    if(event->type == InputTypeLong) {
        if(event->key == InputKeyOk && app->scene == SceneInput && app->sel < 4) {
            cycle_color(app, -1);
            app->error = CubeOk;
        }
        return true;
    }
    if(event->type != InputTypeShort) return true;

    if(app->scene == SceneSolution) {
        if(event->key == InputKeyBack) app->scene = SceneInput; // entries are kept
        if(event->key == InputKeyOk) { // new cube
            memset(app->stickers, '-', sizeof(app->stickers));
            app->face = 0;
            app->sel = 0;
            app->scene = SceneInput;
        }
        return true;
    }

    int sel = app->sel;
    switch(event->key) {
    case InputKeyUp:
        if(sel == 2 || sel == 3) app->sel -= 2;
        if(sel == SelNext) app->sel = SelPrev;
        break;
    case InputKeyDown:
        if(sel < 2) app->sel += 2;
        if(sel == SelPrev) app->sel = SelNext;
        break;
    case InputKeyLeft:
        if(sel == 1 || sel == 3) app->sel--;
        if(sel == SelPrev) app->sel = 1;
        if(sel == SelNext) app->sel = 3;
        break;
    case InputKeyRight:
        if(sel == 0 || sel == 2) app->sel++;
        if(sel == 1) app->sel = SelPrev;
        if(sel == 3) app->sel = SelNext;
        break;
    case InputKeyOk:
        app->error = CubeOk;
        if(sel < 4) {
            cycle_color(app, 1);
        } else if(sel == SelPrev) {
            app->face = (app->face + 5) % 6;
            app->sel = 0;
        } else if(app->face < 5) {
            app->face++;
            app->sel = 0;
        } else {
            run_solver(app, view_port);
        }
        break;
    case InputKeyBack:
        if(app->face == 0) return false;
        app->face--;
        app->sel = 0;
        app->error = CubeOk;
        break;
    default:
        break;
    }
    return true;
}

int32_t cube2_solver_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    memset(app->stickers, '-', sizeof(app->stickers));
    app->tables = malloc(sizeof(Tables)); // about 40 KB
    app->queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app->scene = SceneSolving; // shown while the tables are built

    ViewPort* view_port = view_port_alloc();
    view_port_draw_callback_set(view_port, draw_callback, app);
    view_port_input_callback_set(view_port, input_callback, app);
    Gui* gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(gui, view_port, GuiLayerFullscreen);

    tables_init(app->tables);
    app->scene = SceneInput;
    view_port_update(view_port);

    InputEvent event;
    while(furi_message_queue_get(app->queue, &event, FuriWaitForever) == FuriStatusOk) {
        if(!handle_input(app, &event, view_port)) break;
        view_port_update(view_port);
    }

    gui_remove_view_port(gui, view_port);
    view_port_free(view_port);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(app->queue);
    free(app->tables);
    free(app);
    return 0;
}