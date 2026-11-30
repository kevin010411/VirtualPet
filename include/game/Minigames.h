#pragma once

#include "common/AppProfile.h"

#if ENABLE_COMMAND_PREDICT
#include "game/PredictGame.h"
#endif
#if ENABLE_GUESS_GAME
#include "game/GuessItemGame.h"
#endif
#if ENABLE_CAPTURE_GAME
#include "game/CaptureGame.h"
#endif
#if ENABLE_INSTRUCTION_RESPONSE
#include "game/InstructionPresentation.h"
#endif

struct Minigames
{
#if ENABLE_COMMAND_PREDICT
    PredictGame predict;
#endif
#if ENABLE_GUESS_GAME
    GuessItemGame guess;
#endif
#if ENABLE_CAPTURE_GAME
    CaptureGame capture;
#endif
#if ENABLE_INSTRUCTION_RESPONSE
    InstructionPresentation instruction;
#endif
};
