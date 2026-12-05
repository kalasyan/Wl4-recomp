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

// Test only (wl4_core_test --test-vram-ring): instead of reading the room's tile data, the
// margins are streamed into the BG maps in VRAM every frame and read back from there, as a
// widened version of the game's own column and row streaming would. Past the size the 512x256
// maps hold, columns and rows overwrite each other; comparing with the normal picture measures
// that limit (NOTES.md).
void PortScreenShapeTestVramRing(int on);

#endif  // GUARD_PORT_SCREEN_SHAPE_H
