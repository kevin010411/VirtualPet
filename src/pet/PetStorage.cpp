#include "pet/PetStorage.h"
#include "common/Crc32.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace
{
constexpr const char *kStateSlotAPath = "/state_a.bin";
constexpr const char *kStateSlotBPath = "/state_b.bin";
constexpr size_t kLegacyStateSize = ENABLE_SHOP ? 304 : 136;
#if ENABLE_COLLECTION_GAME_EVENTS
constexpr size_t kLegacyCrcOffset = offsetof(PersistedPetState, collectionProgressFingerprint);
static_assert(kLegacyCrcOffset == (ENABLE_SHOP ? 296 : 132), "Legacy pet state prefix moved");
constexpr size_t kPreCaptureStateSize = ENABLE_SHOP ? 560 : 400;
#else
constexpr size_t kPreCaptureStateSize = kLegacyStateSize;
#endif
#if ENABLE_CAPTURE_GAME
constexpr size_t kPreCaptureCrcOffset = offsetof(PersistedPetState, captureTargetFingerprint);
static_assert(kPreCaptureCrcOffset == (ENABLE_COLLECTION_GAME_EVENTS
    ? (ENABLE_SHOP ? 556 : 392) : (ENABLE_SHOP ? 296 : 132)), "Pre-capture pet state prefix moved");
#else
#if ENABLE_EVENT_LINKS
static_assert(sizeof(PersistedPetState) == kPreCaptureStateSize + sizeof(EventProgress), "Unexpected event state layout");
#else
static_assert(sizeof(PersistedPetState) == kPreCaptureStateSize, "Unexpected pet state layout");
#endif
#endif

// Each older save ends with its CRC where the next format adds a fingerprint.
struct SaveFormat
{
    uint16_t bytes;
    uint16_t version;
    uint16_t crcOffset;
};
constexpr SaveFormat currentFormat = {
    sizeof(PersistedPetState), Pet::kPetStateVersion, offsetof(PersistedPetState, crc32)};
constexpr SaveFormat readableFormats[] = {
    currentFormat,
#if ENABLE_COLLECTION_GAME_EVENTS
    {kLegacyStateSize, Pet::kPetStateBaseVersion, kLegacyCrcOffset},
#endif
#if ENABLE_CAPTURE_GAME
    {kPreCaptureStateSize, Pet::kPetStatePreCaptureVersion, kPreCaptureCrcOffset},
#endif
};

bool isSequenceNewer(uint32_t candidate, uint32_t current)
{
    return static_cast<int32_t>(candidate - current) > 0;
}

bool readStateSlot(SdFat *sd, const char *path, PersistedPetState &state)
{
    SdBaseFile file;
    if (!file.open(sd, path, FILE_READ)) return false;
    const size_t size = file.fileSize();
    for (const auto &format : readableFormats)
    {
        if (size != format.bytes) continue;
        state = {};
        const int count = file.read(&state, size);
        file.close();
        if (count != static_cast<int>(size) || state.magic != Pet::kPetStateMagic ||
            state.version != format.version) return false;
        auto *bytes = reinterpret_cast<uint8_t *>(&state);
        uint32_t storedCrc;
        memcpy(&storedCrc, bytes + format.crcOffset, sizeof(storedCrc));
        if (Integrity::crc32(bytes, format.crcOffset) != storedCrc) return false;
        if (format.version != Pet::kPetStateVersion)
        {
            state.version = Pet::kPetStateVersion;
            memset(bytes + format.crcOffset, 0, sizeof(storedCrc));
#if ENABLE_COLLECTION_GAME_EVENTS
            // Legacy tail padding may overlap the first progress counter.
            if (format.version == Pet::kPetStateBaseVersion)
                memset(state.collectionProgress, 0, sizeof(state.collectionProgress));
#endif
        }
        return true;
    }
    file.close();
    return false;
}

#if ENABLE_READ_ONLY_SAVE_RECOVERY
bool removeStateSlot(SdFat *sd, const char *path)
{
    if (sd == nullptr || !sd->exists(path))
        return true;
    if (sd->remove(path))
        return true;

    // A corrupt save copied from another host can retain the FAT read-only
    // attribute. It is app-owned state, so clear that attribute before the
    // retry instead of permanently preventing a fresh pet from starting.
    SdBaseFile stale;
    if (!stale.open(sd, path, O_RDONLY))
        return false;
    const int attributes = stale.attrib();
    const bool madeWritable = attributes >= 0 &&
                              stale.attrib(static_cast<uint8_t>(
                                  attributes & ~FS_ATTRIB_READ_ONLY));
    stale.close();
    return madeWritable && sd->remove(path);
}
#endif

void discardSave(SdFat *sd)
{
#if ENABLE_READ_ONLY_SAVE_RECOVERY
    removeStateSlot(sd, kStateSlotAPath);
    removeStateSlot(sd, kStateSlotBPath);
#else
    sd->remove(kStateSlotAPath);
    sd->remove(kStateSlotBPath);
#endif
}

bool writeStateSlot(SdFat *sd, const char *path, const PersistedPetState &state)
{
    SdBaseFile f;
    if (!f.open(sd, path, O_WRONLY | O_CREAT))
    {
#if ENABLE_READ_ONLY_SAVE_RECOVERY
        if (!sd->exists(path) || !removeStateSlot(sd, path) ||
            !f.open(sd, path, O_WRONLY | O_CREAT | O_TRUNC))
            return false;
#else
        return false;
#endif
    }

    // Reuse the inactive slot's allocated clusters. Only an oversized file
    // needs truncation for the exact-size check on the next load.
    if (f.fileSize() > sizeof(state))
    {
        f.close();
        if (!f.open(sd, path, O_WRONLY | O_CREAT | O_TRUNC))
            return false;
    }
    const size_t written = f.write(reinterpret_cast<const uint8_t *>(&state), sizeof(state));
    const bool synced = written == sizeof(state) && f.sync();
    f.close();
    return synced;
}
} // namespace

PetStorage::PetStorage(SdFat *ref_sd) : sd(ref_sd) {}

bool PetStorage::save(const Pet &pet)
{
    attemptedSaveSlot = writeSlotA ? 'A' : 'B';
    attemptedSaveSequence = nextSequence;

    if (sd == nullptr)
        return false;

    PersistedPetState state = pet.persistentState();
    state.sequence = nextSequence;
    state.crc32 = Integrity::crc32(reinterpret_cast<const uint8_t *>(&state), currentFormat.crcOffset);

    const char *path = writeSlotA ? kStateSlotAPath : kStateSlotBPath;
    if (!writeStateSlot(sd, path, state))
    {
        // A complete buffered write followed by failed sync must not become a
        // valid newer commit on the next boot. The other slot is the last
        // successful transaction; remove only this attempted candidate.
        sd->remove(path);
        return false;
    }

    ++nextSequence;
    writeSlotA = !writeSlotA;
    return true;
}

char PetStorage::lastSaveSlot() const
{
    return attemptedSaveSlot;
}

uint32_t PetStorage::lastSaveSequence() const
{
    return attemptedSaveSequence;
}

bool PetStorage::load(Pet &pet, uint32_t schemaFingerprint)
{
    if (sd == nullptr)
        return false;

    PersistedPetState stateA = {};
    PersistedPetState stateB = {};
    const bool hasA = readStateSlot(sd, kStateSlotAPath, stateA);
    const bool hasB = readStateSlot(sd, kStateSlotBPath, stateB);

    if (!hasA && !hasB)
    {
        if (sd->exists(kStateSlotAPath) || sd->exists(kStateSlotBPath))
            discardSave(sd);
        return false;
    }

    const PersistedPetState &selected = (!hasB || (hasA && isSequenceNewer(stateA.sequence, stateB.sequence)))
                                           ? stateA
                                           : stateB;
    if (selected.schemaFingerprint != schemaFingerprint)
    {
        discard();
        return false;
    }
    const bool selectedSlotA = (&selected == &stateA);
    if (!pet.restoreState(selected))
        return false;

    nextSequence = selected.sequence + 1;
    writeSlotA = !selectedSlotA;
    return true;
}

void PetStorage::discard()
{
    if (sd != nullptr)
        discardSave(sd);
    nextSequence = 1;
    writeSlotA = true;
}
