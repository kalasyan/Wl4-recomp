#ifndef GUARD_PORT_SCREEN_SHAPE_H
#define GUARD_PORT_SCREEN_SHAPE_H

// The game's screens on a picture larger than the GBA screen (port/src/screen_shape.c; the
// margins themselves are port/include/port/ppu.h's).

// How a screen uses a larger picture (the recomp baseline's A6 classes).
enum PortScreenClass {
    PORT_SCREEN_UNCLASSED,
    PORT_SCREEN_ROOM,  // the world: more of it in the margins; the HUD docks to the edges
    PORT_SCREEN_MENU,  // a menu: the GBA frame, centred, black around it
    PORT_SCREEN_FULL,  // a full-screen picture or film: the GBA frame, centred, black around it
};

struct PortScreen {
    const char *name;
    int cls;          // PORT_SCREEN_*
    const char *why;  // what the screen is, and why it has its class
};

// The class of a game mode (gMainGameMode), or NULL if it has none.
const struct PortScreen *PortScreenShapeScreen(int mode);

// Prints the screens table; returns nonzero if a game mode is unclassed.
int PortScreenShapeTest(void);

// Called by DrawGameplayHudOam (src/hud.c) once it has written the HUD to OAM slots 0 to
// slots - 1.
void PortScreenShapeHud(unsigned int slots);

// The dock bits (PORT_PPU_DOCK_*) of a HUD piece at rest at (x, y), width x height, on the GBA
// screen. The one rule for docking, used by the game and by the tests.
unsigned char PortScreenShapeDockFor(int x, int y, int width, int height);

// --- HUD size (the HUD row's Double) -------------------------------------------------------------
//
// The plan: a pure function of the canvas size and the HUD mode. In Double each piece of the
// gameplay HUD draws at twice its pixel size, still docked to its own edge, and the HUD stays
// inside a share of the picture's height. Where it does not fit, the plan yields in this order:
// the gaps to the edges stay at their GBA size, then the right-hand group (coins, boss gauge)
// moves under the left-hand one (hearts), then the HUD draws at Normal size. The escape and boss
// timer (top centre) is a prompt: it keeps its place and size, and the HUD keeps clear of it, so a
// boss fight, or a level once its frog switch is hit, can draw Normal where the level drew Double.
// A canvas without margins (the Native shape, or a 3:2 window) always draws Normal.

#define PORT_HUD_DOUBLE_SCALE 2     // the size Double draws each piece at
#define PORT_HUD_SHARE_CAP 30  // the HUD's rows take at most this percentage of the picture's height
#define PORT_HUD_GROUP_GAP 8   // the least gap between the left and right groups, side by side or stacked

// The HUD's two layouts (DrawGameplayHudOam): a level (hearts and coin counter) and a boss room
// (smaller hearts and the boss gauge).
enum PortHudLayout {
    PORT_HUD_LAYOUT_LEVEL,
    PORT_HUD_LAYOUT_BOSS,
    PORT_HUD_LAYOUT_COUNT,
};

struct PortHudPiece {
    const char *name;
    int x, y, width, height;  // at rest on the GBA screen
};

struct PortHudPlan {
    int scale;    // 1 or 2: the pieces' size
    int gaps;     // 1 or 2: the size of the gaps between a group and its edges
    int stacked;  // the right-hand group sits under the left-hand one
};

// The pieces of a layout; *count gets their number.
const struct PortHudPiece *PortScreenShapeHudPieces(int layout, int *count);

// The plan for a canvas of width x height pixels, a PortPpuHud mode and a layout; timer: the
// escape timer is on screen (a boss layout always counts its timer).
struct PortHudPlan PortScreenShapeHudPlan(int width, int height, int hudMode, int layout, int timer);

// Where a piece at rest at (x, y), width x height, on the GBA screen goes under a plan: its top
// left corner, in the GBA screen's coordinates of a canvas of canvasW x canvasH (the GBA screen
// in the middle).
void PortScreenShapeHudPlace(const struct PortHudPlan *plan, int layout, int canvasW, int canvasH, int x, int y,
                             int width, int height, int *outX, int *outY);

// Test only (wl4_core_test --test-vram-ring): instead of reading the room's tile data, the
// margins are streamed into the BG maps in VRAM every frame and read back from there, as a
// widened version of the game's own column and row streaming would. Past the size the 512x256
// maps hold, columns and rows overwrite each other; comparing with the normal picture measures
// that limit (NOTES.md).
void PortScreenShapeTestVramRing(int on);

#endif  // GUARD_PORT_SCREEN_SHAPE_H
