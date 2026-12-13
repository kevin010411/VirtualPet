#include "pet/Pet.h"

#include <string.h>

namespace
{
constexpr uint32_t kFirstLaunchCompleteFlag = 0x1UL;
constexpr uint32_t kFirstStartCompletedFlag = 0x2UL;
constexpr uint32_t kDeadFlag = 0x4UL;
#if ENABLE_STAT_EVENTS
constexpr uint32_t kRoundCompleteFlag = 0x8UL;
constexpr uint8_t kStatEventShift = 4;
constexpr uint32_t kStatEventMask = 0x1ffUL << kStatEventShift;
#endif

uint8_t parseAppearanceSlot(const char *text)
{
    if (*text == '0') return 0;
    uint16_t value = 0;
    for (; *text >= '0' && *text <= '9'; ++text)
    {
        value = value * 10 + (*text - '0');
        if (value > UINT8_MAX) return 0;
    }
    return *text == '\0' ? static_cast<uint8_t>(value) : 0;
}

template <typename Progress>
bool resetProgressFor(uint32_t fingerprint, uint32_t &savedFingerprint, Progress &progress)
{
    if (fingerprint == savedFingerprint) return false;
    savedFingerprint = fingerprint;
    memset(&progress, 0, sizeof(progress));
    return true;
}
} // namespace

Pet::Pet()
{
    setDefaultState();
}

bool Pet::isDead() const { return (st.flowFlags & kDeadFlag) != 0; }
#if ENABLE_STAT_EVENTS
bool Pet::isRoundComplete() const { return (st.flowFlags & kRoundCompleteFlag) != 0; }
void Pet::completeRound() { st.flowFlags |= kRoundCompleteFlag; }
void Pet::setActiveStatEvent(uint16_t node)
{
    const uint32_t encoded = node == kNoActiveStatEvent ? 0U : static_cast<uint32_t>(node) + 1U;
    st.flowFlags = (st.flowFlags & ~kStatEventMask) | ((encoded << kStatEventShift) & kStatEventMask);
}
#endif
#if ENABLE_STAT_EVENTS || ENABLE_COLLECTION_GAME_EVENTS
void Pet::retainCollectionFrom(const PersistedPetState &previous)
{
    st.collectionFingerprint = previous.collectionFingerprint;
    st.collectionMask = previous.collectionMask;
#if ENABLE_COLLECTION_GAME_EVENTS
    st.collectionProgressFingerprint = previous.collectionProgressFingerprint;
    memcpy(st.collectionProgress, previous.collectionProgress, sizeof(st.collectionProgress));
#endif
#if ENABLE_CAPTURE_GAME
    st.captureTargetFingerprint = previous.captureTargetFingerprint;
    st.captureSeenMask = previous.captureSeenMask;
#endif
}
#endif

#if ENABLE_CAPTURE_GAME
bool Pet::recordFirstCapture(uint32_t fingerprint, uint8_t slot)
{
    if (fingerprint == 0) return false;
    resetProgressFor(fingerprint, st.captureTargetFingerprint, st.captureSeenMask);
    const uint64_t bit = 1ULL << slot;
    if ((st.captureSeenMask & bit) != 0) return false;
    st.captureSeenMask |= bit;
    return true;
}
#endif
#if ENABLE_DEATH
void Pet::configureDeath(bool enabled, uint16_t statMask)
{
    deathStatMask = enabled ? statMask : 0;
}
bool Pet::evaluateDeath()
{
    if (!isDead())
        for (uint8_t slot = 0; slot < kPetCustomStatCount; ++slot)
            if ((deathStatMask & (1U << slot)) != 0 && st.customStats[slot] <= 0)
            { st.flowFlags |= kDeadFlag; break; }
    return isDead();
}
#endif

bool Pet::configureTrackedActions(uint32_t fingerprint)
{
    return resetProgressFor(fingerprint, st.trackedActionFingerprint, st.actionCounts);
}

void Pet::resetActionCounts() { memset(st.actionCounts, 0, sizeof(st.actionCounts)); }
uint16_t Pet::actionCount(uint8_t slot) const { return slot < kTrackedActionCount ? st.actionCounts[slot] : 0; }
void Pet::incrementActionCount(uint8_t slot)
{
    if (slot < kTrackedActionCount && st.actionCounts[slot] < UINT16_MAX) ++st.actionCounts[slot];
}

bool Pet::configureCollection(uint32_t fingerprint)
{
    return resetProgressFor(fingerprint, st.collectionFingerprint, st.collectionMask);
}

bool Pet::isCollectionOwned(uint8_t slot) const
{
    return slot < 64 && (st.collectionMask & (uint64_t(1) << slot)) != 0;
}

void Pet::acquireCollection(uint8_t slot)
{
    if (slot < 64) st.collectionMask |= uint64_t(1) << slot;
}

#if ENABLE_COLLECTION_GAME_EVENTS
bool Pet::configureCollectionProgress(uint32_t fingerprint)
{
    return resetProgressFor(fingerprint, st.collectionProgressFingerprint, st.collectionProgress);
}

uint32_t Pet::collectionProgress(uint8_t slot) const
{
    return slot < kCollectionProgressCount ? st.collectionProgress[slot] : 0;
}

void Pet::setCollectionProgress(uint8_t slot, uint32_t value)
{
    if (slot < kCollectionProgressCount) st.collectionProgress[slot] = value;
}
#endif

bool Pet::commitPetDay(const uint32_t *customStats, size_t customStatCount, uint32_t days)
{
    if (isDead() || !customStats || !customStatCount || customStatCount > kPetCustomStatCount)
        return false;
    const uint32_t remaining = st.stage_days < kStageDaysMax ? kStageDaysMax - st.stage_days : 0;
    st.stage_days = days >= remaining ? kStageDaysMax : st.stage_days + days;
    for (size_t index = 0; index < customStatCount; ++index)
        st.customStats[index] = customStats[index];
    evaluateDeath();
    return true;
}

bool Pet::commitStatSnapshot(const PetStatSnapshot &snapshot, size_t count)
{
    if (count && !commitPetStats(snapshot.customStats, count)) return false;
    setStageDays(snapshot.stage_days);
    return true;
}

bool Pet::commitPetStats(const uint32_t *customStats, size_t customStatCount)
{
    return commitPetDay(customStats, customStatCount, 0);
}

void Pet::setDefaultState(uint32_t fingerprint)
{
    st = {};
    st.magic = kPetStateMagic;
    st.version = kPetStateVersion;
    st.schemaFingerprint = fingerprint;
    strcpy(st.speciesSlotText, "1");
    strcpy(st.outfitSlotText, "1");
}

const PersistedPetState &Pet::persistentState() const
{
    return st;
}

uint8_t Pet::pendingActionOutcome() const
{
    const uint8_t encoded = (st.flowFlags >> 13) & 0xff;
    return encoded ? encoded - 1 : UINT8_MAX;
}

void Pet::setPendingActionOutcome(uint8_t index)
{
    const uint32_t encoded = index == UINT8_MAX ? 0 : index + 1;
    constexpr uint32_t mask = 0xffUL << 13;
    st.flowFlags = (st.flowFlags & ~mask) | (encoded << 13);
}

uint8_t Pet::speciesSlot() const
{
    return parseAppearanceSlot(st.speciesSlotText);
}

uint8_t Pet::outfitSlot() const
{
    return parseAppearanceSlot(st.outfitSlotText);
}

uint32_t Pet::stageDays() const
{
    return st.stage_days;
}

void Pet::setStageDays(uint32_t value)
{
    st.stage_days = value > kStageDaysMax ? kStageDaysMax : value;
}

PetStatSnapshot Pet::statSnapshot() const
{
    PetStatSnapshot snapshot = {};
#if ENABLE_STAT_EVENTS
    const uint32_t encoded = (st.flowFlags & kStatEventMask) >> kStatEventShift;
    if (encoded) snapshot.activeStatEvent = static_cast<uint16_t>(encoded - 1U);
#endif
#if ENABLE_EVENT_LINKS
    snapshot.journey = st.journey;
#endif
    snapshot.stage_days = st.stage_days;
    snapshot.speciesSlot = speciesSlot();
    snapshot.outfitSlot = outfitSlot();
    memcpy(snapshot.customStats, st.customStats, sizeof(snapshot.customStats));
    return snapshot;
}

uint32_t Pet::customStat(uint8_t index) const
{
    if (index >= PetStatSnapshot::kCustomStatCount)
        return 0;

    return st.customStats[index];
}

bool Pet::setCustomStat(uint8_t index, uint32_t value)
{
    if (isDead()) return false;
    if (index >= PetStatSnapshot::kCustomStatCount)
        return false;

    st.customStats[index] = value;
    evaluateDeath();
    return true;
}

bool Pet::updateAppearanceSlot(char *text, uint8_t slot)
{
    char digits[4];
    char *first = digits + sizeof(digits) - 1;
    *first = '\0';
    do
    {
        *--first = static_cast<char>('0' + slot % 10);
        slot /= 10;
    } while (slot);
    if (strcmp(text, first) == 0) return false;
    strcpy(text, first);
    resetActionCounts();
    return true;
}

bool Pet::setSpeciesSlot(uint8_t slot)
{
    if (!slot) return false;
    if (updateAppearanceSlot(st.speciesSlotText, slot))
    {
        st.stage_days = 0;
        st.outfitUnlockMask = 0;
    }
    return true;
}

bool Pet::setOutfitSlot(uint8_t slot)
{
    if (!slot) return false;
    updateAppearanceSlot(st.outfitSlotText, slot);
    return true;
}

uint8_t Pet::outfitUnlockMask() const { return st.outfitUnlockMask; }

bool Pet::isOutfitUnlocked(uint8_t slot) const
{
    return slot >= 1 && slot <= 8 && (st.outfitUnlockMask & (1U << (slot - 1U))) != 0;
}

void Pet::unlockOutfit(uint8_t slot)
{
    if (slot >= 1 && slot <= 8)
        st.outfitUnlockMask |= static_cast<uint8_t>(1U << (slot - 1U));
}

void Pet::initializeOutfitUnlockMask(uint8_t mask)
{
    st.outfitUnlockMask = mask;
}

bool Pet::commitConsumableOutfitUnlock(uint8_t outfitSlot,
                                       const PetStatSnapshot &consumedStats)
{
    if (isDead()) return false;
    if (outfitSlot == 0 || outfitSlot > 8 ||
        consumedStats.speciesSlot != speciesSlot() ||
        consumedStats.outfitSlot != this->outfitSlot() ||
        consumedStats.stage_days > st.stage_days)
        return false;
    for (size_t index = 0; index < kPetCustomStatCount; ++index)
        if (consumedStats.customStats[index] > st.customStats[index])
            return false;
    st.stage_days = consumedStats.stage_days;
    memcpy(st.customStats, consumedStats.customStats, sizeof(st.customStats));
    st.outfitUnlockMask |= static_cast<uint8_t>(1U << (outfitSlot - 1U));
    setOutfitSlot(outfitSlot);
    evaluateDeath();
    return true;
}

bool Pet::isFirstLaunchComplete() const
{
    return (st.flowFlags & kFirstLaunchCompleteFlag) != 0;
}

void Pet::markFirstLaunchComplete()
{
    st.flowFlags |= kFirstLaunchCompleteFlag;
}

#if ENABLE_EVENT_LINKS
bool Pet::consumeStartupAction()
{
    // Bits 13..20 hold the deferred action outcome. Species selection saves separately.
    constexpr uint32_t started = 1UL << 21;
    if (st.flowFlags & started) return false;
    st.startupCursor = 0;
    st.flowFlags |= started;
    return true;
}
#endif

bool Pet::isFirstStartCompleted() const
{
    return (st.flowFlags & kFirstStartCompletedFlag) != 0;
}

void Pet::markFirstStartCompleted()
{
    st.flowFlags |= kFirstStartCompletedFlag;
}

void Pet::resetFirstStartCompleted()
{
    st.flowFlags &= ~kFirstStartCompletedFlag;
}

bool Pet::restoreState(const PersistedPetState &state)
{
    if (state.magic != kPetStateMagic || state.version != kPetStateVersion ||
        parseAppearanceSlot(state.speciesSlotText) == 0 ||
        parseAppearanceSlot(state.outfitSlotText) == 0)
        return false;

    st = state;
    setStageDays(state.stage_days);
    return true;
}
