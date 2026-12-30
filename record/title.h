// The song's title and artist, curved round the top of the vinyl. The words are
// drawn flat first, then each dot on the curve looks up which part of them it shows.
// Settings live at the top of record.ino.

#pragma once
#include <M5Unified.h>
#include "record_drawing.h"

#pragma GCC push_options
#pragma GCC optimize("O3")

class Title {
public:
  static constexpr float FADE_IN = 0.35f, FADE_OUT = 0.5f; // in seconds

  // Works out the curve once, because its sums are slow. The radii are in dots.
  bool begin(float recordRadius, float artworkRadius, const lgfx::IFont *font) {
    this->font = font;
    middle = recordRadius;
    const float scale = recordRadius / 276; // the mockup's record is 276 across the radius
    bool roomForBoth = artworkRadius <= 165 * scale;
    lines[0].radius = roomForBoth ? 214 * scale : artworkRadius + 9;
    lines[1].radius = 176 * scale;
    lines[1].size = 0.77f;             // the artist is smaller
    lines[0].colour = pack(hex(0xFFF3EA));
    lines[1].colour = pack(hex(0xC9BEB8));
    lines[0].used = lines[0].radius + ABOVE <= recordRadius;
    lines[1].used = roomForBoth;

    for (Line &line : lines) {
      if (!line.used) continue;
      line.words.setPsram(true);
      line.words.setColorDepth(lgfx::color_depth_t::grayscale_8bit);
      if (!line.words.createSprite(LONGEST, HEIGHT)) return false;
      line.words.setFont(font);
      line.words.setTextColor(TFT_WHITE, TFT_BLACK);
      line.words.setTextDatum(baseline_left);
      line.words.setTextWrap(false);
    }
    return findDots();
  }

  // Starts showing a song. Names that are too long slide along.
  void show(const String &name, const String &artist) {
    const String *texts[] = {&name, &artist};
    float overflow = 0;
    bool anything = false;
    for (int i = 0; i < 2; i++) {
      Line &line = lines[i];
      line.width = 0;
      if (!line.used) continue;
      String text = canBeDrawn(*texts[i]);
      line.words.fillScreen(TFT_BLACK);
      if (text.isEmpty()) continue;
      line.words.drawString(text.c_str(), EDGE, BASELINE);
      line.width = min((int)line.words.textWidth(text.c_str()), LONGEST - EDGE * 2);
      line.overflow = max(0.0f, line.width - room(line));
      overflow = max(overflow, line.overflow);
      anything = true;
    }
    if (!anything) return hide();
    age = 0;
    lasts = seconds + overflow / SLIDE_SPEED;
    fresh = true;
  }

  // Fades away early.
  void hide() {
    lasts = min(lasts, age + 0.3f);
  }

  // Forgets what's been drawn, because the vinyl has been put back without it.
  void rubbedOut() {
    drawnStrength = 0;
  }

  // Moves on by one frame. Returns true if it needs drawing again.
  bool update(float secondsPassed) {
    age = min(age + secondsPassed, lasts);
    float fade = limit(min(age / FADE_IN, (lasts - age) / FADE_OUT), 0, 1);
    int strength = lroundf(fade * 256);
    bool sliding = false;
    for (Line &line : lines) {
      float along = limit((age - SLIDE_WAIT) / max(0.1f, lasts - SLIDE_WAIT * 2), 0, 1);
      int start = lroundf((line.overflow > 0 ? -room(line) / 2 - along * line.overflow : -line.width / 2) * 16);
      if (line.width > 0 && start != line.start) sliding = true;
      line.start = start;
    }
    bool needed = strength != drawnStrength || (strength > 0 && (sliding || fresh));
    this->strength = drawnStrength = strength;
    fresh = false;
    return needed;
  }

  // Draws it over the vinyl, from "plain" into "scene", and copies that to the screen.
  // Without any strength, this puts the vinyl back.
  void draw(const uint16_t *plain, uint16_t *scene, int width, int left, int top) {
    for (int i = 0; i < runCount; i++) {
      const Run &run = runs[i];
      const Line &line = lines[run.line];
      const uint16_t *under = plain + run.y * width + run.x;
      uint16_t *out = scene + run.y * width + run.x;
      const Dot *dot = dots + run.firstDot;
      for (int j = 0; j < run.count; j++) {
        uint32_t amount = coverAt(line, dot[j].along, dot[j].down);
        out[j] = amount ? swapHalves(blend(swapHalves(under[j]), line.colour, amount)) : under[j];
      }
      M5.Display.pushImage(left + run.x, top + run.y, run.count, 1, (const lgfx::swap565_t *)out);
    }
  }

  // The colour at one dot, measured from the middle of the record. The marks in the
  // vinyl use this, so they pass underneath the words.
  uint16_t over(uint16_t colour, float dx, float dy) const {
    if (strength <= 0 || dy >= 0) return colour;
    float distance = sqrtf(dx * dx + dy * dy);
    for (const Line &line : lines) {
      float up = distance - line.radius;
      if (!line.used || up >= ABOVE * line.size || up <= -BELOW * line.size) continue;
      float around = atan2f(dx, -dy);
      if (fabsf(around) >= REACH) continue;
      uint32_t amount = coverAt(line, alongAt(line, around), downAt(line, up));
      if (amount) return blend(colour, line.colour, amount);
    }
    return colour;
  }

  // The part of the screen it can cover, measured from the record's corner.
  int boxLeft = 0, boxTop = 0, boxWidth = 0, boxHeight = 0;
  float seconds = 6;

private:
  static constexpr int LONGEST = 1600, HEIGHT = 44; // the flat words, in dots
  static constexpr int BASELINE = 33, EDGE = 4;
  static constexpr float ABOVE = 31, BELOW = 9;     // how far letters reach from the baseline
  static constexpr float REACH = 1.1f;              // how far round it goes each way, in radians
  static constexpr float SLIDE_WAIT = 1.6f, SLIDE_SPEED = 76; // seconds, and dots a second

  struct Line {
    M5Canvas words;
    bool used = false;
    float radius = 0, size = 1;
    uint16_t colour = 0;
    float width = 0, overflow = 0;
    int start = 0;                     // where the words begin, in 16ths of a dot
  };
  struct Dot {
    int16_t along, down;               // where to look in the flat words, in 16ths
  };
  struct Run {                         // dots next to each other in one row
    int16_t x, y, count, line;
    int32_t firstDot;
  };

  Line lines[2];
  const lgfx::IFont *font = nullptr;
  Dot *dots = nullptr;
  Run *runs = nullptr;
  int runCount = 0;
  float middle = 0;
  float age = 0, lasts = 0;
  int strength = 0, drawnStrength = 0; // from 0 to 256
  bool fresh = false;

  static float room(const Line &line) { return 2 * REACH * line.radius / line.size; }
  static int alongAt(const Line &line, float around) { return lroundf(around * line.radius / line.size * 16); }
  static int downAt(const Line &line, float up) { return lroundf((BASELINE - 0.5f - up / line.size) * 16); }

  static uint16_t blend(uint16_t a, uint16_t b, uint32_t amount) {
    uint32_t mixed = mixSpread(spread(a), spread(b), amount);
    return (uint16_t)(mixed | mixed >> 16);
  }

  // How much of the letter colour a dot gets, from 0 to 32.
  uint32_t coverAt(const Line &line, int along, int down) const {
    int x = along - line.start + EDGE * 16 - 8;
    if (strength <= 0 || line.width <= 0 || x < 0 || x >= (line.width + EDGE * 2 - 1) * 16) return 0;
    if (down < 0 || down >= (HEIGHT - 1) * 16) return 0;
    const uint8_t *at = (const uint8_t *)line.words.getBuffer() + (down >> 4) * LONGEST + (x >> 4);
    int right = x & 15, below = down & 15;
    uint32_t cover = (at[0] * (16 - right) + at[1] * right) * (16 - below) +
                     (at[LONGEST] * (16 - right) + at[LONGEST + 1] * right) * below; // up to 255 * 256
    if (!cover) return 0;
    uint32_t faded = strength;
    if (line.overflow > 0) {           // long names fade out at each end
      int fromEnd = (int)(room(line) * 8) - abs(along);
      faded = faded * constrain(fromEnd, 0, 256) >> 8;
    }
    return (cover >> 8) * faded * 33 >> 16;
  }

  // Lists every dot the words could cover, and which part of them it shows.
  bool findDots() {
    int dotCount = 0;
    float left = middle, right = middle, top = middle, bottom = 0;
    for (int pass = 0; pass < 2; pass++) { // count them, then fill them in
      dotCount = runCount = 0;
      for (int i = 0; i < 2; i++) {
        const Line &line = lines[i];
        if (!line.used) continue;
        for (int y = 0; y < middle; y++) {
          bool inRun = false;
          for (int x = 0; x < middle * 2; x++) {
            float dx = x + 0.5f - middle, dy = y + 0.5f - middle;
            float up = sqrtf(dx * dx + dy * dy) - line.radius;
            bool covered = up < ABOVE * line.size && up > -BELOW * line.size && fabsf(atan2f(dx, -dy)) < REACH;
            if (covered) {
              if (!inRun && pass) runs[runCount] = {(int16_t)x, (int16_t)y, 0, (int16_t)i, dotCount};
              if (!inRun) runCount++;
              if (pass) {
                runs[runCount - 1].count++;
                dots[dotCount] = {(int16_t)alongAt(line, atan2f(dx, -dy)), (int16_t)downAt(line, up)};
              }
              dotCount++;
              left = min(left, (float)x);
              right = max(right, (float)x);
              top = min(top, (float)y);
              bottom = max(bottom, (float)y);
            }
            inRun = covered;
          }
        }
      }
      if (!dotCount) return true;
      if (!pass) {
        dots = (Dot *)heap_caps_malloc(dotCount * sizeof(Dot), MALLOC_CAP_SPIRAM);
        runs = (Run *)heap_caps_malloc(runCount * sizeof(Run), MALLOC_CAP_SPIRAM);
        if (!dots || !runs) return false;
      }
    }
    boxLeft = left;
    boxTop = top;
    boxWidth = right - left + 1;
    boxHeight = bottom - top + 1;
    return true;
  }

  // Leaves out any letters the font doesn't have, such as Japanese ones.
  String canBeDrawn(const String &text) const {
    String kept;
    const char *bytes = text.c_str();
    for (size_t i = 0; i < text.length();) {
      uint8_t first = bytes[i];
      size_t size = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
      if (i + size > text.length()) break;
      uint32_t letter = size == 1 ? first : first & (0x7F >> size);
      for (size_t j = 1; j < size; j++) letter = letter << 6 | (bytes[i + j] & 0x3F);
      lgfx::FontMetrics metrics;
      if (letter == ' ' || (letter < 0x10000 && font->updateFontMetric(&metrics, letter))) {
        for (size_t j = 0; j < size; j++) kept += bytes[i + j];
      }
      i += size;
    }
    kept.trim();
    return kept;
  }
};

#pragma GCC pop_options
