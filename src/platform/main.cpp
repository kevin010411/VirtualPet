#include "resources/AssetResources.h"
#include "platform/BoardConfig.h"
#include "platform/Recovery.h"
#include "platform/ButtonInput.h"
#include "platform/CalibratedST7735.h"
#include "platform/McuPower.h"
#include "platform/RtcClock.h"
#include "platform/SessionClock.h"
#include "platform/PowerController.h"
#include "platform/VoltageMonitor.h"
#include "controller/Game.h"
#include "appearance/SdAppearanceLoader.h"
#include "pet/Pet.h"
#include "display/Renderer.h"
#include "display/FrameTiming.h"
#include "pet/PetStorage.h"
#include "common/AppProfile.h"
#include "common/FirmwareRandom.h"
#include "platform/BootSeed.h"
#include <SdFat.h>
#if ENABLE_SD_BENCHMARK
#include "platform/SdBenchmark.h"
#endif

// 建立 TFT 顯示物件
SPIClass SPI_2(PB15, BoardConfig::TftRstPin, PB13);
// TFT reset is sequenced explicitly during startup and recovery. Passing -1
// prevents Adafruit_SPITFT::initSPI() from repeating another 400 ms reset.
CalibratedST7735 tft(&SPI_2, BoardConfig::TftCsPin, BoardConfig::TftDcPin, -1);

SdFat SD;
Pet pet;
PetStorage petStorage(&SD);
AssetResources resources(&SD);
Renderer renderer(&tft, resources, &SPI_2);
SdAppearanceLoader appearanceLoader(&SD);
Game game(pet, petStorage, renderer, resources, appearanceLoader);
#if defined(HAL_EXTI_MODULE_DISABLED)
ButtonInput buttons;
#else
ButtonInput buttons(
    BoardConfig::PreviousCommandButtonPin,
    BoardConfig::NextCommandButtonPin,
    BoardConfig::ConfirmCommandButtonPin);
#endif

// =========================
// Low battery / PVD 設定
// =========================
static bool g_sdReady = false;
static bool recoveryShown = false;
// Renode's boot probe reads this symbol once. Runtime input and sleep use Game::isReady().
static volatile bool g_gameReady = false;
static bool g_rtcReady = false;
static SessionClock sessionClock;
static PowerController powerController;
static VoltageMonitor voltageMonitor;

static const uint8_t kBacklightNormal = 255;
static const uint8_t kBacklightDimmed = 128;
static const uint8_t kBacklightCritical = 26;
static const uint8_t kBacklightRampStep = 10;
static const unsigned long kBacklightRampIntervalMs = 20;
static uint8_t g_backlightBrightness = 0;
static uint8_t g_backlightTarget = 0;
static unsigned long g_lastBacklightRampAt = 0;
static bool g_restoreBacklightAfterRender = false;

static const unsigned long kStartupPowerSettleMs = 200;
static const unsigned long kTftStartupResetLowMs = 120;
static const unsigned long kTftStartupResetHighMs = 120;

#if ENABLE_SD_BENCHMARK
static bool g_sdBenchmarkMode = false;
#endif

#if ENABLE_BOOT_WAKE_TIMING
struct StartupTiming {
  unsigned long startedAt = 0;
  unsigned long powerSettleMs = 0;
  unsigned long sdInitMs = 0;
  unsigned long tftInitMs = 0;
  unsigned long gamePrepareMs = 0;
  unsigned long gameRenderMs = 0;
  unsigned long gameSetupMs = 0;
  unsigned long startupReadyMs = 0;
  bool written = false;
};

static StartupTiming g_startupTiming;

struct WakeTiming {
  unsigned long detectedAt = 0;
  unsigned long displayOnMs = 0;
  unsigned long firstPwmMs = 0;
  unsigned long targetPwmMs = 0;
  unsigned long nonButtonReturns = 0;
  unsigned long buttonAttempts = 0;
  uint8_t target = 0;
  bool active = false;
  bool firstPwmRecorded = false;
  bool complete = false;
};

static WakeTiming g_wakeTiming;

static void writeWakeTiming() {
  g_wakeTiming.active = false;
  File file = SD.open("/wake_timing.csv", O_WRONLY | O_CREAT | O_APPEND);
  if (!file) return;

  constexpr char header[] = "display_on_ms,first_pwm_ms,target_pwm_ms,target_pwm,non_button_returns,button_attempts\n";
  if (file.fileSize() == 0 && file.print(header) != sizeof(header) - 1) {
    file.close();
    return;
  }
  const unsigned long values[] = {
      g_wakeTiming.displayOnMs, g_wakeTiming.firstPwmMs, g_wakeTiming.targetPwmMs,
      g_wakeTiming.target, g_wakeTiming.nonButtonReturns, g_wakeTiming.buttonAttempts};
  const char *separator = "";
  for (const unsigned long value : values) {
    file.print(separator);
    file.print(value);
    separator = ",";
  }
  file.print('\n');
  file.close();
}

static void writeStartupTiming(unsigned long firstFrameMs) {
  if (g_startupTiming.written) return;

  g_startupTiming.written = true;
  File file = SD.open("/boot_timing.txt", O_WRONLY | O_CREAT | O_TRUNC);
  if (!file) return;

  const struct
  {
    const char *key;
    unsigned long value;
  } fields[] = {
      {"power_settle_ms=", g_startupTiming.powerSettleMs},
      {"sd_init_ms=", g_startupTiming.sdInitMs},
      {"tft_init_ms=", g_startupTiming.tftInitMs},
      {"game_prepare_ms=", g_startupTiming.gamePrepareMs},
      {"game_render_ms=", g_startupTiming.gameRenderMs},
      {"game_setup_ms=", g_startupTiming.gameSetupMs},
      {"startup_ready_ms=", g_startupTiming.startupReadyMs},
      {"first_frame_ms=", firstFrameMs},
      {"core_clock_hz=", SystemCoreClock}};
  for (const auto &field : fields) {
    file.print(field.key);
    file.print(field.value);
    file.print('\n');
  }
  file.close();
}
#endif

static uint8_t brightnessForVoltageState(VoltageState state) {
  if (state == VoltageState::Critical) return kBacklightCritical;
  return state == VoltageState::Dimmed ? kBacklightDimmed : kBacklightNormal;
}

static void writeBacklightPwm(uint8_t brightness) {
  if (brightness == 0) {
#if defined(PLATFORM_MCU_GD32F103CBT6) && PLATFORM_MCU_GD32F103CBT6
    analogWrite(BoardConfig::TftBacklightPin, 0);
#else
    if (RCC->APB2ENR & RCC_APB2ENR_TIM1EN) TIM1->CR1 = 0;
#endif
    pinMode(BoardConfig::TftBacklightPin, OUTPUT);
    digitalWrite(BoardConfig::TftBacklightPin, LOW);
    return;
  }
#if defined(PLATFORM_MCU_GD32F103CBT6) && PLATFORM_MCU_GD32F103CBT6
  analogWrite(BoardConfig::TftBacklightPin, brightness);
#else
  static_assert(BoardConfig::TftBacklightPin == PA9, "Backlight PWM uses TIM1 channel 2 on PA9.");
  const uint32_t compare = (1000U * brightness + 127) / 255;
  if (!(TIM1->CR1 & TIM_CR1_CEN)) {
    __HAL_RCC_TIM1_CLK_ENABLE();
    uint32_t timerHz = HAL_RCC_GetPCLK2Freq();
    if (RCC->CFGR & RCC_CFGR_PPRE2_2) timerHz *= 2;
    TIM1->PSC = timerHz / 1000000 - 1;
    TIM1->ARR = 999; // Arduino analogWrite uses a 1 kHz PWM period.
    TIM1->CCMR1 = TIM_CCMR1_OC2M_2 | TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2PE;
    TIM1->CCER = TIM_CCER_CC2E;
    TIM1->BDTR = TIM_BDTR_MOE;
    TIM1->CCR2 = compare;
    TIM1->EGR = TIM_EGR_UG;
    TIM1->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
    pin_function(PA_9, STM_PIN_DATA(STM_MODE_AF_PP, GPIO_NOPULL, AFIO_NONE));
    return;
  }
  TIM1->CCR2 = compare;
#endif
}

static void setBacklightImmediate(uint8_t brightness) {
  g_backlightBrightness = brightness;
  g_backlightTarget = brightness;
  writeBacklightPwm(brightness);
}

static void setBacklightTarget(uint8_t brightness) {
  if (brightness < g_backlightBrightness) setBacklightImmediate(brightness);
  else g_backlightTarget = brightness;
}

static void updateBacklightRamp(unsigned long now) {
  if (g_restoreBacklightAfterRender || g_backlightBrightness >= g_backlightTarget ||
      now - g_lastBacklightRampAt < kBacklightRampIntervalMs) return;

  g_lastBacklightRampAt = now;
  const uint8_t remaining = g_backlightTarget - g_backlightBrightness;
  g_backlightBrightness += remaining > kBacklightRampStep ? kBacklightRampStep : remaining;
  writeBacklightPwm(g_backlightBrightness);
#if ENABLE_BOOT_WAKE_TIMING
  if (g_wakeTiming.active && !g_wakeTiming.complete) {
    const unsigned long elapsed = millis() - g_wakeTiming.detectedAt;
    if (!g_wakeTiming.firstPwmRecorded) {
      g_wakeTiming.firstPwmMs = elapsed;
      g_wakeTiming.firstPwmRecorded = true;
    }
    if (g_backlightBrightness == g_backlightTarget) {
      g_wakeTiming.targetPwmMs = elapsed;
      g_wakeTiming.target = g_backlightTarget;
      g_wakeTiming.complete = true;
    }
  }
#endif
}

static uint8_t desiredBacklight(unsigned long now);

static void showSdInitError() {
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(true);
  tft.setTextColor(ST77XX_RED);
  tft.setTextSize(1);
  tft.setCursor(0, 0);
  tft.print(voltageMonitor.isCritical() ? "Low battery" : "SD init error");
  setBacklightTarget(desiredBacklight(millis()));
}

bool g_isSleeping = false;
#if FIRMWARE_MUTE
static void updateButtonBeep(unsigned long) {}
static void playButtonBeep() {}
static void playCheatStageDaysBeep() {}
#else
static bool g_buttonBeepActive = false, repeatBeep = false;
void playButtonBeep();
static unsigned long g_buttonBeepStartedAt = 0;

static void updateButtonBeep(unsigned long now) {
#if ENABLE_SEQUENCE_AUDIO
  if (game.audioActive()) { repeatBeep = g_buttonBeepActive = false; return; }
#endif
  if (repeatBeep && now - g_buttonBeepStartedAt >= 100) { playButtonBeep(); return; }
  if (g_buttonBeepActive && now - g_buttonBeepStartedAt >= 35) {
    digitalWrite(BoardConfig::buzzerPin, LOW);
    g_buttonBeepActive = false;
  }
}

void playButtonBeep() {
  repeatBeep = false;
#if ENABLE_SEQUENCE_AUDIO
  if (game.audioActive()) return;
#endif
  digitalWrite(BoardConfig::buzzerPin, HIGH);
  g_buttonBeepStartedAt = millis();
  g_buttonBeepActive = true;
}

void playCheatStageDaysBeep() {
  playButtonBeep();
  repeatBeep = g_buttonBeepActive;
}
#endif

static uint8_t desiredBacklight(unsigned long now) {
  return powerController.brightness(now, brightnessForVoltageState(voltageMonitor.state()));
}

static void updateBacklightAfterRender(unsigned long now) {
  if (g_restoreBacklightAfterRender && (!game.hasPendingTime() || game.hasTransientAnimation()))
    g_restoreBacklightAfterRender = false;
  setBacklightTarget(g_restoreBacklightAfterRender ? 0 : desiredBacklight(now));
  updateBacklightRamp(now);
}

void noteInteraction(unsigned long now = millis()) {
  powerController.interact(now);
}

static void synchronizeGameTime(bool waking = false) {
  uint32_t rtcSeconds = 0, epoch = 0;
  g_rtcReady = RtcClock::pollSeconds(rtcSeconds, epoch);
  while (waking && !g_rtcReady && tft.wakeDelayPending()) {
    __WFI();
    g_rtcReady = RtcClock::pollSeconds(rtcSeconds, epoch);
  }
  const uint32_t seconds = sessionClock.update(millis(), g_rtcReady, rtcSeconds, epoch);
  if (!voltageMonitor.isCritical()) game.synchronizeTime(seconds);
}

static bool confirmVoltageRecoveredFromCritical() {
  const unsigned long recoveredSince = millis();
  while (millis() - recoveredSince < VoltageMonitor::kRecoveryConfirmMs) {
    delay(VoltageMonitor::kSampleIntervalMs);
    if (McuPower::sampleVoltage() == VoltageState::Critical) return false;
  }

  return true;
}

static void clearPanelPixels() { tft.fillScreen(ST77XX_BLACK); }

void enterSleep() {
  const bool deadBeforeSleep = game.isDead();
  uint32_t lastWake = buttons.wakeGeneration();
  if (g_isSleeping || !g_rtcReady) return;

#if ENABLE_BOOT_WAKE_TIMING
  g_wakeTiming = {};
  unsigned long buttonDetectedAt = 0;
#endif
  game.stopPlaybackForSleep();
  g_isSleeping = true;
  buttons.clearFlags();
  setBacklightImmediate(0);
  digitalWrite(BoardConfig::buzzerPin, LOW);
#if !FIRMWARE_MUTE
  repeatBeep = g_buttonBeepActive = false;
#endif

  tft.enableDisplay(false);
  tft.enableSleep(true);
  delay(120);
  digitalWrite(PA3, HIGH); // Active-low board indicator off.
  digitalWrite(BoardConfig::TftCsPin, HIGH);
  digitalWrite(BoardConfig::SdCsPin, HIGH);

  while (true) {
    Recovery::progress();
    McuPower::sleepIfIdle(
        [](uint32_t generation) { return !buttons.isHeld() && buttons.wakeGeneration() == generation; },
        lastWake);
    const uint32_t currentWake = buttons.wakeGeneration();
    const bool buttonWake = currentWake != lastWake || buttons.isHeld();
    lastWake = currentWake;
    if (!buttonWake) {
#if ENABLE_BOOT_WAKE_TIMING
      ++g_wakeTiming.nonButtonReturns;
#endif
      continue; // Pending non-button IRQs must not reveal the screen.
    }

#if ENABLE_BOOT_WAKE_TIMING
    buttonDetectedAt = millis();
    ++g_wakeTiming.buttonAttempts;
#endif
    // Consume the button that woke the MCU. It must not execute a game action.
    buttons.clearFlags();

    const VoltageMonitor::WakeResult wake = voltageMonitor.observeWake(McuPower::sampleVoltage());
    if (wake == VoltageMonitor::WakeResult::Retry) {
      if (buttons.isHeld()) delay(VoltageMonitor::kSampleIntervalMs);
      continue;
    }

    if (wake == VoltageMonitor::WakeResult::ConfirmRecovery) {
      // Keep the screen dark while checking that voltage has recovered.
      if (!confirmVoltageRecoveredFromCritical()) continue;

      const VoltageState recoveredSample = McuPower::sampleVoltage();
      if (!voltageMonitor.completeWakeRecovery(recoveredSample, millis())) continue;
      game.endBatteryAnimation();
    }
    break;
  }

  tft.beginWake();
  RtcClock::requestSynchronization();
  if (game.isReady())
    synchronizeGameTime(true);
  if (deadBeforeSleep && !voltageMonitor.isCritical() && game.isDead() && game.isReady()) {
    game.OnDeathKey();
    buttons.clearFlags();
  }

  // ST7735 GRAM is not guaranteed to remain intact while sleeping, especially
  // near the low-voltage threshold. Rebuild all pixels before display-on.
  if (!game.isReady()) { clearPanelPixels(); recoveryShown = false; }
  if (!g_sdReady)
    showSdInitError();
  else if (!game.isReady())
    game.finish_setup_game(); // Repaint the original fatal or startup diagnostic.
  else
    game.redrawAllNow(clearPanelPixels);
  setBacklightImmediate(0);
  tft.waitUntilWritable(); // DISPON bypasses startWrite() on paths without a redraw.
  tft.enableDisplay(true);
#if ENABLE_BOOT_WAKE_TIMING
  if (g_sdReady && game.isReady()) {
    g_wakeTiming.detectedAt = buttonDetectedAt;
    g_wakeTiming.displayOnMs = millis() - buttonDetectedAt;
    g_wakeTiming.active = true;
  }
#endif

  noteInteraction(millis());
  g_restoreBacklightAfterRender = true;
  g_isSleeping = false;
  // The synchronous wake redraw is already complete. Apply the same catch-up
  // guard here so the first ramp step need not wait for another animation frame.
  if (g_rtcReady) updateBacklightAfterRender(millis());
}

void onPreviousButton() {
  game.OnRightKey();
  noteInteraction();
}

void onNextButton() {
  game.OnLeftKey();
  noteInteraction();
}

void onConfirmButton() {
  game.OnConfirmKey();
  noteInteraction();
}

void onConfirmHold() {
  game.OnReturnHome();
  noteInteraction();
}

static void beginTftReset() {
  setBacklightImmediate(0);
  pinMode(BoardConfig::TftRstPin, OUTPUT);
  digitalWrite(BoardConfig::TftRstPin, HIGH);
  delay(10);
  digitalWrite(BoardConfig::TftRstPin, LOW);
}

static void clearTft() {
  clearPanelPixels();
  tft.setTextColor(ST77XX_RED);
}

static void finishTftStartupReset(unsigned long resetLowStartedAt) {
  const unsigned long elapsedLow = millis() - resetLowStartedAt;
  if (elapsedLow < kTftStartupResetLowMs)
    delay(kTftStartupResetLowMs - elapsedLow);

  digitalWrite(BoardConfig::TftRstPin, HIGH);
  delay(kTftStartupResetHighMs);
}

static void restartTftFromCheatMode() {
  noteInteraction();
  beginTftReset();
  delay(200);
  digitalWrite(BoardConfig::TftRstPin, HIGH);
  delay(200);
#if defined(C8_FIXED_PANEL) || defined(PLATFORM_MCU_GD32F103CBT6)
  tft.beginStartup(millis());
  while (!tft.advanceStartup(millis())) __WFI();
  tft.setDisplayOffset(BoardConfig::TftColOffset, BoardConfig::TftRowOffset);
#else
  tft.initR(BoardConfig::TftInitTab);
  tft.setSPISpeed(BoardConfig::TftSpiHz);
  tft.setDisplayOffset(BoardConfig::TftColOffset, BoardConfig::TftRowOffset);
  tft.setRotation(0);
#endif
  clearTft();
  game.redrawAllNow();
  synchronizeGameTime();
  setBacklightTarget(desiredBacklight(millis()));
}

static void resetPetFromCheatMode() {
  noteInteraction();
  setBacklightImmediate(0);
  game.resetPet();
  buttons.clearFlags();
  synchronizeGameTime();
  setBacklightTarget(desiredBacklight(millis()));
}

static void enterLowBatteryMode() {
  buttons.clearFlags();
  setBacklightTarget(kBacklightCritical);
  if (game.isReady()) game.enterLowBattery();
}

static void leaveLowBatteryMode(unsigned long now) {
  buttons.clearFlags();
  game.endBatteryAnimation();
  noteInteraction(now);
  if (!g_restoreBacklightAfterRender)
    setBacklightTarget(desiredBacklight(now));
}

static void applyVoltageTransition(VoltageState previousState, unsigned long now) {
  const VoltageState nextState = voltageMonitor.state();
  if (previousState == nextState) return;

  if (!g_restoreBacklightAfterRender)
    setBacklightTarget(desiredBacklight(now));

  if (nextState == VoltageState::Critical) enterLowBatteryMode();
  else if (previousState == VoltageState::Critical) leaveLowBatteryMode(now);
}

static void updateVoltageState(unsigned long now) {
  if (voltageMonitor.sampleDue(now)) {
    const VoltageState previousState = voltageMonitor.state();
    voltageMonitor.observe(now, McuPower::sampleVoltage());
    applyVoltageTransition(previousState, now);
  }

  if (!voltageMonitor.isCritical()) return;

  game.updateBatteryAnimation(now);
  if (voltageMonitor.shouldStop(now))
    enterSleep();
}

static void revealStartupBackground() {
  synchronizeGameTime();
  setBacklightImmediate(kBacklightNormal);
}

void setup() {
  const auto recovery = Recovery::begin();
  if (recovery == Recovery::Request::Separate) petStorage.requestSeparateStart();
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming = StartupTiming{};
  g_startupTiming.startedAt = millis();
  const unsigned long powerSettleStartedAt = millis();
#endif
  delay(kStartupPowerSettleMs);
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.powerSettleMs = millis() - powerSettleStartedAt;
#endif

  FirmwareRandom::seed(BootSeed::read());

  SPI.begin();   // SPI1
  SPI_2.begin(); // SPI2

  // Keep MCU initialization inside the first TFT reset-low period so the
  // hardware reset remains stable without adding it again to the critical path.
  pinMode(BoardConfig::TftBacklightPin, OUTPUT);
  setBacklightImmediate(0);
  pinMode(BoardConfig::buzzerPin, OUTPUT);
  digitalWrite(BoardConfig::buzzerPin, LOW);
  beginTftReset();
  pinMode(PA3, OUTPUT);
  digitalWrite(PA3, HIGH);
  const unsigned long tftResetLowStartedAt = millis();

  // 初始化 low battery 偵測
  McuPower::beginVoltageDetector();

  buttons.begin();
  buttons.clearFlags();

#if ENABLE_SD_BENCHMARK
  g_sdBenchmarkMode = digitalRead(BoardConfig::PreviousCommandButtonPin) == LOW &&
                      digitalRead(BoardConfig::ConfirmCommandButtonPin) == LOW;
#endif
#if ENABLE_BOOT_WAKE_TIMING
  const unsigned long tftInitStartedAt = millis();
#endif
  finishTftStartupReset(tftResetLowStartedAt);
  tft.beginStartup(millis());
  tft.setSPISpeed(BoardConfig::TftSpiHz);

  // The controller must finish software reset before Sleep Out. Start the
  // 500 ms Sleep Out window first, then fill it with SD and game preparation.
  while (!tft.startupWorkWindowOpen()) {
    tft.advanceStartup(millis());
    delay(1);
  }

#if ENABLE_BOOT_WAKE_TIMING
  const unsigned long sdInitStartedAt = millis();
#endif
  RtcClock::startAsynchronously();
  synchronizeGameTime();
#if ENABLE_SD_BENCHMARK
  const uint32_t sdBeginStartedUs = micros();
#endif
  const bool lowAtBoot = McuPower::sampleVoltage() == VoltageState::Critical;
  const bool sdStarted = !lowAtBoot && recovery != Recovery::Request::Safe && Recovery::mount();
#if ENABLE_SD_BENCHMARK
  const uint32_t sdBeginUs = micros() - sdBeginStartedUs;
#endif
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.sdInitMs = millis() - sdInitStartedAt;
#endif
  if (sdStarted) g_sdReady = true;
#if ENABLE_BOOT_WAKE_TIMING
  const unsigned long sessionStartedAt = millis();
#endif
#if ENABLE_SD_BENCHMARK
  const bool gamePrepared = sdStarted && !g_sdBenchmarkMode && game.prepare_game();
#else
  const bool gamePrepared = sdStarted && game.prepare_game();
#endif
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.gamePrepareMs = millis() - sessionStartedAt;
#endif
  while (!tft.advanceStartup(millis()) && !tft.startupDisplayOn()) {
    if (!g_rtcReady) synchronizeGameTime();
    __WFI();
  }
  tft.setDisplayOffset(BoardConfig::TftColOffset, BoardConfig::TftRowOffset);
  tft.setTextColor(ST77XX_RED);
  if (!sdStarted) {
    if (lowAtBoot) voltageMonitor.begin(millis(), VoltageState::Critical);
    showSdInitError();
    if (lowAtBoot) setBacklightImmediate(kBacklightCritical);
    noteInteraction();
    return;
  }
#if ENABLE_SD_BENCHMARK
  if (g_sdBenchmarkMode) {
    clearPanelPixels();
    setBacklightImmediate(kBacklightNormal);
    runSdBenchmark(SD, tft, sdBeginUs);
    return;
  }
#endif
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.gameSetupMs = g_startupTiming.gamePrepareMs;
  g_startupTiming.tftInitMs = tft.startupReadyAt() - tftInitStartedAt;
  const unsigned long gameFinishStartedAt = millis();
#endif
  // A composed layout starts with an opaque panel-sized image. Keep GRAM
  // hidden until it is painted. Other startup paths still need a black base.
  uint8_t layoutId;
  bool fullScreen;
  const bool opaqueLayout = gamePrepared && renderer.currentLayoutId(layoutId, &fullScreen) && !fullScreen;
  if (!opaqueLayout) {
    clearPanelPixels();
    synchronizeGameTime();
  }
  // For an opaque layout, revealStartupBackground captures the session clock
  // after the panel delay, before finish_setup_game starts the pet clock.
  g_gameReady = gamePrepared && game.finish_setup_game(opaqueLayout ? revealStartupBackground : nullptr);
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.gameRenderMs = millis() - gameFinishStartedAt;
  g_startupTiming.gameSetupMs += g_startupTiming.gameRenderMs;
#endif
  if (!g_gameReady) {
    if (!gamePrepared) game.finish_setup_game();
    else if (opaqueLayout) {
      if (g_backlightBrightness) setBacklightImmediate(0);
      clearPanelPixels();
      renderer.showResourceError();
    }
    // finish_setup_game() renders a concise resource error for a failed
    // runtime load, but the normal backlight target is only applied after a
    // successful boot.  Reveal that error instead of leaving a black screen.
    setBacklightImmediate(kBacklightNormal);
    noteInteraction();
    return;
  }
  if (g_backlightBrightness != kBacklightNormal) setBacklightImmediate(kBacklightNormal);
  const unsigned long now = millis();
  const VoltageState previousState = voltageMonitor.state();
  voltageMonitor.begin(now, McuPower::sampleVoltage());
  if (voltageMonitor.state() != VoltageState::Normal)
    applyVoltageTransition(previousState, now);
  else
    setBacklightTarget(kBacklightNormal);

  game.startStartupAnimation();
  buttons.clearFlags();
  noteInteraction();
#if ENABLE_BOOT_WAKE_TIMING
  g_startupTiming.startupReadyMs = millis() - g_startupTiming.startedAt;
#endif
}

void loop() {
  Recovery::progress();
#if ENABLE_SD_BENCHMARK
  if (g_sdBenchmarkMode) return delay(25);
#endif
  const unsigned long now = millis();
  updateButtonBeep(now);
  updateVoltageState(now);
  const bool ready = g_sdReady && game.isReady();
  if (voltageMonitor.isCritical()) {
    if (ready) synchronizeGameTime();
    __WFI();
    return;
  }
  CheatButtonEvent buttonEvent = CheatButtonEvent::None;
  const bool deadBeforeTime = game.isDead();
  if (ready) synchronizeGameTime();
  const bool dead = game.isDead();
  if (!deadBeforeTime && dead) buttons.clearFlags();
  if (ready && game.isReady()) {
    if (dead) {
      if (buttons.takeDeathPress()) {
        noteInteraction();
        playButtonBeep();
        game.OnDeathKey();
        buttons.clearFlags();
      }
    } else {
#if ENABLE_INSTRUCTION_RESPONSE
      static bool captured = false;
      if (game.capturesInstructionInput()) {
        captured = true;
        uint8_t held = 0, pressed = 0; uint32_t timestamp = 0;
        for (uint8_t edge = 0; edge < 3; ++edge) {
          if (buttons.instructionSample(held, pressed, timestamp)) {
            onConfirmHold();
            buttons.clearFlags();
            captured = false;
            break;
          }
          game.instructionInput(held, pressed, timestamp);
        }
        game.instructionPending(buttons.instructionPending(), buttons.instructionPendingAt(), buttons.instructionRawMask());
        if (held) noteInteraction();
      } else {
        if (captured) { buttons.clearFlags(); captured = false; }
#endif
        const ButtonCallback holdAction = game.canReturnHome() ? onConfirmHold : nullptr;
        buttonEvent = buttons.update(onPreviousButton, onNextButton, onConfirmButton, playButtonBeep,
                                     holdAction, !game.blocksShortButtonInput());
#if ENABLE_INSTRUCTION_RESPONSE
      }
#endif
    }
  } else {
    g_gameReady = false;
    buttons.clearFlags();
    Recovery::service(g_sdReady, !recoveryShown);
    recoveryShown = true;
    if (buttons.isHeld()) noteInteraction();
    // Keep recovery available without spinning the display or SD.
    if (powerController.shouldSleep(millis(), false)) {
      if (g_backlightBrightness) setBacklightImmediate(0);
    }
    else updateBacklightAfterRender(millis());
    __WFI();
    return;
  }
  if (buttons.isDebouncedHeld()) noteInteraction();
  switch (buttonEvent) {
  case CheatButtonEvent::Entered:
    noteInteraction();
    playButtonBeep();
    break;
  case CheatButtonEvent::RestartTft:
    restartTftFromCheatMode();
    break;
  case CheatButtonEvent::ResetPet:
    resetPetFromCheatMode();
    break;
  case CheatButtonEvent::SetStageDays:
    noteInteraction();
    if (game.setStageDaysForCheat(Pet::kStageDaysMax))
      playCheatStageDaysBeep();
    break;
  case CheatButtonEvent::Exited:
  case CheatButtonEvent::None:
    break;
  }

  // Complete elapsed progress before input; this second observation includes
  // time consumed by input handling without giving expired care a late rescue.
  if (g_sdReady && game.isReady() && millis() != now) synchronizeGameTime();

  const unsigned long sleepCheckNow = millis();
  // Card busy status is only relevant at the STOP boundary. Avoid an
  // otherwise unnecessary SPI transaction on every foreground iteration.
  const bool busy = !g_rtcReady || buttons.pendingPress() || buttons.isHeld() ||
      (game.isReady() && (game.preventsIdleSleep() || game.hasPendingTime()));
  if (powerController.shouldSleep(sleepCheckNow, busy) && !SD.card()->isBusy() &&
      !buttons.pendingPress() && !buttons.isHeld()) {
    enterSleep();
    return;
  }

  const bool deadBeforeLoop = game.isDead();
  if (game.isReady()) game.loop_game(buttons.confirmHoldPending());
  if (!deadBeforeLoop && game.isDead()) buttons.clearFlags();
  updateButtonBeep(millis());

#if ENABLE_BOOT_WAKE_TIMING
  if (!g_wakeTiming.active && renderer.hasRenderedFrame() && !g_startupTiming.written)
    writeStartupTiming(millis() - g_startupTiming.startedAt);
  if (g_wakeTiming.active && g_wakeTiming.complete && !busy && !game.audioActive())
    writeWakeTiming();
#endif
#if TFT_FRAME_TIMING_ENABLED
  if (g_sdReady
#if ENABLE_BOOT_WAKE_TIMING
      && !g_wakeTiming.active
#endif
  )
    flushFrameTimings(SD, millis());
#endif

  updateBacklightAfterRender(millis());
  // SysTick bounds idle to one tick. Drain catch-up and audio work immediately.
  if (now == millis() && !game.hasPendingTime() && !game.audioActive())
    __WFI();
}
