// SPDX-License-Identifier: MIT
// Ratchet & Clank 2 / OpenRAC: press Square (Xbox X) in the Megacorp vendor to refill owned ammo.
// Addresses: OpenRAC/openrac-mods ng-plus-plus/src/discs.h and difficulty-mod/src/rac2/discs.h.
// Vendor record: OpenRAC/rac2-decomp src/game/002F5220-purchase.c and 002F5220-menu.c.
//
// Gameplay and native vendor drawing run on the game thread. The tick publishes one HUD quote.
#include "openrac/mod.hpp"
#include "openrac/games/rac2.hpp"
#include "purchase_plan.hpp"
#include "vendor_item.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

void load_rac1(openrac::Mod& mod);

namespace {

struct Disc {
    const char* version;
    std::uint32_t game_state; // s32: 5 is the vendor
    std::uint32_t vendor;     // +0x84: purchase dialog state, +0x740: entry count
    std::uint32_t table;      // 0xE0-byte weapon records
    std::uint32_t slot;       // u8[56] active record per item
    std::uint32_t ammo;       // s32[56] current ammo
    std::uint32_t owned;      // u8[56] inventory flags
};

constexpr Disc kDiscs[] = {
    {"ntsc",  0x001A8BB0u, 0x0021F240u, 0x00239BA0u, 0x00139568u, 0x00139688u, 0x001A7AF8u},
    {"pal",   0x001A8C60u, 0x0021F240u, 0x00239BA0u, 0x001395E8u, 0x00139708u, 0x001A7B80u},
    {"ntsc2", 0x001A8BB0u, 0x0021F1C0u, 0x00239B20u, 0x00139568u, 0x00139688u, 0x001A7B00u},
};

constexpr std::uint32_t kVendorCursor = 0x80u;
constexpr std::uint32_t kVendorDialogState = 0x84u;
constexpr std::uint32_t kVendorEntries = 0x140u;
constexpr std::uint32_t kVendorCount = 0x740u;
constexpr std::uint32_t kVendorEntrySize = 0x18u;
constexpr std::uint32_t kRowSize = 0xE0u;
constexpr std::uint32_t kRowUnitPrice = 0x88u;
constexpr std::uint32_t kRowCapacity = 0x8Eu;
constexpr int kMaxRows = 119;
constexpr int kVendorMaxEntries = 64;

// The first pad's 16-bit PS2 report is little-endian, active LOW; bit 15 = Square.
// On an Xbox controller, OpenRAC maps its X button to this same button.
constexpr std::uint16_t kSquare = 0x8000u;
constexpr std::uint64_t kHudKindMask = 0xFFu;
constexpr unsigned kHudCostShift = 8;

// Published atomically so the renderer never accesses the game memory or torn HUD data.
std::atomic<std::uint64_t> s_hud{0};
constexpr float kPanelCentreX = 76.0f;
constexpr float kPanelCentreY = 239.5f;
constexpr float kPanelHalfWidth = 61.0f;
constexpr float kPanelHalfHeight = 20.5f;
using Print = void (*)(float, float, std::uint64_t, openrac::gaddr, int, float, std::uint64_t, openrac::gaddr);
using Texture = std::uint64_t (*)(int);
using Scissor = void (*)(int, int, int, int);
using Sound = int (*)(int, int, openrac::gaddr);
using Rect = void (*)(int, int, int, int, std::uint64_t);
Print s_print = nullptr;
Texture s_texture = nullptr;
Scissor s_scissor = nullptr;
Sound s_sound = nullptr;
Rect s_rect = nullptr;
int s_panel_pixel = 0;
bool s_vector_prompt = false;
bool s_square_was_down = false;
bool s_square_just_pressed = false;
bool s_show_hud = true;
bool s_touch_buy_visible = false;
int s_notice_ticks = 0;
int s_notice_cost = 0;

// The "all ammo" item (the default), in place of the Square prompt.
using IconFrame = int (*)(int, int);
using GradientSprite = void (*)(int, int, int, int, int, openrac::gaddr);
using MessageText = void (*)(openrac::gaddr);
IconFrame s_icon_frame = nullptr;
GradientSprite s_gradient_sprite = nullptr;
MessageText s_message_text = nullptr;
bool s_item = false;
bool s_item_purchase = false; // the game's buy button was pressed on the item
int s_opening_count = 0;      // the list's real length, while the vendor opens
buy_all_ammo::Hint s_item_hint = buy_all_ammo::Hint::Hidden;
constexpr auto kRows = buy_all_ammo::rac2_rows;

void publish(buy_all_ammo::Hint hint, int cost = 0) {
    const auto bits = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cost)) << kHudCostShift) |
                      static_cast<std::uint64_t>(hint);
    s_hud.store(bits, std::memory_order_release);
}

openrac::gaddr glyph_table(const openrac::Mod& mod) {
    return mod.relocate(mod.version() == "pal" ? 0x00263C70u :
                        mod.version() == "ntsc2" ? 0x00263EB0u : 0x00263EF0u);
}

// Draw the native fill and text on the game thread; vector borders are drawn
// by the host overlay. All native text uses guest stack storage.
void draw_hud(openrac::Mod& mod) {
    const auto bits = s_hud.load(std::memory_order_acquire);
    const auto hint = static_cast<buy_all_ammo::Hint>(bits & kHudKindMask);
    if (!s_show_hud || hint == buy_all_ammo::Hint::Hidden) return;
    const auto cost = static_cast<std::uint32_t>(bits >> kHudCostShift);
    char description[96];
    switch (hint) {
        case buy_all_ammo::Hint::Buy:
            std::snprintf(description, sizeof description, "%u bolts", cost); break;
        case buy_all_ammo::Hint::Partial:
            std::snprintf(description, sizeof description, "%u bolts (partial)", cost); break;
        case buy_all_ammo::Hint::Full:
            std::snprintf(description, sizeof description, "Ammo Full"); break;
        case buy_all_ammo::Hint::Insufficient:
            std::snprintf(description, sizeof description, "Not enough bolts"); break;
        case buy_all_ammo::Hint::Purchased:
            std::snprintf(description, sizeof description, "Bought: %u bolts", cost); break;
        default: return;
    }
    // Fixed, tested position below the native Buy control.
    const float centre_x = kPanelCentreX;
    const float panel_cy = kPanelCentreY;
    const bool pal = mod.version() == "pal";
    // The vector border is positioned in host overlay coordinates. Convert
    // to the visible native raster without the stock PAL menu's layout scale.
    const float native_per_overlay_y = pal ? 1.0f : 416.0f / 448.0f;
    const float y = s_vector_prompt ? (panel_cy - 13.0f) * native_per_overlay_y : 215.0f;
    const float scale_y = pal && !s_vector_prompt ? 1.2f : 1.0f;
    const float offset_y = pal && !s_vector_prompt ? 4.0f : 0.0f;
    const auto glyphs = glyph_table(mod);
    if (!glyphs) return;
    openrac::StackFrame frame(mod, 192);
    const auto line = [&](const char* text, float at_y, float scale, std::uint32_t color) {
        float width = 0.0f;
        for (std::size_t i = 0; i <= std::char_traits<char>::length(text); ++i) {
            const auto character = static_cast<std::uint8_t>(text[i]);
            mod.memory().write<char>(frame.address() + static_cast<openrac::gaddr>(i), text[i]);
            if (character) width += mod.memory().read<std::int8_t>(glyphs + character * 4u + 3u) * scale;
        }
        // Keep long prices/statuses within the panel too, using the actual font metrics.
        const float max_width = s_vector_prompt ? 104.0f : 96.0f;
        if (width > max_width) {
            scale *= max_width / width;
            width = max_width;
        }
        s_print(centre_x - width * 0.5f, at_y * scale_y + offset_y, color, frame.address(), -1,
                scale, s_texture(2), glyphs);
    };
    s_scissor(0, 511, 0, pal ? 511 : 447);
    const auto screen_y = [&](float at) { return static_cast<int>(at * scale_y + offset_y); };
    // Native GS colours are AABBGGRR. A border and inset tie both lines together.
    const int box_left = static_cast<int>(centre_x - 58.0f);
    const int box_right = static_cast<int>(centre_x + 58.0f);
    if (!s_vector_prompt) {
        s_rect(screen_y(y - 5.0f), screen_y(y + 30.0f), box_left, box_right, 0x807CADBFu);
        s_rect(screen_y(y - 4.0f), screen_y(y + 29.0f), box_left + 1, box_right - 1, 0x7032240Bu);
    } else {
        // The host overlay's fill can composite over native vendor text even
        // in UNDER_HUD. Use the same native packet path as the text instead.
        // Fill slightly under the opaque vector border to hide integer steps.
        // Each band is disjoint, so translucent colour is never accumulated.
        const float native_y = panel_cy * native_per_overlay_y;
        const float hh = kPanelHalfHeight;
        const int half_w = 58;
        const int top = screen_y(native_y - (hh - 2.5f) * native_per_overlay_y);
        const int bottom = screen_y(native_y + (hh - 2.5f) * native_per_overlay_y);
        const int corner_rows = std::max(1, screen_y(native_y + 6.0f*native_per_overlay_y) - screen_y(native_y));
        constexpr std::uint64_t fill = 0x6D3B2A08u; // GS alpha 109/128, RGB 08 2A 3B.
        const int cx = static_cast<int>(centre_x);
        for (int row = 0; row < corner_rows; ++row) {
            const int cut = (6*(corner_rows-row)+corner_rows-1)/corner_rows;
            s_rect(top+row, top+row+1, cx-half_w+cut, cx+half_w-cut, fill);
            s_rect(bottom-row-1, bottom-row, cx-half_w+cut, cx+half_w-cut, fill);
        }
        s_rect(top+corner_rows, bottom-corner_rows, cx-half_w, cx+half_w, fill);
    }
    // RAC2's Square glyph, not a literal controller name. OpenRAC replaces this font
    // cell with the current input's prompt, just as it does for the vendor's Exit icon.
    std::uint32_t status_color = 0x80F0F0F0u;
    if (s_vector_prompt) {
        // Native GS format: AABBGGRR; 0x80 is fully opaque.
        if (hint == buy_all_ammo::Hint::Full) status_color = 0x80CBC1AEu;
        else if (hint == buy_all_ammo::Hint::Insufficient) status_color = 0x80879DEFu;
        else if (hint == buy_all_ammo::Hint::Purchased) status_color = 0x80CAE8B2u;
    }
    line("\x13 Buy All", y, 0.85f, 0x80F0F0F0u);
    line(description, y + 16.0f, 0.60f, status_color);
}

// Host overlay: procedural coloured quads, without any packaged texture assets.
// All rendering uses the atomic HUD quote, never guest memory on the render thread.
struct Point { float x, y; };
using Octagon = std::array<Point, 8>;

Octagon panel_outline(float cx, float cy, float hw, float hh,
                      float cut_x, float cut_y) {
    return {{{cx-hw+cut_x, cy-hh}, {cx+hw-cut_x, cy-hh},
             {cx+hw, cy-hh+cut_y}, {cx+hw, cy+hh-cut_y},
             {cx+hw-cut_x, cy+hh}, {cx-hw+cut_x, cy+hh},
             {cx-hw, cy+hh-cut_y}, {cx-hw, cy-hh+cut_y}}};
}

void panel_quad(const openrac_overlay* o, Point a, Point b, Point c, Point d,
                std::uint32_t rgba) {
    const float xy[] = {a.x,a.y,b.x,b.y,c.x,c.y,d.x,d.y};
    const float uv[] = {0,0,1,0,0,1,1,1};
    openrac::overlay_image_quad(o, s_panel_pixel, xy, uv, rgba);
}

void panel_ring(const openrac_overlay* o, const Octagon& outer,
                const Octagon& inner, std::uint32_t rgba) {
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const auto j = (i+1) % outer.size();
        panel_quad(o, outer[i], outer[j], inner[i], inner[j], rgba);
    }
}

void draw_vector_prompt(void*, const openrac_overlay* o) {
    // The top-layer overlay draws ONLY the opaque vector borders and divider.
    // The translucent fill and text are rendered in native packet order.
    if (!s_show_hud || !s_panel_pixel || !openrac::overlay_has_images(o) ||
        openrac::overlay_layer(o) != OPENRAC_OVERLAY_LAYER_TOP ||
        !o->rect) return;
    const auto bits = s_hud.load(std::memory_order_acquire);
    const auto hint = static_cast<buy_all_ammo::Hint>(bits & kHudKindMask);
    if (hint == buy_all_ammo::Hint::Hidden) return;
    const float aspect = o->aspect > 0.1f ? o->aspect : 4.0f/3.0f;
    // Native vendor controls are centred in the 4:3 portion of a wider picture.
    const float sx = std::min(1.0f, (4.0f/3.0f)/aspect);
    const float cx = 256.0f + (kPanelCentreX-256.0f)*sx;
    const float cy = kPanelCentreY;
    // Match the tested left-side panel dimensions.
    const float hw = kPanelHalfWidth*sx, hh = kPanelHalfHeight;
    const float cut = 8.0f;
    const auto outline = [&](float inset) {
        return panel_outline(cx, cy, hw-inset*sx, hh-inset,
                             (cut-inset*0.42f)*sx, cut-inset*0.42f);
    };
    const auto outer = outline(0), bevel = outline(3.5f), dark = outline(5.0f),
               inner = outline(6.0f);
    panel_ring(o, outer, bevel, 0x609FBEFFu);
    panel_ring(o, bevel, dark, 0x061E2CFFu);
    panel_ring(o, dark, inner, 0x4C91B0FFu);
    const float divider_hw = 45.0f*sx;
    o->rect(o->context, cx-divider_hw, cy+1.0f, divider_hw*2.0f, 0.65f, 0x50849E8Cu);

}

void touch_buy_button(openrac::Mod& mod, bool visible) {
    if (s_touch_buy_visible == visible) return;
    s_touch_buy_visible = visible;
    // The "vendor" touch layout normally has no Square button. The mod adds it while buying
    // ammunition is possible, rather than replacing the game's normal vendor controls.
    mod.touch_hint("buy_all_ammo", visible);
}

// Read only the vendor's own ammo entries. Return zero outside its main list, including dialogs.
int candidates_at_vendor(const openrac::Mod& mod,
                         const Disc& disc,
                         std::array<buy_all_ammo::Candidate, buy_all_ammo::kItems>& out,
                         openrac::gaddr& ammo_addr) {
    const auto& memory = mod.memory();
    const auto mode = mod.relocate(disc.game_state);
    if (!mode || memory.read<std::int32_t>(mode) != 5) return 0;

    const auto vendor = mod.relocate(disc.vendor);
    if (!vendor || memory.read<std::int32_t>(vendor + kVendorDialogState) != 0) return 0;
    const int count = memory.read<std::int32_t>(vendor + kVendorCount);
    const int cursor = memory.read<std::int32_t>(vendor + kVendorCursor);
    if (count < 1 || count > kVendorMaxEntries || cursor < 0 || cursor >= count) return 0;

    const auto owned = mod.relocate(disc.owned);
    const auto slots = mod.relocate(disc.slot);
    const auto weapon_table = mod.relocate(disc.table);
    ammo_addr = mod.relocate(disc.ammo);
    if (!owned || !slots || !weapon_table || !ammo_addr) return 0;

    int out_count = 0;
    std::array<bool, buy_all_ammo::kItems> seen{};
    for (int row = 0; row < count && out_count < buy_all_ammo::kItems; ++row) {
        const auto entry = vendor + kVendorEntries + static_cast<std::uint32_t>(row) * kVendorEntrySize;
        // The mod's own row borrows a real row's item: that one is counted where it stands.
        if (memory.read<std::uint32_t>(entry + buy_all_ammo::row_mark_offset) ==
            buy_all_ammo::row_mark) continue;
        const int item = memory.read<std::int32_t>(entry);
        const int kind = memory.read<std::int32_t>(entry + 4u);
        if (kind != 1 || item < 0 || item >= buy_all_ammo::kItems) continue;
        const auto index = static_cast<std::size_t>(item);
        if (seen[index]) continue;
        if (!memory.read<std::uint8_t>(owned + static_cast<std::uint32_t>(item))) continue;
        const int slot = memory.read<std::uint8_t>(slots + static_cast<std::uint32_t>(item));
        if (slot < 0 || slot >= kMaxRows) continue;
        const auto record = weapon_table + static_cast<std::uint32_t>(slot) * kRowSize;
        const int unit_price = memory.read<std::uint16_t>(record + kRowUnitPrice);
        const int capacity = memory.read<std::uint16_t>(record + kRowCapacity);
        const int current = memory.read<std::int32_t>(ammo_addr + static_cast<std::uint32_t>(item) * 4u);
        seen[index] = true;
        out[static_cast<std::size_t>(out_count++)] = {item, current, capacity, unit_price};
    }
    return out_count;
}

void vendor_sound(openrac::Mod& mod, int sound) {
    const auto vendor = mod.relocate(mod.version() == "ntsc2" ? 0x0021F1C0u : 0x0021F240u);
    const auto owner = vendor ? mod.memory().read<openrac::gaddr>(vendor + 0x28u) : 0;
    if (owner) s_sound(sound, 17, owner);
}

void buy(openrac::Mod& mod,
         openrac::gaddr ammo_addr,
         const buy_all_ammo::Plan& plan) {
    const auto& memory = mod.memory();
    // One transaction on the game thread; all costs come from the active weapon's vendor record.
    // The SDK's bolts method keeps the game's own balance state in sync.
    mod.bolts(-plan.cost);
    for (int i = 0; i < plan.count; ++i) {
        const auto& purchase = plan.entries[static_cast<std::size_t>(i)];
        const auto addr = ammo_addr + static_cast<std::uint32_t>(purchase.item) * 4u;
        memory.write<std::int32_t>(addr, memory.read<std::int32_t>(addr) + purchase.amount);
    }
    // The same sound, mode and vendor owner as VendorPurchaseDialogUpdate.
    vendor_sound(mod, 7);
    mod.info("Buy All Ammo: purchased " + std::to_string(plan.count) +
             " ammo types for " + std::to_string(plan.cost) + " bolts");
}

// The vendor's state while its weapon list is up; 0 otherwise.
openrac::gaddr weapon_vendor(const openrac::Mod& mod, const Disc& disc) {
    const auto& memory = mod.memory();
    const auto mode = mod.relocate(disc.game_state);
    const auto vendor = mod.relocate(disc.vendor);
    if (!mode || !vendor || memory.read<std::int32_t>(mode) != 5 ||
        memory.read<std::int32_t>(vendor + 0x50u) != 0) return 0;
    return vendor;
}

// The vendor opens with the cursor at half the list's length, which it reads right after building
// the list: a length of 1 puts it on the first row. The real one goes back before anything else
// reads it.
void finish_opening(openrac::Mod& mod, const Disc& disc) {
    if (!s_opening_count) return;
    auto memory = mod.memory();
    const auto vendor = mod.relocate(disc.vendor);
    if (vendor) {
        memory.write<std::int32_t>(vendor + kRows.count, s_opening_count);
        memory.write<std::int32_t>(vendor + 0x6Cu, 0); // the row's scroll to its place
    }
    s_opening_count = 0;
}

bool on_item(openrac::Mod& mod, const Disc& disc) {
    finish_opening(mod, disc);
    return buy_all_ammo::item_selected(mod.memory(), weapon_vendor(mod, disc), kRows);
}

// A quote from the list, also while the game's buy step is set.
bool item_quote(openrac::Mod& mod, const Disc& disc, buy_all_ammo::Quote& quote,
                openrac::gaddr& ammo_addr) {
    auto memory = mod.memory();
    const auto vendor = weapon_vendor(mod, disc);
    if (!vendor) return false;
    const int step = memory.read<std::int32_t>(vendor + kRows.buy_step);
    if (step) memory.write<std::int32_t>(vendor + kRows.buy_step, 0);
    std::array<buy_all_ammo::Candidate, buy_all_ammo::kItems> candidates{};
    const int count = candidates_at_vendor(mod, disc, candidates, ammo_addr);
    if (step) memory.write<std::int32_t>(vendor + kRows.buy_step, step);
    if (count <= 0) return false;
    quote = buy_all_ammo::make_quote(candidates, count, mod.bolts());
    return true;
}

void say(openrac::Mod& mod, const char* text) {
    // The game copies the text into its own buffer.
    openrac::StackFrame frame(mod, 128);
    const auto length = std::min<std::size_t>(std::char_traits<char>::length(text), 126);
    for (std::size_t i = 0; i < length; ++i)
        mod.memory().write<char>(frame.address() + static_cast<openrac::gaddr>(i), text[i]);
    mod.memory().write<char>(frame.address() + static_cast<openrac::gaddr>(length), '\0');
    s_message_text(frame.address());
}

void say_item(openrac::Mod& mod) {
    char text[96];
    if (s_notice_ticks > 0) {
        std::snprintf(text, sizeof text, "Thank you! Ammo bought for %d bolts.", s_notice_cost);
        say(mod, text);
        return;
    }
    switch (s_item_hint) {
        case buy_all_ammo::Hint::Full: say(mod, "All your weapons are full."); break;
        case buy_all_ammo::Hint::Insufficient: say(mod, "You can't afford any ammo."); break;
        case buy_all_ammo::Hint::Partial:
            say(mod, "Not enough bolts to fill everything. Buy as much as you can."); break;
        default: say(mod, "Buy ammo for all your weapons."); break;
    }
}

// The item's tick. False when the list has no such row.
bool item_tick(openrac::Mod& mod, const Disc& disc) {
    finish_opening(mod, disc);
    auto memory = mod.memory();
    const auto vendor = weapon_vendor(mod, disc);
    if (!buy_all_ammo::has_item(memory, vendor, kRows)) {
        s_item_purchase = false;
        return false;
    }
    if (s_notice_ticks > 0) --s_notice_ticks;
    if (buy_all_ammo::item_selected(memory, vendor, kRows) &&
        memory.read<std::int32_t>(vendor + kRows.buy_step) != 0) {
        memory.write<std::int32_t>(vendor + kRows.buy_step, 0);
        s_item_purchase = true;
    }
    buy_all_ammo::Quote quote;
    openrac::gaddr ammo_addr = 0;
    const bool quoted = item_quote(mod, disc, quote, ammo_addr);
    if (s_item_purchase && quoted) {
        if (quote.affordable.count > 0 && quote.affordable.cost > 0) {
            buy(mod, ammo_addr, quote.affordable);
            s_notice_ticks = mod.version() == "pal" ? 100 : 120;
            s_notice_cost = quote.affordable.cost;
            item_quote(mod, disc, quote, ammo_addr);
        } else {
            vendor_sound(mod, 2);
        }
        s_item_hint = buy_all_ammo::hint_for(quote);
        say_item(mod);
    }
    s_item_purchase = false;
    if (quoted) s_item_hint = buy_all_ammo::hint_for(quote);
    // With everything full the row is the ammo row of one of the full weapons, and the game shows
    // and refuses it as it does those. Else it is priced and bought as an item.
    memory.write<std::int32_t>(vendor + kRows.rows + 4u,
                               s_item_hint == buy_all_ammo::Hint::Full ? 1 : 0);
    return true;
}

// The item in the vendor's row of icons: up to four of the weapons it fills, and ALL.
void draw_item(openrac::Mod& mod, const Disc& disc, openrac::gaddr vendor) {
    auto memory = mod.memory();
    const int selected = memory.read<std::int32_t>(vendor + kRows.selected);
    // The game draws five rows to the left of the cursor and six to its right.
    if (selected > 5) return;
    const bool pal = mod.version() == "pal";
    const float scale_y = pal ? 1.076923f : 1.0f;
    const auto screen_y = [&](float y) { return static_cast<int>(scale_y * y + 0.5f) + (pal ? 4 : 0); };
    const int left = memory.read<std::int32_t>(vendor + 0x6Cu) - 47 + 56 * (5 - selected);
    // Icons fade with their distance from the middle.
    const auto alpha = [](float x) {
        const float distance = x < 256.0f ? 256.0f - x : x - 256.0f;
        return static_cast<std::uint32_t>(std::max(0, 128 - static_cast<int>(distance * 0.75f))) << 24;
    };
    const auto slots = mod.relocate(disc.slot);
    const auto table = mod.relocate(disc.table);
    const auto glyphs = glyph_table(mod);
    if (!slots || !table || !glyphs) return;
    const auto version_color = mod.hook_entry<openrac::rac2::Item_VersionColor>();
    openrac::StackFrame frame(mod, 32);
    const int count = memory.read<std::int32_t>(vendor + kRows.count);
    int drawn = 0;
    for (int row = 1; row < count && drawn < 4; ++row) {
        const auto at = vendor + kRows.rows + static_cast<std::uint32_t>(row) * kRows.row_size;
        const int item = memory.read<std::int32_t>(at);
        if (item < 0 || item >= buy_all_ammo::kItems || memory.read<std::int32_t>(at + 4u) != 1) continue;
        const auto record = table + memory.read<std::uint8_t>(slots + static_cast<std::uint32_t>(item)) * kRowSize;
        const int icon = s_icon_frame(memory.read<std::uint16_t>(record + 0x3Cu), 0);
        if (!icon) continue;
        const std::uint32_t rgb =
            (version_color ? version_color(memory.read<std::uint8_t>(record + 4u)) : 0xF0C070u) & 0xFFFFFFu;
        const int x = left + 4 + 21 * (drawn % 2);
        for (std::uint32_t corner = 0; corner < 4; ++corner)
            memory.write<std::uint32_t>(frame.address() + corner * 4u,
                alpha(static_cast<float>(x + (corner % 2 ? 19 : 0))) | rgb);
        s_gradient_sprite(icon, x, screen_y(drawn < 2 ? 329.0f : 348.0f), 19,
                          static_cast<int>(scale_y * 19.0f + 0.5f), frame.address());
        ++drawn;
    }
    constexpr char all[] = "ALL";
    constexpr float scale = 0.75f;
    float width = 0.0f;
    for (std::uint32_t i = 0; i < sizeof all; ++i) {
        memory.write<char>(frame.address() + i, all[i]);
        if (all[i]) width += memory.read<std::int8_t>(
            glyphs + static_cast<std::uint8_t>(all[i]) * 4u + 3u) * scale;
    }
    const float middle = static_cast<float>(left + 25);
    s_print(middle - width * 0.5f, static_cast<float>(screen_y(366.0f)), alpha(middle) | 0xF0F0F0u,
            frame.address(), -1, scale, s_texture(2), glyphs);
}

void hook_item(openrac::Mod& mod, const Disc& disc) {
    mod.hook<openrac::rac2::Vendor_BuildList>([&mod, &disc](auto original, std::int32_t hide_unowned) {
        finish_opening(mod, disc);
        auto memory = mod.memory();
        const auto vendor = mod.relocate(disc.vendor);
        if (!vendor) {
            original(hide_unowned);
            return;
        }
        // The vendor clears its state as it opens; a purchase rebuilds a list that had rows.
        const bool opening = memory.read<std::int32_t>(vendor + kRows.count) == 0;
        buy_all_ammo::clear_marks(memory, vendor, kRows);
        original(hide_unowned);
        if (!buy_all_ammo::insert_item(memory, vendor, kRows, false) || !opening) return;
        s_notice_ticks = 0;
        s_item_hint = buy_all_ammo::Hint::Buy;
        s_opening_count = memory.read<std::int32_t>(vendor + kRows.count);
        memory.write<std::int32_t>(vendor + kRows.count, 1);
    });
    mod.hook<openrac::rac2::Vendor_Price>([&mod, &disc](auto original) -> std::int32_t {
        if (!on_item(mod, disc)) return original();
        auto memory = mod.memory();
        const auto step = mod.relocate(disc.vendor) + kRows.buy_step;
        // The dialog opens (1) by asking the price, then waits (2). The item has no dialog: the
        // next to ask the price, or the tick, ends it there and buys.
        if (memory.read<std::int32_t>(step) == 1) return 0;
        if (memory.read<std::int32_t>(step) != 0) {
            memory.write<std::int32_t>(step, 0);
            s_item_purchase = true;
        }
        buy_all_ammo::Quote quote;
        openrac::gaddr ammo_addr = 0;
        return item_quote(mod, disc, quote, ammo_addr) ? buy_all_ammo::shown_price(quote) : 0;
    });
    mod.hook<openrac::rac2::Vendor_Preview>([&mod, &disc](auto original) {
        if (!on_item(mod, disc)) {
            original();
            return;
        }
        // The turning ammo model, as for any ammo row.
        auto memory = mod.memory();
        const auto kind = mod.relocate(disc.vendor) + kRows.rows + 4u;
        const int before = memory.read<std::int32_t>(kind);
        memory.write<std::int32_t>(kind, 1);
        original();
        memory.write<std::int32_t>(kind, before);
        buy_all_ammo::Quote quote;
        openrac::gaddr ammo_addr = 0;
        if (item_quote(mod, disc, quote, ammo_addr)) s_item_hint = buy_all_ammo::hint_for(quote);
        say_item(mod);
    });
    mod.hook<openrac::rac2::Text_ById>([&mod, &disc](auto original, std::int32_t id) -> std::int32_t {
        if (!on_item(mod, disc)) return original(id);
        const auto& memory = mod.memory();
        const auto item = memory.read<std::uint32_t>(mod.relocate(disc.vendor) + kRows.rows);
        const auto record = mod.relocate(disc.table) +
                            memory.read<std::uint8_t>(mod.relocate(disc.slot) + item) * kRowSize;
        if (id != memory.read<std::int32_t>(record + 8u)) return original(id);
        // The game puts its own "Ammo" after the name of an ammo row, which the item is when full.
        const auto name = mod.guest_text(
            memory.read<std::int32_t>(mod.relocate(disc.vendor) + kRows.rows + 4u) == 1 ? "All" :
            s_item_hint == buy_all_ammo::Hint::Partial ? "All Ammo (partial)" : "All Ammo");
        return name ? static_cast<std::int32_t>(name) : original(id);
    });
}

void tick(openrac::Mod& mod, const Disc& disc) {
    const bool square = s_square_just_pressed;
    s_square_just_pressed = false;

    // With the item in the list the Square prompt is not needed. A list without room for it still
    // gets the prompt.
    if (s_item && item_tick(mod, disc)) {
        publish(buy_all_ammo::Hint::Hidden);
        touch_buy_button(mod, false);
        return;
    }

    std::array<buy_all_ammo::Candidate, buy_all_ammo::kItems> candidates{};
    openrac::gaddr ammo_addr = 0;
    const int count = candidates_at_vendor(mod, disc, candidates, ammo_addr);
    if (count <= 0) {
        s_notice_ticks = 0;
        publish(buy_all_ammo::Hint::Hidden);
        touch_buy_button(mod, false);
        return;
    }

    const auto quote = buy_all_ammo::make_quote(candidates, count, mod.bolts());
    const auto hint = buy_all_ammo::hint_for(quote);
    // Keep the action available for native rejection feedback on Android as well.
    touch_buy_button(mod, true);

    if (square && quote.affordable.cost > 0 && quote.affordable.count > 0) {
        buy(mod, ammo_addr, quote.affordable);
        s_notice_ticks = (std::string(disc.version) == "pal") ? 100 : 120;
        s_notice_cost = quote.affordable.cost;
    } else if (square) {
        // The normal vendor's rejection sound: once per press, never on an idle quote.
        vendor_sound(mod, 2);
        s_notice_ticks = 0;
    }
    if (s_notice_ticks > 0) {
        --s_notice_ticks;
        publish(buy_all_ammo::Hint::Purchased, s_notice_cost);
    } else {
        publish(hint, quote.affordable.cost);
    }
}

void load_rac2(openrac::Mod& mod) {
    if (mod.game() != "rac2") throw openrac::Error("R&C2 only");
    const Disc* disc = nullptr;
    for (const Disc& d : kDiscs) {
        if (mod.version() == d.version) { disc = &d; break; }
    }
    if (!disc) throw openrac::Error("Unknown RAC2 disc version");

    s_square_was_down = false;
    s_square_just_pressed = false;
    s_notice_ticks = 0;
    s_notice_cost = 0;
    s_touch_buy_visible = false;
    publish(buy_all_ammo::Hint::Hidden);
    s_show_hud = mod.setting<bool>("show_hud");
    const bool pal = mod.version() == "pal";
    const bool us2 = mod.version() == "ntsc2";
    s_print = mod.required_function<Print>(pal ? "func_0027FB48" : us2 ? "func_0027FCB0" : "func_0027F640");
    s_texture = mod.required_function<Texture>(pal ? "func_0027CD60" : us2 ? "func_0027CED8" : "func_0027C878");
    s_scissor = mod.required_function<Scissor>(pal ? "func_002FD678" : us2 ? "func_002FD4B0" : "func_002FC620");
    s_sound = mod.required_function<Sound>(pal ? "func_002E6AC8" : us2 ? "func_002E6B30" : "func_002E5CF8");
    s_rect = mod.required_function<Rect>(pal ? "func_0027E338" : us2 ? "func_0027E4D0" : "func_0027DE50");
    s_item_purchase = false;
    s_opening_count = 0;
    s_item_hint = buy_all_ammo::Hint::Hidden;
    s_icon_frame = mod.function<IconFrame>(pal ? "func_0028EE08" : us2 ? "func_0028EDF0" : "func_0028E588");
    s_gradient_sprite = mod.function<GradientSprite>(pal ? "func_0028F2D8" : us2 ? "func_0028F2C0" : "func_0028EA58");
    s_message_text = mod.function<MessageText>(pal ? "func_002F9858" : us2 ? "func_002F9768" : "func_002F88D8");
    s_item = mod.setting<std::string>("style") != "button";
    if (s_item && !(s_icon_frame && s_gradient_sprite && s_message_text)) {
        s_item = false;
        mod.warn("RAC2 vendor item unavailable on this OpenRAC: using the Square prompt");
    }
    if (s_item) hook_item(mod, *disc);
    s_vector_prompt = false;
    s_panel_pixel = 0;
    if (s_show_hud && mod.has_overlay_images() && mod.has_overlay_phases()) {
        const std::uint8_t white[] = {255, 255, 255, 255};
        s_panel_pixel = mod.overlay_image_create(1, 1, white, false);
        if (s_panel_pixel > 0) {
            s_vector_prompt = mod.on_overlay_phases(draw_vector_prompt, nullptr,
                OPENRAC_OVERLAY_MENU | OPENRAC_OVERLAY_PLAYING);
            if (!s_vector_prompt) {
                mod.overlay_image_destroy(s_panel_pixel);
                s_panel_pixel = 0;
            }
        }
    }
    // Render native fill before native text, with vector borders only on top.
    // If overlay initialization fails, use the original rectangular renderer.
    mod.hook<openrac::rac2::Vendor_DrawList>([&mod, disc](auto original) {
        draw_hud(mod);
        finish_opening(mod, *disc);
        auto memory = mod.memory();
        const auto vendor = s_item ? weapon_vendor(mod, *disc) : 0;
        if (!buy_all_ammo::has_item(memory, vendor, kRows)) {
            original();
            return;
        }
        {
            // The game would draw the borrowed weapon's icon.
            const buy_all_ammo::WithoutItem without(memory, vendor, kRows);
            original();
        }
        draw_item(mod, *disc, vendor);
    });
    mod.info(s_vector_prompt ? "RAC2 Buy All: native fill + native text + vector borders"
                             : "RAC2 Buy All: legacy native frame + text");

    mod.on_pad([](int port, std::uint8_t* report, int size) {
        if (port != 0 || report == nullptr || size < 2) return;
        const auto bits = static_cast<std::uint16_t>(report[0]) |
                          (static_cast<std::uint16_t>(report[1]) << 8);
        const bool down = (bits & kSquare) == 0;
        if (down && !s_square_was_down) s_square_just_pressed = true;
        s_square_was_down = down;
    });

    mod.on_frame([&mod, disc] { tick(mod, *disc); });
    mod.info("Vendor Buy All 0.3.0-dev.1: RAC2 " + std::string(s_item ? "vendor item" : "Square prompt"));
}
} // namespace

namespace {
void load(openrac::Mod& mod) {
    if (mod.game() == "rac1") load_rac1(mod);
    else if (mod.game() == "rac2") load_rac2(mod);
    else throw openrac::Error("Vendor Buy All supports RAC1 and RAC2");
}
}
OPENRAC_MOD_CPP("vendor-buy-all", "0.3.0-dev.1", load)
