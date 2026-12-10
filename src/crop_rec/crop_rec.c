/**
 * Crop Mor3 (crop_rec.mo) for Canon 5D Mark III 1.1.3 / 1.2.3.
 *
 * Presets (cm_live_mode):
 *   1..3   1:1 crop x5: 1280p / 1080p / 816p, WYSIWYG preview with joystick pan
 *   7..9   1:1 crop x5 hi-res: 2.3K / 3.1K / 3.5K, stitched two-half WYSIWYG preview
 *   4..6   1x3 anamorphic x1: 3.4K / 4.5K / 5.7K (tall 1920/1728/1536 lines at 24/25/30p)
 *   13     1x3 anamorphic 5.4K 2040p (24p only)
 *   10..12 3x3 720p high fps: 50/60p, 45/48p tall, 2.40:1 scope
 *
 * How (details: CLAUDE.md, docs/EEKO_NOTES*.txt, docs/HIRES_X5_WYSIWYG_NOTES.md, KNOWN_ISSUES.md):
 *  - x5: SSLT gets RAM copies of Canon's x5 tables with the x1 size (1948 x 1288, hi-res wider) and the type-7
 *    margin words are patched; the second pass (Eeko 0x302/0x303/0x403 messages, hooked on the mailbox) and the
 *    Eeko scaler tables are adjusted so the whole crop reaches the LCD.
 *  - 1x3 / 3x3: CMOS/ADTG/ENGIO write hooks make the tall readout; SSLT/prepro/HIV heights follow it; the LV
 *    pyramid L0..L4 moves to a free 16 MB area; Eeko reads it with a 3:1 skip.
 *  - Everything is RAM / I-cache patches and hooks, undone on disarm. No ROM, NVRAM or property writes.
 */

#include <module.h>
#include <config.h>
#include <dryos.h>
#include <menu.h>
#include <property.h>
#include <patch.h>
#include <powersave.h>
#include <shoot.h>
#include <bmp.h>
#include <lvinfo.h>
#include "raw.h"

#define REG_RAW     0xC0F06804

#define REG_WIN_START 0xC0F383D4
#define REG_WIN_END   0xC0F383DC
#define RAW_5D3_X5    0x056601EB


static int is_5d3_113(void) { return is_camera("5D3", "1.1.3"); }
static int is_5d3_123(void) { return is_camera("5D3", "1.2.3"); }
static int is_5d3(void)     { return is_5d3_113() || is_5d3_123(); }

typedef struct {
    uint32_t ss_addr, ss_x1_caller, ss_x5_caller, ss_720_caller;
    uint32_t ss_x1_p1, ss_x1_p3, ss_x5_p1, ss_x5_p3, ss_720_p1, ss_720_p3;
    uint32_t engio_write_addr;
    uint32_t f4_tpl, f4_caller, f4_303_caller, f4_403_caller;
    uint32_t l1_5d3c_addr, l1_5f54_addr, l1_5f54_insn;
    int      l1_5f54_reg;
    uint32_t x1_sslt_a3_addr, x1_sslt_a11_addr;
    uint32_t x1_hiv_yb_addr, hfps_hiv_yb_addr, lv_state_addr;
    uint32_t x1_hiv_hook; /* LVx1_StartPreproPath: MOV R3,#0x40000000 before SetEDmac(0x18, R1 = HIV-V table, R2 = edmac_info) */
    uint32_t x5_pan_hook; /* LVx5_StartPreproPath: LDR R0,[R4,#0x50] between LDRH R1/R2 (zoom box X/Y) and BL SSLT_SetWinOffset */
    uint32_t db_sender, db_magic, db_cb_canon, db_sm, db_job; /* hi-res double pass, docs/HIRES_X5_WYSIWYG_NOTES.md "1.2.3 port" */
    uint32_t eeko_k1, eeko_k5, eeko_m1, eeko_402, eeko_roi_y, eeko_roi_h;
    uint32_t e1_map[2][4];
    uint32_t s4_tbl[4][3];
    uint32_t lbuf_tbl[8][3];
} cm_fw_t;

static const cm_fw_t cm_fw_113 = {
    .ss_addr          = 0xFF33E280u,
    .ss_x1_caller     = 0xFF4879F8u,
    .ss_x5_caller     = 0xFF48A2BCu,
    .ss_720_caller    = 0xFF490084u,
    .ss_x1_p1         = 0xFF94BFE4u,
    .ss_x1_p3         = 0xFF94BF88u,
    .ss_x5_p1         = 0xFF94F8D0u,
    .ss_x5_p3         = 0xFF94F874u,
    .ss_720_p1        = 0xFF9564D4u,
    .ss_720_p3        = 0xFF956478u,
    .engio_write_addr = 0xFF28CC3Cu,
    .f4_tpl           = 0xFF92F40Cu,
    .f4_caller        = 0xFF33CC9Cu,
    .f4_303_caller    = 0xFF33CA3Cu,
    .f4_403_caller    = 0xFF508340u,
    .l1_5d3c_addr     = 0xFF165DBCu,
    .l1_5f54_addr     = 0xFF165FD0u,
    .l1_5f54_insn     = 0xE5802000u, /* STR R2, [R0] */
    .l1_5f54_reg      = 2,
    .x1_sslt_a3_addr  = 0xFF995004u,
    .x1_sslt_a11_addr = 0xFF995164u,
    .x1_hiv_yb_addr   = 0x0003268Cu,
    .x1_hiv_hook      = 0xFF4880E8u,
    .x5_pan_hook      = 0xFF48A8A0u, /* I-cache idx 5 */
    .db_sender        = 0xFF33C830u,
    .db_magic         = 0xFF92F368u,
    .db_cb_canon      = 0xFF182454u,
    .db_sm            = 0x000264E4u,
    .db_job           = 0x00046638u,
    .hfps_hiv_yb_addr = 0x00033000u,
    .lv_state_addr    = 0x000563BCu,
    .eeko_k1          = 0x01E4C1A4u,
    .eeko_k5          = 0x01E4C284u,
    .eeko_m1          = 0x01E4C7B4u,
    .eeko_402         = 0x01E4D634u,
    .eeko_roi_y       = 0x01E17D02u,
    .eeko_roi_h       = 0x01E17D0Eu,
    .e1_map = {
        { 0x13u, 0xFF33E590u, 0x179740u, 0x3DE000u },
        { 0x14u, 0xFF33E5A8u, 0x1535D0u, 0x376E00u },
    },
    .s4_tbl = {
        { 0xFF994FE0u, 2576u, 1824u },
        { 0xFF99500Cu,  596u,  100u },
        { 0xFF995114u, 2548u, 1796u },
        { 0xFF99516Cu,  588u,   92u },
    },
    .lbuf_tbl = {
        { 0xFF165DACu, 0xE28C3402u, 0xE28C374Du },
        { 0xFF165DCCu, 0xE28C370Au, 0xE28C3601u },
        { 0xFF165DDCu, 0xE28C3832u, 0xE28C370Bu },
        { 0xFF165DECu, 0xE28C39D2u, 0xE28C3832u },
        { 0xFF165FC0u, 0xE2822402u, 0xE282274Du },
        { 0xFF165FE0u, 0xE282270Au, 0xE2822601u },
        { 0xFF165FF0u, 0xE2822832u, 0xE282270Bu },
        { 0xFF166000u, 0xE28229D2u, 0xE2822832u },
    },
};

static const cm_fw_t cm_fw_123 = {
    .ss_addr          = 0xFF344BD0u,
    .ss_x1_caller     = 0xFF4916ACu,
    .ss_x5_caller     = 0xFF4941D4u,
    .ss_720_caller    = 0xFF49A604u,
    .ss_x1_p1         = 0xFF95C740u,
    .ss_x1_p3         = 0xFF95C6E4u,
    .ss_x5_p1         = 0xFF9600BCu,
    .ss_x5_p3         = 0xFF960060u,
    .ss_720_p1        = 0xFF967D5Cu,
    .ss_720_p3        = 0xFF967D00u,
    .engio_write_addr = 0xFF290F98u,
    .f4_tpl           = 0xFF93F8B0u,
    .f4_caller        = 0xFF343578u,
    .f4_303_caller    = 0xFF343318u,
    .f4_403_caller    = 0xFF512E48u,
    .l1_5d3c_addr     = 0xFF165EB8u,
    .l1_5f54_addr     = 0xFF166104u,
    .l1_5f54_insn     = 0xE580C000u, /* STR IP, [R0] */
    .l1_5f54_reg      = 12,
    .x1_sslt_a3_addr  = 0xFF9A66D0u,
    .x1_sslt_a11_addr = 0xFF9A6830u,
    .x1_hiv_yb_addr   = 0x0003260Cu,
    .x1_hiv_hook      = 0xFF491D9Cu,
    .x5_pan_hook      = 0xFF4947B8u, /* I-cache idx 61 */
    /* 2026-12-04 static match (code identical, docs/HIRES_X5_WYSIWYG_NOTES.md "1.2.3 port"), camera-confirmed 2026-12-04 */
    .db_sender        = 0xFF34310Cu,
    .db_magic         = 0xFF93F80Cu,
    .db_cb_canon      = 0xFF183D5Cu,
    .db_sm            = 0x00026408u,
    .db_job           = 0x00046690u,
    .hfps_hiv_yb_addr = 0x00032F7Cu,
    .lv_state_addr    = 0x00056414u,
    .eeko_k1          = 0x01E4C2BCu,
    .eeko_k5          = 0x01E4C39Cu,
    .eeko_m1          = 0x01E4C9B4u,
    .eeko_402         = 0x01E4DBD4u,
    .eeko_roi_y       = 0x01E17E24u,
    .eeko_roi_h       = 0x01E17E30u,
    .e1_map = {
        { 0x13u, 0xFF344EE0u, 0x179740u, 0x3DE000u },
        { 0x14u, 0xFF344EF8u, 0x1535D0u, 0x376E00u },
    },
    .s4_tbl = {
        { 0xFF9A66ACu, 2576u, 1824u },
        { 0xFF9A66D8u,  596u,  100u },
        { 0xFF9A67E0u, 2548u, 1796u },
        { 0xFF9A6838u,  588u,   92u },
    },
    .lbuf_tbl = {
        { 0xFF165EA8u, 0xE28C3402u, 0xE28C374Du },
        { 0xFF165EC8u, 0xE28C370Au, 0xE28C3601u },
        { 0xFF165ED8u, 0xE28C3832u, 0xE28C370Bu },
        { 0xFF165EE8u, 0xE28C39D2u, 0xE28C3832u },
        { 0xFF1660F4u, 0xE28C2402u, 0xE28C274Du },
        { 0xFF166114u, 0xE28C270Au, 0xE28C2601u },
        { 0xFF166124u, 0xE28C2832u, 0xE28C270Bu },
        { 0xFF166134u, 0xE28C29D2u, 0xE28C2832u },
    },
};

static const cm_fw_t * cm_fw = &cm_fw_113;
#define LV_STATE_ADDR (cm_fw->lv_state_addr)

/* x5 preview EDMAC size guard: hook on Canon's linear EDMAC size helper RAM 0x13734 f(channel, bytes).
 * While armed, a request for ch 0x13/0x14 larger than e1_cap is clamped (stock 1948 window: Canon's 1080p x1
 * bytes; hi-res: 10 MB). e1_map: { channel, x5 caller, Canon x5 bytes, Canon 1080p x1 bytes }. */
#define EH_ADDR     0x13734
#define EH_I0       0xE92D4030   /* PUSH {R4,R5,LR} */
#define EH_I1       0xE1A04000   /* MOV R4, R0 */
#define RAW_5D3_X1  0x0528011B
#define e1_map (cm_fw->e1_map)
static volatile int e1_active = 0;
static uint32_t e1_cap[2] = { 0x3DE000, 0x376E00 };
static int e1_hooked = 0;

static void e1_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (!e1_active) return;
    uint32_t old = cli();
    for (int k = 0; k < 2; k++)
        if (regs[0] == e1_map[k][0] && regs[1] > e1_cap[k])
            regs[1] = e1_cap[k];
    sei(old);
}

/* installs the hook once (it stays, inert while !e1_active); 0 = not hooked, nothing changed */
static int e1_install(const char * tag)
{
    if (e1_hooked) return 1;
    if (MEM(EH_ADDR) != EH_I0 || MEM(EH_ADDR + 4) != EH_I1)
    {
        NotifyBox(6000, "crop_rec %s: EDMAC helper code unexpected, not hooking", tag);
        return 0;
    }
    int err = patch_hook_function(EH_ADDR, EH_I0, e1_hook, "crop_rec: E1 EDMAC size");
    if (err)
    {
        NotifyBox(6000, "crop_rec %s: hook failed (%x), nothing changed", tag, err);
        return 0;
    }
    e1_hooked = 1;
    return 1;
}


/* LCD VRAM triple buffer (720x480x2 each), cleared on LV rebuilds */
static const uint32_t lvbuf[3] = { 0x15207800, 0x15617800, 0x15A27800 };


/* SSLT driver start ROM 0xFF33E280 f(p1 0x11C, p2, p3 0x5C, r3, p5, p6), called once per zoom change with ROM
 * tables. e3_hook gives the matching Canon call our RAM copies of p1/p3:
 *   e3_mode 1: x5 call -> s4_p1/s4_p3 (x5 tables with the x1 / hi-res size)
 *   e3_mode 2: x1 call -> x1_p1/x1_p3 (1x3 tall height)
 *   e3_mode 3: 720p call -> x1_p1/x1_p3 (3x3 high fps, stock copy, margins patched in ROM) */
#define SS_ADDR      (cm_fw->ss_addr)
#define SS_I0        0xE92D5FFF   /* PUSH {R0-R12,LR} */
#define SS_I1        0xE1A04000   /* MOV R4, R0 */
#define SS_X5_CALLER (cm_fw->ss_x5_caller)
#define SS_X5_P1     (cm_fw->ss_x5_p1)
#define SS_X5_P3     (cm_fw->ss_x5_p3)
#define SS_X1_P1     (cm_fw->ss_x1_p1)
#define SS_X1_P3     (cm_fw->ss_x1_p3)
#define SS_X1_CALLER  (cm_fw->ss_x1_caller)
#define SS_720_CALLER (cm_fw->ss_720_caller)
#define SS_720_P1     (cm_fw->ss_720_p1)
#define SS_720_P3     (cm_fw->ss_720_p3)
#define S4_P1_WORDS (0x11C / 4)
#define S4_P3_WORDS (0x5C / 4)
static volatile int e3_active = 0;
static int e3_hooked = 0;
static uint32_t s4_p1[S4_P1_WORDS] __attribute__((aligned(32)));
static uint32_t s4_p3[S4_P3_WORDS] __attribute__((aligned(32)));
static uint32_t x1_p1[S4_P1_WORDS] __attribute__((aligned(32)));
static uint32_t x1_p3[S4_P3_WORDS] __attribute__((aligned(32)));
static volatile int e3_mode = 0;

static void e3_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (!e3_active) return;
    uint32_t caller = PATCH_HOOK_CALLER();
    if (e3_mode == 2 && caller == SS_X1_CALLER && regs[0] == SS_X1_P1 && regs[2] == SS_X1_P3)
    {
        regs[0] = (uint32_t) x1_p1;
        regs[2] = (uint32_t) x1_p3;
    }
    else if (e3_mode == 3 && caller == SS_720_CALLER && regs[0] == SS_720_P1 && regs[2] == SS_720_P3)
    {
        regs[0] = (uint32_t) x1_p1;
        regs[2] = (uint32_t) x1_p3;
    }
    else if (e3_mode == 1 && caller == SS_X5_CALLER && regs[0] == SS_X5_P1 && regs[2] == SS_X5_P3)
    {
        regs[0] = (uint32_t) s4_p1;
        regs[2] = (uint32_t) s4_p3;
    }
}


/* x5: SSLT processes a 1948 x 1288 1:1 window of the 3744 x 1380 raw (type 7 margins s4_tbl patched).
 * Window = centre of the raw active area (ML raw.c 5D3 x5: skip_left 146, skip_right 2, skip_top 60 ->
 * active 146..3742 x 60..1380, centre 1944/720) = what a centred recording contains. Even offsets keep
 * the Bayer phase. */
#define s4_tbl (cm_fw->s4_tbl)
#define S4_X      968             /* 1944 - 1948/2 = 970, rounded to 4 px */
#define S4_Y      76              /* 720 - 1288/2 */
#define S4_W      1948
#define S4_H      1288
#define S4_RAW_W  3744
#define S4_RAW_H  1380
#define S4_X_MAX  1752            /* 3700 - 1948: avoids right-edge optical black border at 1796 */
#define S4_WIN_S  ((S4_Y << 16) | (S4_X >> 2))                         /* 0x004C00F2 */
#define S4_WIN_E  (((S4_Y + S4_H) << 16) | ((S4_X + S4_W) >> 2))       /* 0x055402D9 */

#define HW_OFF     0xD00u      /* L0/L1 second plane offset (stock 0x800) */
#define HW_S01     0x1A00u     /* L0/L1 stride (stock 0x1000) */
#define HW_S2      0x1000u     /* stock 0x800 */
#define HW_S3      0x800u      /* stock 0x400 */
#define HW_S4      0x400u      /* stock 0x200 */
#define HW_L0_OFF  0x1000000u  /* 1310 rows x 0x1A00 */
#define HW_L1_OFF  0x1860000u  /* L1 hook adds this to the region base (stock L1 = base + 0) */
#define HW_L2_OFF  0x1C80000u
#define HW_L3_OFF  0x1E00000u
#define HW_L4_OFF  0x1E80000u
static volatile int hw_active = 0;   /* wide SSLT + moved pyramid armed */
static uint32_t hw_p = 0;            /* SSLT processed width, 0 = stock 1948 */
static uint32_t hw_x = S4_X;         /* window X for hw_p */
static uint32_t hw_lb[5];            /* expected SSLT line bytes L0..L4 */
static int hw_lbuf_patched[8];
static volatile uint32_t hw_303_n = 0;

/* Hi-res presets 7..9 (2.3K / 3.1K / 3.5K): the preview is stitched from two halves.
 * Eeko's second pass can only take a 1904 px wide L0 window, so each frame job is run twice on the same
 * pyramid slot: left half (x = st_xl) and right half (x = st_xr). C0F11 scales each half to ST_OUT_W px
 * (st_kin:st_kout) into the left/right half of one HD buffer; 0x402 mode 5 scales that to a letterboxed
 * LCD picture (st_vnum:106 vertical, ROI height st_roi_h).
 *  - Double pass (db_*, 30 fps): Canon's 0x30E callback is replaced; after the left pass our task re-runs
 *    Canon's own per-frame sender for the right half of the same job, then hands over to Canon's callback.
 *  - Pair (15 fps fallback): left half on frame t, right half on t+1 from the same pyramid slot.
 *  - SSLT fills L4 only to px ~131, so the right half's L4 is rebuilt from L3 (st_l4_fill, 2x2 mean).
 * Left/right x must be multiples of 128 (L0/L1 plane offsets 16-byte aligned). */
#define ST_L4X0 128u
#define ST_OUT_W 576u
#define ST_OUT_OFF 1152u
#define ST_XS 1408
#define ST_XL (-128)
#define ST_L4X1 216u   /* right L4 window ends at (1536+1904)/16 = 215 */
static uint32_t st_buf[2], st_cnt[2], st_rr = 0;
static volatile int st_on = 0;
/* per-preset stitch geometry (cm_live_arm):
 *   3.1K (8): x -128 / 1408, C0F11 8:3 (1536 -> 576 per half), 0x402 V 25:106 = 300 rows, ROI h 150*2.
 *   2.3K (7): same SSLT p 3324 with hw_x 280, x 128 / 1280, C0F11 2:1 (1152 -> 576), V 33:106 = 396 rows, ROI h 198*2.
 *   3.5K (9): p 3548 at X 152, x 0 / 1664, C0F11 26:9 (1664 -> 576), V 23:106 = 276 rows, ROI h 138*2, L4 fill to 224. */
static int32_t st_xl = ST_XL, st_xr = ST_XS;
static uint32_t st_kin = 8, st_kout = 3, st_vnum = 25;
static uint16_t st_roi_h = 0x2196u;
static uint32_t st_l4x1 = ST_L4X1;
/* Canon's 2 HD buffers (cached form) */
#define ST_HD_A 0x14000000u
#define ST_HD_B 0x0EE00000u
#define ST_HD_OK(v) ((v) == ST_HD_A || (v) == ST_HD_B)
static volatile uint32_t st_tog = 0;
static uint32_t st_pw[10];
static volatile uint32_t st_pair_ok = 0, st_wbuf = ST_HD_B, st_show = ST_HD_A;
/* double pass: Canon's per-frame sender FF33C830(obj, job) and its 0x30E callback (obj[0x1FC], restored on disarm).
 * Canon sends the next 0x303 only after its callback -> the passes never overlap and the L0 slot stays held.
 * Fallback to the 15 fps pair after 10 failures. */
#define DB_OBJ      (db_obj)                /* = MEM(DB_SM + 0xC), read at install */
#define DB_MAGIC    (cm_fw->db_magic)       /* FF33C830 checks obj[0] == MEM(this) */
#define DB_JOB      (cm_fw->db_job)
#define DB_SM       (cm_fw->db_sm)          /* LV path ctx, [3] = DB_OBJ */
#define DB_CB_CANON (cm_fw->db_cb_canon)
#define DB_SENDER   (cm_fw->db_sender)
#define DB_LATE_US  17500u
static struct semaphore * db_sem_done = 0;
static volatile int db_inst = 0, db_rep = 0, db_state = 0;   /* 1 left running, 2 replay pending, 3 right running */
static volatile uint32_t db_t0 = 0, db_l3 = 0, db_l4 = 0, db_fill_job = 0;
static uint32_t db_p13[8];
static volatile uint32_t db_obj = 0;
static volatile uint32_t db_l = 0, db_lost_ms = 0, db_fails = 0;
/* double pass statistics: right passes done, late lefts, watchdog rescues, right done time max / > 33 ms */
/* mlv_lite <-> crop_rec stop handshake in raw_capture_info.reserved (both keep the low nibble = mode):
 * 0x5D40 | m: mlv_lite is about to call PauseLiveView after/while ending a recording,
 * 0x5D50 | m: crop_rec has the double pass off (and blocked) -> PauseLiveView is safe. */
#define CM_SH_REQ 0x5D40u
#define CM_SH_ACK 0x5D50u
static volatile uint32_t db_hold_ms = 0, db_block = 0, db_block_ms = 0, cm_ack_ms = 0;
static volatile uint32_t db_ok = 0, db_late = 0, db_resc = 0, db_rmax = 0, db_rover = 0;
#define TM_T() (*(volatile uint32_t *)0xC0242014 & 0xFFFFFu)
static volatile int cm_live_armed;

/* SSLT width for the hi-res presets: 3324 for 2.3K/3.1K (L2/L3/L4 valid to source 3296), 3548 at X 152 for 3.5K */
static uint32_t hw_width_for_mode(int m)
{
    if (m == 7 || m == 8) return 3324;
    if (m == 9) return 3548;
    return 0;
}


static uint32_t cm_s4_x(void)     { return hw_p ? hw_x : S4_X; }
static uint32_t cm_s4_w(void)     { return hw_p ? hw_p : S4_W; }
static uint32_t cm_s4_win_s(void) { return ((uint32_t)S4_Y << 16) | (cm_s4_x() >> 2); }
static uint32_t cm_s4_win_e(void) { return ((uint32_t)(S4_Y + S4_H) << 16) | ((cm_s4_x() + cm_s4_w()) >> 2); }
static uint32_t hw_r(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }   /* a = power of 2 */
static void hw_calc(uint32_t p)
{
    /* halves are taken before rounding (camera 2026-11-28, P 2340: L4 0x240, not 0x250) */
    uint32_t w0 = p - 4, w2 = w0 / 4 - 6, w3 = w2 / 2, w4 = w3 / 2;
    hw_lb[0] = hw_r(w0, 128) * 14 / 16;
    hw_lb[1] = hw_r(w0 / 2, 64) * 14 / 8;
    hw_lb[2] = hw_r(w2, 4) * 4;
    hw_lb[3] = hw_r(w3, 4) * 4;
    hw_lb[4] = hw_r(w4, 4) * 4;
    int x = (1944 - (int)p / 2) & ~7;
    if (x > 3700 - (int)p) x = (3700 - (int)p) & ~7;
    if (x < 152) x = 152;
    hw_x = (uint32_t)x;
}
/* geometry fits? (planes must not overlap inside the stride) */
static int hw_fits(void)
{
    return hw_lb[0] <= HW_OFF && hw_lb[1] <= HW_OFF && HW_OFF + hw_lb[0] <= HW_S01 && HW_OFF + hw_lb[1] <= HW_S01
        && hw_lb[2] + 0x30 <= HW_S2 && hw_lb[3] + 0x20 <= HW_S3 && hw_lb[4] + 0x10 <= HW_S4
        && hw_x + hw_p <= 3700;
}
static void cm_live_disarm(void);


/* window inside the x5 raw? (start/end words as C0F383D4/DC) */
static int s4_win_ok(uint32_t ws, uint32_t we)
{
    uint32_t x0 = (ws & 0xFFFF) << 2, y0 = ws >> 16, x1 = (we & 0xFFFF) << 2, y1 = we >> 16;
    return x0 < x1 && y0 < y1 && x1 <= S4_RAW_W && y1 <= S4_RAW_H;
}

static int s4_patched[4];


/* x5 second pass (Eeko 0x302, built by Canon in uncached RAM 0x41F253A0): f4_modify gives it Canon's x1 (k1)
 * pyramid/NR/Chb values for 1904 x 1272. Eeko k5 scaler table (F4_EEKO_K5): C0F11 H 1904:1152; 0x402 mode 5
 * table: vertical 1272 -> 480 (53:20) on the LCD path. Eeko RAM is written cached + uncached. */
#define F4_EEKO_K5   (cm_fw->eeko_k5 | 0x40000000u)
#define F4_EEKO_K5C  (cm_fw->eeko_k5)
#define F4_EEKO_402  (cm_fw->eeko_402 | 0x40000000u)
#define F4_EEKO_402C (cm_fw->eeko_402)
#define F4_402_STRIDE 0xE8
#define F4_H         1272u
static const uint32_t f4_eeko_orig[14] = { 1, 1, 1, 1, 0, 0, 0, 0, 144, 107, 192, 143, 1, 1 };
static const uint32_t f4_eeko_tab[14]  = { 119, 72, 1, 1, 0, 0, 0, 0, 119, 107, 159, 143, 3, 3 };
/* Eeko k5 table word i: [0]:[1] = H in:out of C0F11 (1904:1152; hi-res stitch: st_kin:st_kout), [8]:[9] = 2nd output */
static uint32_t f4_k5_word(int i)
{
    if (st_on && (i == 0 || i == 1)) return i == 0 ? st_kin : st_kout;
    return f4_eeko_tab[i];
}
static volatile int f4_eeko_patched = 0;
static volatile int f4_mod = 0;
static int f4_install(void);
/* 0x402 mode 5 (x5 LCD scaler, 4 display types): vertical in/out h -> out_h:in_h; second scaler ratios for 1272 */
static void f4_set_402_m5(uint32_t h, uint32_t out_h, uint32_t in_h)
{
    static const int idx[4] = { 2, 3, 11, 47 };
    static const uint32_t v2_orig[4][2] = { { 45, 32 }, { 55, 48 }, { 97, 192 }, { 233, 384 } };
    static const uint32_t v2_1272[4][2] = { { 45, 53 }, { 110, 159 }, { 97, 318 }, { 233, 636 } };
    for (int s = 0; s < 4; s++)
    {
        uint32_t u = F4_EEKO_402 + s * F4_402_STRIDE, c = F4_EEKO_402C + s * F4_402_STRIDE;
        for (int k = 0; k < 4; k++) { MEM(u + 4 * idx[k]) = h; MEM(c + 4 * idx[k]) = h; }
        MEM(u + 16 * 4) = out_h; MEM(c + 16 * 4) = out_h;
        MEM(u + 17 * 4) = in_h;  MEM(c + 17 * 4) = in_h;
        uint32_t n2 = (h == 1272u) ? v2_1272[s][0] : v2_orig[s][0];
        uint32_t d2 = (h == 1272u) ? v2_1272[s][1] : v2_orig[s][1];
        MEM(u + 20 * 4) = n2; MEM(c + 20 * 4) = n2;
        MEM(u + 21 * 4) = d2; MEM(c + 21 * 4) = d2;
    }
}
static void hw_lbuf_unpatch(void);
static void hw_roi_restore(void);
static void s4_unpatch(void)
{
    hw_roi_restore();
    hw_lbuf_unpatch();
    hw_p = 0;
    hw_x = S4_X;
    if (f4_eeko_patched)
    {
        for (int i = 0; i < 14; i++) { MEM(F4_EEKO_K5 + 4 * i) = f4_eeko_orig[i]; MEM(F4_EEKO_K5C + 4 * i) = f4_eeko_orig[i]; }
        f4_set_402_m5(768, 5, 8);
        f4_eeko_patched = 0;
    }
    f4_mod = 0;
    for (int k = 0; k < 4; k++)
        if (s4_patched[k]) { unpatch_memory(s4_tbl[k][0]); s4_patched[k] = 0; }
}


/* Eeko mailbox hook (RAM 0x18E90, ROM 0xFF9F7DD8: f(core, msg, cmd, ptr)): Canon sends the second-pass setup
 * 0x302 (copy of ROM template 0xFF92F40C + k * 0x1F0, x5 k5, 1080p x1 k1), the per-frame 0x303 and the display
 * stage 0x403 through it. ipc_hook edits those messages in RAM before Eeko reads them (cached + uncached). */
#define IPC_ADDR  0x18E90
#define IPC_I0    0xE92D41FC   /* PUSH {R2-R8,LR} */
#define IPC_I1    0xE351000A   /* CMP R1, #10 */
static int ipc_hooked = 0;
#define F4_TPL      (cm_fw->f4_tpl)
#define F4_CALLER   (cm_fw->f4_caller)
static int f4_tpl_ok(void)
{
    uint32_t k1 = F4_TPL + 1 * 0x1F0, k5 = F4_TPL + 5 * 0x1F0;
    for (int i = 0; i < 14; i++) if (MEM(F4_EEKO_K5 + 4 * i) != f4_eeko_orig[i]) return 0;
    for (int s = 0; s < 4; s++)
    {
        uint32_t u = F4_EEKO_402 + s * F4_402_STRIDE;
        if (MEM(u + 2 * 4) != 768 || MEM(u + 3 * 4) != 768 || MEM(u + 11 * 4) != 768
            || MEM(u + 16 * 4) != 5 || MEM(u + 17 * 4) != 8 || MEM(u + 47 * 4) != 768) return 0;
    }
    return MEM(k1) == 1 && MEM(k5) == 5 && MEM(k1 + 16 * 4) == 0x07700000 && MEM(k5 + 16 * 4) == 0x04800000
        && MEM(k1 + 17 * 4) == 0x05000000 && MEM(k5 + 17 * 4) == 0x03100000
        && MEM(k1 + 19 * 4) == 0x900 && MEM(k5 + 19 * 4) == 0xBA0;
}
static void f4_modify(uint32_t * regs, uint32_t caller)
{
    if (regs[2] != 0x302) return;
    uint32_t a = regs[3] & ~0x40000000u;
    uint32_t u = a | 0x40000000u;   /* FUN_ff5064b0 allocates/writes uncached 0x41F253A0, passes cached 0x01F253A0 */
    /* MEM(u) == 5 uniquely identifies Canon's x5 k5 template (k0..k4=x1, k5=x5, k6=x10).
     * Do NOT gate on shamem_read(REG_RAW) == RAW_5D3_X5: during x1->x5 transitions (boot or
     * PLAY->LV), Canon can send 0x302(k5) 1 frame before REG_RAW flips, causing an unpatched
     * k5 (0xBA0/768) vs patched SSLT/402 (0x900/1272) mismatch -> pink stripes + Eeko freeze. */
    if (caller != F4_CALLER || a < 0x1000 || a >= 0x20000000 || (a & 3) || MEM(u) != 5)
        return;
    uint32_t k1 = F4_TPL + 1 * 0x1F0, k5 = F4_TPL + 5 * 0x1F0;
    /* Replace pyramid (12..76) and NR/Chb (94..113) with k1 (1904x1280 -> 1904x1272),
     * keeping word 11 at k5's native 0 (L0 C-plane chroma phase matching x5 C0F38458=0x8DD80000);
     * also raise main output height words (81, 89, 122) from 768 to 1272 for 0x402 53:20 downscale. */
    for (int i = 12; i <= 122; i++)
    {
        if (i >= 79 && i <= 92 && i != 81 && i != 89) continue;
        if (i >= 114 && i != 122) continue;
        uint32_t v1 = MEM(k1 + 4 * i), v5 = MEM(k5 + 4 * i);
        if (i == 98 || i == 81 || i == 89 || i == 122) v1 = F4_H;
        if (v1 == v5 || (v5 >= 0x40000000 && v5 < 0x60000000)) continue;
        if (MEM(u + 4 * i) != v5) continue;
        MEM(u + 4 * i) = v1;
        MEM(a + 4 * i) = v1;
    }
    if (hw_active && hw_p)
    {
        /* Hi-res: Eeko reads with our strides (skip = stride - Canon's 1904 px line bytes); second L0/L1 plane at
         * +HW_OFF (Canon: +0x800); stitch: output width per half ST_OUT_W (row pitch stays 1152) */
        static const int sw[5] = { 19, 32, 45, 58, 71 };
        const uint32_t sv[5] = { 0x900u + HW_S01 - 0x1000u, 0x900u + HW_S01 - 0x1000u,
                                 0x20u + HW_S2 - 0x800u, HW_S3 - 0x400u, HW_S4 - 0x200u };
        uint32_t l0c = MEM(u + 14 * 4), l1c = MEM(u + 27 * 4);
        if (MEM(u + 15 * 4) == l0c + 0x800u) { MEM(u + 15 * 4) = l0c + HW_OFF; MEM(a + 15 * 4) = l0c + HW_OFF; }
        if (MEM(u + 28 * 4) == l1c + 0x800u) { MEM(u + 28 * 4) = l1c + HW_OFF; MEM(a + 28 * 4) = l1c + HW_OFF; }
        for (int k = 0; k < 5; k++) { MEM(u + sw[k] * 4) = sv[k]; MEM(a + sw[k] * 4) = sv[k]; }
        if (st_on && MEM(u + 79 * 4) == 1152u && MEM(u + 87 * 4) == 1152u
            && MEM(u + 84 * 4) == 1152u && MEM(u + 92 * 4) == 1152u)
        {
            MEM(u + 79 * 4) = ST_OUT_W; MEM(a + 79 * 4) = ST_OUT_W;
            MEM(u + 87 * 4) = ST_OUT_W; MEM(a + 87 * 4) = ST_OUT_W;
        }
    }
}
static void cm_x1_403_modify(uint32_t * regs, uint32_t caller);
static void hw_303_modify(uint32_t * regs, uint32_t caller);
static int st_l4_fill(uint32_t l3_0, uint32_t l4_0, int cached);
static void ipc_hook(uint32_t * regs, uint32_t * stack, uint32_t pc);
static int f4_install(void)
{
    if (ipc_hooked) return 0;
    if (!f4_tpl_ok()) return 1;
    if (MEM(IPC_ADDR) != IPC_I0 || MEM(IPC_ADDR + 4) != IPC_I1) return 2;
    if (patch_hook_function(IPC_ADDR, IPC_I0, ipc_hook, "crop_rec: Eeko mailbox")) return 3;
    ipc_hooked = 1;
    return 0;
}
static volatile int cm_1x3_active;
static volatile int x1_l1_active;
static void cm_menu_cycle(void);
static void cm_apply_x1_vscale(int anam);
static volatile int cm_live_mode;

/* hi-res stitch: the display stage (0x403 w0 = HD read address) shows the last complete HD buffer */
static void st_403_modify(uint32_t * regs, uint32_t caller)
{
    if (!st_on || !hw_active || regs[2] != 0x403 || caller != cm_fw->f4_403_caller) return;
    uint32_t a = regs[3] & ~0x40000000u;
    if (a < 0x1000u || a >= 0x20000000u || (a & 3u)) return;
    uint32_t u = a | 0x40000000u;
    uint32_t w0 = MEM(u);
    if (!ST_HD_OK(w0 & ~0x40000000u)) return;
    uint32_t v = (w0 & 0x40000000u) | st_show;
    MEM(u) = v; MEM(a) = v;
}


static void ipc_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (f4_mod) { uint32_t old = cli(); f4_modify(regs, PATCH_HOOK_CALLER()); sei(old); }
    cm_x1_403_modify(regs, PATCH_HOOK_CALLER());
    hw_303_modify(regs, PATCH_HOOK_CALLER());
    st_403_modify(regs, PATCH_HOOK_CALLER());
}


#define F4_EEKO_DIRTY_U   0x41E80564
#define F4_EEKO_DIRTY_C   0x01E80564
#define CMOS_WRITE_ADDR   0x119CC
#define CMOS_WRITE_I0     0xE92D47F0
#define CMOS_WRITE_I1     0xE51F8400
#define ADTG_WRITE_ADDR   0x11640
#define ADTG_WRITE_I0     0xE92D47F0
#define ADTG_WRITE_I1     0xE51F6074
#define ENGIO_WRITE_ADDR  (cm_fw->engio_write_addr)
#define ENGIO_WRITE_I0    0xE51FC15C
#define ENGIO_WRITE_I1    0xE8900006

static volatile int cm_live_mode = 1;
static volatile int cm_live_armed = 0;

static volatile int cm_1x3_active = 0;
static volatile int cm_engio_vidmode_ok = 0;
static volatile int cm_cmos_vidmode_ok = 0;
static volatile int cm_1x3_cmos_cnt = 0;
static volatile int cm_1x3_adtg_cnt = 0;
static volatile int x1_l1_active = 0;
static int cm_1x3_hooked = 0;
static int f4_m1_patched = 0;
static uint16_t cm_cmos_copy[64];
static uint32_t cm_adtg_copy[128];
static uint32_t cm_engio_copy[1024];

extern int gui_menu_shown(void);
extern int liveview_display_idle(void);
extern void fake_simple_button(int bgmt_code);
#define BGMT_PRESS_ZOOM_IN_5D3 0x12

static void cm_apply_x1_vscale(int anam);
static void cm_apply_hfps_vscale(int enable);
static void cm_x1_tall_unpatch(void);
static int  cm_x1_tall_patch(void);
/* prepro / HIV / SSLT yres_delta chosen by cm_x1_tall_patch() (0 = not set: clamp to 662).
 * > 662 (mode 13, 2070 lines) only when the HIV yb could be set to match (KI-3). */
static volatile uint32_t cm_x1_prepro_yd = 0;
static void cm_hfps_tall_unpatch(void);
static int  cm_hfps_tall_patch(void);
static int  cm_mode_is_hfps(int m);
static void cm_recompute_mode(void);

static void cm_sync_shared_mode(void)
{
    int shared = (cm_live_armed > 0) ? cm_live_armed : cm_live_mode;
    if (MEM(LV_STATE_ADDR + 0x08) == 1 && !cm_mode_is_hfps(shared))
        shared = 0;
    else if (MEM(LV_STATE_ADDR + 0x08) != 1 && cm_mode_is_hfps(shared))
        shared = 0;
    uint32_t cur = raw_capture_info.reserved & 0xFFF0u;
    if (cur == CM_SH_REQ) return;                                              /* handled by db_task */
    if (cur == CM_SH_ACK && get_ms_clock() - cm_ack_ms < 2000) return;         /* until mlv_lite reads it */
    raw_capture_info.reserved = 0x5D30u | (uint16_t)(shared & 0x0Fu);
}

static int cm_raw_is_x1(uint32_t raw)
{
    return (raw & 0xFFFF) == 0x011B && (raw >> 16) >= 0x0500u;
}

static int cm_raw_is_720p(uint32_t raw)
{
    return (raw & 0xFFFF) == 0x011B && (raw >> 16) >= 0x0280u && (raw >> 16) < 0x0500u;
}


static int cm_mode_is_x5(int m)
{
    return (m >= 1 && m <= 3) || (m >= 7 && m <= 9);
}

static int cm_mode_is_x1_anam(int m)
{
    return (m >= 4 && m <= 6) || (m == 13);
}

static int cm_mode_is_hfps(int m)
{
    return (m >= 10 && m <= 12);
}

#define RAW_5D3_720 0x02B6011Bu

static int cm_x1_is_1080p_path(void)
{
    return (MEM(LV_STATE_ADDR) == 1 && (MEM(LV_STATE_ADDR + 0x10) >> 16) == 1);
}

static int cm_x1_is_720p_path(void)
{
    return (MEM(LV_STATE_ADDR) == 1 &&
            MEM(LV_STATE_ADDR + 0x08) == 1 &&
            MEM(LV_STATE_ADDR + 0x0C) == 1 &&
            (MEM(LV_STATE_ADDR + 0x10) >> 16) == 1);
}

static int nrzi_encode(int in_val)
{
    int out_val = 0;
    int old_bit = 0;
    for (int num = 0; num < 31; num++)
    {
        int bit = in_val & (1 << (30 - num)) ? 1 : 0;
        if (bit != old_bit)
            out_val |= (1 << (30 - num));
        old_bit = bit;
    }
    return out_val;
}

static void cm_get_tall_params(int mode, int * yres_delta_out, uint16_t * cmos1_out,
                               int * timer_a_out, int * timer_b_out,
                               int * orig_timer_a_out, int * orig_timer_b_out)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    if (cm_mode_is_hfps(mode))
    {
        /* Family 4: High FPS 3x3 (modes 10..12) on Canon 720p 50/60fps path (S=1, fm=0/1).
         * Matches proven crop_rec.c 5D3 3x3 vertical blanking headroom (171..220 lines):
         *   Mode 10 (50/60p Native):
         *     50p (fm=1): 1920x960  @ 50.00p (yres_delta=296, CMOS[1]=0x384, TimerA=400, TimerB=1200)
         *     60p (fm=0): 1920x800  @ 59.94p (yres_delta=136, CMOS[1]=0x386, TimerA=400, TimerB=1001)
         *   Mode 11 (45/48p Tall):
         *     45p (fm=1): 1920x1080 @ 45.00p (yres_delta=416, CMOS[1]=0x3C3, TimerA=401, TimerB=1330)
         *     48p (fm=0): 1920x1040 @ 48.00p (yres_delta=376, CMOS[1]=0x3C3, TimerA=400, TimerB=1250)
         *   Mode 12 (2.40 Scope 50/60p):
         *     50p (fm=1): 1920x800  @ 50.00p (yres_delta=136, CMOS[1]=0x386, TimerA=400, TimerB=1200)
         *     60p (fm=0): 1920x800  @ 59.94p (yres_delta=136, CMOS[1]=0x386, TimerA=400, TimerB=1001) */
        int is_720 = (MEM(LV_STATE_ADDR + 0x08) == 1 && (fm == 0 || fm == 1));
        int orig_ta = (fm == 1) ? 480 : 440;
        int orig_tb = (fm == 1) ? 1000 : (fm == 0) ? 910 : 0;
        if (orig_timer_a_out) *orig_timer_a_out = orig_ta;
        if (orig_timer_b_out) *orig_timer_b_out = orig_tb;
        int yd = 0, ta = 0, tb = 0;
        uint16_t c1 = 0x386;
        if (is_720)
        {
            if (mode == 10)
            {
                yd = (fm == 1) ? 296 : 136;
                c1 = (fm == 1) ? 0x384 : 0x386;
                ta = 400;
                tb = (fm == 1) ? 1200 : 1001;
            }
            else if (mode == 11)
            {
                yd = (fm == 1) ? 416 : 376;
                c1 = 0x3C3;
                ta = (fm == 1) ? 401 : 400;
                tb = (fm == 1) ? 1330 : 1250;
            }
            else /* mode == 12 */
            {
                yd = 136;
                c1 = 0x386;
                ta = 400;
                tb = (fm == 1) ? 1200 : 1001;
            }
        }
        if (yres_delta_out) *yres_delta_out = yd;
        if (cmos1_out)      *cmos1_out      = c1;
        if (timer_a_out)    *timer_a_out    = ta;
        if (timer_b_out)    *timer_b_out    = tb;
        return;
    }

    int orig_ta = (fm == 3) ? 480 : 440;
    int orig_tb = (fm == 4) ? 2275 : (fm == 3) ? 2000 : (fm == 2) ? 1820 : 0;
    if (orig_timer_a_out) *orig_timer_a_out = orig_ta;
    if (orig_timer_b_out) *orig_timer_b_out = orig_tb;

    if (mode == 13)
    {
        /* Mode 13 (5.4K 2040p 24p): TimerA=418, TimerB=2395 (full 293-line OB clamp window @ exact 23.973 fps), CMOS[1]=0x348 */
        if (yres_delta_out) *yres_delta_out = (fm == 4) ? 782   : (fm == 3) ? 510   : (fm == 2) ? 278   : 0;
        if (cmos1_out)      *cmos1_out      = (fm == 4) ? 0x348 : (fm == 3) ? 0x308 : (fm == 2) ? 0x2C9 : 0x2CB;
        if (timer_a_out)    *timer_a_out    = (fm == 4) ? 418 : 0;
        if (timer_b_out)    *timer_b_out    = (fm == 4) ? 2395 : (fm == 3) ? 2040 : 0;
        return;
    }

    /* 1x3 tall with STOCK Canon FPS timers (zero TimerA overclock -> zero vertical banding and zero OB clamp black-level droop!):
     *   24p (fm=4): stock TimerA=440, TimerB=2275, yres_delta=662 -> 1920 active lines, CMOS[1]=0x348 PACK12(8,13)
     *   25p (fm=3): stock TimerA=480, TimerB=2000, yres_delta=470 -> 1728 active lines, CMOS[1]=0x308 PACK12(8,12)
     *   30p (fm=2): stock TimerA=440, TimerB=1820, yres_delta=278 -> 1536 active lines, CMOS[1]=0x2C9 PACK12(9,11) */
    if (yres_delta_out) *yres_delta_out = (fm == 4) ? 662   : (fm == 3) ? 470   : (fm == 2) ? 278   : 0;
    if (cmos1_out)      *cmos1_out      = (fm == 4) ? 0x348 : (fm == 3) ? 0x308 : (fm == 2) ? 0x2C9 : 0x2CB;
    if (timer_a_out)    *timer_a_out    = 0;
    if (timer_b_out)    *timer_b_out    = 0;
}

static void cm_clear_lv_vram(void)
{
    for (int k = 0; k < 3; k++)
    {
        uint32_t unc = lvbuf[k] | 0x40000000u;
        memset((void *)unc, 0, 720 * 480 * 2);
    }
}

/* Pack 16 identical 14-bit LE samples into 7 uint32_t words (28 bytes). */
static void cm_pack14(uint32_t v, uint32_t out[7])
{
    for (int i = 0; i < 7; i++) out[i] = 0;
    v &= 0x3FFFu;
    for (int s = 0; s < 16; s++)
    {
        int bit = s * 14;
        int w = bit >> 5;
        int sh = bit & 31;
        out[w] |= v << sh;
        if (sh > 18 && w + 1 < 7)
            out[w + 1] |= v >> (32 - sh);
    }
}


/* 1x3 pyramid pads. The 0x302 hook reads L0..L4 with a 3:1 skip and starts them -0x330000 (L0, halved per level
 * as in cm_shv) above the data, so Eeko's 1274-row HD buffer shows rows outside the ss_h-row pyramid above and below
 * the picture (LCD rows 0..100 and 339..479). Nothing writes those pads during LV, so they are filled with black here
 * (else stale memory shows as white striped garbage under mlv_lite's bars, logs/20261201-1x3glitch).
 * Layout (ROM dispenser patch): L0 +0x1340000 (0x1000/row), L1 +0x1F00000 (0x800/row), L2 +0x100000, L3 +0x2C0000,
 * L4 +0x320000 (bytes per L0 row: 0x200 / 0x80 / 0x20). Values = Canon hardware black (see above).
 * Only while LV runs (writing these regions while LV is paused hits Canon's PackHeap rebuild, Memory.c:568). */
/* n bursts of the same 7 words (STM r3-r9): uncached single-word stores made the fill take 1.1 s. */
static void cm_stm7(uint32_t * p, uint32_t n, const uint32_t * v)
{
    if (!n) return;
    asm volatile(
        "ldmia %[v], {r3-r9}\n"
        "1: stmia %[p]!, {r3-r9}\n"
        "subs %[n], %[n], #1\n"
        "bne 1b\n"
        : [p] "+r" (p), [n] "+r" (n)
        : [v] "r" (v)
        : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "cc", "memory");
}
/* One 0x1000 pyramid row: Y +0x000, C +0x800, 69 x 28 = 1932 bytes each (as cm_fill_l0_val). */
static void cm_fill_row(uint32_t r, const uint32_t * y14, const uint32_t * c14)
{
    cm_stm7((uint32_t *)r, 69, y14);
    cm_stm7((uint32_t *)(r + 0x800u), 69, c14);
}
static void cm_fill_w_rng(uint32_t a, uint32_t b, uint32_t v)
{
    uint32_t vv[7] = { v, v, v, v, v, v, v };
    uint32_t * p = (uint32_t *)(a & ~3u);
    if ((uint32_t)p >= b) return;
    uint32_t n = (b - (uint32_t)p) / 28u;
    cm_stm7(p, n, vv);
    for (p += n * 7u; (uint32_t)p < b; p++) *p = v;
}
static void cm_fill_1x3_pads(void)
{
    if (!x1_l1_active || !lv || lv_paused) return;
    uint32_t h = x1_p1[0x1C / 4];
    if (h < 1024u || h > 1888u) return;
    uint32_t y0[7], c0[7], c1[7];
    cm_pack14(0x0200u, y0);
    cm_pack14(0x0200u, c0);
    cm_pack14(0x1100u, c1);
    static const uint32_t bases[2] = { 0x50000000u, 0x4AE00000u };
    for (int k = 0; k < 2; k++)
    {
        uint32_t B = bases[k];
        uint32_t l0e = B + 0x1340000u + h * 0x1000u;   /* <= +0x1AA0000 */
        uint32_t l1e = B + 0x1F00000u + h * 0x800u;    /* <= +0x22B0000 */
        /* 3:1 skip (w[19] = w[32] = 0x2900): Eeko reads only every 3rd 0x1000 row. L0 rows +0x1010000 + i*0x3000,
         * L1 rows +0x1D68000 + j*0x3000 (phase +0x2000 -> disjoint where they overlap). Fill only those rows outside the live data. */
        for (uint32_t r = B + 0x1010000u; r < B + 0x1F00000u; r += 0x3000u)
            if (r < B + 0x1340000u || r >= l0e) cm_fill_row(r, y0, c0);
        for (uint32_t r = B + 0x1D68000u; r < B + 0x2500000u; r += 0x3000u)
            if (r < B + 0x1F00000u || r >= l1e) cm_fill_row(r, y0, c1);
        cm_fill_w_rng(B + 0x0090000u, B + 0x0100000u, 0x02001100u);          /* L2 top pad */
        cm_fill_w_rng(B + 0x0100000u + h * 0x200u, B + 0x02C0000u, 0x02001100u);  /* L2 bottom + L3 top */
        cm_fill_w_rng(B + 0x02C0000u + h * 0x80u, B + 0x0320000u, 0x02001100u);   /* L3 bottom + L4 top */
        cm_fill_w_rng(B + 0x0320000u + h * 0x20u, B + 0x0340000u, 0x02001100u);   /* L4 bottom */
    }
}

static void cm_restore_stock_x1_sensor(void)
{
    void (*cmos_fn)(uint16_t *) = (void (*)(uint16_t *))CMOS_WRITE_ADDR;
    void (*adtg_fn)(int, uint32_t *) = (void (*)(int, uint32_t *))ADTG_WRITE_ADDR;
    int is_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    uint16_t cmos_restore[4];
    cmos_restore[0] = 0x1800;
    cmos_restore[1] = 0x200A;
    cmos_restore[2] = 0x60B0;
    cmos_restore[3] = 0xFFFF;
    uint32_t adtg_restore[2];
    adtg_restore[0] = is_720 ? 0x800C0004u : 0x800C0002u;
    adtg_restore[1] = 0xFFFFFFFFu;
    int orig_ta = 0, orig_tb = 0;
    cm_get_tall_params(cm_live_mode, 0, 0, 0, 0, &orig_ta, &orig_tb);
    cmos_fn(cmos_restore);
    adtg_fn(6, adtg_restore);
    uint32_t stock_raw = is_720 ? RAW_5D3_720 : RAW_5D3_X1;
    uint32_t cur_raw = shamem_read(0xC0F06804);
    if (cur_raw != stock_raw && (cm_raw_is_x1(cur_raw) || cm_raw_is_720p(cur_raw)))
    {
        EngDrvOutLV(0xC0F06804, stock_raw);
        /* 1080p stock HEAD3: 24p/30p 0x55E, 25p (fm 3) 0x559 (measured 2026-12-07, CMDG0000.LOG) */
        EngDrvOutLV(0xC0F0713C, is_720 ? ((fm == 1) ? 0x02E6u : 0x02B4u) : ((fm == 3) ? 0x0559u : 0x055Eu));
        EngDrvOutLV(0xC0F07150, is_720 ? ((fm == 1) ? 0x02B4u : 0x026Du) : 0x0527u);
        EngDrvOutLV(0xC0F06800, 0x00010017u);
        if (orig_ta > 0 && orig_tb > 0)
        {
            uint32_t ta = (uint32_t)(orig_ta - 1);
            uint32_t ta2 = ta | (ta << 16);
            uint32_t tb = (uint32_t)(orig_tb - 1);
            EngDrvOutLV(0xC0F06824, ta);
            EngDrvOutLV(0xC0F06828, ta);
            EngDrvOutLV(0xC0F0682C, ta);
            EngDrvOutLV(0xC0F06830, ta);
            EngDrvOutLV(0xC0F06010, ta);
            EngDrvOutLV(0xC0F06008, ta2);
            EngDrvOutLV(0xC0F0600C, ta2);
            EngDrvOutLV(0xC0F06014, tb);
        }
    }
}


/* After the x10 -> x1 zoom path Canon sends 0x403 with the display sub-window off (w7 = 0 -> squashed
 * ~54-line strip; forcing w7 = 1 stalls Eeko). w7 comes from Canon's 8-phase one-hot counter MEM(MEM(0x2D38C)),
 * stuck in the low group after x10 -> x1; a full LV restart (PauseLiveView/ResumeLiveView) resets it.
 * Called only from cm_live_task (ML menu closed, not recording, LV running). */
static void cm_menu_cycle(void)
{
    if (!lv || lv_paused || RECORDING || gui_menu_shown() || lv_dispsize != 1) return;
    gui_uilock(UILOCK_EVERYTHING);
    PauseLiveView();
    msleep(200);
    ResumeLiveView();
    gui_uilock(UILOCK_NONE);
    for (int w = 0; w < 100 && !lv; w++) msleep(20);
    /* Wait for Canon's ResumeLiveView() x1 SSLT/Eeko pipeline to finish settling before
     * any caller fires BGMT_PRESS_ZOOM_IN_5D3 (prevents x1/x5 Eeko overlap -> pink freeze). */
    for (int w = 0; w < 50 && lv &&
         ((!cm_raw_is_x1(shamem_read(REG_RAW)) && !cm_raw_is_720p(shamem_read(REG_RAW))) || MEM(0x01E8053C + 0x10) != 1); w++)
        msleep(20);
    for (int w = 0; w < 10 && lv && is_movie_mode() && !gui_menu_shown(); w++)
        msleep(50);
}

static uint32_t cm_hfps_y_shift(int mode)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    if (mode == 11) return 168u;                  /* 45/48p (1080/1040): center 642-line LV window vertically */
    if (mode == 10 && fm == 1) return 112u;       /* 50p (960): center 642-line LV window vertically */
    return 0u;                                    /* 60p / Scope (800): already centered */
}

static void cm_zoom_to_x1(void)
{
    if (!lv || !is_movie_mode() || RECORDING) return;
    int was_1x3 = cm_1x3_active;
    int is_hfps = cm_mode_is_hfps(cm_live_mode);
    if (was_1x3)
    {
        cm_1x3_active = 0;
        cm_engio_vidmode_ok = 0;
        cm_cmos_vidmode_ok = 0;
        if (!is_hfps)
            cm_apply_x1_vscale(0);
    }

    /* Stage 2: drop straight from x5/x10 to x1 via set_lv_zoom(1) — never cycles through x10! */
    if (lv_dispsize != 1)
    {
        set_lv_zoom(1);
        for (int w = 0; w < 50 && lv &&
             (lv_dispsize != 1 || (!cm_raw_is_x1(shamem_read(REG_RAW)) && !cm_raw_is_720p(shamem_read(REG_RAW))) || MEM(0x01E8053C + 0x10) != 1); w++)
            msleep(20);
    }

    /* Cleanly rebuild sensor/SSLT/Eeko in x1: pause LiveView FIRST so all 1x3 L0..L4/SSLT
     * patches and buffer clears happen while LV is off (no pink/green flash before blink). */
    if (was_1x3 && is_hfps)
    {
        if (cm_x1_is_720p_path() && lv && lv_dispsize == 1 && !lv_paused && !gui_menu_shown())
        {
            gui_uilock(UILOCK_EVERYTHING);
            PauseLiveView();
            msleep(200);
            cm_1x3_active = 1;
            cm_engio_vidmode_ok = 1;
            cm_cmos_vidmode_ok = 1;
            cm_hfps_tall_patch();
            cm_apply_hfps_vscale(1);
            cm_clear_lv_vram();
            ResumeLiveView();
            gui_uilock(UILOCK_NONE);
            for (int w = 0; w < 100 && !lv; w++) msleep(20);
            for (int w = 0; w < 50 && lv && (!cm_raw_is_720p(shamem_read(REG_RAW)) || MEM(0x01E8053C + 0x10) != 1); w++)
                msleep(20);
            for (int w = 0; w < 10 && lv && is_movie_mode() && !gui_menu_shown(); w++)
                msleep(50);
        }
        else
        {
            cm_1x3_active = 1;
        }
    }
    else if (was_1x3 && lv && lv_dispsize == 1 && !lv_paused && !gui_menu_shown())
    {
        gui_uilock(UILOCK_EVERYTHING);
        PauseLiveView();
        msleep(200);
        cm_1x3_active = 1;
        cm_engio_vidmode_ok = 1;
        cm_cmos_vidmode_ok = 1;
        cm_x1_tall_patch();
        cm_apply_x1_vscale(1);
        /* Do NOT write raw 0x4AE00000/0x50000000 while LV is paused: Canon's RscMgr frees/rebuilds
         * SRM PackHeap (FreeMemoryToShootMemoryObject) during PauseLiveView -> Memory.c:568 assert! */
        cm_clear_lv_vram();
        ResumeLiveView();
        gui_uilock(UILOCK_NONE);
        for (int w = 0; w < 100 && !lv; w++) msleep(20);
        for (int w = 0; w < 25 && lv && lv_paused; w++) msleep(10);
        cm_fill_1x3_pads();   /* before Eeko's first 0x302 frame (~400 ms after Resume) */
        for (int w = 0; w < 50 && lv && (!cm_raw_is_x1(shamem_read(REG_RAW)) || MEM(0x01E8053C + 0x10) != 1); w++)
            msleep(20);
        for (int w = 0; w < 10 && lv && is_movie_mode() && !gui_menu_shown(); w++)
            msleep(50);
    }
    else if (!was_1x3 && lv && lv_dispsize == 1)
    {
        cm_menu_cycle();
    }
}

static void cm_zoom_to_x5(void)
{
    if (!lv || !is_movie_mode() || RECORDING) return;
    for (int p = 0; p < 4 && lv && !RECORDING && !gui_menu_shown(); p++)
    {
        if (shamem_read(REG_RAW) == RAW_5D3_X5 && lv_dispsize == 5 && (MEM(LV_STATE_ADDR + 0x10) >> 16) == 5)
            break;
        int prev_z = lv_dispsize;
        uint32_t prev_r = shamem_read(REG_RAW);
        fake_simple_button(BGMT_PRESS_ZOOM_IN_5D3);
        for (int w = 0; w < 50 && lv && shamem_read(REG_RAW) == prev_r && lv_dispsize == prev_z; w++)
            msleep(10);
        if (shamem_read(REG_RAW) == RAW_5D3_X5)
        {
            uint32_t ws = shamem_read(REG_WIN_START), we = shamem_read(REG_WIN_END);
            if (!s4_win_ok(ws, we))
            {
                EngDrvOutLV(REG_WIN_START, cm_s4_win_s());
                EngDrvOutLV(REG_WIN_END, cm_s4_win_e());
            }
            if (lv_dispsize == 5 && (MEM(LV_STATE_ADDR + 0x10) >> 16) == 5)
                break;
        }
        msleep(100);
    }
}

/* L0..L4 start shift: -0x330000 (3:1 skip, window centred over the black pad), halved per level */
static uint32_t cm_shv(uint32_t v, int lvl)
{
    static const uint32_t d3[5] = { 0x330000u, 0x198000u, 0x066000u, 0x019800u, 0x006600u };
    return v - d3[lvl];
}

#define F4_303_CALLER (cm_fw->f4_303_caller)

/* Hi-res: per-frame 0x303 (words 7..16 = L0..L4 C/Y addresses, w17 = HD output buffer, w18 = Eeko's temporal read).
 * Second L0/L1 plane at +HW_OFF; for the stitch, the half (left/right) picks the L0..L4 start x and the HD
 * output half. Only while the sensor really is in x5: after Canon MENU/PLAY, LV restarts as x1 for ~2 s
 * before the re-zoom and those x1 messages must stay untouched. */
static void hw_303_modify(uint32_t * regs, uint32_t caller)
{
    if (!hw_active || !hw_p || regs[2] != 0x303 || caller != F4_303_CALLER) return;
    if (shamem_read(REG_RAW) != RAW_5D3_X5) return;
    uint32_t a = regs[3] & ~0x40000000u;
    if (a < 0x1000u || a >= 0x20000000u || (a & 3u)) return;
    uint32_t u = a | 0x40000000u;
    uint32_t old = cli();
    hw_303_n++;
    uint32_t l0c = MEM(u + 7 * 4), l1c = MEM(u + 9 * 4);
    const uint32_t l3_0 = MEM(u + 13 * 4), l4_0 = MEM(u + 15 * 4);
    if (MEM(u + 8 * 4) == l0c + 0x800u && MEM(u + 10 * 4) == l1c + 0x800u)
    {
        MEM(u +  8 * 4) = l0c + HW_OFF; MEM(a +  8 * 4) = l0c + HW_OFF;
        MEM(u + 10 * 4) = l1c + HW_OFF; MEM(a + 10 * 4) = l1c + HW_OFF;
    }
    int fill_now = 0;
    if (st_on)
    {
        int right;
        uint32_t w17 = MEM(u + 17 * 4) & ~0x40000000u;
        uint32_t w18 = MEM(u + 18 * 4) & ~0x40000000u;
        if (db_inst && ST_HD_OK(w17) && ST_HD_OK(w18))
        {
            /* double pass: Canon's 0x303 = left half; our replay (db_rep, same job) = right half.
             * L4 is filled by db_task right before the replay. */
            right = db_rep;
            if (!right)
            {
                st_wbuf = (st_show == ST_HD_A) ? ST_HD_B : ST_HD_A;
                for (int k = 0; k < 10; k++) st_pw[k] = MEM(u + 4 * (7 + k));
                uint32_t p13 = MEM(DB_JOB + 0x4Cu);   /* FF182750 stack struct, stale during the replay */
                if (p13 >= 0x1000u && p13 < 0x20000000u && !(p13 & 3u))
                    for (int k = 0; k < 7; k++) db_p13[k] = MEM(p13 + 4 * k);
                else db_p13[0] = 0;
                db_l3 = l3_0; db_l4 = l4_0;
                db_t0 = TM_T(); db_state = 1; db_l++;
            }
            else
                for (int k = 0; k < 10; k++) { MEM(u + 4 * (7 + k)) = st_pw[k]; MEM(a + 4 * (7 + k)) = st_pw[k]; }
            for (int w = 17; w <= 18; w++)
            {
                uint32_t v = (MEM(u + 4 * w) & 0x40000000u) | st_wbuf;
                MEM(u + 4 * w) = v; MEM(a + 4 * w) = v;
            }
        }
        else if (ST_HD_OK(w17) && ST_HD_OK(w18))
        {
            /* pair: left half on this frame, right half on the next one from the same pyramid slot (saved w7..w16).
             * Both write one HD buffer (w18 = w17); 0x403 shows it after the right half -> whole frames, 15 fps. */
            right = st_tog; st_tog ^= 1;
            if (!right)
            {
                st_wbuf = (st_show == ST_HD_A) ? ST_HD_B : ST_HD_A;
                for (int k = 0; k < 10; k++) st_pw[k] = MEM(u + 4 * (7 + k));
                st_pair_ok = 1;
            }
            else
            {
                if (st_pair_ok)
                    for (int k = 0; k < 10; k++) { MEM(u + 4 * (7 + k)) = st_pw[k]; MEM(a + 4 * (7 + k)) = st_pw[k]; }
                st_pair_ok = 0;
            }
            for (int w = 17; w <= 18; w++)
            {
                uint32_t v = (MEM(u + 4 * w) & 0x40000000u) | st_wbuf;
                MEM(u + 4 * w) = v; MEM(a + 4 * w) = v;
            }
            if (right) st_show = st_wbuf;   /* used from the next frame's 0x403 on */
            fill_now = !right;              /* L4 fill on the left frame of a pair */
        }
        else
        {
            /* unknown HD buffers: alternate halves per buffer */
            int b = (w17 == st_buf[0]) ? 0 : (w17 == st_buf[1]) ? 1 : -1;
            if (b < 0) { b = st_rr++ & 1; st_buf[b] = w17; st_cnt[b] = 0; }
            right = (st_cnt[b]++ & 1);
            fill_now = right;
        }
        int32_t X = right ? st_xr : st_xl;
        if (right)
            for (int w = 17; w <= 18; w++)
            {
                uint32_t v = MEM(u + 4 * w) + ST_OUT_OFF;
                MEM(u + 4 * w) = v; MEM(a + 4 * w) = v;
            }
        /* L0 0.875 B/px/plane, L1 1.75 B/px at x/2, L2..L4 4 B/px at x/4, x/8, x/16 */
        const int32_t off[5] = { X * 14 / 16, (X / 2) * 14 / 8, (X / 4) * 4, (X / 8) * 4, (X / 16) * 4 };
        for (int k = 0; k < 5; k++)
            for (int j = 0; j < 2; j++)
            {
                int w = 7 + 2 * k + j;
                uint32_t v = MEM(u + 4 * w) + (uint32_t)off[k];
                MEM(u + 4 * w) = v; MEM(a + 4 * w) = v;
            }
    }
    sei(old);
    if (fill_now)
        st_l4_fill(l3_0, l4_0, 0);
}

/* L4 px ST_L4X0..st_l4x1 of one job = 2x2 mean of its L3 (SSLT writes L4 only to px ~131). Writes only L4 pixels
 * SSLT never writes. cached: L3 read through the cache after invalidating its lines (uncached reads take 3.6 ms;
 * ARM never writes L3, so the lines are clean). Returns 0 if the addresses look wrong. */
static int st_l4_fill(uint32_t l3_0, uint32_t l4_0, int cached)
{
    uint32_t b3 = l3_0 & ~0x40000000u, b4 = l4_0 & ~0x40000000u;
    if (b3 < 0x08000000u || b3 >= 0x18000000u || b4 < 0x08000000u || b4 >= 0x18000000u) return 0;
    volatile uint32_t * l3 = (volatile uint32_t *)(cached ? b3 : (b3 | 0x40000000u));
    volatile uint32_t * l4 = (volatile uint32_t *)(b4 | 0x40000000u);
    const uint32_t s3 = HW_S3 / 4, s4 = HW_S4 / 4;   /* words per row */
    for (uint32_t y = 0; y < 80; y++)
    {
        volatile uint32_t * r0 = l3 + (2 * y) * s3, * r1 = r0 + s3, * o = l4 + y * s4;
        if (cached)
            for (uint32_t bo = (ST_L4X0 * 8u) & ~31u; bo < st_l4x1 * 8u; bo += 32u)
            {
                uint32_t m0 = (uint32_t)r0 + bo, m1 = (uint32_t)r1 + bo;
                asm volatile("mcr p15, 0, %0, c7, c6, 1\n mcr p15, 0, %1, c7, c6, 1" : : "r"(m0), "r"(m1) : "memory");
            }
        for (uint32_t x = ST_L4X0; x < st_l4x1; x++)
        {
            uint32_t p0 = r0[2 * x], p1 = r0[2 * x + 1], p2 = r1[2 * x], p3 = r1[2 * x + 1];
            uint32_t lo = ((p0 & 0xFFFF) + (p1 & 0xFFFF) + (p2 & 0xFFFF) + (p3 & 0xFFFF) + 2) >> 2;
            uint32_t hi = ((p0 >> 16) + (p1 >> 16) + (p2 >> 16) + (p3 >> 16) + 2) >> 2;
            o[x] = (hi << 16) | lo;
        }
    }
    return 1;
}

/* double pass: replaces Canon's 0x30E callback obj[0x1FC]; FF33C360 calls it as cb(obj[0x200], 0, 0) (context may be
 * an ISR: only flags + give_semaphore here, Canon's own callback is what Canon calls from this context anyway). */
static void db_cb(uint32_t arg, uint32_t a1, uint32_t a2)
{
    uint32_t dt = (TM_T() - db_t0) & 0xFFFFFu;
    uint32_t old = cli();
    int s = db_state;
    if (s == 1)
    {
        if (dt < DB_LATE_US && db_inst && db_sem_done)
        {
            db_state = 2;
            sei(old);
            give_semaphore(db_sem_done);
            return;
        }
        db_fails++; db_late++; db_state = 0;
    }
    else if (s == 3)
    {
        st_show = st_wbuf; db_fails = 0; db_state = 0;
        db_ok++;
        if (dt > db_rmax) db_rmax = dt;
        if (dt > 33000u) db_rover++;
    }
    else if (s == 2) db_state = 0;
    sei(old);
    ((void (*)(uint32_t, uint32_t, uint32_t))DB_CB_CANON)(arg, a1, a2);
}

static void db_canon_cb(void)
{
    ((void (*)(uint32_t, uint32_t, uint32_t))DB_CB_CANON)(MEM(DB_OBJ + 0x200u), 0, 0);
}

/* mlv_lite asks before PauseLiveView (recording end / abort): Canon aborts the Eeko path there and an installed
 * double pass never acks it (Err 70). Block the install, uninstall, let an in-flight half finish, then ack. */
static void db_off(void);
static volatile uint32_t dbr_hs_n = 0, dbr_hs_ms = 0, dbr_hs_inst = 0;
static void cm_stop_handshake(void)
{
    uint32_t v = raw_capture_info.reserved;
    if ((v & 0xFFF0u) != CM_SH_REQ) return;
    uint32_t t0 = get_ms_clock();
    db_block = 1; db_block_ms = t0; db_hold_ms = t0;
    dbr_hs_inst = db_inst;
    if (db_inst) db_off();
    for (int w = 0; w < 12 && db_state != 0; w++) msleep(10);
    db_hold_ms = cm_ack_ms = get_ms_clock();
    raw_capture_info.reserved = (uint16_t)(CM_SH_ACK | (v & 0x0Fu));
    dbr_hs_n++; dbr_hs_ms = cm_ack_ms - t0;
}

/* left pass done -> re-run Canon's per-frame sender for the right half of the same job */
static void db_task(void * unused)
{
    while (1)
    {
        if (take_semaphore(db_sem_done, 20)) { cm_stop_handshake(); continue; }
        if (db_state != 2) continue;
        uint32_t job = db_l;
        /* L4 fill here, right before the right pass */
        if (st_l4_fill(db_l3, db_l4, 1)) db_fill_job = job;
        uint32_t old = cli();
        int go = (db_state == 2), fill_ok = (db_fill_job == job);
        if (go) db_state = fill_ok ? 3 : 0;
        sei(old);
        if (!go) continue;
        if (!fill_ok) { db_fails++; db_canon_cb(); continue; }
        uint32_t * jp = (uint32_t *)DB_JOB;
        uint32_t p13 = jp[0x4C / 4];
        if (db_p13[0] || p13) jp[0x4C / 4] = (uint32_t)db_p13;
        db_rep = 1;
        ((void (*)(uint32_t, uint32_t))DB_SENDER)(DB_OBJ, DB_JOB);
        db_rep = 0;
        jp[0x4C / 4] = p13;
    }
}


static void db_off(void)
{
    if (!db_inst) return;
    uint32_t old = cli();
    if (MEM(DB_OBJ + 0x1FCu) == (uint32_t)db_cb) MEM(DB_OBJ + 0x1FCu) = DB_CB_CANON;
    int pend = (db_state == 2);
    if (pend) db_state = 0;
    db_inst = 0; st_tog = 0; st_pair_ok = 0;
    sei(old);
    if (pend) db_canon_cb();
}

/* cm_live: install once Eeko runs the stitched preview, watchdog, fall back to the 15 fps pair after 10 failures.
 * After a recording Canon rebuilds the LV path object (new object or its own callback again): drop the install
 * (the pair keeps LV live) and reinstall from the fresh object after 1 s. */
static void db_poll(int ok)
{
    static uint32_t seen_l = 0, seen_ms = 0;
    if (!db_sem_done) return;
    int want = ok && !db_block && st_on && hw_active && hw_303_n > 30 && db_fails < 10 &&
               (get_ms_clock() - db_lost_ms) > 1000;
    if (want && !db_inst)
    {
        uint32_t o = MEM(DB_SM + 0xCu);
        if (o < 0x1000u || o >= 0x20000000u || (o & 3u)) return;
        if (MEM(o) != MEM(DB_MAGIC) || MEM(o + 0x1FCu) != DB_CB_CANON) return;
        uint32_t old = cli();
        if (db_block) { sei(old); return; }   /* stop handshake running (db_task may preempt this task) */
        db_obj = o;
        db_state = 0; st_tog = 0; st_pair_ok = 0;
        db_inst = 1;
        MEM(DB_OBJ + 0x1FCu) = (uint32_t)db_cb;
        sei(old);
    }
    else if (!want && db_inst) db_off();
    else if (want && db_inst && (MEM(DB_SM + 0xCu) != db_obj || MEM(DB_OBJ + 0x1FCu) != (uint32_t)db_cb))
    {
        uint32_t old = cli();
        int same = (MEM(DB_SM + 0xCu) == db_obj);
        int pend = (db_state == 2);
        db_inst = 0; db_state = 0; st_tog = 0; st_pair_ok = 0;
        if (same && MEM(DB_OBJ + 0x1FCu) == (uint32_t)db_cb) MEM(DB_OBJ + 0x1FCu) = DB_CB_CANON;
        sei(old);
        if (pend && same) db_canon_cb();
        db_lost_ms = get_ms_clock();
        return;
    }
    if (db_inst && db_state == 2)
    {
        if (seen_l != db_l) { seen_l = db_l; seen_ms = get_ms_clock(); }
        else if (get_ms_clock() - seen_ms > 60)
        {
            uint32_t old = cli();
            int pend = (db_state == 2 && seen_l == db_l);
            if (pend) db_state = 0;
            sei(old);
            if (pend) { db_fails++; db_resc++; db_canon_cb(); }
        }
    }
}

static void cm_x1_403_modify(uint32_t * regs, uint32_t caller)
{
    if (!cm_1x3_active) return;
    if (regs[2] == 0x302 && caller == F4_CALLER)
    {
        if (!x1_l1_active) return;
        uint32_t a = regs[3] & ~0x40000000u;
        if (a < 0x1000u || a >= 0x20000000u || (a & 3u)) return;
        uint32_t u = a | 0x40000000u;
        uint32_t old = cli();
        if (MEM(u) == 1u)
        {
            uint32_t s0 = MEM(u + 19 * 4);
            uint32_t s1 = MEM(u + 32 * 4);
            /* 3:1 (ODD!) vertical line-skip on ALL 5 pyramid levels (L0..L4):
             *   L0/L1: w[19]=w[32]=0x2900 (+2*0x1000), L2: w[45]=0x1020 (+2*0x800),
             *   L3:    w[58]=0x0800 (+2*0x400),        L4: w[71]=0x0400 (+2*0x200).
             * Aligning L2..L4 with L0/L1 eliminates multi-scale NR shadow ghosting/cloning!
             * Shifting L0 back by -0x330000 reads strictly inside our zeroed black pad (+0x1010000). */
            if (s0 == 0x900u && s1 == 0x900u)
            {
                uint32_t l0c = MEM(u + 14 * 4);
                uint32_t l0y = MEM(u + 15 * 4);
                uint32_t l1c = MEM(u + 27 * 4);
                uint32_t l1y = MEM(u + 28 * 4);
                uint32_t l2c = MEM(u + 40 * 4);
                uint32_t l2y = MEM(u + 41 * 4);
                uint32_t l3c = MEM(u + 53 * 4);
                uint32_t l3y = MEM(u + 54 * 4);
                uint32_t l4c = MEM(u + 66 * 4);
                uint32_t l4y = MEM(u + 67 * 4);
                uint32_t a0 = l0c & ~0x40000000u;
                if ((a0 == 0x11340000u || a0 == 0x0C140000u) && l0y == l0c + 0x800u && l1y == l1c + 0x800u)
                {
                    MEM(u + 14 * 4) = cm_shv(l0c, 0); MEM(a + 14 * 4) = cm_shv(l0c, 0);
                    MEM(u + 15 * 4) = cm_shv(l0y, 0); MEM(a + 15 * 4) = cm_shv(l0y, 0);
                    MEM(u + 27 * 4) = cm_shv(l1c, 1); MEM(a + 27 * 4) = cm_shv(l1c, 1);
                    MEM(u + 28 * 4) = cm_shv(l1y, 1); MEM(a + 28 * 4) = cm_shv(l1y, 1);
                    if ((l2c & ~0x40000000u) == a0 - 0x1240000u && l2y == l2c)
                    {
                        MEM(u + 40 * 4) = cm_shv(l2c, 2); MEM(a + 40 * 4) = cm_shv(l2c, 2);
                        MEM(u + 41 * 4) = cm_shv(l2y, 2); MEM(a + 41 * 4) = cm_shv(l2y, 2);
                    }
                    if ((l3c & ~0x40000000u) == a0 - 0x1080000u && l3y == l3c)
                    {
                        MEM(u + 53 * 4) = cm_shv(l3c, 3); MEM(a + 53 * 4) = cm_shv(l3c, 3);
                        MEM(u + 54 * 4) = cm_shv(l3y, 3); MEM(a + 54 * 4) = cm_shv(l3y, 3);
                    }
                    if ((l4c & ~0x40000000u) == a0 - 0x1020000u && l4y == l4c)
                    {
                        MEM(u + 66 * 4) = cm_shv(l4c, 4); MEM(a + 66 * 4) = cm_shv(l4c, 4);
                        MEM(u + 67 * 4) = cm_shv(l4y, 4); MEM(a + 67 * 4) = cm_shv(l4y, 4);
                    }
                }
                MEM(u + 19 * 4) = 0x00002900u; MEM(a + 19 * 4) = 0x00002900u;
                MEM(u + 32 * 4) = 0x00002900u; MEM(a + 32 * 4) = 0x00002900u;
                MEM(u + 45 * 4) = 0x00001020u; MEM(a + 45 * 4) = 0x00001020u;
                MEM(u + 58 * 4) = 0x00000800u; MEM(a + 58 * 4) = 0x00000800u;
                MEM(u + 71 * 4) = 0x00000400u; MEM(a + 71 * 4) = 0x00000400u;
            }
        }
        sei(old);
        return;
    }
    if (regs[2] == 0x303 && caller == F4_303_CALLER)
    {
        if (!x1_l1_active) return;
        uint32_t a = regs[3] & ~0x40000000u;
        if (a < 0x1000u || a >= 0x20000000u || (a & 3u)) return;
        uint32_t u = a | 0x40000000u;
        uint32_t old = cli();
        uint32_t l0c = MEM(u + 7 * 4);
        uint32_t l0y = MEM(u + 8 * 4);
        uint32_t l1c = MEM(u + 9 * 4);
        uint32_t l1y = MEM(u + 10 * 4);
        uint32_t l2c = MEM(u + 11 * 4);
        uint32_t l2y = MEM(u + 12 * 4);
        uint32_t l3c = MEM(u + 13 * 4);
        uint32_t l3y = MEM(u + 14 * 4);
        uint32_t l4c = MEM(u + 15 * 4);
        uint32_t l4y = MEM(u + 16 * 4);
        uint32_t a0 = l0c & ~0x40000000u;
        if ((a0 == 0x11340000u || a0 == 0x0C140000u) && l0y == l0c + 0x800u && l1y == l1c + 0x800u)
        {
            MEM(u +  7 * 4) = cm_shv(l0c, 0); MEM(a +  7 * 4) = cm_shv(l0c, 0);
            MEM(u +  8 * 4) = cm_shv(l0y, 0); MEM(a +  8 * 4) = cm_shv(l0y, 0);
            MEM(u +  9 * 4) = cm_shv(l1c, 1); MEM(a +  9 * 4) = cm_shv(l1c, 1);
            MEM(u + 10 * 4) = cm_shv(l1y, 1); MEM(a + 10 * 4) = cm_shv(l1y, 1);
            if ((l2c & ~0x40000000u) == a0 - 0x1240000u && l2y == l2c)
            {
                MEM(u + 11 * 4) = cm_shv(l2c, 2); MEM(a + 11 * 4) = cm_shv(l2c, 2);
                MEM(u + 12 * 4) = cm_shv(l2y, 2); MEM(a + 12 * 4) = cm_shv(l2y, 2);
            }
            if ((l3c & ~0x40000000u) == a0 - 0x1080000u && l3y == l3c)
            {
                MEM(u + 13 * 4) = cm_shv(l3c, 3); MEM(a + 13 * 4) = cm_shv(l3c, 3);
                MEM(u + 14 * 4) = cm_shv(l3y, 3); MEM(a + 14 * 4) = cm_shv(l3y, 3);
            }
            if ((l4c & ~0x40000000u) == a0 - 0x1020000u && l4y == l4c)
            {
                MEM(u + 15 * 4) = cm_shv(l4c, 4); MEM(a + 15 * 4) = cm_shv(l4c, 4);
                MEM(u + 16 * 4) = cm_shv(l4y, 4); MEM(a + 16 * 4) = cm_shv(l4y, 4);
            }
        }
        sei(old);
    }
}

static void cm_engio_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (!cm_1x3_active || !is_movie_mode()) return;
    uint32_t * reg_list = (uint32_t *)regs[0];
    if (!reg_list) return;
    int mode = cm_live_mode;
    int is_hfps = cm_mode_is_hfps(mode);
    int yres_delta = 0, timer_a = 0, timer_b = 0, orig_ta = 0, orig_tb = 0;
    uint16_t cmos1 = 0x2CB;
    cm_get_tall_params(mode, &yres_delta, &cmos1, &timer_a, &timer_b, &orig_ta, &orig_tb);
    if (yres_delta <= 0) return;

    int has_target = 0;
    int has_fps = 0;
    int has_prepro = 0;
    for (int k = 0; k < 510 && reg_list[2 * k] != 0xFFFFFFFF; k++)
    {
        uint32_t reg = reg_list[2 * k];
        uint32_t val = reg_list[2 * k + 1];
        if (reg == 0xC0F06804)
            cm_engio_vidmode_ok = is_hfps ? (val == RAW_5D3_720) : (val == RAW_5D3_X1);
        if (reg == 0xC0F06804 || reg == 0xC0F0713C || reg == 0xC0F07150)
            has_target = 1;
        if (reg == 0xC0F06008 || reg == 0xC0F0600C || reg == 0xC0F06010 || reg == 0xC0F06014 ||
            reg == 0xC0F06824 || reg == 0xC0F06828 || reg == 0xC0F0682C || reg == 0xC0F06830)
            has_fps = 1;
        if ((reg == 0xC0F08184 && (val == 0x00000525u || (is_hfps && val == 0x000002B3u))) ||
            ((reg == 0xC0F37A70 || reg == 0xC0F37B8C || reg == 0xC0F37AD0) &&
             (val == 0x05250207u || (is_hfps && val == 0x02B30207u))))
            has_prepro = 1;
    }
    int path_ok = is_hfps ? cm_x1_is_720p_path() : (cm_x1_is_1080p_path() && MEM(LV_STATE_ADDR + 0x08) == 0);
    int fps_ok = (has_fps && path_ok);
    int prepro_ok = (has_prepro && path_ok);
    if ((!cm_engio_vidmode_ok || !has_target) && !fps_ok && !prepro_ok) return;

    uint32_t old = cli();
    uint32_t exp_ta = (orig_ta > 0) ? (uint32_t)(orig_ta - 1) : 0;
    uint32_t exp_ta2 = exp_ta | (exp_ta << 16);
    uint32_t exp_tb = (orig_tb > 0) ? (uint32_t)(orig_tb - 1) : 0;
    uint32_t exp_tb2 = exp_tb | (exp_tb << 16);
    uint32_t new_ta = (timer_a > 0) ? (uint32_t)(timer_a - 1) : 0;
    uint32_t new_ta2 = new_ta | (new_ta << 16);
    uint32_t new_tb = (timer_b > 0) ? (uint32_t)(timer_b - 1) : 0;
    int head_adj_720 = (MEM(LV_STATE_ADDR + 0x04) == 1) ? -10 : -20;
    int i = 0;
    while (i < 1020 && reg_list[i] != 0xFFFFFFFF)
    {
        uint32_t reg = reg_list[i];
        uint32_t val = reg_list[i + 1];
        if (is_hfps)
        {
            if (reg == 0xC0F06804 && val == RAW_5D3_720)
                val = ((0x02B6u + (uint32_t)yres_delta) << 16) | 0x011Bu;
            else if (reg == 0xC0F06800 && val == 0x00010017u)
                val = 0x001D0017u; /* 720p skip_top=0: top_adj=28 (0x1D = 29) */
            else if (reg == 0xC0F0713C && (val == 0x02B4u || val == 0x02E6u))
                val = (mode == 11) ? (0x02B4u + (uint32_t)yres_delta)
                                   : (uint32_t)((int)val + yres_delta + head_adj_720);
            else if (reg == 0xC0F07150 && (val == 0x026Du || val == 0x02B4u))
                val = (mode == 11) ? (0x026Du + (uint32_t)yres_delta)
                                   : (uint32_t)((int)val + yres_delta + head_adj_720);
            else if (prepro_ok && reg == 0xC0F08184 && val == 0x000002B3u)
                val = 0x000002B3u + cm_hfps_y_shift(mode);
            else if (prepro_ok && (reg == 0xC0F37A70 || reg == 0xC0F37B8C || reg == 0xC0F37AD0) && val == 0x02B30207u)
                val = ((0x02B3u + cm_hfps_y_shift(mode)) << 16) | 0x0207u;
        }
        else
        {
            uint32_t prepro_yd = (yres_delta > 662) ? 662u : (uint32_t)yres_delta;
            if (cm_x1_prepro_yd && cm_x1_prepro_yd <= (uint32_t)yres_delta)
                prepro_yd = cm_x1_prepro_yd;
            if (reg == 0xC0F06804 && val == RAW_5D3_X1)
                val = ((0x0528u + (uint32_t)yres_delta) << 16) | 0x011Bu;
            else if (reg == 0xC0F06800 && val == 0x00010017u)
                val = 0x001F0017u;  /* crop_rec reg_override_top_bar: first raw line 30 px lower */
            /* 0x559 = Canon 1080p25 stock HEAD3 (measured 2026-12-07). Missing it left HEAD3 stock while 6804/HEAD4/prepro
             * were extended -> 1x3 hard freeze on PAL 25p (user report + our 1.2.3). */
            else if (reg == 0xC0F0713C && (val == 0x055Eu || val == 0x0559u || val == 0x0515u || val == 0x0528u))
                val += (uint32_t)yres_delta;
            else if (reg == 0xC0F07150 && (val == 0x0527u || val == 0x04DEu || val == 0x04EEu))
                val += (uint32_t)yres_delta;
            else if (prepro_ok && reg == 0xC0F08184 && val == 0x00000525u)
                val = 0x00000525u + prepro_yd - 30u; /* = HIV ch 0x18 lines: 1950, mode 13: 2070 */
            else if (prepro_ok && (reg == 0xC0F37A70 || reg == 0xC0F37B8C || reg == 0xC0F37AD0) && val == 0x05250207u)
                val = ((0x0525u + prepro_yd - 30u) << 16) | 0x0207u;
        }
        if (timer_a > 0 && (reg == 0xC0F06824 || reg == 0xC0F06828 || reg == 0xC0F0682C || reg == 0xC0F06830 || reg == 0xC0F06010) &&
            (val == exp_ta || val == exp_ta + 1))
            val = new_ta;
        else if (timer_a > 0 && (reg == 0xC0F06008 || reg == 0xC0F0600C) &&
                 (val == exp_ta2 || val == exp_ta2 + 0x00010001u))
            val = new_ta2;
        else if (timer_b > 0 && reg == 0xC0F06014 &&
                 (val == exp_tb || val == exp_tb + 1 || val == exp_tb2 || val == exp_tb2 + 0x00010001u))
            val = new_tb;
        cm_engio_copy[i]     = reg;
        cm_engio_copy[i + 1] = val;
        i += 2;
    }
    if (reg_list[i] == 0xFFFFFFFF)
    {
        cm_engio_copy[i] = 0xFFFFFFFF;
        regs[0] = (uint32_t)cm_engio_copy;
    }
    sei(old);
}

static void cm_cmos_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (!cm_1x3_active || !is_movie_mode()) return;
    uint16_t * data_buf = (uint16_t *)regs[0];
    if (!data_buf) return;
    int mode = cm_live_mode;
    int is_hfps = cm_mode_is_hfps(mode);
    int has_mode_regs = 0;
    for (int k = 0; data_buf[k] != 0xFFFF && k < 61; k++)
    {
        uint16_t v = data_buf[k];
        int reg = v >> 12;
        if (reg == 1)
        {
            cm_cmos_vidmode_ok = ((v & 0xFFF) == 0x800);
            has_mode_regs = 1;
        }
        if (reg == 6)
            has_mode_regs = 1;
    }
    if (is_hfps && cm_x1_is_720p_path() && has_mode_regs)
        cm_cmos_vidmode_ok = 1;
    if (!cm_cmos_vidmode_ok || !has_mode_regs) return;

    uint32_t old = cli();
    int yres_delta = 0, timer_a = 0, timer_b = 0, orig_ta = 0, orig_tb = 0;
    uint16_t cmos1 = 0x2CB;
    cm_get_tall_params(mode, &yres_delta, &cmos1, &timer_a, &timer_b, &orig_ta, &orig_tb);
    if (yres_delta <= 0) { sei(old); return; }
    uint16_t cmos6 = is_hfps ? 0x370 : 0x170;
    int i = 0;
    int seen_reg6 = 0;
    while (data_buf[i] != 0xFFFF && i < 62)
    {
        uint16_t v = data_buf[i];
        int reg = v >> 12;
        if (reg == 1) v = (1 << 12) | cmos1;
        else if (reg == 6) { v = (6 << 12) | cmos6; seen_reg6 = 1; }
        cm_cmos_copy[i++] = v;
    }
    if (is_hfps && !seen_reg6 && i < 63)
    {
        cm_cmos_copy[i++] = (6 << 12) | cmos6;
    }
    cm_cmos_copy[i] = 0xFFFF;
    regs[0] = (uint32_t)cm_cmos_copy;
    cm_1x3_cmos_cnt++;
    sei(old);
}

static void cm_adtg_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (!cm_1x3_active || !is_movie_mode()) return;
    int mode = cm_live_mode;
    int is_hfps = cm_mode_is_hfps(mode);
    if (!is_hfps && !cm_cmos_vidmode_ok) return;
    if (is_hfps && !cm_x1_is_720p_path()) return;
    int dst = regs[0] & 0xF;
    if (!(dst & 6)) return;
    uint32_t * data_buf = (uint32_t *)regs[1];
    if (!data_buf) return;
    int yres_delta = 0, timer_a = 0, timer_b = 0, orig_ta = 0, orig_tb = 0;
    uint16_t cmos1 = 0x2CB;
    cm_get_tall_params(mode, &yres_delta, &cmos1, &timer_a, &timer_b, &orig_ta, &orig_tb);
    if (yres_delta <= 0) return;
    int has_mode_regs = 0;
    for (int k = 0; data_buf[k] != 0xFFFFFFFF && k < 126; k++)
    {
        int reg = data_buf[k] >> 16;
        if (reg == 0x800C || reg == 0x8172 || reg == 0x8178 ||
            reg == 0x8196 || reg == 0x82B6 || reg == 0x82F8 ||
            reg == 0x8173 || reg == 0x8179 || reg == 0x8197 || reg == 0x82F9)
        {
            has_mode_regs = 1;
            break;
        }
    }
    if (!has_mode_regs) return;

    uint32_t old = cli();
    int readout_end = (is_hfps ? 0x02B6 : 0x0528) + yres_delta;
    uint32_t adtg_800c = is_hfps ? 2u : 0u;
    int fps_tb = (timer_b > 0) ? timer_b : orig_tb;
    if (fps_tb <= 1) fps_tb = (((int)(shamem_read(0xC0F06014) & 0xFFFF)) + 1);
    int i = 0;
    while (data_buf[i] != 0xFFFFFFFF && i < 127)
    {
        uint32_t v = data_buf[i];
        int reg = v >> 16;
        if (reg == 0x800C)
        {
            v = (0x800C << 16) | adtg_800c;
        }
        else if (yres_delta > 0)
        {
            if (is_hfps)
            {
                /* Match crop_rec.c 3x3 720p PowerSaveTiming & ReadOutTiming */
                if (reg == 0x8172 || reg == 0x8178 || reg == 0x8196 || reg == 0x82F8)
                    v = (reg << 16) | (nrzi_encode(readout_end + 1) & 0xFFFF);
                else if (reg == 0x82B6)
                    v = (reg << 16) | (nrzi_encode(readout_end - 1) & 0xFFFF);
                else if (fps_tb > 1 && (reg == 0x8173 || reg == 0x8179 || reg == 0x8197 || reg == 0x82F9))
                    v = (reg << 16) | (nrzi_encode(fps_tb - 1) & 0xFFFF);
            }
            else
            {
                /* Keep ADTG PowerSaveTiming disabled (0): in 1920-line tall mode the short
                 * end-of-frame power-save window caused OB black level to jump +350 ADU after ~12s
                 * (pink/magenta cast in LV & RAW). Keeping ReadOutTiming (82F8/82F9) keeps OB rock-solid at 2048. */
                if (reg == 0x8172 || reg == 0x8178 || reg == 0x8196 ||
                    reg == 0x8173 || reg == 0x8179 || reg == 0x8197 || reg == 0x82B6)
                    v = (reg << 16) | 0u;
                else if (reg == 0x82F8)
                    v = (reg << 16) | (nrzi_encode(readout_end + 1) & 0xFFFF);
                else if (fps_tb > 1 && reg == 0x82F9)
                    v = (reg << 16) | (nrzi_encode(fps_tb - 1) & 0xFFFF);
            }
        }
        cm_adtg_copy[i++] = v;
    }
    cm_adtg_copy[i] = 0xFFFFFFFF;
    regs[1] = (uint32_t)cm_adtg_copy;
    cm_1x3_adtg_cnt++;
    sei(old);
}

#define EEKO_K1_C     (cm_fw->eeko_k1)
#define EEKO_K1_U     (cm_fw->eeko_k1 | 0x40000000u)
#define EEKO_M1_C     (cm_fw->eeko_m1)
#define EEKO_M1_U     (cm_fw->eeko_m1 | 0x40000000u)
#define EEKO_ROI_H_C  (cm_fw->eeko_roi_h)
#define EEKO_ROI_H_U  (cm_fw->eeko_roi_h | 0x40000000u)
#define EEKO_ROI_Y_C  (cm_fw->eeko_roi_y)
#define EEKO_ROI_Y_U  (cm_fw->eeko_roi_y | 0x40000000u)

/* Hi-res letterbox: 0x402 mode 5 scales the stitched HD (1152 x 1272) to st_vnum:106 rows (coprime ratios only).
 * The Eeko ROI must fit that frame or Eeko never completes it, but MOVS imm8 <= 255: ROI fn (0x01E17CE0 on 1.1.3)
 * does h = LDR [r3,#20]; ADD r1,r2; SUBS #1 -> patch y = MOVS R2,#0, h = MOVS R1,#h/2 and ADD r1,r2 -> LSLS R1,R1,#1.
 * Eeko RAM, cached + uncached, restored on disarm. */
#define EEKO_ROI_A_C  (cm_fw->eeko_roi_h + 2u)
#define EEKO_ROI_A_U  ((cm_fw->eeko_roi_h + 2u) | 0x40000000u)
static int st_roi_patched = 0;
static void hw_roi_restore(void)
{
    if (!st_roi_patched) return;
    *(volatile uint16_t *)EEKO_ROI_A_C = 0x4411u; *(volatile uint16_t *)EEKO_ROI_A_U = 0x4411u;
    *(volatile uint16_t *)EEKO_ROI_H_C = 0x6959u; *(volatile uint16_t *)EEKO_ROI_H_U = 0x6959u;
    *(volatile uint16_t *)EEKO_ROI_Y_C = 0x68DAu; *(volatile uint16_t *)EEKO_ROI_Y_U = 0x68DAu;
    st_roi_patched = 0;
}
static void hw_402_apply(void)
{
    if (st_on)
    {
        f4_set_402_m5(F4_H, st_vnum, 106);
        if (!st_roi_patched && *(volatile uint16_t *)EEKO_ROI_H_U == 0x6959u
            && *(volatile uint16_t *)EEKO_ROI_Y_U == 0x68DAu && *(volatile uint16_t *)EEKO_ROI_A_U == 0x4411u)
        {
            *(volatile uint16_t *)EEKO_ROI_Y_C = 0x2200u; *(volatile uint16_t *)EEKO_ROI_Y_U = 0x2200u;
            *(volatile uint16_t *)EEKO_ROI_H_C = st_roi_h; *(volatile uint16_t *)EEKO_ROI_H_U = st_roi_h;
            *(volatile uint16_t *)EEKO_ROI_A_C = 0x0049u; *(volatile uint16_t *)EEKO_ROI_A_U = 0x0049u;
            st_roi_patched = 1;
        }
    }
    else
    {
        hw_roi_restore();
        f4_set_402_m5(F4_H, 20, 53);
    }
}

/* Relocate ALL 5 pyramid levels + 3.25 MB black top-padding strictly inside the proven safe
 * +0x1000000..+0x2000000 (16 MB) unused region:
 *   Pad (+0x1000000..+0x1340000, 3.25 MB zeroed YUV black -> L0 - 0x330000 never reads outside!)
 *   L0  (+0x1340000, 7.50 MB slot, max 7.375 MB @ 24p)
 *   L1  (+0x1AC0000, 3.75 MB slot, max 3.688 MB @ 24p — via case 8 hooks)
 *   L2  (+0x1E80000, 1.00 MB slot, max 0.922 MB @ 24p)
 *   L3  (+0x1F80000, 0.25 MB slot, max 0.230 MB @ 24p)
 *   L4  (+0x1FC0000, 0.25 MB slot, max 0.058 MB @ 24p) */
#define L1_5D3C_ADDR  (cm_fw->l1_5d3c_addr)
#define L1_5D3C_INSN  0xE580C000u  /* STR IP, [R0] */
#define L1_5F54_ADDR  (cm_fw->l1_5f54_addr)
#define L1_5F54_INSN  (cm_fw->l1_5f54_insn)
static int x1_l1_hooked = 0;

static void x1_l1_5d3c_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (x1_l1_active) regs[12] += 0x1F00000u;
    else if (hw_active) regs[12] += HW_L1_OFF;
}

static void x1_l1_5f54_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (x1_l1_active) regs[cm_fw->l1_5f54_reg] += 0x1F00000u;
    else if (hw_active) regs[cm_fw->l1_5f54_reg] += HW_L1_OFF;
}


#define x1_lbuf_tbl (cm_fw->lbuf_tbl)
static int x1_lbuf_patched[8];

/* Hi-Res wide: dispenser L0/L2/L3/L4 immediates (same 8 addresses as x1_lbuf_tbl, only imm12 changes) */
static uint32_t hw_imm12(uint32_t off)
{
    for (uint32_t rot = 0; rot < 16; rot++)
    {
        uint32_t v = (off << (2 * rot)) | (rot ? (off >> (32 - 2 * rot)) : 0);
        if (v <= 0xFF) return (rot << 8) | v;
    }
    return 0xFFFFFFFFu;
}
static void hw_lbuf_unpatch(void)
{
    hw_active = 0;
    for (int k = 7; k >= 0; k--)
        if (hw_lbuf_patched[k]) { unpatch_memory(x1_lbuf_tbl[k][0]); hw_lbuf_patched[k] = 0; }
}
static int hw_lbuf_patch(void)
{
    static const uint32_t offs[4] = { HW_L0_OFF, HW_L2_OFF, HW_L3_OFF, HW_L4_OFF };
    if (x1_l1_active) return 0;
    if (!x1_l1_hooked)
    {
        if (MEM(L1_5D3C_ADDR) != L1_5D3C_INSN || MEM(L1_5F54_ADDR) != L1_5F54_INSN) return 0;
        if (patch_hook_function(L1_5D3C_ADDR, L1_5D3C_INSN, x1_l1_5d3c_hook, "crop_rec: x1 L1 5D3C")) return 0;
        if (patch_hook_function(L1_5F54_ADDR, L1_5F54_INSN, x1_l1_5f54_hook, "crop_rec: x1 L1 5F54"))
        {
            unpatch_memory(L1_5D3C_ADDR);
            return 0;
        }
        x1_l1_hooked = 1;
    }
    for (int k = 0; k < 8; k++)
        if (!hw_lbuf_patched[k] && (x1_lbuf_patched[k] || MEM(x1_lbuf_tbl[k][0]) != x1_lbuf_tbl[k][1]))
            return 0;
    for (int k = 0; k < 8; k++)
    {
        if (hw_lbuf_patched[k]) continue;
        uint32_t imm = hw_imm12(offs[k & 3]);
        if (imm > 0xFFF) { hw_lbuf_unpatch(); return 0; }
        uint32_t ni = (x1_lbuf_tbl[k][1] & ~0xFFFu) | imm;
        if (patch_instruction(x1_lbuf_tbl[k][0], x1_lbuf_tbl[k][1], ni, "crop_rec: hires L0..L4"))
        {
            hw_lbuf_unpatch();
            return 0;
        }
        hw_lbuf_patched[k] = 1;
    }
    hw_active = 1;
    return 1;
}
static int x1_sslt_patched[2];
static uint32_t x1_sslt_val[2];
#define X1_SSLT_A3_ADDR    (cm_fw->x1_sslt_a3_addr)
#define X1_SSLT_A11_ADDR   (cm_fw->x1_sslt_a11_addr)
#define HFPS_SSLT_A3_ADDR  (cm_fw->x1_sslt_a3_addr + 4u)
#define HFPS_SSLT_A10_ADDR (cm_fw->x1_sslt_a11_addr - 0x2Cu + 4u) /* A_10 top H crop margin for type 6 (stock = 29) */
#define X1_HIV_YB_ADDR     (cm_fw->x1_hiv_yb_addr)
#define HFPS_HIV_YB_ADDR   (cm_fw->hfps_hiv_yb_addr)
#define EEKO_M2_C          (cm_fw->eeko_m1 + 4u * F4_402_STRIDE)
#define EEKO_M2_U          ((cm_fw->eeko_m1 + 4u * F4_402_STRIDE) | 0x40000000u)
#define EEKO_M3_C          (cm_fw->eeko_m1 + 8u * F4_402_STRIDE)
#define EEKO_M3_U          ((cm_fw->eeko_m1 + 8u * F4_402_STRIDE) | 0x40000000u)
static int x1_hiv_patched = 0;
static int hfps_sslt_patched[2];
static uint32_t hfps_sslt_val[2];
static int hfps_hiv_patched = 0;
static int hfps_m2_patched = 0;

/* HIV-V darkframe table (EDMAC ch 0x18, 16 B per line, read every frame; SetEDmac(0x18, R1 = table,
 * R2 = edmac_info) in LVx1_StartPreproPath runs once per frame, ~24.6 calls/s).
 * KI-3 (2026-11-26): mode 13 needs 2070 lines; Canon's table area is valid that far (camera logs 2026-11-27).
 * KI-4 (2026-11-27): Canon's x1 table ends at line 1318 (stock 0x525 + 1); entry 1318 is not table
 * data (0105003A 00005268 ...), so every 1x3 tall mode got a dark half line at raw row 1318 in
 * 8..12-bit lossless (raw type DEFCORRE is taken after HIV; 14-bit CCD is not affected).
 * Fix: the cm_live task copies Canon's table ONCE per LV start into our buffer with entry 1318
 * replaced by entry 1316 (same row parity); the hook then only swaps R1 for our buffer.
 * The first attempt copied 33 KB inside the hook every frame and broke DEFCORRE (M26-2356).
 * Canon memory is only read. */
#define HIV_ROW_BYTES   16u
#define HIV_BAD_ROW     1318u
#define HIV_MAX_ROWS    2112u
#define HIV_HOOK_INSN   0xE3A03101u   /* MOV R3, #0x40000000 (same in 1.1.3 and 1.2.3) */
#define X1_HIV_HOOK     (cm_fw->x1_hiv_hook)
#define X1_HIV_INFO     (cm_fw->x1_hiv_yb_addr - 0x20u)
static uint32_t cm_hiv_raw[(HIV_MAX_ROWS * HIV_ROW_BYTES + 64u) / 4u];
static int cm_hiv_hooked = 0;
static volatile uint32_t cm_hiv_rows = 0;      /* > 0: hook armed for this many lines */
static volatile uint32_t cm_hiv_src = 0;       /* Canon table address last seen by the hook */
static volatile uint32_t cm_hiv_ready_src = 0; /* our buffer holds a copy of this Canon table ... */
static volatile uint32_t cm_hiv_ready_rows = 0;/* ... for this many lines (0 = no valid copy) */
static int cm_hiv_t_poll = 0;

static uint32_t cm_hiv_base(void)
{
    return ((uint32_t)cm_hiv_raw + 63u) & ~63u & ~0x40000000u;
}

static inline void cm_hiv_put(uint32_t off, uint32_t v)
{
    uint32_t c = cm_hiv_base() + off;
    MEM(c) = v;
    MEM(c | 0x40000000u) = v;
}

static inline uint32_t cm_hiv_src_row(uint32_t r)
{
    return (r == HIV_BAD_ROW) ? HIV_BAD_ROW - 2u : r;
}

static void cm_hiv_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    uint32_t rows = cm_hiv_rows;
    uint32_t src = regs[1];
    if (!rows || !cm_1x3_active || regs[2] != X1_HIV_INFO || MEM(X1_HIV_YB_ADDR) + 1u != rows ||
        src < 0x1000u || (src & 3u) || ((src & ~0x40000000u) >= 0x20000000u))
        return;                      /* not our tall x1 path: Canon's table */
    cm_hiv_src = src;
    if (cm_hiv_ready_src != src || cm_hiv_ready_rows != rows)
        return;                      /* copy not ready yet (cm_hiv_poll): Canon's table this frame */
    regs[1] = cm_hiv_base() | 0x40000000u;
}

/* rows > HIV_BAD_ROW + 1: arm the hook. Otherwise disarm (Canon table). */
static int cm_hiv_arm(uint32_t rows)
{
    if (rows <= HIV_BAD_ROW + 1u || rows > HIV_MAX_ROWS)
    {
        cm_hiv_rows = 0;
        cm_hiv_ready_rows = 0;
        if (cm_hiv_hooked) { unpatch_memory(X1_HIV_HOOK); cm_hiv_hooked = 0; }
        return 0;
    }
    if (!cm_hiv_hooked)
    {
        if (MEM(X1_HIV_HOOK) != HIV_HOOK_INSN) return 0;
        if (patch_hook_function(X1_HIV_HOOK, HIV_HOOK_INSN, cm_hiv_hook, "crop_rec: x1 HIV-V table")) return 0;
        cm_hiv_hooked = 1;
    }
    if (cm_hiv_rows != rows) cm_hiv_ready_rows = 0;
    cm_hiv_rows = rows;
    return 1;
}

/* cm_live task: make the copy as soon as the hook has seen Canon's table; then every ~1 s
 * re-check it against Canon's (verified static on camera, changed = 0 over 60 s). */
static void cm_hiv_poll(void)
{
    if (!cm_hiv_rows || !lv || lv_paused || !cm_1x3_active) return;
    uint32_t rows = cm_hiv_rows;
    uint32_t src = cm_hiv_src;
    if (!src) return;
    uint32_t su = src | 0x40000000u;
    if (cm_hiv_ready_src != src || cm_hiv_ready_rows != rows)
    {
        cm_hiv_ready_rows = 0;                     /* hook keeps Canon's table while we copy */
        for (uint32_t r = 0; r < rows; r++)
            for (uint32_t w = 0; w < HIV_ROW_BYTES; w += 4u)
                cm_hiv_put(r * HIV_ROW_BYTES + w, MEM(su + cm_hiv_src_row(r) * HIV_ROW_BYTES + w));
        cm_hiv_ready_src = src;
        cm_hiv_ready_rows = rows;
        cm_hiv_t_poll = get_ms_clock();
        return;
    }
    int t = get_ms_clock();
    if (t - cm_hiv_t_poll < 1000) return;
    cm_hiv_t_poll = t;
    uint32_t du = cm_hiv_base() | 0x40000000u;
    for (uint32_t r = 0; r < rows; r++)
        for (uint32_t w = 0; w < HIV_ROW_BYTES; w += 4u)
        {
            uint32_t v = MEM(su + cm_hiv_src_row(r) * HIV_ROW_BYTES + w);
            if (MEM(du + r * HIV_ROW_BYTES + w) != v)
                cm_hiv_put(r * HIV_ROW_BYTES + w, v);
        }
}


static void cm_apply_hfps_vscale(int enable)
{
    uint32_t out_h = enable ? 61u : 101u;
    uint16_t roi_y_insn = enable ? 0x2200u : 0x68DAu; /* MOVS R2, #0   vs LDR R2, [R3, #12] */
    uint16_t roi_h_insn = enable ? 0x21F4u : 0x6959u; /* MOVS R1, #244 vs LDR R1, [R3, #20] (720*61/180 = 244) */
    if (MEM(EEKO_M2_U + 2 * 4) == 720u && MEM(EEKO_M2_U + 15 * 4) == 16u && MEM(EEKO_M2_U + 17 * 4) == 180u)
    {
        MEM(EEKO_M2_C + 14 * 4) = 9u;
        MEM(EEKO_M2_U + 14 * 4) = 9u;
        MEM(EEKO_M2_C + 16 * 4) = out_h;
        MEM(EEKO_M2_U + 16 * 4) = out_h;
    }
    if (is_5d3_123() && MEM(EEKO_M3_U + 2 * 4) == 720u && MEM(EEKO_M3_U + 15 * 4) == 16u && MEM(EEKO_M3_U + 17 * 4) == 180u)
    {
        MEM(EEKO_M3_C + 14 * 4) = 9u;
        MEM(EEKO_M3_U + 14 * 4) = 9u;
        MEM(EEKO_M3_C + 16 * 4) = out_h;
        MEM(EEKO_M3_U + 16 * 4) = out_h;
    }
    *(volatile uint16_t *)EEKO_ROI_Y_C = roi_y_insn;
    *(volatile uint16_t *)EEKO_ROI_Y_U = roi_y_insn;
    *(volatile uint16_t *)EEKO_ROI_H_C = roi_h_insn;
    *(volatile uint16_t *)EEKO_ROI_H_U = roi_h_insn;
    if (st_roi_patched) { *(volatile uint16_t *)EEKO_ROI_A_C = 0x4411u; *(volatile uint16_t *)EEKO_ROI_A_U = 0x4411u; st_roi_patched = 0; }
    MEM(F4_EEKO_DIRTY_C) = 0u;
    MEM(F4_EEKO_DIRTY_U) = 0u;
    hfps_m2_patched = enable;
}

static void cm_hfps_tall_unpatch(void)
{
    if (hfps_m2_patched)
        cm_apply_hfps_vscale(0);
    if (hfps_hiv_patched) { MEM(HFPS_HIV_YB_ADDR) = 0x2B3u; hfps_hiv_patched = 0; }
    if (hfps_sslt_patched[1]) { unpatch_memory(HFPS_SSLT_A10_ADDR); hfps_sslt_patched[1] = 0; hfps_sslt_val[1] = 0; }
    if (hfps_sslt_patched[0]) { unpatch_memory(HFPS_SSLT_A3_ADDR);  hfps_sslt_patched[0] = 0; hfps_sslt_val[0] = 0; }
}

static void cm_x1_tall_unpatch(void)
{
    x1_l1_active = 0;
    cm_x1_prepro_yd = 0;
    cm_hiv_arm(0);
    if (x1_hiv_patched) { MEM(X1_HIV_YB_ADDR) = 0x525u; x1_hiv_patched = 0; }
    if (x1_sslt_patched[1]) { unpatch_memory(X1_SSLT_A11_ADDR); x1_sslt_patched[1] = 0; x1_sslt_val[1] = 0; }
    if (x1_sslt_patched[0]) { unpatch_memory(X1_SSLT_A3_ADDR); x1_sslt_patched[0] = 0; x1_sslt_val[0] = 0; }
    for (int k = 7; k >= 0; k--)
        if (x1_lbuf_patched[k]) { unpatch_memory(x1_lbuf_tbl[k][0]); x1_lbuf_patched[k] = 0; }
}

static int cm_x1_lbuf_patch(void)
{
    if (!x1_l1_hooked)
    {
        if (MEM(L1_5D3C_ADDR) != L1_5D3C_INSN || MEM(L1_5F54_ADDR) != L1_5F54_INSN)
            return 0;
        if (patch_hook_function(L1_5D3C_ADDR, L1_5D3C_INSN, x1_l1_5d3c_hook, "crop_rec: x1 L1 5D3C"))
            return 0;
        if (patch_hook_function(L1_5F54_ADDR, L1_5F54_INSN, x1_l1_5f54_hook, "crop_rec: x1 L1 5F54"))
        {
            unpatch_memory(L1_5D3C_ADDR);
            return 0;
        }
        x1_l1_hooked = 1;
    }
    for (int k = 0; k < 8; k++)
        if (!x1_lbuf_patched[k] && MEM(x1_lbuf_tbl[k][0]) != x1_lbuf_tbl[k][1])
            return 0;
    for (int k = 0; k < 8; k++)
    {
        if (!x1_lbuf_patched[k])
        {
            if (patch_instruction(x1_lbuf_tbl[k][0], x1_lbuf_tbl[k][1], x1_lbuf_tbl[k][2], "crop_rec: x1 L0..L4"))
            {
                cm_x1_tall_unpatch();
                return 0;
            }
            x1_lbuf_patched[k] = 1;
        }
    }
    x1_l1_active = 1;
    return 1;
}

static int cm_x1_tall_patch(void)
{
    int yd = 0;
    cm_get_tall_params(cm_live_mode, &yd, 0, 0, 0, 0, 0);
    if (yd <= 0) return 0;
    uint32_t prepro_yd = (yd > 662) ? 662u : (uint32_t)yd;
    /* SSLT, prepro regs and HIV ch 0x18 must all see the same height (1950 lines, mode 13: 2070). */
    int yb_ok = x1_hiv_patched || MEM(X1_HIV_YB_ADDR) == 0x525u; /* same condition as the HIV yb write below */
    if ((uint32_t)yd > prepro_yd && yb_ok)
        prepro_yd = (uint32_t)yd;    /* KI-3: Canon's HIV table area is valid for 2070 lines */
    /* KI-4: our copy of the HIV table without Canon's bad entry 1318 (falls back to Canon's table) */
    cm_hiv_arm(yb_ok ? 0x525u + prepro_yd - 30u + 1u : 0u);
    cm_x1_prepro_yd = prepro_yd;
    uint32_t raw_v = 0x528u + prepro_yd - 30u; /* SSLT input = prepro output = HIV ch 0x18 lines (1950 / 2070) */
    uint32_t ss_h  = (raw_v - 48u) & ~31u;
    if (ss_h > 1888u) ss_h = 1888u;
    uint32_t new_a3  = raw_v - ss_h;
    uint32_t new_a11 = new_a3 - 37u;

    if (!cm_x1_lbuf_patch()) return 0;

    for (int i = 0; i < S4_P1_WORDS; i++) x1_p1[i] = MEM(SS_X1_P1 + 4 * i);
    x1_p1[0x1C / 4] = ss_h;
    for (int i = 0; i < S4_P3_WORDS; i++) x1_p3[i] = MEM(SS_X1_P3 + 4 * i);
    x1_p3[0x24 / 4] = ss_h + 8u;
    x1_p3[0x40 / 4] = ss_h + 7u;

    if (!e3_hooked)
    {
        if (MEM(SS_ADDR) != SS_I0 || MEM(SS_ADDR + 4) != SS_I1) return 0;
        if (patch_hook_function(SS_ADDR, SS_I0, e3_hook, "crop_rec: SSLT tables")) return 0;
        e3_hooked = 1;
    }
    if (x1_sslt_patched[0] && x1_sslt_val[0] != new_a3)
    {
        unpatch_memory(X1_SSLT_A3_ADDR);
        x1_sslt_patched[0] = 0;
        x1_sslt_val[0] = 0;
    }
    if (x1_sslt_patched[1] && x1_sslt_val[1] != new_a11)
    {
        unpatch_memory(X1_SSLT_A11_ADDR);
        x1_sslt_patched[1] = 0;
        x1_sslt_val[1] = 0;
    }
    if (!x1_sslt_patched[0])
    {
        if (MEM(X1_SSLT_A3_ADDR) != 38u) return 0;
        if (patch_memory(X1_SSLT_A3_ADDR, 38u, new_a3, "crop_rec: x1 tall SSLT A3"))
        {
            cm_x1_tall_unpatch();
            return 0;
        }
        x1_sslt_patched[0] = 1;
        x1_sslt_val[0] = new_a3;
    }
    if (!x1_sslt_patched[1])
    {
        if (MEM(X1_SSLT_A11_ADDR) != 1u) return 0;
        if (patch_memory(X1_SSLT_A11_ADDR, 1u, new_a11, "crop_rec: x1 tall SSLT A11"))
        {
            cm_x1_tall_unpatch();
            return 0;
        }
        x1_sslt_patched[1] = 1;
        x1_sslt_val[1] = new_a11;
    }
    if (x1_hiv_patched || MEM(X1_HIV_YB_ADDR) == 0x525u)
    {
        MEM(X1_HIV_YB_ADDR) = 0x525u + prepro_yd - 30u;
        x1_hiv_patched = 1;
    }
    e3_mode = 2;
    e3_active = 1;
    return 1;
}

static int cm_hfps_tall_patch(void)
{
    uint32_t y_shift = cm_hfps_y_shift(cm_live_mode);
    if (y_shift == 0u)
    {
        if (hfps_hiv_patched) { MEM(HFPS_HIV_YB_ADDR) = 0x2B3u; hfps_hiv_patched = 0; }
        if (hfps_sslt_patched[1]) { unpatch_memory(HFPS_SSLT_A10_ADDR); hfps_sslt_patched[1] = 0; hfps_sslt_val[1] = 0; }
        if (hfps_sslt_patched[0]) { unpatch_memory(HFPS_SSLT_A3_ADDR);  hfps_sslt_patched[0] = 0; hfps_sslt_val[0] = 0; }
        e3_active = 0;
        return 1;
    }
    uint32_t new_a3  = 36u + y_shift;
    uint32_t new_a10 = 29u + y_shift;

    /* Keep SSLT output height at 100% stock 656 lines (and p3 at stock 663 lines) so L0..L4,
     * 0x302(k=2), and EEKO_K2 stay 100% stock; shift top crop margin A_10 by +y_shift so the
     * 642-line 1:1 preview window sits vertically centered inside 1040p/1080p/960p! */
    for (int i = 0; i < S4_P1_WORDS; i++) x1_p1[i] = MEM(SS_720_P1 + 4 * i);
    for (int i = 0; i < S4_P3_WORDS; i++) x1_p3[i] = MEM(SS_720_P3 + 4 * i);

    if (!e3_hooked)
    {
        if (MEM(SS_ADDR) != SS_I0 || MEM(SS_ADDR + 4) != SS_I1) return 0;
        if (patch_hook_function(SS_ADDR, SS_I0, e3_hook, "crop_rec: SSLT tables")) return 0;
        e3_hooked = 1;
    }
    if (hfps_sslt_patched[0] && hfps_sslt_val[0] != new_a3)
    {
        unpatch_memory(HFPS_SSLT_A3_ADDR);
        hfps_sslt_patched[0] = 0;
        hfps_sslt_val[0] = 0;
    }
    if (hfps_sslt_patched[1] && hfps_sslt_val[1] != new_a10)
    {
        unpatch_memory(HFPS_SSLT_A10_ADDR);
        hfps_sslt_patched[1] = 0;
        hfps_sslt_val[1] = 0;
    }
    if (!hfps_sslt_patched[0])
    {
        if (MEM(HFPS_SSLT_A3_ADDR) != 36u) return 0;
        if (patch_memory(HFPS_SSLT_A3_ADDR, 36u, new_a3, "crop_rec: hfps SSLT A3"))
        {
            cm_hfps_tall_unpatch();
            return 0;
        }
        hfps_sslt_patched[0] = 1;
        hfps_sslt_val[0] = new_a3;
    }
    if (!hfps_sslt_patched[1])
    {
        if (MEM(HFPS_SSLT_A10_ADDR) != 29u) return 0;
        if (patch_memory(HFPS_SSLT_A10_ADDR, 29u, new_a10, "crop_rec: hfps SSLT A10"))
        {
            cm_hfps_tall_unpatch();
            return 0;
        }
        hfps_sslt_patched[1] = 1;
        hfps_sslt_val[1] = new_a10;
    }
    if (hfps_hiv_patched || MEM(HFPS_HIV_YB_ADDR) == 0x2B3u)
    {
        MEM(HFPS_HIV_YB_ADDR) = 0x2B3u + y_shift;
        hfps_hiv_patched = 1;
    }
    e3_mode = 3;
    e3_active = 1;
    return 1;
}

static void cm_apply_x1_vscale(int anam)
{
    /* EEKO_K1 stock (C0F11 off) and EEKO_M1 header stock (1904x1274) */
    MEM(EEKO_K1_C +  0 * 4) = 1u;  MEM(EEKO_K1_U +  0 * 4) = 1u;
    MEM(EEKO_K1_C +  1 * 4) = 1u;  MEM(EEKO_K1_U +  1 * 4) = 1u;
    MEM(EEKO_K1_C +  2 * 4) = 1u;  MEM(EEKO_K1_U +  2 * 4) = 1u;
    MEM(EEKO_K1_C +  3 * 4) = 1u;  MEM(EEKO_K1_U +  3 * 4) = 1u;
    MEM(EEKO_K1_C + 10 * 4) = 49u; MEM(EEKO_K1_U + 10 * 4) = 49u;
    MEM(EEKO_K1_C + 11 * 4) = 44u; MEM(EEKO_K1_U + 11 * 4) = 44u;

    static const uint32_t m1_hdr_stock[8] = { 1904, 1920, 1274, 1280, 120, 119, 640, 637 };
    volatile uint32_t * hdst_c = (volatile uint32_t *)EEKO_M1_C;
    volatile uint32_t * hdst_u = (volatile uint32_t *)EEKO_M1_U;
    for (int i = 0; i < 8; i++)
    {
        hdst_c[i] = m1_hdr_stock[i];
        hdst_u[i] = m1_hdr_stock[i];
    }

    /* Keep 0x402 mode 1 & ROI 100% stock (720x480): with 3:1 L0 skip, 1920/3 = 640 rows
     * scale by stock 3/8 -> exact 720x240 (3:1) at LCD y=0..239 with full RGB colors. */
    static const uint32_t m1_stock[10] = { 0, 0, 0, 0, 1, 1, 3, 4, 3, 4 };
    volatile uint32_t * dst_c = (volatile uint32_t *)(EEKO_M1_C + 0x20u);
    volatile uint32_t * dst_u = (volatile uint32_t *)(EEKO_M1_U + 0x20u);
    for (int i = 0; i < 10; i++)
    {
        dst_c[i] = m1_stock[i];
        dst_u[i] = m1_stock[i];
    }

    *(volatile uint16_t *)EEKO_ROI_H_C = 0x6959u;
    *(volatile uint16_t *)EEKO_ROI_H_U = 0x6959u;
    *(volatile uint16_t *)EEKO_ROI_Y_C = 0x68DAu;
    *(volatile uint16_t *)EEKO_ROI_Y_U = 0x68DAu;
    if (st_roi_patched) { *(volatile uint16_t *)EEKO_ROI_A_C = 0x4411u; *(volatile uint16_t *)EEKO_ROI_A_U = 0x4411u; st_roi_patched = 0; }
    (void)anam;
    if (lv && lv_dispsize == 1 && cm_raw_is_x1(shamem_read(REG_RAW)) && MEM(0x01E8053C + 0x10) == 1)
    {
        if (shamem_read(0xC0F38458) != 0xD88D0000u)
            EngDrvOutLV(0xC0F38458, 0xD88D0000u);
    }
}

/* Unpatch all hooks, ROM patches, and Eeko RAM tables without writing live sensor registers.
 * When LiveView is active, callers use cm_live_disarm() which pauses LV around this function
 * so SSLT and Eeko never see mismatched tables mid-frame. */
/* KI-1 / KI-2 (2026-11-27): x5 1:1 pan. Canon's LVx5_StartPreproPath (1.1.3 0xFF48A330, 1.2.3 0xFF494248)
 * loads the zoom box position X = LDRH [R4,#0x2C], Y = LDRH [R4,#0x2E] and calls SSLT_SetWinOffset
 * (1.1.3 0xFF33E6C0, 1.2.3 0xFF345010; r0 = table, r1 = X, r2 = Y). When X/Y change, SetWinOffset re-runs
 * the SSLT parser, which writes C0F383D4/DC = (Y << 16 | X >> 2, (Y + 1288) << 16 | (X + 1948) >> 2)
 * (type 7 margins A_8 = A_10 = 0). Canon's box logic is for its own 1196x792 window, so with our
 * 1948x1288 SSLT the window lands outside the raw; cm_live_task used to rewrite it <= 10 ms later, not
 * synced to the frame (race: pink/frozen LV, compress ASSERT, Canon VramStage.c:891 crash).
 * Fix: hook the instruction between the LDRHs and the BL and give SetWinOffset our X/Y, so Canon
 * writes our window itself, at its own time. Mapping (same as the old cm_live_task code): our
 * x0 = (Canon X - 376) & ~7 (376 = (1948 - 1196) / 2, keeps Canon's box centre), clamped, y0 = S4_Y;
 * locked presets (7..9) always S4_X. Before the first pan the window stays at S4_X. */
#define X5_PAN_HOOK      (cm_fw->x5_pan_hook)
#define X5_PAN_INSN      0xE5940050u   /* LDR R0, [R4, #0x50] (same in 1.1.3 and 1.2.3) */
static int cm_pan_hooked = 0;
static volatile int cm_pan_on = 0;          /* hook may change X/Y */
static volatile int cm_pan_cx = -1;         /* Canon X seen last (-1 = none since arm) */
static volatile uint32_t cm_pan_x0 = S4_X;  /* our window X */
static volatile uint32_t cm_pan_calls = 0;

static void cm_pan_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    int m = cm_live_armed;
    if (!cm_pan_on || !e3_active || !cm_mode_is_x5(m)) return;
    int cx = (int)(regs[1] & 0xFFFFu);
    uint32_t x0 = cm_pan_x0;
    if (m <= 3)
    {
        if (cm_pan_cx >= 0 && cx != cm_pan_cx)
        {
            int x = (cx - 376) & ~7;
            if (x < 152) x = 152;
            if (x > S4_X_MAX) x = S4_X_MAX;
            x0 = (uint32_t)x;
        }
    }
    else
        x0 = cm_s4_x();
    cm_pan_cx = cx;
    cm_pan_x0 = x0;
    regs[1] = x0;
    regs[2] = S4_Y;
    cm_pan_calls++;
}

static void cm_pan_unhook(void)
{
    cm_pan_on = 0;
    if (cm_pan_hooked) { unpatch_memory(X5_PAN_HOOK); cm_pan_hooked = 0; }
}

/* 1 = hook installed; 0 = not (cm_live_task then keeps the old rewrite) */
static int cm_pan_hook_arm(void)
{
    cm_pan_on = 0;
    cm_pan_cx = -1;
    cm_pan_x0 = cm_s4_x();
    if (!cm_pan_hooked)
    {
        if (MEM(X5_PAN_HOOK) != X5_PAN_INSN) return 0;
        if (patch_hook_function(X5_PAN_HOOK, X5_PAN_INSN, cm_pan_hook, "crop_rec: x5 pan window")) return 0;
        cm_pan_hooked = 1;
    }
    cm_pan_on = 1;
    return 1;
}

static void cm_live_unpatch_all(int restore_sensor_direct)
{
    int was_x1_anam = cm_mode_is_x1_anam(cm_live_armed);
    int was_hfps    = cm_mode_is_hfps(cm_live_armed);
    cm_1x3_active = 0;
    cm_engio_vidmode_ok = 0;
    cm_cmos_vidmode_ok = 0;
    if (cm_1x3_hooked)
    {
        unpatch_memory(ENGIO_WRITE_ADDR);
        unpatch_memory(ADTG_WRITE_ADDR);
        unpatch_memory(CMOS_WRITE_ADDR);
        cm_1x3_hooked = 0;
    }
    if (was_x1_anam)
    {
        cm_x1_tall_unpatch();
        if (restore_sensor_direct && lv && is_movie_mode())
            cm_restore_stock_x1_sensor();
    }
    else if (was_hfps)
    {
        cm_hfps_tall_unpatch();
        if (restore_sensor_direct && lv && is_movie_mode() && MEM(LV_STATE_ADDR + 0x08) == 1)
            cm_restore_stock_x1_sensor();
    }
    cm_pan_unhook();
    e3_active = 0;
    e1_active = 0;
    f4_mod = 0;
    s4_unpatch();
    if (f4_m1_patched)
    {
        cm_apply_x1_vscale(0);
        f4_m1_patched = 0;
    }
    if (f4_eeko_patched)
    {
        for (int i = 0; i < 14; i++)
        {
            MEM(F4_EEKO_K5 + 4 * i) = f4_eeko_orig[i];
            MEM(F4_EEKO_K5C + 4 * i) = f4_eeko_orig[i];
        }
        f4_set_402_m5(768, 5, 8);
        f4_eeko_patched = 0;
    }
    cm_live_armed = 0;
}

static void cm_live_disarm(void)
{
    db_off();
    if (!cm_live_armed) return;
    /* Safe disarm: if LiveView is actively running in movie mode, pause LV FIRST (dropping from x5/x10
     * to x1 beforehand if needed) so SSLT/Eeko DMA is completely stopped while we unpatch L0..L4,
     * SSLT margins, and Eeko tables, then resume LV cleanly with 100% stock Canon state. */
    if (lv && !lv_paused && is_movie_mode() && !RECORDING && !gui_menu_shown())
    {
        cm_1x3_active = 0;
        cm_engio_vidmode_ok = 0;
        cm_cmos_vidmode_ok = 0;
        if (lv_dispsize != 1)
        {
            set_lv_zoom(1);
            for (int w = 0; w < 50 && lv &&
                 (lv_dispsize != 1 || (!cm_raw_is_x1(shamem_read(REG_RAW)) && !cm_raw_is_720p(shamem_read(REG_RAW))) || MEM(0x01E8053C + 0x10) != 1); w++)
                msleep(20);
        }
        if (lv && !lv_paused && !RECORDING && !gui_menu_shown())
        {
            gui_uilock(UILOCK_EVERYTHING);
            PauseLiveView();
            msleep(200);
            cm_live_unpatch_all(0);
            cm_clear_lv_vram();
            ResumeLiveView();
            gui_uilock(UILOCK_NONE);
            for (int w = 0; w < 100 && !lv; w++) msleep(20);
            for (int w = 0; w < 50 && lv &&
                 ((!cm_raw_is_x1(shamem_read(REG_RAW)) && !cm_raw_is_720p(shamem_read(REG_RAW))) || MEM(0x01E8053C + 0x10) != 1); w++)
                msleep(20);
            for (int w = 0; w < 10 && lv && is_movie_mode() && !gui_menu_shown(); w++)
                msleep(50);
            return;
        }
    }
    cm_live_unpatch_all(1);
}

static int cm_live_arm(int mode)
{
    if (!is_5d3()) { return 0; }

    if (cm_mode_is_x1_anam(mode) || cm_mode_is_hfps(mode))
    {
        if (f4_install()) { return 0; }
        if (!cm_1x3_hooked)
        {
            if (MEM(CMOS_WRITE_ADDR) != CMOS_WRITE_I0 || MEM(CMOS_WRITE_ADDR + 4) != CMOS_WRITE_I1 ||
                MEM(ADTG_WRITE_ADDR) != ADTG_WRITE_I0 || MEM(ADTG_WRITE_ADDR + 4) != ADTG_WRITE_I1 ||
                MEM(ENGIO_WRITE_ADDR) != ENGIO_WRITE_I0 || MEM(ENGIO_WRITE_ADDR + 4) != ENGIO_WRITE_I1)
            { return 0; }
            if (patch_hook_function(CMOS_WRITE_ADDR, CMOS_WRITE_I0, cm_cmos_hook, "crop_rec: CMOS 1x3"))
            { return 0; }
            if (patch_hook_function(ADTG_WRITE_ADDR, ADTG_WRITE_I0, cm_adtg_hook, "crop_rec: ADTG 1x3"))
            { return 0; }
            if (patch_hook_function(ENGIO_WRITE_ADDR, ENGIO_WRITE_I0, cm_engio_hook, "crop_rec: ENGIO tall 1x3"))
            { return 0; }
            cm_1x3_hooked = 1;
        }
        cm_1x3_cmos_cnt = 0;
        cm_1x3_adtg_cnt = 0;
        cm_1x3_active = 1;
        /* Defer L0..L4 & tall SSLT patching to cm_zoom_to_x1() while LV is paused so
         * LiveView never flashes garbled pink/green frames before PauseLiveView(). */
        if (cm_mode_is_x1_anam(mode))
            f4_m1_patched = 1;
        cm_live_armed = mode;
        return 1;
    }

    if (lv && shamem_read(REG_RAW) == RAW_5D3_X5) { return 0; }
    if (MEM(SS_X1_P1 + 0xCC) != 0x900 || MEM(SS_X1_P1 + 0xD0) != 0x900 || MEM(SS_X1_P1 + 0xD4) != 0x80 ||
        MEM(SS_X5_P1) != 7 || MEM(SS_X5_P1 + 0x14) != 1168 || MEM(SS_X5_P1 + 0x1C) != 784 ||
        MEM(SS_X5_P1 + 0x28) != 1500 || MEM(SS_X5_P1 + 0x2C) != 300 ||
        MEM(SS_X5_P3 + 0x20) != 0x4AC || MEM(SS_X5_P3 + 0x24) != 0x318 ||
        MEM(SS_X5_P3 + 0x3C) != 0x4AC || MEM(SS_X5_P3 + 0x40) != 0x317 ||
        MEM(SS_X1_P3 + 0x20) != 0x79C || MEM(SS_X1_P3 + 0x24) != 0x508 ||
        MEM(SS_X1_P3 + 0x3C) != 0x79C || MEM(SS_X1_P3 + 0x40) != 0x507)
    { return 0; }
    for (int k = 0; k < 4; k++)
        if (!s4_patched[k] && MEM(s4_tbl[k][0]) != s4_tbl[k][1])
        { return 0; }

    for (int i = 0; i < S4_P1_WORDS; i++) s4_p1[i] = MEM(SS_X5_P1 + 4 * i);
    s4_p1[0x14 / 4] = 1920;
    s4_p1[0x1C / 4] = 1280;
    s4_p1[0x28 / 4] = S4_X;
    s4_p1[0x2C / 4] = S4_Y;
    for (int i = 0; i < 3; i++) s4_p1[0xCC / 4 + i] = MEM(SS_X1_P1 + 0xCC + 4 * i);
    for (int i = 0; i < S4_P3_WORDS; i++) s4_p3[i] = MEM(SS_X5_P3 + 4 * i);
    s4_p3[0x20 / 4] = 0x79C;
    s4_p3[0x24 / 4] = 0x508;
    s4_p3[0x3C / 4] = 0x79C;
    s4_p3[0x40 / 4] = 0x507;

    /* hi-res presets 7..9: wide SSLT + stitch (falls back to the stock 1948 window) */
    hw_lbuf_unpatch();
    hw_p = 0;
    hw_x = S4_X;
    hw_303_n = 0;
    {
        uint32_t p = hw_width_for_mode(mode);
        st_on = (mode == 7 || mode == 8 || mode == 9);
        st_l4x1 = ST_L4X1;
        if (mode == 7) { st_xl = 128; st_xr = 1280; st_kin = 2; st_kout = 1; st_vnum = 33; st_roi_h = 0x21C6u; }
        else if (mode == 9) { st_xl = 0; st_xr = 1664; st_kin = 26; st_kout = 9; st_vnum = 23; st_roi_h = 0x218Au; st_l4x1 = 224u; }
        else { st_xl = ST_XL; st_xr = ST_XS; st_kin = 8; st_kout = 3; st_vnum = 25; st_roi_h = 0x2196u; }

        st_buf[0] = st_buf[1] = st_cnt[0] = st_cnt[1] = st_rr = 0; st_tog = 0;
        st_pair_ok = 0; st_wbuf = ST_HD_B; st_show = ST_HD_A;
        db_l = db_fails = 0;
        if (p)
        {
            hw_p = p;
            hw_calc(p);
            /* 3.1K: shown source = L0 64..3136 -> centre it on the active centre 1944 (3324 + 344 = 3668 <= 3700) */
            if (st_on && p == 3324u) hw_x = (mode == 7) ? 280u : 344u;
            if (!hw_fits() || !hw_lbuf_patch()) { hw_lbuf_unpatch(); hw_p = 0; hw_x = S4_X; }
        }
    }
    if (hw_p)
    {
        s4_p1[0x28 / 4] = hw_x;
        s4_p1[0xA4 / 4] = HW_OFF;
        s4_p1[0xA8 / 4] = HW_OFF;
        s4_p1[0xCC / 4] = HW_S01 - hw_lb[0];
        s4_p1[0xD0 / 4] = HW_S01 - hw_lb[1];
        s4_p1[0xD4 / 4] = HW_S2 - hw_lb[2];
        s4_p1[0xD8 / 4] = HW_S3 - hw_lb[3];
        s4_p1[0xDC / 4] = HW_S4 - hw_lb[4];
        s4_p3[0x20 / 4] = hw_p;
        s4_p3[0x3C / 4] = hw_p;
    }

    if (!e3_hooked)
    {
        if (MEM(SS_ADDR) != SS_I0 || MEM(SS_ADDR + 4) != SS_I1) { hw_lbuf_unpatch(); hw_p = 0; return 0; }
        if (patch_hook_function(SS_ADDR, SS_I0, e3_hook, "crop_rec: SSLT tables")) { hw_lbuf_unpatch(); hw_p = 0; return 0; }
        e3_hooked = 1;
    }
    if (!e1_install("3x")) { hw_lbuf_unpatch(); hw_p = 0; return 0; }
    e1_cap[0] = hw_p ? 0xA00000u : e1_map[0][3];
    e1_cap[1] = hw_p ? 0xA00000u : e1_map[1][3];
    if (f4_install()) { hw_lbuf_unpatch(); hw_p = 0; return 0; }

    /* A_9 (processed width = 3744 - A_9) depends on the preset now: re-patch if a value is in place */
    if (s4_patched[2]) { unpatch_memory(s4_tbl[2][0]); s4_patched[2] = 0; }
    for (int k = 0; k < 4; k++)
    {
        if (!s4_patched[k])
        {
            uint32_t nv = (k == 2 && cm_s4_w() != S4_W) ? 3744u - cm_s4_w() : s4_tbl[k][2];
            if (patch_memory(s4_tbl[k][0], s4_tbl[k][1], nv, "crop_rec: S4 SSLT type 7 margins"))
            {
                s4_unpatch();
                return 0;
            }
            s4_patched[k] = 1;
        }
    }

    for (int i = 0; i < 14; i++)
    {
        MEM(F4_EEKO_K5 + 4 * i) = f4_k5_word(i);
        MEM(F4_EEKO_K5C + 4 * i) = f4_k5_word(i);
    }
    hw_402_apply();
    f4_eeko_patched = 1;
    f4_mod = 1;
    e1_active = 1;
    e3_mode = 1;
    e3_active = 1;
    cm_live_armed = mode;
    cm_pan_hook_arm();
    return 1;
}


/* Canon MENU / PLAY press stops LV the same way PauseLiveView does -> Err 70 (hAbortSem) if the hi-res double pass
 * is installed. The raw key event reaches this CBR in the
 * GUI task before Canon handles it: uninstall the double pass there (db_off restores Canon's callback, rescues a pending
 * replay; an in-flight right pass completes into Canon's own callback) and hold it off until LV has been stable again. */
static unsigned int cm_key_cbr(unsigned int raw_event)
{
    int key = ((int *)raw_event)[1];
    if (key == 6 || key == 0xB)   /* BGMT_MENU, BGMT_PLAY (5D3) */
    {
        db_hold_ms = get_ms_clock();
        if (db_inst)
        {
            db_off();
            for (int w = 0; w < 12 && db_state != 0; w++) msleep(10);   /* let an in-flight half finish */
        }
    }
    return 1;
}


/* ML FPS override OFF -> fps_reset() writes Canon's stock TimerB (sensor_timing_table_original) straight to
 * C0F06014, bypassing our ENGIO hook. Presets with a longer frame (3x3: TB 1001..1330, 5.4K: 2395) then never
 * finish a frame -> LV/GUI freeze (2026-12-08, 1.2.3, 3x3 50p: override 25 -> off). While our tall frame is
 * active and TimerB is back at Canon's stock value, put our timers back. Our hook never leaves stock TimerB
 * on a tall frame, so this only fires after ML's reset. Override faster than the preset is not handled. */
static void cm_timer_guard(void)
{
    if (!cm_1x3_active || !lv || lv_paused || !is_movie_mode()) return;
    int mode = cm_live_mode;
    if (cm_live_armed != mode) return;
    int yd = 0, ta = 0, tb = 0, ota = 0, otb = 0;
    cm_get_tall_params(mode, &yd, 0, &ta, &tb, &ota, &otb);
    if (yd <= 0 || tb <= 0 || otb <= 0 || tb <= otb) return;
    int hfps = cm_mode_is_hfps(mode);
    if (hfps ? !cm_x1_is_720p_path() : !(cm_x1_is_1080p_path() && MEM(LV_STATE_ADDR + 0x08) == 0)) return;
    uint32_t tall = (((hfps ? 0x02B6u : 0x0528u) + (uint32_t)yd) << 16) | 0x011Bu;
    if (shamem_read(0xC0F06804) != tall) return;
    if ((shamem_read(0xC0F06014) & 0xFFFF) != (uint32_t)(otb - 1)) return;
    uint32_t a = (uint32_t)((ta > 0 ? ta : ota) - 1);
    EngDrvOutLV(0xC0F06008, a | (a << 16));
    EngDrvOutLV(0xC0F06014, (uint32_t)(tb - 1));
    EngDrvOutLV(0xC0F06000, 1);
}

static void cm_live_task(void * unused)
{
    uint32_t cur_win_s = S4_WIN_S, cur_win_e = S4_WIN_E;
    uint32_t pan_seen = 0;
    int pan_stale = 1000;
    int target_zoom_done = 0;
    int was_lv = 0;
    int first_boot = 1;
    uint32_t prev_fm = 0xFFFFFFFFu;
    cm_recompute_mode();
    msleep(500);
    cm_recompute_mode();
    while (1)
    {
        cm_sync_shared_mode();
        /* mlv_lite calls PauseLiveView() right after a recording ends (and ResumeLiveView() after the card writes).
         * Canon aborts the Eeko path there; a double pass installed/in flight at that moment never acks the abort
         * (Err 70). The double pass now stays on during a raw recording; mlv_lite asks before PauseLiveView
         * (cm_stop_handshake). Off while Canon H.264 records, while LV is paused and for 4 s after either. */
        if (RECORDING_H264 || lv_paused || !lv || gui_menu_shown()) db_hold_ms = get_ms_clock();
        if (db_block && (lv_paused || get_ms_clock() - db_block_ms > 3000)) db_block = 0;
        db_poll(lv && is_movie_mode() && !RECORDING_H264 && !lv_paused && (get_ms_clock() - db_hold_ms) > 4000);
        cm_hiv_poll();
        cm_timer_guard();   /* also while the ML menu is open: that is where FPS override is switched off */
        {
            static int pad_prev = 0;
            int on = lv && !lv_paused;
            if (on && !pad_prev && !RECORDING && cm_mode_is_x1_anam(cm_live_armed)) cm_fill_1x3_pads();
            pad_prev = on;
        }
        if (!lv || !is_movie_mode())
        {
            was_lv = 0;
            target_zoom_done = 0;
            msleep(100);
            continue;
        }
        if (gui_menu_shown())
        {
            target_zoom_done = 0;
            msleep(50);
            continue;
        }
        if (!was_lv)
        {
            /* Wait for Canon LV x1 display state to come up cleanly before arming/zooming
             * (prevents cold-boot x5 Eeko freeze when ML + Canon are still initializing). */
            for (int w = 0; w < 50 && lv && is_movie_mode() && !gui_menu_shown() &&
                 ((!cm_raw_is_x1(shamem_read(REG_RAW)) && !cm_raw_is_720p(shamem_read(REG_RAW))) || MEM(0x01E8053C + 0x10) != 1); w++)
                msleep(20);
            int settle_steps = first_boot ? 22 : 12; /* 1100 ms on cold boot, 600 ms after PLAY */
            for (int w = 0; w < settle_steps && lv && is_movie_mode() && !gui_menu_shown(); w++)
                msleep(50);
            if (!lv || !is_movie_mode() || gui_menu_shown())
                continue;
            was_lv = 1;
            first_boot = 0;
            target_zoom_done = 0;
        }
        uint32_t raw = lv ? shamem_read(REG_RAW) : 0;
        /* The loop can miss a short LV-off window (Canon MENU/PLAY), then target_zoom_done and was_lv stay 1 while
         * Canon restarts LV as x1 -> no re-zoom to x5, hi-res patches run on the x1 pipeline (garbage + "!" zoom icon) until the next
         * MENU press. Watchdog independent of the polling: x5 preset armed, LV x1 (zoom 1) for > 1.5 s although "zoom done" -> redo the zoom. */
        {
            static uint32_t x1w_ms = 0;
            if (cm_mode_is_x5(cm_live_armed) && !RECORDING && !lv_paused && lv_dispsize == 1 && cm_raw_is_x1(raw) && target_zoom_done)
            {
                uint32_t nw = get_ms_clock();
                if (!x1w_ms) x1w_ms = nw;
                else if (nw - x1w_ms > 1500) { target_zoom_done = 0; x1w_ms = 0; }
            }
            else x1w_ms = 0;
        }
        cm_recompute_mode();
        int is_720_lv = (MEM(LV_STATE_ADDR + 0x08) == 1);
        int want = cm_live_mode;
        if (cm_mode_is_hfps(want) && !is_720_lv) want = 0;
        else if (!cm_mode_is_hfps(want) && want > 0 && is_720_lv) want = 0;
        if (cm_live_armed != want)
        {
            if (RECORDING)
            {
                msleep(50);
                continue;
            }
            msleep(250);
            if (RECORDING || gui_menu_shown() || !lv || !is_movie_mode())
                continue;
            cm_recompute_mode();
            raw = lv ? shamem_read(REG_RAW) : 0;
            is_720_lv = (MEM(LV_STATE_ADDR + 0x08) == 1);
            want = cm_live_mode;
            if (cm_mode_is_hfps(want) && !is_720_lv) want = 0;
            else if (!cm_mode_is_hfps(want) && want > 0 && is_720_lv) want = 0;
            target_zoom_done = 0;
            if (cm_mode_is_x5(cm_live_armed) && cm_mode_is_x5(want) &&
                hw_width_for_mode(cm_live_armed) == hw_width_for_mode(want) &&
                !((cm_live_armed == 7 || cm_live_armed == 8 || cm_live_armed == 9) && cm_live_armed != want))   /* hi-res presets differ in stitch geometry */
            {
                cm_live_armed = want;
                continue;
            }
            if (cm_mode_is_x1_anam(cm_live_armed) && cm_mode_is_x1_anam(want))
            {
                int old_grp = (cm_live_armed >= 13) ? cm_live_armed : 0;
                int new_grp = (want >= 13) ? want : 0;
                int need_rebuild = (cm_1x3_cmos_cnt == 0 || cm_1x3_adtg_cnt == 0 ||
                                    old_grp != new_grp);
                cm_live_armed = want;
                if (lv && is_movie_mode())
                {
                    if (need_rebuild)
                    {
                        cm_1x3_cmos_cnt = 0;
                        cm_1x3_adtg_cnt = 0;
                        cm_zoom_to_x1();
                    }
                    cm_apply_x1_vscale(1);
                }
                continue;
            }
            if (cm_mode_is_hfps(cm_live_armed) && cm_mode_is_hfps(want))
            {
                cm_live_armed = want;
                if (lv && is_movie_mode() && cm_x1_is_720p_path())
                {
                    cm_1x3_cmos_cnt = 0;
                    cm_1x3_adtg_cnt = 0;
                    cm_zoom_to_x1();
                }
                continue;
            }
            if (cm_live_armed)
                cm_live_disarm();
            if (!want)
            {
                target_zoom_done = 1;
                msleep(100);
                continue;
            }
            if (cm_mode_is_x1_anam(want) || cm_mode_is_hfps(want))
            {
                int arm_ok = cm_live_arm(want);
                if (arm_ok)
                {
                    if (lv && is_movie_mode())
                    {
                        cm_zoom_to_x1();
                        if (cm_mode_is_x1_anam(want))
                            cm_apply_x1_vscale(1);
                    }
                    prev_fm = MEM(LV_STATE_ADDR + 0x04);
                }
                msleep(100);
                continue;
            }
            /* want == 1..3 or 7..9 (x5 1:1 modes): cm_live_disarm() already restored clean x1 if needed */
            if (lv && shamem_read(REG_RAW) == RAW_5D3_X5)
                cm_zoom_to_x1();
            cur_win_s = S4_WIN_S;
            cur_win_e = S4_WIN_E;
            if (cm_live_arm(want))
            {
                cur_win_s = cm_s4_win_s();
                cur_win_e = cm_s4_win_e();
                if (lv && is_movie_mode())
                    cm_zoom_to_x5();
            }
            msleep(10);
            continue;
        }

        if (lv && is_movie_mode() && !RECORDING && !gui_menu_shown() && !target_zoom_done)
        {
            if (cm_mode_is_x5(cm_live_armed))
            {
                if (raw == RAW_5D3_X5 && lv_dispsize == 5 && (MEM(LV_STATE_ADDR + 0x10) >> 16) == 5)
                    target_zoom_done = 1;
                else
                {
                    if (f4_eeko_patched)
                    {
                        for (int i = 0; i < 14; i++)
                        {
                            MEM(F4_EEKO_K5 + 4 * i) = f4_k5_word(i);
                            MEM(F4_EEKO_K5C + 4 * i) = f4_k5_word(i);
                        }
                        hw_402_apply();
                    }
                    cm_zoom_to_x5();
                }
                raw = lv ? shamem_read(REG_RAW) : 0;
            }
            else if (cm_mode_is_x1_anam(cm_live_armed))
            {
                if (cm_raw_is_x1(raw) && cm_1x3_cmos_cnt > 0 && cm_1x3_adtg_cnt > 0 && lv_dispsize == 1)
                {
                    cm_apply_x1_vscale(1);
                    target_zoom_done = 1;
                }
                else
                {
                    cm_zoom_to_x1();
                    cm_apply_x1_vscale(1);
                    target_zoom_done = 1;
                }
                raw = lv ? shamem_read(REG_RAW) : 0;
            }
            else if (cm_mode_is_hfps(cm_live_armed))
            {
                if (!cm_x1_is_720p_path() || (cm_raw_is_720p(raw) && cm_1x3_cmos_cnt > 0 && cm_1x3_adtg_cnt > 0 && lv_dispsize == 1))
                {
                    if (cm_x1_is_720p_path())
                        cm_apply_hfps_vscale(1);
                    target_zoom_done = 1;
                }
                else
                {
                    cm_zoom_to_x1();
                    target_zoom_done = 1;
                }
                raw = lv ? shamem_read(REG_RAW) : 0;
            }
            else
            {
                target_zoom_done = 1;
            }
        }
        else if (lv && is_movie_mode() && !RECORDING && !gui_menu_shown() &&
                 (cm_mode_is_x1_anam(cm_live_armed) || cm_mode_is_hfps(cm_live_armed)) &&
                 (cm_raw_is_x1(raw) || cm_raw_is_720p(raw)) && lv_dispsize == 1)
        {
            uint32_t cur_fm = MEM(LV_STATE_ADDR + 0x04);
            if (prev_fm != 0xFFFFFFFFu && cur_fm != prev_fm)
            {
                /* Wait until Canon Q menu / any Canon dialog is fully closed before calling
                 * PauseLiveView/ResumeLiveView (calling it while Q menu is open deadlocks GUI). */
                if (liveview_display_idle())
                {
                    msleep(250);
                    if (lv && is_movie_mode() && !RECORDING && !gui_menu_shown() &&
                        liveview_display_idle() && (cm_mode_is_x1_anam(cm_live_armed) || cm_mode_is_hfps(cm_live_armed)))
                    {
                        cm_zoom_to_x1();
                        if (cm_mode_is_x1_anam(cm_live_armed))
                            cm_apply_x1_vscale(1);
                        prev_fm = MEM(LV_STATE_ADDR + 0x04);
                    }
                }
            }
            else
            {
                prev_fm = cur_fm;
                if (cm_mode_is_x1_anam(cm_live_armed))
                    cm_apply_x1_vscale(1);
            }
        }

        if (lv && cm_mode_is_x5(cm_live_armed) && raw == RAW_5D3_X5 &&
            lv_dispsize == 5 && (MEM(LV_STATE_ADDR + 0x10) >> 16) != 10)
        {
            uint32_t ws = shamem_read(REG_WIN_START), we = shamem_read(REG_WIN_END);
            /* pan hook live (called within the last ~200 ms): Canon writes our window itself, in
             * frame. Only a window outside the raw (another Canon writer) is still rewritten here. */
            uint32_t pc = cm_pan_calls;
            if (pc != pan_seen) { pan_seen = pc; pan_stale = 0; }
            else if (pan_stale < 1000) pan_stale++;
            if (cm_pan_on && pan_stale < 20)
            {
                uint32_t x0 = cm_pan_x0;
                cur_win_s = ((uint32_t)S4_Y << 16) | (x0 >> 2);
                cur_win_e = ((uint32_t)(S4_Y + S4_H) << 16) | ((x0 + cm_s4_w()) >> 2);
                if (!s4_win_ok(ws, we))
                {
                    EngDrvOutLV(REG_WIN_START, cur_win_s);
                    EngDrvOutLV(REG_WIN_END, cur_win_e);
                }
                msleep(10);
                continue;
            }
            if (cm_live_armed >= 7 && cm_live_armed <= 9)
            {
                cur_win_s = cm_s4_win_s();
                cur_win_e = cm_s4_win_e();
            }
            if (ws != cur_win_s || we != cur_win_e)
            {
                if (cm_live_armed <= 3 && ((we & 0xFFFF) - (ws & 0xFFFF)) == (S4_W >> 2) && (ws >> 16) >= 140)
                {
                    int x0 = ((int)((ws & 0xFFFF) << 2) - 376) & ~7;
                    if (x0 < 152) x0 = 152;
                    if (x0 > S4_X_MAX) x0 = S4_X_MAX;
                    int y0 = S4_Y;
                    cur_win_s = ((uint32_t)y0 << 16) | ((uint32_t)x0 >> 2);
                    cur_win_e = ((uint32_t)(y0 + S4_H) << 16) | ((uint32_t)(x0 + S4_W) >> 2);
                }
                EngDrvOutLV(REG_WIN_START, cur_win_s);
                EngDrvOutLV(REG_WIN_END, cur_win_e);
            }
            msleep(10);
        }
        else if (lv && cm_mode_is_x1_anam(cm_live_armed) && cm_raw_is_x1(raw) && lv_dispsize == 1)
        {
            cm_apply_x1_vscale(1);
            msleep(20);
        }
        else
        {
            msleep(20);
        }
    }
}


static struct menu_entry cm_live_movie_menu[];

static CONFIG_INT("cm.family",       cm_family,       1); /* 0: OFF, 1: 1:1 crop, 2: 1x3, 3: 3x3 */
static CONFIG_INT("cm.preset_x5",    cm_preset_x5,    0); /* 0: 3:2 Full, 1: 1080p, 2: 2.35 Scope, 3: 2.3K, 4: 3.1K, 5: 3.5K */
static CONFIG_INT("cm.preset_anam",  cm_preset_anam,  0); /* 0: 3.4K (16:9), 1: 4.5K (2.35:1), 2: 5.4K (2040p), 3: 5.7K (3:1) */
static CONFIG_INT("cm.preset_hfps",  cm_preset_hfps,  0); /* 0: 50/60p (HFR), 1: 45/48p Tall, 2: 2.40:1 Scope */

static int cm_saved_1080_family = 1; /* remembers last 1080p family (1:1 crop or 1x3) when Canon switches to 720p */

static void cm_recompute_mode(void)
{
    if (cm_family < 0 || cm_family > 3) cm_family = 0;
    int in_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);

    if (cm_family == 1 || cm_family == 2)
        cm_saved_1080_family = cm_family;

    /* Auto-adapt family to Canon's active video mode (1080p vs 720p 50/60) so the user
     * can never select or stay on an incompatible family for the current Canon mode. */
    if (cm_family != 0)
    {
        if (in_720 && cm_family != 3)
            cm_family = 3;
        else if (!in_720 && cm_family == 3)
            cm_family = (cm_saved_1080_family == 2) ? 2 : 1;
    }

    int m = 0;
    if (cm_family == 1)
    {
        int p = (cm_preset_x5 >= 0 && cm_preset_x5 <= 5) ? cm_preset_x5 : 0;
        m = (p <= 2) ? (1 + p) : (4 + p); /* 0..2 -> 1..3, 3..5 -> 7..9 */
    }
    else if (cm_family == 2)
    {
        int p = (cm_preset_anam >= 0 && cm_preset_anam <= 3) ? cm_preset_anam : 0;
        /* Preset 2 (5.4K 2040p, mode 13) requires 24p (fm == 4); on 25p/30p fall back to 5.7K */
        if (p == 2 && fm != 4)
        {
            p = 3;
            cm_preset_anam = 3;
        }
        static const int anam_modes[4] = { 4, 5, 13, 6 };
        m = anam_modes[p];
    }
    else if (cm_family == 3)
    {
        int p = (cm_preset_hfps >= 0 && cm_preset_hfps <= 2) ? cm_preset_hfps : 0;
        m = 10 + p;
    }
    cm_live_mode = m;
    cm_sync_shared_mode();
}

static int cm_current_fps_num(void)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    if (fm == 4) return 24;
    if (fm == 3) return 25;
    if (fm == 2) return 30;
    if (fm == 1) return 50;
    if (fm == 0) return 60;
    return 24;
}

static void cm_current_tall_wh(int preset, int *w_out, int *h_out)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    if (preset == 2) /* 5.4K (2040p) -> mode 13 */
    {
        int ty = (fm == 4) ? 2040 : (fm == 3) ? 1768 : 1536;
        *h_out = ty;
        *w_out = (fm == 4) ? 1808 : (fm == 3) ? 1568 : 1360;
        return;
    }
    /* fm: 4=24p(1920), 3=25p(1728), 2=30p(1536), other(1260) */
    int idx = (fm == 4) ? 0 : (fm == 3) ? 1 : (fm == 2) ? 2 : 3;
    static const int ty_tbl[4]   = { 1920, 1728, 1536, 1260 };
    static const int w169_tbl[4] = { 1136, 1024,  912,  752 };
    static const int w235_tbl[4] = { 1504, 1360, 1200,  992 };
    *h_out = ty_tbl[idx];
    *w_out = (preset == 0) ? w169_tbl[idx] : (preset == 1) ? w235_tbl[idx] : 1920;
}

static void cm_current_hfps_wh_fps(int preset, int *w_out, int *h_out, int *fps_out)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    int is_50 = (fm == 1);
    *w_out = 1920;
    if (preset == 0)
    {
        *h_out   = is_50 ? 960 : 800;
        *fps_out = is_50 ? 50  : 60;
    }
    else if (preset == 1)
    {
        *h_out   = is_50 ? 1080 : 1040;
        *fps_out = is_50 ? 45   : 48;
    }
    else
    {
        *h_out   = 800;
        *fps_out = is_50 ? 50 : 60;
    }
}

static MENU_SELECT_FUNC(cm_live_select)
{
    int in_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
    int f = cm_family;
    if (in_720)
    {
        /* In Canon 720p 50/60fps mode, only OFF (0) and 3x3 High FPS (3) are valid */
        f = (f == 0) ? 3 : 0;
    }
    else
    {
        /* In Canon 1080p 24/25/30fps mode, only OFF (0), 1:1 crop (1), and 1x3 (2) are valid */
        if (f > 2) f = 0;
        f += (delta >= 0) ? 1 : -1;
        if (f < 0) f = 2;
        if (f > 2) f = 0;
        if (f == 1 || f == 2)
            cm_saved_1080_family = f;
    }
    cm_family = f;
    cm_recompute_mode();
}

static MENU_SELECT_FUNC(cm_preset_x5_select)
{
    int p = cm_preset_x5 + delta;
    if (p < 0) p = 5;
    if (p > 5) p = 0;
    cm_preset_x5 = p;
    cm_recompute_mode();
}

static MENU_SELECT_FUNC(cm_preset_anam_select)
{
    uint32_t fm = MEM(LV_STATE_ADDR + 0x04);
    int step = (delta >= 0) ? 1 : -1;
    int p = cm_preset_anam + step;
    if (p < 0) p = 3;
    if (p > 3) p = 0;
    /* Preset 2 (5.4K 2040p) is only valid in 24p (fm == 4); skip it in 25p/30p */
    if (p == 2 && fm != 4)
    {
        p += step;
        if (p < 0) p = 3;
        if (p > 3) p = 0;
    }
    cm_preset_anam = p;
    cm_recompute_mode();
}

static MENU_SELECT_FUNC(cm_preset_hfps_select)
{
    int p = cm_preset_hfps + delta;
    if (p < 0) p = 2;
    if (p > 2) p = 0;
    cm_preset_hfps = p;
    cm_recompute_mode();
}

static MENU_UPDATE_FUNC(cm_preset_x5_update)
{
    static const char *names[6] = {
        "1280p (3:2)",
        "1080p (16:9)",
        "816p (2.35:1)",
        "2.3K (16:9)",
        "3.1K (2.35:1)",
        "3.5K (2.71:1)"
    };
    static const char *res[6] = {
        "1920x1280",
        "1920x1080",
        "1920x816",
        "2336x1312",
        "3104x1320",
        "3584x1320"
    };
    int p = (cm_preset_x5 >= 0 && cm_preset_x5 <= 5) ? cm_preset_x5 : 0;
    MENU_SET_VALUE("%s", names[p]);
    MENU_SET_RINFO("%s", res[p]);
    if (p <= 2)
        MENU_SET_HELP("1:1 center crop (3x), true WYSIWYG LiveView.");
    else
        MENU_SET_HELP("1:1 Hi-Res center crop, full-width WYSIWYG. Fast card needed.");
}

static MENU_UPDATE_FUNC(cm_preset_anam_update)
{
    int p = (cm_preset_anam >= 0 && cm_preset_anam <= 3) ? cm_preset_anam : 0;
    int rw = 1920, ty = 1920;
    cm_current_tall_wh(p, &rw, &ty);
    static const char *names[4] = {
        "3.4K (16:9)",
        "4.5K (2.35:1)",
        "5.4K (2040p)",
        "5.7K (3:1 Max)"
    };
    MENU_SET_VALUE("%s", names[p]);
    MENU_SET_RINFO("%dx%d", rw, ty);
    MENU_SET_HELP("1x3 anamorphic -> %dx%d desqueezed @ %dp, WYSIWYG.", rw * 3, ty, cm_current_fps_num());
}

static MENU_UPDATE_FUNC(cm_preset_hfps_update)
{
    static const char *names[3] = { "50/60p (HFR)", "45/48p Tall", "2.40:1 Scope" };
    int p = (cm_preset_hfps >= 0 && cm_preset_hfps <= 2) ? cm_preset_hfps : 0;
    int rw = 1920, rh = 800, rfps = 60;
    cm_current_hfps_wh_fps(p, &rw, &rh, &rfps);
    MENU_SET_VALUE("%s", names[p]);
    MENU_SET_RINFO("%dx%d %dp", rw, rh, rfps);
    if (MEM(LV_STATE_ADDR + 0x08) != 1)
        MENU_SET_WARNING(MENU_WARN_ADVICE, "Switch Canon video mode to 720p 50/60fps first.");
    else
        MENU_SET_HELP("3x3 full-frame High FPS (%dx%d @ %dp).", rw, rh, rfps);
}

static MENU_UPDATE_FUNC(cm_ar_info_update)
{
    int m = cm_live_mode;
    const char *ar = "16:9";
    if (m == 1) ar = "3:2";
    else if (m == 2 || m == 4 || m == 7) ar = "16:9";
    else if (m == 3 || m == 5 || m == 8) ar = "2.35:1";
    else if (m == 6) ar = "3:1";
    else if (m == 9) ar = "2.71:1";
    else if (m == 13) ar = "2.66:1";
    else if (m == 10) ar = (MEM(LV_STATE_ADDR + 0x04) == 1) ? "2:1" : "2.40:1";
    else if (m == 11) ar = (MEM(LV_STATE_ADDR + 0x04) == 1) ? "16:9" : "1.85:1";
    else if (m == 12) ar = "2.40:1";
    MENU_SET_VALUE("%s", ar);
    MENU_SET_HELP("Aspect ratio of the current preset (use Preset / Framing to change).");
}

static MENU_UPDATE_FUNC(cm_output_info_update)
{
    int m = cm_live_mode;
    int fps = cm_current_fps_num();
    if (m == 0)
    {
        int is_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
        MENU_SET_VALUE(is_720 ? "Canon stock 720p" : "Canon stock 1080p");
        MENU_SET_RINFO("%dp", fps);
        return;
    }
    if (m >= 1 && m <= 3)
    {
        static const int h[3] = { 1280, 1080, 816 };
        MENU_SET_VALUE("1920x%d @ %dp", h[m - 1], fps);
        MENU_SET_RINFO("1:1 WYSIWYG");
    }
    else if ((m >= 4 && m <= 6) || m == 13)
    {
        int rw = 1920, ty = 1920;
        int p = (m == 4) ? 0 : (m == 5) ? 1 : (m == 13) ? 2 : 3;
        cm_current_tall_wh(p, &rw, &ty);
        MENU_SET_VALUE("%dx%d @ %dp", rw * 3, ty, fps);
        MENU_SET_RINFO("1x3 WYSIWYG");
    }
    else if (m >= 7 && m <= 9)
    {
        static const int w[3] = { 2336, 3104, 3584 };
        static const int h[3] = { 1312, 1320, 1320 };
        MENU_SET_VALUE("%dx%d @ %dp", w[m - 7], h[m - 7], fps);
        MENU_SET_RINFO("1:1 WYSIWYG");
    }
    else
    {
        int rw = 1920, rh = 800, rfps = 60;
        cm_current_hfps_wh_fps(m - 10, &rw, &rh, &rfps);
        if (MEM(LV_STATE_ADDR + 0x08) != 1)
        {
            MENU_SET_VALUE("Requires 720p 50/60");
            MENU_SET_RINFO("%dx%d", rw, rh);
        }
        else
        {
            MENU_SET_VALUE("%dx%d @ %dp", rw, rh, rfps);
            MENU_SET_RINFO("3x3 FF");
        }
    }
}

static MENU_SELECT_FUNC(cm_framing_select)
{
    if (cm_family == 1)      cm_preset_x5_select(priv, delta);
    else if (cm_family == 2) cm_preset_anam_select(priv, delta);
    else if (cm_family == 3) cm_preset_hfps_select(priv, delta);
}

static MENU_UPDATE_FUNC(cm_framing_update)
{
    if (cm_family == 1)      cm_preset_x5_update(entry, info);
    else if (cm_family == 2) cm_preset_anam_update(entry, info);
    else if (cm_family == 3) cm_preset_hfps_update(entry, info);
    else                     MENU_SET_VALUE("N/A");
}

static MENU_UPDATE_FUNC(cm_live_update)
{
    if (!is_5d3())
    {
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "5D3 1.1.3 / 1.2.3 only.");
        MENU_SET_VALUE("N/A");
        return;
    }

    cm_recompute_mode();

    cm_live_movie_menu[0].children[0].shidden = (cm_family == 0);
    cm_live_movie_menu[0].children[1].shidden = (cm_family == 0);
    cm_live_movie_menu[0].children[2].shidden = (cm_family == 0);

    int m = cm_live_mode;
    int in_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
    MENU_SET_ENABLED(m != 0);
    MENU_SET_ICON(m ? MNI_ON : MNI_OFF, 0);
    if (m == 0)
    {
        MENU_SET_VALUE("OFF");
        if (in_720)
            MENU_SET_HELP("Canon 720p mode: select 3x3 High FPS (switch Canon to 1080p for 1:1 / 1x3).");
        else
            MENU_SET_HELP("Canon 1080p mode: select 1:1 crop or 1x3 (switch Canon to 720p for 3x3 HFR).");
        return;
    }

    if (m >= 1 && m <= 3)
    {
        static const char *tag[3] = { "1280p", "1080p", "816p" };
        int act = (cm_live_armed == m && lv && shamem_read(REG_RAW) == RAW_5D3_X5);
        MENU_SET_VALUE("1:1 crop%s", act ? " *" : "");
        MENU_SET_RINFO("%s", tag[m - 1]);
        MENU_SET_HELP("Center crop on sensor, no pixel binning/skipping. Press Q for Preset.");
    }
    else if (m >= 7 && m <= 9)
    {
        static const char *tag[3] = { "2.3K", "3.1K", "3.5K" };
        int act = (cm_live_armed == m && lv && shamem_read(REG_RAW) == RAW_5D3_X5);
        MENU_SET_VALUE("1:1 crop%s", act ? " *" : "");
        MENU_SET_RINFO("%s", tag[m - 7]);
        MENU_SET_HELP("Center crop on sensor, no pixel binning/skipping. Press Q for Preset.");
    }
    else if ((m >= 4 && m <= 6) || m == 13)
    {
        int rw = 1920, ty = 1920;
        int p = (m == 4) ? 0 : (m == 5) ? 1 : (m == 13) ? 2 : 3;
        cm_current_tall_wh(p, &rw, &ty);
        static const char *tag[4] = { "3.4K", "4.5K", "5.4K", "5.7K" };
        int act = (cm_live_armed == m && lv && cm_raw_is_x1(shamem_read(REG_RAW)) && cm_1x3_cmos_cnt > 0);
        MENU_SET_VALUE("1x3%s", act ? " *" : "");
        MENU_SET_RINFO("%s", tag[p]);
        MENU_SET_HELP("a.k.a Anamorphic (%dx%d -> %dx%d). Press Q for Preset.", rw, ty, rw * 3, ty);
    }
    else
    {
        int rw = 1920, rh = 800, rfps = 60;
        cm_current_hfps_wh_fps(m - 10, &rw, &rh, &rfps);
        int in_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
        int act = (cm_live_armed == m && lv && in_720 && cm_raw_is_720p(shamem_read(REG_RAW)) && cm_1x3_cmos_cnt > 0);
        MENU_SET_VALUE("3x3%s", act ? " *" : "");
        MENU_SET_RINFO("%dp %dfps", rh, rfps);
        if (!in_720)
            MENU_SET_WARNING(MENU_WARN_ADVICE, "Switch Canon video mode to 720p 50/60fps first.");
        else
            MENU_SET_HELP("Full-frame 3x3 High Framerate (%dx%d @ %dp). Press Q for Preset.", rw, rh, rfps);
    }
}

static struct menu_entry cm_live_movie_menu[] =
{
    {
        .name   = "Crop Mor3",
        .select = cm_live_select,
        .update = cm_live_update,
        .icon_type = IT_BOOL,
        .help   = "Turn your camera into Crop Mor3 modes (select one): 1:1 crop | 1x3 | 3x3.",
        .help2  = "Press Q to select Preset and inspect Aspect ratio / Output resolution.",
        .children = (struct menu_entry[]) {
            {
                .name   = "Preset:",
                .select = cm_framing_select,
                .update = cm_framing_update,
                .icon_type = IT_DICE,
                .shidden = 0,
            },
            {
                .name   = "Aspect ratio:",
                .select = cm_framing_select,
                .update = cm_ar_info_update,
                .icon_type = IT_DICE,
                .shidden = 0,
            },
            {
                .name   = "Output:",
                .update = cm_output_info_update,
                .icon_type = IT_ALWAYS_ON,
                .shidden = 0,
            },
            MENU_EOL,
        },
    },
};


static LVINFO_UPDATE_FUNC(cm_lvinfo_update)
{
    LVINFO_BUFFER(16);
    if (!is_5d3() || !lv || !is_movie_mode())
        return;

    int m = cm_live_mode;
    if (m <= 0)
        return;

    int in_720 = (MEM(LV_STATE_ADDR + 0x08) == 1);
    uint32_t raw = shamem_read(REG_RAW);

    if (m >= 1 && m <= 3)
    {
        static const char *lbl[3] = { "3x 1:1", "1080p 1:1", "2.35 1:1" };
        int act = (cm_live_armed == m && !in_720 && raw == RAW_5D3_X5);
        snprintf(buffer, sizeof(buffer), "%s%s", lbl[m - 1], act ? "" : " " SYM_WARNING);
        item->color_fg = act ? COLOR_WHITE : COLOR_YELLOW;
    }
    else if ((m >= 4 && m <= 6) || m == 13)
    {
        int p = (m == 4) ? 0 : (m == 5) ? 1 : (m == 13) ? 2 : 3;
        static const char *lbl[4] = { "3.4K 1x3", "4.5K 1x3", "5.4K 1x3", "5.7K 1x3" };
        int act = (cm_live_armed == m && !in_720 && cm_raw_is_x1(raw) && cm_1x3_cmos_cnt > 0);
        snprintf(buffer, sizeof(buffer), "%s%s", lbl[p], act ? "" : " " SYM_WARNING);
        item->color_fg = act ? COLOR_WHITE : COLOR_YELLOW;
    }
    else if (m >= 7 && m <= 9)
    {
        static const char *lbl[3] = { "2.3K 1:1", "3.1K 1:1", "3.5K 1:1" };
        int act = (cm_live_armed == m && !in_720 && raw == RAW_5D3_X5);
        snprintf(buffer, sizeof(buffer), "%s%s", lbl[m - 7], act ? "" : " " SYM_WARNING);
        item->color_fg = act ? COLOR_WHITE : COLOR_YELLOW;
    }
    else if (m >= 10 && m <= 12)
    {
        int rw = 1920, rh = 800, rfps = 60;
        cm_current_hfps_wh_fps(m - 10, &rw, &rh, &rfps);
        int act = (cm_live_armed == m && in_720 && cm_raw_is_720p(raw) && cm_1x3_cmos_cnt > 0);
        if (m == 12)
            snprintf(buffer, sizeof(buffer), "2.40 %dp 3x3%s", rfps, act ? "" : " " SYM_WARNING);
        else
            snprintf(buffer, sizeof(buffer), "%dp%d 3x3%s", rh, rfps, act ? "" : " " SYM_WARNING);
        item->color_fg = act ? COLOR_WHITE : COLOR_YELLOW;
    }
}

static struct lvinfo_item cm_lvinfo_items[] = {
    {
        .name = "Crop info",
        .which_bar = LV_BOTTOM_BAR_ONLY,
        .update = cm_lvinfo_update,
        .preferred_position = -50,
        .priority = 1,
    }
};

static unsigned int crop_rec_init()
{
    if (!is_5d3())
    {
        raw_capture_info.reserved = 0;
        return 0;
    }
    cm_fw = is_5d3_123() ? &cm_fw_123 : &cm_fw_113;
    cm_recompute_mode();
    menu_add("Movie", cm_live_movie_menu, COUNT(cm_live_movie_menu));
    lvinfo_add_items(cm_lvinfo_items, COUNT(cm_lvinfo_items));
    task_create("cm_live", 0x1e, 0x1000, cm_live_task, 0);
    db_sem_done = create_named_semaphore("cm_dbd", 0);
    task_create("cm_dbl", 0x11, 0x1000, db_task, 0);
    return 0;
}

static unsigned int crop_rec_deinit()
{
    raw_capture_info.reserved = 0;
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(crop_rec_init)
    MODULE_DEINIT(crop_rec_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_KEYPRESS_RAW, cm_key_cbr, 0)
MODULE_CBRS_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(cm_family)
    MODULE_CONFIG(cm_preset_x5)
    MODULE_CONFIG(cm_preset_anam)
    MODULE_CONFIG(cm_preset_hfps)
MODULE_CONFIGS_END()
