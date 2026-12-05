// A host without a window for the frontend's core (core.c), to test it headless:
//
//   wl4_core_test ROM FRAMES [--input KEYS] [--save-at F] [--load-at F] [--shot F FILE.ppm]...
//                 [--sram FILE.sav] [--sram-out FILE.sav] [--hash-ram]
//                 [--canvas WxH | --canvas-at F WxH]... [--test-vram-ring]
//   wl4_core_test --test-canvas
//
// --sram starts from a copy of an in-game save (it is never written); --sram-out writes the save
// the game makes to FILE. --hash-ram adds a hash of the game's RAM (EWRAM, IWRAM, SRAM) to each
// frame's line: the game state, which the picture size must never change. --canvas asks for a picture
// of WxH pixels from the start (the "Window" screen shape; port.h Port_WideSetSize), --canvas-at
// from frame F on, to test resizing. --test-canvas checks Port_CanvasSize, the canvas solver.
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
#include "port/screen_shape.h"

static const char* sRomPath;
static unsigned long sFrames;
static unsigned long sSaveAt = ~0ul, sLoadAt = ~0ul;
#define MAX_EVENTS 64
static struct {
    unsigned long at;
    const char* path;  // a shot, or NULL for a canvas change
    int width, height; // canvas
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

static bool ParseSize(const char* text, int* w, int* h)
{
    return sscanf(text, "%dx%d", w, h) == 2 && *w > 0 && *h > 0;
}

int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--test-canvas") == 0)
        return TestCanvas();
    if (argc < 3) {
        fprintf(stderr, "usage: wl4_core_test ROM FRAMES [--input KEYS] [--save-at F] [--load-at F] "
                        "[--shot F FILE.ppm]... [--sram FILE.sav] [--canvas WxH | --canvas-at F WxH]...\n"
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
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }
    return Port_Main(argc, argv);
}
