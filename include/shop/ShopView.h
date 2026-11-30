#pragma once

#include "display/DisplayRect.h"

class Pet;
class ShopData;
class Renderer;
struct PetBehaviorConfig;

struct ShopSelection
{
    enum class View : uint8_t { Closed, Browse, Confirm, Receipt };
    enum Footer : uint8_t {
        Browse = 1, CancelBuy, Buy, CancelUse, Use, Bought, Used, Locked,
        Funds, Full, Owned, Quantity, SaveFailed
    };
    static constexpr uint8_t navigation = 128;
    static constexpr uint8_t exitEntry = 129;

    uint8_t entries[66] = {};
    uint8_t count = 0, cursor = 0;
    bool inventory = false;
    bool cancel = true;
    View view = View::Closed;
    Footer receipt = Browse;

    uint8_t selected() const { return entries[cursor]; }
};

struct ShopPaintCache
{
    uint16_t paintedFrame = 0;
    uint16_t paintedRows[8 * 4] = {};
    DisplayRect paintedBounds = {};
    uint32_t paintedWallet = 0;
    uint16_t paintedQuantity = 0;
    bool paintedHasQuantity = false;
    ShopSelection::View paintedView = ShopSelection::View::Closed;
    ShopSelection::Footer paintedFooter = ShopSelection::Footer::Browse;
};

class ShopView
{
public:
    ShopView(Renderer &renderer, ShopPaintCache &cache, const ShopData &data, const ShopSelection &selection,
             const Pet &pet, const PetBehaviorConfig &config)
        : renderer(renderer), cache(cache), data(data), selection(selection), pet(pet), config(config) {}

    bool paint(bool full = false);
    bool moveConfirmation();

private:
    using Rect = DisplayRect;
    using View = ShopSelection::View;
    using Footer = ShopSelection::Footer;
    Renderer &renderer;
    ShopPaintCache &cache;
    const ShopData &data;
    const ShopSelection &selection;
    const Pet &pet;
    const PetBehaviorConfig &config;

    uint16_t frameFor(uint8_t entry) const;
    uint16_t confirmationFrame() const;
    bool show(uint16_t frame, Rect rect, const Rect *crop = nullptr);
    bool restoreBrowse(uint16_t frame, Rect dirty);
    bool paintConfirmation(uint16_t frame, uint8_t entry);
    bool paintConfiguredConfirmation(bool buttonsOnly = false);
    bool paintFooter(bool full = false);
};
