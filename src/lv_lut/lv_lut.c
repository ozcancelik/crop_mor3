/* lv_lut: LiveView / MJPEG look from the .cube files in ML/LUTS.
 *
 * Canon sends the 0x7C4 B Apollon block (per-frame struct +0x28) to Eeko (IPC 0x318/0x319). We hook the
 * sender, copy Canon's block into our own ring and change only w40/w41 (chroma gain) and w72..w85 (7-segment
 * tone curve). Only the preview / YUV path (LCD, HDMI, crop_rec MJPEG MOV) is affected, never the RAW data.
 * Nothing is written to registers, ROM or Canon settings. See docs/LOG_RAW_LUT_RESEARCH.md. */
#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <bmp.h>
#include <property.h>
#include <patch.h>
#include <lens.h>
#include <config.h>

extern int get_ms_clock(void);

typedef struct {
    const char * name;
    uint32_t ap_sender;     /* Canon: send the 0x7C4 B Apollon block (per-frame struct +0x28) to Eeko, IPC 0x318/0x319 */
    uint32_t hook_off;
    uint32_t hook_insn;
    uint32_t src_reg;       /* register that holds the source block at the hook */
} lut_fw_t;

/* The Apollon hook sits on the sender's STR R6,[R0] (ap_sender + 0x38, R6 = source block), not on its entry:
 * on 1.2.3 the entry 0xFF51190C shares I-cache index 8 with crop_rec's x1 L1 hook 0xFF166104 (and 0xFF166114,
 * 0xFF34310C). One locked line per index -> crop_rec's 1x3 buffer hook failed with CACHE_COLLISION when lv_lut
 * was loaded (5.7K: only ~1290 of 1536 rows valid, every other frame stale; 2026-12-11, M11-0016).
 * +0x38: 1.2.3 0xFF511944 (idx 10). On 1.1.3 +0x38 is idx 49 = sd_uhs's SDR104 hook 0xFF6ADE34: lv_lut loads
 * first, sd_uhs lost that hook and the overclocked card stopped accepting writes (2026-12-25). 1.1.3 therefore
 * hooks the entry 0xFF506E04 (idx 48, free there; R0 = source block). */
#define AP_HOOK_ADDR  (fw->ap_sender + fw->hook_off)

static const lut_fw_t fw_113 = { "5D3 1.1.3", 0xFF506E04u, 0x00u, 0xE92D40F8u /* PUSH {R3-R7,LR} */, 0 };
static const lut_fw_t fw_123 = { "5D3 1.2.3", 0xFF51190Cu, 0x38u, 0xE5806000u /* STR R6, [R0] */, 6 };
static const lut_fw_t * fw = 0;

extern int lens_get_contrast(void);

/* ---------- Apollon block copy (struct +0x28) ----------
 * We copy Canon's block every frame into our own ring (Eeko reads it later, like Canon's 5 rotating
 * buffers) and change only w40/w41 (chroma gain, two 9-bit halves each) and w72..w85 (tone curve). */
#define AP_WORDS (0x7C4 / 4)
#define AP_RING 4
static uint32_t ap_buf[AP_RING][(AP_WORDS + 7) & ~7] __attribute__((aligned(32)));
static int ap_idx;
static volatile int ap_hook_ok = -1;

static int src_ok(uint32_t a)
{
    if (a & 3) return 0;
    uint32_t c = a & ~0x40000000u;
    return (a < 0x80000000u) && c >= 0x1000u && c < 0x20000000u;   /* RAM, cached or uncached */
}

#include "lv_cube.h"

static void ap_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    uint32_t src = regs[fw->src_reg];
    if (!src_ok(src)) return;
    const volatile uint32_t * p = (const volatile uint32_t *) (src | 0x40000000u);
    int use_cube = cube_ready && cube_sel > 0 && cube_loaded == cube_sel;
    if (!use_cube) return;
    uint32_t * c = ap_buf[ap_idx];
    volatile uint32_t * u = (volatile uint32_t *) UNCACHEABLE(c);
    ap_idx = (ap_idx + 1) % AP_RING;
    for (int i = 0; i < AP_WORDS; i++)
    {
        uint32_t v = p[i];
        if (i == 40 || i == 41) v = cube_sat_word(v);
        else if (i >= 72 && i <= 85) v = cube_curve[i - 72];
        c[i] = v;       /* cached alias, same value */
        u[i] = v;       /* what Eeko's DMA reads */
    }
    regs[fw->src_reg] = (uint32_t) u;
}

static void lut_task(void * unused)
{
    msleep(3000);
    /* lazy: no card access at boot unless a LUT is selected (cube_update scans then);
     * otherwise ML/LUTS/ is listed only when the menu shows the LUT entry */
    int rescan = 0;
    while (1)
    {
        msleep(100);
        if (cube_scan_req && (n_scans == 0 || ++rescan >= 20)) { rescan = 0; cube_scan_req = 0; cube_scan(); }
        cube_update();
    }
}

/* ---------- menu ---------- */

static MENU_UPDATE_FUNC(cube_menu_update)
{
    if (!fw) { MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Not supported on this camera / firmware."); return; }
    if (ap_hook_ok != 0) { MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Hook failed (error %d).", ap_hook_ok); return; }
    if (n_scans == 0 || !n_cubes) cube_scan_req = 1;   /* menu shown: let lut_task list ML/LUTS/ */
    entry->max = n_cubes;
    if (cube_sel == 0) { MENU_SET_VALUE("OFF"); if (!n_cubes) MENU_SET_WARNING(MENU_WARN_INFO, "No .cube files in ML/LUTS/."); return; }
    if (cube_sel > n_cubes) { MENU_SET_VALUE("missing"); return; }
    MENU_SET_VALUE("%s", cubes[cube_sel - 1].label);
    if (cube_loaded == cube_sel && cube_msg[0]) MENU_SET_RINFO("%s", cube_ready ? "ON" : strcmp(cube_msg, "loading...") ? "ERR" : "...");
    if (cube_ready && cube_loaded == cube_sel) MENU_SET_WARNING(MENU_WARN_INFO, "Approximation: tone curve + saturation only (no hue shifts). %s", cube_msg);
    else MENU_SET_WARNING(MENU_WARN_INFO, "%s", cube_msg[0] ? cube_msg : "loading...");
    if (lens_get_contrast() != 0) MENU_SET_WARNING(MENU_WARN_ADVICE, "Set Canon Picture Style contrast to 0 (the LUT replaces the tone curve).");
}

static MENU_UPDATE_FUNC(cube_input_update)
{
    if (cube_input == 0 && cube_sel > 0 && cube_sel <= n_cubes)
        MENU_SET_RINFO("%s", lt_names[cube_auto_type(&cubes[cube_sel - 1])]);
}

static struct menu_entry lut_menu[] =
{
    {
        .name = "LiveView LUT",
        .priv = &cube_sel,
        .min = 0,
        .max = CUBE_MAX,
        .update = cube_menu_update,
        .choices = cube_choices,
        .help  = "Preview look from ML/LUTS/*.cube (LCD / HDMI). RAW is never changed.",
        .help2 = "Approximation: the LUT's tone curve + saturation. Canon contrast 0.",
        .children = (struct menu_entry[]) {
            {
                .name = "LUT made for",
                .priv = &cube_input,
                .max = LT_COUNT,
                .update = cube_input_update,
                .choices = CHOICES("Auto (title / name)", "Rec709", "C-Log", "LogC", "S-Log3", "Apple Log"),
                .help  = "What the LUT expects. Auto: from the TITLE or file name (SLog3, LogC, CLog, AppleLog), else Rec709.",
            },
            MENU_EOL,
        },
    },
};

static unsigned int lut_init(void)
{
    if (is_camera("5D3", "1.1.3")) fw = &fw_113;
    else if (is_camera("5D3", "1.2.3")) fw = &fw_123;

    cube_choices[0] = "OFF";
    for (int i = 0; i < CUBE_MAX; i++) cube_choices[i + 1] = cubes[i].label;
    if (fw)
    {
        ap_hook_ok = patch_hook_function(AP_HOOK_ADDR, fw->hook_insn, ap_hook, "lv_lut: Apollon sender");
        task_create("lv_lut", 0x1e, 0x1000, lut_task, 0);
    }
    menu_add("Movie", lut_menu, COUNT(lut_menu));
    return 0;
}

static unsigned int lut_deinit(void)
{
    if (fw && ap_hook_ok == 0) unpatch_memory(AP_HOOK_ADDR);
    menu_remove("Movie", lut_menu, COUNT(lut_menu));
    return 0;
}

MODULE_CONFIGS_START()
    MODULE_CONFIG(cube_sel)
    MODULE_CONFIG(cube_input)
MODULE_CONFIGS_END()

MODULE_INFO_START()
    MODULE_INIT(lut_init)
    MODULE_DEINIT(lut_deinit)
MODULE_INFO_END()
