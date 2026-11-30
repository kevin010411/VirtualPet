#pragma once
#include <stdint.h>

namespace AssetData { struct RuntimeManifest; }
class Renderer;
class AssetResources;
class Pet;

enum class ScenePaint : uint8_t { Full, Left, Right, Restore, Inspect };

struct SceneCursor
{
    uint8_t position = 0;
    uint8_t action = 0;
    uint16_t target = 0;
    bool draw(Renderer &renderer, AssetResources &resources, const AssetData::RuntimeManifest &manifest, uint8_t page,
              ScenePaint paint, const Pet *collection = nullptr);
};
