#ifndef PET_STAT_EVENTS_H
#define PET_STAT_EVENTS_H

#include "pet/Pet.h"
#include "pet/PetBehaviorTypes.h"

#if ENABLE_STAT_EVENTS
#include "pet/StatEventSettings.h"

constexpr uint8_t kMaxStatEventPages = 64;

struct StatEventPage
{
    uint16_t address = 0;
    uint16_t durationMs = 0;

    uint16_t animationId() const { return address & 0xff; }
    uint16_t frameIndex() const { return address >> 8; }
};

struct PetStatEventResult
{
    PetStatSnapshot values;
    bool terminal;
    uint16_t pages[kMaxStatEventPages];
    uint8_t pageCount;
#if ENABLE_EVENT_LINKS
    uint16_t branch = UINT16_MAX;
    bool branchTerminal = false;
#endif
};

#if ENABLE_EVENT_LINKS
constexpr uint8_t kEnterPhase = 254;
constexpr uint8_t kChooseOption = 253;
constexpr uint8_t kDeniedAction = 128;
constexpr uint16_t kDeathPage = UINT16_MAX;
bool readStartupAction(SdFat *sd, const StatEventSettings &events, uint16_t cursor, uint8_t &action);
bool applyActionBranch(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                       uint8_t action, PetStatEventResult &result);
bool settleEventLinks(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                      const PetStatSnapshot &before, PetStatEventResult &result,
                      uint8_t action, bool daily, uint8_t option);
bool readChoicePage(SdFat *sd, const StatEventSettings &events, uint8_t option, uint8_t &frame, StatEventPage &page);
bool deathEventPages(SdFat *sd, const StatEventSettings &events, uint16_t *pages, uint8_t &count);
#endif

bool settleStatEvents(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                      const PetStatSnapshot &before, const PetStatSnapshot &after,
                      PetStatEventResult &result);
bool readStatEventPage(SdFat *sd, const StatEventSettings &events, uint16_t index, StatEventPage &result);
#endif

#endif // PET_STAT_EVENTS_H
