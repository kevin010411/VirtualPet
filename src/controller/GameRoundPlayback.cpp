#include "controller/Game.h"
#include "animation/AnimationController.h"
#include "common/FirmwareRandom.h"
#include "pet/PetBehaviorRuntime.h"

using Role = FirmwarePlaybackRole;

#if ENABLE_COMMAND_PREDICT
namespace
{
constexpr uint8_t predictionCount = static_cast<uint8_t>(Role::Predict11) - static_cast<uint8_t>(Role::Predict1) + 1;
Role prediction(uint8_t index) { return static_cast<Role>(static_cast<uint8_t>(Role::Predict1) + index); }
}

bool Game::canPredict() const
{
    if (!animations->hasAnimation(Role::PredAnim)) return false;
    for (uint8_t i = 0; i < predictionCount; ++i)
        if (!animations->hasAnimation(prediction(i))) return false;
    return true;
}

bool Game::startPrediction()
{
    const Animation sequence[] = {Animation(Role::PredAnim, 40000, true),
                                  Animation(prediction(FirmwareRandom::below(predictionCount)), 4800, false)};
    return animations->replace(AnimationSequence(sequence, 2)) == PlaybackResult::Accepted;
}
#endif

#if ENABLE_GUESS_GAME
namespace
{
constexpr Role prompts[] = {Role::GuessItem1, Role::GuessItem2, Role::GuessItem3, Role::GuessItem4};
constexpr unsigned long promptDuration = 24UL * 60 * 60 * 1000;
constexpr bool deferredOutcome = ENABLE_GUESS_GAME_SINGLE_ROUND && !ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT;

Role outcomeRole(bool right, bool itemRight)
{
#if ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
    (void)itemRight;
    return right ? Role::GuessRR : Role::GuessLL;
#else
    return right ? (itemRight ? Role::GuessRR : Role::GuessRL) : (itemRight ? Role::GuessLR : Role::GuessLL);
#endif
}

Animation promptAnimation(const GuessRound &round)
{
    return Animation(round.promptCount ? prompts[round.prompt] : Role::GuessStart, promptDuration, false);
}
}

bool Game::canGuess() const
{
#if ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
    constexpr Role required[] = {Role::GuessLL, Role::GuessRR, Role::GuessWin, Role::GuessLoss};
#else
    constexpr Role required[] = {Role::GuessLL, Role::GuessLR, Role::GuessRL, Role::GuessRR};
#endif
    return animations->hasAnimations(required, 4) &&
        (animations->hasAnimation(Role::GuessStart) || animations->hasAnimation(Role::GuessItem1));
}

void Game::presentGuessPrompt()
{
    const Animation item = promptAnimation(games->guess);
    animations->replace(AnimationSequence(&item, 1));
}

void Game::startGuess()
{
    auto &round = games->guess;
    round = {};
    for (const Role role : prompts)
    {
        if (!animations->hasAnimation(role)) break;
        ++round.promptCount;
    }
    // A dense prefix of item roles follows an optional introduction.
    if (round.promptCount) round.prompt = FirmwareRandom::below(round.promptCount);
    round.phase = GuessPhase::Reveal;
    if (animations->hasAnimation(Role::GuessStart) && round.promptCount)
    {
        const Animation intro[] = {Animation::complete(Role::GuessStart), promptAnimation(round)};
        if (animations->replace(AnimationSequence(intro, 2)) == PlaybackResult::Accepted)
            round.phase = GuessPhase::Intro;
    }
    if (round.phase == GuessPhase::Reveal) presentGuessPrompt();
    round.began = millis();
}

bool Game::applyGuessOutcome(PetBehaviorGuessOutcome outcome)
{
    if (petBehaviorRuntime->applyGuessOutcome(outcome)) settleMutation(Settlement::GuessOutcome);
    return games->guess.phase != GuessPhase::Finished;
}

void Game::updateGuess()
{
    auto &round = games->guess;
    const auto now = millis();
    const auto elapsed = now - round.began;
    switch (round.phase)
    {
    case GuessPhase::Intro:
        if (animations->hasAnimationPending(Role::GuessStart)) return;
        round.phase = GuessPhase::Reveal;
        break;
    case GuessPhase::Reveal:
        if (elapsed <= 50) return;
        round.itemRight = FirmwareRandom::below(2) != 0;
        round.phase = GuessPhase::Choose;
        break;
    case GuessPhase::Choose:
        if (round.promptCount < 2 || elapsed <= 800) return;
        {
            const uint8_t next = FirmwareRandom::below(round.promptCount - 1);
            round.prompt = next + (next >= round.prompt);
        }
        presentGuessPrompt();
        break;
    case GuessPhase::Result:
        if (animations->isBusy()) return;
        if (deferredOutcome)
        {
            if (!applyGuessOutcome(round.correct ? PetBehaviorGuessOutcome::GameWin : PetBehaviorGuessOutcome::GameLoss)) return;
            round.phase = GuessPhase::Finished;
        }
        else
        {
            round.phase = GuessPhase::Reveal;
            if (round.promptCount) round.prompt = FirmwareRandom::below(round.promptCount);
            presentGuessPrompt();
        }
        break;
    case GuessPhase::Cancel:
        if (elapsed > 250) round.phase = GuessPhase::Finished;
        return;
    case GuessPhase::Ending:
        if (!animations->isBusy()) round.phase = GuessPhase::Finished;
        return;
    default:
        return;
    }
    round.began = now;
}

void Game::recoverGuessPlayback()
{
    auto &round = games->guess;
    animations->cancelAll();
    if (round.phase == GuessPhase::Intro)
    {
        presentGuessPrompt();
        round.phase = GuessPhase::Reveal;
        round.began = millis();
    }
    else if (round.phase == GuessPhase::Ending) round.phase = GuessPhase::Finished;
}

void Game::chooseGuess(bool right)
{
    auto &round = games->guess;
    if (round.phase != GuessPhase::Choose) return;
    const bool correct = right == round.itemRight;
    ++round.guesses;
    round.correct += correct;
    if (!applyGuessOutcome(correct ? PetBehaviorGuessOutcome::RoundCorrect : PetBehaviorGuessOutcome::RoundWrong)) return;

    Animation sequence[3];
    uint8_t count = 0;
    auto append = [&](Role role) {
        if (animations->hasAnimation(role)) sequence[count++] = Animation::complete(role);
    };
    append(outcomeRole(right, round.itemRight));
#if !ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
    append(correct ? Role::GuessRight : Role::GuessWrong);
#endif
    auto nextPhase = GuessPhase::Result;
    if (!deferredOutcome && round.guesses >= (ENABLE_GUESS_GAME_SINGLE_ROUND ? 1 : 3))
    {
        const bool won = round.correct * 2 > round.guesses;
        append(won ? Role::GuessWin : Role::GuessLoss);
        if (!applyGuessOutcome(won ? PetBehaviorGuessOutcome::GameWin : PetBehaviorGuessOutcome::GameLoss)) return;
        nextPhase = GuessPhase::Ending;
    }
    if (count) animations->replace(AnimationSequence(sequence, count));
    else animations->cancelAll();
    round.phase = nextPhase;
    round.began = millis();
}
#endif
