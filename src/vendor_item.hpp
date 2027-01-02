// SPDX-License-Identifier: MIT
#pragma once
#include "purchase_plan.hpp"

#include <cstddef>
#include <vector>

// RAC3's vendor sells "all ammo" as an item of its own, and opens with the cursor on it. RAC1 and
// RAC2 keep their list as a plain array of rows, so the same item is one more row at its start.
// It borrows the item id of a real ammo row: every table the game looks up by item stays valid.
namespace buy_all_ammo {

// Where a game keeps its vendor's rows, from the vendor's state. Both rows start {item, is_ammo}
// and have a word at +0x0C that the game does not read, which marks the mod's row.
struct RowLayout {
    std::uint32_t rows;
    std::uint32_t row_size;
    std::uint32_t count;
    std::uint32_t selected;
    std::uint32_t buy_step;
    int max_rows;
};
inline constexpr RowLayout rac1_rows{0xD0u, 0x14u, 0x210u, 0x58u, 0x5Cu, 16};
inline constexpr RowLayout rac2_rows{0x140u, 0x18u, 0x740u, 0x80u, 0x84u, 64};
inline constexpr std::uint32_t row_mark_offset = 0x0Cu;
inline constexpr std::uint32_t row_mark = 0x4C4C4142u; // "BALL"

// Whether the vendor's first row is the mod's.
template<class Memory>
bool has_item(const Memory& memory, std::uint32_t vendor, const RowLayout& l) {
    return vendor && memory.template read<std::int32_t>(vendor + l.count) > 0 &&
           memory.template read<std::uint32_t>(vendor + l.rows + row_mark_offset) == row_mark;
}

// Whether the cursor is on it.
template<class Memory>
bool item_selected(const Memory& memory, std::uint32_t vendor, const RowLayout& l) {
    return has_item(memory, vendor, l) &&
           memory.template read<std::int32_t>(vendor + l.selected) == 0;
}

// The game rewrites its rows but not always their spare word, so a mark left by the list before
// would end up on a real row.
template<class Memory>
void clear_marks(Memory& memory, std::uint32_t vendor, const RowLayout& l) {
    for (int i = 0; i < l.max_rows; ++i) {
        const auto at = vendor + l.rows + static_cast<std::uint32_t>(i) * l.row_size + row_mark_offset;
        if (memory.template read<std::uint32_t>(at) == row_mark)
            memory.template write<std::uint32_t>(at, 0u);
    }
}

// Puts the item before the rows the game has just listed. Nothing for a vendor without ammo, or
// whose list is full.
template<class Memory>
bool insert_item(Memory& memory, std::uint32_t vendor, const RowLayout& l, bool as_ammo) {
    const int count = memory.template read<std::int32_t>(vendor + l.count);
    if (count < 1 || count >= l.max_rows) return false;
    const auto row = [&](int i) { return vendor + l.rows + static_cast<std::uint32_t>(i) * l.row_size; };
    int source = 0;
    while (source < count && memory.template read<std::int32_t>(row(source) + 4u) != 1) ++source;
    if (source == count) return false;
    for (int i = count; i > 0; --i)
        for (std::uint32_t at = 0; at < l.row_size; at += 4u)
            memory.template write<std::uint32_t>(row(i) + at,
                memory.template read<std::uint32_t>(row(i - 1) + at));
    for (std::uint32_t at = 0; at < l.row_size; at += 4u)
        memory.template write<std::uint32_t>(row(0) + at,
            memory.template read<std::uint32_t>(row(source + 1) + at));
    memory.template write<std::int32_t>(row(0) + 4u, as_ammo ? 1 : 0);
    memory.template write<std::uint32_t>(row(0) + row_mark_offset, row_mark);
    memory.template write<std::int32_t>(vendor + l.count, count + 1);
    return true;
}

// Takes the item out of the list while the game draws it, and puts everything back after: the
// rows that are left keep their places around the cursor.
template<class Memory>
class WithoutItem {
public:
    WithoutItem(Memory& memory, std::uint32_t vendor, const RowLayout& l)
        : m_memory(memory), m_vendor(vendor), m_layout(l),
          m_count(memory.template read<std::int32_t>(vendor + l.count)),
          m_selected(memory.template read<std::int32_t>(vendor + l.selected)) {
        const auto words = static_cast<std::uint32_t>(m_count) * l.row_size / 4u;
        m_rows.reserve(words);
        for (std::uint32_t i = 0; i < words; ++i)
            m_rows.push_back(memory.template read<std::uint32_t>(vendor + l.rows + i * 4u));
        for (std::uint32_t i = l.row_size / 4u; i < words; ++i)
            memory.template write<std::uint32_t>(vendor + l.rows + i * 4u - l.row_size, m_rows[i]);
        memory.template write<std::int32_t>(vendor + l.count, m_count - 1);
        memory.template write<std::int32_t>(vendor + l.selected, m_selected - 1);
    }
    ~WithoutItem() {
        for (std::size_t i = 0; i < m_rows.size(); ++i)
            m_memory.template write<std::uint32_t>(
                m_vendor + m_layout.rows + static_cast<std::uint32_t>(i) * 4u, m_rows[i]);
        m_memory.template write<std::int32_t>(m_vendor + m_layout.count, m_count);
        m_memory.template write<std::int32_t>(m_vendor + m_layout.selected, m_selected);
    }
    WithoutItem(const WithoutItem&) = delete;
    WithoutItem& operator=(const WithoutItem&) = delete;

private:
    Memory& m_memory;
    std::uint32_t m_vendor;
    RowLayout m_layout;
    int m_count, m_selected;
    std::vector<std::uint32_t> m_rows;
};

// The price the item shows: what pressing buy takes now, or the whole refill when not even one
// round can be paid for (the game then shows it as too expensive).
inline int shown_price(const Quote& q) {
    if (q.affordable.cost > 0) return q.affordable.cost;
    constexpr std::uint64_t most = 0x7FFFFFFFu;
    return static_cast<int>(q.full_cost < most ? q.full_cost : most);
}
} // namespace buy_all_ammo
