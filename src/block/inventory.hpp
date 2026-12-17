#pragma once

#include "block/item.hpp"

#include <array>
#include <cstdint>

namespace world {

class Inventory {
public:
    static constexpr size_t HotbarSize = 10;
    static constexpr size_t MainSize   = 26;
    static constexpr size_t TotalSize  = HotbarSize + MainSize;

    Inventory() = default;

    uint16_t addItem(ItemId id, uint16_t count);
    uint16_t removeItem(ItemId id, uint16_t count);
    uint16_t removeFromSlot(size_t slot, uint16_t count);

    void clear();

    ItemStack&       slot(size_t i)       noexcept { return slots_[i]; }
    const ItemStack& slot(size_t i) const noexcept { return slots_[i]; }

    ItemStack&       selected()       noexcept { return slots_[selectedHotbarSlot_]; }
    const ItemStack& selected() const noexcept { return slots_[selectedHotbarSlot_]; }

    int  selectedHotbarSlot() const noexcept { return selectedHotbarSlot_; }
    void setSelectedHotbarSlot(int slot) noexcept;

    bool isEmpty() const noexcept;

    uint64_t revision() const noexcept { return revision_; }

private:
    std::array<ItemStack, TotalSize> slots_{};
    int      selectedHotbarSlot_ = 0;
    uint64_t revision_ = 0;
};

}
