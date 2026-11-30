#pragma once

#include "common/AppProfile.h"
#if ENABLE_SHOP
#include <SdFat.h>
#include <stdint.h>

class Renderer;
namespace AssetData { struct AssetFrameAddress; }

enum class ShopConfirmationNotice : uint8_t { None, Species, Condition, Owned, Capacity, Funds };

bool drawShopConfirmation(SdBaseFile &file, uint32_t offset, uint16_t entry, bool returning,
                          uint16_t owned, ShopConfirmationNotice notice, Renderer &renderer,
                          const AssetData::AssetFrameAddress &background, bool buttonsOnly);
#endif
