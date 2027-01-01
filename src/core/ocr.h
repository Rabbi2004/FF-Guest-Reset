// Level reader: recognises the account level badge in a lobby screencap.
// Garena exposes no authorized API for the level and it is not present in local
// game data or backups, so the only honest source is the proof screenshot the
// farm already takes: the lobby shows the level as a small light digit on the
// dark corner of the avatar badge (top-left of a 1600x900 frame).
#pragma once

#include <cstdint>
#include <vector>

namespace ffg {

// Decodes a PNG screencap (WIC) and reads the level digit(s) from the badge.
// Returns 0 when nothing recognizable is there (popup covering the badge,
// wrong screen, unreadable glyph) - never a guessed value.
int ocr_level_from_png(const std::vector<uint8_t>& png);

// Same, on already decoded 32bpp BGRA pixels (used by the unit tests).
int ocr_level_from_bgra(const uint8_t* px, int w, int h, int stride);

// Test hook: the 8x12 template art of one digit ('#' = ink), row 0..11.
const char* ocr_digit_art(int digit, int row);

}  // namespace ffg
