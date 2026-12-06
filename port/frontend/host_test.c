// A host without a window for the frontend's core (core.c), to test it headless:
//
//   wl4_core_test ROM FRAMES [--input KEYS] [--save-at F] [--load-at F] [--shot F FILE.ppm]...
//                 [--sram FILE.sav] [--sram-out FILE.sav] [--hash-ram]
//                 [--canvas WxH | --canvas-at F WxH]... [--hud MODE | --hud-at F MODE]...
//                 [--test-vram-ring]
//   wl4_core_test --test-canvas
//   wl4_core_test --plan-hud DIR [double]
//
// --sram starts from a copy of an in-game save (it is never written); --sram-out writes the save
// the game makes to FILE. --hash-ram adds a hash of the game's RAM (EWRAM, IWRAM, SRAM) to each
// frame's line: the game state, which the picture size must never change. --canvas asks for a picture
// of WxH pixels from the start (the "Window" screen shape; port.h Port_WideSetSize), --canvas-at
// from frame F on, to test resizing. --test-canvas checks Port_CanvasSize, the canvas solver.
// --hud sets the HUD mode (normal, hidden, double) from the start, --hud-at from frame F on (port.h
// Port_HudSetMode): the frontend's "HUD" row.
// --plan-hud draws the docked gameplay HUD (port/src/screen_shape.c) on the canvas of every
// shape of the recomp ladder, as boxes, to DIR/plan-WxH.ppm (one canvas pixel per pixel), with
// the same solver and dock rule the game uses: the layout checked before any game run. With
// "double" it draws the HUD size Double plan instead (PortScreenShapeHudPlan), one picture per
// case (plan-WxH-level.ppm, -escape.ppm: a level with the escape timer, -boss.ppm), with the
// timer's box where it shows, and fails if a piece leaves the canvas, the two groups overlap, a
// group meets the timer, or a doubled HUD is taller than the share cap.
// --test-vram-ring streams a room's margins through the VRAM maps instead of drawing them from
// the room's data (port/include/port/screen_shape.h), to measure the maps' limit.
//
// Prints one line per frame: the frame number and a hash of the picture. --save-at takes a
// save state in memory at the first frame boundary from frame F on, --load-at restores it at
// the first one from frame F on; the frames after a load must repeat those after the save.
// Keys come from an input script (port/include/port/input_script.h), by main-loop step, so
// they repeat too.
#include "port.h"
#include "port_assets.h"

#include <stdio.h>
#include <stdlib.h>

#include "port/frame.h"
#include "port/input_script.h"
#include "port/gba_memory.h"
#include "port/ppu.h"
#include "port/screen_shape.h"

static const char* sRomPath;
static unsigned long sFrames;
static unsigned long sSaveAt = ~0ul, sLoadAt = ~0ul;
#define MAX_EVENTS 64
static struct {
    unsigned long at;
    const char* path;  // a shot, or NULL for a canvas or HUD change
    int width, height; // canvas (0: a HUD change)
    int hud;           // PortPpuHud
} sEvents[MAX_EVENTS];
static int sEventCount;
static const char* sSramPath;
static const char* sSramOutPath;
static bool sHashRam;

static uint64_t Hash(uint64_t hash, const void* data, size_t size)
{
    const uint8_t* p = data;
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ p[i]) * 1099511628211ull;
    return hash;
}
static bool sScripted;
static uint8_t* sState;
static size_t sStateSize;

bool Port_HostInit(const PortHostConfig* cfg)
{
    (void)cfg;
    return true;
}

void Port_HostShutdown(void)
{
}

bool Port_HostPresent(const uint32_t* abgr, int width, int height)
{
    uint64_t hash = 1469598103934665603ull;
    for (int i = 0; i < width * height; i++)
        hash = (hash ^ abgr[i]) * 1099511628211ull;
    // The size only when it is not the GBA's, so 240x160 runs print what they always have.
    printf("%llu %016llx", (unsigned long long)Port_FrameCount(), (unsigned long long)hash);
    if (width != GBA_SCREEN_WIDTH || height != GBA_SCREEN_HEIGHT)
        printf(" %dx%d", width, height);
    if (sHashRam) {
        uint64_t ram = 1469598103934665603ull;
        ram = Hash(ram, (const void*)(uintptr_t)GBA_EWRAM_BASE, GBA_EWRAM_SIZE);
        ram = Hash(ram, (const void*)(uintptr_t)GBA_IWRAM_BASE, GBA_IWRAM_SIZE);
        ram = Hash(ram, (const void*)(uintptr_t)GBA_SRAM_BASE, 0x8000);
        printf(" ram=%016llx", (unsigned long long)ram);
    }
    printf("\n");
    for (int e = 0; e < sEventCount; e++) {
        if (Port_FrameCount() != sEvents[e].at)
            continue;
        if (!sEvents[e].path) {
            if (sEvents[e].width == 0)
                Port_HudSetMode(sEvents[e].hud);
            else
                Port_WideSetSize(sEvents[e].width, sEvents[e].height);
            continue;
        }
        FILE* f = fopen(sEvents[e].path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", width, height);
            for (int i = 0; i < width * height; i++) {
                const uint8_t rgb[3] = { (uint8_t)abgr[i], (uint8_t)(abgr[i] >> 8), (uint8_t)(abgr[i] >> 16) };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    if (Port_FrameCount() >= sFrames)
        Port_RequestQuit();
    return true;
}

uint16_t Port_HostPollKeys(void)
{
    return sScripted ? PortInputScriptKeys(PortFrameSteps() + 1) : 0;
}

void Port_HostQueueAudio(const int16_t* samples, int frames)
{
    (void)samples;
    (void)frames;
}

void Port_HostWaitFrame(void)
{
}

void Port_HostRumble(float low, float high, float pulse, int pulseMs)
{
    if (pulse > 0.0f)
        fprintf(stderr, "rumble at frame %llu: %.2f %.2f for %d ms\n", (unsigned long long)Port_FrameCount(), low,
                high, pulseMs);
}

uint8_t* Port_HostLoadRom(size_t* size, const char* error)
{
    FILE* f;
    uint8_t* data;
    long len;

    if (error) {
        fprintf(stderr, "%s: %s\n", sRomPath, error);
        return NULL;
    }
    f = fopen(sRomPath, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(len > 0 ? (size_t)len : 1);
    if (data && fread(data, 1, (size_t)len, f) != (size_t)len) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = (size_t)len;
    return data;
}

void Port_HostRomAccepted(const uint8_t* rom, size_t size)
{
    (void)rom;
    (void)size;
}

void Port_HostLoadSave(uint8_t* data, size_t size)
{
    FILE* f;

    if (!sSramPath)
        return;
    f = fopen(sSramPath, "rb");
    if (!f || fread(data, 1, size, f) == 0)
        fprintf(stderr, "%s: cannot read the save\n", sSramPath);
    if (f)
        fclose(f);
}

void Port_HostWriteSave(const uint8_t* data, size_t size)
{
    if (sSramOutPath) {
        FILE* f = fopen(sSramOutPath, "wb");
        if (!f || fwrite(data, 1, size, f) != size)
            fprintf(stderr, "%s: cannot write the save\n", sSramOutPath);
        if (f)
            fclose(f);
    }
    fprintf(stderr, "save written at frame %llu (%zu bytes)\n", (unsigned long long)Port_FrameCount(), size);
}

void Port_HostFrameBoundary(void)
{
    if (!Port_StateAllowed())
        return;
    if (Port_FrameCount() >= sSaveAt && !sState) {
        sStateSize = Port_StateSize();
        sState = malloc(sStateSize);
        Port_StateSave(sState);
        fprintf(stderr, "state saved at frame %llu (%zu bytes)\n", (unsigned long long)Port_FrameCount(), sStateSize);
        sSaveAt = ~0ul;
    }
    if (Port_FrameCount() >= sLoadAt && sState) {
        const unsigned long long at = Port_FrameCount();
        PortStateResult r = Port_StateLoad(sState, sStateSize);
        fprintf(stderr, "state loaded at frame %llu: %s (now frame %llu)\n", at, Port_StateResultText(r),
                (unsigned long long)Port_FrameCount());
        sLoadAt = ~0ul;
    }
}

// Port_CanvasSize against sizes worked out by hand: the GBA screen scaled to fit, and whole
// pixels on each side.
static int TestCanvas(void)
{
    static const struct {
        int drawW, drawH, integer, maxSize, w, h;
    } kCases[] = {
        { 1440, 960, 0, 0, 240, 160 },     // 3:2: the GBA screen, no margins
        { 1920, 1080, 0, 0, 284, 160 },    // 16:9 at 6.75: 284.4 wide
        { 2688, 1216, 0, 0, 352, 160 },    // phone at 7.6: 353.7
        { 1600, 1200, 0, 0, 240, 180 },    // 4:3 at 6.67: 180 tall
        { 1240, 1080, 0, 0, 240, 208 },    // 5.17: 208.9
        { 2560, 1080, 0, 0, 378, 160 },    // 21:9: 379.3, even margins
        { 5120, 1440, 0, 0, 568, 160 },    // 32:9 at 9
        { 640, 480, 0, 0, 240, 180 },      // tiny
        { 3840, 2160, 0, 0, 284, 160 },    // 4K: the same as 1080p
        { 1080, 1920, 0, 0, 240, 426 },    // portrait at 4.5: 426.7
        { 1920, 1080, 1, 0, 320, 180 },    // integer scale 6
        { 5120, 1440, 0, 400, 400, 160 },  // the renderer's texture limit
        { 0, 0, 0, 0, 111, 222 },          // minimised: unchanged
    };
    int failed = 0;

    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        int w = 111, h = 222;
        Port_CanvasSize(kCases[i].drawW, kCases[i].drawH, kCases[i].integer, kCases[i].maxSize, &w, &h);
        const bool ok = w == kCases[i].w && h == kCases[i].h;
        printf("canvas %4dx%-4d integer %d max %3d: %dx%d %s\n", kCases[i].drawW, kCases[i].drawH,
               kCases[i].integer, kCases[i].maxSize, w, h, ok ? "ok" : "FAIL");
        failed |= !ok;
    }
    printf("canvas solver: %s\n", failed ? "FAIL" : "PASS");
    return failed;
}

// The gameplay HUD as DrawGameplayHudOam (src/hud.c) places it on the GBA screen: x, y, width,
// height and group colour. Normal rooms show the hearts and the coin counter; boss rooms the
// hearts (smaller) and the boss gauge in the coin counter's place. Both sets are drawn, the gauge
// over the counter.
static const struct {
    const char* piece;
    int x, y, w, h;
    uint32_t color;
} kHudPieces[] = {
    { "hearts", 9, 6, 32, 16, 0xFF3030E0u },     { "hearts", 41, 6, 32, 16, 0xFF3030E0u },
    { "coins", 179, 6, 8, 8, 0xFF30D0E0u },      { "coins", 188, 6, 16, 8, 0xFF30D0E0u },
    { "coins", 204, 6, 32, 8, 0xFF30D0E0u },     { "boss gauge", 161, 6, 32, 8, 0xFFE09030u },
    { "boss gauge", 193, 6, 32, 8, 0xFFE09030u }, { "boss gauge", 225, 6, 16, 8, 0xFFE09030u },
};

static void Fill(uint32_t* px, int w, int h, int x0, int y0, int bw, int bh, uint32_t color)
{
    for (int y = y0; y < y0 + bh; y++)
        for (int x = x0; x < x0 + bw; x++)
            if (x >= 0 && y >= 0 && x < w && y < h)
                px[y * w + x] = color;
}

static int PlanHud(const char* dir)
{
    static const int kLadder[][2] = {
        { 1920, 1080 }, { 2688, 1216 }, { 1600, 1200 }, { 1240, 1080 }, { 2560, 1080 }, { 5120, 1440 },
        { 640, 480 },   { 3840, 2160 }, { 1080, 1920 }, { 1337, 777 },  { 1440, 960 },
    };
    int failed = 0;

    for (size_t i = 0; i < sizeof(kLadder) / sizeof(kLadder[0]); i++) {
        int w = GBA_SCREEN_WIDTH, h = GBA_SCREEN_HEIGHT;
        Port_CanvasSize(kLadder[i][0], kLadder[i][1], false, 0, &w, &h);
        const int mx = (w - GBA_SCREEN_WIDTH) / 2, my = (h - GBA_SCREEN_HEIGHT) / 2;
        uint32_t* px = calloc((size_t)w * h, sizeof(*px));
        char path[1024];
        if (!px)
            return 1;
        Fill(px, w, h, 0, 0, w, h, 0xFF202020u);                                       // margins
        Fill(px, w, h, mx, my, GBA_SCREEN_WIDTH, GBA_SCREEN_HEIGHT, 0xFF505050u);      // GBA screen
        for (size_t p = 0; p < sizeof(kHudPieces) / sizeof(kHudPieces[0]); p++) {
            const unsigned char dock = PortScreenShapeDockFor(kHudPieces[p].x, kHudPieces[p].y, kHudPieces[p].w,
                                                              kHudPieces[p].h);
            int x = kHudPieces[p].x + mx, y = kHudPieces[p].y + my;
            x += (dock & PORT_PPU_DOCK_LEFT) ? -mx : (dock & PORT_PPU_DOCK_RIGHT) ? mx : 0;
            y += (dock & PORT_PPU_DOCK_TOP) ? -my : (dock & PORT_PPU_DOCK_BOTTOM) ? my : 0;
            // Nothing becomes unreachable: every piece stays on the canvas as far as it is on the
            // GBA screen (the boss gauge's last piece overhangs the GBA screen's right edge by one
            // pixel in the game itself).
            const int gbaOver = kHudPieces[p].x + kHudPieces[p].w > GBA_SCREEN_WIDTH
                                    ? kHudPieces[p].x + kHudPieces[p].w - GBA_SCREEN_WIDTH
                                    : 0;
            const bool inside = x >= 0 && y >= 0 && x + kHudPieces[p].w - gbaOver <= w && y + kHudPieces[p].h <= h;
            Fill(px, w, h, x, y, kHudPieces[p].w, kHudPieces[p].h, kHudPieces[p].color);
            printf("plan %4dx%-4d canvas %dx%d: %-10s at %3d,%3d dock %s%s %s\n", kLadder[i][0], kLadder[i][1], w,
                   h, kHudPieces[p].piece, x, y, (dock & PORT_PPU_DOCK_LEFT) ? "left" : "right",
                   (dock & PORT_PPU_DOCK_TOP) ? "-top" : "-bottom", inside ? "ok" : "CLIPPED");
            failed |= !inside;
        }
        snprintf(path, sizeof(path), "%s/plan-%dx%d.ppm", dir, kLadder[i][0], kLadder[i][1]);
        FILE* f = fopen(path, "wb");
        if (!f) {
            free(px);
            return 1;
        }
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int k = 0; k < w * h; k++) {
            const uint8_t rgb[3] = { (uint8_t)px[k], (uint8_t)(px[k] >> 8), (uint8_t)(px[k] >> 16) };
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
        free(px);
    }
    printf("hud plan: %s\n", failed ? "FAIL" : "PASS");
    return failed;
}

static int WritePpm(const char* path, const uint32_t* px, int w, int h)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return 1;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int k = 0; k < w * h; k++) {
        const uint8_t rgb[3] = { (uint8_t)px[k], (uint8_t)(px[k] >> 8), (uint8_t)(px[k] >> 16) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 0;
}

// The HUD size Double plan on every ladder shape, for both layouts.
static int PlanHudDouble(const char* dir)
{
    static const int kLadder[][2] = {
        { 1920, 1080 }, { 2688, 1216 }, { 1600, 1200 }, { 1240, 1080 }, { 2560, 1080 }, { 5120, 1440 },
        { 640, 480 },   { 3840, 2160 }, { 1080, 1920 }, { 1337, 777 },  { 1440, 960 },
    };
    static const struct {
        const char* name;
        int layout, timer;
    } kCases[] = { { "level", PORT_HUD_LAYOUT_LEVEL, 0 },
                   { "escape", PORT_HUD_LAYOUT_LEVEL, 1 },
                   { "boss", PORT_HUD_LAYOUT_BOSS, 1 } };
    static const int kTimer[4] = { 80, 0, 161, 40 };  // screen_shape.c kTimer
    int failed = 0;

    for (size_t i = 0; i < sizeof(kLadder) / sizeof(kLadder[0]); i++) {
        for (size_t c = 0; c < sizeof(kCases) / sizeof(kCases[0]); c++) {
            const int layout = kCases[c].layout;
            int w = GBA_SCREEN_WIDTH, h = GBA_SCREEN_HEIGHT, count, bottom = 0;
            int box[2][4] = { { 1 << 20, 1 << 20, -(1 << 20), -(1 << 20) }, { 1 << 20, 1 << 20, -(1 << 20), -(1 << 20) } };
            Port_CanvasSize(kLadder[i][0], kLadder[i][1], false, 0, &w, &h);
            const int mx = (w - GBA_SCREEN_WIDTH) / 2, my = (h - GBA_SCREEN_HEIGHT) / 2;
            const struct PortHudPlan plan = PortScreenShapeHudPlan(w, h, PORT_PPU_HUD_DOUBLE, layout, kCases[c].timer);
            const struct PortHudPiece* p = PortScreenShapeHudPieces(layout, &count);
            uint32_t* px = calloc((size_t)w * h, sizeof(*px));
            bool bad = false;
            char path[1024];
            if (!px)
                return 1;
            Fill(px, w, h, 0, 0, w, h, 0xFF202020u);
            Fill(px, w, h, mx, my, GBA_SCREEN_WIDTH, GBA_SCREEN_HEIGHT, 0xFF505050u);
            if (kCases[c].timer)
                Fill(px, w, h, mx + kTimer[0], my + kTimer[1], kTimer[2] - kTimer[0], kTimer[3] - kTimer[1], 0xFFE0E0E0u);
            for (int k = 0; k < count; k++) {
                const int right = (PortScreenShapeDockFor(p[k].x, p[k].y, p[k].width, p[k].height) & PORT_PPU_DOCK_RIGHT) != 0;
                const int pw = p[k].width * plan.scale, ph = p[k].height * plan.scale;
                // The game's own overhang past the GBA screen's right edge (the boss gauge's tail).
                const int over = p[k].x + p[k].width > GBA_SCREEN_WIDTH ? (p[k].x + p[k].width - GBA_SCREEN_WIDTH) * plan.gaps : 0;
                int x, y;
                PortScreenShapeHudPlace(&plan, layout, w, h, p[k].x, p[k].y, p[k].width, p[k].height, &x, &y);
                x += mx;
                y += my;
                bad |= x < 0 || y < 0 || x + pw - over > w || y + ph > h;
                box[right][0] = x < box[right][0] ? x : box[right][0];
                box[right][1] = y < box[right][1] ? y : box[right][1];
                box[right][2] = x + pw > box[right][2] ? x + pw : box[right][2];
                box[right][3] = y + ph > box[right][3] ? y + ph : box[right][3];
                bottom = y + ph > bottom ? y + ph : bottom;
                Fill(px, w, h, x, y, pw, ph, right ? 0xFF30D0E0u : 0xFF3030E0u);
            }
            const bool overlap = box[0][0] < box[1][2] && box[1][0] < box[0][2] && box[0][1] < box[1][3] && box[1][1] < box[0][3];
            const bool tall = plan.scale > 1 && bottom * 100 > h * PORT_HUD_SHARE_CAP;
            bool timerHit = false;
            for (int g = 0; g < 2 && kCases[c].timer; g++)
                timerHit |= box[g][0] < mx + kTimer[2] && mx + kTimer[0] < box[g][2] && box[g][1] < my + kTimer[3] &&
                            my + kTimer[1] < box[g][3];
            printf("plan double %4dx%-4d canvas %dx%d %-6s: scale %d gaps x%d %s, HUD rows %d px (%d%% of %d), %s\n",
                   kLadder[i][0], kLadder[i][1], w, h, kCases[c].name, plan.scale, plan.gaps,
                   plan.stacked ? "stacked" : "side by side", bottom, bottom * 100 / h, h,
                   bad ? "CLIPPED" : overlap ? "OVERLAP" : tall ? "OVER THE SHARE CAP" : timerHit ? "ON THE TIMER" : "ok");
            failed |= bad || overlap || tall || timerHit;
            snprintf(path, sizeof(path), "%s/plan-%dx%d-%s.ppm", dir, kLadder[i][0], kLadder[i][1], kCases[c].name);
            if (WritePpm(path, px, w, h)) {
                free(px);
                return 1;
            }
            free(px);
        }
    }
    printf("hud double plan: %s\n", failed ? "FAIL" : "PASS");
    return failed;
}

static bool ParseSize(const char* text, int* w, int* h)
{
    return sscanf(text, "%dx%d", w, h) == 2 && *w > 0 && *h > 0;
}

static bool ParseHud(const char* text, int* mode)
{
    static const char* const kNames[] = { [PORT_PPU_HUD_NORMAL] = "normal", [PORT_PPU_HUD_HIDDEN] = "hidden",
                                         [PORT_PPU_HUD_DOUBLE] = "double" };
    for (int i = 0; i < (int)(sizeof(kNames) / sizeof(kNames[0])); i++)
        if (strcmp(text, kNames[i]) == 0) {
            *mode = i;
            return true;
        }
    fprintf(stderr, "unknown HUD mode %s\n", text);
    return false;
}

int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--test-canvas") == 0)
        return TestCanvas();
    if (argc == 3 && strcmp(argv[1], "--plan-hud") == 0)
        return PlanHud(argv[2]);
    if (argc == 4 && strcmp(argv[1], "--plan-hud") == 0 && strcmp(argv[3], "double") == 0)
        return PlanHudDouble(argv[2]);
    if (argc < 3) {
        fprintf(stderr, "usage: wl4_core_test ROM FRAMES [--input KEYS] [--save-at F] [--load-at F] "
                        "[--shot F FILE.ppm]... [--sram FILE.sav] [--canvas WxH | --canvas-at F WxH]...\n"
                        "       [--hud MODE | --hud-at F MODE]...\n"
                        "       wl4_core_test --test-canvas\n");
        return 2;
    }
    sRomPath = argv[1];
    sFrames = strtoul(argv[2], NULL, 10);
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            if (PortInputScriptLoad(argv[++i]))
                return 1;
            sScripted = true;
        } else if (strcmp(argv[i], "--save-at") == 0 && i + 1 < argc) {
            sSaveAt = strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--load-at") == 0 && i + 1 < argc) {
            sLoadAt = strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--shot") == 0 && i + 2 < argc && sEventCount < MAX_EVENTS) {
            sEvents[sEventCount].at = strtoul(argv[++i], NULL, 10);
            sEvents[sEventCount++].path = argv[++i];
        } else if (strcmp(argv[i], "--test-vram-ring") == 0) {
            PortScreenShapeTestVramRing(1);
        } else if (strcmp(argv[i], "--sram") == 0 && i + 1 < argc) {
            sSramPath = argv[++i];
        } else if (strcmp(argv[i], "--sram-out") == 0 && i + 1 < argc) {
            sSramOutPath = argv[++i];
        } else if (strcmp(argv[i], "--hash-ram") == 0) {
            sHashRam = true;
        } else if (strcmp(argv[i], "--canvas") == 0 && i + 1 < argc) {
            int w, h;
            if (!ParseSize(argv[++i], &w, &h))
                return 2;
            Port_WideSetSize(w, h);
        } else if (strcmp(argv[i], "--canvas-at") == 0 && i + 2 < argc && sEventCount < MAX_EVENTS) {
            sEvents[sEventCount].at = strtoul(argv[++i], NULL, 10);
            if (!ParseSize(argv[++i], &sEvents[sEventCount].width, &sEvents[sEventCount].height))
                return 2;
            sEvents[sEventCount++].path = NULL;
        } else if (strcmp(argv[i], "--hud") == 0 && i + 1 < argc) {
            int mode;
            if (!ParseHud(argv[++i], &mode))
                return 2;
            Port_HudSetMode(mode);
        } else if (strcmp(argv[i], "--hud-at") == 0 && i + 2 < argc && sEventCount < MAX_EVENTS) {
            sEvents[sEventCount].at = strtoul(argv[++i], NULL, 10);
            if (!ParseHud(argv[++i], &sEvents[sEventCount].hud))
                return 2;
            sEvents[sEventCount].width = 0;
            sEvents[sEventCount++].path = NULL;
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }
    return Port_Main(argc, argv);
}
