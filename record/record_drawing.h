// The drawing sums for the record. Nothing in here talks to the hardware.
// Settings live at the top of record.ino.

#pragma once
#include <algorithm>
#include <math.h>
#include <stdint.h>

using std::max;
using std::min;

struct Colour {
  float r, g, b;                       // each from 0 to 255
};

inline Colour hex(uint32_t value) {
  return {(float)(value >> 16 & 255), (float)(value >> 8 & 255), (float)(value & 255)};
}

inline float limit(float value, float low, float high) {
  return value < low ? low : value > high ? high : value;
}

// Mixes two colours. An amount of 0 gives the first and 1 gives the second.
inline Colour mix(Colour a, Colour b, float amount) {
  return {a.r + (b.r - a.r) * amount, a.g + (b.g - a.g) * amount, a.b + (b.b - a.b) * amount};
}

// The screen stores each dot in 16 bits: 5 for red, 6 for green, 5 for blue.
inline uint16_t pack(Colour c) {
  return (uint16_t)(lroundf(c.r * 31 / 255) << 11 | lroundf(c.g * 63 / 255) << 5 |
                    lroundf(c.b * 31 / 255));
}

// The screen wants the two halves of those 16 bits the other way round.
inline uint16_t swapHalves(uint16_t dot) {
  return (uint16_t)(dot << 8 | dot >> 8);
}

inline uint16_t forScreen(Colour c) {
  return swapHalves(pack(c));
}

// ---------------------------------------------------------------------------
// Vinyl: the part that stays still. Its rings look the same at any angle, so as
// the record turns, only the artwork and the marks below need redrawing.
// ---------------------------------------------------------------------------

const uint32_t VINYL = 0x111111;

// The colour of one dot of vinyl, measured from the middle of the record.
inline Colour vinylDot(float dx, float dy, float recordRadius, float artworkRadius) {
  const float scale = recordRadius / 276;     // the mockup's record is 276 across the radius
  float distance = sqrtf(dx * dx + dy * dy);
  if (distance > recordRadius) return hex(0x000000);

  Colour colour = hex(VINYL);

  // Grooves, with a darker gap after every ninth.
  float outermost = recordRadius * 0.97f;
  float spacing = 6 * scale;
  int ring = lroundf((outermost - distance) / spacing);
  float ringRadius = outermost - ring * spacing;
  if (ring >= 0 && ringRadius > artworkRadius + 8 * scale) {
    float cover = limit(0.5f + 0.75f * scale - fabsf(distance - ringRadius), 0, 1);
    colour = mix(colour, hex(ring % 9 ? 0x232323 : 0x050505), cover);
  }

  // Two faint wedges of light, on opposite sides.
  if (distance < outermost && distance > 1) {
    const float middle = -0.76f, halfWidth = 0.19f;
    float direction = atan2f(dy, dx);
    float away = fabsf(remainderf(direction - middle, (float)M_PI));
    float cover = limit(0.5f + (halfWidth - away) * distance, 0, 1);
    colour = mix(colour, hex(0xFFFFFF), cover * 0.07f);
  }

  // A lighter rim.
  float rim = limit(0.5f + 1.5f * scale - fabsf(distance - (recordRadius - 2 * scale)), 0, 1);
  return mix(colour, hex(0x444444), rim);
}

// ---------------------------------------------------------------------------
// Artwork: the flat, unturned label.
// ---------------------------------------------------------------------------

// It's stored as a square, slightly wider than the circle cut from it.
inline int artworkWidth(int radius) {
  return radius * 2 + 4;
}

inline size_t artworkBytes(int radius) {
  return artworkWidth(radius) * artworkWidth(radius) * sizeof(uint16_t);
}

// Draws the label once, with its round edge and the hole in the middle. "colourAt"
// gives the picture's colour at any x and y, which each run from -1 to 1.
template <typename ColourAt>
void makeLabel(uint16_t *artwork, int radius, ColourAt colourAt) {
  const int width = artworkWidth(radius);
  const float middle = width / 2.0f;

  for (int row = 0; row < width; row++) {
    for (int column = 0; column < width; column++) {
      float dx = column + 0.5f - middle, dy = row + 0.5f - middle;
      float distance = sqrtf(dx * dx + dy * dy);
      Colour colour = hex(VINYL);
      if (distance < radius + 1) {
        Colour total = {0, 0, 0};      // average four points a dot, for clean edges
        for (int i = 0; i < 4; i++) {
          Colour c = colourAt((dx + (i % 2 ? 0.25f : -0.25f)) / radius, (dy + (i / 2 ? 0.25f : -0.25f)) / radius);
          total = {total.r + c.r, total.g + c.g, total.b + c.b};
        }
        colour = {total.r / 4, total.g / 4, total.b / 4};
        colour = mix(colour, hex(VINYL), limit(distance - radius + 0.5f, 0, 1));
        colour = mix(hex(0x000000), colour, limit(distance - 6 + 0.5f, 0, 1));
      }
      artwork[row * width + column] = pack(colour);
    }
  }
}

// For adverts, or if the artwork can't be fetched. The square shows it's turning.
inline void makePlainLabel(uint16_t *artwork, int radius) {
  makeLabel(artwork, radius, [](float x, float y) {
    return hex(fabsf(x) < 0.1f && y > -0.75f && y < -0.55f ? 0xF0997B : 0xD85A30);
  });
}

// Turns a square picture into a label. The picture has 3 bytes a dot: red, green, blue.
inline void makePictureLabel(uint16_t *artwork, int radius, const uint8_t *picture, int size) {
  makeLabel(artwork, radius, [picture, size](float x, float y) {
    float px = limit((x + 1) / 2 * size - 0.5f, 0, size - 1.001f);
    float py = limit((y + 1) / 2 * size - 0.5f, 0, size - 1.001f);
    int left = px, top = py;
    auto dot = [&](int column, int row) {
      const uint8_t *p = picture + (row * size + column) * 3;
      return Colour{(float)p[0], (float)p[1], (float)p[2]};
    };
    Colour above = mix(dot(left, top), dot(left + 1, top), px - left);
    Colour below = mix(dot(left, top + 1), dot(left + 1, top + 1), px - left);
    return mix(above, below, py - top);
  });
}

// ---------------------------------------------------------------------------
// Turning. For every dot on the screen, this works out which part of the flat
// artwork lands there. It runs for about 43,000 dots a frame, so it uses whole
// numbers, which are quicker: positions are counted in 65,536ths of a dot.
// ---------------------------------------------------------------------------

// The Arduino IDE normally makes code small rather than fast. This is the busiest part,
// so it asks for fast.
#pragma GCC push_options
#pragma GCC optimize("O3")

// How far a row of the circle reaches either side of the middle.
inline int halfWidthOfRow(int row, int radius) {
  float dy = row + 0.5f;
  float squared = radius * radius - dy * dy;
  return squared <= 0 ? 0 : (int)sqrtf(squared);
}

// Mixes two dots. Spreading the colours out lets one sum handle all three.
// The amount runs from 0 to 32.
inline uint32_t spread(uint16_t dot) {
  return (dot | (uint32_t)dot << 16) & 0x07E0F81F;
}

inline uint32_t mixSpread(uint32_t a, uint32_t b, uint32_t amount) {
  return (a * (32 - amount) + b * amount) >> 5 & 0x07E0F81F;
}

// Fills "out" with one row of turned artwork, half dots each side of the middle.
// The squash narrows it, from 1 for face on to near 0 for edge on.
inline void turnedRow(const uint16_t *artwork, int radius, float angle, int row, int half,
                      float squash, uint16_t *out) {
  const int width = artworkWidth(radius);
  const float middle = width / 2.0f;
  const float c = cosf(angle), s = sinf(angle);
  const float dx = (-half + 0.5f) / squash, dy = row + 0.5f;

  // Blending starts from the dot up and to the left, hence the half.
  int32_t x = (int32_t)((dx * c + dy * s + middle - 0.5f) * 65536);
  int32_t y = (int32_t)((dy * c - dx * s + middle - 0.5f) * 65536);
  const int32_t stepX = (int32_t)(c / squash * 65536), stepY = (int32_t)(-s / squash * 65536);

  for (int i = 0; i < half * 2; i++, x += stepX, y += stepY) {
    const uint16_t *dot = artwork + (y >> 16) * width + (x >> 16);
    uint32_t across = x >> 11 & 31, down = y >> 11 & 31;
    uint32_t top = mixSpread(spread(dot[0]), spread(dot[1]), across);
    uint32_t bottom = mixSpread(spread(dot[width]), spread(dot[width + 1]), across);
    uint32_t mixed = mixSpread(top, bottom, down);
    out[i] = swapHalves((uint16_t)(mixed | mixed >> 16));
  }
}

#pragma GCC pop_options
