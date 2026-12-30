// Wi-Fi and Spotify. This runs on the chip's other half (it has two), so slow
// internet never makes the record stutter. Settings are at the top of record.ino.

#pragma once
#include <HTTPClient.h>
#include <M5Unified.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>
#include <algorithm>
#include <atomic>
#include <cJSON.h>
#include <mutex>
#include <vector>
#include "record_drawing.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Your Wi-Fi and Spotify sign-in are missing. Run this first: node record/set-up.mjs"
#endif

#ifndef SPEAKER_NAME
#define SPEAKER_NAME ""                    // no speaker chosen in set-up
#endif

// ---------- What record.ino reads ----------

const char *const WORDS_CONNECTING = "Connecting\nto Wi-Fi";
const char *const WORDS_NO_WIFI = "Can't join your Wi-Fi";
const char *const WORDS_READY = "Ready!\nPlay something\non Spotify";
const char *const WORDS_NO_SPOTIFY = "Can't reach Spotify";
const char *const WORDS_SIGN_IN = "Time to sign in\nagain on your\ncomputer";
const char *const WORDS_NO_CONTROL = "Run set-up again\nto use the controls";
const char *const WORDS_WAKING = "Waking your\nspeaker";
const char *const WORDS_NO_SPEAKER = "Can't find your\nspeaker";
const char *const WORDS_NO_MUSIC = "Play something\non Spotify first";
const char *const WORDS_NO_DEVICE = "Can't carry on\nplaying there";
const char *const WORDS_NO_ANSWER = "Your speaker\ndidn't answer";

std::atomic<const char *> spotifyWords{WORDS_CONNECTING}; // or nullptr for none
std::atomic<bool> spotifyPlaying{false};
std::atomic<bool> newArtworkReady{false}; // when true, newArtwork belongs to record.ino
uint16_t *newArtwork = nullptr;

struct Player {
  int song = 0;                            // goes up by one each time the song changes
  uint32_t position = 0;                   // in milliseconds, as it was at positionAt
  uint32_t positionAt = 0;
  uint32_t duration = 0;
  int volume = -1;                         // a percentage, or -1 if it can't be changed
  bool hasDevice = false;                  // is something playing or paused somewhere?
  bool onSpeaker = false;                  // is that the speaker?
};
Player player;                             // use currentPlayer() to read it
String titleName, titleArtist;             // of the song in newArtwork; use currentTitle()
std::mutex playerLock;                     // stops both halves of the chip changing it at once

Player currentPlayer() {
  std::lock_guard<std::mutex> lock(playerLock);
  return player;
}

void currentTitle(String &name, String &artist) {
  std::lock_guard<std::mutex> lock(playerLock);
  name = titleName;
  artist = titleArtist;
}

uint32_t positionNow(const Player &p) {
  uint32_t position = p.position + (spotifyPlaying ? millis() - p.positionAt : 0);
  return p.duration ? min(position, p.duration) : position;
}

// ---------- What record.ino can ask for ----------

enum class Ask { play, pause, next, previous, seek, volume, cancel };
struct Request {
  Ask ask;
  int value;                               // milliseconds for seek, a percentage for volume
};
QueueHandle_t requests;
std::atomic<bool> spotifyReachable{false};
std::atomic<int> wantedVolume{-1};

// Spotify takes a few seconds to catch up after we ask for something. Until then,
// what it says is out of date, so we trust what was asked for instead.
const uint32_t CATCH_UP_MS = 5000;
std::atomic<int> expectedPlaying{-1};      // 1 for playing, 0 for paused, -1 for no idea
std::atomic<uint32_t> trustPlayingUntil{0}, trustPositionUntil{0}, trustVolumeUntil{0};

bool isBefore(uint32_t time) {
  return (int32_t)(time - millis()) > 0;
}

void askSpotify(Ask ask, int value = 0) {
  if (!spotifyReachable) return;           // or it might happen much later, as a surprise
  Request request = {ask, value};
  xQueueSend(requests, &request, 0);
}

void setPosition(uint32_t position) {
  std::lock_guard<std::mutex> lock(playerLock);
  player.position = position;
  player.positionAt = millis();
  trustPositionUntil = millis() + CATCH_UP_MS;
}

void askToPlay(bool play) {
  setPosition(positionNow(currentPlayer()));
  expectedPlaying = play;
  trustPlayingUntil = millis() + CATCH_UP_MS;
  spotifyPlaying = play;
  askSpotify(play ? Ask::play : Ask::pause);
}

// Sliding makes lots of volumes, and only the newest matters.
void askForVolume(int percent) {
  trustVolumeUntil = millis() + CATCH_UP_MS;
  wantedVolume = percent;
  askSpotify(Ask::volume);
}

// ---------- Only used in here ----------

const char *const TOKEN_URL = "https://accounts.spotify.com/api/token";
const char *const PLAYER_URL = "https://api.spotify.com/v1/me/player";

const int HTTP_TIMEOUT_MS = 10000;
const uint32_t TROUBLE_AFTER_MS = 30000;   // how long to keep quiet about a problem
const uint32_t WAKE_SPEAKER_MS = 60000;    // how long to keep asking a sleeping speaker
const uint32_t NOTICE_MS = 10000;          // how long to show that something didn't work
const int PICTURE_SIZE = 300;              // Spotify's middle artwork size

// Certificates that prove we're talking to the real Spotify.
extern const uint8_t certificatesStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t certificatesEnd[] asm("_binary_x509_crt_bundle_end");

Preferences saved;                         // survives being turned off
String refreshToken;                       // lasts six months, and gets us passes
String accessPass;                         // lasts about an hour
uint32_t passFetchedAt = 0;
uint32_t passLastsMs = 0;
bool signInEnded = false;

NetworkClientSecure playerLine;            // these two are kept open between checks,
HTTPClient playerRequest;                  // so each check is quick
int labelRadius = 0;
M5Canvas *picture = nullptr;
String lastSong;                           // the same, but not for adverts
String currentMusic;                       // the album or playlist it's from
String activeDevice;                       // Spotify's id for whatever is playing
String speakerId;                          // Spotify's id for the speaker
uint32_t noticeUntil = 0;
uint32_t slowDownUntil = 0;                // Spotify has asked us to wait
uint32_t lastPlayingAt = 0;

// The last few labels are kept, so they don't need fetching again.
struct Label {
  String address;
  uint16_t *pixels = nullptr;
  uint32_t usedAt = 0;
};
const int LABELS_KEPT = 8;
Label labels[LABELS_KEPT];

struct Song {
  String id;                               // Spotify's id for it, or empty if we don't know
  String name;
  String artist;
  String artwork;                          // the address of its picture
  String music;                            // the album or playlist it's from
  uint32_t duration = 0;
};
Song current;
bool confirmed = false;                    // has Spotify said it's on, or did we guess?

// Our best guesses for the buttons. Flipping to them straight away beats waiting
// for Spotify. The next one comes from Spotify's list, with its label already made.
Song nextSong;
std::vector<Song> history;                 // newest last
const size_t HISTORY_KEPT = 10;

bool lookedAhead = false;                  // have we finished looking, for this song?
int looks = 0;
int refusals = 0;                          // in a row, by Spotify, to say what's next
bool waitingForSong = false;               // skipped, but Spotify hasn't said to what
uint32_t lookAgainAt = 0;

// After you change song, Spotify can say the old one is still on. The ones you've
// just left are ignored until then.
std::vector<String> justLeft;
uint32_t ignoreLeftUntil = 0;

bool hasJustLeft(const String &id) {
  return isBefore(ignoreLeftUntil) && std::find(justLeft.begin(), justLeft.end(), id) != justLeft.end();
}

String textOf(const cJSON *parent, const char *name) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(parent, name);
  return cJSON_IsString(item) ? String(item->valuestring) : String();
}

double numberOf(const cJSON *parent, const char *name) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(parent, name);
  return cJSON_IsNumber(item) ? item->valuedouble : 0;
}

// ---------- Signing in ----------

// Spotify replaces the sign-in as it's used, so the newest is kept on the
// StopWatch. After you run set-up.mjs again, the one in secrets.h takes over.
void loadSaved() {
  saved.begin("record", false);
  if (saved.getString("original") == SPOTIFY_SIGN_IN) {
    refreshToken = saved.getString("newest");
  }
  if (refreshToken.isEmpty()) {
    refreshToken = SPOTIFY_SIGN_IN;
    saved.putString("newest", refreshToken);
    saved.putString("original", SPOTIFY_SIGN_IN);
    saved.remove("speaker");               // set-up may have named a different one
  }

  // What was playing last, so the play button has something to start.
  speakerId = saved.getString("speaker");
  currentMusic = saved.getString("music");
  lastSong = saved.getString("song");
}

// Sign-in codes can hold characters that would confuse a web address.
String forAddress(const String &text) {
  String safe;
  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];
    char code[4];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') {
      safe += c;
    } else {
      snprintf(code, sizeof(code), "%%%02X", (unsigned char)c);
      safe += code;
    }
  }
  return safe;
}

bool getNewPass() {
  playerLine.stop();                       // two secure lines at once need too much memory
  NetworkClientSecure line;
  line.setCACertBundle(certificatesStart, certificatesEnd - certificatesStart);
  HTTPClient http;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(line, TOKEN_URL)) return false;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int status = http.POST("grant_type=refresh_token&client_id=" SPOTIFY_CLIENT_ID "&refresh_token=" +
                         forAddress(refreshToken));
  String answer = status > 0 ? http.getString() : String();
  http.end();

  cJSON *json = cJSON_Parse(answer.c_str());
  if (status == 200) accessPass = textOf(json, "access_token");
  if (status == 200 && !accessPass.isEmpty()) {
    passFetchedAt = millis();
    passLastsMs = max(60.0, numberOf(json, "expires_in") - 60) * 1000;
    String replacement = textOf(json, "refresh_token");
    if (!replacement.isEmpty() && replacement != refreshToken) {
      refreshToken = replacement;
      saved.putString("newest", refreshToken);
    }
  } else {
    String reason = textOf(json, "error");
    Serial.printf("Spotify sign-in problem: %d %s\n", status, reason.c_str());
    signInEnded = reason == "invalid_grant" || reason == "invalid_client";
    accessPass = "";
  }
  cJSON_Delete(json);
  return !accessPass.isEmpty();
}

// ---------- Artwork ----------

// Picks the smallest artwork that's big enough for the label.
String chooseArtwork(const cJSON *item) {
  const cJSON *images = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(item, "album"), "images");
  if (!cJSON_IsArray(images)) images = cJSON_GetObjectItemCaseSensitive(item, "images"); // podcasts
  String best;
  double bestWidth = 0;
  const cJSON *image;
  cJSON_ArrayForEach(image, images) {
    double width = numberOf(image, "width");
    bool bigEnough = width >= labelRadius * 2, bestBigEnough = bestWidth >= labelRadius * 2;
    bool better = bigEnough ? !bestBigEnough || width < bestWidth : !bestBigEnough && width > bestWidth;
    if (best.isEmpty() || better) {
      best = textOf(image, "url");
      bestWidth = width;
    }
  }
  return best;
}

bool fetchPicture(const String &address) {
  playerLine.stop();
  NetworkClientSecure line;
  line.setCACertBundle(certificatesStart, certificatesEnd - certificatesStart);
  HTTPClient http;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(line, address)) return false;
  int status = http.GET();
  String file = status == 200 ? http.getString() : String();
  http.end();
  if (file.isEmpty()) {
    Serial.printf("Couldn't fetch the artwork: %d\n", status);
    return false;
  }

  // A scale of 0 means "fit it in the space".
  picture->fillScreen(TFT_BLACK);
  bool drawn = picture->drawJpg((const uint8_t *)file.c_str(), file.length(), 0, 0, PICTURE_SIZE, PICTURE_SIZE,
                                0, 0, 0.0f, 0.0f, middle_center);
  if (!drawn) Serial.println("Couldn't read the artwork.");
  return drawn;
}

// Finds a label we've kept, or fetches it in place of the one used longest ago.
// Returns nullptr if it can't be fetched.
Label *getLabel(const String &address) {
  if (address.isEmpty()) return nullptr;
  Label *oldest = &labels[0];
  for (Label &label : labels) {
    if (label.address == address) {
      label.usedAt = millis();
      return &label;
    }
    if (label.address.isEmpty() || (!oldest->address.isEmpty() && label.usedAt < oldest->usedAt)) oldest = &label;
  }
  for (int tries = 0; tries < 2; tries++) {
    if (!fetchPicture(address)) continue;
    makePictureLabel(oldest->pixels, labelRadius, (const uint8_t *)picture->getBuffer(), PICTURE_SIZE);
    oldest->address = address;
    oldest->usedAt = millis();
    return oldest;
  }
  return nullptr;
}

// Everyone on a song, or the name of the show for a podcast.
String artistsOf(const cJSON *item) {
  String names;
  const cJSON *artist;
  cJSON_ArrayForEach(artist, cJSON_GetObjectItemCaseSensitive(item, "artists")) {
    String name = textOf(artist, "name");
    if (!names.isEmpty() && !name.isEmpty()) names += ", ";
    names += name;
  }
  return names.isEmpty() ? textOf(cJSON_GetObjectItemCaseSensitive(item, "show"), "name") : names;
}

// Gets the label and title ready, then lets record.ino flip it over.
void prepareArtwork(const Song &song) {
  Label *label = getLabel(song.artwork);
  while (newArtworkReady) vTaskDelay(pdMS_TO_TICKS(20)); // the last one is still flipping
  if (label) memcpy(newArtwork, label->pixels, artworkBytes(labelRadius));
  else makePlainLabel(newArtwork, labelRadius);
  {
    std::lock_guard<std::mutex> lock(playerLock);
    titleName = song.name;
    titleArtist = song.artist;
  }
  newArtworkReady = true;
}

// ---------- Asking what's playing ----------

bool isTheSpeaker(const cJSON *device) {
  String type = textOf(device, "type");
  return textOf(device, "name").equalsIgnoreCase(SPEAKER_NAME) &&
         type != "Computer" && type != "Smartphone" && type != "Tablet";
}

void rememberSpeaker(const String &id) {
  if (id.isEmpty() || id == speakerId) return;
  speakerId = id;
  saved.putString("speaker", id);
}

struct Check {
  bool worked;
  uint32_t waitMs;                         // before the next one
};

uint32_t usualWait() {
  bool quiet = !spotifyPlaying && millis() - lastPlayingAt > 10 * 60 * 1000;
  return (quiet ? QUIET_CHECK_EVERY_SECONDS : CHECK_EVERY_SECONDS) * 1000;
}

bool canReplay(const Song &song) {
  return song.id.startsWith("spotify:track:") || song.id.startsWith("spotify:episode:");
}

// Moves to another song, and keeps track of which came before it.
void changeSong(const Song &song, bool isConfirmed) {
  Song left = current;
  bool goingBack = !history.empty() && history.back().id == song.id;
  current = song;
  nextSong = Song();
  if (goingBack) {
    history.pop_back();
    if (canReplay(left)) nextSong = left;  // until Spotify's list says otherwise
  } else if (confirmed && canReplay(left)) {
    history.push_back(left);
    if (history.size() > HISTORY_KEPT) history.erase(history.begin());
  }
  confirmed = isConfirmed;
  lookedAhead = false;
  looks = 0;
  lookAgainAt = millis();
  waitingForSong = false;
}

Check readPlayer(const String &answer) {
  uint32_t wait = usualWait();
  cJSON *json = cJSON_Parse(answer.c_str());
  if (!json) return {false, wait};         // the answer was cut short
  bool playing = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "is_playing"));
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, "item"); // empty while the DJ talks

  const cJSON *device = cJSON_GetObjectItemCaseSensitive(json, "device");
  activeDevice = textOf(device, "id");
  if (isTheSpeaker(device)) rememberSpeaker(activeDevice);

  // Just after a button press, Spotify may still be describing the moment before.
  if (expectedPlaying >= 0) {
    if (playing == (expectedPlaying == 1) || !isBefore(trustPlayingUntil)) expectedPlaying = -1;
    else playing = expectedPlaying == 1;
  }

  if (!playing) spotifyPlaying = false;    // wind down straight away
  Song song;
  song.id = textOf(item, "uri");
  song.name = textOf(item, "name");
  song.artist = artistsOf(item);
  song.artwork = chooseArtwork(item);
  song.music = textOf(cJSON_GetObjectItemCaseSensitive(json, "context"), "uri");
  song.duration = numberOf(item, "duration_ms");
  // Nothing is named while the DJ talks, so that gets the plain orange label.
  bool unnamed = song.id.isEmpty();
  if (unnamed && playing) song.id = "unnamed";
  bool changed = !song.id.isEmpty() && song.id != current.id && !hasJustLeft(song.id);
  bool outOfDate = !changed && song.id != current.id;
  {
    std::lock_guard<std::mutex> lock(playerLock);
    if (changed) player.song++;
    if (!outOfDate && (changed || !isBefore(trustPositionUntil))) {
      player.position = numberOf(json, "progress_ms");
      player.positionAt = millis();
    }
    if (!outOfDate) player.duration = song.duration;
    player.hasDevice = cJSON_IsObject(device);
    player.onSpeaker = isTheSpeaker(device);
    bool adjustable = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(device, "volume_percent")) &&
                      !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(device, "supports_volume"));
    if (!adjustable) player.volume = -1;
    else if (player.volume < 0 || !isBefore(trustVolumeUntil)) player.volume = numberOf(device, "volume_percent");
  }

  if (!outOfDate && canReplay(song) && song.id != lastSong) {
    lastSong = song.id;
    currentMusic = song.music;
    saved.putString("song", lastSong);
    saved.putString("music", currentMusic);
  }
  if (changed) {
    Serial.printf("Now on: %s\n", unnamed ? "no song, so perhaps the DJ is talking" : song.name.c_str());
    prepareArtwork(song);
    changeSong(song, true);
    wait = 1000;                           // fetching took a while, so look again soon
  } else if (!outOfDate && !unnamed) {
    current = song;
    confirmed = true;
  }
  if (!changed && !outOfDate && playing && !unnamed) {
    // If the song is about to end, check just after it does.
    double left = numberOf(item, "duration_ms") - numberOf(json, "progress_ms") + 500;
    if (left > 0 && left < wait) wait = max(left, 500.0);
  }
  // You may have pressed pause while the artwork was loading.
  if (playing && expectedPlaying != 0) spotifyPlaying = true;
  if (playing) lastPlayingAt = millis();
  cJSON_Delete(json);
  return {true, wait};
}

// Collects a long answer in the larger memory. A String can be limited to 64KB,
// and Spotify's list of what's next can be longer.
class LongAnswer : public Stream {
public:
  char *text = (char *)heap_caps_malloc(ROOM, MALLOC_CAP_SPIRAM);
  size_t length = 0;

  ~LongAnswer() { heap_caps_free(text); }
  size_t write(const uint8_t *bytes, size_t count) override {
    if (!text || length + count >= ROOM) return 0;
    memcpy(text + length, bytes, count);
    length += count;
    text[length] = 0;
    return count;
  }
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }

private:
  static const size_t ROOM = 1024 * 1024;
};

// Sends Spotify something and returns the status it answers with: 200 or so if it
// worked, or below 0 if it couldn't be reached.
int callSpotify(const char *method, const String &address, const char *body, String &answer,
                LongAnswer *longAnswer = nullptr) {
  answer = "";
  if (accessPass.isEmpty() || millis() - passFetchedAt > passLastsMs) {
    if (!getNewPass()) return -100;
  }
  HTTPClient &http = playerRequest;
  int status = 0;
  for (int tries = 0; tries < 2; tries++) {
    http.setReuse(true);
    http.setConnectTimeout(HTTP_TIMEOUT_MS);
    http.setTimeout(HTTP_TIMEOUT_MS);
    const char *wanted[] = {"Retry-After"};
    http.collectHeaders(wanted, 1);
    if (!http.begin(playerLine, address)) return -100;
    http.addHeader("Authorization", "Bearer " + accessPass);
    if (body) http.addHeader("Content-Type", "application/json");
    status = http.sendRequest(method, (uint8_t *)body, body ? strlen(body) : 0);
    if (status == 200 && longAnswer) {
      int got = http.writeToStream(longAnswer);
      if (got < 0) {
        playerLine.stop();
        status = got;
      }
    } else if (status > 0 && status != 204) {
      answer = http.getString();
    }
    int slowDown = http.header("Retry-After").toInt();
    http.end();
    if (status == 429) slowDownUntil = millis() + constrain(slowDown, 5, 3600) * 1000;
    if (status >= 200 && status < 300) return status;

    Serial.printf("Spotify answered: %d (free memory: %u)\n", status,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    playerLine.stop();                     // start afresh next time
    if (status == 401) accessPass = "";    // the pass ran out early
    // Try again only if it was never sent, so a skip can't happen twice.
    if (status != HTTPC_ERROR_CONNECTION_REFUSED && status != HTTPC_ERROR_SEND_HEADER_FAILED &&
        status != HTTPC_ERROR_SEND_PAYLOAD_FAILED) break;
  }
  return status;
}

Check checkSpotify() {
  String answer;
  int status = callSpotify("GET", String(PLAYER_URL) + "?additional_types=track,episode", nullptr, answer);
  if (status == 200) return readPlayer(answer);
  if (status == 204) {                     // nothing playing anywhere
    if (expectedPlaying != 1 || !isBefore(trustPlayingUntil)) spotifyPlaying = false;
    std::lock_guard<std::mutex> lock(playerLock);
    player.hasDevice = player.onSpeaker = false;
    activeDevice = "";
    return {true, usualWait()};
  }
  return {status == 429, usualWait()};
}

// ---------- Getting the next song ready ----------

// Asks what's next, and makes its label. If any of this fails, the artwork is
// fetched when the song changes instead. Tools > Serial Monitor shows how it went.
void lookAhead() {
  const int MOST_LOOKS = 5;
  uint32_t startedAt = millis();
  lookedAhead = ++looks >= MOST_LOOKS;
  lookAgainAt = startedAt + 1500;

  LongAnswer list;
  String answer;
  int status = callSpotify("GET", String(PLAYER_URL) + "/queue", nullptr, answer, &list);
  if (status != 200) {
    if (status == 403) refusals++;
    Serial.printf("What's next: Spotify answered %d %s\n", status, answer.substring(0, 200).c_str());
    return;
  }
  refusals = 0;

  cJSON *json = list.length ? cJSON_Parse(list.text) : nullptr;
  const cJSON *now = cJSON_GetObjectItemCaseSensitive(json, "currently_playing");
  const cJSON *item = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(json, "queue"), 0);
  Song next;
  next.id = textOf(item, "uri");
  next.name = textOf(item, "name");
  next.artist = artistsOf(item);
  next.artwork = chooseArtwork(item);
  next.duration = numberOf(item, "duration_ms");
  next.music = current.music;
  // Just after a change, Spotify's list may still be from the song before. The same
  // song can have two ids, so the name will do instead.
  bool rightSong = textOf(now, "uri") == current.id ||
                   (!current.name.isEmpty() && textOf(now, "name") == current.name);
  bool readable = json;
  cJSON_Delete(json);

  if (!readable || next.id.isEmpty() || next.id == current.id || !rightSong) {
    Serial.printf("What's next: %s (%u bytes, look %d)\n",
                  !readable ? "couldn't read the list" : next.id.isEmpty() ? "the list is empty" :
                  !rightSong ? "the list is for another song" : "the same song again", (unsigned)list.length, looks);
    return;
  }
  if (uxQueueMessagesWaiting(requests)) {  // you've pressed something, so do that first
    lookedAhead = false;
    looks--;
    return;
  }
  if (!getLabel(next.artwork)) {
    Serial.println("What's next: couldn't get the artwork");
    return;
  }
  nextSong = next;
  lookedAhead = true;
  Serial.printf("What's next: %s, ready in %u ms (%u bytes)\n", next.name.c_str(), (unsigned)(millis() - startedAt),
                (unsigned)list.length);
}

// Flips to another song without waiting for Spotify. If it turns out to be a
// different one, the next check puts it right.
void flipTo(Song song, const char *which) {
  if (!isBefore(ignoreLeftUntil)) justLeft.clear();
  justLeft.push_back(current.id);
  justLeft.erase(std::remove(justLeft.begin(), justLeft.end(), song.id), justLeft.end());
  ignoreLeftUntil = millis() + CATCH_UP_MS;
  Serial.printf("Flipping to the %s song: %s\n", which, song.name.c_str());
  changeSong(song, false);
  {
    std::lock_guard<std::mutex> lock(playerLock);
    player.song++;
    player.duration = song.duration;
  }
  prepareArtwork(song);
}

void showNextSong() {
  if (!nextSong.id.isEmpty()) return flipTo(nextSong, "next");
  Serial.println("Skipped, but the next artwork wasn't ready.");
  waitingForSong = true;
}

// Going back only works within the same album or playlist, so only guess then.
void showPreviousSong() {
  if (!history.empty() && history.back().music == current.music) return flipTo(history.back(), "previous");
  Serial.println("Went back, but the previous song isn't one we've seen.");
  waitingForSong = true;
}

// ---------- Doing what you ask ----------

void showNotice(const char *words) {
  spotifyWords = words;
  noticeUntil = millis() + NOTICE_MS;
}

// Every request names the device it's for, so nothing else starts playing. A few
// devices have no id. Then it goes to whichever Spotify says is in use.
int tellDevice(const char *method, const char *action, const String &device, const char *body = "{}") {
  String answer;
  String address = String(PLAYER_URL) + "/" + action;
  if (!device.isEmpty()) address += (address.indexOf('?') < 0 ? "?device_id=" : "&device_id=") + forAddress(device);
  int status = callSpotify(method, address, body, answer);
  if ((status == 401 || status == 403) && answer.indexOf("scope") >= 0) showNotice(WORDS_NO_CONTROL);
  return status;
}

bool worked(int status) {
  return status >= 200 && status < 300;
}

// Looks up the speaker by name, in case its id has changed. If Spotify doesn't
// list it just now, the id from last time usually still works.
void findSpeaker() {
  String answer;
  if (callSpotify("GET", String(PLAYER_URL) + "/devices", nullptr, answer) != 200) return;
  cJSON *json = cJSON_Parse(answer.c_str());
  const cJSON *device;
  cJSON_ArrayForEach(device, cJSON_GetObjectItemCaseSensitive(json, "devices")) {
    if (isTheSpeaker(device)) rememberSpeaker(textOf(device, "id"));
  }
  cJSON_Delete(json);
}

// Spotify won't start its DJ for other apps, so play just the song instead.
bool canStart(const String &music) {
  return !music.isEmpty() && music.indexOf("37i9dQZF1EYkqdzj48dyYq") < 0;
}

// Waits, but returns true if you tap to call it off.
bool calledOff(uint32_t wait) {
  uint32_t until = millis() + wait;
  Request request;
  while (isBefore(until)) {
    if (xQueueReceive(requests, &request, pdMS_TO_TICKS(until - millis())) == pdTRUE &&
        (request.ask == Ask::cancel || request.ask == Ask::pause)) return true;
  }
  return false;
}

// Starts your last music on the speaker. A sleeping speaker answers "not found" at
// first, so this keeps asking for a while.
void startOnSpeaker() {
  expectedPlaying = -1;
  spotifyPlaying = false;
  if (!*SPEAKER_NAME) return showNotice(WORDS_NO_MUSIC);
  spotifyWords = WORDS_WAKING;
  findSpeaker();
  if (speakerId.isEmpty()) return showNotice(WORDS_NO_SPEAKER);

  // Best first: the same album or playlist, then just the song, then whatever Spotify picks.
  String place = ",\"position_ms\":" + String(positionNow(currentPlayer())) + "}";
  String ways[3];
  int wayCount = 0;
  if (!lastSong.isEmpty()) {
    if (canStart(currentMusic)) {
      ways[wayCount++] = "{\"context_uri\":\"" + currentMusic + "\",\"offset\":{\"uri\":\"" + lastSong + "\"}" + place;
    }
    ways[wayCount++] = "{\"uris\":[\"" + lastSong + "\"]" + place;
  }
  ways[wayCount++] = "{}";

  uint32_t giveUpAt = millis() + WAKE_SPEAKER_MS;
  int way = 0, notFound = 0;
  bool accepted = false;
  while (!accepted && isBefore(giveUpAt) && !isBefore(slowDownUntil)) {
    int status = tellDevice("PUT", "play", speakerId, ways[way].c_str());
    accepted = worked(status);
    if (accepted) break;
    if (isBefore(noticeUntil)) return;     // the sign-in doesn't allow it
    bool refused = status == 400 || status == 403 || (status == 404 && ++notFound % 6 == 0);
    if (refused && way + 1 < wayCount) {
      way++;
    } else if (status == 400 || status == 403) {
      break;
    }
    if (calledOff(refused ? 500 : 3000)) {
      spotifyWords = nullptr;
      return;
    }
  }

  // Accepted isn't the same as playing, so wait for Spotify to say it is.
  for (int tries = 0; accepted && tries < 15; tries++) {
    if (calledOff(1000)) {
      tellDevice("PUT", "pause", speakerId);
      spotifyWords = nullptr;
      return;
    }
    checkSpotify();
    if (spotifyPlaying && currentPlayer().onSpeaker) {
      spotifyWords = nullptr;
      return;
    }
  }
  showNotice(WORDS_NO_ANSWER);
}

void doRequest(const Request &request) {
  int status = 200;
  switch (request.ask) {
    case Ask::play:
      // Carry on wherever the music was paused. If there's nothing to carry on,
      // or the speaker has gone to sleep since, start it on the speaker.
      if (!currentPlayer().hasDevice) return startOnSpeaker();
      status = tellDevice("PUT", "play", activeDevice);
      if (status == 404 && currentPlayer().onSpeaker) return startOnSpeaker();
      if (!worked(status) && !isBefore(noticeUntil)) showNotice(WORDS_NO_DEVICE);
      break;
    case Ask::pause:
      status = tellDevice("PUT", "pause", activeDevice);
      break;
    case Ask::next:
      showNextSong();
      status = tellDevice("POST", "next", activeDevice);
      break;
    case Ask::previous:
      showPreviousSong();
      status = tellDevice("POST", "previous", activeDevice);
      break;
    case Ask::seek:
      status = tellDevice("PUT", ("seek?position_ms=" + String(request.value)).c_str(), activeDevice);
      break;
    case Ask::volume: {
      int percent = wantedVolume.exchange(-1);
      if (percent >= 0) status = tellDevice("PUT", ("volume?volume_percent=" + String(percent)).c_str(), activeDevice);
      break;
    }
    case Ask::cancel:
      break;
  }
  if (!worked(status)) {                   // it didn't happen, so go back to believing Spotify
    if (request.ask == Ask::play) spotifyPlaying = false;
    expectedPlaying = -1;
    justLeft.clear();
    waitingForSong = false;
    trustPositionUntil = trustVolumeUntil = millis();
  }
}

void runSpotify(void *) {
  loadSaved();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("record-player");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);

  uint32_t lastGoodAt = millis();
  uint32_t lastRequestAt = 0;
  bool everWorked = false;
  while (true) {
    uint32_t wait = 500;
    bool good = false;
    bool slowingDown = isBefore(slowDownUntil);
    if (WiFi.status() == WL_CONNECTED && !slowingDown) {
      Check check = checkSpotify();
      good = check.worked;
      wait = check.waitMs;
      if (lastRequestAt && millis() - lastRequestAt < CATCH_UP_MS) {
        wait = min(wait, (uint32_t)(waitingForSong ? 400 : 1000));
      }
    }
    slowingDown = isBefore(slowDownUntil);
    spotifyReachable = good && !slowingDown;

    if (good || slowingDown) {
      lastGoodAt = millis();
      if (!isBefore(noticeUntil)) {
        if (spotifyPlaying || everWorked) spotifyWords = nullptr;
        else spotifyWords = WORDS_READY;
      }
      if (spotifyPlaying) everWorked = true;
    } else if (signInEnded) {
      spotifyPlaying = false;
      spotifyWords = WORDS_SIGN_IN;
      playerLine.stop();
      vTaskDelete(nullptr);                // nothing more to do until it's set up again
    } else if (millis() - lastGoodAt > TROUBLE_AFTER_MS) {
      spotifyPlaying = false;
      spotifyWords = WiFi.status() == WL_CONNECTED ? WORDS_NO_SPOTIFY : WORDS_NO_WIFI;
    }

    // Once the song has settled, get the next one ready.
    if (millis() - lastRequestAt >= CATCH_UP_MS) waitingForSong = false;
    if (spotifyReachable && spotifyPlaying && !waitingForSong && refusals < 3 && !lookedAhead &&
        confirmed && canReplay(current) && !isBefore(lookAgainAt) && !uxQueueMessagesWaiting(requests)) {
      lookAhead();
      if (!lookedAhead) wait = min(wait, (uint32_t)1500);
    }

    // Wait until the next check, or until you press something.
    Request request;
    if (xQueueReceive(requests, &request, pdMS_TO_TICKS(wait)) == pdTRUE) {
      do {
        if (spotifyReachable && !isBefore(slowDownUntil)) doRequest(request);
      } while (xQueueReceive(requests, &request, 0) == pdTRUE);
      lastRequestAt = millis();
      vTaskDelay(pdMS_TO_TICKS(500));      // give it a moment before checking
    }
  }
}

bool startSpotify(int radius) {
  labelRadius = radius;
  requests = xQueueCreate(8, sizeof(Request));
  playerLine.setCACertBundle(certificatesStart, certificatesEnd - certificatesStart);

  // Spotify's answers are long, so read them in the larger, slower memory.
  cJSON_Hooks hooks = {[](size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM); }, heap_caps_free};
  cJSON_InitHooks(&hooks);

  picture = new M5Canvas();
  picture->setPsram(true);
  picture->setColorDepth(24);
  if (!picture->createSprite(PICTURE_SIZE, PICTURE_SIZE)) return false;
  for (Label &label : labels) {
    label.pixels = (uint16_t *)heap_caps_malloc(artworkBytes(radius), MALLOC_CAP_SPIRAM);
    if (!label.pixels) return false;
  }
  return xTaskCreatePinnedToCore(runSpotify, "spotify", 16384, nullptr, 1, nullptr, 0) == pdPASS;
}
