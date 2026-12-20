#include "pet/PetStorage.h"
#include "common/Crc32.h"
#include <cassert>
#include <cstdio>
#include <cstring>

#include "platform/VoltageMonitor.h"
#include "platform/McuPower.h"
static int failSample = 0;
VoltageState McuPower::sampleVoltage() {
    return failSample && --failSample == 0 ? VoltageState::Critical : VoltageState::Normal;
}

using Result = PetStorage::LoadResult;
using Bytes = std::vector<uint8_t>;
constexpr const char *A = "/state_a.bin", *B = "/state_b.bin";
constexpr uint32_t schema = 123;

// Start with the real writer's bytes. Only the sequence rollover tests rebuild CRC.
Bytes snapshot(uint32_t days, uint32_t writes)
{
    Pet pet;
    pet.setDefaultState(schema);
    pet.setStageDays(days);
    SdFat sd;
    PetStorage writer(&sd);
    for (uint32_t i = 0; i < writes; ++i) assert(writer.save(pet));
    auto file = sd.open(writes % 2 ? A : B, FILE_READ);
    Bytes bytes(sizeof(PersistedPetState));
    assert(file.read(bytes.data(), bytes.size()) == int(bytes.size()));
    return bytes;
}

void seed(SdFat &sd, const char *name, const Bytes &bytes)
{
    auto file = sd.open(name, O_WRONLY | O_CREAT | O_TRUNC);
    assert(file.write(bytes.data(), bytes.size()) == bytes.size());
    file.close();
}

void sequence(Bytes &bytes, uint32_t seq)
{
    constexpr auto at = offsetof(PersistedPetState, crc32);
    memcpy(bytes.data() + offsetof(PersistedPetState, sequence), &seq, sizeof(seq));
    const auto crc = Integrity::crc32(bytes.data(), at);
    memcpy(bytes.data() + at, &crc, sizeof(crc));
}

int main()
{
    const Bytes old = snapshot(36, 1), latest = snapshot(37, 2), next = snapshot(38, 3);
    const size_t covered = offsetof(PersistedPetState, crc32) + sizeof(uint32_t);
    {
        SdFat sd;
        seed(sd, A, latest);
        for (auto p : {B, "/state_c.bin", "/state_d.bin"}) seed(sd, p, Bytes(16));
        Pet pet;
        PetStorage storage(&sd);
        assert(storage.restore(pet, schema) == Result::Failed && storage.full());
        assert(storage.hasReadOnlyPreview() && pet.stageDays() == 37 && !storage.save(pet));
    }
    for (int phase : {1, 2}) {
        SdFat sd;
        seed(sd, A, old);
        seed(sd, B, latest);
        Pet pet, reboot;
        PetStorage writer(&sd);
        assert(writer.load(pet, schema));
        pet.setStageDays(38);
        failSample = phase;
        assert(!writer.save(pet) && !failSample);
        assert(PetStorage(&sd).load(reboot, schema) && reboot.stageDays() == 37);
        assert(writer.save(pet) && writer.lastSaveSlot() == 'A');
        assert(PetStorage(&sd).load(reboot, schema) && reboot.stageDays() == 38);
    }
    puts("[PASS] low voltage before open and before marker, then retry same slot");
    for (bool swap : {false, true}) {
        SdFat sd;
        auto foreign = latest;
        foreign[offsetof(PersistedPetState, schemaFingerprint)] ^= 1;
        sequence(foreign, 2);
        seed(sd, swap ? B : A, old);
        seed(sd, swap ? A : B, foreign);
        Pet pet;
        PetStorage storage(&sd);
        assert(storage.load(pet, schema) && pet.stageDays() == 36);
        pet.setStageDays(77);
        assert(storage.save(pet) && storage.lastSaveSlot() == 'C');
        assert(PetStorage(&sd).load(pet, schema ^ 1) && pet.stageDays() == 37);
        assert(PetStorage(&sd).load(pet, schema) && pet.stageDays() == 77);
        sd.failReads("/state_c.bin", 2);
        assert(storage.restore(pet, schema) == Result::Failed);
        assert(storage.hasReadOnlyPreview() && pet.stageDays() == 36);
        assert(!storage.save(pet) && !storage.canStartSeparately());
    }
    puts("[PASS] foreign newest in either slot, reserve commit, read-only fallback");
    int failures = 0, unsafe = 0;
    size_t firstBad = covered, lastBad = 0;
    // Abrupt power loss cannot run the failed-write cleanup. Test both an empty
    // target and a third write reusing A with an old suffix still on disk.
    for (size_t n = 0; n <= old.size(); ++n)
    {
        for (bool reuse : {false, true})
        {
            SdFat sd;
            const Bytes &incoming = reuse ? next : latest;
            Bytes torn = reuse ? old : Bytes(n);
            if (n) memcpy(torn.data(), incoming.data(), n);
            seed(sd, A, reuse ? torn : old);
            if (reuse) seed(sd, B, latest);
            else seed(sd, B, torn);
            Pet pet;
            const uint32_t expected = (reuse ? 37 : 36) + int(torn == incoming);
            assert(PetStorage(&sd).restore(pet, schema) == Result::Restored);
            assert(pet.stageDays() == expected);
        }
    }
    printf("[PASS] %zu cuts including stale tails (%zu-byte save)\n", 2 * (old.size()+1), old.size());
    // Interrupt the real two-phase writer on each byte. At the last byte the
    // stub already exposes the complete marker, even before the final sync.
    const size_t total = old.size() + sizeof(PersistedPetState::magic);
    for (size_t n = 0; n <= total; ++n)
    {
        for (bool reuse : {false, true})
        {
            SdFat sd;
            seed(sd, A, old);
            if (reuse) seed(sd, B, latest);
            Pet pet;
            PetStorage writer(&sd);
            assert(writer.load(pet, schema));
            pet.setStageDays(38);
            sd.cutAfter(int(n));
            try
            {
                writer.save(pet);
                assert(false && "expected power cut");
            }
            catch (const PowerCut &) {}
            Pet reboot;
            assert(PetStorage(&sd).load(reboot, schema));
            assert(reboot.stageDays() == (n == total ? 38u : (reuse ? 37u : 36u)));
        }
    }
    printf("[PASS] %zu actual writer interruptions including partial commit marker\n", 2*(total+1));
    for (size_t i = 0; i < covered * 8; ++i)
    {
        Bytes bad = latest;
        bad[i/8] ^= 1U << (i%8);
        SdFat sd;
        seed(sd, B, bad);
        Pet pet;
        const auto status = PetStorage(&sd).restore(pet, schema);
        assert(sd.exists(B));
        if (status != Result::Failed)
        {
            if (!unsafe) firstBad = i/8;
            lastBad = i/8;
            assert(status == Result::Incompatible);
            ++unsafe;
        }
        seed(sd, A, old);
        assert(PetStorage(&sd).restore(pet, schema) == Result::Restored && pet.stageDays() == 36);
    }
    printf("[PASS] %zu single-bit errors with backup\n", covered*8);
    if (unsafe) printf("[TRACE] only B, single-bit errors at offsets %zu..%zu treated as incompatible\n",
                       firstBad, lastBad);
    printf("[%s] single-slot bit errors allowing fresh start: %d/%zu (version offset=%zu)\n",
        unsafe ? "FAIL" : "PASS", unsafe, covered*8, offsetof(PersistedPetState, version));
    failures += unsafe != 0;
    int truncated = 0;
    for (size_t n = 0; n < old.size(); ++n)
    {
        SdFat sd;
        seed(sd, A, Bytes(old.begin(), old.begin()+n));
        Pet pet;
        const auto status = PetStorage(&sd).restore(pet, schema);
        assert(status == Result::Failed || status == Result::Incompatible);
        truncated += status == Result::Incompatible;
    }
    printf("[%s] single-slot truncated prefixes classified incompatible: %d/%zu\n",
        truncated ? "FAIL" : "PASS", truncated, old.size());
    failures += truncated != 0;
    {
        // Switching between complete v19/v20 profiles is still supported.
        // v20 has four tail padding bytes, v19 has none.
        const uint16_t otherVersion = ENABLE_SHOP ? 19 : 20;
        const size_t crcAt = ENABLE_SHOP ? 132 : 296;
        Bytes other(ENABLE_SHOP ? 136 : 304, 0);
        memcpy(other.data(), old.data(), 4);
        memcpy(other.data()+4, &otherVersion, sizeof(otherVersion));
        const uint32_t crc = Integrity::crc32(other.data(), crcAt);
        memcpy(other.data()+crcAt, &crc, sizeof(crc));
        SdFat sd;
        seed(sd, A, other);
        Pet pet;
        PetStorage storage(&sd);
        assert(storage.restore(pet, schema) == Result::Incompatible);
        sd.corrupt(A);
        assert(storage.restore(pet, schema) == Result::Failed);
        seed(sd, A, old);
        assert(storage.restore(pet, schema + 1) == Result::Incompatible);
        assert(storage.save(pet) && storage.lastSaveSlot() == 'B');
        puts("[PASS] intact and damaged alternate profiles, new schema preserves old slot");
    }
    for (unsigned n = 0; n < 4; ++n)
    {
        for (bool newerA : {false,true})
        {
            auto older = old, newer = latest;
            const uint32_t seq = UINT32_MAX - 2 + n;
            sequence(older, seq);
            sequence(newer, seq+1);
            SdFat sd;
            seed(sd, newerA ? B : A, older);
            seed(sd, newerA ? A : B, newer);
            Pet pet;
            PetStorage reboot(&sd);
            assert(reboot.restore(pet, schema) == Result::Restored && pet.stageDays() == 37);
            assert(reboot.save(pet) && reboot.lastSaveSequence() == seq+2);
            assert(reboot.lastSaveSlot() == (newerA ? 'B' : 'A'));
        }
    }
    puts("[PASS] 8 sequence rollover cases and next write");
    for (int a = 0; a <= 2; ++a)
        for (int b = 0; b <= 2; ++b)
        {
            SdFat sd;
            seed(sd, A, old);
            seed(sd, B, latest);
            sd.failReads(A,a);
            sd.failReads(B,b);
            Pet pet;
            const auto result = PetStorage(&sd).restore(pet, schema);
            if (a == 2 || b == 2) assert(result == Result::Failed);
            else assert(result == Result::Restored && pet.stageDays() == 37);
            assert(sd.exists(A) && sd.exists(B));
        }
    puts("[PASS] 9 paired read failure combinations");
    // Seeded corruption and real two-phase write interruption at varying offsets.
    uint32_t rng = 0x53445341;
    for (int i = 0; i < 1000; ++i) {
        rng = rng * 1664525u + 1013904223u;
        SdFat sd;
        auto bad = latest;
        bad[(rng >> 8) % covered] ^= 1u << (rng & 7);
        seed(sd, A, old);
        seed(sd, B, bad);
        Pet pet;
        PetStorage writer(&sd);
        assert(writer.load(pet, schema) && pet.stageDays() == 36);
        pet.setStageDays(38);
        const size_t cut = rng % (total + 1);
        sd.cutAfter(int(cut));
        try { writer.save(pet); assert(false); } catch (const PowerCut &) {}
        assert(PetStorage(&sd).load(pet, schema));
        assert(pet.stageDays() == (cut == total ? 38u : 36u));
    }
    puts("[PASS] 1000 seeded corruptions plus 1000 writer interruptions");
    {
        SdFat sd;
        seed(sd, A, old);
        seed(sd, B, latest);
        Pet pet;
        PetStorage writer(&sd);
        assert(writer.load(pet, schema) && pet.stageDays() == 37);
        // An open failure occurs before any bytes of the inactive slot change.
        sd.failOpen(0x11, 0x22);
        pet.setStageDays(38);
        assert(!writer.save(pet) && writer.lastSaveSlot() == 'A');
        sd.clearCardError();
        Pet normal;
        assert(PetStorage(&sd).load(normal, schema) && normal.stageDays() == 37);
        sd.corrupt(B);
        Pet fallback;
        const bool ok = PetStorage(&sd).load(fallback, schema) && fallback.stageDays() == 36;
        printf("[%s] failed open A, A exists=%d, intact B day=37, fallback after B damage=%s\n",
               ok ? "PASS" : "FAIL", int(sd.exists(A)), ok ? "day 36" : "unavailable");
        failures += !ok;
    }
    for (bool block : {false, true})
    {
        SdFat sd;
        Pet pet;
        pet.setDefaultState(schema);
        pet.setStageDays(36);
        PetStorage writer(&sd);
        assert(writer.save(pet));
        pet.setStageDays(37);
        sd.failSync(0x55, 0x66);
        if (block) sd.blockRemove();
        assert(!writer.save(pet));
        sd.clearCardError();
        Pet reboot;
        const bool loaded = PetStorage(&sd).load(reboot, schema);
        const bool ok = loaded && reboot.stageDays() == 36;
        printf("[%s] sync failed, remove=%s, candidate=%c seq=%u, reboot day=%u (expected 36)\n",
            ok ? "PASS" : "FAIL", block ? "blocked" : "allowed", writer.lastSaveSlot(),
            unsigned(writer.lastSaveSequence()), unsigned(reboot.stageDays()));
        failures += !ok;
    }
    for (bool block : {false, true})
    {
        SdFat sd;
        seed(sd, A, old);
        seed(sd, B, latest);
        Pet pet;
        PetStorage writer(&sd);
        assert(writer.load(pet, schema) && pet.stageDays() == 37);
        pet.setStageDays(38);
        sd.failSyncAt(2);
        if (block) sd.blockRemove();
        assert(!writer.save(pet));
        Pet restored;
        assert(PetStorage(&sd).load(restored, schema) && restored.stageDays() == 37);
        sd.failSyncAt(0);
        assert(writer.save(pet) && writer.lastSaveSlot() == 'A' && writer.lastSaveSequence() == 3);
        assert(PetStorage(&sd).load(restored, schema) && restored.stageDays() == 38);
    }
    puts("[PASS] final marker sync failure with/without removal, then successful retry");
    return failures ? 1 : 0;
}
