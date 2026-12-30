// Faint marks in the grooves, which turn with the artwork so the whole record looks
// like it's spinning. Nothing in here talks to the hardware.
//
// The dots round each mark's groove are listed once, in order. A mark is a stretch of
// that list. When it moves on a little, its middle looks the same, so only the dots
// near its two ends need redrawing.

#pragma once
#include <esp_heap_caps.h>
#include "record_drawing.h"

#pragma GCC push_options
#pragma GCC optimize("O3")

// The same marks as in the mockup.
struct Mark {
  float distance;                      // from 0 at the artwork to 1 near the rim
  float start, length;                 // in radians
};
const Mark MARKS[] = {{.08, .3, .7}, {.16, 2.6, .5}, {.22, 4.6, .9}, {.3, 1.4, .4}, {.37, 3.5, .7},
                      {.45, 5.5, .5}, {.5, .8, .8}, {.58, 2.3, .45}, {.64, 4.2, .7}, {.71, 5.9, .5},
                      {.77, 1.7, .6}, {.84, 3.2, .4}, {.9, 4.9, .6}, {.95, .1, .45}};
const int MARK_COUNT = sizeof(MARKS) / sizeof(MARKS[0]);

// A part of the screen that has changed.
struct Box {
  int left = 9999, top = 9999, right = -1, bottom = -1;

  void add(int x, int y) {
    left = min(left, x);
    right = max(right, x);
    top = min(top, y);
    bottom = max(bottom, y);
  }
};

class Groove {
public:
  float radius = 0;

  // Lists the dots, for a record in a square picture this many dots wide.
  bool begin(const Mark &mark, int width, float artworkRadius) {
    const float middle = width / 2.0f, scale = middle / 276;
    radius = artworkRadius + 8 * scale + (middle - 20 * scale - artworkRadius) * mark.distance;
    length = mark.length;
    start = mark.start;

    int room = 2 * PI * radius * (HALF_WIDTH * 2 + 1.5f) + 100;
    dots = (Dot *)heap_caps_malloc(room * sizeof(Dot), MALLOC_CAP_SPIRAM);
    if (!dots) return false;
    const float outer = radius + HALF_WIDTH + 0.5f, inner = radius - HALF_WIDTH - 0.5f;
    for (int y = 0; y < width; y++) {
      float dy = y + 0.5f - middle;
      if (fabsf(dy) >= outer) continue;
      int from = fabsf(dy) < inner ? (int)sqrtf(inner * inner - dy * dy) - 1 : 0;
      int to = (int)sqrtf(outer * outer - dy * dy) + 1;
      for (int side = -1; side <= 1; side += 2) {
        for (int i = max(from, 0); i <= to; i++) {
          int x = side > 0 ? width / 2 + i : width / 2 - 1 - i;
          float dx = x + 0.5f - middle;
          float cover = limit(0.5f + HALF_WIDTH - fabsf(sqrtf(dx * dx + dy * dy) - radius), 0, 1);
          int level = lroundf(cover * 255);
          if (level && count < room) dots[count++] = {turned(atan2f(dy, dx)), (int16_t)x, (int16_t)y, (uint8_t)level};
        }
      }
    }
    std::sort(dots, dots + count, [](const Dot &a, const Dot &b) { return a.around < b.around; });
    return true;
  }

  bool hasMoved(float angle) const { return !drawn || angle != drawnAngle; }

  // Moves the mark to a new angle. It calls "paint(from, to)" for each stretch of
  // the groove that looks different, in radians. Use "eachDot" to paint one.
  template <typename Paint>
  void moveTo(float angle, Paint paint) {
    float before = drawnAngle + start, after = angle + start;
    float moved = remainderf(after - before, 2 * (float)PI);
    float softEnd = SOFT_END / radius;
    bool wasDrawn = drawn;
    drawnAngle = angle;
    drawn = true;
    if (!wasDrawn) {
      paint(after, after + length);
    } else if (fabsf(moved) + softEnd >= length) {
      paint(before, before + length);
      paint(after, after + length);
    } else {
      float first = after - max(moved, 0.0f), last = after - min(moved, 0.0f);
      paint(first, last + softEnd);
      paint(first + length - softEnd, last + length);
    }
  }

  // Calls "paintDot(x, y, strength)" for every dot in a stretch. The strength is how
  // much of the mark shows there, from 0 to 1.
  template <typename PaintDot>
  void eachDot(float from, float to, PaintDot paintDot) const {
    const uint16_t markFrom = turned(drawnAngle + start), firstTurn = turned(from) - 1;
    const int stretch = min((to - from) * TURN + 3, 65535.0f);
    const float softEnd = SOFT_END / radius * TURN, markLength = length * TURN;
    const Dot *end = dots + count;
    const Dot *dot = std::lower_bound((const Dot *)dots, end, firstTurn, [](const Dot &d, uint16_t a) { return d.around < a; });
    for (int i = 0; i < count; i++, dot++) {
      if (dot == end) dot = dots;      // back round to the beginning
      if ((uint16_t)(dot->around - firstTurn) > stretch) break;
      float along = (uint16_t)(dot->around - markFrom);
      float strength = drawn ? limit(min(along, markLength - along) / softEnd, 0, 1) : 0;
      paintDot(dot->x, dot->y, strength * dot->cover / 255);
    }
  }

private:
  static constexpr float HALF_WIDTH = 1, SOFT_END = 12; // in dots
  static constexpr float TURN = 65536 / (2 * 3.14159265f); // angles are counted in 65,536ths of a turn

  struct Dot {
    uint16_t around;
    int16_t x, y;
    uint8_t cover;
  };
  Dot *dots = nullptr;
  int count = 0;
  float start = 0, length = 0;
  bool drawn = false;
  float drawnAngle = 0;

  static uint16_t turned(float angle) { return (uint16_t)(int32_t)floorf(angle * TURN); }
};

#pragma GCC pop_options
