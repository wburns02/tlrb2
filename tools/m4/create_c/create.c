/* CREATE: C port of tools/m4/create.py (CREATE A PLAYER, CREATE.EXE). Host build
 * with gcc for parity tests, DOS build with OpenWatcom (16-bit real mode, large
 * model). Reads the team V20 of the first league team picked, lets the player type
 * a new player into a roster slot, writes the roster and season records of that slot
 * in place, then sets CONTROL[1] = CONTROL[0] so TONY2.BAT restarts MAIN. Screen
 * output matches the Python reference pixel for pixel.
 * usage: CREATE [/KEYS:k,k,...] [/RAW:FILE] [/CTEAM:PATH] [LEAGUE_DIR [FONT_DIR [ANMS_DIR]]]
 * LEAGUE_DIR defaults to the current league's dir (league.h, C16.1).
 * /CTEAM: the create_team program of NEW TEAM (C72c): CTEAM.EXE on DOS, create_team_host on
 * the host build. CREATE runs it through system() and reads its first output line back.
 * exit 0 ok, 2 on bad usage, font failure or /RAW write failure.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef __WATCOMC__
#include <dos.h>
#include <i86.h>
#include <conio.h>
#define DIR_SEP '\\'
#else
#include <dirent.h>
#define DIR_SEP '/'
#endif

#include "../statline.h"

/* the managed-repair core shared with ROSTERS (C69, tools/m4/repair.h). The
 * helpers this file does not call would fail the host build's -Werror (unused
 * static function), so their warnings are off for the include. */
#if defined(__GNUC__) && !defined(__WATCOMC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "../repair.h"
#if defined(__GNUC__) && !defined(__WATCOMC__)
#pragma GCC diagnostic pop
#endif

/* C76: the TRADE decision (value, SP / RP, need, top 3, verdict), pure image views */
#include "trade.h"

/* teamids.h has helpers this file does not call; gcc -Werror would stop on them */
#if defined(__GNUC__) && !defined(__WATCOMC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "../teamids.h"
#if defined(__GNUC__) && !defined(__WATCOMC__)
#pragma GCC diagnostic pop
#endif

#include "../league.h"

#define FB_W   320
#define FB_H   200
#define FB_SIZE 64000

#define C_BLACK  0
#define C_WHITE  15
#define C_DRED   4
#define C_TITLE_RED 208
#define C_HEADER_GOLD 207
#define C_ROW_TAN 188
#define C_FRAME_TAN 193
#define C_BG_BROWN 215
#define C_GRID_GRAY 7

#define ROW_H 11
#define ROWS_PER_PAGE 12
#define CHAR_W 7
#define SLEN 64             /* cell / line text cap */

/* BIOS int 16h codes; ASCII keys are their char code */
#define KEY_ESC 27
#define KEY_ENTER 13
#define KEY_BACK 8
#define KEY_LEFT 0x4b00
#define KEY_RIGHT 0x4d00
#define KEY_PGUP 0x4900
#define KEY_PGDN 0x5100
#define KEY_UP 0x4800
#define KEY_DOWN 0x5000

#define S_TEAM 0
#define S_SLOT 1
#define S_EDIT 2
#define S_CONFIRM 3
#define S_DONE 4
#define S_RELEASE 5
#define S_TRADE_TEAM 6
#define S_TRADE_PICK 7
#define S_TRADE_OFFER 8
#define S_NT 9                  /* C72c: NEW TEAM (REPLACE A TEAM), after S_TRADE_OFFER */

/* V20 layout: 295 byte header, then 80 records of 143 bytes; record s is the roster
 * half of slot s, record s + 40 its season half */
#define RECORD_LEN 143
#define HEADER_LEN 295
#define CURSOR "^"
#define ROSTER_SLOTS 40
#define PITCHER_SLOTS 16
#define IMAGE_LEN (HEADER_LEN + 80 * RECORD_LEN)
#define DEFAULT_YEAR_BYTE 123

/* *.MAJ: AL stems at 0x21d, NL stems at 0x758c, 8 bytes per slot after 0x1d7 (3 divisions
 * use slots 16..23, so the last stem is NL slot 23) */
#define NL_BASE 0x758c
#define MAJ_STEM_OFF 0x1d7
#define MAJ_MIN_LEN (NL_BASE + MAJ_STEM_OFF + 8 * 24)
#define MAJ_SIZE 59771
#define MAXV 64

#define LAST_MAX 11
#define FIRST_MAX 7
#define AGE_MIN 18
#define AGE_MAX 45
#define DEFAULT_AGE 22
#define DEFAULT_RATING 6
#define RATING_CAP 12
#define PIT_ENDURANCE_CAP 10
#define FACE_DEFAULT_N 30
#define FACE_CUSTOM_BASE 400
#define FACE_PAGE 10
#define FACE_TABLE_MAX 981
#define FACE_READ_MAX 982
#define PORTRAIT_W 48
#define PORTRAIT_H 56
#define FACE_X 244
#define FACE_Y 43
#define LAST_POOL_N 128         /* rookies.LAST_NAMES count */
#define FIRST_POOL_N 64         /* rookies.FIRST_NAMES count */

/* C72c NEW TEAM (create.py NT_ROWS and friends): rows 0 NAME, 1 ABBR, 2 MAIN, 3 ACCENT, 4 STADIUM,
 * 5 CREATE */
#define NT_ROWS 6
#define NT_CREATE_ROW 5
#define NT_NAME_MAX 13
#define NT_ABBR_MAX 3
#define NT_MAIN_DEF 1           /* NAVY */
#define NT_ACCENT_DEF 8         /* RED */
#define NT_PAL_N 16             /* the palette entries */
#define NT_STADS_MAX 32         /* at most one stadium per team (g_teams holds 32) */
#define NT_RAMP_CHARS 80        /* 24 decimals of 0..63 with commas, 72 bytes with the NUL */
#ifndef NT_CMD_MAX
#ifdef __WATCOMC__
#define NT_CMD_MAX 123          /* C72d: the longest line system() runs on real DOS (measured on the rig) */
#else
#define NT_CMD_MAX 1000
#endif
#endif
#define NT_MSG_MAX 32           /* the longest NEW TEAM footer text is 25 chars */

#ifdef __WATCOMC__
#define FARDATA __far
#else
#define FARDATA
#endif

#define DEF_ANMS "ANMS"

/* the create_team program of NEW TEAM (/CTEAM: overrides it) */
#ifdef __WATCOMC__
#define DEF_CTEAM "CTEAM.EXE"
#else
#define DEF_CTEAM "create_team_host"
#endif

/* font glyph: assets.parse_fnt layout (MSB first, rows * ceil(bits/8) bytes) */
typedef struct {
    uint8_t rows, bits, adv, bpr;
    uint16_t off;               /* offset into font->bytes */
} Glyph;

/* one font file: 95 glyphs of char 32..126 (parse_fnt requires count 95) */
typedef struct {
    Glyph g[95];
    uint16_t count;             /* u16 count from the file header */
    uint8_t *bytes;
} Font;

/* the new player being typed (create.py form): names as typed, NUL ended */
typedef struct {
    char last[12];
    char first[8];
    int16_t pos, pos2, hands, age, face;
    int16_t r[6];
} Form;

/* the NEW TEAM form (create.py st['nt']): NAME and ABBR as typed (NUL ended), the colour indexes
 * 0..15, and the stadium list with its index. stads holds the distinct stadium stems in list order. */
typedef struct {
    char name[NT_NAME_MAX + 1];
    char abbr[NT_ABBR_MAX + 1];
    int16_t main, accent, stad, nstads;
    char stads[NT_STADS_MAX][9];
} NewTeam;

/* the program state (create.py state dict; the image lives in g_image) */
typedef struct {
    int16_t screen, cursor, team, slot, msg, budget;
    int16_t msgn;               /* C69: the POOLn of a RELEASED TO POOLn message */
    int16_t give, get, bteam;   /* C76: slot of A given, slot of B asked for, B's team index */
    uint32_t seed;              /* C34: session auto-fill seed, 1 at start */
    Form form;
    NewTeam nt;                 /* C72c: the NEW TEAM form */
    char msgt[NT_MSG_MAX];      /* C72c: a text footer message (NEW TEAM, TEAM CREATED), "" when none */
} State;

/* one team of the league: lg 0..31, stem (NUL ended), display text */
typedef struct {
    int lg;
    char stem[9];
    char disp[SLEN];
} Team;

/* list screen: column table, row count, highlight flag and footer */
typedef struct {
    const char *header;
    int x, w, ralign;
} ColDef;

typedef struct {
    char title[SLEN];
    const ColDef *cols;
    int ncols;
    int nrows;
    int hl;
    const char *footer;
} ListView;

static Font *g_main, *g_bold;
static uint8_t FARDATA g_fb[FB_SIZE];
static uint8_t FARDATA g_pal[768];
static uint8_t FARDATA g_image[IMAGE_LEN];   /* team V20 image, in place saves */
static uint8_t FARDATA g_maj[MAJ_SIZE];      /* the league's first MAJ (team ids and stems) */
static Team g_teams[32];
static int g_nteams;
static char g_lgdir[260];        /* LEAGUE_DIR, for the team V20 files */
static char g_anms[260];         /* ANMS_DIR, for PORTRAIT.ANM and FACEGRP.DAT */
static int g_face_n;             /* face table size (faces.py load_faces) */
static int g_face_c;             /* PORTRAIT.ANM count c, capped at FACE_TABLE_MAX (create.py portrait_count) */
static uint8_t g_face_grp[FACE_TABLE_MAX];
static uint8_t g_px[PORTRAIT_W * PORTRAIT_H];
static uint8_t FARDATA g_poolimg[V20_SIZE];   /* C69: the pools' image buffer */
/* C76: team B's V20 image shares the pool buffer (a release and a trade never overlap;
 * B is read again on every ENTER of the trade team list) */
#define g_bimg g_poolimg
static State g_state;
static int g_saved;
static char g_cteam[128];        /* C72c: /CTEAM:PATH, the create_team program */
static long g_majlen;           /* C72c: the bytes of g_maj that load_teams read */
static char FARDATA g_cmd[1280]; /* C72c: the CTEAM command line (C72d: "CTEAM @ARGFILE > OUT") */

/* stock face groups (rookies.STOCK_FACE_GROUP) for faces 0..29 */
static const uint8_t STOCK_GRP[30] = {
    0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 0, 1, 0, 1, 1, 1, 0, 0, 1, 0, 1, 0, 0 };

static const char *POS_LABELS[16] = {
    "P", "C", "1B", "2B", "3B", "SS", "LF", "CF", "RF", "DH", "OF", "IF",
    "OI", "CO", "CI", "C3" };
/* hands index -> bats and throws letters (create.py HANDS) */
static const char HANDS_BATS[6] = { 'R', 'L', 'S', 'R', 'L', 'S' };
static const char HANDS_THROWS[6] = { 'R', 'L', 'R', 'L', 'R', 'L' };
/* C20b second position per pos1 code 0..9 (rookies.POS2_OF) */
static const uint8_t POS2_OF[10] = { 0, 1, 2, 11, 12, 11, 10, 10, 10, 9 };

/* edit rows: field ids, then the row labels (batter 14 rows, pitcher 10 rows) */
enum { FLD_LAST, FLD_FIRST, FLD_POS, FLD_POS2, FLD_HANDS, FLD_AGE, FLD_R0, FLD_R1,
       FLD_R2, FLD_R3, FLD_R4, FLD_R5, FLD_FACE, FLD_SAVE };
static const uint8_t BAT_FIELDS[14] = { FLD_LAST, FLD_FIRST, FLD_POS, FLD_POS2,
    FLD_HANDS, FLD_AGE, FLD_R0, FLD_R1, FLD_R2, FLD_R3, FLD_R4, FLD_R5, FLD_FACE,
    FLD_SAVE };
static const uint8_t PIT_FIELDS[10] = { FLD_LAST, FLD_FIRST, FLD_POS, FLD_HANDS,
    FLD_AGE, FLD_R0, FLD_R1, FLD_R2, FLD_FACE, FLD_SAVE };
static const char *BAT_LABEL[14] = { "LAST NAME", "FIRST NAME", "POSITION", "SECOND POS",
    "HANDS", "AGE", "POWER", "BUNT", "HIT AND RUN", "SPEED", "RANGE", "ARM", "FACE",
    "SAVE PLAYER" };
static const char *PIT_LABEL[10] = { "LAST NAME", "FIRST NAME", "POSITION", "HANDS",
    "AGE", "CONTROL", "VELOCITY", "ENDURANCE", "FACE", "SAVE PLAYER" };

static const char *FOOT_TEAM = "UP DOWN  ENTER PICK  N NEW TEAM  ESC EXIT";
static const char *FOOT_NT = "UP DOWN LEFT RIGHT  ENTER  ESC TEAMS";
static const char *FOOT_SLOT = "UP DOWN  ENTER NEW  C COPY  ESC TEAMS";
static const char *FOOT_RELEASE = "Y RELEASE   N ESC BACK";
static const char *FOOT_TRADE_TEAM = "UP DOWN   ENTER PICK   ESC BACK";
static const char *FOOT_TRADE_PICK = "UP DOWN  ENTER PICK  ESC BACK";
static const char *FOOT_TRADE_OFFER = "Y PROPOSE   N ESC BACK";
static const char *FOOT_CONFIRM = "ENTER REPLACE   ESC BACK";
static const char *FOOT_DONE = "ENTER CREATE ANOTHER   ESC EXIT";
static const char *FOOT_NAME = "TYPE NAME   UP DOWN   ESC SLOTS";
static const char *FOOT_SAVE = "ENTER SAVE   UP DOWN   ESC SLOTS";
static const char *FOOT_FIELD = "UP DOWN LEFT RIGHT  A AUTO  N NAME  ESC";
static const char *MSG_NAME = "TYPE A LAST NAME FIRST";
/* C31: point budgets per mode (OFF, ROOKIE, REGULAR, STAR) and messages */
static const uint8_t BUDGET_BAT[4] = { 0, 36, 45, 54 };
static const uint8_t BUDGET_PIT[4] = { 0, 18, 24, 28 };
static const char *BUDGET_NAMES[4] = { "OFF", "ROOKIE", "REGULAR", "STAR" };
static const char *MSG_BUDGET = "OVER THE POINT BUDGET, PRESS B";
/* C69: pool release messages (st->msg indexes MSG_POOL; 0 = cleared) */
static const char *MSG_POOL[2] = { "POOL FULL", "NO RESERVE" };
/* C76: trade messages (st->msg 6..10 index MSG_TRADE) */
static const char *MSG_TRADE[5] = { "DECLINED: SAME TYPE ONLY", "DECLINED: UNTOUCHABLE",
    "DECLINED: NOT ENOUGH VALUE", "TRADE ACCEPTED", "TRADE FAILED" };

/* C72c: the 16 colours of the two pickers (create.py PALETTE): name and 6 bit (r, g, b) */
typedef struct {
    const char *name;
    uint8_t rgb[3];
} NtColour;
static const NtColour NT_PALETTE[NT_PAL_N] = {
    { "BLACK", { 12, 12, 12 } }, { "NAVY", { 6, 9, 26 } }, { "ROYAL", { 8, 18, 46 } },
    { "SKY", { 28, 44, 58 } }, { "GREEN", { 6, 32, 14 } }, { "TEAL", { 6, 34, 34 } },
    { "PURPLE", { 28, 10, 36 } }, { "MAROON", { 30, 6, 10 } }, { "RED", { 50, 8, 10 } },
    { "ORANGE", { 60, 26, 4 } }, { "GOLD", { 58, 46, 6 } }, { "YELLOW", { 62, 58, 12 } },
    { "BROWN", { 28, 16, 8 } }, { "GRAY", { 30, 30, 32 } }, { "SILVER", { 46, 46, 48 } },
    { "WHITE", { 60, 60, 60 } } };
/* C72c: create_team status word -> the NEW TEAM footer (create.py NT_REFUSAL); any other word
 * is CREATE FAILED */
typedef struct {
    const char *word;
    const char *text;
} NtRefusal;
static const NtRefusal NT_REFUSAL[7] = {
    { "bad-form", "NAME OR ABBR ALREADY USED" }, { "season-under-way", "SEASON UNDER WAY" },
    { "no-stem", "LEAGUE FULL" }, { "no-id", "LEAGUE FULL" }, { "pool", "POOL FULL" },
    { "no-team", "TEAM NOT FOUND" }, { "no-league", "NO LEAGUE FILE" } };

/* C37: the rookie name pools (rookies.LAST_NAMES / FIRST_NAMES, identical order;
 * the pointer arrays kept out of DGROUP like the other big tables). LAST_NAMES has
 * 128 entries, FIRST_NAMES 64; test_create_c pins both tables to the Python lists. */
static const char *const FARDATA C37_LAST_NAMES[LAST_POOL_N] = {
    "Adams", "Allen", "Anderson", "Baker", "Barnes", "Bell", "Bennett",
    "Brooks", "Brown", "Butler", "Campbell", "Carter", "Clark", "Cole",
    "Cook", "Cooper", "Cox", "Crawford", "Cross", "Davis", "Diaz", "Edwards",
    "Evans", "Fisher", "Flores", "Foster", "Fox", "Gray", "Green", "Hall",
    "Harris", "Hart", "Hayes", "Hill", "Howard", "Hughes", "Jackson",
    "James", "Jenkins", "Johnson", "Jones", "Kelly", "King", "Lee", "Lewis",
    "Long", "Marsh", "Martin", "Mason", "May", "Miller", "Mitchell", "Moore",
    "Morris", "Myers", "Nelson", "Parker", "Patel", "Perry", "Peterson",
    "Phillips", "Powell", "Price", "Reed", "Richardson", "Riley", "Rivera",
    "Roberts", "Robinson", "Ross", "Russell", "Sanchez", "Scott", "Shaw",
    "Simmons", "Smith", "Spencer", "Stevens", "Stewart", "Stone", "Sullivan",
    "Taylor", "Thomas", "Thompson", "Torres", "Turner", "Ward", "Watson",
    "Webb", "Wells", "West", "White", "Wilcox", "Williams", "Wilson", "Wood",
    "Wright", "Young", "Arnold", "Beck", "Burke", "Chambers", "Chandler",
    "Curtis", "Dixon", "Duncan", "Ellis", "Erickson", "Freeman", "Garcia",
    "Gibson", "Gordon", "Grant", "Hansen", "Henry", "Hodges", "Holmes",
    "Hopkins", "Hunter", "Johnston", "Lambert", "Larson", "Lloyd", "Lynch",
    "Malone", "McCall", "McRee", "Osborn",
};
static const char *const FARDATA C37_FIRST_NAMES[FIRST_POOL_N] = {
    "Aaron", "Adam", "Alan", "Albert", "Andrew", "Anthony", "Arthur",
    "Benny", "Billy", "Bob", "Bobby", "Bruce", "Calvin", "Carl", "Charles",
    "Chris", "Clyde", "Curtis", "Daniel", "Danny", "David", "Dennis", "Don",
    "Donald", "Earl", "Eddie", "Edward", "Edwin", "Elmer", "Ernie", "Eugene",
    "Floyd", "Frank", "Fred", "Gary", "George", "Glen", "Gordon", "Hank",
    "Harold", "Harry", "Herb", "Herman", "Dexter", "Hugh", "Irving",
    "Jack", "James", "Jerry", "Jesse", "Jim", "Jimmy", "Joe", "John",
    "Johnny", "Jose", "Leon", "Lester", "Lou", "Louis", "Luther", "Mark",
    "Marvin", "Norm",
};

/* team header slot lists of the ROLE column (create.py ROLE_LISTS): byte ranges of the
 * team image, each byte a slot index or 0xff */
typedef struct {
    const char *name;
    int lo, hi;
} RoleList;
static const RoleList ROLE_LISTS[5] = {
    { "ROT", 111, 115 }, { "PEN", 116, 120 }, { "START", 122, 157 },
    { "BENCH", 194, 221 }, { "RES", 222, 236 } };

#define CX(pos) (10 + CHAR_W * (pos))
static const ColDef COLS_TEAM[] = {
    { "TEAM", CX(0), 20, 0 }, { "LEAGUE", CX(30), 12, 0 } };
static const ColDef COLS_SLOT[] = {
    { "SLOT", CX(0), 4, 0 }, { "PLAYER", CX(5), 20, 0 }, { "POS", CX(26), 4, 0 },
    { "AGE", CX(31), 4, 1 }, { "ROLE", CX(36), 5, 0 } };
static const ColDef COLS_ONE[] = {
    { " ", CX(0), 42, 0 } };
static const ColDef COLS_NT[] = {
    { "FIELD", CX(0), 13, 0 }, { "VALUE", CX(14), 27, 0 } };

#define NCOLS(a) ((int)(sizeof(a) / sizeof((a)[0])))

int main(int argc, char **argv);
static void render(const State *st);

/* ---------------- helpers ---------------- */

/* create.py uses floor division for the title centring; this is exact for any width */
static int floor_div2(int a)
{
    if (a >= 0)
        return a / 2;
    return -((-a + 1) / 2);
}

/* path_join: a + DIR_SEP + b (no separator when a already ends in one) */
static void path_join(char *dst, const char *a, const char *b)
{
    size_t l = strlen(a);
    strcpy(dst, a);
    if (l > 0 && dst[l - 1] != '/' && dst[l - 1] != '\\')
        strcat(dst, DIR_SEP == '/' ? "/" : "\\");
    strcat(dst, b);
}

/* ---------------- text ---------------- */

/* glyph_of(font, ch): any byte outside 32..126 draws glyph 31 ('?') */
static const Glyph *glyph_of(const Font *ft, uint8_t ch)
{
    int k = (int)ch - 32;
    if (k < 0 || k > 94)
        k = '?' - 32;
    return &ft->g[k];
}

/* draw_text upper-cases a-z only; any byte outside 32..126 after upper()
 * draws glyph 31 ('?') */
static void draw_text(uint8_t *fb, const Font *ft, int x, int y,
                      const uint8_t *s, int color)
{
    int i;
    for (i = 0; s[i]; i++) {
        uint8_t ch = s[i];
        const Glyph *g;
        int r, c;
        if (ch >= 'a' && ch <= 'z')
            ch = (uint8_t)(ch - 32);
        g = glyph_of(ft, ch);
        for (r = 0; r < g->rows; r++) {
            int py = y + r;
            const uint8_t *row = ft->bytes + g->off + r * g->bpr;
            int base;
            if (py < 0 || py >= FB_H)
                continue;
            base = py * FB_W;
            for (c = 0; c < g->bits; c++) {
                if (row[c / 8] & (0x80u >> (c % 8))) {
                    int px = x + c;
                    if (0 <= px && px < FB_W)
                        fb[base + px] = (uint8_t)color;
                }
            }
        }
        x += g->adv;
    }
}

static int text_width(const Font *ft, const uint8_t *s)
{
    int w = 0, i;
    for (i = 0; s[i]; i++) {
        uint8_t ch = s[i];
        if (ch >= 'a' && ch <= 'z')
            ch = (uint8_t)(ch - 32);
        w += glyph_of(ft, ch)->adv;
    }
    return w;
}

/* char-string wrappers over the byte versions */
static void dtext(const Font *ft, int x, int y, const char *s, int color)
{
    draw_text(g_fb, ft, x, y, (const uint8_t *)s, color);
}

static int twidth(const Font *ft, const char *s)
{
    return text_width(ft, (const uint8_t *)s);
}

static void fill_fb(int color)
{
    memset(g_fb, color, (size_t)FB_SIZE);
}

/* clamped rect (Python's rect clips to the framebuffer) */
static void rect_fb(int x0, int y0, int x1, int y1, int color)
{
    int y, x;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > FB_W - 1) x1 = FB_W - 1;
    if (y1 > FB_H - 1) y1 = FB_H - 1;
    for (y = y0; y <= y1; y++) {
        uint8_t *row = g_fb + y * FB_W;
        for (x = x0; x <= x1; x++)
            row[x] = (uint8_t)color;
    }
}

/* ---------------- strings / names ---------------- */

/* ASCII upper case of one byte (a-z only, like DOS) */
static uint8_t ascii_up(uint8_t c)
{
    return (uint8_t)((c >= 'a' && c <= 'z') ? c - 32 : c);
}

/* NUL-or-space terminated field, trailing spaces stripped */
static void field_of(const uint8_t *b, int n, char *dst)
{
    int i, end = 0;
    for (i = 0; i < n && b[i]; i++) {
        dst[i] = (char)b[i];
        if (b[i] != ' ')
            end = i + 1;
    }
    dst[end] = 0;
}

/* name_display: V20 name bytes 0..19 (last 12, first 8), 'LAST, F' style,
 * cut to cap chars; empty first part or no room for one first-name char: just
 * the last name (never a dangling comma) */
static void name_display(const uint8_t *name20, int cap, char *dst)
{
    char last[13], first[9];
    int ll, fl;
    field_of(name20, 12, last);
    field_of(name20 + 12, 8, first);
    ll = (int)strlen(last);
    fl = (int)strlen(first);
    if (ll > cap)
        ll = cap;
    if (fl > 0 && ll + 3 <= cap) {
        int i, j = 0;
        for (i = 0; i < ll; i++)
            dst[j++] = last[i];
        dst[j++] = ',';
        dst[j++] = ' ';
        for (i = 0; i < fl && j < cap; i++)
            dst[j++] = first[i];
        dst[j] = 0;
    } else {
        memcpy(dst, last, (size_t)ll);
        dst[ll] = 0;
    }
}

/* n bytes into a cell (SLEN - 1 max); NUL shows as '?', the glyph of any byte
 * outside 32..126 */
static void put_cell(char *dst, const uint8_t *s, int n)
{
    int i;
    if (n > SLEN - 1)
        n = SLEN - 1;
    for (i = 0; i < n; i++)
        dst[i] = s[i] ? (char)s[i] : '?';
    dst[n] = 0;
}

/* ---------------- league files ---------------- */

/* LEAGUE_DIR\<STEM>.V20 (STEM: n bytes, upper-cased) opened with mode: NULL when
 * the stem is not a 1..8 byte leaf (no NUL, slash, backslash or colon), the path is
 * too long or the file cannot be opened */
static FILE *v20_fopen(const uint8_t *s, int n, const char *mode)
{
    char path[300], leaf[16];
    int i;
    if (n < 1 || n > 8)
        return NULL;
    for (i = 0; i < n; i++) {
        if (s[i] == 0 || s[i] == '/' || s[i] == '\\' || s[i] == ':')
            return NULL;
        leaf[i] = (char)ascii_up(s[i]);
    }
    strcpy(leaf + n, ".V20");
    if (strlen(g_lgdir) + 2 + (size_t)n + 4 >= sizeof path)
        return NULL;
    path_join(path, g_lgdir, leaf);
    return fopen(path, mode);
}

/* LEAGUE_DIR\<STEM>.V20 (upper-cased stem) into dst: 1 when it fits, else 0.
 * The writing twin of v20_fopen (a path v20_fopen would open). */
static int v20_stem_path(const uint8_t *s, int n, char *dst, size_t cap)
{
    char leaf[16];
    int i;
    (void)cap;
    if (n < 1 || n > 8)
        return 0;
    for (i = 0; i < n; i++) {
        if (s[i] == 0 || s[i] == '/' || s[i] == '\\' || s[i] == ':')
            return 0;
        leaf[i] = (char)ascii_up(s[i]);
    }
    strcpy(leaf + n, ".V20");
    path_join(dst, g_lgdir, leaf);
    return 1;
}

/* team_name: V20 header name (bytes 0..13, NUL ended, trailing spaces cut) of the
 * team file for the stem s (n bytes); "" when there is no file or the name blank */
static void team_name(const uint8_t *s, int n, char *dst)
{
    uint8_t raw[14];
    FILE *f;
    dst[0] = 0;
    f = v20_fopen(s, n, "rb");
    if (!f)
        return;
    memset(raw, 0, sizeof raw);
    (void)fread(raw, 1, sizeof raw, f);
    fclose(f);
    field_of(raw, 14, dst);
}

/* team column of a team token: the V20 header name, else the token upper-cased */
static void team_disp(const uint8_t *s, int n, char *dst)
{
    int i;
    team_name(s, n, dst);
    if (dst[0])
        return;
    put_cell(dst, s, n);
    for (i = 0; dst[i]; i++)
        dst[i] = (char)ascii_up((uint8_t)dst[i]);
}

/* upper-cased copy of a file name (8.3 listing) */
static void upname(char *dst, const char *src)
{
    int i;
    for (i = 0; src[i] && i < 15; i++) {
        char c = src[i];
        dst[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }
    dst[i] = 0;
}

static int cmpname(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/* --- *.MAJ listing: upper-cased 8.3 names, sorted (matches Python sorted() on
 *     these names); copied from histwr.c --- */
#ifdef __WATCOMC__

static int scan_dir(const char *dir, const char *ext, char names[][16])
{
    static char pat[280];
    struct find_t ft;
    int dir_len = (int)strlen(dir);
    int n = 0;
    if (dir_len + 6 + strlen(ext) >= (int)sizeof pat)
        return 0;
    memcpy(pat, dir, (size_t)dir_len);
    if (dir_len > 0 && pat[dir_len - 1] != '\\' && pat[dir_len - 1] != '/')
        pat[dir_len++] = '\\';
    pat[dir_len++] = '*';
    strcpy(pat + dir_len, ext);
    if (_dos_findfirst(pat, _A_NORMAL, &ft) != 0)
        return 0;
    do {
        if (n >= MAXV)
            break;
        upname(names[n], ft.name);
        n++;
    } while (_dos_findnext(&ft) == 0);
    qsort(names, (size_t)n, 16, cmpname);
    return n;
}

#else

static int scan_dir(const char *dir, const char *ext, char names[][16])
{
    DIR *dirp = opendir(dir);
    struct dirent *de;
    size_t el = strlen(ext);
    int n = 0;
    if (!dirp)
        return 0;
    while ((de = readdir(dirp)) != NULL) {
        size_t l = strlen(de->d_name);
        if (l > el && strcmp(de->d_name + (l - el), ext) == 0) {
            if (n >= MAXV)
                break;
            upname(names[n], de->d_name);
            n++;
        }
    }
    closedir(dirp);
    qsort(names, (size_t)n, 16, cmpname);
    return n;
}

#endif

/* 1 when the stem names a team file (v20_fopen opens it) */
static int team_file(const uint8_t *s, int n)
{
    FILE *f = v20_fopen(s, n, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* TEAMID.DAT of league (any case in the listing, C12.3) into tab when it is exactly 256 B:
 * 1 when loaded, else 0 */
static int load_table(const char *league, uint8_t *tab)
{
    static char names[MAXV][16];
    char path[300];
    FILE *f;
    int n, i, ok = 0;
    n = scan_dir(league, ".DAT", names);
    for (i = 0; i < n; i++)
        if (strcmp(names[i], "TEAMID.DAT") == 0)
            break;
    if (i == n)
        return 0;
    path_join(path, league, names[i]);
    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0L, SEEK_END) == 0 && ftell(f) == TI_TABLE_SIZE
        && fseek(f, 0L, SEEK_SET) == 0
        && fread(tab, 1, TI_TABLE_SIZE, f) == TI_TABLE_SIZE)
        ok = 1;
    fclose(f);
    return ok;
}

/* teams(league_dir): the first sorted *.MAJ, read whole (MAJ_SIZE B at most); a file shorter
 * than MAJ_MIN_LEN has no teams. The ids are the stable ids of teamids.teams with the
 * league's TEAMID.DAT (C12.3; none: the engine ids), listed by id ascending. A stem is cut
 * at its first NUL; an empty stem or one without a team file is skipped. */
static void load_teams(const char *league)
{
    static char names[MAXV][16];
    static uint8_t tab[TI_TABLE_SIZE];
    TiTeam t[TI_MAX_TEAMS];
    char path[300];
    FILE *f;
    long got;
    int n, i, nt, len, have_tab;
    g_nteams = 0;
    n = scan_dir(league, ".MAJ", names);
    if (n < 1)
        return;
    path_join(path, league, names[0]);
    f = fopen(path, "rb");
    if (!f)
        return;
    got = (long)fread(g_maj, 1, MAJ_SIZE, f);
    fclose(f);
    g_majlen = got;
    if (got < (long)MAJ_MIN_LEN)
        return;
    have_tab = load_table(league, tab);
    nt = ti_teams(g_maj, got, have_tab ? tab : NULL, t);
    for (i = 0; i < nt && g_nteams < 32; i++) {
        len = 0;
        while (len < 8 && t[i].stem[len])
            len++;
        if (len == 0 || !team_file(t[i].stem, len))
            continue;
        g_teams[g_nteams].lg = t[i].id;
        memcpy(g_teams[g_nteams].stem, t[i].stem, (size_t)len);
        g_teams[g_nteams].stem[len] = 0;
        team_disp(t[i].stem, len, g_teams[g_nteams].disp);
        g_nteams++;
    }
}

/* the team image: header plus 80 records, zero padded when the file is shorter or
 * missing */
static void read_image_to(int team, uint8_t *dst)
{
    FILE *f;
    const char *stem = g_teams[team].stem;
    memset(dst, 0, IMAGE_LEN);
    f = v20_fopen((const uint8_t *)stem, (int)strlen(stem), "rb");
    if (!f)
        return;
    (void)fread(dst, 1, IMAGE_LEN, f);
    fclose(f);
}

static void read_image(int team)
{
    read_image_to(team, g_image);
}

/* ---------------- faces and portraits ---------------- */

/* load_faces(anms_dir): PORTRAIT.ANM first u16 c and FACEGRP.DAT of length L, with
 * 30 <= L <= 981 and min(L, c) >= 30: n = min(L, c), group = first n bytes & 1;
 * otherwise the default 30 faces with the stock groups */
static void load_faces(const char *anms)
{
    char path[300];
    FILE *f;
    uint8_t head[2];
    uint8_t data[FACE_READ_MAX];
    size_t length, c, n, i;
    g_face_n = FACE_DEFAULT_N;
    g_face_c = 0;
    memcpy(g_face_grp, STOCK_GRP, sizeof STOCK_GRP);
    path_join(path, anms, "PORTRAIT.ANM");
    f = fopen(path, "rb");
    if (!f)
        return;
    if (fread(head, 1, 2, f) != 2) {
        fclose(f);
        return;
    }
    fclose(f);
    c = (size_t)head[0] | ((size_t)head[1] << 8);
    g_face_c = c > FACE_TABLE_MAX ? FACE_TABLE_MAX : (int)c;
    path_join(path, anms, "FACEGRP.DAT");
    f = fopen(path, "rb");
    if (!f)
        return;
    length = fread(data, 1, FACE_READ_MAX, f);
    fclose(f);
    if (length < FACE_DEFAULT_N || length > FACE_TABLE_MAX)
        return;
    n = length < c ? length : c;
    if (n < FACE_DEFAULT_N)
        return;
    g_face_n = (int)n;
    for (i = 0; i < n; i++)
        g_face_grp[i] = (uint8_t)(data[i] & 1);
}

/* C14.1 FACE list (create.py face_walk_len, face_pos, face_at, face_text): generic ids
 * 0..g_face_n-1, then custom ids 400..c-1 when c > 400 */
static int face_walk_len(void)
{
    return g_face_c > FACE_CUSTOM_BASE ? g_face_n + g_face_c - FACE_CUSTOM_BASE : g_face_n;
}

static int face_pos(int face)
{
    return face < g_face_n ? face : g_face_n + face - FACE_CUSTOM_BASE;
}

static int face_at(int pos)
{
    return pos < g_face_n ? pos : FACE_CUSTOM_BASE + pos - g_face_n;
}

/* the FACE step: d (-10, -1, 1 or 10) on the list, wrapping modulo its length */
static int face_step(int face, int d)
{
    int size = face_walk_len();
    return face_at((face_pos(face) + d + size) % size);
}

static void face_text(int face, char *dst)
{
    if (face < g_face_n)
        sprintf(dst, "%d OF %d", face + 1, g_face_n);
    else
        sprintf(dst, "CUSTOM %d", face - FACE_CUSTOM_BASE + 1);
}

/* portrait(anms_dir, k) into g_px: 1 when frame k is usable (stored, 48 x 56, fits
 * the file), else 0. Frames before k are skipped by their 12 byte headers. */
static int portrait_load(int k)
{
    char path[300];
    FILE *f;
    uint8_t hdr[12];
    unsigned long p = 2, size;
    int i, count;
    path_join(path, g_anms, "PORTRAIT.ANM");
    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0L, SEEK_END) != 0 || ftell(f) < 0) {
        fclose(f);
        return 0;
    }
    size = (unsigned long)ftell(f);
    if (fseek(f, 0L, SEEK_SET) != 0 || fread(hdr, 1, 2, f) != 2) {
        fclose(f);
        return 0;
    }
    count = hdr[0] | (hdr[1] << 8);
    if (k >= count) {
        fclose(f);
        return 0;
    }
    for (i = 0; i <= k; i++) {
        unsigned long w, h, clen, fr;
        if (fseek(f, (long)p, SEEK_SET) != 0 || fread(hdr, 1, 12, f) != 12) {
            fclose(f);
            return 0;
        }
        h = (unsigned long)(hdr[2] | (hdr[3] << 8));
        w = (unsigned long)(hdr[4] | (hdr[5] << 8));
        clen = (unsigned long)(hdr[10] | (hdr[11] << 8));
        if (i < k) {
            fr = clen == 0 ? h * w : clen;
            if (fr > size) {
                fclose(f);
                return 0;
            }
            p += 12 + fr;
            continue;
        }
        if (clen != 0 || w != PORTRAIT_W || h != PORTRAIT_H
                || p + 12 + h * w > size) {
            fclose(f);
            return 0;
        }
        if (fseek(f, (long)(p + 12), SEEK_SET) != 0
                || fread(g_px, 1, (size_t)(h * w), f) != (size_t)(h * w)) {
            fclose(f);
            return 0;
        }
        fclose(f);
        return 1;
    }
    fclose(f);
    return 0;
}

/* ---------------- record build and save ---------------- */

/* record r of the image (roster half for r < 40, season half for r >= 40) */
static uint8_t *recp(int r)
{
    return &g_image[HEADER_LEN + RECORD_LEN * r];
}

/* year_byte: byte 21 of the first named record among records 0..79, else 123 */
static uint8_t year_of_image(void)
{
    int r;
    for (r = 0; r < 2 * ROSTER_SLOTS; r++) {
        const uint8_t *rec = recp(r);
        if (rec[0])
            return rec[21];
    }
    return DEFAULT_YEAR_BYTE;
}

static void set_lo(uint8_t *b, int off, int v)
{
    b[off] = (uint8_t)((b[off] & 0xf0) | (v & 0x0f));
}

static void set_hi(uint8_t *b, int off, int v)
{
    b[off] = (uint8_t)((b[off] & 0x0f) | ((v & 0x0f) << 4));
}

/* slot_role: role of roster slot s in the team header, or "" (create.py slot_role) */
static const char *slot_role(const uint8_t *img, int s)
{
    int i, o;
    for (i = 0; i < NCOLS(ROLE_LISTS); i++)
        for (o = ROLE_LISTS[i].lo; o <= ROLE_LISTS[i].hi; o++)
            if (img[o] == s)
                return ROLE_LISTS[i].name;
    return "";
}

/* build_record: the 143 byte roster record of the new player (create.py
 * build_record with the rookies.RookieGen draws replaced by the form values) */
static void build_record(const Form *f, int pitcher, uint8_t year, uint8_t *rec)
{
    int face = f->face, hands = f->hands, bats_code, left, right;
    char bats = HANDS_BATS[hands], throws = HANDS_THROWS[hands];
    size_t ll = strlen(f->last), fl = strlen(f->first);
    memset(rec, 0, RECORD_LEN);
    memcpy(rec + 0, f->last, ll);
    memcpy(rec + 12, f->first, fl);
    rec[20] = (uint8_t)f->age;
    rec[21] = year;
    bats_code = bats == 'R' ? 1 : (bats == 'S' ? 2 : 0);
    rec[29] = (uint8_t)((throws == 'R' ? 8 : 0) | (bats_code << 1)
                        | (face < FACE_CUSTOM_BASE ? (g_face_grp[face] & 1) : 0));
    if (pitcher) {
        rec[31] = 0;
    } else {
        rec[31] = (uint8_t)((f->pos2 << 4) | (f->pos & 15));    /* C21: chosen pos2 */
    }
    rec[27] = (uint8_t)(face & 0xff);
    rec[28] = (uint8_t)((face >> 8) & 0xff);
    rec[30] = 0x02;                             /* exper 0, consist 2 */
    /* stat constants (rookies.RookieGen._write_stat_constants) */
    if (pitcher) {
        rec[101] = 200;
        rec[102] = 0;
        rec[135] |= 0x04;
        rec[136] = 0x77;
        rec[137] = 0x77;
        rec[138] = 0x77;
        rec[139] = 0x77;
        rec[140] = 7;
        rec[74] = 0x11;
        rec[75] |= 0x01;
        rec[29] |= 0x70;
        rec[94] = 0x77;
    } else {
        rec[75] |= 0x70;
        rec[76] = 0x78;
        rec[134] = 0x31;
        rec[135] |= 0x10;
        bats_code = (rec[29] >> 1) & 3;
        if (bats_code == 2) {
            left = 20;
            right = 20;
        } else if (bats_code == 0) {
            left = 34;
            right = 6;
        } else {
            left = 4;
            right = 36;
        }
        rec[37] = (uint8_t)(left & 0xff);
        rec[38] = (uint8_t)((left >> 8) & 0xff);
        rec[39] = (uint8_t)(right & 0xff);
        rec[40] = (uint8_t)((right >> 8) & 0xff);
    }
    /* ratings: batter power 74 lo, bunt 74 hi, hit_run 75 lo, speed 29 hi, range 94
     * hi, arm 94 lo; pitcher control 134 lo, velocity 134 hi, endurance 135 hi */
    if (pitcher) {
        set_lo(rec, 134, f->r[0]);
        set_hi(rec, 134, f->r[1]);
        set_hi(rec, 135, f->r[2]);
    } else {
        set_lo(rec, 74, f->r[0]);
        set_hi(rec, 74, f->r[1]);
        set_lo(rec, 75, f->r[2]);
        set_hi(rec, 29, f->r[3]);
        set_hi(rec, 94, f->r[4]);
        set_lo(rec, 94, f->r[5]);
    }
    sl_fill(rec);                               /* the stat line the ratings imply */
    {                                           /* C21: the game salary of that record */
        long sal = sl_salary(rec);
        rec[25] = (uint8_t)(sal & 0xff);
        rec[26] = (uint8_t)((sal >> 8) & 0xff);
    }
}

/* save: the roster record of the slot and its season half go into the team V20 in
 * place, and into the image; write errors are ignored */
static void save_form(const State *st)
{
    uint8_t rec[RECORD_LEN], srec[RECORD_LEN];
    int slot = st->slot, pitcher = slot < PITCHER_SLOTS, i;
    long off_r = HEADER_LEN + RECORD_LEN * slot;
    long off_s = HEADER_LEN + RECORD_LEN * (slot + ROSTER_SLOTS);
    const char *stem = g_teams[st->team].stem;
    FILE *f;
    build_record(&st->form, pitcher, year_of_image(), rec);
    memcpy(srec, rec, RECORD_LEN);
    for (i = 0; i < (int)sizeof SL_SEASON_OFFS; i++)
        srec[SL_SEASON_OFFS[i]] = 0;
    f = v20_fopen((const uint8_t *)stem, (int)strlen(stem), "r+b");
    if (f) {
        (void)fseek(f, off_r, SEEK_SET);
        (void)fwrite(rec, 1, RECORD_LEN, f);
        (void)fseek(f, off_s, SEEK_SET);
        (void)fwrite(srec, 1, RECORD_LEN, f);
        fclose(f);
    }
    memcpy(recp(slot), rec, RECORD_LEN);
    memcpy(recp(slot + ROSTER_SLOTS), srec, RECORD_LEN);
}

/* CONTROL[1] = CONTROL[0] in place, when the file has at least 2 bytes */
static void control_return(void)
{
    FILE *f = fopen("CONTROL", "r+b");
    uint8_t d[2];
    if (!f)
        return;
    if (fread(d, 1, 2, f) == 2) {
        (void)fseek(f, 1L, SEEK_SET);
        (void)fputc(d[0], f);
    }
    fclose(f);
}

/* ---------------- C69: release a player to the free-agent pool ---------------- */

/* The league's POOLn file: LEAGUE_DIR\POOLn.V20 (the file opened when it
 * exists; if not, the path a created file would get) */
static void pool_path(int n, char *dst, size_t cap)
{
    char leaf[16];
    (void)cap;
    sprintf(leaf, "POOL%d.V20", n);
    path_join(dst, g_lgdir, leaf);
}

/* exactly V20_SIZE when the file exists and is a full image, else -1 when it
 * exists with another size, else 0 when it is missing */
static int pool_size_class(const char *path)
{
    FILE *f = fopen(path, "rb");
    long sz;
    if (!f)
        return 0;
    if (fseek(f, 0L, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    sz = ftell(f);
    fclose(f);
    if (sz == V20_SIZE)
        return 1;
    return -1;
}

static void put_file(const char *path, const uint8_t *img, int len)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    (void)fwrite(img, 1, (size_t)len, f);
    fclose(f);
}

/* C69 release of roster slot st->slot (create.py release_slot): returns 0
 * released (*pn = the POOLn used, the pool file then the team file written
 * whole), 1 when every pool is full, 2 when the team header has no same-type
 * reserve for the slot's staff or lineup places. Nothing is written on 1 or 2.
 * Write errors are ignored like save_form. msg codes: 3 = POOL FULL,
 * 4 = NO RESERVE, 5 = RELEASED TO POOLn (st->msgn = n). */
static int do_release(State *st, int *pn)
{
    int s = st->slot;
    int pitch = s < PITCHER_SLOTS;
    int lo = pitch ? 0 : PITCHER_SLOTS;
    int hi = pitch ? PITCHER_SLOTS : ROSTER_SLOTS;
    int n, ps, o, found = 0;
    uint8_t tmphdr[V20_SIZE];
    uint8_t chg[40];
    uint8_t pair[2 * V20_REC];
    const char *stem = g_teams[st->team].stem;
    FILE *f;

    for (n = 1; n <= 4 && !found; n++) {
        char pp[300];
        int cls;
        pool_path(n, pp, sizeof pp);
        cls = pool_size_class(pp);
        if (cls < 0)
            continue;
        if (cls == 1) {
            f = fopen(pp, "rb");
            if (!f || fread(g_poolimg, 1, V20_SIZE, f) != V20_SIZE) {
                if (f)
                    fclose(f);
                continue;       /* unreadable file: not a candidate */
            }
            fclose(f);
        } else {
            /* missing: the blank pool built from the team image */
            memset(g_poolimg, 0, V20_SIZE);
            memcpy(g_poolimg, "FREE AGENTS", 11);
            memcpy(g_poolimg + 14, g_image + 14, 2);
        }
        for (ps = lo; ps < hi; ps++)
            if (g_poolimg[V20_HDR + V20_REC * ps] == 0) {
                found = 1;
                break;
            }
    }
    if (!found) {
        st->msg = 3;                            /* POOL FULL */
        return 1;
    }
    n--;
    /* the player's record pair, copied from the untouched team image: the
     * roster record s and its season half, record s + 40 */
    memcpy(pair, g_image + V20_HDR + V20_REC * s, V20_REC);
    memcpy(pair + V20_REC, g_image + V20_HDR + V20_REC * (s + 40), V20_REC);
    /* team header: vacate, then the managed repair with this slot changed */
    memcpy(tmphdr, g_image, V20_SIZE);
    memset(tmphdr + V20_HDR + V20_REC * s, 0, V20_REC);
    memset(tmphdr + V20_HDR + V20_REC * (s + 40), 0, V20_REC);
    memset(chg, 0, sizeof chg);
    chg[s] = 1;
    repair(tmphdr, chg);
    for (o = H_STAFF; o < H_STAFF + 10; o++)
        if (tmphdr[o] == s)
            break;
    if (o >= H_STAFF + 10)
        for (o = H_LINEUP; o < H_LINEUP + 36; o++)
            if (tmphdr[o] == s)
                break;
    if (o < H_LINEUP + 36) {                    /* still in staff or lineups */
        st->msg = 4;                            /* NO RESERVE */
        return 2;
    }
    for (o = H_BENCH; o < H_BENCH + 43; o++)
        if (tmphdr[o] == (uint8_t)s)
            tmphdr[o] = 0xff;
    /* the new team image: the released header state */
    memcpy(g_image, tmphdr, V20_SIZE);
    /* the pool: the pair into ps (roster record s, season record s + 40),
     * pool years 0 (both halves) */
    memcpy(g_poolimg + V20_HDR + V20_REC * ps, pair, V20_REC);
    memcpy(g_poolimg + V20_HDR + V20_REC * (ps + 40), pair + V20_REC, V20_REC);
    g_poolimg[V20_HDR + V20_REC * ps + R_PYEAR] = 0;
    g_poolimg[V20_HDR + V20_REC * (ps + 40) + R_PYEAR] = 0;
    /* write the pool file whole, then the team file whole; errors ignored */
    {
        char pp[300];
        pool_path(n, pp, sizeof pp);
        put_file(pp, g_poolimg, V20_SIZE);
    }
    {
        char tpath[300];
        if (v20_stem_path((const uint8_t *)stem, (int)strlen(stem),
                          tpath, sizeof tpath))
            put_file(tpath, g_image, V20_SIZE);
    }
    st->msg = 5;
    st->msgn = (int16_t)n;
    *pn = n;
    return 0;
}

/* ---------------- C76: trade ---------------- */

/* the file written whole: 1 when it opened, every byte was written and it closed */
static int write_file_ok(const char *path, const uint8_t *img, int len)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f)
        return 0;
    ok = fwrite(img, 1, (size_t)len, f) == (size_t)len;
    if (fclose(f) != 0)
        ok = 0;
    return ok;
}

/* the accepted trade of st->give (team A, g_image) for st->get (team B, g_bimg)
 * (create.py trade_players): the record pairs swap (each takes the other's slot), the
 * managed repair on both headers, then B's V20, A's V20 (whole files) and, when both
 * wrote, the TRADES.TXT line. g_image and g_bimg take the new images. 1 when every write
 * worked, else 0. */
static int do_trade(State *st)
{
    int give = st->give, get = st->get;
    int ok = 1, i;
    uint8_t px[2 * V20_REC], py[2 * V20_REC];
    uint8_t chg[40];
    char nx[24], ny[24], sa[9], sb[9], line[128], path[300];
    uint8_t hd[6];
    unsigned long season = 1;
    FILE *f;

    memcpy(px, RIMG(g_image, give), V20_REC);
    memcpy(px + V20_REC, RIMG(g_image, give + 40), V20_REC);
    memcpy(py, RIMG(g_bimg, get), V20_REC);
    memcpy(py + V20_REC, RIMG(g_bimg, get + 40), V20_REC);
    tr_pname(px, nx);
    tr_pname(py, ny);
    for (i = 0; g_teams[st->team].stem[i]; i++)
        sa[i] = (char)ascii_up((uint8_t)g_teams[st->team].stem[i]);
    sa[i] = 0;
    for (i = 0; g_teams[st->bteam].stem[i]; i++)
        sb[i] = (char)ascii_up((uint8_t)g_teams[st->bteam].stem[i]);
    sb[i] = 0;
    /* vacate both slots, then each takes the other's pair */
    memset(RIMG(g_image, give), 0, V20_REC);
    memset(RIMG(g_image, give + 40), 0, V20_REC);
    memset(RIMG(g_bimg, get), 0, V20_REC);
    memset(RIMG(g_bimg, get + 40), 0, V20_REC);
    memcpy(RIMG(g_image, give), py, V20_REC);
    memcpy(RIMG(g_image, give + 40), py + V20_REC, V20_REC);
    memcpy(RIMG(g_bimg, get), px, V20_REC);
    memcpy(RIMG(g_bimg, get + 40), px + V20_REC, V20_REC);
    memset(chg, 0, sizeof chg);
    chg[give] = 1;
    repair(g_image, chg);
    memset(chg, 0, sizeof chg);
    chg[get] = 1;
    repair(g_bimg, chg);
    /* B's file, then A's, whole; either failing leaves the TRADES.TXT line out */
    if (!v20_stem_path((const uint8_t *)g_teams[st->bteam].stem,
                       (int)strlen(g_teams[st->bteam].stem), path, sizeof path)
        || !write_file_ok(path, g_bimg, V20_SIZE))
        ok = 0;
    if (!v20_stem_path((const uint8_t *)g_teams[st->team].stem,
                       (int)strlen(g_teams[st->team].stem), path, sizeof path)
        || !write_file_ok(path, g_image, V20_SIZE))
        ok = 0;
    if (!ok)
        return 0;
    /* season = HISTORY.DAT seasons recorded (u16 at byte 4) + 1; 1 without a readable file */
    memset(hd, 0, sizeof hd);
    path_join(path, g_lgdir, "HISTORY.DAT");
    f = fopen(path, "rb");
    if (f) {
        (void)fread(hd, 1, sizeof hd, f);
        fclose(f);
        season = ((unsigned long)hd[4] | ((unsigned long)hd[5] << 8)) + 1UL;
    }
    sprintf(line, "TRADE %lu %s %s %s %s\r\n", season, sa, nx, sb, ny);
    path_join(path, g_lgdir, "TRADES.TXT");
    f = fopen(path, "ab");
    if (!f)
        return 0;
    if (fwrite(line, 1, strlen(line), f) != strlen(line))
        ok = 0;
    if (fclose(f) != 0)
        ok = 0;
    return ok;
}

/* ---------------- state machine ---------------- */

/* blank_form: no names, position 1, pos2 = POS2_OF[1], age 22, every rating 6, hands 0,
 * face 0 */
static void blank_form(Form *f)
{
    int i;
    memset(f, 0, sizeof *f);
    f->pos = 1;
    f->pos2 = (int16_t)POS2_OF[1];
    f->age = DEFAULT_AGE;
    for (i = 0; i < 6; i++)
        f->r[i] = DEFAULT_RATING;
}

/* default_form(image, slot, n): batter position from the named occupant (1..9, else
 * 1), pitcher position 0 with ratings 6, 6, 5; face 30 when there are more than 30
 * faces, else 0 */
static void default_form(Form *f, int slot)
{
    const uint8_t *rec = recp(slot);
    blank_form(f);
    if (slot < PITCHER_SLOTS) {
        f->pos = 0;
        f->r[2] = 5;
    } else if (rec[0] && (rec[31] & 15) >= 1 && (rec[31] & 15) <= 9) {
        f->pos = rec[31] & 15;
    }
    f->pos2 = (int16_t)POS2_OF[f->pos];         /* C21: POS2_OF of the form position */
    f->face = (int16_t)(g_face_n > FACE_DEFAULT_N ? FACE_DEFAULT_N : 0);
}

/* C44 copy_form: the form of a copy of the slot's record (create.py copy_form).
 * Names: record bytes 0..11 and 12..19 up to the first NUL, chars kept only when
 * in NAME_CHARS, cut to LAST_MAX / FIRST_MAX. Position: pitchers 0 with
 * POS2_OF[0]; a batter takes pos1 (1..9, else 1) and pos2 the hi nibble (1..15,
 * else POS2_OF[pos]). Hands from byte 29 (bats nibble 3 counts as R, bit 3
 * throws). Age clamped 18..45. Ratings: each nibble of the slot kind's order,
 * 0 -> 1, over the cap -> the cap. Face: the u16 when it is in the FACE list,
 * else default_form's face. */
static void copy_form(Form *f, int slot)
{
    const uint8_t *rec = recp(slot);
    int i, hands_code, bats_nib, nib, cap;
    int n = g_face_n, list_len = face_walk_len();
    int face = rec[27] | (rec[28] << 8);
    int in_list, nord = 3, offs[6], shifts[6];
    memset(f, 0, sizeof *f);
    for (i = 0; i < 12; i++) {
        char ch = (char)rec[i];
        if (rec[i] == 0)
            break;
        if (i < 12 && (ch == ' ' || ch == '.' || ch == '\'' || ch == '-'
                       || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) {
            if (strlen(f->last) < LAST_MAX)
                f->last[strlen(f->last)] = ch;
        }
    }
    for (i = 0; i < 8; i++) {
        char ch = (char)rec[12 + i];
        if (rec[12 + i] == 0)
            break;
        if (ch == ' ' || ch == '.' || ch == '\'' || ch == '-'
                || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
            if (strlen(f->first) < FIRST_MAX)
                f->first[strlen(f->first)] = ch;
        }
    }
    if (slot < PITCHER_SLOTS) {
        f->pos = 0;
        f->pos2 = (int16_t)POS2_OF[0];
        offs[0] = 134; shifts[0] = 0;          /* control */
        offs[1] = 134; shifts[1] = 4;          /* velocity */
        offs[2] = 135; shifts[2] = 4;          /* endurance */
    } else {
        int pos1 = rec[31] & 15, pos2hi = rec[31] >> 4;
        f->pos = (int16_t)(pos1 >= 1 && pos1 <= 9 ? pos1 : 1);
        f->pos2 = (int16_t)(pos2hi >= 1 && pos2hi <= 15 ? pos2hi
                            : POS2_OF[f->pos]);
        offs[0] = 74; shifts[0] = 0;           /* power */
        offs[1] = 74; shifts[1] = 4;           /* bunt */
        offs[2] = 75; shifts[2] = 0;           /* hit and run */
        offs[3] = 29; shifts[3] = 4;           /* speed */
        offs[4] = 94; shifts[4] = 4;           /* range */
        offs[5] = 94; shifts[5] = 0;           /* arm */
        nord = 6;
    }
    for (i = 0; i < nord; i++) {
        nib = (rec[offs[i]] >> shifts[i]) & 15;
        cap = (slot < PITCHER_SLOTS && i == 2) ? PIT_ENDURANCE_CAP : RATING_CAP;
        f->r[i] = (int16_t)(nib == 0 ? 1 : (nib > cap ? cap : nib));
    }
    /* HANDS (create.py): (bats, throws) -> index:
     * R R 0, L L 1, S R 2, R L 3, L R 4, S L 5; bats nibble 3 counts as R */
    hands_code = rec[29];
    bats_nib = (hands_code >> 1) & 3;
    {
        static const int8_t HIDX[4][2] = {
            { 1, 4 },           /* bats L: (L, L) 1, (L, R) 4 */
            { 0, 3 },           /* bats R: (R, R) 0, (R, L) 3 */
            { 2, 5 },           /* bats S: (S, R) 2, (S, L) 5 */
            { 0, 3 } };         /* nibble 3 folds to R */
        int throws_r = (hands_code & 8) != 0;
        if (bats_nib == 3)
            bats_nib = 1;
        f->hands = HIDX[bats_nib][throws_r];
    }
    f->age = (int16_t)(rec[20] < AGE_MIN ? AGE_MIN
                       : (rec[20] > AGE_MAX ? AGE_MAX : rec[20]));
    in_list = face < n || (face >= FACE_CUSTOM_BASE
                           && face < FACE_CUSTOM_BASE + list_len - n);
    if (!in_list)
        f->face = (int16_t)(n > FACE_DEFAULT_N ? FACE_DEFAULT_N : 0);
    else
        f->face = (int16_t)face;
}

static void make_slot_label(int s, char *dst)
{
    if (s < PITCHER_SLOTS)
        sprintf(dst, "P%d", s + 1);
    else
        sprintf(dst, "B%d", s - PITCHER_SLOTS + 1);
}

static int list_key(int cur, int32_t key, int n)
{
    if (n == 0)
        return 0;
    if (key == KEY_UP && cur > 0)
        return cur - 1;
    if (key == KEY_DOWN && cur < n - 1)
        return cur + 1;
    if (key == KEY_PGDN)
        return cur + ROWS_PER_PAGE < n - 1 ? cur + ROWS_PER_PAGE : n - 1;
    if (key == KEY_PGUP)
        return cur - ROWS_PER_PAGE > 0 ? cur - ROWS_PER_PAGE : 0;
    return cur;
}

static int edit_rows(int pitcher)
{
    return pitcher ? 10 : 14;
}

static int edit_field(int pitcher, int r)
{
    return pitcher ? PIT_FIELDS[r] : BAT_FIELDS[r];
}

static const char *edit_label(int pitcher, int r)
{
    return pitcher ? PIT_LABEL[r] : BAT_LABEL[r];
}

/* name row key: ASCII letter, space (not first), '.', apostrophe or '-' */
static int name_ok(const char *name, int mx, int32_t key)
{
    size_t len = strlen(name);
    if ((int)len >= mx || key <= 0 || key >= 128)
        return 0;
    if (key == ' ' && len == 0)
        return 0;
    return (key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') || key == ' '
           || key == '.' || key == '\'' || key == '-';
}

static void finish_save(State *st)
{
    save_form(st);
    st->screen = S_DONE;
    st->cursor = 0;
    g_saved = 1;
}

static void adjust(State *st, int fld, int d)
{
    Form *f = &st->form;
    int pitcher = st->slot < PITCHER_SLOTS;
    int i, cap, v;
    if (fld == FLD_POS) {
        if (!pitcher) {
            f->pos = (int16_t)((f->pos - 1 + d + 9) % 9 + 1);
            f->pos2 = (int16_t)POS2_OF[f->pos];             /* C21: reset on POSITION */
        }
    } else if (fld == FLD_POS2) {
        f->pos2 = (int16_t)((f->pos2 - 1 + d + 15) % 15 + 1);
    } else if (fld == FLD_HANDS) {
        f->hands = (int16_t)((f->hands + d + 6) % 6);
    } else if (fld == FLD_AGE) {
        v = f->age + d;
        f->age = (int16_t)(v < AGE_MIN ? AGE_MIN : (v > AGE_MAX ? AGE_MAX : v));
    } else if (fld == FLD_FACE) {
        f->face = (int16_t)face_step(f->face, d);
    } else if (fld >= FLD_R0 && fld <= FLD_R5) {
        i = fld - FLD_R0;
        cap = (pitcher && i == 2) ? PIT_ENDURANCE_CAP : RATING_CAP;
        v = f->r[i] + d;
        f->r[i] = (int16_t)(v < 1 ? 1 : (v > cap ? cap : v));
    }
}

/* ---------------- C72c: NEW TEAM (REPLACE A TEAM), create.py _nt_* ---------------- */

/* create.py header_stadium: V20 header bytes 19..26 of list team t, cut at the first NUL, into
 * dst (9 bytes). The header is read alone, so the team image g_image is not touched. "" when the
 * file is missing. */
static void nt_header_stadium(int t, char *dst)
{
    uint8_t raw[27];
    FILE *f;
    int j;
    const char *stem = g_teams[t].stem;
    memset(raw, 0, sizeof raw);
    f = v20_fopen((const uint8_t *)stem, (int)strlen(stem), "rb");
    if (f) {
        (void)fread(raw, 1, sizeof raw, f);
        fclose(f);
    }
    for (j = 0; j < 8 && raw[19 + j]; j++)
        dst[j] = (char)raw[19 + j];
    dst[j] = 0;
}

/* 1 when s is 1..8 chars of A-Z, a-z, 0-9 (create.py STADIUM_RE / STEM_CHARS) */
static int nt_stad_ok(const char *s)
{
    size_t n = strlen(s), j;
    if (n < 1 || n > 8)
        return 0;
    for (j = 0; j < n; j++) {
        char c = s[j];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return 0;
    }
    return 1;
}

/* create.py nt_stadiums: the distinct valid stadium stems of the teams in list order (exact case,
 * so "Grass" and "grass" are two entries), or "grass" alone when there are none */
static void nt_stadiums(State *st)
{
    char s[9];
    int t, k, n = 0;
    for (t = 0; t < g_nteams; t++) {
        nt_header_stadium(t, s);
        if (!nt_stad_ok(s))
            continue;
        for (k = 0; k < n; k++)
            if (strcmp(st->nt.stads[k], s) == 0)
                break;
        if (k == n) {
            strcpy(st->nt.stads[n], s);
            n++;
        }
    }
    if (n == 0) {
        strcpy(st->nt.stads[0], "grass");
        n = 1;
    }
    st->nt.nstads = (int16_t)n;
}

/* create.py nt_open: N on the team list opens the form for the highlighted team (the one that
 * will be replaced). The stadium is the team's own stem when the list has it, else index 0. */
static void nt_open(State *st)
{
    char own[9];
    int k;
    st->team = st->cursor;
    nt_stadiums(st);
    nt_header_stadium(st->team, own);
    st->nt.stad = 0;
    for (k = 0; k < st->nt.nstads; k++) {
        if (strcmp(st->nt.stads[k], own) == 0) {
            st->nt.stad = (int16_t)k;
            break;
        }
    }
    st->nt.name[0] = 0;
    st->nt.abbr[0] = 0;
    st->nt.main = NT_MAIN_DEF;
    st->nt.accent = NT_ACCENT_DEF;
    st->screen = S_NT;
    st->cursor = 0;
}

/* create.py _nt_type for one text field: BACKSPACE drops the last char; a letter (either case)
 * appends its upper case while the field has room. Only the NAME field also takes a space (not as
 * the first char) and '.'. Any other key leaves the text as it is. */
static void nt_type(char *text, int mx, int32_t key, int name_row)
{
    size_t len = strlen(text);
    char ch = 0;
    if (key == KEY_BACK) {
        if (len > 0)
            text[len - 1] = 0;
        return;
    }
    if ((int)len >= mx)
        return;
    if (key >= 'a' && key <= 'z')
        ch = (char)(key - 32);
    else if (key >= 'A' && key <= 'Z')
        ch = (char)key;
    else if (name_row && key == ' ' && len > 0)
        ch = ' ';
    else if (name_row && key == '.')
        ch = '.';
    if (ch) {
        text[len] = ch;
        text[len + 1] = 0;
    }
}

/* create.py ramp(index) written as the 24 decimals of create_team's MAIN / ACCENT argument: shade
 * k = 0..7, each channel min(63, v * (16 - 2k) // 8), light to dark, comma separated, no spaces */
static void nt_ramp_text(int index, char *dst)
{
    int k, c, v, n = 0;
    dst[0] = 0;
    for (k = 0; k < 8; k++) {
        for (c = 0; c < 3; c++) {
            v = NT_PALETTE[index].rgb[c] * (16 - 2 * k) / 8;
            if (v > 63)
                v = 63;
            if (n > 0)
                dst[n++] = ',';
            n += sprintf(dst + n, "%d", v);
        }
    }
}

/* 1 when the NUL ended strings a and b are equal, ASCII case ignored */
static int nt_same_stem(const char *a, const char *b)
{
    while (*a && *b) {
        if (ascii_up((uint8_t)*a) != ascii_up((uint8_t)*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* create.py _nt_target: the (L, slot) of list team t. It is the teamids walk of the league's first
 * MAJ (g_maj, the bytes load_teams read) and the entry whose stem equals the team's stem. 0 when
 * there is none. */
static int nt_target(int t, int *L, int *slot)
{
    TiTeam tm[TI_MAX_TEAMS];
    char s[9];
    int n, i, j;
    n = ti_maj_teams(g_maj, g_majlen, tm);
    for (i = 0; i < n; i++) {
        for (j = 0; j < 8 && tm[i].stem[j]; j++)
            s[j] = (char)tm[i].stem[j];
        s[j] = 0;
        if (nt_same_stem(s, g_teams[t].stem)) {
            *L = tm[i].L;
            *slot = tm[i].slot;
            return 1;
        }
    }
    return 0;
}

/* the NEW TEAM footer for a create_team status word, NULL for a word NT_REFUSAL does not list */
static const char *nt_refusal(const char *word)
{
    size_t i;
    for (i = 0; i < NCOLS(NT_REFUSAL); i++)
        if (strcmp(word, NT_REFUSAL[i].word) == 0)
            return NT_REFUSAL[i].text;
    return NULL;
}

/* A path that reaches the shell line below is pasted in unquoted, and neither /bin/sh (host build) nor
 * COMMAND.COM (DOS) has a quoting rule that is safe for every character. So only an allowlist passes:
 * letters, digits and _ - . / \\ : + , @. Anything else (space, quote, ; $ ` ( ) & | < > ^ % and so on,
 * or a control character) makes CREATE report CREATE FAILED before system() runs. */
static int nt_path_safe(const char *p)
{
    for (; *p; p++)
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
              strchr("_-./\\:+,@", *p) != NULL))
            return 0;
    return 1;
}

/* 1 when the string holds a control character (an argument line of the CTEAM.ARG file would split) */
static int nt_has_ctl(const char *p)
{
    for (; *p; p++)
        if ((unsigned char)*p < 32 || *p == 127)
            return 1;
    return 0;
}

/* create.py _nt_create (requirement 7). The name and abbr checks and the target lookup come first
 * and write nothing. Then the session seed takes one LCG step, LEAGUE\CTEAM.ARG gets the arguments
 * (LEAGUE SEED L SLOT NAME ABBR STADIUM MAIN ACCENT ANMS, one per line) and CTEAM runs as the shell
 * line CTEAM @LEAGUE\CTEAM.ARG > LEAGUE\CTEAM.OUT (C72d: the old one line form was over 200 bytes and
 * real DOS refuses a line over about 123). The first line of the OUT file is the answer: "ok STEM ID SLOT LEAGUE" or a status word. The file is removed on
 * every path, and so is the ARG file. A refusal keeps the form; ok reloads the team list and lands on the new team's slots. */
static void nt_create(State *st)
{
    NewTeam *nt = &st->nt;
    char outp[300], argp[300], line[160], mainr[NT_RAMP_CHARS], accr[NT_RAMP_CHARS], s[9];
    const char *p, *text;
    int L = 0, slot = 0, i, n, idx;
    FILE *f;

    i = 0;
    while (nt->name[i] == ' ')
        i++;
    if (nt->name[i] == 0) {
        strcpy(st->msgt, "TYPE A TEAM NAME");
        return;
    }
    if (strlen(nt->abbr) < 2) {
        strcpy(st->msgt, "ABBR NEEDS 2 OR 3 LETTERS");
        return;
    }
    if (!nt_target(st->team, &L, &slot)) {
        strcpy(st->msgt, "TEAM NOT FOUND");
        return;
    }
    if (!nt_path_safe(g_cteam) || !nt_path_safe(g_lgdir) || !nt_path_safe(g_anms)) {
        strcpy(st->msgt, "CREATE FAILED");
        return;
    }
    st->seed = (st->seed * 1103515245u + 12345u) % 0x80000000u;
    nt_ramp_text(nt->main, mainr);
    nt_ramp_text(nt->accent, accr);
    path_join(outp, g_lgdir, "CTEAM.OUT");
    path_join(argp, g_lgdir, "CTEAM.ARG");
    remove(outp);               /* a stale answer from an earlier run must not be read */
    remove(argp);
    /* C72d: real DOS fails system() above about 123 bytes and the nine arguments are over 200, so
     * CTEAM takes one argument, @ARGFILE, and the file holds the arguments one per line. A control
     * character in an argument would split it, so it is refused like an unsafe path. */
    sprintf(g_cmd, "%s @%s > %s", g_cteam, argp, outp);
    if (strlen(g_cmd) > NT_CMD_MAX || nt_has_ctl(nt->name) || nt_has_ctl(nt->abbr) ||
        nt_has_ctl(nt->stads[nt->stad])) {
        strcpy(st->msgt, "CREATE FAILED");
        return;
    }
    f = fopen(argp, "wb");
    if (f == NULL) {
        strcpy(st->msgt, "CREATE FAILED");
        return;
    }
    fprintf(f, "%s\n%lu\n%d\n%d\n%s\n%s\n%s\n%s\n%s\n%s\n", g_lgdir, (unsigned long)st->seed, L,
            slot, nt->name, nt->abbr, nt->stads[nt->stad], mainr, accr, g_anms);
    i = ferror(f);
    if (fclose(f) != 0 || i) {
        remove(argp);
        strcpy(st->msgt, "CREATE FAILED");
        return;
    }
    (void)system(g_cmd);
    remove(argp);
    line[0] = 0;
    f = fopen(outp, "rb");
    if (f) {
        if (fgets(line, sizeof line, f) == NULL)
            line[0] = 0;
        fclose(f);
    }
    remove(outp);
    n = (int)strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = 0;

    if (strncmp(line, "ok ", 3) != 0) {
        text = nt_refusal(line);
        strcpy(st->msgt, text != NULL ? text : "CREATE FAILED");
        return;
    }
    p = line + 3;
    n = 0;
    while (p[n] && p[n] != ' ' && n < 8) {
        s[n] = p[n];
        n++;
    }
    s[n] = 0;
    if (n == 0 || (p[n] != 0 && p[n] != ' ')) {
        strcpy(st->msgt, "CREATE FAILED");
        return;
    }
    load_teams(g_lgdir);
    strcpy(st->msgt, "TEAM CREATED");
    idx = -1;
    for (i = 0; i < g_nteams && idx < 0; i++)
        if (nt_same_stem(g_teams[i].stem, s))
            idx = i;
    if (idx < 0) {              /* not expected: the new team is on disk and in the MAJ */
        st->screen = S_TEAM;
        st->cursor = 0;
        return;
    }
    st->team = (int16_t)idx;
    read_image(idx);
    st->screen = S_SLOT;
    st->cursor = 0;
}

/* create.py _step_nt (requirement 6): UP / DOWN move one row, no wrap; ENTER moves down on rows
 * 0..4 and runs CREATE on row 5; LEFT / RIGHT cycle the colour (rows 2, 3) or the stadium (row 4);
 * typing reaches NAME (row 0) and ABBR (row 1) only. ESC returns to the team list on the team. */
static int step_nt(State *st, int32_t key)
{
    NewTeam *nt = &st->nt;
    int cur = st->cursor, d;
    if (key == KEY_ESC) {
        st->screen = S_TEAM;
        st->cursor = st->team;
    } else if (key == KEY_UP || key == KEY_DOWN) {
        st->cursor = (int16_t)list_key(cur, key, NT_ROWS);
    } else if (key == KEY_ENTER) {
        if (cur == NT_CREATE_ROW)
            nt_create(st);
        else
            st->cursor = (int16_t)(cur + 1);
    } else if (cur == 0) {
        nt_type(nt->name, NT_NAME_MAX, key, 1);
    } else if (cur == 1) {
        nt_type(nt->abbr, NT_ABBR_MAX, key, 0);
    } else if ((cur == 2 || cur == 3) && (key == KEY_LEFT || key == KEY_RIGHT)) {
        d = key == KEY_LEFT ? -1 : 1;
        if (cur == 2)
            nt->main = (int16_t)((nt->main + d + NT_PAL_N) % NT_PAL_N);
        else
            nt->accent = (int16_t)((nt->accent + d + NT_PAL_N) % NT_PAL_N);
    } else if (cur == 4 && (key == KEY_LEFT || key == KEY_RIGHT)) {
        d = key == KEY_LEFT ? -1 : 1;
        nt->stad = (int16_t)((nt->stad + d + nt->nstads) % nt->nstads);
    }
    return 0;
}

static int step_team(State *st, int32_t key)
{
    if (key == KEY_ESC)
        return 1;
    if (key == KEY_ENTER && g_nteams) {
        st->team = st->cursor;
        read_image(st->team);
        st->screen = S_SLOT;
        st->cursor = 0;
        return 0;
    }
    if ((key == 78 || key == 110) && g_nteams) {    /* C72c: N opens NEW TEAM for the team */
        nt_open(st);
        return 0;
    }
    st->cursor = (int16_t)list_key(st->cursor, key, g_nteams);
    return 0;
}

static int step_slot(State *st, int32_t key)
{
    if (key == KEY_ESC) {
        st->screen = S_TEAM;
        st->cursor = st->team;
        return 0;
    }
    if (key == KEY_ENTER) {
        st->slot = st->cursor;
        default_form(&st->form, st->slot);
        st->screen = S_EDIT;
        st->cursor = 0;
        return 0;
    }
    if (key == 67 || key == 99) {        /* C44: copy an occupied slot's player */
        if (recp(st->cursor)[0]) {
            st->slot = st->cursor;
            copy_form(&st->form, st->slot);
            st->screen = S_EDIT;
            st->cursor = 0;
        }
        return 0;
    }
    if (key == 68 || key == 100) {       /* C69: release an occupied slot */
        if (recp(st->cursor)[0]) {
            st->slot = st->cursor;
            st->screen = S_RELEASE;
        }
        return 0;
    }
    if (key == 84 || key == 116) {       /* C76: trade an occupied slot's player */
        if (recp(st->cursor)[0]) {
            st->give = st->cursor;
            st->screen = S_TRADE_TEAM;
            st->cursor = 0;
        }
        return 0;
    }
    st->cursor = (int16_t)list_key(st->cursor, key, ROSTER_SLOTS);
    return 0;
}

/* C76: the teams B may be are every team but A: list index k is team k below A, k + 1
 * from A up */
static int trade_nteams(void)
{
    return g_nteams > 0 ? g_nteams - 1 : 0;
}

static int step_trade_team(State *st, int32_t key)
{
    int n = trade_nteams();
    if (key == KEY_ESC) {
        st->screen = S_SLOT;
        st->cursor = st->give;
        return 0;
    }
    if (key == KEY_ENTER && n) {
        st->bteam = (int16_t)(st->cursor < st->team ? st->cursor : st->cursor + 1);
        read_image_to(st->bteam, g_bimg);
        st->screen = S_TRADE_PICK;
        st->cursor = 0;
        return 0;
    }
    st->cursor = (int16_t)list_key(st->cursor, key, n);
    return 0;
}

static int step_trade_pick(State *st, int32_t key)
{
    if (key == KEY_ESC) {
        st->screen = S_TRADE_TEAM;
        st->cursor = (int16_t)(st->bteam < st->team ? st->bteam : st->bteam - 1);
        return 0;
    }
    if (key == KEY_ENTER) {
        if (IS_ON(g_bimg, st->cursor)) {
            st->get = st->cursor;
            st->screen = S_TRADE_OFFER;
            st->cursor = 0;
        }
        return 0;
    }
    st->cursor = (int16_t)list_key(st->cursor, key, ROSTER_SLOTS);
    return 0;
}

/* msg codes: 6 DECLINED: SAME TYPE ONLY, 7 UNTOUCHABLE, 8 NOT ENOUGH VALUE (tr_verdict
 * 1..3 plus 5), 9 TRADE ACCEPTED, 10 TRADE FAILED */
static int step_trade_offer(State *st, int32_t key)
{
    int v;
    if (key == KEY_ESC || key == 78 || key == 110) {
        st->screen = S_TRADE_PICK;
        st->cursor = st->get;
        return 0;
    }
    if (key == 89 || key == 121) {
        v = tr_verdict(g_image, st->give, g_bimg, st->get);
        if (v) {
            st->msg = (int16_t)(5 + v);
        } else {
            st->msg = do_trade(st) ? 9 : 10;
            st->screen = S_SLOT;
            st->cursor = st->give;
        }
    }
    return 0;
}

/* C69: the release confirm screen; Y releases, N or ESC goes back to the slot
 * list with the cursor on the slot, every other key is a no-op */
static int step_release(State *st, int32_t key)
{
    int n;
    if (key == KEY_ESC || key == 78 || key == 110) {
        st->screen = S_SLOT;
        st->cursor = st->slot;
        return 0;
    }
    if (key == 89 || key == 121) {
        (void)do_release(st, &n);
        if (st->msg == 5) {
            st->screen = S_SLOT;
            st->cursor = st->slot;
        }
    }
    return 0;
}

/* C31: points spent (the form's ratings) and the budget of the current mode */
static int budget_spent(const State *st)
{
    const Form *f = &st->form;
    if (st->slot < PITCHER_SLOTS)
        return f->r[0] + f->r[1] + f->r[2];
    return f->r[0] + f->r[1] + f->r[2] + f->r[3] + f->r[4] + f->r[5];
}

static int budget_cap(const State *st)
{
    const uint8_t *tab = st->slot < PITCHER_SLOTS ? BUDGET_PIT : BUDGET_BAT;
    return tab[st->budget];
}

/* C34: key A auto-fill of the ratings from the session seed (create.py _autofill).
 * The n ratings (3 on a pitcher slot) start at 1 and gain one point per seeded LCG
 * step until they sum to the current mode's budget (REGULAR when the mode is OFF):
 * seed = (seed * 1103515245 + 12345) % 2^31, i = (seed >> 16) % n, and a step adds
 * nothing when r[i] is at its cap. The final seed is kept for the next A. */
static uint32_t autofill(State *st)
{
    int pitcher = st->slot < PITCHER_SLOTS;
    int n = pitcher ? 3 : 6;
    const uint8_t *tab = pitcher ? BUDGET_PIT : BUDGET_BAT;
    int target = tab[st->budget ? st->budget : 2];
    int r[6] = { 1, 1, 1, 1, 1, 1 };
    uint32_t seed = st->seed;
    int sum = n, i;                     /* the n ratings start at 1 each */
    while (sum < target) {
        int cap;
        seed = (seed * 1103515245u + 12345u) % 0x80000000u;
        i = (int)((seed >> 16) % (uint32_t)n);
        cap = pitcher && i == 2 ? PIT_ENDURANCE_CAP : RATING_CAP;
        if (r[i] < cap) {
            r[i] += 1;
            sum += 1;
        }
    }
    st->seed = seed;
    for (i = 0; i < n; i++)
        st->form.r[i] = (int16_t)r[i];
    return seed;
}

/* C68: 1 when the n name bytes at b hold exactly s (the bytes up to the first
 * NUL equal the NUL ended s) */
static int name_eq(const uint8_t *b, int n, const char *s)
{
    int i = 0;
    while (i < n && b[i] != 0)
        i++;
    return i == (int)strlen(s) && memcmp(b, s, (size_t)i) == 0;
}

/* C68: 1 when some named roster record (byte 0 != 0, slots 0..39, roster half
 * only) of any league team has both names equal to the pick exactly (each cut
 * at the first NUL). The picked team (g_state.team) is checked in g_image,
 * every other team from its V20 file; a team whose file is missing or shorter
 * than the 40 roster records is skipped. Per team the file needs no league-sized
 * buffer: each roster slot reads only its 21 name span bytes (byte 0 plus
 * OFF_LAST..OFF_AGE) into a small stack buffer. */
static int name_used(const char *last, const char *first)
{
    int t, r;
    for (t = 0; t < g_nteams; t++) {
        FILE *f;
        if (t == g_state.team) {
            for (r = 0; r < ROSTER_SLOTS; r++) {
                const uint8_t *rec = g_image + HEADER_LEN + RECORD_LEN * r;
                if (rec[0] && name_eq(rec, 12, last)
                        && name_eq(rec + 12, 8, first))
                    return 1;
            }
            continue;
        }
        f = v20_fopen((const uint8_t *)g_teams[t].stem,
                      (int)strlen(g_teams[t].stem), "rb");
        if (!f)
            continue;
        /* a file shorter than the 40 roster records is skipped whole */
        if (fseek(f, 0L, SEEK_END) != 0
                || ftell(f) < (long)HEADER_LEN + (long)RECORD_LEN * ROSTER_SLOTS) {
            fclose(f);
            continue;
        }
        for (r = 0; r < ROSTER_SLOTS; r++) {
            uint8_t buf[21];
            if (fseek(f, (long)HEADER_LEN + (long)RECORD_LEN * r, SEEK_SET) != 0
                    || fread(buf, 1, sizeof buf, f) != sizeof buf)
                break;
            if (buf[0] && name_eq(buf, 12, last)
                    && name_eq(buf + 12, 8, first)) {
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }
    return 0;
}

/* C37 + C68: key N picks a random name from the rookie pools with the session
 * seed exactly as C37 (create.py _random_name): seed = (seed * 1103515245 +
 * 12345) % 2^31, last = C37_LAST_NAMES[(seed >> 16) % LAST_POOL_N], then again
 * for first = C37_FIRST_NAMES[(seed >> 16) % FIRST_POOL_N], then repeats the
 * draw while the pick collides (name_used). Up to 8 picks in continuing
 * sequence; the first non-colliding pick is kept, and when all 8 collide the
 * 8th is kept. The final seed is kept, so a following N, A or save continues
 * from there. */
static void random_name(State *st)
{
    uint32_t seed = st->seed;
    const char *last = "", *first = "";
    int pick;
    for (pick = 0; pick < 8; pick++) {
        seed = (seed * 1103515245u + 12345u) % 0x80000000u;
        last = C37_LAST_NAMES[(seed >> 16) % LAST_POOL_N];
        seed = (seed * 1103515245u + 12345u) % 0x80000000u;
        first = C37_FIRST_NAMES[(seed >> 16) % FIRST_POOL_N];
        if (pick == 7 || !name_used(last, first))
            break;
    }
    st->seed = seed;
    strcpy(st->form.last, last);
    strcpy(st->form.first, first);
}

static int step_edit(State *st, int32_t key)
{
    int pitcher = st->slot < PITCHER_SLOTS;
    int fld = edit_field(pitcher, st->cursor);
    Form *f = &st->form;
    if (key == KEY_ESC) {
        st->screen = S_SLOT;
        st->cursor = st->slot;
        return 0;
    }
    if (key == KEY_UP || key == KEY_DOWN) {
        st->cursor = (int16_t)list_key(st->cursor, key, edit_rows(pitcher));
        return 0;
    }
    if ((key == 66 || key == 98) && fld != FLD_LAST && fld != FLD_FIRST) {
        st->budget = (int16_t)((st->budget + 1) % 4);   /* C31: cycle the budget mode */
        return 0;
    }
    if ((key == 65 || key == 97) && fld != FLD_LAST && fld != FLD_FIRST) {
        autofill(st);                                   /* C34: the A auto-fill */
        return 0;
    }
    if ((key == 78 || key == 110) && fld != FLD_LAST && fld != FLD_FIRST) {
        random_name(st);                                /* C37: the N random name */
        return 0;
    }
    if (key == KEY_ENTER) {
        if (fld == FLD_SAVE) {
            if (f->last[0] == 0)
                st->msg = 1;
            else if (st->budget && budget_spent(st) > budget_cap(st))
                st->msg = 2;                     /* C31: over the point budget */
            else if (recp(st->slot)[0]) {
                st->screen = S_CONFIRM;
                st->cursor = 0;
            } else
                finish_save(st);
        } else {
            st->cursor++;
        }
        return 0;
    }
    if (fld == FLD_LAST || fld == FLD_FIRST) {
        int mx = fld == FLD_LAST ? LAST_MAX : FIRST_MAX;
        char *name = fld == FLD_LAST ? f->last : f->first;
        size_t len = strlen(name);
        if (key == KEY_BACK) {
            if (len)
                name[len - 1] = 0;
        } else if (name_ok(name, mx, key)) {
            name[len] = (char)ascii_up((uint8_t)key);   /* stock names are upper case */
            name[len + 1] = 0;
        }
        return 0;
    }
    if ((key == KEY_LEFT || key == KEY_RIGHT) && fld != FLD_SAVE)
        adjust(st, fld, key == KEY_LEFT ? -1 : 1);
    else if ((key == KEY_PGUP || key == KEY_PGDN) && fld == FLD_FACE)
        adjust(st, fld, key == KEY_PGUP ? -FACE_PAGE : FACE_PAGE);
    return 0;
}

static int step_confirm(State *st, int32_t key)
{
    if (key == KEY_ESC) {
        st->screen = S_EDIT;
        st->cursor = (int16_t)(edit_rows(st->slot < PITCHER_SLOTS) - 1);
    } else if (key == KEY_ENTER) {
        finish_save(st);
    }
    return 0;
}

static int step_done(State *st, int32_t key)
{
    if (key == KEY_ESC)
        return 1;
    if (key == KEY_ENTER) {
        st->screen = S_TEAM;
        st->cursor = st->team;
    }
    return 0;
}

/* (exit flag). Every key first clears msg. ESC on TEAM and on DONE exits; every
 * other ESC goes back one screen. */
static int step(State *st, int32_t key)
{
    st->msg = 0;
    st->msgn = 0;
    st->msgt[0] = 0;
    switch (st->screen) {
    case S_NT:
        return step_nt(st, key);
    case S_TEAM:
        return step_team(st, key);
    case S_SLOT:
        return step_slot(st, key);
    case S_EDIT:
        return step_edit(st, key);
    case S_CONFIRM:
        return step_confirm(st, key);
    case S_RELEASE:
        return step_release(st, key);
    case S_TRADE_TEAM:
        return step_trade_team(st, key);
    case S_TRADE_PICK:
        return step_trade_pick(st, key);
    case S_TRADE_OFFER:
        return step_trade_offer(st, key);
    default:
        return step_done(st, key);
    }
}

/* ---------------- rendering ---------------- */

/* list_view: title, columns, row count, highlight and footer of a list screen */
static void list_view(const State *st, ListView *lv)
{
    lv->hl = 1;
    switch (st->screen) {
    case S_TEAM:
        strcpy(lv->title, "CREATE A PLAYER");
        lv->cols = COLS_TEAM;
        lv->ncols = NCOLS(COLS_TEAM);
        lv->footer = FOOT_TEAM;
        lv->nrows = g_nteams;
        if (g_nteams == 0) {
            lv->nrows = 1;
            lv->hl = 0;
        }
        break;
    case S_SLOT:
        strcpy(lv->title, "PICK A SLOT: ");
        strcat(lv->title, g_teams[st->team].disp);
        lv->cols = COLS_SLOT;
        lv->ncols = NCOLS(COLS_SLOT);
        lv->footer = FOOT_SLOT;
        lv->nrows = ROSTER_SLOTS;
        break;
    case S_RELEASE:
        strcpy(lv->title, "PICK A SLOT: ");
        strcat(lv->title, g_teams[st->team].disp);
        lv->cols = COLS_SLOT;
        lv->ncols = NCOLS(COLS_SLOT);
        lv->footer = FOOT_RELEASE;
        lv->nrows = ROSTER_SLOTS;
        break;
    case S_TRADE_TEAM:
        strcpy(lv->title, "TRADE: PICK A TEAM");
        lv->cols = COLS_TEAM;
        lv->ncols = NCOLS(COLS_TEAM);
        lv->footer = FOOT_TRADE_TEAM;
        lv->nrows = trade_nteams();
        if (lv->nrows == 0) {
            lv->nrows = 1;
            lv->hl = 0;
        }
        break;
    case S_TRADE_PICK:
        strcpy(lv->title, "PICK A SLOT: ");
        strcat(lv->title, g_teams[st->bteam].disp);
        lv->cols = COLS_SLOT;
        lv->ncols = NCOLS(COLS_SLOT);
        lv->footer = FOOT_TRADE_PICK;
        lv->nrows = ROSTER_SLOTS;
        break;
    case S_TRADE_OFFER:
        strcpy(lv->title, "PROPOSE A TRADE");
        lv->cols = COLS_ONE;
        lv->ncols = NCOLS(COLS_ONE);
        lv->footer = FOOT_TRADE_OFFER;
        lv->nrows = 2;
        lv->hl = 0;
        break;
    case S_NT:
        strcpy(lv->title, "NEW TEAM: ");
        strcat(lv->title, g_teams[st->team].disp);
        lv->cols = COLS_NT;
        lv->ncols = NCOLS(COLS_NT);
        lv->footer = FOOT_NT;
        lv->nrows = NT_ROWS;
        break;
    case S_CONFIRM:
        strcpy(lv->title, "REPLACE PLAYER");
        lv->cols = COLS_ONE;
        lv->ncols = NCOLS(COLS_ONE);
        lv->footer = FOOT_CONFIRM;
        lv->nrows = strcmp(slot_role(g_image, st->slot), "RES") == 0 ? 4 : 3;
        lv->hl = 0;
        break;
    default:
        strcpy(lv->title, "PLAYER SAVED");
        lv->cols = COLS_ONE;
        lv->ncols = NCOLS(COLS_ONE);
        lv->footer = FOOT_DONE;
        lv->nrows = 3;
        lv->hl = 0;
        break;
    }
}

/* the cells of slot row i of a team image (create.py _list_view, S_SLOT rows) */
static void slot_cells(const uint8_t *img, int i, char cells[5][SLEN])
{
    const uint8_t *rec = RIMG(img, i);
    make_slot_label(i, cells[0]);
    if (rec[0]) {
        name_display(rec, 20, cells[1]);
        strcpy(cells[2], POS_LABELS[rec[31] & 15]);
        sprintf(cells[3], "%d", rec[20]);
        strcpy(cells[4], slot_role(img, i));
    } else {
        strcpy(cells[1], "(EMPTY)");
    }
}

/* the cells of list row i (create.py _list_view rows) */
static void list_cells(const State *st, int i, char cells[5][SLEN])
{
    int k;
    for (k = 0; k < 5; k++)
        cells[k][0] = 0;
    switch (st->screen) {
    case S_TEAM:
        if (g_nteams == 0) {
            strcpy(cells[0], "NO TEAMS FOUND");
            break;
        }
        strcpy(cells[0], g_teams[i].disp);
        strcpy(cells[1], g_teams[i].lg < 16 ? "AMERICAN" : "NATIONAL");
        break;
    case S_SLOT:
    case S_RELEASE:
        slot_cells(g_image, i, cells);
        break;
    case S_TRADE_TEAM: {
        int t = i < st->team ? i : i + 1;
        if (trade_nteams() == 0) {
            strcpy(cells[0], "NO TEAMS FOUND");
            break;
        }
        strcpy(cells[0], g_teams[t].disp);
        strcpy(cells[1], g_teams[t].lg < 16 ? "AMERICAN" : "NATIONAL");
        break;
    }
    case S_TRADE_PICK:
        slot_cells(g_bimg, i, cells);
        break;
    case S_TRADE_OFFER: {
        char nm[24];
        if (i == 0) {
            tr_pname(RIMG(g_image, st->give), nm);
            strcpy(cells[0], "GIVE ");
        } else {
            tr_pname(RIMG(g_bimg, st->get), nm);
            strcpy(cells[0], "GET  ");
        }
        strcat(cells[0], nm);
        break;
    }
    case S_NT: {
        const NewTeam *nt = &st->nt;
        const char *f;
        int k;
        switch (i) {
        case 0:
            strcpy(cells[0], "NAME");
            strcpy(cells[1], nt->name);
            if (st->cursor == 0 && strlen(nt->name) < NT_NAME_MAX)
                strcat(cells[1], CURSOR);
            break;
        case 1:
            strcpy(cells[0], "ABBR");
            strcpy(cells[1], nt->abbr);
            if (st->cursor == 1 && strlen(nt->abbr) < NT_ABBR_MAX)
                strcat(cells[1], CURSOR);
            break;
        case 2:
            strcpy(cells[0], "MAIN COLOR");
            strcpy(cells[1], NT_PALETTE[nt->main].name);
            break;
        case 3:
            strcpy(cells[0], "ACCENT COLOR");
            strcpy(cells[1], NT_PALETTE[nt->accent].name);
            break;
        case 4:
            strcpy(cells[0], "STADIUM");
            f = nt->stads[nt->stad];
            for (k = 0; f[k] && k < 8; k++)
                cells[1][k] = (char)((f[k] >= 'a' && f[k] <= 'z') ? f[k] - 32 : f[k]);
            cells[1][k] = 0;
            break;
        default:
            strcpy(cells[0], "CREATE");
            strcpy(cells[1], "PRESS ENTER");
            break;
        }
        break;
    }
    case S_CONFIRM:
        if (i == 0) {
            char nm[SLEN];
            name_display(recp(st->slot), 18, nm);
            strcpy(cells[0], "THIS REPLACES ");
            strcat(cells[0], nm);
        } else if (i == 1) {
            char lab[16];
            make_slot_label(st->slot, lab);
            strcpy(cells[0], "IN SLOT ");
            strcat(cells[0], lab);
            strcat(cells[0], " OF ");
            strcat(cells[0], g_teams[st->team].disp);
        } else if (i == 2) {
            strcpy(cells[0], "THE OLD PLAYER LEAVES THE LEAGUE.");
        } else {
            strcpy(cells[0], "RESERVE SLOT: ACTIVATE HIM TO PLAY.");
        }
        break;
    default:
        if (i == 0) {
            strcpy(cells[0], "SAVED: ");
            if (st->form.first[0]) {
                strcat(cells[0], st->form.first);
                strcat(cells[0], " ");
            }
            strcat(cells[0], st->form.last);
        } else if (i == 1) {
            strcpy(cells[0], "TEAM: ");
            strcat(cells[0], g_teams[st->team].disp);
        } else {
            char lab[16];
            make_slot_label(st->slot, lab);
            strcpy(cells[0], "SLOT: ");
            strcat(cells[0], lab);
        }
        break;
    }
}

static void draw_title(const char *t)
{
    int tx = 8 + floor_div2(304 - twidth(g_bold, t));
    dtext(g_bold, tx + 1, 11, t, C_BLACK);
    dtext(g_bold, tx, 10, t, C_WHITE);
}

static void draw_panel(void)
{
    fill_fb(C_BG_BROWN);
    rect_fb(4, 4, 315, 195, C_FRAME_TAN);
    rect_fb(8, 8, 311, 20, C_TITLE_RED);
    rect_fb(4, 4, 315, 4, C_BLACK);
    rect_fb(4, 195, 315, 195, C_BLACK);
    rect_fb(4, 4, 4, 195, C_BLACK);
    rect_fb(315, 4, 315, 195, C_BLACK);
}

static void draw_list(const State *st, const ListView *lv)
{
    int ci, r, page;
    rect_fb(8, 24, 311, 33, C_HEADER_GOLD);
    for (ci = 0; ci < lv->ncols; ci++) {
        const ColDef *cd = &lv->cols[ci];
        char h[16];
        int hl = (int)strlen(cd->header);
        if (hl > cd->w)
            hl = cd->w;
        memcpy(h, cd->header, (size_t)hl);
        h[hl] = 0;
        if (cd->ralign)
            dtext(g_main, cd->x + cd->w * CHAR_W - twidth(g_main, h), 26, h, C_BLACK);
        else
            dtext(g_main, cd->x, 26, h, C_BLACK);
    }
    page = st->cursor / ROWS_PER_PAGE;
    for (r = 0; r < ROWS_PER_PAGE; r++) {
        int i = page * ROWS_PER_PAGE + r, y0, cur, color;
        char cells[5][SLEN];
        if (i >= lv->nrows)
            break;
        y0 = 35 + r * ROW_H;
        cur = lv->hl && i == st->cursor;
        color = cur ? C_WHITE : C_BLACK;
        list_cells(st, i, cells);
        rect_fb(8, y0, 311, y0 + 9, cur ? C_TITLE_RED : C_ROW_TAN);
        for (ci = 0; ci < lv->ncols; ci++) {
            const ColDef *cd = &lv->cols[ci];
            char s[SLEN];
            int cl = (int)strlen(cells[ci]);
            if (cl > cd->w)
                cl = cd->w;
            memcpy(s, cells[ci], (size_t)cl);
            s[cl] = 0;
            if (cd->ralign)
                dtext(g_main, cd->x + cd->w * CHAR_W - twidth(g_main, s), y0 + 2,
                      s, color);
            else
                dtext(g_main, cd->x, y0 + 2, s, color);
        }
        rect_fb(8, y0 + 10, 311, y0 + 10, C_GRID_GRAY);
    }
    dtext(g_main, 10, 185, lv->footer, C_WHITE);
}

/* the value text of an edit field (create.py _edit_value) */
static void edit_value(const State *st, int fld, int cur, char *dst)
{
    const Form *f = &st->form;
    int i = fld - FLD_R0;
    if (fld == FLD_LAST || fld == FLD_FIRST) {
        const char *s = fld == FLD_LAST ? f->last : f->first;
        int mx = fld == FLD_LAST ? LAST_MAX : FIRST_MAX;
        strcpy(dst, s);
        if (cur && (int)strlen(s) < mx)
            strcat(dst, CURSOR);  /* glyph '^' is a filled ball in the game font; '_' is an arrow */
    } else if (fld == FLD_POS) {
        strcpy(dst, POS_LABELS[f->pos]);
    } else if (fld == FLD_POS2) {
        strcpy(dst, POS_LABELS[f->pos2]);
    } else if (fld == FLD_HANDS) {
        sprintf(dst, "BATS %c THROWS %c", HANDS_BATS[f->hands], HANDS_THROWS[f->hands]);
    } else if (fld == FLD_AGE) {
        sprintf(dst, "%d", f->age);
    } else if (fld == FLD_FACE) {
        face_text(f->face, dst);
    } else if (fld == FLD_SAVE) {
        dst[0] = 0;
    } else {
        sprintf(dst, "%d", f->r[i]);
    }
}

static void draw_edit(const State *st)
{
    int pitcher = st->slot < PITCHER_SLOTS, nrows = edit_rows(pitcher), r, fld;
    char title[SLEN], val[SLEN];
    draw_panel();
    strcpy(title, "NEW PLAYER: ");
    strcat(title, g_teams[st->team].disp);
    draw_title(title);
    rect_fb(8, 24, 311, 33, C_HEADER_GOLD);
    dtext(g_main, CX(0), 26, "FIELD", C_BLACK);
    dtext(g_main, CX(13), 26, "VALUE", C_BLACK);
    dtext(g_main, 236, 26, "FACE", C_BLACK);
    for (r = 0; r < nrows; r++) {
        int y0 = 35 + r * 10, cur = r == st->cursor, color = cur ? C_WHITE : C_BLACK;
        rect_fb(8, y0, 219, y0 + 8, cur ? C_TITLE_RED : C_ROW_TAN);
        dtext(g_main, 10, y0 + 1, edit_label(pitcher, r), color);
        edit_value(st, edit_field(pitcher, r), cur, val);
        dtext(g_main, CX(13), y0 + 1, val, color);
    }
    rect_fb(226, 35, 309, 106, C_BLACK);
    if (portrait_load(st->form.face)) {
        int y;
        for (y = 0; y < PORTRAIT_H; y++) {
            uint8_t *row = g_fb + (FACE_Y + y) * FB_W + FACE_X;
            memcpy(row, g_px + y * PORTRAIT_W, PORTRAIT_W);
        }
    } else {
        rect_fb(FACE_X, FACE_Y, FACE_X + PORTRAIT_W - 1, FACE_Y + PORTRAIT_H - 1,
                C_GRID_GRAY);
    }
    if (st->msg == 1)
        dtext(g_main, 10, 175, MSG_NAME, C_DRED);      /* C21: 14 rows end at 173 */
    else if (st->msg == 2)
        dtext(g_main, 10, 175, MSG_BUDGET, C_DRED);    /* C31: over the budget */
    {   /* C21: the salary of the record this form would save, live under the portrait */
        char sal[16];
        uint8_t rec[RECORD_LEN];
        build_record(&st->form, pitcher, year_of_image(), rec);
        dtext(g_main, 228, 110, "SALARY", C_BLACK);
        sprintf(sal, "%ld", sl_salary(rec));
        dtext(g_main, 228, 120, sal, C_BLACK);
    }
    /* C31: the point budget block, under the salary */
    {
        char bud[16];
        int spent = budget_spent(st), cap = budget_cap(st), off = st->budget == 0;
        dtext(g_main, 228, 135, "BUDGET", C_BLACK);
        if (off)
            strcpy(bud, BUDGET_NAMES[st->budget]);
        else
            sprintf(bud, "%d/%d", spent, cap);
        dtext(g_main, 228, 145, bud,
              (off || spent <= cap) ? C_BLACK : C_DRED);
        if (!off)
            dtext(g_main, 228, 155, BUDGET_NAMES[st->budget], C_BLACK);
    }
    fld = edit_field(pitcher, st->cursor);
    if (fld == FLD_LAST || fld == FLD_FIRST)
        dtext(g_main, 10, 185, FOOT_NAME, C_WHITE);
    else if (fld == FLD_SAVE)
        dtext(g_main, 10, 185, FOOT_SAVE, C_WHITE);
    else
        dtext(g_main, 10, 185, FOOT_FIELD, C_WHITE);
}

/* render into g_fb (create.py render) */
static void render(const State *st)
{
    ListView lv;
    char msgbuf[SLEN];          /* C69 message footer, drawn before render returns */
    if (st->screen == S_EDIT) {
        draw_edit(st);
        return;
    }
    list_view(st, &lv);
    draw_panel();
    draw_title(lv.title);
    /* C69 / C76: on the slot, release and trade offer screens a message replaces the footer */
    if (st->msg >= 3 && (st->screen == S_SLOT || st->screen == S_RELEASE
                         || st->screen == S_TRADE_OFFER)) {
        if (st->msg == 5)
            sprintf(msgbuf, "RELEASED TO POOL%d", st->msgn);
        else if (st->msg >= 6)
            strcpy(msgbuf, MSG_TRADE[st->msg - 6]);
        else
            strcpy(msgbuf, MSG_POOL[st->msg - 3]);
        lv.footer = msgbuf;
    }
    if (st->msgt[0] && (st->screen == S_NT || st->screen == S_SLOT))
        lv.footer = st->msgt;   /* C72c: NEW TEAM refusals and TEAM CREATED */
    draw_list(st, &lv);
}

/* ---------------- fonts / palette ---------------- */

static int read_fnt_file(const char *path, Font **out)
{
    uint8_t *fbuf;
    FILE *f;
    Font *ft;
    uint16_t count, i;
    size_t p = 2, n;
    long len;
    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0L, SEEK_END) != 0 || (len = ftell(f)) < 2 || len > 65000L
            || fseek(f, 0L, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    fbuf = (uint8_t *)malloc((size_t)len);
    if (!fbuf) {
        fclose(f);
        return 0;
    }
    n = fread(fbuf, 1, (size_t)len, f);
    fclose(f);
    if (n != (size_t)len) {
        free(fbuf);
        return 0;
    }
    count = (uint16_t)(fbuf[0] | ((uint16_t)fbuf[1] << 8));
    if (count < 95) {
        free(fbuf);
        return 0;
    }
    ft = (Font *)calloc(1, sizeof(Font));
    if (!ft) {
        free(fbuf);
        return 0;
    }
    ft->count = count;
    /* parse_fnt layout: per glyph u8 rows, u8 bits, u8 adv, rows*ceil(bits/8)
     * bytes, MSB first; the whole file must be consumed (assert p == len) */
    for (i = 0; i < 95; i++) {
        uint8_t rows, bits, adv;
        size_t bpr, sz;
        if (p + 3 > n) {
            free(ft);
            free(fbuf);
            return 0;
        }
        rows = fbuf[p];
        bits = fbuf[p + 1];
        adv = fbuf[p + 2];
        p += 3;
        bpr = ((size_t)bits + 7) / 8;
        sz = (size_t)rows * bpr;
        if (p + sz > n) {
            free(ft);
            free(fbuf);
            return 0;
        }
        ft->g[i].rows = rows;
        ft->g[i].bits = bits;
        ft->g[i].adv = adv;
        ft->g[i].bpr = (uint8_t)bpr;
        ft->g[i].off = (uint16_t)p;
        p += sz;
    }
    /* parse_fnt length check: the glyphs must consume exactly the file */
    if (p != n) {
        free(ft);
        free(fbuf);
        return 0;
    }
    ft->bytes = fbuf;
    *out = ft;
    return 1;
}

static void free_font(Font **ft)
{
    if (*ft) {
        free((*ft)->bytes);
        free(*ft);
        *ft = NULL;
    }
}

static int load_font_file(const char *dir, const char *leaf, Font **out)
{
    char path[600];
    if (2 + strlen(dir) + strlen(leaf) >= sizeof path)
        return 0;
    path_join(path, dir, leaf);
    return read_fnt_file(path, out);
}

/* DEFAULT.PAL raw 6-bit triples; missing file: gray-ramp fallback */
static void load_palette_file(const char *dir)
{
    char path[600];
    FILE *f;
    int i;
    for (i = 0; i < 768; i++)
        g_pal[i] = 0;
    f = NULL;
    if (strlen(dir) + 13 < sizeof path) {     /* the separator, DEFAULT.PAL and its NUL fit */
        path_join(path, dir, "DEFAULT.PAL");
        f = fopen(path, "rb");
    }
    if (!f) {
        /* load_palette fallback: deterministic gray ramp (i & 63) */
        for (i = 0; i < 256; i++)
            g_pal[i * 3] = g_pal[i * 3 + 1] = g_pal[i * 3 + 2]
                           = (uint8_t)(i & 63);
        return;
    }
    if (fread(g_pal, 1, 768, f) != 768) {
        fclose(f);
        for (i = 0; i < 256; i++)
            g_pal[i * 3] = g_pal[i * 3 + 1] = g_pal[i * 3 + 2]
                           = (uint8_t)(i & 63);
        return;
    }
    fclose(f);
}

#ifdef __WATCOMC__

/* critical-error handler: never show Abort, Retry, Fail on an empty CD drive.
 * The Watcom __harderr form: _WCHANDLER + _WCFAR pointer (dos.h's _DOSFAR
 * does not parse under this wcl). */
static int _WCHANDLER _hard_err_handler(unsigned deverr, unsigned errcode,
                                        unsigned _WCFAR *devhdr)
{
    (void)deverr;
    (void)errcode;
    (void)devhdr;
    return _HARDERR_FAIL;
}

#endif

/* FONT_DIR given: MAIN.FNT, BOLD.FNT, DEFAULT.PAL from it. When not given:
 * try the current directory then drives D:..Z: (X:\MAIN.FNT), first hit wins
 * (all three files from that dir). Host: only the current directory. */
static int load_fonts_probe(const char *font_dir, int have_dir)
{
    if (have_dir) {
        if (!load_font_file(font_dir, "MAIN.FNT", &g_main))
            return 0;
        if (!load_font_file(font_dir, "BOLD.FNT", &g_bold)) {
            free_font(&g_main);
            return 0;
        }
        load_palette_file(font_dir);
        return 1;
    }
#ifdef __WATCOMC__
    {
        char cand[4];
        int drv;
        strcpy(cand, ".");
        if (load_font_file(cand, "MAIN.FNT", &g_main)
            && load_font_file(cand, "BOLD.FNT", &g_bold)) {
            load_palette_file(cand);
            return 1;
        }
        if (g_main) {
            free_font(&g_main);
        }
        for (drv = 'D'; drv <= 'Z'; drv++) {
            cand[0] = (char)drv;
            cand[1] = ':';
            cand[2] = '\0';
            if (load_font_file(cand, "MAIN.FNT", &g_main)
                && load_font_file(cand, "BOLD.FNT", &g_bold)) {
                load_palette_file(cand);
                return 1;
            }
            if (g_main) {
                free_font(&g_main);
            }
        }
        return 0;
    }
#else
    (void)have_dir;
    if (load_font_file(".", "MAIN.FNT", &g_main)
        && load_font_file(".", "BOLD.FNT", &g_bold)) {
        load_palette_file(".");
        return 1;
    }
    if (g_main) {
        free_font(&g_main);
    }
    return 0;
#endif
}

/* ---------------- argv ---------------- */

/* each token decimal or 0x hex (Python int(t, 0)) */
static int32_t parse_key(const uint8_t *t)
{
    return (int32_t)strtol((const char *)t, NULL, 0);
}

/* apply step() for each token in order, ignoring the exit flag */
static void parse_keys(const uint8_t *s)
{
    uint8_t tok[64];
    while (s[0]) {
        int i = 0;
        while (s[0] && s[0] != ',') {
            if ((size_t)i + 1 < sizeof tok)
                tok[i++] = s[0];
            s++;
        }
        tok[i] = 0;
        if (i > 0)
            (void)step(&g_state, parse_key(tok));
        if (s[0] == ',')
            s++;
    }
}

/* match /NAME:VALUE in any case, VALUE returned */
static const uint8_t *arg_switch(const uint8_t *a, const char *name)
{
    uint8_t up[16];
    size_t n = strlen(name), i;
    if (a[0] != '/')
        return NULL;
    a++;
    for (i = 0; a[i] && i + 1 < sizeof up; i++)
        up[i] = (uint8_t)((a[i] >= 'A' && a[i] <= 'Z') ? a[i] + 32 : a[i]);
    up[i] = 0;
    if (strncmp((const char *)up, name, n) != 0 || up[n] != ':')
        return NULL;
    return a + n + 1;
}

static int usage(void)
{
    fprintf(stderr, "usage: CREATE [/KEYS:k,k,...] [/RAW:FILE] [/CTEAM:PATH] "
            "[LEAGUE_DIR [FONT_DIR [ANMS_DIR]]]\n");
    return 2;
}

#ifdef __WATCOMC__

static void init_vga_mode13(void)
{
    union REGS rg;
    rg.w.ax = 0x0013;
    int86(0x10, &rg, &rg);
}

/* the caller's video state, put back on exit so the next program in TONY2.BAT
 * finds the screen as it left it (MAIN after BACK expects mode 13h with BACK's
 * registers and palette and never sets the mode itself) */
static uint8_t g_vmode;
static uint8_t g_vdac[768];
static uint8_t g_vregs[8];      /* mode 13h only: seq 2, 4; CRTC 0Ch, 0Dh, 14h, 17h; GC 5, 6 */

static uint8_t reg_in(unsigned port, unsigned idx)
{
    outp(port, idx);
    return (uint8_t)inp(port + 1);
}

static void reg_out(unsigned port, unsigned idx, uint8_t v)
{
    outp(port, idx);
    outp(port + 1, v);
}

/* BIOS mode (int 10h AH=0Fh), the 768 DAC bytes (3C7h/3C9h) and, in mode 13h,
 * the registers that unchained (mode X) setups change */
static void save_video(void)
{
    union REGS rg;
    int i;
    rg.h.ah = 0x0f;
    int86(0x10, &rg, &rg);
    g_vmode = (uint8_t)(rg.h.al & 0x7f);
    outp(0x3c7, 0);
    for (i = 0; i < 768; i++)
        g_vdac[i] = (uint8_t)(inp(0x3c9) & 0x3f);
    if (g_vmode == 0x13) {
        g_vregs[0] = reg_in(0x3c4, 2);
        g_vregs[1] = reg_in(0x3c4, 4);
        g_vregs[2] = reg_in(0x3d4, 0x0c);
        g_vregs[3] = reg_in(0x3d4, 0x0d);
        g_vregs[4] = reg_in(0x3d4, 0x14);
        g_vregs[5] = reg_in(0x3d4, 0x17);
        g_vregs[6] = reg_in(0x3ce, 5);
        g_vregs[7] = reg_in(0x3ce, 6);
    }
}

/* back to the saved mode with a cleared screen, then the saved registers and DAC */
static void restore_video(void)
{
    union REGS rg;
    int i;
    rg.h.ah = 0;
    rg.h.al = g_vmode;
    int86(0x10, &rg, &rg);
    if (g_vmode == 0x13) {
        reg_out(0x3c4, 4, g_vregs[1]);
        reg_out(0x3d4, 0x14, g_vregs[4]);
        reg_out(0x3d4, 0x17, g_vregs[5]);
        reg_out(0x3ce, 5, g_vregs[6]);
        reg_out(0x3ce, 6, g_vregs[7]);
        reg_out(0x3d4, 0x0c, g_vregs[2]);
        reg_out(0x3d4, 0x0d, g_vregs[3]);
        /* all four planes, so an unchained caller gets a clear 256 KB too */
        reg_out(0x3c4, 2, 0x0f);
        memset((void _far *)MK_FP(0xa000, 0), 0, 0xffffu);
        *(uint8_t _far *)MK_FP(0xa000, 0xffff) = 0;
        reg_out(0x3c4, 2, g_vregs[0]);
    }
    outp(0x3c8, 0);
    for (i = 0; i < 768; i++)
        outp(0x3c9, g_vdac[i]);
}

/* the 256 DEFAULT.PAL triples to the DAC: port 3C8h index 0, then 768 bytes
 * to 3C9h, raw 6-bit values */
static void load_dac(void)
{
    int i;
    outp(0x3c8, 0);
    for (i = 0; i < 768; i++)
        outp(0x3c9, (unsigned)(g_pal[i] & 0x3fu));
}

static void fb_to_vram(void)
{
    memcpy((void _far *)MK_FP(0xa000, 0), g_fb, FB_SIZE);
}

/* int 16h AH=0: key = AL when AL is nonzero and not E0h, else AX & FF00h */
static unsigned read_key(void)
{
    union REGS rg;
    rg.h.ah = 0;
    int86(0x16, &rg, &rg);
    if (rg.h.al != 0 && rg.h.al != 0xe0)
        return rg.h.al;
    return (unsigned)(rg.x.ax & 0xff00u);
}

#endif /* __WATCOMC__ */

static void start_state(void)
{
    memset(&g_state, 0, sizeof g_state);
    g_state.screen = S_TEAM;
    g_state.seed = 1;
    blank_form(&g_state.form);
}

int main(int argc, char **argv)
{
    char deflg[LG_PATH_MAX], lg[9];
    const char *league = NULL;
    const char *anms = DEF_ANMS;
    const char *font_dir = NULL;
    const uint8_t *keys = NULL, *raw_path = NULL;
    int have_fonts, raw_mode = 0, i, npos = 0;

    strcpy(g_cteam, DEF_CTEAM);

#ifdef __WATCOMC__
    _harderr(_hard_err_handler);
#endif

    for (i = 1; i < argc; i++) {
        const uint8_t *v;
        if ((v = arg_switch((const uint8_t *)argv[i], "keys")) != NULL) {
            keys = v;
        } else if ((v = arg_switch((const uint8_t *)argv[i], "raw")) != NULL) {
            raw_path = v;
            raw_mode = 1;
        } else if ((v = arg_switch((const uint8_t *)argv[i], "cteam")) != NULL) {
            if (strlen((const char *)v) >= sizeof g_cteam)
                return usage();
            strcpy(g_cteam, (const char *)v);
        } else if (argv[i][0] == '/' && !(DIR_SEP == '/' && strchr(argv[i] + 1, '/')
                                          != NULL)) {
            return usage();
        } else if (npos == 0) {
            league = argv[i];
            npos++;
        } else if (npos == 1) {
            font_dir = argv[i];
            npos++;
        } else if (npos == 2) {
            anms = argv[i];
            npos++;
        } else {
            return usage();
        }
    }
    if (league == NULL) {
        /* no LEAGUE_DIR: the current league's dir (C16.3) */
        lg_current(".", lg);
        if (!lg_path(deflg, LG_PATH_MAX, LG_DIR, lg, DIR_SEP))
            return 2;
        league = deflg;
    }

#ifndef __WATCOMC__
    /* the host binary without /RAW prints usage and exits 2 (before the
     * font check: the host never has a video mode to touch) */
    if (!raw_mode)
        return usage();
#endif

    /* MAIN.FNT or BOLD.FNT missing or failing the parse_fnt length check:
     * print the message and exit 2 without touching the video mode */
    have_fonts = load_fonts_probe(font_dir, font_dir != NULL);
    if (!have_fonts) {
        fprintf(stderr, "CREATE: FONTS NOT FOUND\n");
        return 2;
    }
    if (strlen(league) >= sizeof g_lgdir || strlen(anms) >= sizeof g_anms)
        return 2;
    strcpy(g_lgdir, league);
    strcpy(g_anms, anms);
    load_teams(league);
    load_faces(anms);
    start_state();
    g_saved = 0;
    if (keys != NULL)
        parse_keys(keys);

    if (raw_mode) {
        /* /RAW: after the keys, render once and write the 64000 B framebuffer;
         * never touch video, keyboard or palette in this mode */
        FILE *f;
        render(&g_state);
        f = fopen((const char *)raw_path, "wb");
        if (!f)
            return 2;
        if (fwrite(g_fb, 1, FB_SIZE, f) != FB_SIZE) {
            fclose(f);
            remove((const char *)raw_path);
            return 2;
        }
        if (fclose(f) != 0)
            return 2;
        control_return();
        return 0;
    }
#ifdef __WATCOMC__
    {
        int quit = 0;
        save_video();
        init_vga_mode13();
        load_dac();
        render(&g_state);
        fb_to_vram();
        while (!quit) {
            unsigned k = read_key();
            State prev = g_state;
            int exit_flag;
            g_saved = 0;
            exit_flag = step(&g_state, (int32_t)k);
            if (exit_flag) {
                restore_video();
                control_return();
                quit = 1;
            } else if (memcmp(&prev, &g_state, sizeof g_state) != 0 || g_saved) {
                /* render only after a key changed the state or a save */
                render(&g_state);
                fb_to_vram();
            }
        }
        return 0;
    }
#endif
}
