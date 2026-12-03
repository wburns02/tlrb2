/* CREATE TEAM (C72b): C port of tools/m4/create_team.py, the REPLACE A TEAM contract of
 * notes/C72_CREATE_TEAM.md (revisions K1, K2, K2b). Host binary create_team_host (gcc, parity tests)
 * and the DOS program CTEAM.EXE (OpenWatcom), both built by build_create_team.py from this file.
 *
 * rosters.c is included under a renamed main, so depth_rebuild (form NULL), the pool helpers, the
 * xorshift16 generator, scan_dir and the TEAMID.DAT and MAJ offsets have one implementation. The
 * rookie name tables come from rookie_names.h (generated from rookies.py).
 *
 * usage: create_team_host LEAGUE_DIR SEED L SLOT NAME ABBR STADIUM MAIN ACCENT [ANMS_DIR]
 * stdout: one line, "ok STEM ID SLOT LEAGUE" or a status word (no-league, bad-form, no-team,
 * season-under-way, no-stem, no-id, pool). Exit 0 ok, 1 any other status, 2 usage error (usage on
 * stderr, nothing on stdout) or a failed write (message on stderr). Nothing is written unless the
 * status is ok. Write order: new V20, TEAMID.DAT, the MAJ, then the changed pool files.
 *
 * C89 for the DOS build: declarations first in each block, no // comments, no VLAs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define main rosters_main
#include "../rosters_c/rosters.c"
#undef main

#include "rookie_names.h"

/* ---------------- constants (create_team.py, rookies.py) ---------------- */

#define CT_HDR       V20_HDR            /* 295 B team header */
#define CT_REC       V20_REC            /* 143 B player record */
#define CT_IMAGE     V20_SIZE           /* 11735 B: header + 80 records */
#define CT_ROSTER    40                 /* records 0..39; the season twin of slot s is s + 40 */
#define CT_PITCH     16                 /* slots 0..15 are pitchers, 16..39 batters */
#define CT_DAY_OFF   0x20a              /* MAJ day byte */
#define CT_MAJ_MIN   (TI_S_NL + TI_O_STEM + 8L * TI_SLOTS)   /* create_team MAJ_MIN_LEN, 30755 */
#define CT_FACE_MAX  981                /* rookies.FACE_TABLE_MAX */
#define CT_BIG       100000000L         /* decimal parse saturates here: matches no team */
#define CT_YEAR_DEF  123                /* create.DEFAULT_YEAR_BYTE */

enum {
    CT_OK,
    CT_NO_LEAGUE,
    CT_BAD_FORM,
    CT_NO_TEAM,
    CT_SEASON,
    CT_NO_STEM,
    CT_NO_ID,
    CT_POOL,
    CT_IO
};

static const char *const CT_WORDS[] = {
    "ok", "no-league", "bad-form", "no-team", "season-under-way", "no-stem", "no-id", "pool", "io"
};

/* the replaced team (L, slot), the new name, abbreviation and stadium stem, the 2 ramps (8 (r,g,b)
 * shades each, the 6 bit values already masked). ok = 0 when an argument could not be read. */
typedef struct {
    int ok;
    long L, slot;
    const char *name, *abbr, *stadium;
    uint8_t main[24], accent[24];
} CtForm;

typedef struct {
    char stem[12];
    long id, slot, L;
} CtOut;

/* a pool file: its name in the league dir (the one found, else POOLn.V20), its image when used */
typedef struct {
    char name[32];
    uint8_t *img;
    int changed;
} CtPool;

static Team ct_team;                       /* depth_rebuild reads img and part only */
static int ct_face_n;                      /* rookies.load_faces: n faces ... */
static uint8_t ct_face_grp[CT_FACE_MAX];   /* ... and the group flag of each (bit 0) */
static uint8_t ct_tab[TI_TABLE_SIZE];      /* TEAMID.DAT as read (when it is 256 B) */
static uint8_t ct_newtab[TI_TABLE_SIZE];   /* the table as written */

/* ---------------- text and number fields ---------------- */

static int ct_upper(int c)
{
    return (c >= 'a' && c <= 'z') ? c - 32 : c;
}

/* p (width bytes, NUL ended) equals s ignoring ASCII case, both ending together */
static int ct_field_ci(const uint8_t *p, int width, const char *s)
{
    int i = 0;
    while (i < width && p[i]) {
        if (s[i] == 0 || ti_lower(p[i]) != ti_lower((unsigned char)s[i]))
            return 0;
        i++;
    }
    return s[i] == 0;
}

/* a TEAMID.DAT entry (8 B) equals s: trailing NULs ignored, the rest exact (ASCII case ignored) */
static int ct_entry_eq(const uint8_t *e, const char *s)
{
    int n = ti_trim(e, 8);
    return strlen(s) == (size_t)n && ti_same_ci(e, (const uint8_t *)s, n);
}

/* ASCII upper case compare of a directory entry name with want (want is upper case) */
static int ct_same_upper(const char *name, const char *want)
{
    size_t i = 0;
    for (; name[i] && want[i]; i++)
        if (ct_upper((unsigned char)name[i]) != (unsigned char)want[i])
            return 0;
    return name[i] == 0 && want[i] == 0;
}

/* name: 1..13 chars of A-Z, space and dot, not all spaces (create_team NAME_RE and strip) */
static int ct_name_ok(const char *s)
{
    size_t n = strlen(s), i;
    int letters = 0;
    if (n < 1 || n > 13)
        return 0;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if ((c >= 'A' && c <= 'Z') || c == '.')
            letters = 1;
        else if (c != ' ')
            return 0;
    }
    return letters;
}

/* abbreviation: 2..3 chars of A-Z */
static int ct_abbr_ok(const char *s)
{
    size_t n = strlen(s), i;
    if (n < 2 || n > 3)
        return 0;
    for (i = 0; i < n; i++)
        if (s[i] < 'A' || s[i] > 'Z')
            return 0;
    return 1;
}

/* stadium stem: 1..8 chars of A-Z, a-z, 0-9 */
static int ct_stadium_ok(const char *s)
{
    size_t n = strlen(s), i;
    if (n < 1 || n > 8)
        return 0;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return 0;
    }
    return 1;
}

static int ct_form_ok(const CtForm *f)
{
    return f->ok && ct_name_ok(f->name) && ct_abbr_ok(f->abbr) && ct_stadium_ok(f->stadium);
}

/* [+-]digits of the whole string, the magnitude saturated at CT_BIG */
static int ct_parse_big(const char *s, long *out)
{
    size_t i = 0, n = strlen(s);
    int neg = 0;
    long m = 0;
    if (n > 0 && (s[0] == '+' || s[0] == '-')) {
        neg = (s[0] == '-');
        i = 1;
    }
    if (i >= n)
        return 0;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        if (m < CT_BIG)
            m = m * 10 + (s[i] - '0');
    }
    *out = neg ? -m : m;
    return 1;
}

/* [+-]digits of the first n chars, the value taken mod (mask + 1) as Python's int & mask (mask 63 for
 * the colours, 0xffff for the seed; a negative value gives the two's complement low bits) */
static int ct_parse_mask(const char *s, size_t n, long mask, long *out)
{
    size_t i = 0;
    int neg = 0;
    long m = 0;
    if (n > 0 && (s[0] == '+' || s[0] == '-')) {
        neg = (s[0] == '-');
        i = 1;
    }
    if (i >= n)
        return 0;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        m = (m * 10 + (s[i] - '0')) & mask;
    }
    if (neg)
        m = (mask + 1 - m) & mask;
    *out = m;
    return 1;
}

/* 24 comma separated ints, each masked to 6 bits: 8 (r,g,b) shades */
static int ct_parse_ramp(const char *s, uint8_t *out)
{
    int count = 0;
    const char *start = s;
    for (;;) {
        const char *end = start;
        long v;
        while (*end && *end != ',')
            end++;
        if (count == 24 || !ct_parse_mask(start, (size_t)(end - start), 63L, &v))
            return 0;
        out[count++] = (uint8_t)v;
        if (*end == 0)
            break;
        start = end + 1;
    }
    return count == 24;
}

/* ---------------- files ---------------- */

/* one directory entry against want: with smallest = 0 the first match in directory order is kept (the
 * find_upper rule), with smallest = 1 the smallest name (the sorted() rule of table_path) */
static void ct_take(const char *name, const char *want, int smallest, char *out, size_t cap, int *found)
{
    if (!ct_same_upper(name, want))
        return;
    if (*found && (!smallest || strcmp(name, out) >= 0))
        return;
    if (fit_copy(out, cap, name))
        *found = 1;
}

/* the entry of dir (any case, any kind) whose ASCII upper case name equals want; its real name goes to out */
#ifdef __WATCOMC__

static int ct_find(const char *dir, const char *want, int smallest, char *out, size_t cap)
{
    static char pat[280];
    struct find_t ft;
    int dir_len = (int)strlen(dir), found = 0;
    if (dir_len + 6 >= (int)sizeof pat)
        return 0;
    memcpy(pat, dir, (size_t)dir_len);
    if (dir_len > 0 && pat[dir_len - 1] != '\\' && pat[dir_len - 1] != '/')
        pat[dir_len++] = '\\';
    strcpy(pat + dir_len, "*.*");
    if (_dos_findfirst(pat, _A_NORMAL, &ft) != 0)
        return 0;
    do {
        ct_take(ft.name, want, smallest, out, cap, &found);
    } while (_dos_findnext(&ft) == 0);
    return found;
}

#else

static int ct_find(const char *dir, const char *want, int smallest, char *out, size_t cap)
{
    DIR *dirp = opendir(dir);
    struct dirent *de;
    int found = 0;
    if (!dirp)
        return 0;
    while ((de = readdir(dirp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        ct_take(de->d_name, want, smallest, out, cap, &found);
    }
    closedir(dirp);
    return found;
}

#endif

/* v20.v20_path: <STEM>.V20 of dir in any case. stem is slen bytes, 1..8, with no NUL, slash, backslash or
 * colon. 1 when found, the real name in out. */
static int ct_v20_find(const char *dir, const char *stem, int slen, char *out, size_t cap)
{
    char want[16];
    int i;
    if (slen < 1 || slen > 8)
        return 0;
    for (i = 0; i < slen; i++) {
        int c = (unsigned char)stem[i];
        if (c == 0 || c == '/' || c == '\\' || c == ':')
            return 0;
        want[i] = (char)ct_upper(c);
    }
    strcpy(want + slen, ".V20");
    return ct_find(dir, want, 0, out, cap);
}

/* create.pool_path: the POOLn file of dir (any case), else the plain POOLn.V20 name */
static void ct_pool_name(const char *dir, int n, char *out)
{
    char stem[16];
    sprintf(stem, "POOL%d", n);
    if (!ct_v20_find(dir, stem, 5, out, 32))
        sprintf(out, "POOL%d.V20", n);
}

/* the first *.MAJ of dir in glob order (sorted, hidden names skipped): its real name in out */
static int ct_find_maj(const char *dir, char *out, size_t cap)
{
    int n = scan_dir(dir, ".MAJ", g_scan), i;
    for (i = 0; i < n; i++) {
        if (g_scan[i][0] == '.')
            continue;
        return ct_find(dir, g_scan[i], 0, out, cap);
    }
    return 0;
}

/* the size of path in *size; 0 when it cannot be opened */
static int ct_file_size(const char *path, long *size)
{
    FILE *fp = fopen(path, "rb");
    long n;
    if (!fp)
        return 0;
    n = (fseek(fp, 0L, SEEK_END) == 0) ? ftell(fp) : -1L;
    fclose(fp);
    if (n < 0)
        return 0;
    *size = n;
    return 1;
}

/* the first cap bytes of path into buf (the caller zeroes it); the count, or -1 when it cannot be opened */
static long ct_read(const char *path, uint8_t *buf, long cap)
{
    FILE *fp = fopen(path, "rb");
    size_t got;
    if (!fp)
        return -1;
    got = fread(buf, 1, (size_t)cap, fp);
    fclose(fp);
    return (long)got;
}

/* a whole file in a new buffer, its length in *len; NULL on any failure */
static uint8_t *ct_load_whole(const char *path, long *len)
{
    long size;
    uint8_t *buf;
    if (!ct_file_size(path, &size))
        return NULL;
    buf = (uint8_t *)malloc((size_t)size + 1);
    if (!buf)
        return NULL;
    if (ct_read(path, buf, size) != size) {
        free(buf);
        return NULL;
    }
    *len = size;
    return buf;
}

/* TEAMID.DAT of dir (any case): tabname gets the real name (TEAMID.DAT when missing). Returns 1 when the
 * file is exactly 256 B, and then tab holds it. */
static int ct_load_table(const char *dir, char *tabname, size_t cap, uint8_t *tab)
{
    char path[512];
    long size;
    if (!ct_find(dir, "TEAMID.DAT", 1, tabname, cap))
        strcpy(tabname, "TEAMID.DAT");
    if (!path_join(path, sizeof path, dir, tabname))
        return 0;
    if (!ct_file_size(path, &size) || size != TI_TABLE_SIZE)
        return 0;
    return ct_read(path, tab, TI_TABLE_SIZE) == TI_TABLE_SIZE;
}

/* 1 when the whole buffer was written */
static int ct_write(const char *path, const uint8_t *buf, long n)
{
    FILE *fp = fopen(path, "wb");
    size_t put = 0;
    int ok;
    if (!fp)
        return 0;
    if (n > 0)
        put = fwrite(buf, 1, (size_t)n, fp);
    ok = (fclose(fp) == 0) && put == (size_t)n;
    return ok;
}

/* ---------------- rookies (rookies.py: load_faces, RookieGen.make, draw for draw) ---------------- */

static int ct_dbyte(void)
{
    return rng_draw() & 0xff;
}

static void ct_put16(uint8_t *rec, int off, int v)
{
    rec[off] = (uint8_t)(v & 0xff);
    rec[off + 1] = (uint8_t)((v >> 8) & 0xff);
}

static void ct_nib_hi(uint8_t *p, int v)
{
    *p = (uint8_t)((*p & 0x0f) | ((v & 0x0f) << 4));
}

static void ct_nib_lo(uint8_t *p, int v)
{
    *p = (uint8_t)((*p & 0xf0) | (v & 0x0f));
}

/* rookies._c4_rating: 3 + draw % 5 + bonus, clamped to 1..cap */
static int ct_rating(int bonus, int cap)
{
    int v = 3 + (ct_dbyte() % 5) + bonus;
    if (v > cap)
        v = cap;
    if (v < 1)
        v = 1;
    return v;
}

/* rookies.load_faces(anms_dir): the 30 stock faces unless PORTRAIT.ANM and FACEGRP.DAT in anms give a
 * table (any other case, a missing or short file included, gives the stock table) */
static void ct_load_faces(const char *anms)
{
    static const int STOCK[9] = { 3, 4, 16, 18, 20, 21, 22, 25, 27 };
    char path[512];
    uint8_t head[2], data[CT_FACE_MAX + 1];
    FILE *fp;
    size_t got;
    long c, length, n;
    int i;

    ct_face_n = 30;
    for (i = 0; i < 30; i++)
        ct_face_grp[i] = 0;
    for (i = 0; i < 9; i++)
        ct_face_grp[STOCK[i]] = 1;
    if (!anms)
        return;
    if (!path_join(path, sizeof path, anms, "PORTRAIT.ANM"))
        return;
    fp = fopen(path, "rb");
    if (!fp)
        return;
    got = fread(head, 1, 2, fp);
    fclose(fp);
    if (got < 2)
        return;
    c = head[0] | (head[1] << 8);
    if (!path_join(path, sizeof path, anms, "FACEGRP.DAT"))
        return;
    fp = fopen(path, "rb");
    if (!fp)
        return;
    got = fread(data, 1, CT_FACE_MAX + 1, fp);
    fclose(fp);
    length = (long)got;
    if (length < 30 || length > CT_FACE_MAX)
        return;
    n = length < c ? length : c;
    if (n < 30)
        return;
    ct_face_n = (int)n;
    for (i = 0; i < (int)n; i++)
        ct_face_grp[i] = (uint8_t)(data[i] & 1);
}

/* RookieGen.make(position, season_year) into rec (143 B) */
static void ct_make(uint8_t *rec, int pos, int year)
{
    static const int AGE_CHOICES[6] = { 18, 19, 20, 21, 22, 23 };
    static const int AGE_WEIGHTS[6] = { 4, 10, 24, 26, 22, 14 };
    static const int POS2_OF[10] = { 0, 1, 2, 11, 12, 11, 10, 10, 10, 9 };
    int i, pick, acc, age, throws_r, swtch, bats, face, flag, exper, consist;
    int left, right, grade, bonus;

    memset(rec, 0, CT_REC);

    /* name: last then first, index = draw & 0xff mod the pool size */
    i = ct_dbyte() % RK_LAST_N;
    memcpy(rec, rk_last[i], 12);
    i = ct_dbyte() % RK_FIRST_N;
    memcpy(rec + 12, rk_first[i], 8);

    /* identity: age by weight (draw % 100), the year byte, exp and games zero */
    pick = rng_draw() % 100;
    acc = 0;
    age = 23;
    for (i = 0; i < 6; i++) {
        acc += AGE_WEIGHTS[i];
        if (pick < acc) {
            age = AGE_CHOICES[i];
            break;
        }
    }
    rec[20] = (uint8_t)age;
    rec[21] = (uint8_t)(year & 0xff);
    rec[22] = 0;
    rec[23] = 0;

    /* throws (draw % 100 < 72 is right) then bats (switch when draw % 100 < 16) */
    throws_r = (rng_draw() % 100) < 72;
    swtch = (rng_draw() % 100) < 16;
    if (throws_r)
        bats = swtch ? 2 : 1;
    else
        bats = swtch ? 2 : 0;
    rec[29] = (uint8_t)((rec[29] & 0xf0) | ((throws_r ? 0x8 : 0) | ((bats & 3) << 1)));

    /* position: pos1 low nibble of byte 31, pos2 high nibble */
    ct_nib_lo(&rec[31], pos & 0x0f);
    ct_nib_hi(&rec[31], pos <= 9 ? POS2_OF[pos] : 0);

    /* portrait: face = draw % n, group flag in byte 29 bit 0 */
    face = rng_draw() % ct_face_n;
    ct_put16(rec, 27, face);
    flag = ct_face_grp[face] & 1;
    if (flag)
        rec[29] |= 0x01;
    else
        rec[29] &= 0xfe;

    /* exper and consist: draw % 4 each */
    exper = rng_draw() % 4;
    consist = rng_draw() % 4;
    ct_nib_hi(&rec[30], exper);
    ct_nib_lo(&rec[30], consist);

    /* stat constants (the WIP blob values) */
    if (pos == 0) {
        ct_put16(rec, 101, 200);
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
        bats = (rec[29] >> 1) & 3;
        if (bats == 2) {
            left = 20;
            right = 20;
        } else if (bats == 0) {
            left = 34;
            right = 6;
        } else {
            left = 4;
            right = 36;
        }
        ct_put16(rec, 37, left);
        ct_put16(rec, 39, right);
    }

    /* C4 ratings: one grade draw, then one draw per rating in the C1 order */
    grade = ct_dbyte();
    if (grade < 154)
        bonus = 0;
    else if (grade < 230)
        bonus = 2;
    else
        bonus = 4;
    if (pos == 0) {
        ct_nib_lo(&rec[134], ct_rating(bonus, 12));    /* control */
        ct_nib_hi(&rec[134], ct_rating(bonus, 12));    /* velocity */
        ct_nib_hi(&rec[135], ct_rating(bonus, 10));    /* endurance */
    } else {
        ct_nib_lo(&rec[74], ct_rating(bonus, 12));     /* power */
        ct_nib_hi(&rec[74], ct_rating(bonus, 12));     /* bunt */
        ct_nib_lo(&rec[75], ct_rating(bonus, 12));     /* hit and run */
        ct_nib_hi(&rec[29], ct_rating(bonus, 12));     /* speed */
        ct_nib_hi(&rec[94], ct_rating(bonus, 12));     /* range */
        ct_nib_lo(&rec[94], ct_rating(bonus, 12));     /* arm */
    }

    /* salary by position */
    ct_put16(rec, 25, pos == 0 ? 255 : 109);
}

/* ---------------- the new team (create_team.py) ---------------- */

/* the season stat bytes of the season twin: statline.SEASON_STAT_BYTES (create.season_half) */
static void ct_zero_season(uint8_t *rec)
{
    int i;
    for (i = 0; i < (int)sizeof SL_SEASON_OFFS; i++)
        rec[SL_SEASON_OFFS[i]] = 0;
}

/* create_team.fill_empty: slots 0..15 pitchers (code 0), 16..25 the BATTER_LADDER codes, 26..39 one draw
 * each (BAT_REM = team_fill.REM_TABLE[8:] by draw % 12). All 14 draws come before the rookies. Each slot gets
 * a rookie in the roster half (with the C11 stat line, sl_fill) and the season twin (record + 40) with the
 * season stats zeroed. */
static void ct_fill(uint8_t *img, int year)
{
    static const int LADDER[10] = { 1, 1, 2, 3, 4, 5, 6, 7, 8, 6 };
    static const int BAT_REM[12] = { 1, 1, 2, 3, 4, 5, 5, 6, 7, 7, 8, 8 };
    int codes[CT_ROSTER];
    uint8_t rookie[CT_REC], twin[CT_REC];
    int i;

    for (i = 0; i < CT_PITCH; i++)
        codes[i] = 0;
    for (i = 0; i < 10; i++)
        codes[CT_PITCH + i] = LADDER[i];
    for (i = CT_PITCH + 10; i < CT_ROSTER; i++)
        codes[i] = BAT_REM[rng_draw() % 12];
    for (i = 0; i < CT_ROSTER; i++) {
        ct_make(rookie, codes[i], year);
        rookie[31] = (uint8_t)((rookie[31] & 0xf0) | (codes[i] & 0x0f));
        sl_fill(rookie);                        /* C11: the line the ratings imply, not the C4 placeholder */
        memcpy(twin, rookie, CT_REC);
        ct_zero_season(twin);
        memcpy(img + CT_HDR + CT_REC * i, rookie, CT_REC);
        memcpy(img + CT_HDR + CT_REC * (i + CT_ROSTER), twin, CT_REC);
    }
}

/* create_team.year_byte: byte 21 of the first named record among records 0..79, else 123 */
static int ct_year_byte(const uint8_t *img)
{
    int r;
    for (r = 0; r < 2 * CT_ROSTER; r++) {
        const uint8_t *rec = img + CT_HDR + CT_REC * r;
        if (rec[0])
            return rec[R_YEAR];
    }
    return CT_YEAR_DEF;
}

/* the header of the new team: the old header with name, abbreviation, stadium, both colour ramps and the
 * record (0 and 0) set as v20.Team does; the 80 records are zeroed by the caller */
static void ct_set_header(uint8_t *img, const CtForm *f)
{
    int i;
    memset(img, 0, 14);
    memcpy(img, f->name, strlen(f->name));
    memset(img + 16, 0, 3);
    memcpy(img + 16, f->abbr, strlen(f->abbr));
    memset(img + 19, 0, 8);
    memcpy(img + 19, f->stadium, strlen(f->stadium));
    for (i = 0; i < 24; i++) {
        img[44 + i] = f->main[i];
        img[68 + i] = f->accent[i];
    }
    img[38] = 0;
    img[39] = 0;
}

/* create_team._plan_pools: the pool files in POOL1..4 order (a file of the wrong size is skipped, a missing
 * one starts as pool_blank(old)), then every named roster slot of old goes to the lowest free slot of its
 * type (pitchers 0..15, batters 16..39) of the first pool with room. CT_POOL when they do not all fit.
 * The pools that took a player are marked changed. */
static int ct_plan_pools(const char *dir, const uint8_t *old, CtPool *pl, int *npl)
{
    char path[512];
    long size;
    int n, k = 0, s, t, ps, first, last, done;

    for (n = 1; n <= 4; n++) {
        ct_pool_name(dir, n, pl[k].name);
        if (!path_join(path, sizeof path, dir, pl[k].name))
            return CT_IO;
        if (ct_file_size(path, &size)) {
            if (size != CT_IMAGE)
                continue;
            pl[k].img = (uint8_t *)malloc(CT_IMAGE);
            if (!pl[k].img)
                return CT_IO;
            memset(pl[k].img, 0, CT_IMAGE);
            if (ct_read(path, pl[k].img, CT_IMAGE) != CT_IMAGE)
                return CT_IO;
        } else {
            pl[k].img = pool_blank_new(old);
            if (!pl[k].img)
                return CT_IO;
        }
        pl[k].changed = 0;
        k++;
    }
    *npl = k;

    for (s = 0; s < CT_ROSTER; s++) {
        if (!old[CT_HDR + CT_REC * s])
            continue;
        first = s < CT_PITCH ? 0 : CT_PITCH;
        last = s < CT_PITCH ? CT_PITCH : CT_ROSTER;
        done = 0;
        for (t = 0; t < k && !done; t++) {
            for (ps = first; ps < last && !done; ps++) {
                if (!pl[t].img[CT_HDR + CT_REC * ps]) {
                    uint8_t pair[2 * CT_REC];
                    memcpy(pair, old + CT_HDR + CT_REC * s, CT_REC);
                    memcpy(pair + CT_REC, old + CT_HDR + CT_REC * (s + CT_ROSTER), CT_REC);
                    write_pair(pl[t].img, ps, pair);
                    write_pool_years(pl[t].img, ps, 0);
                    pl[t].changed = 1;
                    done = 1;
                }
            }
        }
        if (!done)
            return CT_POOL;
    }
    return CT_OK;
}

/* create_team.create_team: the status (CT_*) and, for CT_OK, the result in out. Every check runs before any
 * write; the writes follow the contract order. */
static int ct_create(const char *dir, const CtForm *f, long seed, const char *anms, CtOut *out)
{
    TiTeam teams[TI_MAX_TEAMS];
    CtPool pools[4];
    uint8_t *maj = NULL, *old = NULL, *img = NULL;
    char majname[32], oldname[32], tabname[32], scratch[32], cand[16], stem[12], newv20[16];
    char path[512];
    long majlen = 0, S, n0, a0, t0, slen, L, slot;
    int status = CT_OK, nt, tgt = -1, i, k = -1, n, found, used, lo, hi, tab_ok, year;
    int npool = 0, p;

    for (p = 0; p < 4; p++)
        pools[p].img = NULL;

    /* no-league: the first *.MAJ, read whole, at least MAJ_MIN_LEN */
    if (!ct_find_maj(dir, majname, sizeof majname) || !path_join(path, sizeof path, dir, majname)) {
        status = CT_NO_LEAGUE;
        goto done;
    }
    maj = ct_load_whole(path, &majlen);
    if (!maj || majlen < CT_MAJ_MIN) {
        status = CT_NO_LEAGUE;
        goto done;
    }

    /* bad-form */
    if (!ct_form_ok(f)) {
        status = CT_BAD_FORM;
        goto done;
    }

    /* no-team: the replaced team, its V20 must exist */
    nt = ti_maj_teams(maj, majlen, teams);
    for (i = 0; i < nt; i++)
        if ((long)teams[i].L == f->L && (long)teams[i].slot == f->slot)
            tgt = i;
    if (tgt < 0) {
        status = CT_NO_TEAM;
        goto done;
    }
    L = teams[tgt].L;
    slot = teams[tgt].slot;
    slen = ti_trim(teams[tgt].stem, 8);
    if (!ct_v20_find(dir, (const char *)teams[tgt].stem, (int)slen, oldname, sizeof oldname)) {
        status = CT_NO_TEAM;
        goto done;
    }

    /* bad-form: the name or abbreviation of any MAJ team, the replaced one included */
    for (i = 0; i < nt; i++) {
        S = ti_league_s(teams[i].L);
        if (ct_field_ci(maj + S + TI_O_NAMES + 16L * teams[i].slot, 16, f->name)
            || ct_field_ci(maj + S + TI_O_ABBR + 3L * teams[i].slot, 3, f->abbr)) {
            status = CT_BAD_FORM;
            goto done;
        }
    }

    /* season-under-way: the MAJ day byte must be 0, 7 or 0xf3 */
    if (maj[CT_DAY_OFF] != 0 && maj[CT_DAY_OFF] != 7 && maj[CT_DAY_OFF] != 0xf3) {
        status = CT_SEASON;
        goto done;
    }

    /* the stable id table: the league's TEAMID.DAT when it is 256 B, else make_table of the MAJ as it is */
    tab_ok = ct_load_table(dir, tabname, sizeof tabname, ct_tab);

    /* no-stem: the first clasXlYN free by MAJ, table and V20 (any case) */
    found = 0;
    for (n = 1; n <= 9 && !found; n++) {
        sprintf(cand, "clas%cl%c%d", L == 0 ? 'a' : 'n', slot < 8 ? 'e' : 'w', n);
        used = 0;
        for (i = 0; i < nt && !used; i++)
            if (ct_field_ci(teams[i].stem, 8, cand))
                used = 1;
        for (i = 0; i < 32 && tab_ok && !used; i++)
            if (ct_tab[8 * i] != 0 && ct_entry_eq(ct_tab + 8 * i, cand))
                used = 1;
        if (!used && ct_v20_find(dir, cand, 8, scratch, sizeof scratch))
            used = 1;
        if (!used) {
            strcpy(stem, cand);
            found = 1;
        }
    }
    if (!found) {
        status = CT_NO_STEM;
        goto done;
    }

    /* no-id: the lowest unused entry of the league's half (AL 0..15, NL 16..29) */
    if (tab_ok)
        memcpy(ct_newtab, ct_tab, TI_TABLE_SIZE);
    else
        ti_make_table(maj, majlen, ct_newtab);
    lo = L == 0 ? 0 : 16;
    hi = L == 0 ? 16 : 30;
    for (i = lo; i < hi && k < 0; i++)
        if (ct_newtab[8 * i] == 0)
            k = i;
    if (k < 0) {
        status = CT_NO_ID;
        goto done;
    }

    /* the old team's image: the year byte, the pools */
    old = (uint8_t *)malloc(CT_IMAGE);
    if (!old) {
        status = CT_IO;
        goto done;
    }
    memset(old, 0, CT_IMAGE);
    if (!path_join(path, sizeof path, dir, oldname) || ct_read(path, old, CT_IMAGE) < 0) {
        status = CT_IO;
        goto done;
    }
    year = ct_year_byte(old);
    status = ct_plan_pools(dir, old, pools, &npool);
    if (status != CT_OK)
        goto done;

    /* the new image: header, zeroed records, rookies, header lists */
    img = (uint8_t *)malloc(CT_IMAGE);
    if (!img) {
        status = CT_IO;
        goto done;
    }
    memcpy(img, old, CT_IMAGE);
    memset(img + CT_HDR, 0, CT_IMAGE - CT_HDR);
    ct_set_header(img, f);
    g_rng = (uint16_t)(seed & 0xffffL);
    ct_load_faces(anms);
    ct_fill(img, year);
    ct_team.img = img;
    depth_rebuild(&ct_team, NULL);

    /* the stem and the id go into the table; the MAJ slot entry takes the new name, abbreviation, stem */
    memset(ct_newtab + 8 * k, 0, 8);
    memcpy(ct_newtab + 8 * k, stem, strlen(stem));
    S = ti_league_s(L);
    n0 = S + TI_O_NAMES + 16L * slot;
    a0 = S + TI_O_ABBR + 3L * slot;
    t0 = S + TI_O_STEM + 8L * slot;
    memset(maj + n0, 0, 16);
    memcpy(maj + n0, f->name, strlen(f->name));
    memset(maj + a0, 0, 3);
    memcpy(maj + a0, f->abbr, strlen(f->abbr));
    memset(maj + t0, 0, 8);
    memcpy(maj + t0, stem, strlen(stem));

    /* writes: new V20 (upper case name), TEAMID.DAT, the MAJ, the changed pools */
    for (i = 0; stem[i]; i++)
        newv20[i] = (char)ct_upper((unsigned char)stem[i]);
    strcpy(newv20 + strlen(stem), ".V20");
    if (!path_join(path, sizeof path, dir, newv20) || !ct_write(path, img, CT_IMAGE)) {
        status = CT_IO;
        goto done;
    }
    if (!path_join(path, sizeof path, dir, tabname) || !ct_write(path, ct_newtab, TI_TABLE_SIZE)) {
        status = CT_IO;
        goto done;
    }
    if (!path_join(path, sizeof path, dir, majname) || !ct_write(path, maj, majlen)) {
        status = CT_IO;
        goto done;
    }
    for (p = 0; p < npool; p++) {
        if (!pools[p].changed)
            continue;
        if (!path_join(path, sizeof path, dir, pools[p].name) || !ct_write(path, pools[p].img, CT_IMAGE)) {
            status = CT_IO;
            goto done;
        }
    }

    strcpy(out->stem, stem);
    out->id = k;
    out->slot = slot;
    out->L = L;

done:
    free(maj);
    free(old);
    free(img);
    for (p = 0; p < 4; p++)
        free(pools[p].img);
    return status;
}

static void ct_usage(void)
{
    fprintf(stderr, "usage: create_team_host LEAGUE_DIR SEED L SLOT NAME ABBR STADIUM "
                    "MAIN ACCENT [ANMS_DIR]\n"
                    "   or: create_team_host @ARGFILE (the arguments one per line)\n");
}

/* C72d: real DOS caps a command line at about 123 bytes through system(), and the full argument
 * list is over 200 (two 24 value ramps), so CREATE passes the arguments in a file: "@PATH" is the
 * only argument and each line of the file is one argument (the list above, LF or CRLF ended).
 * Returns the argc (the program name is argument 0), or -1 on a read error, a file over
 * CT_ARGS_BYTES, or more than CT_ARGS_MAX arguments. */
#define CT_ARGS_BYTES 1024
#define CT_ARGS_MAX 12
static char ct_argbuf[CT_ARGS_BYTES + 1];
static char *ct_argvec[CT_ARGS_MAX + 1];

static int ct_load_args(const char *path)
{
    FILE *fh = fopen(path, "rb");
    size_t n, i, start = 0;
    int argc = 1;

    if (fh == NULL)
        return -1;
    n = fread(ct_argbuf, 1, CT_ARGS_BYTES + 1, fh);
    fclose(fh);
    if (n > CT_ARGS_BYTES)
        return -1;
    ct_argvec[0] = (char *)"create_team";
    for (i = 0; i < n; i++) {
        if (ct_argbuf[i] != '\n')
            continue;
        if (argc >= CT_ARGS_MAX)
            return -1;
        ct_argbuf[i] = 0;
        if (i > start && ct_argbuf[i - 1] == '\r')
            ct_argbuf[i - 1] = 0;
        ct_argvec[argc++] = ct_argbuf + start;
        start = i + 1;
    }
    if (start < n) {            /* a last line without a line end */
        if (argc >= CT_ARGS_MAX)
            return -1;
        ct_argbuf[n] = 0;
        ct_argvec[argc++] = ct_argbuf + start;
    }
    return argc;
}

int main(int argc, char **argv)
{
    CtForm f;
    CtOut out;
    long seed = 0;
    const char *anms = NULL;
    int st;

    if (argc == 2 && argv[1][0] == '@') {
        argc = ct_load_args(argv[1] + 1);
        argv = ct_argvec;
    }
    if (argc != 10 && argc != 11) {
        ct_usage();
        return 2;
    }
    if (!ct_parse_mask(argv[2], strlen(argv[2]), 0xffffL, &seed)) {
        ct_usage();
        return 2;
    }
    f.ok = 1;
    if (!ct_parse_big(argv[3], &f.L))
        f.ok = 0;
    if (!ct_parse_big(argv[4], &f.slot))
        f.ok = 0;
    f.name = argv[5];
    f.abbr = argv[6];
    f.stadium = argv[7];
    if (!ct_parse_ramp(argv[8], f.main))
        f.ok = 0;
    if (!ct_parse_ramp(argv[9], f.accent))
        f.ok = 0;
    if (argc == 11)
        anms = argv[10];

    st = ct_create(argv[1], &f, seed, anms, &out);
    if (st == CT_IO) {
        fprintf(stderr, "create_team_host: could not read or write files in %s\n", argv[1]);
        return 2;
    }
    if (st == CT_OK) {
        printf("ok %s %ld %ld %ld\n", out.stem, out.id, out.slot, out.L);
        return 0;
    }
    printf("%s\n", CT_WORDS[st]);
    return 1;
}
