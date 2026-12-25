/* lv_cube.h: ML/LUTS/ .cube files -> LiveView preview approximation (included by lv_lut.c).
 *
 * The preview path offers a 7-segment tone curve (Apollon w72..w85) and a chroma gain
 * (Apollon w40/w41), not a 3D LUT. From a .cube we take:
 *   - tone curve: the LUT's gray axis at 8 knots,
 *   - saturation: the average chroma gain of the LUT around gray (3 levels x 4 directions).
 * Hue-dependent changes (e.g. teal / orange) cannot be shown.
 *
 * Input model: the curve input u (0..1535) is mapped through Canon's own contrast-0 curve
 * (measured, LVLUT5) to a Rec709-like display value d. For log LUTs, d is linearised
 * (inverse Rec709, above d = 0.5 smoothly extended to 2.0 at d = 1: Canon's white is the sensor
 * clip, ~3.5 stops over mid gray, not scene 1.0) and log-encoded. All of that is constant per knot, so it is precomputed
 * (tools: scratch consts.py, 2026-12-10); the camera only does trilinear LUT lookups in
 * integer math, once per LUT selection. */

#define LT_COUNT 5
static const char * const lt_names[LT_COUNT] = { "Rec709", "C-Log", "LogC", "S-Log3", "Apple Log" };

/* curve input knots (u) and Canon contrast-0 display values there: 0,416,660,844,956,988,1008,1023 */
static const int lv_u[8] = { 0, 118, 252, 480, 828, 1050, 1259, 1535 };

/* LUT input (q12) on the gray axis at the 8 knots */
static const int16_t lv_gray_in[LT_COUNT][8] = {
    { 0, 1666, 2643, 3379, 3828, 3956, 4036, 4096 },   /* Rec709 */
    { 299, 1272, 1926, 2542, 2941, 3055, 3126, 3179 },   /* C-Log */
    { 380, 1597, 1997, 2323, 2523, 2579, 2614, 2640 },   /* LogC */
    { 380, 1677, 2089, 2427, 2633, 2692, 2727, 2754 },   /* S-Log3 */
    { 616, 1995, 2454, 2828, 3058, 3123, 3163, 3193 },   /* Apple Log */
};

/* LUT input (q12 RGB) for display gray 0.3 / 0.5 / 0.7 and that gray + 0.05 Cb, -Cb, +Cr, -Cr (BT.709) */
static const int16_t lv_sat_in[LT_COUNT][3][5][3] = {
    { { { 1229, 1229, 1229 }, { 1229, 1190, 1609 }, { 1229, 1267, 849 }, { 1551, 1133, 1229 }, { 906, 1325, 1229 } }, { { 2048, 2048, 2048 }, { 2048, 2010, 2428 }, { 2048, 2086, 1668 }, { 2371, 1952, 2048 }, { 1725, 2144, 2048 } }, { { 2867, 2867, 2867 }, { 2867, 2829, 3247 }, { 2867, 2906, 2487 }, { 3190, 2771, 2867 }, { 2545, 2963, 2867 } } },   /* Rec709 */
    { { { 984, 984, 984 }, { 984, 958, 1235 }, { 984, 1009, 738 }, { 1197, 920, 984 }, { 774, 1047, 984 } }, { { 1515, 1515, 1515 }, { 1515, 1491, 1767 }, { 1515, 1539, 1273 }, { 1727, 1455, 1515 }, { 1311, 1575, 1515 } }, { { 2104, 2104, 2104 }, { 2104, 2073, 2426 }, { 2104, 2135, 1810 }, { 2376, 2027, 2104 }, { 1852, 2183, 2104 } } },   /* C-Log */
    { { { 1381, 1381, 1381 }, { 1381, 1360, 1571 }, { 1381, 1402, 1150 }, { 1545, 1327, 1381 }, { 1188, 1432, 1381 } }, { { 1756, 1756, 1756 }, { 1756, 1741, 1907 }, { 1756, 1771, 1598 }, { 1883, 1718, 1756 }, { 1624, 1793, 1756 } }, { { 2094, 2094, 2094 }, { 2094, 2077, 2264 }, { 2094, 2111, 1931 }, { 2238, 2052, 2094 }, { 1955, 2136, 2094 } } },   /* LogC */
    { { { 1454, 1454, 1454 }, { 1454, 1432, 1651 }, { 1454, 1476, 1217 }, { 1623, 1399, 1454 }, { 1256, 1507, 1454 } }, { { 1841, 1841, 1841 }, { 1841, 1825, 1997 }, { 1841, 1856, 1678 }, { 1972, 1802, 1841 }, { 1704, 1879, 1841 } }, { { 2190, 2190, 2190 }, { 2190, 2173, 2365 }, { 2190, 2207, 2022 }, { 2338, 2147, 2190 }, { 2047, 2234, 2190 } } },   /* S-Log3 */
    { { { 1747, 1747, 1747 }, { 1747, 1722, 1965 }, { 1747, 1771, 1482 }, { 1935, 1685, 1747 }, { 1526, 1806, 1747 } }, { { 2177, 2177, 2177 }, { 2177, 2160, 2350 }, { 2177, 2194, 1996 }, { 2323, 2134, 2177 }, { 2025, 2220, 2177 } }, { { 2566, 2566, 2566 }, { 2566, 2546, 2760 }, { 2566, 2585, 2379 }, { 2730, 2517, 2566 }, { 2406, 2614, 2566 } } },   /* Apple Log */
};

#define CUBE_MAX 48   /* <= 64 (dup bit mask) */
typedef struct { char path[80]; char label[28]; char name[16]; int size; } cube_t;   /* label: TITLE or short name */
static cube_t cubes[CUBE_MAX];
static const char * cube_choices[CUBE_MAX + 1];   /* menu pickbox: "OFF", labels */
static int n_cubes, n_scans;
static volatile int cube_scan_req;           /* menu asks lut_task for a (re)scan */

static CONFIG_INT("lv.lut.file", cube_sel, 0);      /* 0 = OFF, 1..n = ML/LUTS/ file (alphabetical) */
static CONFIG_INT("lv.lut.input", cube_input, 0);   /* 0 = Auto (file name), 1..LT_COUNT = lt_names[i-1] */

/* result, read by the Apollon hook */
static uint32_t cube_curve[14];
static int cube_sat_q8 = 256;
static volatile int cube_ready;                 /* cube_curve / cube_sat_q8 valid for cube_loaded */
static int cube_loaded = -1, cube_loaded_input = -1, cube_type = -1;
static char cube_msg[48] = "";

static int ci_contains(const char * s, const char * sub)
{
    int n = strlen(sub);
    for (; *s; s++)
    {
        int i = 0;
        for (; i < n; i++)
        {
            char a = s[i], b = sub[i];
            if (!a) return 0;
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
        }
        if (i == n) return 1;
    }
    return 0;
}

static int cube_detect_type(const char * name)
{
    if (ci_contains(name, "applelog") || ci_contains(name, "apple log") || ci_contains(name, "apple_log")) return 4;
    if (ci_contains(name, "slog3") || ci_contains(name, "s-log3") || ci_contains(name, "s_log3")) return 3;
    if (ci_contains(name, "logc") || ci_contains(name, "arri")) return 2;
    if (ci_contains(name, "clog") || ci_contains(name, "c-log") || ci_contains(name, "canonlog") ||
        ci_contains(name, "canon log") || ci_contains(name, "canon_log")) return 1;
    return 0;
}

/* returns the extension length (5 ".cube", 4 ".CUB" = 8.3 short name, as Canon's
 * FindFirst lists long names on the 5D3), 0 if not a cube file */
static int ends_with_cube(const char * s)
{
    int l = strlen(s);
    if (l > 5 && ci_contains(s + l - 5, ".cube")) return 5;
    if (l > 4 && ci_contains(s + l - 4, ".cub")) return 4;
    return 0;
}

/* menu label: the file's TITLE line if any, else the short name without "~N"
 * (Canon lists 8.3 names on the 5D3: "TEALOR~5.CUB") */
static void cube_read_title(cube_t * e)
{
    char * t = e->label;
    int n = 0;
    char * buf = fio_malloc(1024);
    FILE * f = buf ? FIO_OpenFile(e->path, O_RDONLY | O_SYNC) : 0;
    if (f)
    {
        int got = FIO_ReadFile(f, buf, 1023);
        FIO_CloseFile(f);
        if (got < 0) got = 0;
        buf[got] = 0;
        for (char * p = buf; *p; )
        {
            char * eol = p; while (*eol && *eol != '\n' && *eol != '\r') eol++;
            if (!strncmp(p, "TITLE", 5))
            {
                char * q = p + 5;
                while (q < eol && (*q == ' ' || *q == '\t' || *q == '"')) q++;
                char * z = eol; while (z > q && (z[-1] == ' ' || z[-1] == '\t' || z[-1] == '"')) z--;
                while (q < z && n < (int) sizeof(e->label) - 1) { char c = *q++; t[n++] = (c >= 32 && c < 127) ? c : ' '; }
                t[n] = 0;
                if (ci_contains(t, "generate")) n = 0;   /* "Generate by Resolve": no real name */
                break;
            }
            if (*p != '#' && !strncmp(p, "LUT_", 4)) break;   /* header over */
            p = *eol ? eol + 1 : eol;
        }
    }
    if (buf) fio_free(buf);
    if (!n)
    {
        const char * s = e->name;
        while (s[n] && s[n] != '~' && n < (int) sizeof(e->label) - 1) { t[n] = (s[n] == '_') ? ' ' : s[n]; n++; }
        while (n > 0 && t[n - 1] == ' ') n--;
        if (!n) { strcpy(t, e->name); n = strlen(t); }
    }
    t[n] = 0;
}

/* Auto input type: from the title, else from the file name */
static int cube_auto_type(const cube_t * e)
{
    int t = cube_detect_type(e->label);
    return t ? t : cube_detect_type(e->name);
}

static void cube_scan(void)
{
    static cube_t old[CUBE_MAX];
    int n_old = n_cubes;
    memcpy(old, cubes, sizeof(old));
    n_cubes = 0;
    n_scans++;
    struct fio_file file;
    struct fio_dirent * dirent = FIO_FindFirstEx("ML/LUTS/", &file);
    if (IS_ERROR(dirent)) return;
    do
    {
        if (n_cubes >= CUBE_MAX) break;
        if (file.mode & ATTR_DIRECTORY) continue;
        if (file.name[0] == '.' || file.name[0] == '_') continue;
        if (!ends_with_cube(file.name) || file.size <= 4096) continue;   /* skip AppleDouble ._ forks */
        cube_t * e = &cubes[n_cubes++];
        snprintf(e->path, sizeof(e->path), "ML/LUTS/%s", file.name);
        e->size = file.size;
        int l = strlen(file.name) - ends_with_cube(file.name);
        if (l > (int) sizeof(e->name) - 1) l = sizeof(e->name) - 1;
        memcpy(e->name, file.name, l);
        e->name[l] = 0;
        e->label[0] = 0;
        for (int k = 0; k < n_old; k++)   /* same file as last scan: keep its title, no re-read */
            if (old[k].size == e->size && !strcmp(old[k].path, e->path)) { memcpy(e->label, old[k].label, sizeof(e->label)); break; }
    }
    while (FIO_FindNextEx(dirent, &file) == 0);
    FIO_FindClose(dirent);
    for (int i = 0; i < n_cubes; i++)
        if (!cubes[i].label[0]) cube_read_title(&cubes[i]);
    /* same label twice (e.g. "Rec709_Kodak_2383.cube" + "Rec709_Kodak_2393.cube" -> REC709~1 / REC709~2,
     * both titled "Generate by Resolve"): show the short names with their ~N */
    uint32_t dup[2] = { 0, 0 };   /* bit per cube (no memset in this module) */
    for (int i = 0; i < n_cubes; i++)
        for (int j = i + 1; j < n_cubes; j++)
            if (!strcmp(cubes[i].label, cubes[j].label)) { dup[i >> 5] |= 1u << (i & 31); dup[j >> 5] |= 1u << (j & 31); }
    for (int i = 0; i < n_cubes; i++)
        if (dup[i >> 5] & (1u << (i & 31))) snprintf(cubes[i].label, sizeof(cubes[i].label), "%s", cubes[i].name);
    for (int i = 0; i < n_cubes - 1; i++)
        for (int j = i + 1; j < n_cubes; j++)
            if (strcmp(cubes[i].label, cubes[j].label) > 0) { cube_t t = cubes[i]; cubes[i] = cubes[j]; cubes[j] = t; }
}

/* parse "1.234" / "-0.5" / "1e-3" into q12 (same rules as mlv_play) */
static const char * parse_q12(const char * p, int * out)
{
    while (*p == ' ' || *p == '\t') p++;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') p++;
    if ((*p < '0' || *p > '9') && *p != '.') return NULL;
    int ip = 0;
    while (*p >= '0' && *p <= '9') { if (ip < 1000) ip = ip * 10 + (*p - '0'); p++; }
    int fp = 0, fd = 1;
    if (*p == '.')
    {
        p++;
        while (*p >= '0' && *p <= '9') { if (fd < 10000) { fp = fp * 10 + (*p - '0'); fd *= 10; } p++; }
    }
    int v = (ip << 12) + (fp * 4096 + (fd >> 1)) / fd;
    if (*p == 'e' || *p == 'E')
    {
        p++;
        int en = 0, ev = 0;
        if (*p == '-') { en = 1; p++; } else if (*p == '+') p++;
        while (*p >= '0' && *p <= '9') { ev = ev * 10 + (*p - '0'); p++; }
        if (en) while (ev-- > 0 && v > 0) v /= 10;
        else while (ev-- > 0 && v < (1000 << 12)) v *= 10;
    }
    *out = neg ? -v : v;
    return p;
}

/* loaded grid: M^3 RGB q12 (0..4095), index ((b*M + g)*M + r)*3 */
static uint16_t * cg;
static int cM, c_dmin[3], c_dspan[3];

static int cube_parse(const char * path)
{
    uint8_t * rbuf = fio_malloc(8192);
    if (!rbuf) return -1;
    FILE * f = FIO_OpenFile(path, O_RDONLY | O_SYNC);
    if (!f) { fio_free(rbuf); return -2; }

    int N = 0, M = 0, total = 0, r = 0, g = 0, b = 0, mr = 0, mg = 0, mb = 0;
    int map_idx[17];
    int dmin[3] = { 0, 0, 0 }, dmax[3] = { 4096, 4096, 4096 };
    char line[160];
    int llen = 0, eof = 0;
    cg = 0;

    while (!eof)
    {
        int got = FIO_ReadFile(f, rbuf, 8192);
        if (got <= 0) { eof = 1; got = 0; }
        for (int pos = 0; pos <= got; pos++)
        {
            int is_end = (pos == got);
            char c = is_end ? '\n' : (char) rbuf[pos];
            if (is_end && !eof) break;
            if (c != '\n' && c != '\r') { if (llen < (int) sizeof(line) - 1) line[llen++] = c; continue; }
            if (!llen) continue;
            line[llen] = 0; llen = 0;
            const char * p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (!*p || *p == '#') continue;
            if (!strncmp(p, "LUT_3D_SIZE", 11))
            {
                int v = 0; p += 11;
                while (*p == ' ' || *p == '\t') p++;
                while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
                if (v >= 2 && v <= 128 && !cg)
                {
                    N = v; M = (N <= 33) ? N : 17;
                    cg = malloc(M * M * M * 3 * sizeof(uint16_t));
                    if (!cg) { eof = 1; break; }
                    if (N > 33) for (int k = 0; k < 17; k++) map_idx[k] = (k * (N - 1) + 8) / 16;
                }
                continue;
            }
            if (!strncmp(p, "DOMAIN_MIN", 10)) { const char * q = parse_q12(p + 10, &dmin[0]); if (q) q = parse_q12(q, &dmin[1]); if (q) parse_q12(q, &dmin[2]); continue; }
            if (!strncmp(p, "DOMAIN_MAX", 10)) { const char * q = parse_q12(p + 10, &dmax[0]); if (q) q = parse_q12(q, &dmax[1]); if (q) parse_q12(q, &dmax[2]); continue; }
            if (!cg) continue;
            int vr, vg, vb;
            const char * q = parse_q12(p, &vr); if (!q) continue;
            q = parse_q12(q, &vg); if (!q) continue;
            q = parse_q12(q, &vb); if (!q) continue;
            if (total >= N * N * N) continue;
            int keep = 0, dr = 0, dg = 0, db = 0;
            if (N <= 33) { keep = 1; dr = r; dg = g; db = b; }
            else if (r == map_idx[mr] && g == map_idx[mg] && b == map_idx[mb]) { keep = 1; dr = mr; dg = mg; db = mb; }
            if (keep)
            {
                uint16_t * o = &cg[((db * M + dg) * M + dr) * 3];
                o[0] = COERCE(vr, 0, 4095); o[1] = COERCE(vg, 0, 4095); o[2] = COERCE(vb, 0, 4095);
            }
            total++;
            r++; if (N > 33 && mr < 16 && r > map_idx[mr]) mr++;
            if (r >= N)
            {
                r = 0; mr = 0; g++; if (N > 33 && mg < 16 && g > map_idx[mg]) mg++;
                if (g >= N) { g = 0; mg = 0; b++; if (N > 33 && mb < 16 && b > map_idx[mb]) mb++; }
            }
        }
    }
    FIO_CloseFile(f);
    fio_free(rbuf);
    if (!cg) return -3;
    if (total < N * N * N) { free(cg); cg = 0; return -4; }
    cM = M;
    for (int i = 0; i < 3; i++) { c_dmin[i] = dmin[i]; c_dspan[i] = MAX(dmax[i] - dmin[i], 1); }
    return N;
}

static inline int lerp12(int a, int b, int f) { return a + (((b - a) * f) >> 12); }

/* trilinear lookup, in / out q12 */
static void cube_sample(const int16_t in[3], int out[3])
{
    int idx[3], fr[3];
    for (int i = 0; i < 3; i++)
    {
        int v = COERCE(in[i] - c_dmin[i], 0, c_dspan[i]), span = c_dspan[i];
        while (span > 16000) { v >>= 1; span >>= 1; }                    /* keep v * 32 << 12 in 32 bits */
        int pos = ((v * (cM - 1)) << 12) / span;                        /* q12 grid position */
        idx[i] = MIN(pos >> 12, cM - 2);
        fr[i] = pos - (idx[i] << 12);
    }
    #define C(dr, dg, db, ch) cg[(((idx[2] + (db)) * cM + idx[1] + (dg)) * cM + idx[0] + (dr)) * 3 + (ch)]
    for (int ch = 0; ch < 3; ch++)
    {
        int c00 = lerp12(C(0,0,0,ch), C(1,0,0,ch), fr[0]);
        int c10 = lerp12(C(0,1,0,ch), C(1,1,0,ch), fr[0]);
        int c01 = lerp12(C(0,0,1,ch), C(1,0,1,ch), fr[0]);
        int c11 = lerp12(C(0,1,1,ch), C(1,1,1,ch), fr[0]);
        out[ch] = lerp12(lerp12(c00, c10, fr[1]), lerp12(c01, c11, fr[1]), fr[2]);
    }
    #undef C
}

static inline int luma12(const int c[3]) { return (871 * c[0] + 2929 * c[1] + 296 * c[2]) >> 12; }

/* compute curve + saturation for the loaded grid; type = lt index */
static void cube_compute(int type)
{
    int yk[8];
    for (int k = 0; k < 8; k++)
    {
        int16_t in[3] = { lv_gray_in[type][k], lv_gray_in[type][k], lv_gray_in[type][k] };
        int o[3];
        cube_sample(in, o);
        yk[k] = COERCE(luma12(o) * 1023 / 4096, 0, 1023);
        if (k && yk[k] < yk[k - 1]) yk[k] = yk[k - 1];
    }
    for (int k = 0; k < 7; k++)
    {
        int m = (yk[k + 1] - yk[k]) * 128 / (lv_u[k + 1] - lv_u[k]);
        int xend = (k < 6) ? lv_u[k + 1] : 0;
        cube_curve[2 * k]     = ((uint32_t) COERCE(m, 0, 0xFFFF) << 16) | xend;   /* shift 0 */
        cube_curve[2 * k + 1] = (uint32_t) yk[k] << 16;                           /* c = 0 */
    }

    /* chroma gain: output chroma change / input chroma step (0.05 = 205 q12), BT.709 */
    int num = 0;
    for (int l = 0; l < 3; l++)
    {
        int o[3];
        cube_sample(lv_sat_in[type][l][0], o);
        int y0 = luma12(o), cb0 = (o[2] - y0) * 4096 / 7601, cr0 = (o[0] - y0) * 4096 / 6450;
        for (int d = 1; d <= 4; d++)
        {
            cube_sample(lv_sat_in[type][l][d], o);
            int y = luma12(o), cb = (o[2] - y) * 4096 / 7601 - cb0, cr = (o[0] - y) * 4096 / 6450 - cr0;
            num += (d == 1) ? cb : (d == 2) ? -cb : (d == 3) ? cr : -cr;
        }
    }
    cube_sat_q8 = COERCE(num * 256 / (12 * 205), 0, 1024);
}

/* called from lut_task when the selection changed */
static int cube_update(void)
{
    int sel = cube_sel, inp = cube_input;
    if (sel == cube_loaded && inp == cube_loaded_input) return 0;
    cube_ready = 0;
    cube_loaded = sel; cube_loaded_input = inp;
    snprintf(cube_msg, sizeof(cube_msg), "loading...");
    if (sel > 0) cube_scan();   /* the card may not have been ready at boot */
    if (sel <= 0 || sel > n_cubes) { snprintf(cube_msg, sizeof(cube_msg), sel ? "file missing" : "off"); return sel != 0; }
    cube_t * e = &cubes[sel - 1];
    int t0 = get_ms_clock();
    int n = cube_parse(e->path);
    if (n <= 0) { snprintf(cube_msg, sizeof(cube_msg), "read error %d", n); return 1; }
    cube_type = inp ? inp - 1 : cube_auto_type(e);
    cube_compute(cube_type);
    free(cg); cg = 0;
    cube_ready = 1;
    snprintf(cube_msg, sizeof(cube_msg), "%s, %d^3, sat %d.%02dx, %d ms", lt_names[cube_type], n,
             cube_sat_q8 / 256, (cube_sat_q8 % 256) * 100 / 256, get_ms_clock() - t0);
    return 1;
}

static uint32_t cube_sat_word(uint32_t w)
{
    uint32_t hi = ((w >> 16) * cube_sat_q8) >> 8, lo = ((w & 0xFFFF) * cube_sat_q8) >> 8;
    if (hi > 0x1FF) hi = 0x1FF;
    if (lo > 0x1FF) lo = 0x1FF;
    return (hi << 16) | lo;
}
