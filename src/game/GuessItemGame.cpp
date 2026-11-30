#include "common/AppProfile.h"

#if ENABLE_GUESS_GAME

#include "game/GuessItemGame.h"
#include "animation/AnimationController.h"
#include "pet/PetBehaviorRuntime.h"
#include "common/FirmwareRandom.h"

namespace
{
    constexpr unsigned long kItemRevealDelayMs = 50;
    constexpr unsigned long kItemPromptLoopDurationMs = 24UL * 60UL * 60UL * 1000UL;
    constexpr unsigned long kItemPromptSwitchIntervalMs = 800;
    constexpr unsigned long kCancelExitDelayMs = 250;
#if ENABLE_GUESS_GAME_SINGLE_ROUND
    constexpr int kMaxGuessCount = 1;
#else
    constexpr int kMaxGuessCount = 3;
#endif

    constexpr FirmwarePlaybackRole kItemPrompts[] = {
        FirmwarePlaybackRole::GuessItem1,
        FirmwarePlaybackRole::GuessItem2,
        FirmwarePlaybackRole::GuessItem3,
        FirmwarePlaybackRole::GuessItem4,
    };

    FirmwarePlaybackRole itemResultAnimation(GuessItemSide itemSide, GuessItemSide playerSide)
    {
#if ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
        (void)itemSide;
        return (playerSide == GuessItemSide::Left) ? FirmwarePlaybackRole::GuessLL : FirmwarePlaybackRole::GuessRR;
#else
        constexpr FirmwarePlaybackRole kResultByPetAndItem[2][2] = {
            {FirmwarePlaybackRole::GuessLL, FirmwarePlaybackRole::GuessLR},
            {FirmwarePlaybackRole::GuessRL, FirmwarePlaybackRole::GuessRR},
        };

        return kResultByPetAndItem[static_cast<int>(playerSide)][static_cast<int>(itemSide)];
#endif
    }
} // namespace

GuessItemGame::GuessItemGame(AnimationController &animations, PetBehaviorRuntime &petBehavior, MinigameOutcomeHost &outcomes)
    : animations(animations), petBehavior(petBehavior), outcomes(outcomes)
{
    reset();
}

FirmwarePlaybackRole GuessItemGame::randomItemAnimation() const
{
    return itemPromptCount ? kItemPrompts[FirmwareRandom::below(itemPromptCount)] : FirmwarePlaybackRole::GuessStart;
}

FirmwarePlaybackRole GuessItemGame::nextItemAnimation() const
{
    uint8_t index = static_cast<uint8_t>(FirmwareRandom::below(itemPromptCount - 1));
    for (uint8_t skipped = 0; skipped <= index; ++skipped)
        if (kItemPrompts[skipped] == promptPlaybackRole)
        {
            ++index;
            break;
        }
    return kItemPrompts[index];
}

PlaybackResult GuessItemGame::replacePromptAnimation()
{
    const Animation prompt(promptPlaybackRole, kItemPromptLoopDurationMs, false);
    return animations.replace(AnimationSequence(&prompt, 1));
}

bool GuessItemGame::canStart() const
{
    const FirmwarePlaybackRole requiredResults[] = {
#if ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
        FirmwarePlaybackRole::GuessLL,
        FirmwarePlaybackRole::GuessRR,
        FirmwarePlaybackRole::GuessWin,
        FirmwarePlaybackRole::GuessLoss};
#else
        FirmwarePlaybackRole::GuessLL,
        FirmwarePlaybackRole::GuessLR,
        FirmwarePlaybackRole::GuessRL,
        FirmwarePlaybackRole::GuessRR};
#endif
    if (!animations.hasAnimations(requiredResults, sizeof(requiredResults) / sizeof(requiredResults[0])))
        return false;

    return animations.hasAnimation(FirmwarePlaybackRole::GuessStart) ||
           animations.hasAnimation(FirmwarePlaybackRole::GuessItem1);
}

void GuessItemGame::start()
{
    reset();

    // The exporter assigns the selected animations to a dense prefix of roles.
    for (const auto role : kItemPrompts)
    {
        if (!animations.hasAnimation(role))
            break;
        ++itemPromptCount;
    }

    promptPlaybackRole = randomItemAnimation();
    if (animations.hasAnimation(FirmwarePlaybackRole::GuessStart) && itemPromptCount)
    {
        const Animation sequence[] = {
            Animation::complete(FirmwarePlaybackRole::GuessStart),
            Animation(promptPlaybackRole, kItemPromptLoopDurationMs, false),
        };
        // Keep the playable start and prompt items adjacent so playback does not
        // fall back to idle between the introduction and the user's turn.
        if (animations.replace(AnimationSequence(sequence, 2)) == PlaybackResult::Accepted)
        {
            state = GuessItemState::Starting;
            lastMoveTime = millis();
            return;
        }
    }
    replacePromptAnimation();
    state = GuessItemState::WaitingItem;
    lastMoveTime = millis();
}

bool GuessItemGame::isActive() const
{
    return state != GuessItemState::Inactive;
}

void GuessItemGame::update()
{
    if (state == GuessItemState::Inactive)
        return;

    const unsigned long now = millis();
    switch (state)
    {
    case GuessItemState::Starting:
        if (!animations.hasAnimationPending(FirmwarePlaybackRole::GuessStart))
        {
            state = GuessItemState::WaitingItem;
            lastMoveTime = now;
        }
        break;

    case GuessItemState::WaitingItem:
        if (now - lastMoveTime > kItemRevealDelayMs)
        {
            itemSide = (FirmwareRandom::below(2) == 0) ? GuessItemSide::Left : GuessItemSide::Right;
            state = GuessItemState::WaitingInput;
            lastMoveTime = now;
        }
        break;

    case GuessItemState::WaitingInput:
        if (itemPromptCount > 1 && now - lastMoveTime > kItemPromptSwitchIntervalMs)
        {
            promptPlaybackRole = nextItemAnimation();
            replacePromptAnimation();
            lastMoveTime = now;
        }
        break;

    case GuessItemState::ShowingResult:
        if (animations.isBusy())
            break;

#if ENABLE_GUESS_GAME_SINGLE_ROUND && !ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
        // Classic single-round play settles after the result has finished playing.
        settleOutcome(correctCount ? PetBehaviorGuessOutcome::GameWin : PetBehaviorGuessOutcome::GameLoss);
        if (state == GuessItemState::Inactive) return;
        state = GuessItemState::Inactive;
#else
        // The final guess already queued its ending and entered Win or Lose.
        state = GuessItemState::WaitingItem;
        promptPlaybackRole = randomItemAnimation();
        replacePromptAnimation();
#endif
        lastMoveTime = now;
        break;

    case GuessItemState::Cancel:
        if (now - lastMoveTime > kCancelExitDelayMs)
            state = GuessItemState::Inactive;
        break;

    case GuessItemState::Win:
    case GuessItemState::Lose:
        if (!animations.isBusy())
            state = GuessItemState::Inactive;
        break;

    default:
        break;
    }
}

void GuessItemGame::onMid()
{
    if (!isActive())
        return;

    animations.cancelAll();
    state = GuessItemState::Cancel;
    lastMoveTime = millis();
}

void GuessItemGame::onPlaybackFailed()
{
    animations.cancelAll();
    if (state == GuessItemState::Starting)
    {
        replacePromptAnimation();
        state = GuessItemState::WaitingItem;
        lastMoveTime = millis();
    }
    else if (state == GuessItemState::Win || state == GuessItemState::Lose)
    {
        state = GuessItemState::Inactive;
    }
}

void GuessItemGame::reset()
{
    correctCount = 0;
    wrongCount = 0;
    itemSide = GuessItemSide::Left;
    promptPlaybackRole = FirmwarePlaybackRole::GuessStart;
    itemPromptCount = 0;
    state = GuessItemState::Inactive;
    lastMoveTime = 0;
}

void GuessItemGame::settleOutcome(PetBehaviorGuessOutcome outcome)
{
    if (petBehavior.applyGuessOutcome(outcome))
        outcomes.onGuessOutcomeApplied();
}

void GuessItemGame::guess(GuessItemSide player)
{
    if (state != GuessItemState::WaitingInput) return;
    const bool correct = (player == itemSide);

    if (correct) ++correctCount;
    else ++wrongCount;
    settleOutcome(correct ? PetBehaviorGuessOutcome::RoundCorrect : PetBehaviorGuessOutcome::RoundWrong);
    if (state == GuessItemState::Inactive) return;

    Animation sequence[3];
    uint8_t sequenceCount = 0;
    auto appendIfPresent = [&](FirmwarePlaybackRole role) {
        if (animations.hasAnimation(role))
            sequence[sequenceCount++] = Animation::complete(role);
    };
    appendIfPresent(itemResultAnimation(itemSide, player));
#if !ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
    appendIfPresent(correct ? FirmwarePlaybackRole::GuessRight : FirmwarePlaybackRole::GuessWrong);
#endif

    GuessItemState nextState = GuessItemState::ShowingResult;
#if !(ENABLE_GUESS_GAME_SINGLE_ROUND && !ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT)
    if (correctCount + wrongCount >= kMaxGuessCount)
    {
        const bool won = correctCount > wrongCount;
        const FirmwarePlaybackRole finalAnimation = won ? FirmwarePlaybackRole::GuessWin : FirmwarePlaybackRole::GuessLoss;
        // Keep the final outcome adjacent to LL/LR/RL/RR (and optional
        // GuessRight/GuessWrong) so no waiting state separates playback.
        appendIfPresent(finalAnimation);
        settleOutcome(won ? PetBehaviorGuessOutcome::GameWin : PetBehaviorGuessOutcome::GameLoss);
        if (state == GuessItemState::Inactive) return;
        nextState = won ? GuessItemState::Win : GuessItemState::Lose;
    }
#endif

    if (sequenceCount > 0)
        animations.replace(AnimationSequence(sequence, sequenceCount));
    else
        animations.cancelAll();
    state = nextState;
    lastMoveTime = millis();
}

#endif // ENABLE_GUESS_GAME
