/*
- SCOUNDREL - reTerminal Sticky (XIAO_ESP32S3 core, 800x480 e-paper, GT911 touch)
- Board: Tools > Board > ESP32 Arduino > XIAO_ESP32S3 (PSRAM setting not required)
- Libraries: Seeed_GFX2 (Add .ZIP), bb_captouch 1.3.1 (Library Manager)
 *
- Input:
-   Touch:    tap a card or button; hold a monster about 0.7 s to fight it barehanded.
-   Buttons:  UP / DOWN move the cursor; OK plays the selected item;
-             hold OK about 0.7 s to fight a monster barehanded;
-             hold OK 2.0 s then release to save and shut down.
-             Physical buttons: AI/OK = GPIO4, UP = GPIO5, DOWN = GPIO6 (active LOW).
 *
- Note: Verify GPIO45/46/47 power-latch polarities against Seeed's reTerminal Sticky
- schematic before treating hard battery cut as final.
 */

#include <bb_captouch.h>
#include <Seeed_GFX.h>
#include <scoundrel_art.h>
#include <Preferences.h>
#include <esp_system.h>    // esp_random()
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <string.h>
#include <stdio.h>
#include <sleep_wallpaper.h> //wallpaper during sleep

// ============================================================================
// HARDWARE (global, outside the game namespace)
// ============================================================================
#define PIN_TOUCH_POWER      42   // HIGH before touch init
#define PIN_TOUCH_SDA         3
#define PIN_TOUCH_SCL         2
#define PIN_TOUCH_RESET      41
#define PIN_TOUCH_INTERRUPT  21
#define TOUCH_I2C_FREQUENCY  400000

#define PIN_BTN_OK    4         // AI/OK
#define PIN_BTN_UP    5
#define PIN_BTN_DOWN  6
#define PIN_POWER_HOLD 45
#define PIN_POWER_LOCK 46
#define PIN_EPD_ENABLE 47

Seeed_GFX display(Seeed_Product::reTerminal_Sticky);

BBCapTouch touch;
TOUCHINFO  touchInfo;
int lastTX = 0, lastTY = 0;

// ============================================================================
// GAME (namespace avoids clashes with names from included libraries)
// ============================================================================
namespace scd {

// ---------- Display helpers (800x480, origin top-left) ----------
void gfxClear() { display.fillScreen(TFT_WHITE); }

void gfxRect(int x, int y, int w, int h, int t = 1) {
  for (int i = 0; i < t; i++) display.drawRect(x + i, y + i, w - 2 * i, h - 2 * i, TFT_BLACK);
}

void gfxFill(int x, int y, int w, int h, uint16_t c) { display.fillRect(x, y, w, h, c); }

void gfxLine(int x, int y, int w) { display.drawFastHLine(x, y, w, TFT_BLACK); }

void gfxText(int x, int y, const char* s, uint8_t size = 1, bool inv = false) {
  display.setTextSize(size);
  display.setTextColor(inv ? TFT_WHITE : TFT_BLACK, inv ? TFT_BLACK : TFT_WHITE);
  display.setCursor(x, y);
  display.print(s);
}

int textW(const char* s, uint8_t size) {
  display.setTextSize(size);
  return display.textWidth(s);
}

int textH(uint8_t size) {
  display.setTextSize(size);
  return display.fontHeight();
}

void gfxCenter(int y, const char* s, uint8_t size = 2) {
  gfxText((800 - textW(s, size)) / 2, y, s, size);
}

// ---------- Constants and types ----------
const int MAX_HP = 20;
const int ROOM_SIZE = 4;
const int DECK_SIZE = 44;
const int UNDO_DEPTH = 16;
const unsigned long LONG_PRESS_MS = 700;

enum SuitT : uint8_t { SPADES, CLUBS, DIAMONDS, HEARTS };
enum StatusT : uint8_t { PLAYING, WON, LOST };
const char SUIT_CH[] = "SCDH";

struct PCard { uint8_t suit; uint8_t rank; };

inline bool isMonster(const PCard& c) { return c.suit <= CLUBS; }
inline bool isWeapon(const PCard& c)  { return c.suit == DIAMONDS; }
inline bool isPotion(const PCard& c)  { return c.suit == HEARTS; }

struct GameState {
  int16_t hp;
  uint8_t deckCount;
  PCard   deck[DECK_SIZE];
  uint8_t roomCount;
  PCard   room[ROOM_SIZE];
  uint8_t weaponRank;    // 0 = barehanded
  uint8_t weaponLimit;   // 0 = no limit; otherwise monsters must be < weaponLimit
  uint8_t lastKill;      // rank of last monster killed (0 = none or barehanded)
  bool    potionUsed;    // a potion has healed this room
  bool    fledLast;      // previous room was fled, so this one cannot be
  bool    lastWasPotion;
  uint8_t lastPotionRank;
  uint16_t roomNo;
  uint8_t status;        // PLAYING, WON, LOST
  int16_t score;
};

GameState g;
GameState undoStack[UNDO_DEPTH];
uint8_t undoCount = 0;
char msg[56] = "";
bool rulesOpen = false;

// Cursor target: 0..3 = room card, 10..15 = menu buttons, T_BACK, T_ENDNEW
const int T_BACK = 20, T_ENDNEW = 21;
int cursor = 0;

// ---------- Names ----------
const char* const MON_NAME[28] = {
  "", "",
  "CAVE RAT", "BOG LEECH", "CRYPT GHOUL", "SPITE IMP", "SHADOW STALKER",
  "HOLLOW KNIGHT", "BONE COLOSSUS", "GRAVEWIGHT HULK", "DREAD WYRM", "IRON WARDEN",
  "BLOODTHORN WITCH", "OBSIDIAN LICH", "ABYSSAL MAW", "MIRE CRAWLER", "ASH REVENANT",
  "ROT HOUND", "PLAGUE ACOLYTE", "IRON GOLEM", "DUSK BANSHEE", "CINDER DRAKE",
  "GRAVE WARDEN", "NIGHT STALKER", "SOUL WEAVER", "DREAD KNIGHT", "VOID SERPENT",
  "ELDER HORROR"
};
const char* const WPN_NAME[11] = {
  "", "", "RUSTY DIRK", "HAND AXE", "IRON SHORTSWORD", "FLANGED MACE",
  "KNIGHT BROADSWORD", "TWIN GLAIVE", "RUNED GREATSWORD", "WARHAMMER", "SUNFORGED CLAYMORE"
};
const char* const POT_NAME[11] = {
  "", "", "DEW VIAL", "CLEAR AMPOULE", "MENDING FLASK", "ALCHEMIST BEAKER",
  "CRIMSON ELIXIR", "AMBER DECANTER", "PHOENIX CORDIAL", "ORNATE PHIAL", "SOVEREIGN PANACEA"
};

const char* cardName(const PCard& c) {
  if (isMonster(c)) return MON_NAME[c.rank];
  if (isWeapon(c))  return WPN_NAME[c.rank];
  return POT_NAME[c.rank];
}

void rankStr(uint8_t r, char* o) {
  if (r == 11) strcpy(o, "J");
  else if (r == 12) strcpy(o, "Q");
  else if (r == 13) strcpy(o, "K");
  else if (r == 14) strcpy(o, "A");
  else snprintf(o, 4, "%d", r);
}

// ---------- Deck, room, undo ----------
void setMsg(const char* m) {
  strncpy(msg, m, sizeof(msg) - 1);
  msg[sizeof(msg) - 1] = 0;
}

void buildDeck() {
  uint8_t n = 0;
  for (uint8_t s = SPADES; s <= CLUBS; s++)
    for (uint8_t r = 2; r <= 14; r++) g.deck[n++] = PCard{s, r};
  for (uint8_t r = 2; r <= 10; r++) g.deck[n++] = PCard{DIAMONDS, r};
  for (uint8_t r = 2; r <= 10; r++) g.deck[n++] = PCard{HEARTS, r};
  g.deckCount = n;  // 44
}

void shuffleDeck() {
  for (int i = g.deckCount - 1; i > 0; i--) {
    int j = esp_random() % (i + 1);
    PCard t = g.deck[i];
    g.deck[i] = g.deck[j];
    g.deck[j] = t;
  }
}

void pushUndo() {
  if (undoCount == UNDO_DEPTH) {
    memmove(&undoStack[0], &undoStack[1], sizeof(GameState) * (UNDO_DEPTH - 1));
    undoCount--;
  }
  undoStack[undoCount++] = g;
}

PCard drawTop() {
  PCard c = g.deck[0];
  memmove(&g.deck[0], &g.deck[1], sizeof(PCard) * (g.deckCount - 1));
  g.deckCount--;
  return c;
}

void fillRoom() {
  while (g.roomCount < ROOM_SIZE && g.deckCount > 0) g.room[g.roomCount++] = drawTop();
}

void removeRoomCard(uint8_t i) {
  for (uint8_t k = i; k + 1 < g.roomCount; k++) g.room[k] = g.room[k + 1];
  g.roomCount--;
}

void newGame() {
  memset(&g, 0, sizeof(g));
  g.hp = MAX_HP;
  buildDeck();
  shuffleDeck();
  g.roomNo = 1;
  g.status = PLAYING;
  fillRoom();
  undoCount = 0;
  cursor = 0;
  setMsg("New dungeon. Good luck, scoundrel.");
}

// ---------- Rules ----------
bool canWeaponHit(uint8_t rank) {
  if (g.weaponRank == 0) return false;
  return g.weaponLimit == 0 || rank < g.weaponLimit;
}

int previewGain(uint8_t potRank) {
  if (g.potionUsed) return 0;
  int missing = MAX_HP - g.hp;
  return potRank < missing ? potRank : missing;
}

void resolveAt(uint8_t i, bool bare) {
  PCard c = g.room[i];
  removeRoomCard(i);
  g.lastWasPotion = false;

  if (isMonster(c)) {
    if (!bare && canWeaponHit(c.rank)) {
      int dmg = c.rank > g.weaponRank ? c.rank - g.weaponRank : 0;
      g.hp -= dmg;
      g.weaponLimit = c.rank;
      g.lastKill = c.rank;
      snprintf(msg, sizeof msg, "%s slain with weapon. -%d HP.", cardName(c), dmg);
    } else {
      g.hp -= c.rank;
      g.lastKill = 0;
      snprintf(msg, sizeof msg, "%s fought barehanded. -%d HP.", cardName(c), c.rank);
    }
  } else if (isWeapon(c)) {
    g.weaponRank = c.rank;
    g.weaponLimit = 0;
    snprintf(msg, sizeof msg, "Equipped %s.", cardName(c));
  } else {  // potion
    g.lastWasPotion = true;
    g.lastPotionRank = c.rank;
    if (!g.potionUsed) {
      int heal = previewGain(c.rank);
      g.hp += heal;
      g.potionUsed = true;
      snprintf(msg, sizeof msg, "%s: +%d HP.", cardName(c), heal);
    } else {
      snprintf(msg, sizeof msg, "%s wasted. Already drank one.", cardName(c));
    }
  }
}

void checkEnd() {
  if (g.hp <= 0) {
    g.hp = 0;
    g.status = LOST;
    int left = 0;
    for (uint8_t i = 0; i < g.deckCount; i++) if (isMonster(g.deck[i])) left += g.deck[i].rank;
    for (uint8_t i = 0; i < g.roomCount; i++) if (isMonster(g.room[i])) left += g.room[i].rank;
    g.score = -left;
    setMsg("You have fallen.");
  } else if (g.deckCount == 0 && g.roomCount == 0) {
    g.status = WON;
    g.score = (g.hp >= MAX_HP && g.lastWasPotion) ? MAX_HP + g.lastPotionRank : g.hp;
    setMsg("Dungeon cleared!");
  }
}

void playCard(uint8_t i, bool bare) {
  if (g.status != PLAYING || i >= g.roomCount) return;
  pushUndo();
  resolveAt(i, bare);
  if (g.hp <= 0) { checkEnd(); return; }

  // 3 of 4 resolved: last card carries over, a fresh room is dealt
  if (g.roomCount == 1 && g.deckCount > 0) {
    g.fledLast = false;
    g.potionUsed = false;
    fillRoom();
    g.roomNo++;
  }
  checkEnd();
}

void fleeRoom() {
  if (g.status != PLAYING || g.roomCount == 0) return;
  if (g.fledLast) { setMsg("Cannot flee two rooms in a row."); return; }
  pushUndo();
  for (uint8_t i = 0; i < g.roomCount; i++) {
    if (g.deckCount >= DECK_SIZE) break;
    g.deck[g.deckCount++] = g.room[i];
  }
  g.roomCount = 0;
  g.fledLast = true;
  g.potionUsed = false;
  fillRoom();
  g.roomNo++;
  setMsg("Fled. Cards sent to deck bottom.");
  checkEnd();
}

void undo() {
  if (!undoCount) { setMsg("Nothing to undo."); return; }
  g = undoStack[--undoCount];
  setMsg("Undid last action.");
}

// ---------- Save / load (NVS) ----------
Preferences prefs;

void saveGame() {
  prefs.begin("scoundrel", false);
  prefs.putBytes("game", &g, sizeof(g));
  prefs.end();
  setMsg("Game saved.");
}

bool loadGame() {
  GameState tmp;
  prefs.begin("scoundrel", true);
  bool ok = prefs.getBytesLength("game") == sizeof(GameState) &&
            prefs.getBytes("game", &tmp, sizeof(tmp)) == sizeof(tmp);
  prefs.end();
  if (ok) {
    g = tmp;
    undoCount = 0;
    setMsg("Game loaded.");
  } else {
    setMsg("No saved game found.");
  }
  return ok;
}

// ---------- Layout ----------
struct PBox { int x, y, w, h; };
const int CARD_Y = 74, CARD_W = 118, CARD_H = 260;
int cardX(int i) { return 290 + i * 126; }

const PBox RECT_BACK   = {320, 420, 160, 44};
const PBox RECT_ENDNEW = {300, 290, 200, 40};

struct PButton { PBox r; const char* label; int target; bool primary; };
const PButton BUTTONS[] = {
  {{12,  364, 120, 40}, "RULES", 10, false},
  {{142, 364, 120, 40}, "UNDO",  11, false},
  {{272, 364, 120, 40}, "FLEE",  12, false},
  {{402, 364, 120, 40}, "NEW",   13, true },
  {{532, 364, 120, 40}, "SAVE",  14, false},
  {{662, 364, 126, 40}, "LOAD",  15, false},
};
const int N_BUTTONS = sizeof(BUTTONS) / sizeof(BUTTONS[0]);

bool inBox(const PBox& b, int x, int y) {
  return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

bool btnDisabled(int target) {
  if (target == 11) return undoCount == 0;
  if (target == 12) return g.fledLast || g.roomCount == 0;
  return false;
}

// ---------- Cursor and navigation ----------
int navTargets(int out[16]) {
  int n = 0;
  if (rulesOpen) { out[n++] = T_BACK; return n; }
  if (g.status != PLAYING) { out[n++] = T_ENDNEW; return n; }
  for (int i = 0; i < g.roomCount; i++) out[n++] = i;
  for (int b = 0; b < N_BUTTONS; b++)
    if (!btnDisabled(BUTTONS[b].target)) out[n++] = BUTTONS[b].target;
  return n;
}

void ensureCursor() {
  int t[16];
  int n = navTargets(t);
  for (int i = 0; i < n; i++) if (t[i] == cursor) return;
  cursor = n ? t[0] : 0;
}

void moveCursor(int dir) {
  int t[16];
  int n = navTargets(t);
  if (n == 0) return;
  int idx = 0;
  for (int i = 0; i < n; i++) if (t[i] == cursor) { idx = i; break; }
  idx = (idx + dir + n) % n;
  cursor = t[idx];
}

bool isSel(int target) { return cursor == target; }

// ---------- Card art (1-bit bitmaps from scoundrel_art.h) ----------
void drawBitmap1(int x, int y, const uint8_t* bmp, int w, int h) {
  int rowBytes = (w + 7) / 8;
  for (int r = 0; r < h; r++) {
    int runStart = -1;
    for (int c = 0; c <= w; c++) {
      bool on = c < w && (bmp[r * rowBytes + c / 8] & (0x80 >> (c % 8)));
      if (on && runStart < 0) {
        runStart = c;
      } else if (!on && runStart >= 0) {
        display.fillRect(x + runStart, y + r, c - runStart, 1, TFT_BLACK);
        runStart = -1;
      }
    }
  }
}

void drawArt(int x, int y, int w, int h, const PCard& c) {
  const uint8_t* bmp = artFor(c.suit, c.rank);
  if (bmp) {
    drawBitmap1(x, y, bmp, ART_W, ART_H);
    return;
  }
  gfxRect(x, y, w, h, 1);
  char s[2] = {SUIT_CH[c.suit], 0};
  gfxText(x + w / 2 - textW("S", 4) / 2, y + h / 2 - textH(4) / 2, s, 4);
}

void drawSelect(const PBox& b) { gfxRect(b.x - 5, b.y - 5, b.w + 10, b.h + 10, 3); }

void drawCard(int i) {
  const PCard& c = g.room[i];
  int x = cardX(i);
  gfxRect(x, CARD_Y, CARD_W, CARD_H, 3);
  if (isSel(i)) drawSelect({x, CARD_Y, CARD_W, CARD_H});

  char rk[4];
  rankStr(c.rank, rk);
  gfxText(x + 8, CARD_Y + 8, rk, 2);
  char su[2] = {SUIT_CH[c.suit], 0};
  gfxText(x + 8, CARD_Y + 30, su, 1);

  char st[12];
  if (isMonster(c))     snprintf(st, sizeof st, "-%d", c.rank);
  else if (isWeapon(c)) snprintf(st, sizeof st, "+%d", c.rank);
  else                  snprintf(st, sizeof st, "+%d", previewGain(c.rank));
  gfxText(x + CARD_W - 8 - textW(st, 2), CARD_Y + 8, st, 2);

  drawArt(x + 4, CARD_Y + 40, 110, 150, c);

  const char* nm = cardName(c);
  gfxText(x + (CARD_W - textW(nm, 1)) / 2, CARD_Y + CARD_H - 34, nm, 1);

  if (isMonster(c) && g.weaponRank) {
    if (canWeaponHit(c.rank))
      snprintf(st, sizeof st, "WPN -%d", c.rank > g.weaponRank ? c.rank - g.weaponRank : 0);
    else
      snprintf(st, sizeof st, "WPN LOCK");
    gfxText(x + (CARD_W - textW(st, 1)) / 2, CARD_Y + CARD_H - 18, st, 1);
  }
}

void drawInfoBox(int y, const char* label, const char* value) {
  gfxRect(12, y, 250, 52, 1);
  gfxText(20, y + 6, label, 1);
  gfxText(20, y + 24, value, 2);
}

void drawLeft() {
  char b[40];

  gfxText(12, 56, "HP", 1);
  gfxRect(44, 52, 170, 22, 2);
  int fillW = (166 * g.hp) / MAX_HP;
  if (fillW > 0) gfxFill(47, 55, fillW, 16, TFT_BLACK);
  snprintf(b, sizeof b, "%d/%d", (int)g.hp, MAX_HP);
  gfxText(222, 54, b, 2);

  gfxText(12, 78, "WEAPON", 1);
  gfxRect(12, 92, 250, 64, 2);
  if (g.weaponRank) {
    gfxText(22, 100, WPN_NAME[g.weaponRank], 1);
    snprintf(b, sizeof b, "DMG %d", g.weaponRank);
    gfxText(22, 116, b, 1);
    if (g.weaponLimit == 0) gfxText(22, 132, "ANY MONSTER", 1);
    else { snprintf(b, sizeof b, "BELOW %d", g.weaponLimit); gfxText(22, 132, b, 1); }
  } else {
    gfxText(22, 116, "BAREHANDED", 2);
  }

  snprintf(b, sizeof b, "%d cards", g.deckCount);
  drawInfoBox(170, "DUNGEON", b);

  if (g.lastKill) {
    char rk[4];
    rankStr(g.lastKill, rk);
    drawInfoBox(230, "LAST KILL", rk);
  } else {
    drawInfoBox(230, "LAST KILL", "NONE");
  }

  if (g.status != PLAYING) {
    drawInfoBox(290, "ROOM STATUS", g.status == WON ? "CLEARED" : "FALLEN");
  } else if (g.roomCount > 1) {
    snprintf(b, sizeof b, "CHOOSE %d MORE", g.roomCount - 1);
    drawInfoBox(290, "ROOM STATUS", b);
  } else {
    drawInfoBox(290, "ROOM STATUS", "CARRY-OVER");
  }
}

void drawHeader() {
  char b[32];
  gfxText(12, 10, "SCOUNDREL", 2);
  snprintf(b, sizeof b, "DECK %d", g.deckCount + g.roomCount);
  gfxText(250, 14, b, 1);
  snprintf(b, sizeof b, "ROOM %d", g.roomNo);
  gfxText(380, 14, b, 1);
  if (g.status == PLAYING) gfxText(520, 14, "SCORE --", 1);
  else { snprintf(b, sizeof b, "SCORE %d", g.score); gfxText(520, 14, b, 1); }
  gfxLine(0, 40, 800);
  gfxLine(0, 41, 800);
}

void drawButtons() {
  for (int b = 0; b < N_BUTTONS; b++) {
    const PButton& bt = BUTTONS[b];
    bool dis = btnDisabled(bt.target);
    bool sel = isSel(bt.target) && !dis;
    bool fill = bt.primary || sel;
    if (fill) gfxFill(bt.r.x, bt.r.y, bt.r.w, bt.r.h, TFT_BLACK);
    gfxRect(bt.r.x, bt.r.y, bt.r.w, bt.r.h, dis ? 1 : 2);
    int tx = bt.r.x + (bt.r.w - textW(bt.label, 2)) / 2;
    int ty = bt.r.y + (bt.r.h - textH(2)) / 2;
    gfxText(tx, ty, bt.label, 2, fill);
  }
}

void drawEndOverlay() {
  gfxFill(200, 120, 400, 220, TFT_WHITE);
  gfxRect(200, 120, 400, 220, 3);
  gfxCenter(150, g.status == WON ? "DUNGEON CLEARED" : "YOU HAVE FALLEN", 2);
  char b[24];
  snprintf(b, sizeof b, "SCORE: %d", g.score);
  gfxCenter(200, b, 2);
  gfxFill(RECT_ENDNEW.x, RECT_ENDNEW.y, RECT_ENDNEW.w, RECT_ENDNEW.h, TFT_BLACK);
  gfxText(RECT_ENDNEW.x + (RECT_ENDNEW.w - textW("NEW GAME", 2)) / 2,
          RECT_ENDNEW.y + (RECT_ENDNEW.h - textH(2)) / 2, "NEW GAME", 2, true);
}

void drawRules() {
  gfxCenter(16, "RULES OF SCOUNDREL", 2);
  gfxLine(40, 52, 720);
  gfxLine(40, 53, 720);
  const char* lines[] = {
    "Deck: 26 monsters, 9 weapons, 9 potions. 44 cards.",
    "Start at 20 HP. Each room deals 4 cards.",
    "Resolve 3 of 4 cards. The 4th carries over.",
    "Flee: all 4 go to the deck bottom. Not twice in a row.",
    "Monsters: use your weapon if it can hit them.",
    "Hold a monster to fight it barehanded instead.",
    "Barehanded: take the monster's full rank in damage.",
    "Weapon: take max(0, monster rank - weapon rank).",
    "A weapon that kills then only hits lower ranks.",
    "Potions: first potion per room heals, up to 20 HP.",
    "Extra potions that room heal +0 and are discarded.",
    "Buttons: UP/DOWN move, OK selects. Hold OK: barehanded.",
  };
  for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++)
    gfxText(40, 72 + i * 28, lines[i], 2);

  gfxFill(RECT_BACK.x, RECT_BACK.y, RECT_BACK.w, RECT_BACK.h, TFT_BLACK);
  gfxText(RECT_BACK.x + (RECT_BACK.w - textW("BACK", 2)) / 2,
          RECT_BACK.y + (RECT_BACK.h - textH(2)) / 2, "BACK", 2, true);
}

void drawHint() {
  gfxText(12, 462, "UP/DOWN move   OK select   hold 0.7s barehanded   hold 2s shutdown", 1);
}

void render() {
  ensureCursor();
  gfxClear();
  if (rulesOpen) {
    drawRules();
  } else {
    drawHeader();
    drawLeft();
    gfxText(290, 50, "ROOM CARDS", 1);
    for (int i = 0; i < g.roomCount; i++) drawCard(i);
    drawButtons();
    gfxText(12, 428, msg, 2);
    drawHint();
    if (g.status != PLAYING) drawEndOverlay();
  }
  display.refresh();   // full e-paper refresh
}

// ---------- Actions (shared by touch and buttons) ----------
void onAction(int t, bool longPress) {
  if (t < 0) return;
  cursor = t;
  switch (t) {
    case T_BACK:   rulesOpen = false; break;
    case T_ENDNEW: newGame(); break;
    case 0: case 1: case 2: case 3: playCard((uint8_t)t, longPress); break;
    case 10: rulesOpen = true; break;
    case 11: undo(); break;
    case 12: fleeRoom(); break;
    case 13: newGame(); break;
    case 14: saveGame(); break;
    case 15: loadGame(); break;
    default: return;
  }
  render();
}

// Touch hit-test over the same targets the cursor uses
int hitTarget(int x, int y) {
  if (rulesOpen) return inBox(RECT_BACK, x, y) ? T_BACK : -1;
  if (g.status != PLAYING) return inBox(RECT_ENDNEW, x, y) ? T_ENDNEW : -1;
  for (int i = 0; i < g.roomCount; i++)
    if (inBox({cardX(i), CARD_Y, CARD_W, CARD_H}, x, y)) return i;
  for (int b = 0; b < N_BUTTONS; b++)
    if (!btnDisabled(BUTTONS[b].target) && inBox(BUTTONS[b].r, x, y)) return BUTTONS[b].target;
  return -1;
}

// ---------- Touch ----------
bool readTouch(int& x, int& y) {
  if (touch.getSamples(&touchInfo) != 1 || touchInfo.count < 1) return false;
  int rx = constrain(touchInfo.x[0], 0, 480);
  int ry = constrain(touchInfo.y[0], 0, 800);
  x = 799 - (ry * 799) / 800;
  y = 479 - (rx * 479) / 480;
  lastTX = x;
  lastTY = y;
  return true;
}

int pressTarget = -1;
unsigned long pressStart = 0;
bool touching = false;

void pollTouch() {
  int x, y;
  bool down = readTouch(x, y);
  if (down && !touching) {
    pressTarget = hitTarget(x, y);
    pressStart = millis();
  } else if (!down && touching) {
    if (pressTarget >= 0 && hitTarget(lastTX, lastTY) == pressTarget)
      onAction(pressTarget, millis() - pressStart >= LONG_PRESS_MS);
    pressTarget = -1;
  }
  touching = down;
}

// ---------- Physical buttons (debounced, active LOW, pull-ups) ----------
struct Key { uint8_t pin; bool stable; bool reading; unsigned long since; };
Key keyOk   = {PIN_BTN_OK,   true, true, 0};
Key keyUp   = {PIN_BTN_UP,   true, true, 0};
Key keyDown = {PIN_BTN_DOWN, true, true, 0};
const unsigned long DEBOUNCE_MS = 30;

bool updateKey(Key& k) {
  bool r = digitalRead(k.pin);
  if (r != k.reading) { k.reading = r; k.since = millis(); }
  if (k.reading != k.stable && millis() - k.since >= DEBOUNCE_MS) {
    k.stable = k.reading;
    return true;
  }
  return false;
}

unsigned long okPressedAt = 0;
bool okHandled = false;
bool shutdownPending = false;
const unsigned long SHUTDOWN_HOLD_MS = 2000;

void shutdownDevice() {
  saveGame();

  gfxClear();
  drawBitmap1(0, 0, SLEEP_WALLPAPER, SLEEP_W, SLEEP_H);
  display.refresh();

  unsigned long t0 = millis();
  while (millis() - t0 < 2000) delay(50);

  unsigned long waitStart = millis();
  while ((digitalRead(PIN_BTN_OK) == LOW ||
          digitalRead(PIN_BTN_UP) == LOW ||
          digitalRead(PIN_BTN_DOWN) == LOW) &&
         millis() - waitStart < 3000) {
    delay(10);
  }
  delay(60);

  digitalWrite(PIN_TOUCH_POWER, LOW);
  digitalWrite(PIN_EPD_ENABLE, LOW);

  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_OK);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_OK);
  esp_sleep_enable_ext1_wakeup_io((1ULL << PIN_BTN_OK), ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
}

void pollButtons() {
  bool redraw = false;

  if (updateKey(keyUp) && !keyUp.stable) {
    moveCursor(-1);
    redraw = true;
  }

  if (updateKey(keyDown) && !keyDown.stable) {
    moveCursor(+1);
    redraw = true;
  }

  if (updateKey(keyOk)) {
    if (!keyOk.stable) {
      okPressedAt = millis();
      okHandled = false;
      shutdownPending = false;
    } else {
      if (shutdownPending) {
        shutdownPending = false;
        okHandled = true;
        shutdownDevice();
        return;
      }
      if (!okHandled) {
        onAction(cursor, millis() - okPressedAt >= LONG_PRESS_MS);
        return;
      }
    }
  }

  if (!keyOk.stable && !okHandled && !shutdownPending &&
      (millis() - okPressedAt >= SHUTDOWN_HOLD_MS)) {
    shutdownPending = true;
    okHandled = true;
    setMsg("Release OK to save & shut down...");
    redraw = true;
  }

  if (redraw) render();
}

// ---------- Startup ----------
void begin() {
  if (!loadGame()) {
    newGame();
  }
  render();
}

}  // namespace scd

// ============================================================================
// ARDUINO ENTRY POINTS
// ============================================================================
void touchPowerAndInit() {
  pinMode(PIN_TOUCH_POWER, OUTPUT);
  digitalWrite(PIN_TOUCH_POWER, HIGH);
  delay(250);
  int rc = touch.init(PIN_TOUCH_SDA, PIN_TOUCH_SCL, PIN_TOUCH_RESET,
                      PIN_TOUCH_INTERRUPT, TOUCH_I2C_FREQUENCY, &Wire);
  if (rc != CT_SUCCESS) Serial.printf("Touch init failed (%d)\n", rc);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BTN_OK, INPUT_PULLUP);
  pinMode(PIN_BTN_UP, INPUT_PULLUP);
  pinMode(PIN_BTN_DOWN, INPUT_PULLUP);
  pinMode(PIN_POWER_HOLD, OUTPUT);
  pinMode(PIN_POWER_LOCK, OUTPUT);
  pinMode(PIN_EPD_ENABLE, OUTPUT);
  digitalWrite(PIN_POWER_HOLD, HIGH);
  digitalWrite(PIN_POWER_LOCK, HIGH);
  digitalWrite(PIN_EPD_ENABLE, HIGH);
  touchPowerAndInit();
  display.begin();
  scd::begin();
}

void loop() {
  scd::pollTouch();
  scd::pollButtons();
  delay(15);
}