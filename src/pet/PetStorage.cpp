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

enum class Slot : uint8_t { Missing, Incompatible, Corrupt, IoError, Valid };

// Switching firmware profiles can change the structure size. Only an intact
// snapshot of another version is evidence of a format change. Use the caller's
// buffer for the CRC so a larger profile doesn't increase the boot stack.
Slot checkOtherFormat(SdBaseFile &file, size_t size, PersistedPetState &scratch)
{
    // v19..v34: base through shop + collection + capture + event progress.
    if (size < 136 || size > 616 || size % 8) return Slot::Corrupt;
    auto *bytes = reinterpret_cast<uint8_t *>(&scratch);
    uint32_t crc = UINT32_MAX;
    size_t remaining = size;
    while (remaining > 8)
    {
        const size_t count = remaining - 8 < sizeof(scratch) ? remaining - 8 : sizeof(scratch);
        if (file.read(bytes, count) != static_cast<int>(count)) return Slot::IoError;
        if (remaining == size && (scratch.magic != Pet::kPetStateMagic ||
            scratch.version == Pet::kPetStateVersion || scratch.version < 19 || scratch.version > 34))
            return Slot::Corrupt;
        crc = Integrity::crc32Update(crc, bytes, count);
        remaining -= count;
    }
    // The trailing CRC may be followed by four bytes of alignment padding.
    uint32_t tail[2];
    if (file.read(tail, sizeof(tail)) != sizeof(tail)) return Slot::IoError;
    return ~crc == tail[0] ||
        ~Integrity::crc32Update(crc, reinterpret_cast<const uint8_t *>(tail), 4) == tail[1]
        ? Slot::Incompatible : Slot::Corrupt;
}

Slot readSlot(SdFat *sd, const char *path, PersistedPetState &state)
{
    SdBaseFile file;
    if (!file.open(sd, path, FILE_READ))
        return sd->exists(path) || sd->sdErrorCode() ? Slot::IoError : Slot::Missing;
    const size_t size = file.fileSize();
    for (const auto &format : readableFormats)
    {
        if (size != format.bytes) continue;
        state = {};
        const int count = file.read(&state, size);
        file.close();
        if (count != static_cast<int>(size)) return Slot::IoError;
        if (state.magic != Pet::kPetStateMagic) return Slot::Corrupt;
        auto *bytes = reinterpret_cast<uint8_t *>(&state);
        uint32_t storedCrc;
        memcpy(&storedCrc, bytes + format.crcOffset, sizeof(storedCrc));
        if (Integrity::crc32(bytes, format.crcOffset) != storedCrc) return Slot::Corrupt;
        if (state.version != format.version) return Slot::Incompatible;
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
        return Slot::Valid;
    }
    const Slot other = checkOtherFormat(file, size, state);
    file.close();
    return other;
}

Slot readStateSlot(SdFat *sd, const char *path, PersistedPetState &state)
{
    const Slot result = readSlot(sd, path, state);
    return result == Slot::IoError ? readSlot(sd, path, state) : result;
}

#if ENABLE_READ_ONLY_SAVE_RECOVERY
bool clearReadOnly(SdFat *sd, const char *path)
{
    // An unrelated open failure must never delete a previously valid backup.
    SdBaseFile stale;
    if (!stale.open(sd, path, O_RDONLY))
        return false;
    const int attributes = stale.attrib();
    const bool madeWritable = attributes >= 0 && (attributes & FS_ATTRIB_READ_ONLY) &&
                              stale.attrib(static_cast<uint8_t>(
                                  attributes & ~FS_ATTRIB_READ_ONLY));
    stale.close();
    return madeWritable;
}
#endif

bool writeStateSlot(SdFat *sd, const char *path, PersistedPetState &state)
{
    SdBaseFile f;
    if (!f.open(sd, path, O_WRONLY | O_CREAT))
    {
#if ENABLE_READ_ONLY_SAVE_RECOVERY
        if (!clearReadOnly(sd, path) || !f.open(sd, path, O_WRONLY | O_CREAT))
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
    // Keep the original on-card format. The CRC covers the real magic, but
    // don't publish it until the full candidate has been synchronized.
    state.magic = 0;
    const auto *bytes = reinterpret_cast<const uint8_t *>(&state);
    const size_t written = f.write(bytes, sizeof(state));
    bool committed = false;
    if (written == sizeof(state) && f.sync() && f.seekSet(0))
    {
        state.magic = Pet::kPetStateMagic;
        committed = f.write(bytes, sizeof(state.magic)) == sizeof(state.magic) && f.sync();
        if (!committed && f.seekSet(0))
        {
            // Invalidate even if the directory entry cannot be removed.
            state.magic = 0;
            f.write(bytes, sizeof(state.magic));
            f.sync();
        }
    }
    const bool empty = f.fileSize() == 0;
    f.close();
    if (!committed && (written || empty)) sd->remove(path);
    return committed;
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
    if (!writeStateSlot(sd, path, state)) return false;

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

PetStorage::LoadResult PetStorage::restore(Pet &pet, uint32_t schemaFingerprint)
{
    if (!sd) return LoadResult::Failed;
    PersistedPetState stateA = {}, stateB = {};
    const Slot a = readStateSlot(sd, kStateSlotAPath, stateA);
    const Slot b = readStateSlot(sd, kStateSlotBPath, stateB);
    // An unreadable slot might be the newest. Never roll back and overwrite it.
    if (a == Slot::IoError || b == Slot::IoError) return LoadResult::Failed;
    if (a != Slot::Valid && b != Slot::Valid)
    {
        if (a == Slot::Corrupt || b == Slot::Corrupt) return LoadResult::Failed;
        nextSequence = 1;
        writeSlotA = a == Slot::Missing || b != Slot::Missing;
        return a == Slot::Missing && b == Slot::Missing ? LoadResult::Missing : LoadResult::Incompatible;
    }

    const bool useA = b != Slot::Valid || (a == Slot::Valid && isSequenceNewer(stateA.sequence, stateB.sequence));
    const auto &selected = useA ? stateA : stateB;
    // Even a new project writes the inactive slot first. Loading never deletes files.
    nextSequence = selected.sequence + 1;
    writeSlotA = !useA;
    if (selected.schemaFingerprint != schemaFingerprint) return LoadResult::Incompatible;
    return pet.restoreState(selected) ? LoadResult::Restored : LoadResult::Failed;
}
