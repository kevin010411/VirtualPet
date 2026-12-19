#include "pet/PetStatEvents.h"

#if ENABLE_STAT_EVENTS
#include "resources/detail/RuntimeRecords.h"
#include "common/FirmwareRandom.h"
#include "pet/PetBehaviorRuntimeRules.h"
#include "pet/PetBehaviorStatSlot.h"
#include "resources/detail/RuntimeTableReader.h"

namespace {
constexpr uint8_t kEventTerminal = 1;
constexpr uint8_t kEventWait = 2;
using RuntimeTableInternal::readI64;
using RuntimeTableInternal::readU16;
using RuntimeTableInternal::readU32;

bool compare(uint8_t comparator, int64_t lhs, int64_t rhs) {
    switch (comparator) {
    case 0: return lhs < rhs;
    case 1: return lhs <= rhs;
    case 2: return lhs == rhs;
    case 3: return lhs >= rhs;
    case 4: return lhs > rhs;
    default: return false;
    }
}

bool matchesTrigger(uint8_t mode, uint32_t threshold, uint32_t before, uint32_t after) {
    if (mode == 0) return before != after;
    const uint8_t comparator = mode - 1;
    return !compare(comparator, before, threshold) && compare(comparator, after, threshold);
}

bool resolveEventValue(RuntimeValueId id, const RuntimeValueContext &context, int64_t &value) {
    if (!resolveRuntimeValue(id, context, value)) return false;
    if (id == kRuntimeValueOutfitSlot) value += static_cast<uint16_t>(context.speciesSlot) * 256U;
    return true;
}

bool matchesConditions(RuntimeRecords &file, const StatEventSettings &events,
                       uint16_t first, uint8_t count, const RuntimeValueContext &context,
                       bool &matches) {
    matches = true;
    for (uint8_t offset = 0; offset < count; ++offset) {
        uint8_t condition[8];
        if (!file.read(events.statEventConditionsOffset, first + offset, condition)) return false;
        int64_t lhs = 0;
        int64_t rhs = readU32(condition + 4);
        if (!resolveEventValue(condition[0], context, lhs) ||
            (condition[2] && !resolveEventValue(static_cast<RuntimeValueId>(rhs), context, rhs)) ||
            !compare(condition[1], lhs, rhs)) {
            matches = false;
            break;
        }
    }
    return true;
}

bool appendPages(const uint8_t (&node)[12], uint16_t *pages, uint8_t &count) {
    if (count + node[10] > kMaxStatEventPages) return false;
    const uint16_t first = readU16(node + 4);
    for (uint8_t i = 0; i < node[10]; ++i) pages[count++] = first + i;
    return true;
}

bool applyNode(RuntimeRecords &file, const StatEventSettings &events, const PetBehaviorConfig &config, const uint8_t (&node)[12],
               PetStatEventResult &result) {
    const uint16_t firstEffect = readU16(node + 2);
    for (uint8_t offset = 0; offset < node[9]; ++offset) {
        uint8_t effect[12];
        if (!file.read(events.statEventEffectsOffset, firstEffect + offset, effect)) return false;
        const uint8_t slot = effect[0];
        if (slot != kStageDaysEffectSlot && slot >= config.statCount) return false;
        applyPetBehaviorEffect(config, result.values,
            {slot, static_cast<PetBehaviorEffectOperation>(effect[1]), readI64(effect + 4)});
    }
    result.terminal = (node[11] & kEventTerminal) != 0;
    return appendPages(node, result.pages, result.pageCount);
}

bool runEvent(RuntimeRecords &file, const StatEventSettings &events, const PetBehaviorConfig &config, uint16_t nodeIndex,
              const PetStatSnapshot &before, const PetStatSnapshot &after,
              PetStatEventResult &result, bool resume = false
#if ENABLE_EVENT_LINKS
              , uint8_t *route = nullptr, uint16_t advance = UINT16_MAX
#endif
              ) {
    const uint16_t activeMask = activePetBehaviorStatMask(config);
    // Immediate paths are acyclic. Waiting nodes may be revisited on a later mutation.
    for (uint16_t remaining = events.statEventNodeCount; remaining != 0; --remaining) {
        uint8_t node[12];
        if (nodeIndex >= events.statEventNodeCount ||
            !file.read(events.statEventNodesOffset, nodeIndex, node)) return false;
        if (!resume) {
#if ENABLE_EVENT_LINKS
            if (route) {
                auto &progress = result.values.journey;
                // v47 stores either a choice range or the final node's route plus one.
                if (node[7]) {
                    if (!applyNode(file, events, config, node, result)) return false;
                    progress.options = node[7];
                    progress.firstOption = node[6];
                    return true;
                }
                *route = node[6];
                // The selected option has already been displayed while waiting for input.
                if (progress.options) {
                    node[10] = 0;
                    progress.options = 0;
                }
                progress.history[nodeIndex / 8] |= 1U << (nodeIndex % 8);
                if (advance == nodeIndex) progress.advance = true;
            }
#endif
            if (!applyNode(file, events, config, node, result)) return false;
            if (result.terminal) {
                result.values.activeStatEvent = kNoActiveStatEvent;
                return true;
            }
            if (events.persistentStatEvents
#if ENABLE_EVENT_LINKS
                && !route
#endif
                ) {
                result.values.activeStatEvent = nodeIndex;
                if ((node[11] & kEventWait) || !node[8]) return true;
            }
        }
        resume = false;

        const uint16_t firstEdge = readU16(node);
        bool hasNext = false;
        for (uint8_t offset = 0; offset < node[8]; ++offset) {
            uint8_t edge[8];
            if (!file.read(events.statEventEdgesOffset, firstEdge + offset, edge)) return false;
            const uint16_t changeSlot = readU16(edge + 6);
            if (changeSlot && before.customStats[changeSlot - 1U] == after.customStats[changeSlot - 1U]) continue;
            const PetStatSnapshot &snapshot = edge[5] == 1 ? before : edge[5] == 2 ? after : result.values;
            const RuntimeValueContext context = makeRuntimeValueContext(
                snapshot.customStats, activeMask, snapshot.stage_days, snapshot.speciesSlot, snapshot.outfitSlot);
            if (!matchesConditions(file, events, readU16(edge + 2), edge[4], context, hasNext)) return false;
            if (hasNext) {
                nodeIndex = readU16(edge);
                break;
            }
        }
        if (!hasNext) return true;
    }
    return false;
}
} // namespace

bool settleStatEvents(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                      const PetStatSnapshot &before, const PetStatSnapshot &after,
                      PetStatEventResult &result) {
    result.values = after;
    result.values.activeStatEvent = before.activeStatEvent;
    result.terminal = false;
    result.pageCount = 0;
    if (events.statEventTriggerCount == 0) return true;
    RuntimeRecords file;
    if (!file.open(sd)) return false;
    if (events.persistentStatEvents && before.activeStatEvent != kNoActiveStatEvent) {
        bool changed = before.stage_days != after.stage_days;
        for (uint8_t slot = 0; slot < config.statCount && !changed; ++slot)
            changed = before.customStats[slot] != after.customStats[slot];
        if (!changed) return true;
        return runEvent(file, events, config, before.activeStatEvent, before, after, result, true);
    }
    for (uint16_t index = 0; index < events.statEventTriggerCount && !result.terminal; ++index) {
        uint8_t trigger[8];
        if (!file.read(events.statEventTriggersOffset, index, trigger)) return false;
        const uint8_t slot = trigger[2];
        if (slot >= config.statCount) return false;
        if (!matchesTrigger(trigger[3], readU32(trigger + 4), before.customStats[slot], after.customStats[slot]))
            continue;
        if (!runEvent(file, events, config, readU16(trigger), before, after, result)) return false;
        if (events.persistentStatEvents) break;
    }
    return true;
}

bool readStatEventPage(SdFat *sd, const StatEventSettings &events, uint16_t index, StatEventPage &result) {
    RuntimeRecords file;
    static_assert(sizeof(StatEventPage) == 4);
    StatEventPage page;
    if (index >= events.statEventPageCount || !file.open(sd) ||
        !file.read(events.statEventPagesOffset, index, page)) return false;
    result = page;
    return true;
}

#if ENABLE_EVENT_LINKS
namespace {
struct Link {
    uint8_t kind, flags;
    uint16_t a, b, c, weight, reserved;
};
static_assert(sizeof(Link) == 12);

bool seen(const EventProgress &progress, uint16_t node) {
    return progress.history[node / 8] & (1U << (node % 8));
}

bool matchBranch(RuntimeRecords &file, const StatEventSettings &events, const PetBehaviorConfig &config,
                 const Link &link, PetStatEventResult &result, bool &matched) {
    uint8_t node[12], edge[8];
    const auto &state = result.values;
    const auto context = makeRuntimeValueContext(state.customStats, activePetBehaviorStatMask(config),
                                                  state.stage_days, state.speciesSlot, state.outfitSlot);
    if (!file.read(events.statEventNodesOffset, link.kind == 7 ? link.c : link.b, node) ||
        !file.read(events.statEventEdgesOffset, readU16(node), edge) ||
        !matchesConditions(file, events, readU16(edge + 2), edge[4], context, matched)) return false;
    return !matched || link.kind == 7 || applyNode(file, events, config, node, result);
}
}

bool readStartupAction(SdFat *sd, const StatEventSettings &events, uint16_t cursor, uint8_t &action) {
    RuntimeRecords file;
    Link link;
    if (!file.open(sd) || !file.read(events.linksOffset, events.linkCount + cursor, link)) return false;
    action = link.a;
    return true;
}

bool applyActionBranch(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                       uint8_t action, PetStatEventResult &result) {
    RuntimeRecords file;
    if (!file.open(sd)) return false;
    for (uint16_t i = 1; i < events.linkCount; ++i) {
        Link link;
        if (!file.read(events.linksOffset, i, link)) return false;
        if (link.kind != 8 || link.a != action) continue;
        bool matched;
        if (!matchBranch(file, events, config, link, result, matched)) return false;
        if (matched) {
            result.branch = link.c;
            result.branchTerminal = link.flags;
            break;
        }
    }
    return true;
}

bool settleEventLinks(SdFat *sd, const StatEventSettings &events, const PetBehaviorConfig &config,
                      const PetStatSnapshot &before, PetStatEventResult &result,
                      uint8_t action, bool daily, uint8_t option) {
    RuntimeRecords file;
    Link header, phase = {};
    if (!file.open(sd) || !file.read(events.linksOffset, 0, header)) return false;
    auto &progress = result.values.journey;
    uint16_t target = UINT16_MAX;
    const bool denied = action >= kDeniedAction && action < kChooseOption;
    const bool choosing = action == kChooseOption;
    if (daily) {
        progress.phase = 0;
        progress.entered = false;
        progress.dayDue = false;
    }
    if (header.a) {
        if (!file.read(events.linksOffset, 1 + progress.phase, phase)) return false;
        progress.idle = phase.c + 1;
    }
    if (action == kEnterPhase) {
        progress.entered = true;
        if (header.a) target = phase.a;
    } else if (choosing) {
        target = progress.firstOption + option;
    }
    if (!choosing) progress.interaction = action < kDeniedAction && !daily;
    uint16_t total = 0;
    for (uint16_t i = 1 + header.a; i < events.linkCount; ++i) {
        Link link;
        if (!file.read(events.linksOffset, i, link)) return false;
        if (link.kind == 2 && daily && (!link.b || link.b == before.speciesSlot)
            && (link.c == UINT16_MAX || seen(progress, link.c)) && (!link.flags || !seen(progress, link.a))) {
            total += link.weight;
            if (FirmwareRandom::below(total) < link.weight) target = link.a;
        }
        if (choosing && link.kind == 9 && link.b == progress.firstOption) {
            progress.history[link.a / 8] |= 1U << (link.a % 8);
            if (header.a && progress.interaction && phase.b == link.a) progress.advance = true;
        }
        if (link.kind == 6 && denied && link.a == action - kDeniedAction) target = link.b;
        if (link.a != action) continue;
        if (link.kind == 3) target = link.b;
        if (link.kind == 7 && result.values.requestedRoute == UINT16_MAX) {
            bool eligible = !link.flags;
            if (!eligible && link.weight == before.speciesSlot && target == UINT16_MAX &&
                !matchBranch(file, events, config, link, result, eligible)) return false;
            if (eligible) result.values.requestedRoute = link.b;
        }
    }
    const bool presentationOnly = denied || result.branchTerminal ||
        (target == UINT16_MAX && result.branch != UINT16_MAX && (!header.a || phase.b == UINT16_MAX));
    if (result.branchTerminal || target == UINT16_MAX) target = result.branch;
    if (presentationOnly && target != UINT16_MAX) {
        // Denial and legacy cutscenes play the unconditional path without changing stats.
        for (uint16_t remaining = events.statEventNodeCount; remaining; --remaining) {
            uint8_t node[12];
            if (!file.read(events.statEventNodesOffset, target, node) ||
                !appendPages(node, result.pages, result.pageCount)) return false;
            if (!node[8]) break;
            uint8_t edge[8];
            if (!file.read(events.statEventEdgesOffset, readU16(node) + node[8] - 1, edge)) return false;
            if (edge[4]) break;
            target = readU16(edge);
        }
        target = UINT16_MAX;
    }
    if (target != UINT16_MAX) {
        uint8_t route = 0;
        const auto after = result.values;
        if (!runEvent(file, events, config, target, before, after, result, false, &route,
                      header.a && progress.interaction ? phase.b : UINT16_MAX)) return false;
        if (progress.options) return true;
        if (route) result.values.requestedRoute = route - 1;
        if (progress.advance) {
            progress.advance = false;
            progress.entered = false;
            if (progress.phase + 1 == header.a) progress.dayDue = true;
            else ++progress.phase;
        }
    }
    result.terminal |= result.branchTerminal;
    return true;
}

bool readChoicePage(SdFat *sd, const StatEventSettings &events, uint8_t option, uint8_t &frame, StatEventPage &page) {
    RuntimeRecords file;
    uint8_t node[12];
    if (!file.open(sd) || !file.read(events.statEventNodesOffset, option, node)) return false;
    if (frame == node[10]) frame = 0;
    return readStatEventPage(sd, events, readU16(node + 4) + frame, page);
}

bool deathEventPages(SdFat *sd, const StatEventSettings &events, uint16_t *pages, uint8_t &count) {
    RuntimeRecords file;
    if (!file.open(sd)) return false;
    for (uint16_t i = 1; i < events.linkCount; ++i) {
        Link link;
        if (!file.read(events.linksOffset, i, link)) return false;
        if (link.kind != 5) continue;
        if (link.a == UINT16_MAX) pages[count++] = kDeathPage;
        else {
            uint8_t node[12];
            if (!file.read(events.statEventNodesOffset, link.a, node) || !appendPages(node, pages, count)) return false;
        }
    }
    return true;
}
#endif
#endif
