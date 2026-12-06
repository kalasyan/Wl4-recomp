#ifndef GUARD_PORT_PPU_H
#define GUARD_PORT_PPU_H

#include <stdint.h>

// The GBA's display: draws each visible line from the registers, VRAM, palette RAM and OAM
// at the start of its HBlank, before the HBlank DMA transfers, as the hardware does. That
// keeps the game's per-line effects (HBlank DMA, HBlank and VCount interrupts) working.
//
// It covers modes 0-5, text and affine backgrounds, regular and affine sprites, the
// windows (including the OBJ window), blending, brightness and mosaic. Where the hardware is
// unclear, it does what mGBA 0.10.5's software renderer does, which the port is checked
// against (port/tools/diff_screens.py).

#define PORT_SCREEN_WIDTH 240
#define PORT_SCREEN_HEIGHT 160

// How blended colours are computed. The GBA blends 5-bit channels; mGBA blends 8-bit ones
// and rounds differently, so its blended pixels can be one step off. PORT_PPU_COLORS_MGBA
// reproduces mGBA exactly, for comparing screenshots.
enum PortPpuColors {
    PORT_PPU_COLORS_GBA,
    PORT_PPU_COLORS_MGBA,
};

// Puts the display in its power-on state, with the given colour maths.
void PortPpuReset(enum PortPpuColors colors);

// --- A canvas larger than the GBA screen (the frontend's "Window" screen shape) ----------------
//
// The picture can be wider and taller than 240x160. The GBA screen stays in the middle, drawn
// exactly as before; the margins around it are drawn from the same registers, VRAM and OAM, in
// the GBA screen's coordinates (x < 0 or x >= 240, lines < 0 or >= 160). At 240x160 nothing of
// this runs and the picture is the GBA's.
//
// What the margins show comes from the game (port/src/screen_shape.c): screens that keep the
// GBA frame leave them void, and rooms fill them from the room's own tile data, which has no
// size limit, instead of from the 512x256 VRAM maps.

// Bits of PortPpuMargins.objDock: a sprite moved by the margin to the picture's edge.
#define PORT_PPU_DOCK_LEFT 1
#define PORT_PPU_DOCK_RIGHT 2
#define PORT_PPU_DOCK_TOP 4
#define PORT_PPU_DOCK_BOTTOM 8
#define PORT_PPU_DOCK_SIDES 15
// Also in objDock: the sprite is a piece of the gameplay HUD (DrawGameplayHudOam), which the
// HUD mode can hide.
#define PORT_PPU_HUD 16
// Also in objDock: the HUD piece draws at twice its size at its planned place (HUD size Double).
#define PORT_PPU_HUD_X2 32

// The game's answer for one frame, asked before its first line.
struct PortPpuMargins {
    // Set by the PPU before it asks: this frame's margins, per side.
    int marginX, marginY;
    // 0: every margin pixel is void and shows only a black backdrop (screens that keep the GBA
    // frame). Otherwise void pixels (outside the world) have no backgrounds and a black backdrop,
    // with the sprites over them. Blending and brightness (fades, flashes) apply to void pixels.
    int show;
    // Whether the screen pixel (x, y) lies inside the world; void if not. NULL: everywhere.
    int (*inWorld)(int x, int y);
    // The map entry of text background `bg` at the screen pixel (x, y) of a margin, given the
    // background's scroll registers: an entry (0-0xFFFF), PORT_PPU_ENTRY_NONE for a transparent
    // pixel, or PORT_PPU_ENTRY_VRAM to read the VRAM map as the GBA would (it wraps). NULL: VRAM.
    int (*entry)(int bg, unsigned int hofs, unsigned int vofs, int x, int y);
};
#define PORT_PPU_ENTRY_NONE (-1)
#define PORT_PPU_ENTRY_VRAM (-2)

// Asks for a canvas of width x height pixels (at least 240x160; the margins are whole pixels,
// (width - 240) / 2 on each side, rounded down). It takes effect at the next frame's first line.
void PortPpuSetCanvas(int width, int height);

// The size of the picture PortPpuFrame() returns.
int PortPpuFrameWidth(void);
int PortPpuFrameHeight(void);

// The HUD mode (the frontend's "HUD" row). Normal draws the gameplay HUD as the game does;
// Hidden leaves its sprites out of the picture (they still take their GBA drawing time, so the
// other sprites on those lines are drawn exactly as before). Only the picture changes, never
// the game. It takes effect from the next frame.
enum PortPpuHud {
    PORT_PPU_HUD_NORMAL,
    PORT_PPU_HUD_HIDDEN,
    // Each HUD piece at twice its pixel size, still docked to its edge, where the picture has
    // room for it (port/src/screen_shape.c PortScreenShapeHudPlan); elsewhere Normal.
    PORT_PPU_HUD_DOUBLE,
};
void PortPpuSetHud(int mode);

// Provided by the game side (port/src/screen_shape.c). PortScreenShapeFrame fills in the
// margins for the frame about to be drawn; PortScreenShapeDock gives, at the end of a frame,
// the dock bits (and PORT_PPU_HUD) of each of the 128 sprites the next frame shows (the OAM
// the VBlank handler is about to copy). With the HUD mode Double on a canvas of
// canvasW x canvasH it also gives, for a piece marked PORT_PPU_HUD_X2, where its top left
// corner goes (place, in the GBA screen's coordinates).
void PortScreenShapeFrame(struct PortPpuMargins *margins);
void PortScreenShapeDock(unsigned char dock[128], int hudMode, int canvasW, int canvasH, short place[128][2]);

// Called at the start of each line's HBlank (0-227): draws lines 0-159, and finishes the
// frame at line 160.
void PortPpuHBlank(unsigned int line);

// The picture, row by row: 32-bit pixels with red in the low byte, then green and blue
// (SDL_PIXELFORMAT_XBGR8888). The GBA's 5-bit channels c become (c << 3) | (c >> 2).
// Complete at the start of VBlank. PortPpuFrameWidth() x PortPpuFrameHeight() pixels.
const uint32_t *PortPpuFrame(void);

#endif  // GUARD_PORT_PPU_H
