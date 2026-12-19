#pragma once

// Reserved legacy command number for direct species changes.
#define APP_COMMAND_CHANGE_SPECIES 10

#ifndef ENABLE_CAPTURE_GAME
#define ENABLE_CAPTURE_GAME 0
#endif
#ifndef ENABLE_SHOP
#define ENABLE_SHOP 0
#endif
#ifndef ENABLE_PROJECT_MENUS
#define ENABLE_PROJECT_MENUS 0
#endif
#ifndef ENABLE_EVENT_LINKS
#define ENABLE_EVENT_LINKS 0
#endif
#ifndef ENABLE_STAT_EVENTS
#define ENABLE_STAT_EVENTS 0
#endif
#ifndef ENABLE_INSTRUCTION_RESPONSE
#define ENABLE_INSTRUCTION_RESPONSE 0
#endif
#ifndef ENABLE_TRAINING_COURSES
#define ENABLE_TRAINING_COURSES 0
#endif
#ifndef ENABLE_LEGACY_INSTRUCTION_RESPONSE
#define ENABLE_LEGACY_INSTRUCTION_RESPONSE ENABLE_INSTRUCTION_RESPONSE
#endif

// Normal daily lifecycle stays on; override to 0 only for diagnostics/size probes.
#ifndef ENABLE_DAILY_POST_PROCESSING
#define ENABLE_DAILY_POST_PROCESSING 1
#endif

// Optional feature defaults stay off. The Profile Resolver emits opt-ins.
#ifndef ENABLE_COLLECTION_CATALOG
#define ENABLE_COLLECTION_CATALOG 0
#endif
#ifndef ENABLE_COLLECTION_GAME_EVENTS
#define ENABLE_COLLECTION_GAME_EVENTS 0
#endif

#ifndef ENABLE_GUESS_GAME
#define ENABLE_GUESS_GAME 0
#endif

#ifndef ENABLE_GUESS_GAME_SINGLE_ROUND
#define ENABLE_GUESS_GAME_SINGLE_ROUND 0
#endif

// When enabled, GuessLL/GuessRR represent the player's left/right choice.
// GuessLR/GuessRL are not required, and GuessWin/GuessLoss show the outcome.
#ifndef ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
#define ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT 0
#endif

#ifndef ENABLE_STARTUP_ANIMATION
#define ENABLE_STARTUP_ANIMATION 0
#endif

#ifndef ENABLE_FIRST_START_ANIMATION
#define ENABLE_FIRST_START_ANIMATION 0
#endif

#if ENABLE_FIRST_START_ANIMATION != 0 && ENABLE_FIRST_START_ANIMATION != 1
#error "ENABLE_FIRST_START_ANIMATION must be 0 or 1."
#endif

#if ENABLE_FIRST_START_ANIMATION && !ENABLE_STARTUP_ANIMATION
#error "FirstStart animation requires startup animation support."
#endif

#ifndef ENABLE_OUTFIT_CHOOSE_ANIMATION
#define ENABLE_OUTFIT_CHOOSE_ANIMATION 0
#endif

#ifndef ENABLE_APPEARANCE_SELECTION
#define ENABLE_APPEARANCE_SELECTION 0
#endif

#ifndef ENABLE_COMMAND_PREDICT
#define ENABLE_COMMAND_PREDICT 0
#endif

#ifndef ENABLE_COMMAND_OUTFIT
#define ENABLE_COMMAND_OUTFIT 0
#endif

#ifndef ENABLE_SEQUENCE_AUDIO
#define ENABLE_SEQUENCE_AUDIO 0
#endif
#if ENABLE_SEQUENCE_AUDIO != 0 && ENABLE_SEQUENCE_AUDIO != 1
#error "ENABLE_SEQUENCE_AUDIO must be 0 or 1."
#endif

#ifndef ENABLE_BACKGROUND_MUSIC
#define ENABLE_BACKGROUND_MUSIC 0
#endif
#define PLAY_BACKGROUND_MUSIC (ENABLE_SEQUENCE_AUDIO && ENABLE_BACKGROUND_MUSIC && !FIRMWARE_MUTE)

// Suppress hardware audio while retaining the project's animation timing.
#ifndef FIRMWARE_MUTE
#define FIRMWARE_MUTE 0
#endif
#if FIRMWARE_MUTE != 0 && FIRMWARE_MUTE != 1
#error "FIRMWARE_MUTE must be 0 or 1."
#endif

#ifndef ENABLE_DEATH
#define ENABLE_DEATH 0
#endif
#if ENABLE_DEATH != 0 && ENABLE_DEATH != 1
#error "ENABLE_DEATH must be 0 or 1."
#endif

#ifndef ENABLE_STARTUP_ERROR_DETAIL
#define ENABLE_STARTUP_ERROR_DETAIL 0
#endif

#ifndef ENABLE_ASSET_ERROR_DETAIL
#define ENABLE_ASSET_ERROR_DETAIL 0
#endif

#ifndef ENABLE_SAVE_STATUS_DISPLAY
#define ENABLE_SAVE_STATUS_DISPLAY 0
#endif

#ifndef ENABLE_READ_ONLY_SAVE_RECOVERY
#define ENABLE_READ_ONLY_SAVE_RECOVERY 0
#endif

#ifndef ENABLE_TFT_FRAME_TIMING
#define ENABLE_TFT_FRAME_TIMING 0
#endif

#ifndef ENABLE_BOOT_WAKE_TIMING
#define ENABLE_BOOT_WAKE_TIMING 0
#endif

#ifndef ENABLE_SD_BENCHMARK
#define ENABLE_SD_BENCHMARK 0
#endif

// When enabled, Status Sets are selected in exported order and wrap back to
// the first Set. The default preserves equal-probability random selection.
#ifndef ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
#define ENABLE_SEQUENTIAL_STATUS_SET_SELECTION 0
#endif

#if ENABLE_SEQUENTIAL_STATUS_SET_SELECTION != 0 && ENABLE_SEQUENTIAL_STATUS_SET_SELECTION != 1
#error "ENABLE_SEQUENTIAL_STATUS_SET_SELECTION must be 0 or 1."
#endif

#ifndef APP_MAX_PET_STATS
#define APP_MAX_PET_STATS 12
#endif

// Generated per Project; do not reserve the maximum for every firmware build.
#ifndef APP_MAX_ACTIONS
#define APP_MAX_ACTIONS 8
#endif
#ifndef APP_MAX_ACTION_OUTCOMES
#define APP_MAX_ACTION_OUTCOMES 24
#endif
#ifndef APP_MAX_ACTION_EFFECTS
#define APP_MAX_ACTION_EFFECTS (24 * APP_MAX_PET_STATS)
#endif

#ifndef APP_MAX_SCREEN_RULES
#define APP_MAX_SCREEN_RULES 64
#endif

#if ENABLE_COMMAND_OUTFIT && !ENABLE_APPEARANCE_SELECTION
#error "Appearance selection must be enabled when an appearance command is enabled."
#endif

#define HAS_DEBUG_DISPLAY (ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY)
#define HAS_MINIGAME_STATE (ENABLE_GUESS_GAME || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME)
#define HAS_MINIGAMES (HAS_MINIGAME_STATE || ENABLE_COMMAND_PREDICT)
