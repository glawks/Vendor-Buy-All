// SPDX-License-Identifier: MIT
#include "openrac/mod.hpp"
#include "openrac/games/rac1.hpp"
#include "rac1_vendor.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {
using namespace buy_all_ammo;
using Disc = vendor_buy_all::rac1::Disc;
using Sound = int (*)(int, int, openrac::gaddr);

Sound s_sound = nullptr;
bool s_down = false;
bool s_pressed = false;
bool s_show = true;
bool s_touch = false;
Hint s_hint = Hint::Hidden;
int s_cost = 0;
int s_notice = 0;

// The "all ammo" item (the default), in place of the Square prompt.
using IconFrame = int (*)(int, int);
using Sprite = void (*)(int, int, int, int, int, int);
using Rect = void (*)(int, int, int, int, int, int, std::uint64_t);
using CentreText = int (*)(int, int, std::uint64_t, openrac::gaddr, int);
using StatusText = void (*)(openrac::gaddr);
using HudFlags = void (*)(int, int);
IconFrame s_icon_frame = nullptr;
Sprite s_sprite = nullptr;
Rect s_rect = nullptr;
CentreText s_centre_text = nullptr;
StatusText s_status_text = nullptr;
HudFlags s_hud_flags = nullptr;
bool s_item = false;
bool s_was_selected = false;
int s_name_id = -1; // while the item's details are drawn: the text id its name replaces
openrac::gaddr s_name = 0;
constexpr auto kRows = buy_all_ammo::rac1_rows;

// The game thread publishes a compact immutable snapshot; the overlay draws
// on the window thread without touching guest RAM or non-atomic game state.
std::atomic<std::uint64_t> s_prompt{0};
constexpr std::uint64_t kHintMask = 0xFFu;
constexpr unsigned kCostShift = 8u;
void publish_prompt() {
    const auto hint = s_show ? s_hint : Hint::Hidden;
    const std::uint64_t bits =
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(s_cost)) << kCostShift)
        | static_cast<std::uint64_t>(hint);
    s_prompt.store(bits, std::memory_order_release);
}

// The native 512 x 448 vendor picture: between Buy and Exit monitors,
// above the weapon carousel. Adapted from SDK 1.31's vendor-prompt example.
constexpr float kPanelX = 176.0f;
constexpr float kPanelY = 274.0f;
constexpr float kPanelW = 160.0f;
constexpr float kPanelH = 28.0f;
void draw_prompt(void*, const openrac_overlay* o) {
    if (!o || o->size < offsetof(openrac_overlay, phase) + sizeof(o->phase) ||
        o->phase != OPENRAC_OVERLAY_MENU || !o->rect || !o->text || !o->text_width)
        return;
    const auto bits = s_prompt.load(std::memory_order_acquire);
    const auto hint = static_cast<Hint>(bits & kHintMask);
    if (hint == Hint::Hidden) return;
    const auto cost = static_cast<std::uint32_t>(bits >> kCostShift);
    char prompt[96] = {};
    switch (hint) {
        case Hint::Buy:
            std::snprintf(prompt, sizeof(prompt), OPENRAC_UI_SQUARE " Buy all - %u bolts", cost);
            break;
        case Hint::Partial:
            std::snprintf(prompt, sizeof(prompt), OPENRAC_UI_SQUARE " Buy all - %u bolts (partial)", cost);
            break;
        case Hint::Full:
            std::snprintf(prompt, sizeof(prompt), OPENRAC_UI_SQUARE " Buy all - Ammo full");
            break;
        case Hint::Insufficient:
            std::snprintf(prompt, sizeof(prompt), OPENRAC_UI_SQUARE " Buy all - Not enough bolts");
            break;
        case Hint::Purchased:
            std::snprintf(prompt, sizeof(prompt), "Ammo bought for %u bolts", cost);
            break;
        default: return;
    }

    // RRGGBBAA: translucent charcoal and a subtle accent along its top.
    // OPENRAC_UI_SQUARE is rendered by the port as the currently active input.
    o->rect(o->context, kPanelX, kPanelY, kPanelW, kPanelH, 0x080B10B8u);
    o->rect(o->context, kPanelX, kPanelY, kPanelW, 1.6f, 0x6192B8D0u);
    float height = 15.0f;
    float width = o->text_width(o->context, height, prompt);
    while (width > kPanelW - 12.0f && height > 10.0f) {
        height -= 1.0f;
        width = o->text_width(o->context, height, prompt);
    }
    o->text(o->context, kPanelX + (kPanelW - width) * 0.5f,
            kPanelY + (kPanelH - height) * 0.5f, height, 0xF4F6FFFFu, prompt);
}
openrac::gaddr menu(const openrac::Mod& mod, const Disc& disc) {
    return mod.relocate_level(0, disc.vendor);
}
void sound(openrac::Mod& mod, const Disc& disc, int id) {
    const auto vendor = menu(mod, disc);
    const auto owner = vendor ? mod.memory().read<openrac::gaddr>(vendor + 0x1Cu) : 0;
    if (owner) s_sound(id, 0, owner);
}
void touch(openrac::Mod& mod, bool visible) {
    if (visible != s_touch) {
        mod.touch_hint("buy_all_ammo", visible);
        s_touch = visible;
    }
}
int collect(openrac::Mod& mod, const Disc& disc,
            std::array<Candidate, kItems>& out, openrac::gaddr& ammo) {
    if (mod.loaded_level() < 0) return 0;
    const auto mode = mod.relocate_level(0, disc.mode);
    if (!mode || mod.memory().read<std::int32_t>(mode) != 5) return 0;
    ammo = mod.relocate(disc.ammo);
    return vendor_buy_all::rac1::candidates(mod.memory(), menu(mod, disc),
        mod.relocate_level(0, disc.table), ammo, mod.relocate(disc.owned), out);
}
// Buys what the quote can pay for, with the vendor's own sound, or refuses. True when it bought.
bool purchase(openrac::Mod& mod, const Disc& disc, const Quote& quote, openrac::gaddr ammo) {
    const auto& plan = quote.affordable;
    if (!plan.count || plan.cost <= 0) {
        sound(mod, disc, 2);
        s_notice = 0;
        return false;
    }
    mod.bolts(-plan.cost);
    for (int i = 0; i < plan.count; ++i) {
        const auto& entry = plan.entries[static_cast<std::size_t>(i)];
        const auto address = ammo + static_cast<std::uint32_t>(entry.item) * 4u;
        mod.memory().write<std::int32_t>(address,
            mod.memory().read<std::int32_t>(address) + entry.amount);
    }
    sound(mod, disc, 7);
    s_cost = plan.cost;
    s_notice = mod.version() == "pal" ? 100 : 120;
    mod.info("Vendor Buy All: RAC1 bought " + std::to_string(plan.count) +
             " ammo types for " + std::to_string(plan.cost) + " bolts");
    return true;
}
void tick(openrac::Mod& mod, const Disc& disc) {
    const bool pressed = s_pressed;
    s_pressed = false;
    std::array<Candidate, kItems> entries{};
    openrac::gaddr ammo = 0;
    const int count = collect(mod, disc, entries, ammo);
    // With the item in the list the Square prompt is not needed. A list without room for it
    // still gets the prompt.
    if (!count || (s_item && has_item(mod.memory(), menu(mod, disc), kRows))) {
        s_hint = Hint::Hidden;
        s_notice = 0;
        touch(mod, false);
        publish_prompt();
        return;
    }
    touch(mod, true);
    const auto quote = make_quote(entries, count, mod.bolts());
    if (pressed) purchase(mod, disc, quote, ammo);
    if (s_notice > 0) {
        --s_notice;
        s_hint = Hint::Purchased;
    } else {
        s_hint = hint_for(quote);
        s_cost = quote.affordable.cost;
    }
    publish_prompt();
}

// The vendor's top screen: its dot letters are capitals and ! ' , - . only.
void say(openrac::Mod& mod, const char* text) {
    if (const auto address = mod.guest_text(text)) s_status_text(address);
}
const char* status_for(Hint hint) {
    switch (hint) {
        case Hint::Full: return "ALL YOUR WEAPONS ARE FULL!";
        case Hint::Insufficient: return "YOU CAN'T AFFORD ANY AMMO!";
        case Hint::Partial: return "NOT ENOUGH BOLTS TO FILL EVERYTHING, BUT TAKE WHAT YOU CAN!";
        default: return "FILL UP ALL YOUR WEAPONS!";
    }
}
// The item borrows a weapon's id, whose own ammo counter would be misleading.
void hide_ammo_counter(openrac::Mod& mod, openrac::gaddr vendor) {
    auto memory = mod.memory();
    const int element = memory.read<std::int32_t>(vendor + 0x50u);
    if (element == -1) return;
    s_hud_flags(element, 0);
    memory.write<std::int32_t>(vendor + 0x50u, -1);
}
// Runs in place of the purchase panel: the game's buy button sets its first step just before.
// True when the item took the tick.
bool item_update(openrac::Mod& mod, const Disc& disc) {
    auto memory = mod.memory();
    const auto vendor = menu(mod, disc);
    if (!item_selected(memory, vendor, kRows)) {
        s_was_selected = false;
        return false;
    }
    hide_ammo_counter(mod, vendor);
    const bool buying = memory.read<std::int32_t>(vendor + kRows.buy_step) != 0;
    if (buying) memory.write<std::int32_t>(vendor + kRows.buy_step, 0);
    if (!buying && s_was_selected) return true;
    std::array<Candidate, kItems> entries{};
    openrac::gaddr ammo = 0;
    const int count = collect(mod, disc, entries, ammo);
    if (!count) return true;
    const auto quote = make_quote(entries, count, mod.bolts());
    if (buying && purchase(mod, disc, quote, ammo)) say(mod, "THANK YOU!");
    else say(mod, status_for(hint_for(quote)));
    s_was_selected = true;
    return true;
}
// A black tile over the borrowed weapon's icon: two of the weapons it fills, and ALL.
void draw_item_tile(openrac::Mod& mod, const Disc& disc, openrac::gaddr vendor, int x) {
    const auto memory = mod.memory();
    s_rect(x, 6, x + 48, 54, 512, 128, 0x80000000u);
    const auto info = mod.relocate(disc.item_info);
    const int count = memory.read<std::int32_t>(vendor + kRows.count);
    int drawn = 0;
    for (int row = 1; row < count && drawn < 2; ++row) {
        const auto at = vendor + kRows.rows + static_cast<std::uint32_t>(row) * kRows.row_size;
        const int item = memory.read<std::int32_t>(at);
        if (item < 0 || item >= vendor_buy_all::rac1::items ||
            memory.read<std::int32_t>(at + 4u) != 1) continue;
        const auto icon = memory.read<std::uint16_t>(
            info + static_cast<std::uint32_t>(item) * vendor_buy_all::rac1::info_size + 0x38u);
        // Frame 2 is the weapon's ammo; 0 is what the game gives for a picture not loaded.
        const int frame = s_icon_frame(icon, 2);
        if (!frame) continue;
        s_sprite(frame, x + 1 + 24 * drawn++, 8, 22, 22, 0x80);
    }
    if (const auto all = mod.guest_text("ALL")) s_centre_text(x + 24, 34, 0x80F0F0F0u, all, -1);
}
void draw_item_in_strip(openrac::Mod& mod, const Disc& disc) {
    const auto memory = mod.memory();
    const auto vendor = menu(mod, disc);
    if (!has_item(memory, vendor, kRows)) return;
    const int count = memory.read<std::int32_t>(vendor + kRows.count);
    // Up to seven icons stand still; a longer row turns round under the cursor, and can show the
    // same row twice.
    if (count < 8) {
        draw_item_tile(mod, disc, vendor, 12);
        return;
    }
    const int selected = memory.read<std::int32_t>(vendor + kRows.selected);
    const int scroll = memory.read<std::int32_t>(vendor + 0x4Cu);
    for (int i = -2; i < 9; ++i)
        if ((count * 2 + i + selected - 3) % count == 0)
            draw_item_tile(mod, disc, vendor, scroll - 100 + (i + 2) * 56);
}
// The details screen draws the item as if it were sold itself: a name and one price. The words it
// reads for that are set for the draw and put back after.
template<class Original>
void draw_item_details(openrac::Mod& mod, const Disc& disc, const Original& original) {
    auto memory = mod.memory();
    const auto vendor = menu(mod, disc);
    std::array<Candidate, kItems> entries{};
    openrac::gaddr ammo = 0;
    const int count = item_selected(memory, vendor, kRows) ? collect(mod, disc, entries, ammo) : 0;
    if (!count) {
        original();
        return;
    }
    const auto quote = make_quote(entries, count, mod.bolts());
    const auto hint = hint_for(quote);
    const auto item = memory.read<std::uint32_t>(vendor + kRows.rows);
    const auto kind = vendor + kRows.rows + 4u;
    const auto price = mod.relocate(disc.screen_prices) + item * vendor_buy_all::rac1::price_size;
    const auto persuader = mod.relocate(disc.owned) + vendor_buy_all::rac1::persuader;
    const int old_price = memory.read<std::int32_t>(price);
    const auto old_persuader = memory.read<std::uint8_t>(persuader);
    memory.write<std::int32_t>(kind, 0);
    memory.write<std::int32_t>(price, shown_price(quote));
    memory.write<std::uint8_t>(persuader, 0);
    s_name = mod.guest_text(hint == Hint::Full ? "Ammo Full"
                            : hint == Hint::Partial ? "Some Ammo" : "All Ammo");
    s_name_id = memory.read<std::int32_t>(
        mod.relocate(disc.item_info) + item * vendor_buy_all::rac1::info_size);
    original();
    s_name_id = -1;
    memory.write<std::uint8_t>(persuader, old_persuader);
    memory.write<std::int32_t>(price, old_price);
    memory.write<std::int32_t>(kind, 1);
}
void load_item(openrac::Mod& mod, const Disc& disc) {
    s_icon_frame = mod.function<IconFrame>(disc.icon_frame);
    s_sprite = mod.function<Sprite>(disc.sprite);
    s_rect = mod.function<Rect>(disc.rect);
    s_centre_text = mod.function<CentreText>(disc.centre_text);
    s_status_text = mod.function<StatusText>(disc.status_text);
    s_hud_flags = mod.function<HudFlags>(disc.hud_flags);
    s_was_selected = false;
    s_name_id = -1;
    s_name = 0;
    s_item = s_icon_frame && s_sprite && s_rect && s_centre_text && s_status_text && s_hud_flags;
    if (!s_item) {
        mod.warn("RAC1 vendor item unavailable on this OpenRAC: using the Square prompt");
        return;
    }
    mod.hook<openrac::rac1::Vendor_BuildItemList>([&mod, &disc](auto original, std::int32_t skip) {
        auto memory = mod.memory();
        const auto vendor = menu(mod, disc);
        if (vendor) clear_marks(memory, vendor, kRows);
        original(skip);
        if (vendor) insert_item(memory, vendor, kRows, true);
    });
    mod.hook<openrac::rac1::Vendor_OpenMenu>([&mod, &disc](auto original, std::uint32_t moby) {
        original(moby);
        auto memory = mod.memory();
        const auto vendor = menu(mod, disc);
        s_was_selected = false;
        if (!has_item(memory, vendor, kRows)) return;
        // The game starts in the middle of the row.
        memory.write<std::int32_t>(vendor + kRows.selected, 0);
        memory.write<std::int32_t>(vendor + 0x4Cu, 0);
        hide_ammo_counter(mod, vendor);
    });
    mod.hook<openrac::rac1::Vendor_MenuUpdate>([&mod, &disc](auto original) {
        if (!item_update(mod, disc)) original();
    });
    mod.hook<openrac::rac1::Vendor_DrawIconStrip>([&mod, &disc](auto original) {
        original();
        draw_item_in_strip(mod, disc);
    });
    mod.hook<openrac::rac1::Vendor_DrawDetails>([&mod, &disc](auto original) {
        draw_item_details(mod, disc, original);
    });
    mod.hook<openrac::rac1::msg_string>([](auto original, std::int32_t id) -> std::int32_t {
        if (s_name && id == s_name_id) return static_cast<std::int32_t>(s_name);
        return original(id);
    });
}
} // namespace

void load_rac1(openrac::Mod& mod) {
    const Disc* disc = nullptr;
    for (const auto& candidate : vendor_buy_all::rac1::discs)
        if (mod.version() == candidate.version) disc = &candidate;
    if (!disc) throw openrac::Error("Unknown RAC1 disc version");
    if (!mod.has_overlay_phases())
        throw openrac::Error("RAC1 menu overlay requires OpenRAC API 1.31");
    s_down = s_pressed = s_touch = false;
    s_hint = Hint::Hidden;
    s_cost = s_notice = 0;
    s_prompt.store(0, std::memory_order_relaxed);
    s_show = mod.setting<bool>("show_hud");
    s_sound = mod.required_function<Sound>(disc->sound);
    s_item = false;
    if (mod.setting<std::string>("style") != "button") load_item(mod, *disc);
    mod.on_pad([](int port, std::uint8_t* report, int size) {
        if (port != 0 || !report || size < 2) return;
        const auto buttons = static_cast<std::uint16_t>(report[0]) |
                             (static_cast<std::uint16_t>(report[1]) << 8);
        const bool down = (buttons & 0x8000u) == 0;
        if (down && !s_down) s_pressed = true;
        s_down = down;
    });
    mod.on_frame([&mod, disc] { tick(mod, *disc); });
    if (!mod.on_overlay_phases(draw_prompt, nullptr, OPENRAC_OVERLAY_MENU))
        throw openrac::Error("OpenRAC refused RAC1's vendor menu overlay");
    mod.info(std::string("Vendor Buy All 0.3.0-dev.1: RAC1 ")
             + (s_item ? "vendor item" : "Square prompt") + "; HUD "
             + (s_show ? "enabled" : "disabled"));
}
