#pragma once

#include "common/AppProfile.h"

#if ENABLE_GUESS_GAME
#include "animation/Animation.h"

enum class GuessPhase : uint8_t { Finished, Intro, Reveal, Choose, Result, Ending, Cancel };
struct GuessRound
{
    GuessPhase phase = GuessPhase::Finished;
    uint8_t correct = 0, guesses = 0, prompt = 0, promptCount = 0;
    bool itemRight = false;
    unsigned long began = 0;
};
#endif
#if ENABLE_CAPTURE_GAME
#include "game/CaptureGame.h"
#endif
#if ENABLE_INSTRUCTION_RESPONSE
#include "game/InstructionPresentation.h"
#endif

struct Minigames
{
#if ENABLE_GUESS_GAME
    GuessRound guess;
#endif
#if ENABLE_CAPTURE_GAME
    CaptureGame capture;
#endif
#if ENABLE_INSTRUCTION_RESPONSE
    InstructionPresentation instruction;
#endif
};
