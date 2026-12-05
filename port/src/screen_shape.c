// The game's side of a picture larger than the GBA screen (port/include/port/ppu.h, the
// frontend's "Window" screen shape). Compiled with the game's layouts, like rumble_snapshot.c.
//
// - Every screen of the game is classed (kScreens): rooms show more of the world around the GBA
//   screen; everything else keeps the GBA frame, centred, with void (black) margins.
// - A room's margins come from the room's own tile data (gBackgroundInfo, the same blocks the
//   game streams into VRAM), not from VRAM: the 512x256 VRAM maps only hold the GBA screen and
//   a few blocks around it, and a wide canvas would read past them (NOTES.md: measured).
// - Outside the room's tile data the margins are void: black, for every layer.
// - The gameplay HUD (DrawGameplayHudOam) docks to the edges of the picture, and the HUD mode
//   can hide it (PORT_PPU_HUD).
#include "main.h"
#include "global_data.h"
#include "background_registers.h"
#include "oam.h"
#include "port/gba_io.h"
#include "port/ppu.h"
#include "port/screen_shape.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define GBA_WIDTH PORT_SCREEN_WIDTH
#define GBA_HEIGHT PORT_SCREEN_HEIGHT
// I/O register offsets (the game headers name the registers themselves; these are offsets).
#define SS_DISPCNT 0x000
#define SS_BG0CNT 0x008
#define SS_BG0HOFS 0x010
#define BLOCK 16       // a room block is 16x16 pixels: 2x2 map entries
#define STREAMED 0x10  // RoomHeader.bgNParam: the layer is streamed from room data (scrolling.c)

// Every screen of the game, by gMainGameMode. Reviewed against src/main.c's mode switch and the
// survey's 2D parts table (NOTES.md). A screen missing here is unclassed: the test fails
// (PortScreenShapeTest, wl4_headless --test-screens), and at run time it keeps the GBA frame.
static const struct PortScreen kScreens[GM_MAX] = {
    [GM_CUTSCENE] = { "cutscene", PORT_SCREEN_FULL,
                      "intro logos (affine zoom), title, opening and ending films, Mode 4 bitmap scenes" },
    [GM_STAGE_SELECT] = { "stage-select", PORT_SCREEN_MENU,
                          "passage map and level menus; window 0 already narrows the passage map" },
    [GM_GAME_SCREEN] = { "room", PORT_SCREEN_ROOM, "levels, boss rooms; the door vortex is Mode 1 and keeps the frame" },
    [GM_SOFT_RESET] = { "soft-reset", PORT_SCREEN_FULL, "a few frames of fade to the intro" },
    [GM_PAUSE] = { "pause", PORT_SCREEN_MENU, "pause menu, its own screen (not drawn over the room)" },
    [GM_QUIT] = { "quit", PORT_SCREEN_MENU, "quit confirmation, part of the pause screen" },
    [GM_MINIGAMES] = { "minigames", PORT_SCREEN_MENU, "minigame shop and the minigames, fixed 240x160 playfields" },
    [GM_ITEM_SHOP] = { "item-shop", PORT_SCREEN_MENU, "item shop before a boss" },
    [GM_DEMO] = { "demo", PORT_SCREEN_ROOM, "attract-mode demo: the room code with recorded input" },
    [GM_FILE_SELECT] = { "file-select", PORT_SCREEN_MENU, "file select and difficulty" },
    [GM_SAVE_RESET] = { "save-reset", PORT_SCREEN_MENU, "erase-data screen" },
    [GM_11] = { "mode-11", PORT_SCREEN_FULL, "set when leaving a course for the ending (no case in AgbMain)" },
    [GM_CREDITS] = { "credits", PORT_SCREEN_FULL, "credits and their bitmap pictures" },
};

const struct PortScreen *PortScreenShapeScreen(int mode)
{
    if (mode < 0 || mode >= GM_MAX || kScreens[mode].cls == PORT_SCREEN_UNCLASSED)
        return NULL;
    return &kScreens[mode];
}

int PortScreenShapeTest(void)
{
    int mode, failed = 0;

    for (mode = 0; mode < GM_MAX; mode++) {
        const struct PortScreen *screen = PortScreenShapeScreen(mode);
        if (!screen) {
            printf("screen shape: game mode %d is unclassed\n", mode);
            failed = 1;
        } else {
            printf("screen shape: mode %2d %-13s %-5s %s\n", mode, screen->name,
                   screen->cls == PORT_SCREEN_ROOM ? "room" : screen->cls == PORT_SCREEN_MENU ? "menu" : "full",
                   screen->why);
        }
    }
    // A mode past the table must count as unclassed, as a new one would.
    if (PortScreenShapeScreen(GM_MAX) != NULL) {
        printf("screen shape: mode %d past the table is not unclassed\n", GM_MAX);
        failed = 1;
    }
    printf("screen shape: %s\n", failed ? "FAIL" : "PASS");
    return failed;
}

// --- The world in the margins ------------------------------------------------------------------

struct Layer {
    const u16 *blocks;  // the room's blocks, row by row
    int width, height;  // in blocks
    const u16 *x, *y;   // the layer's camera, in quarter pixels (gBgNXPosition)
};

static struct Layer sLayers[3];
static int sLayerOfBg[4];  // the streamed room layer each background shows, or -1
static const u16 *sBlockTiles;
static int sWorldX, sWorldY;   // the room pixel at the GBA screen's top left
static int sWorldW, sWorldH;   // the room's size in pixels (layer 1, the main layer)
static unsigned int sWarned;

// From a 9-bit scroll register and the camera it came from, the camera as drawn (the register
// also holds the screen shake and per-line effects).
static int Unwrap(unsigned int reg, int camera)
{
    int delta = (int)((reg - (unsigned int)camera) & 0x1FF);
    return camera + (delta >= 256 ? delta - 512 : delta);
}

static int InWorld(int x, int y)
{
    x += sWorldX;
    y += sWorldY;
    return x >= 0 && y >= 0 && x < sWorldW && y < sWorldH;
}

static int Entry(int bg, unsigned int hofs, unsigned int vofs, int x, int y)
{
    const struct Layer *layer;
    int px, py, block;

    if (sLayerOfBg[bg] < 0)
        return PORT_PPU_ENTRY_VRAM;
    layer = &sLayers[sLayerOfBg[bg]];
    px = Unwrap(hofs, *layer->x >> 2) + x;
    py = Unwrap(vofs, *layer->y >> 2) + y;
    if (px < 0 || py < 0 || px >= layer->width * BLOCK || py >= layer->height * BLOCK)
        return PORT_PPU_ENTRY_NONE;
    block = layer->blocks[(py / BLOCK) * layer->width + px / BLOCK];
    // As scrolling.c uploads a block: top left, top right, bottom left, bottom right.
    return sBlockTiles[block * 4 + ((py >> 3) & 1) * 2 + ((px >> 3) & 1)];
}

// --- Test: the margins streamed through VRAM (PortScreenShapeTestVramRing) -----------------

static int sVramRing;

void PortScreenShapeTestVramRing(int on)
{
    sVramRing = on;
}

static int FromVram(int bg, unsigned int hofs, unsigned int vofs, int x, int y)
{
    (void)bg, (void)hofs, (void)vofs, (void)x, (void)y;
    return PORT_PPU_ENTRY_VRAM;
}

// Writes the room's map entry for every margin pixel of the frame into background bg's VRAM
// map, where the PPU reads it (the map wraps): what streaming the margins would do. Left and
// right margins first, then the top and bottom ones, so where they alias the later one wins.
static void StreamMarginsToVram(int bg, int marginX, int marginY)
{
    u16 cnt = PortIoRead16(SS_BG0CNT + 2 * bg);
    unsigned int hofs = PortIoRead16(SS_BG0HOFS + 4 * bg) & 0x1FF;
    unsigned int vofs = PortIoRead16(SS_BG0HOFS + 4 * bg + 2) & 0x1FF;
    unsigned int size = cnt >> 14;
    u8 *map = (u8 *)(uintptr_t)(0x06000000u + (((cnt >> 8) & 0x1Fu) << 11));
    int pass, x, y;

    for (pass = 0; pass < 2; pass++) {
        for (y = -marginY; y < GBA_HEIGHT + marginY; y++) {
            for (x = -marginX; x < GBA_WIDTH + marginX; x++) {
                int horizontal = x < 0 || x >= GBA_WIDTH, vertical = y < 0 || y >= GBA_HEIGHT;
                unsigned int tx = ((hofs + (unsigned int)x) & 0x1FF) >> 3, ty = ((vofs + (unsigned int)y) & 0x1FF) >> 3;
                unsigned int offset;
                int entry;

                if (pass == 0 ? !horizontal : (horizontal || !vertical))
                    continue;
                entry = Entry(bg, hofs, vofs, x, y);
                if (entry < 0)
                    entry = 0;
                offset = ((ty & 31) * 32 + (tx & 31)) * 2;
                if (size & 1)
                    offset += (tx & 32) ? 0x800 : 0;
                if (size == 2)
                    offset += (ty & 32) ? 0x800 : 0;
                else if (size == 3)
                    offset += (ty & 32) ? 0x1000 : 0;
                map[offset] = (u8)entry;
                map[offset + 1] = (u8)(entry >> 8);
            }
        }
    }
}

static const struct PortScreen *CurrentScreen(void)
{
    const struct PortScreen *screen = PortScreenShapeScreen(gMainGameMode);

    if (!screen && sWarned != (unsigned int)gMainGameMode + 1) {
        fprintf(stderr, "screen shape: unclassed game mode %d keeps the GBA frame\n", gMainGameMode);
        sWarned = (unsigned int)gMainGameMode + 1;
    }
    return screen;
}

void PortScreenShapeFrame(struct PortPpuMargins *margins)
{
    static const u16 *const kX[3] = { &gBg0XPosition, &gBg1XPosition, &gBg2XPosition };
    static const u16 *const kY[3] = { &gBg0YPosition, &gBg1YPosition, &gBg2YPosition };
    const struct PortScreen *screen = CurrentScreen();
    const struct BackgroundInfo *info = &gBackgroundInfo;
    const u8 params[3] = { gCurrentRoomHeader.bg0Param, gCurrentRoomHeader.bg1Param, gCurrentRoomHeader.bg2Param };
    int n, mainBg = -1;

    margins->show = 0;
    if (!screen || screen->cls != PORT_SCREEN_ROOM || (PortIoRead16(SS_DISPCNT) & 7) != 0)
        return;
    sLayers[0].blocks = GP(info->pBg0Data), sLayers[0].width = info->bg0Width, sLayers[0].height = info->bg0Height;
    sLayers[1].blocks = GP(info->pBg1Data), sLayers[1].width = info->bg1Width, sLayers[1].height = info->bg1Height;
    sLayers[2].blocks = GP(info->pBg2Data), sLayers[2].width = info->bg2Width, sLayers[2].height = info->bg2Height;
    sBlockTiles = GP(gBackgroundTileTables.top);
    if (!sBlockTiles || !sLayers[1].blocks || sLayers[1].width <= 0 || sLayers[1].height <= 0)
        return;
    // Each streamed layer is uploaded to the map at screen block 2 * layer (scrolling.c); the
    // background whose BGCNT points there shows it.
    for (n = 0; n < 4; n++) {
        unsigned int screenBase = (PortIoRead16(SS_BG0CNT + 2 * n) >> 8) & 0x1F;
        int layer = (int)screenBase / 2;
        sLayerOfBg[n] = -1;
        if ((screenBase & 1) == 0 && layer < 3 && (params[layer] & STREAMED) && sLayers[layer].blocks) {
            sLayerOfBg[n] = layer;
            sLayers[layer].x = kX[layer];
            sLayers[layer].y = kY[layer];
            if (layer == 1)
                mainBg = n;
        }
    }
    if (mainBg < 0)
        return;
    sWorldW = sLayers[1].width * BLOCK;
    sWorldH = sLayers[1].height * BLOCK;
    sWorldX = Unwrap(PortIoRead16(SS_BG0HOFS + 4 * mainBg) & 0x1FF, gBg1XPosition >> 2);
    sWorldY = Unwrap(PortIoRead16(SS_BG0HOFS + 4 * mainBg + 2) & 0x1FF, gBg1YPosition >> 2);
    margins->show = 1;
    margins->inWorld = InWorld;
    margins->entry = Entry;
    if (sVramRing) {
        for (n = 0; n < 4; n++)
            if (sLayerOfBg[n] >= 0)
                StreamMarginsToVram(n, margins->marginX, margins->marginY);
        margins->entry = FromVram;
    }
}

// --- The HUD ------------------------------------------------------------------------------------

static const u8 kObjSize[16][2] = {
    { 8, 8 },  { 16, 16 }, { 32, 32 }, { 64, 64 }, { 16, 8 }, { 32, 8 }, { 32, 16 }, { 64, 32 },
    { 8, 16 }, { 8, 32 },  { 16, 32 }, { 32, 64 }, { 0, 0 },  { 0, 0 }, { 0, 0 },   { 0, 0 },
};

static unsigned int sHudSlots;  // OAM slots 0 to sHudSlots - 1 hold the HUD, in the step below
static u8 sHudStep;             // gMainTimer of the step that drew it

void PortScreenShapeHud(unsigned int slots)
{
    sHudSlots = slots <= MAX_OAM_SLOTS ? slots : MAX_OAM_SLOTS;
    sHudStep = gMainTimer;
}

unsigned char PortScreenShapeDockFor(int x, int y, int width, int height)
{
    // Each piece docks by where it rests on the GBA screen: the left half to the left edge, the
    // right half to the right; the top half to the top edge, the bottom half to the bottom.
    return (unsigned char)((x + width / 2 < GBA_WIDTH / 2 ? PORT_PPU_DOCK_LEFT : PORT_PPU_DOCK_RIGHT) |
                           (y + height / 2 < GBA_HEIGHT / 2 ? PORT_PPU_DOCK_TOP : PORT_PPU_DOCK_BOTTOM));
}

void PortScreenShapeDock(unsigned char dock[128])
{
    unsigned int i;

    memset(dock, 0, 128);
    // The HUD is in the OAM buffer only if this step drew it (gMainGameMode may already name the
    // next screen, the pause menu, while the buffer still holds the room).
    if (sHudStep != gMainTimer || sHudSlots == 0)
        return;
    for (i = 0; i < sHudSlots; i++) {
        const u16 *oam = (const u16 *)&gOamBuffer[i];
        const u8 *size = kObjSize[(oam[0] >> 14) * 4 + (oam[1] >> 14)];
        int x = oam[1] & 0x1FF, y = oam[0] & 0xFF;
        if (x >= 256)
            x -= 512;
        if (y >= 192)
            y -= 256;
        dock[i] = PortScreenShapeDockFor(x, y, size[0], size[1]) | PORT_PPU_HUD;
    }
}
