#include <assert.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "controller/StatusSetContract.h"
#include "controller/SystemCommandCatalog.h"
#include "appearance/RuntimeTableAppearance.h"
#include "appearance/SdAppearanceLoader.h"
#include "pet/PetBehaviorRuntimeRules.h"
#include "../host_runtime_contract.h"
#include "game/InstructionResponse.h"

namespace AssetData
{
bool sameBundleId(const BundleId &left, const BundleId &right)
{
    for (uint8_t index = 0; index < sizeof(left.bytes); ++index)
        if (left.bytes[index] != right.bytes[index])
            return false;
    return true;
}

// Behavior fixtures do not mount asset packs. The complete SD-loader tests own
// physical pack resolution; this seam only makes the behavior reader linkable.
bool animationReferenceExists(BundleReader &, const AnimationRef &, uint8_t)
{
    return true;
}
} // namespace AssetData

BundleReader::BundleReader(SdFat *sd, uint8_t *scratch, size_t scratchSize)
    : sd_(sd), scratch_(scratch), scratchSize_(scratchSize)
{
}

bool BundleReader::configureBundle(const AssetData::BundleId &bundleId)
{
    bundleId_ = bundleId;
    bundleConfigured_ = true;
    return true;
}

const char *BundleReader::firstErrorResource() const
{
    return firstErrorResource_;
}

#include "resources/detail/RuntimeTableReader.h"
#include <stdio.h>
using namespace RuntimeTableInternal;
int main(int argc,char **argv)
{
    assert(argc==3);
    for(int card=1;card<=2;++card) {
        std::ifstream input(argv[card],std::ios::binary);assert(input);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
        SdFat sd(bytes.data(), bytes.size());
        AssetData::RuntimeManifest manifest = {};
        assert(loadRuntimeManifest(&sd, manifest));
        for (uint8_t version : {22, 23, 24, 25, 26, 27})
        {
            auto incompatible = bytes;
            incompatible[4] = version;
            incompatible[5] = 0;
            SdFat rejected(incompatible.data(), incompatible.size());
            AssetData::RuntimeManifest rejectedManifest = {};
            assert(!loadRuntimeManifest(&rejected, rejectedManifest));
        }
        SdFat original(bytes.data(), bytes.size());
        RuntimeContract config ={};
        const bool accepted=loadFixtureContract(original, manifest, 1, 1, config);
        assert(accepted==(card==1));
        if(accepted) assert(config.buttons.buttons[0].systemCommandId!=RuntimeSystemCommandId::InstructionResponse);
    }
    puts("[PASS] feature-disabled reader accepts the unused export and rejects the enabled maximum package");
    puts("[PASS] legacy Runtime Table v22 through v27 headers rejected");
}
