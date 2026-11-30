#pragma once

#include "shop/ShopConfirmation.h"

class Pet;
class ShopData;

struct ShopPurchase
{
    uint32_t price;
    uint16_t quantity, owned;
    uint8_t item;
    ShopConfirmationNotice notice;
};

bool readShopPurchase(const ShopData &data, SdBaseFile &file, uint8_t product,
                      const Pet &pet, uint32_t minimumBalance, ShopPurchase &purchase);
