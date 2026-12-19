#pragma once

#include <Arduino.h>
#include "common/AppProfile.h"

static constexpr size_t kPetCustomStatCount = 12;
static constexpr size_t kTrackedActionCount = 8;
#if ENABLE_COLLECTION_GAME_EVENTS
static constexpr size_t kCollectionProgressCount = 64;
#endif
static constexpr uint16_t kNoActiveStatEvent = UINT16_MAX;

#if ENABLE_EVENT_LINKS
struct EventProgress {
    uint8_t history[32];
    uint8_t phase;
    uint8_t idle;
    uint8_t options;
    uint8_t firstOption;
    bool entered;
    bool interaction;
    bool advance;
    bool dayDue;
};
#endif

struct PersistedPetState {
    uint32_t magic;
    uint16_t version;
#if ENABLE_EVENT_LINKS
    uint16_t startupCursor; // Previously alignment padding before sequence.
#endif
    uint32_t sequence;
    uint32_t schemaFingerprint;
    uint32_t stage_days;
    uint32_t flowFlags;
    uint8_t outfitUnlockMask;
    uint32_t customStats[kPetCustomStatCount];
    char speciesSlotText[9];
    char outfitSlotText[9];
    uint32_t collectionFingerprint;
    uint64_t collectionMask;
    uint32_t trackedActionFingerprint;
    uint16_t actionCounts[kTrackedActionCount];
#if ENABLE_SHOP
    uint32_t shopFingerprint;
    uint16_t shopQuantities[64];
    uint8_t shopVisited[32];
#endif
#if ENABLE_COLLECTION_GAME_EVENTS
    uint32_t collectionProgressFingerprint;
    uint32_t collectionProgress[kCollectionProgressCount];
#endif
#if ENABLE_CAPTURE_GAME
    uint32_t captureTargetFingerprint;
    uint64_t captureSeenMask;
#endif
#if ENABLE_EVENT_LINKS
    EventProgress journey;
#endif
    uint32_t crc32;
};

struct PetStatSnapshot {
    static constexpr size_t kCustomStatCount = kPetCustomStatCount;

    uint32_t stage_days;
    uint8_t speciesSlot;
    uint8_t outfitSlot;
    uint32_t customStats[kCustomStatCount];
#if ENABLE_STAT_EVENTS
#if ENABLE_EVENT_LINKS
    EventProgress journey = {};
    uint16_t requestedRoute = UINT16_MAX;
#endif
    uint16_t activeStatEvent = kNoActiveStatEvent;
#endif
};

class Pet {
public:
    static constexpr uint32_t kPetStateMagic = 0x50455431;
    static constexpr uint16_t kPetStateBaseVersion = ENABLE_SHOP ? 20 : 19;
    static constexpr uint16_t kPetStatePreCaptureVersion = kPetStateBaseVersion + (ENABLE_COLLECTION_GAME_EVENTS ? 2 : 0);
    static constexpr uint16_t kPetStateVersion = kPetStatePreCaptureVersion + (ENABLE_CAPTURE_GAME ? 4 : 0) + (ENABLE_EVENT_LINKS ? 8 : 0);
    static constexpr uint32_t kStageDaysMax = 864000UL;

    Pet();

    void setDefaultState(uint32_t fingerprint = 0);
    bool isDead() const;
#if ENABLE_EVENT_LINKS
    const EventProgress &progress() const { return st.journey; }
    void setProgress(const EventProgress &next) { st.journey = next; }
#endif
#if ENABLE_STAT_EVENTS
    bool isRoundComplete() const;
    void completeRound();
    void setActiveStatEvent(uint16_t node);
#endif
#if ENABLE_STAT_EVENTS || ENABLE_COLLECTION_GAME_EVENTS
    void retainCollectionFrom(const PersistedPetState &previous);
#endif
#if ENABLE_DEATH
    static bool deathTriggered(uint16_t mask, const uint32_t *stats);
    void configureDeath(bool enabled, uint16_t statMask);
    bool evaluateDeath();
#else
    void configureDeath(bool, uint16_t) {}
    // Saved Dead still blocks care until the existing new-life reset succeeds.
    bool evaluateDeath() { return isDead(); }
#endif
    uint8_t pendingActionOutcome() const;
    void setPendingActionOutcome(uint8_t index);

    uint8_t speciesSlot() const;
    uint8_t outfitSlot() const;
    uint32_t stageDays() const { return st.stage_days; }
    void setStageDays(uint32_t value) { st.stage_days = value > kStageDaysMax ? kStageDaysMax : value; }
    bool commitStatSnapshot(const PetStatSnapshot &snapshot, size_t count);
    bool commitPetStats(const uint32_t *customStats, size_t customStatCount);
    bool commitPetDay(const uint32_t *customStats, size_t customStatCount, uint32_t days = 1);
    PetStatSnapshot statSnapshot() const;
    uint32_t customStat(uint8_t index) const { return index < kPetCustomStatCount ? st.customStats[index] : 0; }
    bool setCustomStat(uint8_t index, uint32_t value);
    bool setSpeciesSlot(uint8_t slot);
    bool setOutfitSlot(uint8_t slot);
    uint8_t outfitUnlockMask() const { return st.outfitUnlockMask; }
    bool isOutfitUnlocked(uint8_t slot) const { return slot >= 1 && slot <= 8 && (st.outfitUnlockMask & (1U << (slot - 1U))) != 0; }
    void unlockOutfit(uint8_t slot);
    void initializeOutfitUnlockMask(uint8_t mask) { st.outfitUnlockMask = mask; }
    bool commitConsumableOutfitUnlock(uint8_t outfitSlot, const PetStatSnapshot &consumedStats);
    bool isFirstLaunchComplete() const;
    void markFirstLaunchComplete();
#if ENABLE_EVENT_LINKS
    bool startupActionStarted() const { return (st.flowFlags & kStartupStarted) != 0; }
    void markStartupActionStarted() { st.flowFlags |= kStartupStarted; st.startupCursor = 0; }
    void undoStartupStep(bool first) {
        if (first) st.flowFlags &= ~kStartupStarted;
        else --st.startupCursor;
    }
    static constexpr uint32_t kStartupStarted = 1UL << 21;
    uint16_t startupCursor() const { return st.startupCursor; }
    void advanceStartupCursor() { ++st.startupCursor; }
#endif
    bool isFirstStartCompleted() const;
    void markFirstStartCompleted();
    void resetFirstStartCompleted();
    const PersistedPetState &persistentState() const { return st; }
    bool restoreState(const PersistedPetState &state);
    bool configureCollection(uint32_t fingerprint);
    bool isCollectionOwned(uint8_t slot) const { return slot < 64 && (st.collectionMask & (uint64_t(1) << slot)) != 0; }
    void acquireCollection(uint8_t slot);
#if ENABLE_CAPTURE_GAME
    bool recordFirstCapture(uint32_t fingerprint, uint8_t slot);
#endif
#if ENABLE_COLLECTION_GAME_EVENTS
    bool configureCollectionProgress(uint32_t fingerprint);
    uint32_t collectionProgress(uint8_t slot) const { return slot < kCollectionProgressCount ? st.collectionProgress[slot] : 0; }
    void setCollectionProgress(uint8_t slot, uint32_t value);
#endif
    bool configureTrackedActions(uint32_t fingerprint);
    uint16_t actionCount(uint8_t slot) const { return slot < kTrackedActionCount ? st.actionCounts[slot] : 0; }
    void incrementActionCount(uint8_t slot);
    void resetActionCounts();

private:
    friend class ShopSession;
    bool updateAppearanceSlot(char *text, uint8_t slot);
    PersistedPetState st = {};
#if ENABLE_DEATH
    uint16_t deathStatMask = 0;
#endif

};
