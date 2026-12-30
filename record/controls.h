// Works out what your fingers are doing: a tap, a press, a hold or a slide round
// the edge. It doesn't decide what those do. That's in record.ino.

#pragma once
#include <math.h>
#include <stdint.h>

struct Fingers {
  bool left, right;                    // is each side button down?
  bool touching;                       // is the screen being touched?
  float x, y;                          // where, measured from the middle of the screen
};

class Controls {
public:
  // What has just happened. These last for one frame.
  bool tapped = false;
  bool screenHeld = false;             // held for a while without moving
  bool leftPressed = false;            // a short press, noticed on letting go
  bool rightPressed = false;
  bool heldLetGo = false;              // a held side button was let go
  float slid = 0;                      // how far round the edge, where 1 is a full circle
  bool slideEnded = false;

  // What's still happening.
  int held = 0;                        // -1 for left, 1 for right, 0 for neither

  void update(const Fingers &now, uint32_t time, bool canHold, bool canSlide) {
    tapped = screenHeld = leftPressed = rightPressed = heldLetGo = slideEnded = false;
    slid = 0;
    updateButtons(now, time, canHold);
    updateTouch(now, time, canSlide);
  }

  bool anything() const {
    return tapped || screenHeld || leftPressed || rightPressed || heldLetGo || slid != 0 || held;
  }

  bool leftIsDown() const { return down < 0; }

  // Forgets a side button that's down, until it's pressed again.
  void ignoreButton() {
    held = 0;
    ignoring = down != 0;
  }

private:
  static constexpr uint32_t HOLD_MS = 500;       // a longer press than this is a hold
  static constexpr uint32_t LONGEST_TAP_MS = 600; // and the shortest hold of the screen
  static constexpr float STILL = 14;             // a tap can wobble this many dots
  static constexpr float EDGE = 140;             // slides start at least this far out

  int down = 0;                        // the side button that's down, as for held
  uint32_t downAt = 0;
  bool ignoring = false;

  bool wasTouching = false, moved = false, heldLong = false, onEdge = false, sliding = false;
  uint32_t touchedAt = 0;
  float startX = 0, startY = 0, lastTurn = 0;

  void updateButtons(const Fingers &now, uint32_t time, bool canHold) {
    if (!down) {
      down = now.right ? 1 : now.left ? -1 : 0;
      downAt = time;
      ignoring = false;
      return;
    }
    bool stillDown = down > 0 ? now.right : now.left;
    if (stillDown) {
      if (!held && !ignoring && canHold && time - downAt >= HOLD_MS) held = down;
      return;
    }
    if (held) heldLetGo = true;
    else if (!ignoring && down > 0) rightPressed = true;
    else if (!ignoring) leftPressed = true;
    held = down = 0;
  }

  void updateTouch(const Fingers &now, uint32_t time, bool canSlide) {
    if (now.touching) {
      float turn = atan2f(now.y, now.x);
      if (!wasTouching) {
        startX = now.x;
        startY = now.y;
        touchedAt = time;
        moved = heldLong = sliding = false;
        onEdge = canSlide && hypotf(now.x, now.y) >= EDGE;
      } else if (!moved && hypotf(now.x - startX, now.y - startY) > STILL) {
        moved = true;
        sliding = onEdge && !heldLong;
      } else if (sliding) {
        slid = remainderf(turn - lastTurn, 2 * (float)M_PI) / (2 * (float)M_PI);
      } else if (!moved && !heldLong && time - touchedAt >= LONGEST_TAP_MS) {
        screenHeld = heldLong = true;
      }
      lastTurn = turn;
    } else if (wasTouching) {
      if (sliding) slideEnded = true;
      else if (!moved && !heldLong) tapped = true;
      sliding = false;
    }
    wasTouching = now.touching;
  }
};
