#include "resources/detail/RuntimeTableFile.h"
#include "resources/RuntimeTableBehavior.h"
#include "common/SdBinaryRead.h"

namespace RuntimeTableInternal
{
namespace
{
constexpr char kRuntimeTablePath[] = "/runtime.bin";

struct DirectoryCache
{
    SdFat *card = nullptr;
    AssetData::RuntimeManifest manifest = {};
    RuntimeTableDirectory directory = {};
};

DirectoryCache cache;
static_assert(sizeof(DirectoryCache) <= 576, "Runtime directory cache RAM budget");

} // namespace

bool Source::read(uint32_t offset, uint8_t *destination, size_t count) const
{
    if (readSdAt(*file, offset, destination, count))
        return true;
    cache.card = nullptr;
    return false;
}

RuntimeTableFile::~RuntimeTableFile() { file_.close(); }

bool RuntimeTableFile::open(SdFat *sd, const AssetData::RuntimeManifest &manifest)
{
    if (sd == nullptr || !file_.open(kRuntimeTablePath, FILE_READ))
    {
        cache.card = nullptr;
        return false;
    }
    return readDirectory(sd, manifest);
}

bool RuntimeTableFile::readDirectory(SdFat *sd, const AssetData::RuntimeManifest &manifest)
{
    const Source source = {&file_, file_.fileSize()};
    const RuntimeTableDirectory *directory = (cache.card == sd && cache.manifest.matches(manifest)) ? &cache.directory : nullptr;
    if (!readRuntimeTable(source, manifest, table_, directory))
    {
        cache.card = nullptr;
        return false;
    }
    cache.manifest = manifest;
    cache.directory = table_;
    cache.card = sd;
    return true;
}
bool RuntimeTableFile::openManifest(SdFat *sd, AssetData::RuntimeManifest &manifest)
{
    manifest = {};
    if (!sd || !file_.open(kRuntimeTablePath, FILE_READ))
    {
        cache.card = nullptr;
        return false;
    }
    const Source source = {&file_, file_.fileSize()};
    const bool decoded = readRuntimeManifest(source, manifest);
    if (!decoded || cache.card != sd || !cache.manifest.matches(manifest)) cache.card = nullptr;
    return decoded;
}
} // namespace RuntimeTableInternal

bool loadRuntimeManifest(SdFat *sd, AssetData::RuntimeManifest &manifest)
{
    RuntimeTableInternal::RuntimeTableFile file;
    return file.openManifest(sd, manifest);
}

bool loadRuntimeIdleButtons(SdFat *sd, uint32_t offset, ButtonBindings &bindings)
{
    using namespace RuntimeTableInternal;
    SdBaseFile file;
    uint8_t row[20];
    if (sd == nullptr || !file.open(kRuntimeTablePath, FILE_READ))
        return false;
    const bool loaded = Source{&file, file.fileSize()}.read(offset, row, sizeof(row));
    file.close();
    if (!loaded)
        return false;
    bindings = {};
    bindings.buttonCount = kPetBehaviorButtonCount;
    for (uint8_t slot = 0; slot < kPetBehaviorButtonCount; ++slot)
    {
        auto &button = bindings.buttons[slot];
        button.active = true;
        button.kind = static_cast<PetBehaviorButtonKind>(row[4 + slot * 2]);
        const uint8_t target = row[5 + slot * 2];
        button.actionSlot = target;
        button.systemCommandId = static_cast<RuntimeSystemCommandId>(target);
#if ENABLE_PROJECT_MENUS
        button.menuSlot = target;
#endif
    }
    return true;
}
