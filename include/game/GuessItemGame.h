#ifndef GUESSITEMGAME_H
#define GUESSITEMGAME_H

#include "common/AppProfile.h"

#if ENABLE_GUESS_GAME

#include <Arduino.h>
#include "animation/Animation.h"

enum class GuessItemState
{
    Inactive,
    Starting,
    WaitingItem,
    WaitingInput,
    ShowingResult,
    Win,
    Lose,
    Cancel
};

enum class GuessItemSide
{
    Left,
    Right
};

class PetBehaviorRuntime;

class MinigameOutcomeHost
{
public:
    virtual void onGuessOutcomeApplied() = 0;
protected:
    ~MinigameOutcomeHost() = default;
};

class AnimationController;
enum class PetBehaviorGuessOutcome : uint8_t;

class GuessItemGame
{
public:
    GuessItemGame(AnimationController &animations, PetBehaviorRuntime &petBehavior, MinigameOutcomeHost &outcomes);

    bool canStart() const;
    void start();
    void reset();
    void update();
    void guess(GuessItemSide player);
    void onMid();
    void onPlaybackFailed();
    bool isActive() const;

private:
    FirmwarePlaybackRole randomItemAnimation() const;
    FirmwarePlaybackRole nextItemAnimation() const;
    PlaybackResult replacePromptAnimation();

    void settleOutcome(PetBehaviorGuessOutcome outcome);

    AnimationController &animations;
    PetBehaviorRuntime &petBehavior;
    MinigameOutcomeHost &outcomes;
    GuessItemState state;
    int correctCount;
    int wrongCount;
    GuessItemSide itemSide;
    FirmwarePlaybackRole promptPlaybackRole;
    uint8_t itemPromptCount = 0;
    unsigned long lastMoveTime = 0;
};

#endif // ENABLE_GUESS_GAME

#endif
