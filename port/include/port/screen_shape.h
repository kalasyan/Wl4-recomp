#ifndef GUARD_PORT_SCREEN_SHAPE_H
#define GUARD_PORT_SCREEN_SHAPE_H

// The game's screens on a picture larger than the GBA screen (port/src/screen_shape.c; the
// margins themselves are port/include/port/ppu.h's).

// Test only (wl4_core_test --test-vram-ring): instead of reading the room's tile data, the
// margins are streamed into the BG maps in VRAM every frame and read back from there, as a
// widened version of the game's own column and row streaming would. Past the size the 512x256
// maps hold, columns and rows overwrite each other; comparing with the normal picture measures
// that limit (NOTES.md).
void PortScreenShapeTestVramRing(int on);

#endif  // GUARD_PORT_SCREEN_SHAPE_H
