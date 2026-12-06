#pragma once

// The overlay's text renderer: the binary's freetype-gl port (FreeType 2.9.0, see
// OverlayFont.cpp). GL immediate mode; call with the overlay's GL context current.
namespace OverlayFont {
    // FUN_14002cd90(w, h): the shared 512x512 glyph atlas + the coordinate size.
    void init(int width, int height);
    // FUN_14002cdf0(w, h): the coordinate size (written on every overlay refit).
    void setSize(int width, int height);
    // FUN_14002ce10: width of a string at a pixel size.
    int textWidth(const char* s, int size);
    // FUN_14002ceb0: draw at (x, y) (top-left of the line box, overlay pixels), ARGB colour;
    // returns the advanced width.
    int drawText(const char* s, int x, int y, unsigned argb, int size);
    // FUN_14002d010: shadow (x+1, y+1, 0xcc000000) then the text; returns nothing in the
    // binary -- the recon returns the text pass's width for the caller.
    int drawTextShadow(const char* s, int x, int y, unsigned argb, int size);
}
