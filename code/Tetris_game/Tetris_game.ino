#include <SPI.h>
#include <TFT_eSPI.h>
#include <Preferences.h>

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite spr = TFT_eSprite(&tft);
Preferences prefs;

// --- HARDWARE SETTINGS ---
#define BTN_LEFT   16  // Move Left (左1 - 靠近屏幕)
#define BTN_RIGHT  17  // Move Right (左2)
#define BTN_DOWN   18  // Fast Drop (左3)
#define BTN_ROTATE 8   // Rotate / Confirm / Hold 1.2s to Pause (右1)
#define BUZZER_PIN 14

// --- GAME SETTINGS ---
#define SCREEN_W   240
#define SCREEN_H   320
#define BLOCK_SIZE 14  // Size of one block in pixels
#define FIELD_W    10  // Board width (in blocks)
#define FIELD_H    20  // Board height (in blocks)

// Layout Calculations
#define OFFSET_X   10
#define OFFSET_Y   20

// UI Panel Settings (Right Side)
#define UI_X       (OFFSET_X + (FIELD_W * BLOCK_SIZE) + 10)
#define UI_W       (SCREEN_W - UI_X - 5)
#define NEXT_X     (UI_X + 15)
#define NEXT_Y     46

// Colors (RGB565 values chosen to remain crisp in 8-bit RGB332 sprite mode)
#define C_BLACK    0x0000
#define C_WHITE    0xFFFF
#define C_GRAY     0x528A
#define C_DARKGRAY 0x2124
#define C_GRID     0x4208
#define C_NAVY     0x0010
#define C_BORDER   0xAD55
#define C_CYAN     0x07FF // I
#define C_BLUE     0x001F // J
#define C_ORANGE   0xFD20 // L
#define C_YELLOW   0xFFE0 // O
#define C_GREEN    0x07E0 // S
#define C_PURPLE   0xF81F // T
#define C_RED      0xF800 // Z

// --- STATE MACHINE ---
enum GameState {
  STATE_MENU,
  STATE_PLAYING,
  STATE_PAUSED,
  STATE_GAMEOVER
};

GameState gameState = STATE_MENU;

// Difficulty Presets: EASY / NORMAL / HARD
const char* diffNames[3]    = {"EASY", "NORMAL", "HARD"};
const uint16_t diffColors[3] = {C_GREEN, C_CYAN, C_RED};
const int diffBaseSpeed[3]  = {650, 500, 300};
const int diffMinSpeed[3]   = {140, 100, 80};
int difficultyIndex = 1; // Default: NORMAL

// Menu Cursors
int startMenuIndex    = 0; // 0: START GAME, 1: SPEED
int pauseMenuIndex    = 0; // 0: RESUME, 1: RESTART, 2: MAIN MENU
int gameOverMenuIndex = 0; // 0: PLAY AGAIN, 1: MAIN MENU

// Tetromino Definitions
const byte figures[7][4][4] = {
  // I
  {{0,0,0,0}, {1,1,1,1}, {0,0,0,0}, {0,0,0,0}},
  // J
  {{1,0,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
  // L
  {{0,0,1,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
  // O
  {{1,1,0,0}, {1,1,0,0}, {0,0,0,0}, {0,0,0,0}},
  // S
  {{0,1,1,0}, {1,1,0,0}, {0,0,0,0}, {0,0,0,0}},
  // T
  {{0,1,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
  // Z
  {{1,1,0,0}, {0,1,1,0}, {0,0,0,0}, {0,0,0,0}}
};

uint16_t colors[8] = {C_BLACK, C_CYAN, C_BLUE, C_ORANGE, C_YELLOW, C_GREEN, C_PURPLE, C_RED};

// Game Variables
int field[FIELD_H][FIELD_W];
int currentX, currentY;
int currentType, currentRot;
int nextType;
unsigned long lastDropTime = 0;
int dropInterval = 500;
int score = 0;
int highScore = 0;
bool isNewRecord = false;

// Input & Long-Press Pause Tracking
const int btnPins[4] = {BTN_LEFT, BTN_RIGHT, BTN_DOWN, BTN_ROTATE};
bool btnPrevState[4] = {false, false, false, false};
unsigned long btnLastEdgeTime[4] = {0, 0, 0, 0};
bool waitingForRelease = false;

unsigned long lastMoveTime = 0;
const int moveRepeatDelay = 135;

bool rotBtnHeld = false;
unsigned long rotPressStart = 0;
int rotBeforeHold = 0;
const unsigned long PAUSE_HOLD_MS = 1200;

// Forward Declarations
void enterState(GameState nextState);
void startNewGame();
void updateHighScore();
bool pollButtonEdge(int idx);
bool allButtonsReleased();
void handleMenuState();
void handlePlayingState();
void handlePausedState();
void handleGameOverState();
bool move(int dx, int dy);
void rotate();
bool checkCollision(int x, int y, int rot);
int getBlock(int type, int rot, int x, int y);
void lockPiece();
void clearLines();
void spawnPiece();
void drawBlockSize(int x, int y, int size, uint16_t color);
void drawBlock(int x, int y, uint16_t color);
void drawStartMenu();
void drawGameScene(bool pushToScreen);
void drawPauseOverlay();
void drawGameOverScreen();

void setup() {
  Serial.begin(115200);

  pinMode(BTN_LEFT, INPUT_PULLUP);
  pinMode(BTN_RIGHT, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_ROTATE, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);

  prefs.begin("tetris", false);
  highScore = prefs.getInt("best", 0);

  tft.init();
  tft.setRotation(2);

  spr.setColorDepth(8);
  spr.createSprite(SCREEN_W, SCREEN_H);

  randomSeed(esp_random());
  enterState(STATE_MENU);
}

void loop() {
  if (waitingForRelease) {
    if (allButtonsReleased()) {
      delay(25);
      if (allButtonsReleased()) {
        waitingForRelease = false;
        for (int i = 0; i < 4; i++) {
          btnPrevState[i] = false;
        }
      }
    }
  }

  switch (gameState) {
    case STATE_MENU:
      handleMenuState();
      drawStartMenu();
      break;

    case STATE_PLAYING:
      handlePlayingState();
      if (gameState == STATE_PLAYING) {
        drawGameScene(true);
      }
      break;

    case STATE_PAUSED:
      handlePausedState();
      drawPauseOverlay();
      break;

    case STATE_GAMEOVER:
      handleGameOverState();
      drawGameOverScreen();
      break;
  }
}

// --- STATE & INPUT HELPERS ---

void enterState(GameState nextState) {
  gameState = nextState;
  waitingForRelease = true;
  rotBtnHeld = false;
}

bool allButtonsReleased() {
  for (int i = 0; i < 4; i++) {
    if (digitalRead(btnPins[i]) == LOW) return false;
  }
  return true;
}

// Edge-triggered button press detector (idx: 0=LEFT, 1=RIGHT, 2=DOWN, 3=ROTATE)
bool pollButtonEdge(int idx) {
  if (waitingForRelease) return false;

  bool pressed = (digitalRead(btnPins[idx]) == LOW);
  unsigned long now = millis();
  bool triggered = false;

  if (pressed && !btnPrevState[idx] && (now - btnLastEdgeTime[idx] > 45)) {
    triggered = true;
    btnLastEdgeTime[idx] = now;
  }
  btnPrevState[idx] = pressed;
  return triggered;
}

void updateHighScore() {
  if (score > highScore) {
    highScore = score;
    isNewRecord = true;
    prefs.putInt("best", highScore);
  }
}

void startNewGame() {
  for (int y = 0; y < FIELD_H; y++) {
    for (int x = 0; x < FIELD_W; x++) {
      field[y][x] = 0;
    }
  }
  score = 0;
  isNewRecord = false;
  dropInterval = diffBaseSpeed[difficultyIndex];

  nextType = random(0, 7);
  spawnPiece();
  lastDropTime = millis();
  lastMoveTime = millis();

  tone(BUZZER_PIN, 1000, 60);
  enterState(STATE_PLAYING);
}

// --- STATE HANDLERS ---

void handleMenuState() {
  bool leftEdge  = pollButtonEdge(0);
  bool rightEdge = pollButtonEdge(1);
  bool downEdge  = pollButtonEdge(2);
  bool okEdge    = pollButtonEdge(3);

  if (downEdge) {
    startMenuIndex = (startMenuIndex + 1) % 2;
    tone(BUZZER_PIN, 700, 20);
  } else if (leftEdge) {
    if (startMenuIndex == 1) {
      difficultyIndex = (difficultyIndex + 2) % 3;
    } else {
      startMenuIndex = 1;
    }
    tone(BUZZER_PIN, 700, 20);
  } else if (rightEdge) {
    if (startMenuIndex == 1) {
      difficultyIndex = (difficultyIndex + 1) % 3;
    } else {
      startMenuIndex = 1;
    }
    tone(BUZZER_PIN, 700, 20);
  } else if (okEdge) {
    if (startMenuIndex == 0) {
      startNewGame();
    } else {
      difficultyIndex = (difficultyIndex + 1) % 3;
      tone(BUZZER_PIN, 900, 25);
    }
  }
}

void handlePlayingState() {
  unsigned long now = millis();

  // 1. Rotate (short press edge) + Pause menu (hold 1.2s) on BTN_ROTATE (右1)
  if (!waitingForRelease) {
    bool rotPressed = (digitalRead(BTN_ROTATE) == LOW);
    if (rotPressed && !rotBtnHeld) {
      rotBtnHeld = true;
      rotPressStart = now;
      rotBeforeHold = currentRot;
      rotate(); // Instant single rotation on tap (no accidental repeat!)
    } else if (rotPressed && rotBtnHeld) {
      if (now - rotPressStart >= PAUSE_HOLD_MS) {
        // Restore piece rotation from before the long-press hold began
        if (!checkCollision(currentX, currentY, rotBeforeHold)) {
          currentRot = rotBeforeHold;
        }
        pauseMenuIndex = 0; // Default cursor on RESUME
        tone(BUZZER_PIN, 600, 70);
        enterState(STATE_PAUSED);
        return;
      }
    } else {
      rotBtnHeld = false;
    }
  }

  // 2. Slide Left / Slide Right / Fast Drop with repeat
  if (!waitingForRelease && (now - lastMoveTime >= moveRepeatDelay)) {
    if (digitalRead(BTN_LEFT) == LOW) {
      move(-1, 0);
      lastMoveTime = now;
    } else if (digitalRead(BTN_RIGHT) == LOW) {
      move(1, 0);
      lastMoveTime = now;
    } else if (digitalRead(BTN_DOWN) == LOW) {
      if (move(0, 1)) {
        lastDropTime = now;
      } else {
        lastDropTime = 0;
      }
      lastMoveTime = now - 85; // Fast drop every ~50ms
    }
  }

  // 3. Gravity tick
  if (now - lastDropTime > (unsigned long)dropInterval) {
    if (!move(0, 1)) {
      lockPiece();
      clearLines();
      updateHighScore();
      spawnPiece();

      if (checkCollision(currentX, currentY, currentRot)) {
        updateHighScore();
        gameOverMenuIndex = 0;
        tone(BUZZER_PIN, 120, 600);
        enterState(STATE_GAMEOVER);
        return;
      }
    }
    lastDropTime = millis();
  }
}

void handlePausedState() {
  bool upEdge   = pollButtonEdge(0); // 左1: Up
  bool downEdge = pollButtonEdge(1) || pollButtonEdge(2); // 左2 or 左3: Down
  bool okEdge   = pollButtonEdge(3); // 右1: Confirm

  if (upEdge) {
    pauseMenuIndex = (pauseMenuIndex + 2) % 3;
    tone(BUZZER_PIN, 700, 20);
  } else if (downEdge) {
    pauseMenuIndex = (pauseMenuIndex + 1) % 3;
    tone(BUZZER_PIN, 700, 20);
  } else if (okEdge) {
    if (pauseMenuIndex == 0) {
      // RESUME
      lastDropTime = millis();
      tone(BUZZER_PIN, 950, 40);
      enterState(STATE_PLAYING);
    } else if (pauseMenuIndex == 1) {
      // RESTART
      updateHighScore();
      startNewGame();
    } else {
      // END GAME -> MAIN MENU
      updateHighScore();
      startMenuIndex = 0;
      tone(BUZZER_PIN, 500, 60);
      enterState(STATE_MENU);
    }
  }
}

void handleGameOverState() {
  bool toggleEdge = pollButtonEdge(0) || pollButtonEdge(1) || pollButtonEdge(2);
  bool okEdge     = pollButtonEdge(3);

  if (toggleEdge) {
    gameOverMenuIndex = (gameOverMenuIndex + 1) % 2;
    tone(BUZZER_PIN, 700, 20);
  } else if (okEdge) {
    if (gameOverMenuIndex == 0) {
      startNewGame();
    } else {
      startMenuIndex = 0;
      tone(BUZZER_PIN, 500, 50);
      enterState(STATE_MENU);
    }
  }
}

// --- CORE TETRIS LOGIC ---

bool move(int dx, int dy) {
  if (!checkCollision(currentX + dx, currentY + dy, currentRot)) {
    currentX += dx;
    currentY += dy;
    return true;
  }
  return false;
}

void rotate() {
  int nextRot = (currentRot + 1) % 4;
  if (!checkCollision(currentX, currentY, nextRot)) {
    currentRot = nextRot;
    tone(BUZZER_PIN, 800, 20);
  }
}

bool checkCollision(int x, int y, int rot) {
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 4; j++) {
      if (getBlock(currentType, rot, j, i)) {
        int fieldX = x + j;
        int fieldY = y + i;

        if (fieldX < 0 || fieldX >= FIELD_W || fieldY >= FIELD_H) return true;
        if (fieldY >= 0 && field[fieldY][fieldX] != 0) return true;
      }
    }
  }
  return false;
}

int getBlock(int type, int rot, int x, int y) {
  switch (rot) {
    case 0: return figures[type][y][x];
    case 1: return figures[type][3 - x][y];
    case 2: return figures[type][3 - y][3 - x];
    case 3: return figures[type][x][3 - y];
  }
  return 0;
}

void lockPiece() {
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 4; j++) {
      if (getBlock(currentType, currentRot, j, i)) {
        int fieldX = currentX + j;
        int fieldY = currentY + i;
        if (fieldY >= 0) {
          field[fieldY][fieldX] = currentType + 1;
        }
      }
    }
  }
  tone(BUZZER_PIN, 200, 50);
}

void clearLines() {
  int linesCleared = 0;

  for (int y = FIELD_H - 1; y >= 0; y--) {
    bool full = true;
    for (int x = 0; x < FIELD_W; x++) {
      if (field[y][x] == 0) {
        full = false;
        break;
      }
    }

    if (full) {
      for (int k = y; k > 0; k--) {
        for (int x = 0; x < FIELD_W; x++) {
          field[k][x] = field[k - 1][x];
        }
      }
      for (int x = 0; x < FIELD_W; x++) field[0][x] = 0;

      y++;
      linesCleared++;
    }
  }

  if (linesCleared > 0) {
    score += linesCleared * 100;
    int baseSpd = diffBaseSpeed[difficultyIndex];
    int minSpd  = diffMinSpeed[difficultyIndex];
    dropInterval = max(minSpd, baseSpd - (score / 500) * 50);
    tone(BUZZER_PIN, 1500, 200);
  }
}

void spawnPiece() {
  currentType = nextType;
  nextType = random(0, 7);
  currentRot = 0;
  currentX = FIELD_W / 2 - 2;
  currentY = -1;
}

// --- RENDERING ---

void drawBlockSize(int x, int y, int size, uint16_t color) {
  spr.fillRect(x, y, size - 1, size - 1, color);
  spr.drawRect(x, y, size - 1, size - 1, C_WHITE);
  if (size >= 10) {
    spr.drawRect(x + 2, y + 2, size - 5, size - 5, color);
  }
}

void drawBlock(int x, int y, uint16_t color) {
  drawBlockSize(x, y, BLOCK_SIZE, color);
}

void drawStartMenu() {
  spr.fillSprite(C_BLACK);

  // Outer retro arcade frame
  spr.drawRect(4, 4, SCREEN_W - 8, SCREEN_H - 8, C_BORDER);
  spr.drawRect(7, 7, SCREEN_W - 14, SCREEN_H - 14, C_DARKGRAY);

  // Decorative mini tetrominoes row at top
  const int decoTypes[4] = {5, 6, 2, 4}; // T, Z, L, S
  const int decoX[4]     = {26, 78, 130, 180};
  for (int p = 0; p < 4; p++) {
    int t = decoTypes[p];
    for (int r = 0; r < 2; r++) {
      for (int c = 0; c < 3; c++) {
        if (figures[t][r][c]) {
          drawBlockSize(decoX[p] + c * 11, 22 + r * 11, 11, colors[t + 1]);
        }
      }
    }
  }

  // Title + drop shadow
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(C_BLUE, C_BLACK);
  spr.drawString("TETRIS", SCREEN_W / 2 + 2, 74, 4);
  spr.setTextColor(C_CYAN, C_BLACK);
  spr.drawString("TETRIS", SCREEN_W / 2, 72, 4);

  spr.setTextColor(C_YELLOW, C_BLACK);
  spr.drawString("ESP32 ARCADE", SCREEN_W / 2, 100, 2);

  // High Score Panel
  spr.fillRect(28, 118, 184, 56, C_DARKGRAY);
  spr.drawRect(28, 118, 184, 56, C_GRAY);
  spr.setTextColor(C_ORANGE, C_DARKGRAY);
  spr.drawString("HIGH SCORE", SCREEN_W / 2, 131, 2);
  spr.setTextColor(C_WHITE, C_DARKGRAY);
  spr.drawString(String(highScore), SCREEN_W / 2, 156, 4);

  // Menu Option 0: START GAME
  if (startMenuIndex == 0) {
    spr.fillRect(24, 190, 192, 32, C_NAVY);
    spr.drawRect(24, 190, 192, 32, C_YELLOW);
    spr.setTextColor(C_YELLOW, C_NAVY);
    spr.drawString("> START GAME <", SCREEN_W / 2, 206, 2);
  } else {
    spr.drawRect(24, 190, 192, 32, C_GRAY);
    spr.setTextColor(C_WHITE, C_BLACK);
    spr.drawString("START GAME", SCREEN_W / 2, 206, 2);
  }

  // Menu Option 1: SPEED / DIFFICULTY
  String spdStr = String("SPEED: < ") + diffNames[difficultyIndex] + " >";
  uint16_t spdColor = diffColors[difficultyIndex];
  if (startMenuIndex == 1) {
    spr.fillRect(24, 232, 192, 32, C_NAVY);
    spr.drawRect(24, 232, 192, 32, C_YELLOW);
    spr.setTextColor(spdColor, C_NAVY);
    spr.drawString(spdStr, SCREEN_W / 2, 248, 2);
  } else {
    spr.drawRect(24, 232, 192, 32, C_GRAY);
    spr.setTextColor(spdColor, C_BLACK);
    spr.drawString(spdStr, SCREEN_W / 2, 248, 2);
  }

  // Bottom Button Hints
  spr.setTextColor(C_GRAY, C_BLACK);
  spr.drawString("L3:SELECT  L1/L2:LEVEL  R1:OK", SCREEN_W / 2, 294, 1);

  spr.pushSprite(0, 0);
}

void drawGameScene(bool pushToScreen) {
  spr.fillSprite(C_BLACK);

  // Right UI Sidebar
  spr.fillRect(UI_X, 0, UI_W, SCREEN_H, C_DARKGRAY);
  spr.drawRect(UI_X, 0, UI_W, SCREEN_H, C_GRAY);

  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(C_WHITE, C_DARKGRAY);
  spr.drawString("NEXT", UI_X + UI_W / 2, 22, 2);
  spr.drawRect(UI_X + 8, 34, UI_W - 16, 66, C_WHITE);

  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 4; j++) {
      if (figures[nextType][i][j]) {
        drawBlock(NEXT_X + j * BLOCK_SIZE, NEXT_Y + i * BLOCK_SIZE, colors[nextType + 1]);
      }
    }
  }

  // Current Score
  spr.setTextColor(C_WHITE, C_DARKGRAY);
  spr.drawString("SCORE", UI_X + UI_W / 2, 120, 2);
  spr.drawString(String(score), UI_X + UI_W / 2, 146, 4);

  // Persistent High Score
  spr.setTextColor(C_ORANGE, C_DARKGRAY);
  spr.drawString("BEST", UI_X + UI_W / 2, 182, 2);
  spr.setTextColor(C_WHITE, C_DARKGRAY);
  spr.drawString(String(highScore), UI_X + UI_W / 2, 202, 2);

  // Difficulty Badge
  spr.setTextColor(diffColors[difficultyIndex], C_DARKGRAY);
  spr.drawString(diffNames[difficultyIndex], UI_X + UI_W / 2, 236, 2);

  // Bottom Sidebar: Hold-R1 Pause Indicator / Progress Bar
  unsigned long heldMs = (rotBtnHeld && gameState == STATE_PLAYING) ? (millis() - rotPressStart) : 0;
  if (heldMs >= 200) {
    spr.setTextColor(C_YELLOW, C_DARKGRAY);
    spr.drawString("PAUSING", UI_X + UI_W / 2, 276, 1);

    int barW = UI_W - 16;
    int fillW = (int)((min(heldMs, PAUSE_HOLD_MS) - 200) * barW / (PAUSE_HOLD_MS - 200));
    spr.drawRect(UI_X + 8, 288, barW, 12, C_WHITE);
    if (fillW > 2) {
      spr.fillRect(UI_X + 9, 289, min(fillW, barW - 2), 10, C_YELLOW);
    }
  } else {
    spr.setTextColor(C_GRAY, C_DARKGRAY);
    spr.drawString("HOLD R1", UI_X + UI_W / 2, 282, 1);
    spr.drawString("TO PAUSE", UI_X + UI_W / 2, 296, 1);
  }

  // Playfield Border & Cells
  spr.drawRect(OFFSET_X - 2, OFFSET_Y - 2, FIELD_W * BLOCK_SIZE + 4, FIELD_H * BLOCK_SIZE + 4, C_BORDER);

  for (int y = 0; y < FIELD_H; y++) {
    for (int x = 0; x < FIELD_W; x++) {
      if (field[y][x] != 0) {
        drawBlock(OFFSET_X + x * BLOCK_SIZE, OFFSET_Y + y * BLOCK_SIZE, colors[field[y][x]]);
      } else {
        spr.drawPixel(OFFSET_X + x * BLOCK_SIZE + BLOCK_SIZE / 2, OFFSET_Y + y * BLOCK_SIZE + BLOCK_SIZE / 2, C_GRID);
      }
    }
  }

  // Active Falling Piece
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 4; j++) {
      if (getBlock(currentType, currentRot, j, i)) {
        int drawX = OFFSET_X + (currentX + j) * BLOCK_SIZE;
        int drawY = OFFSET_Y + (currentY + i) * BLOCK_SIZE;
        if (drawY >= OFFSET_Y) {
          drawBlock(drawX, drawY, colors[currentType + 1]);
        }
      }
    }
  }

  if (pushToScreen) {
    spr.pushSprite(0, 0);
  }
}

void drawPauseOverlay() {
  // Draw frozen game board in background
  drawGameScene(false);

  // Modal Dialog Box
  int mx = 24, my = 58, mw = 192, mh = 204;
  spr.fillRect(mx, my, mw, mh, C_BLACK);
  spr.drawRect(mx, my, mw, mh, C_CYAN);
  spr.drawRect(mx + 3, my + 3, mw - 6, mh - 6, C_DARKGRAY);

  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(C_YELLOW, C_BLACK);
  spr.drawString("PAUSED", SCREEN_W / 2, my + 28, 4);

  const char* pauseItems[3] = {"RESUME", "RESTART", "MAIN MENU"};
  for (int i = 0; i < 3; i++) {
    int iy = my + 60 + i * 36;
    if (pauseMenuIndex == i) {
      spr.fillRect(mx + 16, iy, mw - 32, 28, C_NAVY);
      spr.drawRect(mx + 16, iy, mw - 32, 28, C_YELLOW);
      spr.setTextColor(C_YELLOW, C_NAVY);
      spr.drawString(String("> ") + pauseItems[i] + " <", SCREEN_W / 2, iy + 14, 2);
    } else {
      spr.drawRect(mx + 16, iy, mw - 32, 28, C_GRAY);
      spr.setTextColor(C_WHITE, C_BLACK);
      spr.drawString(pauseItems[i], SCREEN_W / 2, iy + 14, 2);
    }
  }

  spr.setTextColor(C_GRAY, C_BLACK);
  spr.drawString("L1-L3:SELECT   R1:OK", SCREEN_W / 2, my + mh - 16, 1);

  spr.pushSprite(0, 0);
}

void drawGameOverScreen() {
  spr.fillSprite(C_BLACK);
  spr.drawRect(4, 4, SCREEN_W - 8, SCREEN_H - 8, C_RED);

  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(C_RED, C_BLACK);
  spr.drawString("GAME OVER", SCREEN_W / 2, 48, 4);

  if (isNewRecord && ((millis() / 350) % 2 == 0)) {
    spr.setTextColor(C_YELLOW, C_BLACK);
    spr.drawString("* NEW RECORD! *", SCREEN_W / 2, 82, 2);
  }

  // Score Summary Card
  spr.fillRect(28, 100, 184, 86, C_DARKGRAY);
  spr.drawRect(28, 100, 184, 86, C_GRAY);
  spr.setTextColor(C_GRAY, C_DARKGRAY);
  spr.drawString("FINAL SCORE", SCREEN_W / 2, 115, 2);
  spr.setTextColor(C_WHITE, C_DARKGRAY);
  spr.drawString(String(score), SCREEN_W / 2, 142, 4);
  spr.setTextColor(C_ORANGE, C_DARKGRAY);
  spr.drawString(String("BEST: ") + String(highScore), SCREEN_W / 2, 171, 2);

  // Action Buttons: PLAY AGAIN / MAIN MENU
  const char* overItems[2] = {"PLAY AGAIN", "MAIN MENU"};
  for (int i = 0; i < 2; i++) {
    int iy = 204 + i * 38;
    if (gameOverMenuIndex == i) {
      spr.fillRect(32, iy, 176, 30, C_NAVY);
      spr.drawRect(32, iy, 176, 30, C_YELLOW);
      spr.setTextColor(C_YELLOW, C_NAVY);
      spr.drawString(String("> ") + overItems[i] + " <", SCREEN_W / 2, iy + 15, 2);
    } else {
      spr.drawRect(32, iy, 176, 30, C_GRAY);
      spr.setTextColor(C_WHITE, C_BLACK);
      spr.drawString(overItems[i], SCREEN_W / 2, iy + 15, 2);
    }
  }

  spr.setTextColor(C_GRAY, C_BLACK);
  spr.drawString("L1-L3:SELECT   R1:OK", SCREEN_W / 2, 296, 1);

  spr.pushSprite(0, 0);
}
