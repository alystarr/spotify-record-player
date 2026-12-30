// For the M5Stack StopWatch: a record that spins while your Spotify plays,
// with the real album artwork as its label.
//
// Tap:                     pause, or carry on playing
// Blue button (right):     skip, or play if nothing is
// Yellow button (left):    back to the start, or twice for the previous song
// Hold a side button:      rewind or fast-forward
// Slide round the edge:    volume
// Hold the screen:         show the song's title and artist
//
// Before the first upload, run this in the main project folder on your computer:
//   node record/set-up.mjs
// It saves your Wi-Fi and Spotify sign-in in secrets.h, which stays off GitHub.

#include <M5Unified.h>
#include "controls.h"
#include "font.h"
#include "record_drawing.h"

// ---------------------------------------------------------------------------
// Settings: change these, then upload again
// ---------------------------------------------------------------------------

// Optional: a speaker to start your last music on when there's nothing paused to
// carry on with, such as an Echo Dot. Spell it as it is in Spotify. Leave it as ""
// to do without.
const char *const SPEAKER_NAME = "";

// How wide the artwork is, as a percentage of the record. From 20 to 90.
const int ARTWORK_SIZE = 50;

// How bright the marks in the vinyl are, as a percentage. They turn with the artwork,
// so the whole record looks like it's spinning. 0 turns them off.
const int VINYL_MARKS = 10;

// How long the song's title and artist stay, in seconds. Long names get extra time.
const float TITLE_SECONDS = 6;

// Show the title on each new song too? If false, only holding the screen shows it.
const bool TITLE_ON_NEW_SONG = true;

// How fast the record turns. A real LP is 33.3 turns a minute.
const float TURNS_PER_MINUTE = 33.3;

// How quickly it gets up to speed. Smaller is lazier.
const float SPIN_UP_RATE = 2.5;

// Roughly how long it takes to wind down. It always stops with the artwork
// upright, so it can take a second or so more or less than this.
const float WIND_DOWN_SECONDS = 2.3;

// How long the artwork takes to flip over when the song changes, in seconds.
const float FLIP_SECONDS = 0.6;

// How long a paused record stays before the screen goes dark, in seconds.
const int DARK_AFTER_SECONDS = 20;

// How often to ask Spotify what's playing, in seconds. Spotify limits how much
// you can ask in a day, but doesn't say what the limit is. So this asks less often
// once nothing has played for 10 minutes.
const int CHECK_EVERY_SECONDS = 2;
const int QUIET_CHECK_EVERY_SECONDS = 5;

// The left button goes back to the start of the song, unless it's within this
// many seconds of the start. Then it goes to the previous song.
const float PREVIOUS_WITHIN_SECONDS = 2;

// Press it twice, no further apart than this, to go straight to the previous song.
// A single press waits this long too, in case there's a second.
const float DOUBLE_PRESS_SECONDS = 0.4;

// Holding a side button moves this many seconds, twice a second.
const int SEEK_STEP_SECONDS = 10;

// How much sliding once round the edge changes the volume, as a percentage.
const int VOLUME_PER_CIRCLE = 100;

// Screen brightness, from 1 to 255.
const int BRIGHTNESS = 160;

// How long words like "Connecting to Wi-Fi" stay on the screen, in seconds.
const int WORDS_SECONDS = 60;

// The middle of the screen. Nudge by 1 if the record looks off-centre.
const int CENTRE_X = 233;
const int CENTRE_Y = 233;

// ---------------------------------------------------------------------------
// The rest shouldn't need changing
// ---------------------------------------------------------------------------

#include "marks.h"
#include "spotify.h"
#include "title.h"

const int SCREEN_SIZE = 466;
const float RECORD_RADIUS = SCREEN_SIZE / 2.0f;
const int RECORD_LEFT = CENTRE_X - SCREEN_SIZE / 2;
const int RECORD_TOP = CENTRE_Y - SCREEN_SIZE / 2;

// The screen sends a pulse on this pin each time it finishes showing a picture.
// Sending ours just after the pulse avoids a visible tear across the artwork.
const int SCREEN_PULSE_PIN = 38;
const uint32_t PULSE_TIMEOUT_US = 40000;

enum class Showing { nothing, words, record };
Showing showing = Showing::nothing;

// The record without its artwork is kept in three layers, so little needs working out.
uint16_t *vinyl = nullptr;             // the still part, drawn once
uint16_t *marked = nullptr;            // the same, with the marks where they are now
M5Canvas scene;                        // the same again, with the title and volume on top
Groove grooves[MARK_COUNT];

uint16_t *artwork = nullptr;           // the flat, unturned artwork on the record now
int artworkRadius = 0;                 // in dots
uint16_t row[SCREEN_SIZE];             // one row of dots, reused all the time

Title title;

const int RING_OUTER = 228, RING_INNER = 214; // the volume, measured from the middle

float angle = 0;                       // in radians
float speed = 0;                       // in radians per second
bool windingDown = false;
float windFor = 0, windTakes = 0;      // seconds into the wind-down, and its length
float windSpeed = 0, windTurn = 0;     // speed at its start, and how far it turns
float light = 0;                       // 0 is a dark screen, 1 is fully lit
int brightnessNow = -1;
float stoppedFor = DARK_AFTER_SECONDS; // starts dark until something plays
float flip = -1;                       // 0 to 1 while the artwork flips over, or -1
uint32_t lastFrameAt = 0;

Controls controls;
int songSeen = 0;                      // to notice when the song changes
int nudge = 0;                         // a flick forwards (1) or backwards (-1) on a press
float nudgeFor = 0;                    // in seconds
int nudgeOnFlip = 0;                   // the same, saved for when the new artwork is ready
float nudgeOnFlipFor = 0;              // how much longer to save it
float secondPressFor = 0;              // how much longer to wait for one, on the left button
float ignorePressFor = 0;              // the same, when the first has already gone back
int seeking = 0;                       // 1 for fast-forward, -1 for rewind
float seekingFor = 0;
float atStartFor = 0;                  // how long a rewind has waited at the start
int seekFrom = 0;                      // in milliseconds
int seekBy = 0;                        // in milliseconds
String middleText = "";                // such as "+30s"
float middleTextFor = 0;
float volume = 0;
float volumeFor = 0;                   // how much longer to show the volume
int volumeAsked = -1;
uint32_t volumeAskedAt = 0;
int ringDrawn = -1;                    // the volume on the screen, or -1 for none

lgfx::PointerWrapper wordsFontFile, numbersFontFile;
lgfx::VLWfont wordsFont, numbersFont;

const char *lastWords = nullptr;
const char *wordsOnScreen = nullptr;
uint32_t wordsSince = 0;
bool wordsDismissed = false;

volatile uint32_t screenPulses = 0;
int missedPulses = 0;

void IRAM_ATTR onScreenPulse() {
  screenPulses = screenPulses + 1;
}

// Waits until the screen has finished showing the last picture. If the pulses
// never arrive, it gives up waiting and carries on without them.
void waitForScreen() {
  if (missedPulses >= 5) return;
  uint32_t seen = screenPulses;
  uint32_t startedAt = micros();
  while (screenPulses == seen) {
    if (micros() - startedAt > PULSE_TIMEOUT_US) {
      missedPulses++;
      return;
    }
    delayMicroseconds(20);
  }
  missedPulses = 0;
}

uint32_t mint() {
  return M5.Display.color888(159, 225, 203);
}

void setLight(float amount) {
  light = amount;
  int brightness = lroundf(BRIGHTNESS * light);
  if (brightness == brightnessNow) return;
  brightnessNow = brightness;
  M5.Display.setBrightness(brightness);
}

void showWholeScreen() {
  M5.Display.display(0, 0, M5.Display.width(), M5.Display.height());
}

// ---------- The record ----------

// Draws the vinyl once and keeps it, because its sums are slow.
void makeVinyl() {
  for (int y = 0; y < SCREEN_SIZE; y++) {
    for (int x = 0; x < SCREEN_SIZE; x++) {
      vinyl[y * SCREEN_SIZE + x] = forScreen(vinylDot(x + 0.5f - RECORD_RADIUS, y + 0.5f - RECORD_RADIUS,
                                                      RECORD_RADIUS, artworkRadius));
    }
  }
}

// Draws the artwork at its current angle. A squash of 1 is face on, and near 0
// is almost edge on, which is how it flips over like a coin.
void drawArtwork(float squash) {
  int reach = artworkRadius + 1;
  for (int y = -reach; y < reach; y++) {
    int half = halfWidthOfRow(y, reach);
    if (half <= 0) continue;
    int squashedHalf = half * squash;
    if (squashedHalf < half) {         // the vinyl shows on either side
      const uint16_t *still = vinyl + (y + SCREEN_SIZE / 2) * SCREEN_SIZE + SCREEN_SIZE / 2 - half;
      memcpy(row, still, half * 2 * sizeof(uint16_t));
    }
    if (squashedHalf > 0) {
      turnedRow(artwork, artworkRadius, angle, y, squashedHalf, squash, row + half - squashedHalf);
    }
    M5.Display.pushImage(CENTRE_X - half, CENTRE_Y + y, half * 2, 1, (const lgfx::swap565_t *)row);
  }
}

void showArtwork() {
  int reach = artworkRadius + 1;
  M5.Display.display(CENTRE_X - reach, CENTRE_Y - reach, reach * 2, reach * 2);
}

uint16_t *sceneDots() {
  return (uint16_t *)scene.getBuffer();
}

void pushScene() {
  M5.Display.pushImage(RECORD_LEFT, RECORD_TOP, SCREEN_SIZE, SCREEN_SIZE, (const lgfx::swap565_t *)sceneDots());
}

// Copies the changed part of the scene and sends it to the screen.
void showBox(const Box &box) {
  if (box.right < 0) return;
  // The box's corners could reach over the artwork, which isn't in the scene.
  auto nearest = [](int low, int high) { return max(0, max(low - SCREEN_SIZE / 2, SCREEN_SIZE / 2 - 1 - high)); };
  float distance = hypotf(nearest(box.left, box.right), nearest(box.top, box.bottom));
  int width = box.right - box.left + 1;
  if (distance > artworkRadius + 3) {
    M5.Display.setClipRect(RECORD_LEFT + box.left, RECORD_TOP + box.top, width, box.bottom - box.top + 1);
    pushScene();
    M5.Display.clearClipRect();
  } else {
    for (int y = box.top; y <= box.bottom; y++) {
      int half = halfWidthOfRow(y - SCREEN_SIZE / 2, artworkRadius + 1);
      int hiddenFrom = SCREEN_SIZE / 2 - half, hiddenTo = SCREEN_SIZE / 2 + half; // the artwork
      int leftEnd = half ? min(box.right + 1, hiddenFrom) : box.right + 1;
      int rightStart = max(box.left, hiddenTo);
      const uint16_t *line = sceneDots() + y * SCREEN_SIZE;
      if (leftEnd > box.left) {
        M5.Display.pushImage(RECORD_LEFT + box.left, RECORD_TOP + y, leftEnd - box.left, 1,
                             (const lgfx::swap565_t *)(line + box.left));
      }
      if (half && rightStart <= box.right) {
        M5.Display.pushImage(RECORD_LEFT + rightStart, RECORD_TOP + y, box.right + 1 - rightStart, 1,
                             (const lgfx::swap565_t *)(line + rightStart));
      }
    }
  }
  M5.Display.display(RECORD_LEFT + box.left, RECORD_TOP + box.top, width, box.bottom - box.top + 1);
}

// Moves the marks round. Only the small parts of the screen near their ends are
// sent, because sending the whole screen every time would take much longer.
void turnMarks(bool ringShowing) {
  if (VINYL_MARKS <= 0) return;
  uint16_t *dots = sceneDots();
  for (Groove &groove : grooves) {
    if (ringShowing && groove.radius + 2 > RING_INNER) continue; // the volume covers it
    if (!groove.hasMoved(angle)) continue;
    groove.moveTo(angle, [&](float from, float to) {
      Box box;
      groove.eachDot(from, to, [&](int x, int y, float strength) {
        int at = y * SCREEN_SIZE + x;
        uint16_t colour = swapHalves(vinyl[at]);
        uint32_t amount = strength * VINYL_MARKS * 0.32f + 0.5f;
        if (amount) {
          uint32_t mixed = mixSpread(spread(colour), spread(0xFFFF), amount);
          colour = mixed | mixed >> 16;
        }
        uint16_t now = swapHalves(colour);
        if (now == marked[at]) return;
        marked[at] = now;
        dots[at] = swapHalves(title.over(colour, x + 0.5f - RECORD_RADIUS, y + 0.5f - RECORD_RADIUS));
        box.add(x, y);
      });
      showBox(box);
    });
  }
}

void showTitle() {
  String name, artist;
  currentTitle(name, artist);
  title.show(name, artist);
}

void showWholeRecord() {
  M5.Display.fillScreen(TFT_BLACK);
  pushScene();
  drawArtwork(1);
  showWholeScreen();
}

// Draws the volume round the edge.
void drawRing(int percent) {
  float end = 270 + 3.6f * percent;
  auto drawOn = [&](LovyanGFX &picture, int x, int y) {
    picture.fillArc(x, y, RING_INNER, RING_OUTER, 0, 360, picture.color888(58, 58, 58));
    if (percent > 0) picture.fillArc(x, y, RING_INNER, RING_OUTER, 270, end, mint());
  };
  drawOn(M5.Display, CENTRE_X, CENTRE_Y);
  drawOn(scene, SCREEN_SIZE / 2, SCREEN_SIZE / 2);
}

// Rubs out the volume ring, and the title with it, by putting the vinyl back.
void rubOutRing() {
  memcpy(sceneDots(), marked, SCREEN_SIZE * SCREEN_SIZE * sizeof(uint16_t));
  title.rubbedOut();
  pushScene();
}

void drawMiddleText(const String &text) {
  M5.Display.fillCircle(CENTRE_X, CENTRE_Y, min(56, artworkRadius), TFT_BLACK);
  M5.Display.setTextColor(mint());
  M5.Display.setTextDatum(middle_center);
  M5.Display.setFont(&numbersFont);
  M5.Display.drawString(text, CENTRE_X, CENTRE_Y);
}

// Swaps in the new artwork that spotify.h left ready for us.
void takeNewArtwork() {
  memcpy(artwork, newArtwork, artworkBytes(artworkRadius));
  newArtworkReady = false;             // tells spotify.h it can use that space again
}

// ---------- Words ----------

void showWords(const char *words) {
  wordsOnScreen = words;
  showing = Showing::words;
  flip = -1;
  ringDrawn = -1;
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextColor(mint());
  M5.Display.setFont(&wordsFont);
  M5.Display.setTextDatum(middle_center);

  // A "\n" starts a new line, and the lines are centred together.
  int lines = 1;
  for (const char *c = words; *c; c++) lines += *c == '\n';
  int y = CENTRE_Y - (lines - 1) * 19;
  String line = "";
  for (const char *c = words;; c++) {
    if (*c && *c != '\n') {
      line += *c;
      continue;
    }
    M5.Display.drawString(line, CENTRE_X, y);
    y += 38;
    line = "";
    if (!*c) break;
  }
  showWholeScreen();
}

// The words to show now, or nullptr. Words give way to a dark screen after a
// while, to look after it.
const char *currentWords() {
  const char *words = spotifyWords;
  if (words != lastWords) {
    lastWords = words;
    wordsSince = millis();
    wordsDismissed = false;
  }
  if (wordsDismissed) return nullptr;
  if (words && millis() - wordsSince > WORDS_SECONDS * 1000UL) return nullptr;
  return words;
}

// ---------- Controls ----------

void showInMiddle(const String &text) {
  middleText = text;
  middleTextFor = 0.9;
}

void flick(int direction) {
  nudge = direction;
  nudgeFor = 0.45;
}

// Skipping flicks the record round as the artwork flips. If the artwork isn't ready
// yet, the record carries on as normal until it is.
void flickOnFlip(int direction) {
  nudgeOnFlip = direction;
  nudgeOnFlipFor = 10;                 // after this, a flip is probably for something else
}

// Carries on from whichever device was paused. If there isn't one, spotify.h
// starts your last music on the speaker, which can take a while.
void play(const Player &player) {
  if (player.hasDevice) askToPlay(true);
  else askSpotify(Ask::play);
}

void skip() {
  askSpotify(Ask::next);
  setPosition(0);
  flickOnFlip(1);
}

void previousSong() {
  askSpotify(Ask::previous);
  setPosition(0);
  flickOnFlip(-1);
}

void backToStart() {
  askSpotify(Ask::seek, 0);
  setPosition(0);
  showInMiddle("Start");
  flick(-1);
}

// One press goes back to the start of the song, and two go to the previous one.
// It waits a moment after the first, in case there's a second.
void useLeftButton(const Player &player, float seconds) {
  bool waiting = secondPressFor > 0;
  if (!controls.leftIsDown() && !controls.leftPressed) ignorePressFor = max(0.0f, ignorePressFor - seconds);
  if (controls.leftPressed && ignorePressFor > 0) {
    ignorePressFor = 0;                // a double press near the start is still only one song back
  } else if (controls.leftPressed) {
    secondPressFor = 0;
    if (waiting) {
      previousSong();
    } else if (positionNow(player) <= PREVIOUS_WITHIN_SECONDS * 1000) {
      previousSong();
      ignorePressFor = DOUBLE_PRESS_SECONDS;
    } else {
      secondPressFor = DOUBLE_PRESS_SECONDS;
    }
  } else if (waiting && (controls.rightPressed || controls.held)) {
    secondPressFor = 0;                // you've moved on to something else
  } else if (waiting && !controls.leftIsDown()) {
    secondPressFor -= seconds;
    if (secondPressFor <= 0 || controls.tapped) {
      secondPressFor = 0;
      backToStart();
    }
  }
}

void stopSeeking() {
  seeking = 0;
  controls.ignoreButton();
}

// Runs while a side button is held, and once more when it's let go.
void seek(const Player &player, float seconds) {
  if (controls.heldLetGo && seeking) {
    int position = seekFrom + seekBy;
    askSpotify(Ask::seek, position);
    setPosition(position);
    seeking = 0;
    return;
  }
  if (!controls.held) return;
  if (!seeking) {
    seeking = controls.held;
    seekFrom = positionNow(player);
    seekingFor = atStartFor = 0;
  }

  seekingFor += seconds;
  seekBy = seeking * SEEK_STEP_SECONDS * 1000 * (1 + (int)(seekingFor * 2));
  bool atStart = seekFrom + seekBy <= 0;
  if (atStart) seekBy = -seekFrom;
  atStartFor = atStart ? atStartFor + seconds : 0;
  showInMiddle(atStart ? String("Start") : (seekBy > 0 ? "+" : "−") + String(abs(seekBy) / 1000) + "s");

  // Run off either end and it becomes a different song, so the hold is over.
  if (player.duration && seekFrom + seekBy >= (int)player.duration) {
    skip();
    stopSeeking();
  } else if (atStartFor > 1) {
    previousSong();
    stopSeeking();
  }
}

void changeVolume(const Player &player, float seconds) {
  volumeFor = max(0.0f, volumeFor - seconds);
  if (controls.slid != 0 && player.volume >= 0) {
    if (volumeFor == 0) volume = player.volume;
    volume = constrain(volume + controls.slid * VOLUME_PER_CIRCLE, 0.0f, 100.0f);
    volumeFor = 1.6;
  }
  // Ask a few times a second while sliding, and once more at the end.
  int wanted = lroundf(volume);
  bool due = controls.slideEnded || millis() - volumeAskedAt > 400;
  if (volumeFor > 0 && due && wanted != volumeAsked) {
    askForVolume(wanted);
    volumeAsked = wanted;
    volumeAskedAt = millis();
  }
  if (volumeFor == 0) volumeAsked = -1;
}

void useControls(float seconds) {
  M5.update();
  Fingers fingers = {};
  fingers.left = M5.BtnA.isPressed();  // yellow
  fingers.right = M5.BtnB.isPressed(); // blue
  if (M5.Touch.getCount() > 0) {
    auto touch = M5.Touch.getDetail();
    fingers.touching = true;
    fingers.x = touch.x - CENTRE_X;
    fingers.y = touch.y - CENTRE_Y;
  }

  Player player = currentPlayer();
  bool recordUp = showing == Showing::record;
  if (player.song != songSeen) {       // don't seek or skip a song you didn't mean to
    songSeen = player.song;
    stopSeeking();
    secondPressFor = 0;
  }
  controls.update(fingers, millis(), recordUp && spotifyPlaying, recordUp && player.volume >= 0);

  if (!spotifyReachable && spotifyWords != WORDS_WAKING) {
    seeking = 0;                       // nothing would happen, so don't pretend
    volumeFor = secondPressFor = 0;
    return;
  }

  if (showing == Showing::words) {
    if (controls.tapped) {
      if (spotifyWords == WORDS_WAKING) askSpotify(Ask::cancel);
      else wordsDismissed = true;
    }
    if (controls.rightPressed && spotifyWords != WORDS_WAKING) play(player);
    return;
  }

  if (!recordUp) {                     // the screen is dark
    if (controls.rightPressed) play(player);
    else if ((controls.tapped || controls.screenHeld || controls.leftPressed) && player.song) {
      stoppedFor = 0;                  // have a look
      if (controls.screenHeld) showTitle();
    }
    return;
  }

  if (controls.anything()) stoppedFor = 0;
  if (controls.screenHeld && flip < 0) showTitle();
  useLeftButton(player, seconds);
  if (controls.tapped || (controls.rightPressed && !spotifyPlaying)) {
    if (spotifyPlaying) askToPlay(false);
    else play(player);
  } else if (controls.rightPressed) {
    skip();
  }
  seek(player, seconds);
  changeVolume(player, seconds);
}

// Plans a wind-down that ends upright. It carries on the way it was turning, to
// the first upright position it can reach without braking too hard.
void startWindDown() {
  float fast = fabsf(speed);
  float direction = speed < 0 ? -1 : 1;
  float toUpright = fmodf(-angle * direction, TWO_PI);
  if (toUpright < 0) toUpright += TWO_PI;
  windTakes = WIND_DOWN_SECONDS;
  if (fast < 1) {                      // hardly moving, so settle the shortest way
    if (toUpright > PI) toUpright -= TWO_PI;
  } else {
    if (toUpright < fast * WIND_DOWN_SECONDS / 5) toUpright += TWO_PI;
    // Between these two lengths it only ever slows down, and never turns back.
    windTakes = min(max(windTakes, 1.5f * toUpright / fast), 3 * toUpright / fast);
    windTakes = min(windTakes, WIND_DOWN_SECONDS * 1.5f);
  }
  windTurn = toUpright * direction;
  windSpeed = speed;
  windFor = 0;
  windingDown = true;
}

// Follows a smooth curve from the starting speed to a stop at exactly upright.
void windDown(float seconds) {
  if (speed == 0 && angle == 0) return;
  if (!windingDown) startWindDown();
  windFor += seconds;
  if (windFor >= windTakes) {
    speed = angle = 0;
    windingDown = false;
    return;
  }
  float t = windFor / windTakes, left = 1 - t;
  float turned = windSpeed * windTakes * t * left * left + windTurn * t * t * (3 - 2 * t);
  speed = windSpeed * left * (1 - 3 * t) + windTurn / windTakes * 6 * t * left;
  angle = fmodf(turned - windTurn, TWO_PI);
}

// How fast the record should be turning, in radians per second.
void updateSpeed(bool playing, float seconds) {
  const float FAST = 13;
  if (!playing && nudgeFor <= 0 && !seeking) return windDown(seconds);
  windingDown = false;
  float target = playing ? TURNS_PER_MINUTE * TWO_PI / 60.0f : 0;
  float rate = SPIN_UP_RATE;
  if (nudgeFor > 0) {
    nudgeFor -= seconds;
    target = nudge * FAST;
    rate = 14;
  } else if (seeking) {
    target = seeking * FAST;
    rate = 8;
  } else if (fabsf(speed) > fabsf(target) + 1 || speed < 0) {
    rate = 8;                          // settle quickly after a flick
  }
  speed += (target - speed) * min(1.0f, seconds * rate);
  angle = fmodf(angle + speed * seconds, TWO_PI);
}

// ---------- Start ----------

void stopWith(const char *words) {
  showWords(words);
  setLight(1);
  while (true) delay(1000);
}

// Makes room for the pictures. The one being turned goes in the chip's own
// memory if there's plenty, because that's faster. Wi-Fi needs some of it too.
bool makeRoom() {
  const size_t LEAVE_FREE = 150000;
  size_t bytes = artworkBytes(artworkRadius);
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > bytes + LEAVE_FREE) {
    artwork = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  if (!artwork) artwork = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
  newArtwork = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
  vinyl = (uint16_t *)heap_caps_malloc(SCREEN_SIZE * SCREEN_SIZE * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
  marked = (uint16_t *)heap_caps_malloc(SCREEN_SIZE * SCREEN_SIZE * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
  scene.setPsram(true);
  scene.setColorDepth(16);
  if (!scene.createSprite(SCREEN_SIZE, SCREEN_SIZE)) return false;
  for (int i = 0; i < MARK_COUNT; i++) {
    if (!grooves[i].begin(MARKS[i], SCREEN_SIZE, artworkRadius)) return false;
  }
  return artwork && newArtwork && vinyl && marked;
}

void setup() {
  auto config = M5.config();
  config.serial_baudrate = 115200;
  config.internal_imu = false;         // nothing here needs these three yet
  config.internal_mic = false;
  config.internal_spk = false;
  M5.begin(config);
  M5.Display.setAutoDisplay(false);    // only show a picture once it's finished

  artworkRadius = lroundf(RECORD_RADIUS * constrain(ARTWORK_SIZE, 20, 90) / 100.0f);
  wordsFontFile.set(FREDOKA_WORDS, sizeof(FREDOKA_WORDS));
  wordsFont.loadFont(&wordsFontFile);
  numbersFontFile.set(FREDOKA_NUMBERS, sizeof(FREDOKA_NUMBERS));
  numbersFont.loadFont(&numbersFontFile);
  if (!makeRoom()) stopWith("Not enough memory");

  showWords(spotifyWords);
  setLight(1);
  makeVinyl();
  memcpy(marked, vinyl, SCREEN_SIZE * SCREEN_SIZE * sizeof(uint16_t));
  memcpy(sceneDots(), vinyl, SCREEN_SIZE * SCREEN_SIZE * sizeof(uint16_t));
  makePlainLabel(artwork, artworkRadius);
  title.seconds = TITLE_SECONDS;
  if (!title.begin(RECORD_RADIUS, artworkRadius, &wordsFont)) stopWith("Not enough memory");

  attachInterrupt(digitalPinToInterrupt(SCREEN_PULSE_PIN), onScreenPulse, RISING);
  if (!startSpotify(artworkRadius)) stopWith("Not enough memory");
  lastFrameAt = micros();
}

// ---------- Every frame ----------

// Tells Tools > Serial Monitor how smoothly the record is turning, now and then.
uint32_t artworkTook = 0, sendingTook = 0, vinylTook = 0; // in microseconds

void reportSmoothness(float seconds) {
  static float total = 0, slowest = 0;
  static int frames = 0;
  total += seconds;
  slowest = max(slowest, seconds);
  frames++;
  if (total < 10) return;
  Serial.printf("Smoothness: %.0f pictures a second, slowest %.0f ms. Artwork %.1f ms, sending it %.1f, vinyl %.1f\n",
                frames / total, slowest * 1000, artworkTook / 1000.0f / frames, sendingTook / 1000.0f / frames,
                vinylTook / 1000.0f / frames);
  artworkTook = sendingTook = vinylTook = 0;
  total = slowest = 0;
  frames = 0;
}

void loop() {
  uint32_t now = micros();
  float seconds = min((now - lastFrameAt) / 1000000.0f, 0.1f);
  lastFrameAt = now;

  useControls(seconds);

  const char *words = currentWords();
  if (words) {
    if (showing != Showing::words || words != wordsOnScreen) showWords(words);
    setLight(1);
    if (newArtworkReady) takeNewArtwork();
    speed = angle = 0;
    windingDown = false;
    seeking = 0;
    volumeFor = middleTextFor = nudgeFor = nudgeOnFlipFor = secondPressFor = 0;
    stoppedFor = DARK_AFTER_SECONDS;
    delay(30);
    return;
  }

  // Turning by time rather than by frame keeps the speed right even if some
  // frames are slow.
  bool playing = spotifyPlaying;
  updateSpeed(playing, seconds);
  stoppedFor = playing ? 0 : min(stoppedFor + seconds, (float)DARK_AFTER_SECONDS);

  bool wantRecord = stoppedFor < DARK_AFTER_SECONDS;
  if (wantRecord && showing != Showing::record) {
    if (newArtworkReady) takeNewArtwork();
    flip = -1;
    setLight(0);
    ringDrawn = -1;
    showWholeRecord();
    if (TITLE_ON_NEW_SONG && playing) showTitle();
    showing = Showing::record;
    lastFrameAt = micros();
  }
  if (wantRecord) {
    setLight(min(1.0f, light + seconds * 2));
  } else if (showing != Showing::nothing) {
    setLight(max(0.0f, light - seconds));
    if (light == 0) {
      M5.Display.fillScreen(TFT_BLACK);
      showWholeScreen();
      showing = Showing::nothing;
    }
  }

  if (showing != Showing::record) {    // dark, so there's nothing to turn
    if (newArtworkReady) takeNewArtwork();
    nudgeOnFlipFor = 0;
    delay(30);
    return;
  }

  // When there's new artwork, flip it over and swap it while it's edge on.
  nudgeOnFlipFor = max(0.0f, nudgeOnFlipFor - seconds);
  if (newArtworkReady && flip < 0) {
    flip = 0;
    if (nudgeOnFlipFor > 0) flick(nudgeOnFlip);
    nudgeOnFlipFor = 0;
    title.hide();
  }
  float squash = 1;
  if (flip >= 0) {
    flip += seconds / FLIP_SECONDS;
    if (flip >= 0.5f && newArtworkReady) {
      takeNewArtwork();
      if (TITLE_ON_NEW_SONG) showTitle();
    }
    if (flip >= 1) flip = -1;
    else squash = max(0.02f, fabsf(cosf(flip * PI)));
  }

  // The volume ring only needs drawing when it changes.
  int ring = volumeFor > 0 ? lroundf(volume) : -1;
  bool ringChanged = ring != ringDrawn;
  if (ringChanged && ring < 0) rubOutRing();
  uint32_t startedAt = micros();
  drawArtwork(squash);
  artworkTook += micros() - startedAt;
  if (ringChanged && ring >= 0) drawRing(ring);
  ringDrawn = ring;

  middleTextFor = max(0.0f, middleTextFor - seconds);
  if (ring >= 0) drawMiddleText(String(ring) + "%");
  else if (middleTextFor > 0) drawMiddleText(middleText);

  bool titleChanged = title.update(seconds);
  waitForScreen();
  startedAt = micros();
  if (ringChanged) showWholeScreen();
  else showArtwork();
  sendingTook += micros() - startedAt;
  startedAt = micros();
  if (titleChanged) {
    title.draw(marked, sceneDots(), SCREEN_SIZE, RECORD_LEFT, RECORD_TOP);
    M5.Display.display(RECORD_LEFT + title.boxLeft, RECORD_TOP + title.boxTop, title.boxWidth, title.boxHeight);
  }
  turnMarks(ring >= 0);
  vinylTook += micros() - startedAt;
  reportSmoothness(seconds);
}
