// SPDX-License-Identifier: MIT
#pragma once
#include "purchase_plan.hpp"
#include "vendor_item.hpp"

namespace vendor_buy_all::rac1 {
struct Disc {
    const char* version;
    std::uint32_t mode, vendor, table, ammo, owned;
    const char* sound;
    // The vendor item. Executable globals: what the vendor's screens read for an item's name, icon
    // and price (the menu code has a price table of its own). Then the game's functions.
    std::uint32_t item_info, screen_prices;
    const char *icon_frame, *sprite, *rect, *centre_text, *status_text, *hud_flags;
};
// Executable globals: ammo and owned. Level-0 globals: mode, menu and item table.
// Sources: rac1-decomp vendor_menu.c and game/ui/vendor.c; OpenRAC ammo-max disc tables.
inline constexpr Disc discs[] = {
    {"pal", 0x0015F6A8u, 0x001CA7C0u, 0x001C43B0u, 0x0013D530u, 0x0013D5C8u,
     "func_0022ED80", 0x001864D0u, 0x001E02B0u,
     "func_00200198", "func_00200468", "func_001FBAB8", "func_001F6F40", "func_002391A8",
     "func_001FFDA0"},
    {"ntsc", 0x0015F5C4u, 0x001CA4C0u, 0x001C40B0u, 0x0013D428u, 0x0013D4C0u,
     "FUN_0022da68", 0x001863D0u, 0x001DFFB0u,
     "FUN_001ff960", "FUN_001ffc30", "FUN_001fb8f0", "FUN_001f6b88", "FUN_00237e90",
     "FUN_001ff570"},
};
inline constexpr int items = 37;
inline constexpr int max_rows = 16;
inline constexpr std::uint32_t row_size = 0x14u;
inline constexpr std::uint32_t info_size = 0x4Cu; // +0x00: name text, +0x38: u16 icon
inline constexpr std::uint32_t price_size = 0x18u; // +0x00: s32 price of the item itself
inline constexpr std::uint32_t persuader = 35u;

// Called only in vendor game mode. The menu's state 1 is its settled main list;
// +0x5C excludes the normal purchase dialog. A snapshot invalidated by a menu
// transition never becomes a transaction.
template<class Memory>
int candidates(const Memory& memory, std::uint32_t vendor, std::uint32_t table,
               std::uint32_t ammo, std::uint32_t owned,
               std::array<buy_all_ammo::Candidate, buy_all_ammo::kItems>& out) {
    if (!vendor || !table || !ammo || !owned) return 0;
    if (memory.template read<std::int32_t>(vendor) != 1 ||
        memory.template read<std::int32_t>(vendor + 0x5Cu) != 0) return 0;
    const int count = memory.template read<std::int32_t>(vendor + 0x210u);
    const int cursor = memory.template read<std::int32_t>(vendor + 0x58u);
    if (count < 1 || count > max_rows || cursor < 0 || cursor >= count) return 0;
    // The PDA selects the second ammo price, exactly as the regular buy dialog does.
    const auto price_offset = memory.template read<std::int32_t>(vendor + 0x40u) ? 0xAu : 0x8u;
    std::array<bool, items> seen{};
    int found = 0;
    for (int row = 0; row < count; ++row) {
        const auto entry = vendor + 0xD0u + static_cast<std::uint32_t>(row) * row_size;
        // The mod's own row borrows a real row's item: that one is counted where it stands.
        if (memory.template read<std::uint32_t>(entry + buy_all_ammo::row_mark_offset) ==
            buy_all_ammo::row_mark) continue;
        const int item = memory.template read<std::int32_t>(entry);
        if (item < 0 || item >= items || memory.template read<std::int32_t>(entry + 4u) != 1) continue;
        const auto index = static_cast<std::size_t>(item);
        if (seen[index] || !memory.template read<std::uint8_t>(owned + item)) continue;
        seen[index] = true;
        const auto record = table + static_cast<std::uint32_t>(item) * 0x18u;
        out[static_cast<std::size_t>(found++)] = {
            item, memory.template read<std::int32_t>(ammo + item * 4u),
            memory.template read<std::uint16_t>(record + 0xEu),
            memory.template read<std::uint16_t>(record + price_offset)};
    }
    return found;
}
} // namespace vendor_buy_all::rac1
