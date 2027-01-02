// SPDX-License-Identifier: MIT
// The "all ammo" item in a simulated vendor: each game's list, open, buy and draw steps, in the
// order its decompilation gives, around the mod's hooks.
#include "openrac/mod.hpp"
#include "rac1_vendor.hpp"
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {
std::vector<std::uint8_t> ram(0x02000000u);
openrac::Memory mem(ram.data());
std::map<std::string, void*> hooks;
openrac_frame_fn frame_fn = nullptr;
void* frame_user = nullptr;
std::string version, style = "item";
bool rac1 = false, touch = false, functions_missing = false;
int balance = 0, level_items = 3;
std::vector<int> sounds, icons;
std::vector<std::string> said, drawn_text;
std::uint32_t vendor = 0, next_text = 0x01800000u, next_frame = 0x01900000u;
buy_all_ammo::RowLayout layout{};

void check(bool ok, const std::string& why) {
    if (!ok) { std::cerr << "FAIL (" << version << "): " << why << '\n'; std::exit(EXIT_FAILURE); }
}
int rd(std::uint32_t a) { return mem.read<std::int32_t>(a); }
void wr(std::uint32_t a, int v) { mem.write<std::int32_t>(a, v); }
std::uint32_t row(int i) { return vendor + layout.rows + static_cast<std::uint32_t>(i) * layout.row_size; }
int rows() { return rd(vendor + layout.count); }
int cursor() { return rd(vendor + layout.selected); }
std::string text_at(std::uint32_t a) {
    std::string s;
    while (const char c = mem.read<char>(a++)) s += c;
    return s;
}
std::uint32_t put_text(const char* s) {
    const auto at = next_text;
    do mem.write<char>(next_text++, *s); while (*s++);
    return at;
}
template<class Fn> Fn hooked(const char* name) {
    check(hooks.count(name) != 0, std::string("hook taken: ") + name);
    return reinterpret_cast<Fn>(hooks[name]);
}
void tick() { frame_fn(frame_user); }

// The list both games build: weapons for sale, then ammo. Item 2 and 3 are owned, 9 is for sale.
constexpr int kItem[] = {9, 2, 3};
void g_build(std::int32_t) {
    for (int i = 0; i < level_items; ++i) {
        wr(row(i), i < 3 ? kItem[i] : 30 + i);
        wr(row(i) + 4u, i < 3 && i > 0 ? 1 : 0);
        wr(row(i) + 8u, 0);
        if (!rac1) wr(row(i) + 12u, 0xCDB);
        wr(row(i) + 16u, 100 + i);
    }
    wr(vendor + layout.count, level_items);
}
std::int32_t g_text(std::int32_t id) {
    static std::map<int, std::uint32_t> texts;
    if (!texts.count(id)) texts[id] = put_text(("text " + std::to_string(id)).c_str());
    return static_cast<std::int32_t>(texts[id]);
}
int f_sound(int id, int, std::uint32_t owner) { check(owner == 0x6000u, "sound owner"); sounds.push_back(id); return 1; }
int f_icon(int id, int) { return id; }
void f_sprite1(int frame, int, int, int, int, int) { icons.push_back(frame); }
void f_rect1(int, int, int, int, int, int, std::uint64_t) {}
int f_centre(int, int, std::uint64_t, std::uint32_t t, int) { drawn_text.push_back(text_at(t)); return 0; }
void f_status(std::uint32_t t) { said.push_back(text_at(t)); }
void f_hud(int, int) {}
void f_sprite2(int frame, int, int, int, int, std::uint32_t) { icons.push_back(frame); }
void f_print(float, float, std::uint64_t, std::uint32_t t, int, float, std::uint64_t, std::uint32_t) { drawn_text.push_back(text_at(t)); }
std::uint64_t f_texture(int) { return 0; }
void f_scissor(int, int, int, int) {}
void f_rect2(int, int, int, int, std::uint64_t) {}

void* function(const char* asked) {
    const std::string n = asked;
    const auto is = [&](std::initializer_list<const char*> names) {
        for (const char* name : names) if (n == name) return true;
        return false;
    };
    if (functions_missing && is({"func_00200198", "FUN_001ff960", "func_0028E588", "func_0028EE08", "func_0028EDF0"})) return nullptr;
#define F(f, ...) if (is({__VA_ARGS__})) return reinterpret_cast<void*>(&f)
    if (rac1) {
        F(f_sound, "func_0022ED80", "FUN_0022da68"); F(f_icon, "func_00200198", "FUN_001ff960");
        F(f_sprite1, "func_00200468", "FUN_001ffc30"); F(f_rect1, "func_001FBAB8", "FUN_001fb8f0");
        F(f_centre, "func_001F6F40", "FUN_001f6b88"); F(f_status, "func_002391A8", "FUN_00237e90");
        F(f_hud, "func_001FFDA0", "FUN_001ff570");
    } else {
        F(f_sound, "func_002E6AC8", "func_002E6B30", "func_002E5CF8"); F(f_icon, "func_0028E588", "func_0028EE08", "func_0028EDF0");
        F(f_sprite2, "func_0028EA58", "func_0028F2D8", "func_0028F2C0"); F(f_status, "func_002F88D8", "func_002F9858", "func_002F9768");
        F(f_print, "func_0027FB48", "func_0027FCB0", "func_0027F640"); F(f_texture, "func_0027CD60", "func_0027CED8", "func_0027C878");
        F(f_scissor, "func_002FD678", "func_002FD4B0", "func_002FC620"); F(f_rect2, "func_0027E338", "func_0027E4D0", "func_0027DE50");
    }
#undef F
    check(false, "unknown function " + n);
    return nullptr;
}

// What the game's own steps see of the list while it draws and buys.
bool dialog_ran = false;
std::vector<int> strip;
std::string details;
int details_price = 0;
std::uint32_t prices = 0, info = 0, owned = 0, ammo = 0;
void g_open1(std::uint32_t moby) {
    for (std::uint32_t a = 0; a < 0x220u; a += 4) wr(vendor + a, 0);
    wr(vendor + 0x1Cu, static_cast<int>(moby));
    wr(vendor + 0x50u, 7);
    hooked<void (*)(std::int32_t)>("rac1.vendor.build_item_list")(0);
    wr(vendor + 0x58u, rows() / 2);
    wr(vendor + 0x4Cu, 40);
}
void g_purchase1() { if (rd(vendor + 0x5Cu)) { dialog_ran = true; wr(vendor + 0x5Cu, 2); } }
void g_strip() { strip.clear(); for (int i = 0; i < rows(); ++i) strip.push_back(rd(row(i))); }
void g_details1() {
    const int item = rd(row(cursor()));
    const auto text = hooked<std::int32_t (*)(std::int32_t)>("rac1.text.msg_string");
    details = text_at(static_cast<std::uint32_t>(text(rd(info + static_cast<std::uint32_t>(item) * 0x4Cu))));
    check(rd(row(cursor()) + 4u) == 1 || !ram[owned + 35u], "no struck-out discount on the item");
    details_price = rd(prices + static_cast<std::uint32_t>(item) * 0x18u);
}
std::int32_t g_price() { return 777; }
int preview_kind = -1;
void g_preview() { preview_kind = rd(row(cursor()) + 4u); }
std::uint32_t g_color(std::int32_t) { return 0xFFFFFFu; }

const std::map<std::string, void*> originals = {
    {"rac1.text.msg_string", reinterpret_cast<void*>(&g_text)},
    {"rac1.vendor.build_item_list", reinterpret_cast<void*>(&g_build)},
    {"rac1.vendor.draw_details", reinterpret_cast<void*>(&g_details1)},
    {"rac1.vendor.icon_strip.draw", reinterpret_cast<void*>(&g_strip)},
    {"rac1.vendor.menu_update", reinterpret_cast<void*>(&g_purchase1)},
    {"rac1.vendor.open_menu", reinterpret_cast<void*>(&g_open1)},
    {"rac2.text.by_id", reinterpret_cast<void*>(&g_text)},
    {"rac2.vendor.build_list", reinterpret_cast<void*>(&g_build)},
    {"rac2.vendor.draw_list", reinterpret_cast<void*>(&g_strip)},
    {"rac2.vendor.preview", reinterpret_cast<void*>(&g_preview)},
    {"rac2.vendor.price", reinterpret_cast<void*>(&g_price)},
};

openrac_api make_api() {
    openrac_api api{};
    api.size = sizeof api; api.api_major = 1; api.api_minor = 42;
    api.game = rac1 ? "rac1" : "rac2"; api.version = version.c_str(); api.memory = ram.data();
    api.log = [](openrac_mod*, int level, const char* text) { if (level > 2) std::cerr << text << '\n'; };
    api.setting_bool = [](openrac_mod*, const char*) { return 1; };
    api.setting_string = [](openrac_mod*, const char*) { return style.c_str(); };
    api.function = &function;
    api.hook = [](openrac_mod*, const char* id, const char*, void* replacement, void** original) {
        check(originals.count(id) != 0, std::string("known hook ") + id);
        hooks[id] = replacement;
        *original = originals.at(id);
        return 0;
    };
    api.hook_entry = [](const char*, const char*) { return reinterpret_cast<void*>(&g_color); };
    api.on_frame = [](openrac_mod*, openrac_frame_fn fn, void* user) { frame_fn = fn; frame_user = user; return 0; };
    api.on_pad = [](openrac_mod*, openrac_pad_fn, void*) { return 0; };
    api.on_overlay_phases = [](openrac_mod*, openrac_overlay_fn, void*, std::uint32_t) { return 0; };
    api.overlay_image_create = [](openrac_mod*, const openrac_overlay_image*) { return 1; };
    api.loaded_level = [] { return 4; };
    api.relocate_data = [](openrac_gaddr a) { return a; };
    api.relocate_level_data = [](int, openrac_gaddr a) { return a; };
    api.stack_push = [](std::uint32_t, openrac_gaddr* saved) { *saved = 0; return next_frame; };
    api.stack_pop = [](openrac_gaddr) {};
    api.guest_text = [](openrac_mod*, const char* t) { return put_text(t); };
    api.bolts = [](int add) { balance += add; return balance; };
    api.touch_hint = [](openrac_mod*, const char*, int on) { touch = on != 0; };
    return api;
}

void test_rac1() {
    const vendor_buy_all::rac1::Disc* disc = nullptr;
    for (const auto& d : vendor_buy_all::rac1::discs) if (version == d.version) disc = &d;
    vendor = disc->vendor; layout = buy_all_ammo::rac1_rows;
    prices = disc->screen_prices; info = disc->item_info; owned = disc->owned; ammo = disc->ammo;
    wr(disc->mode, 5);
    ram[owned + 2u] = ram[owned + 3u] = ram[owned + 35u] = 1;
    for (std::uint32_t item : {2u, 3u}) {
        mem.write<std::uint16_t>(disc->table + item * 0x18u + 8u, 5);
        mem.write<std::uint16_t>(disc->table + item * 0x18u + 0xAu, 10);
        mem.write<std::uint16_t>(disc->table + item * 0x18u + 0xEu, 10);
        wr(info + item * 0x4Cu, 500 + static_cast<int>(item));
        mem.write<std::uint16_t>(info + item * 0x4Cu + 0x38u, static_cast<std::uint16_t>(60000 + item));
        wr(prices + item * 0x18u, 1234);
    }
    wr(ammo + 8u, 3); wr(ammo + 12u, 8);
    balance = 100;
    const auto open = hooked<void (*)(std::uint32_t)>("rac1.vendor.open_menu");
    const auto update = hooked<void (*)()>("rac1.vendor.menu_update");
    const auto draw_details = hooked<void (*)()>("rac1.vendor.draw_details");
    const auto draw_strip = hooked<void (*)()>("rac1.vendor.icon_strip.draw");
    open(0x6000u);
    check(rows() == 4 && cursor() == 0 && rd(vendor + 0x4Cu) == 0, "the vendor opens on the item");
    check(rd(row(0)) == 2 && rd(row(1)) == 9 && rd(row(3)) == 3, "the game's rows follow it");
    check(rd(vendor + 0x50u) == -1, "no ammo counter of the borrowed weapon");
    wr(vendor, 1); // open
    update(); tick();
    check(said.back() == "FILL UP ALL YOUR WEAPONS!" && !touch, "message, and no Square prompt");
    draw_details();
    check(details == "All Ammo" && details_price == 45, "name and total price: 7 and 2 rounds at 5");
    check(rd(prices + 48u) == 1234 && ram[owned + 35u] == 1 && rd(row(0) + 4u) == 1, "tables put back");
    draw_strip();
    check(icons == std::vector<int>({60002, 60003}) && drawn_text.back() == "ALL", "its tile");
    wr(vendor + 0x5Cu, 1); update(); // the game's buy button
    check(!dialog_ran && rd(vendor + 0x5Cu) == 0, "one press, no dialog");
    check(balance == 55 && rd(ammo + 8u) == 10 && rd(ammo + 12u) == 10, "every weapon filled at normal prices");
    check(sounds == std::vector<int>({7}) && said.back() == "THANK YOU!", "purchase feedback");
    draw_details();
    check(details == "Ammo Full" && details_price == 0, "full");
    wr(vendor + 0x5Cu, 1); update();
    check(balance == 55 && sounds.back() == 2, "full: refused");
    wr(ammo + 8u, 0); balance = 12;
    draw_details();
    check(details == "Some Ammo" && details_price == 10, "a partial refill shows what it takes");
    wr(vendor + 0x5Cu, 1); update();
    check(balance == 2 && rd(ammo + 8u) == 2, "partial refill");
    draw_details();
    check(details == "All Ammo" && details_price == 40, "too few bolts: the full price");
    wr(vendor + 0x5Cu, 1); update();
    check(balance == 2 && sounds.back() == 2 && rd(ammo + 8u) == 2, "too few bolts: refused");
    wr(vendor + 0x58u, 2); wr(vendor + 0x5Cu, 1); update();
    check(dialog_ran && rd(vendor + 0x5Cu) == 2, "other rows keep the game's dialog");
    draw_details();
    check(details == "text 502" && details_price == 1234, "other rows keep their name and price");
    wr(vendor + 0x5Cu, 0);
    hooked<void (*)(std::int32_t)>("rac1.vendor.build_item_list")(0); // after a purchase
    check(rows() == 4 && cursor() == 2 && rd(row(2)) == 2 &&
          mem.read<std::uint32_t>(row(1) + 12u) != buy_all_ammo::row_mark, "a rebuilt list has the item once");
    level_items = 16; open(0x6000u); wr(vendor, 1); update(); tick();
    check(rows() == 16 && cursor() == 8 && touch, "a list without room keeps the Square prompt");
}

void test_rac2() {
    const bool pal = version == "pal", us2 = version == "ntsc2";
    vendor = us2 ? 0x0021F1C0u : 0x0021F240u; layout = buy_all_ammo::rac2_rows;
    const std::uint32_t table = us2 ? 0x00239B20u : 0x00239BA0u, slot = pal ? 0x001395E8u : 0x00139568u;
    ammo = pal ? 0x00139708u : 0x00139688u;
    owned = pal ? 0x001A7B80u : us2 ? 0x001A7B00u : 0x001A7AF8u;
    const std::uint32_t mode = pal ? 0x001A8C60u : 0x001A8BB0u;
    for (std::uint32_t item : {2u, 3u, 9u}) {
        ram[slot + item] = static_cast<std::uint8_t>(item + 10u);
        const auto r = table + (item + 10u) * 0xE0u;
        wr(r + 8u, 500 + static_cast<int>(item));
        mem.write<std::uint16_t>(r + 0x3Cu, static_cast<std::uint16_t>(60000 + item));
        mem.write<std::uint16_t>(r + 0x88u, 5);
        mem.write<std::uint16_t>(r + 0x8Eu, 10);
    }
    ram[owned + 2u] = ram[owned + 3u] = 1;
    wr(ammo + 8u, 3); wr(ammo + 12u, 8);
    balance = 100;
    const auto build = hooked<void (*)(std::int32_t)>("rac2.vendor.build_list");
    const auto price = hooked<std::int32_t (*)()>("rac2.vendor.price");
    const auto preview = hooked<void (*)()>("rac2.vendor.preview");
    const auto draw = hooked<void (*)()>("rac2.vendor.draw_list");
    const auto text = hooked<std::int32_t (*)(std::int32_t)>("rac2.text.by_id");
    const auto name = [&] { return text_at(static_cast<std::uint32_t>(text(502))); };
    const auto open = [&] { // OpenVendorMenu
        for (std::uint32_t a = 0; a < 0x760u; a += 4) wr(vendor + a, 0);
        build(0);
        const int count = rows();
        wr(vendor + 0x80u, count / 2);
        wr(vendor + 0x6Cu, ((count < 3 ? 1 : count / 2) - count / 2) * 40);
        wr(vendor + 0x28u, 0x6000);
        wr(mode, 5);
    };
    // UpdateShopMenuInput, then VendorPurchaseDialogUpdate: a press of the buy button.
    const auto press = [&] {
        const auto r = row(cursor());
        const int item = rd(r);
        if (rd(r + 4u) == 0 ? balance >= price()
                            : rd(ammo + static_cast<std::uint32_t>(item) * 4u) < 10 && balance >= 5) {
            wr(vendor + 0x84u, 1); sounds.push_back(0);
            if (rd(r + 4u) == 0 && balance < price()) sounds.push_back(2);
            wr(vendor + 0x84u, 2);
        } else sounds.push_back(2);
    };
    open(); tick();
    check(rows() == 4 && cursor() == 0 && rd(vendor + 0x6Cu) == 0, "the vendor opens on the item");
    check(rd(row(0)) == 2 && rd(row(1)) == 9 && rd(row(3)) == 3, "the game's rows follow it");
    preview();
    check(preview_kind == 1 && rd(row(0) + 4u) == 0, "the ammo model turns in the preview");
    check(said.back() == "Buy ammo for all your weapons." && !touch, "message, and no Square prompt");
    check(name() == "All Ammo" && price() == 45, "name and total price: 7 and 2 rounds at 5");
    draw();
    check(strip == std::vector<int>({9, 2, 3}) && rows() == 4 && cursor() == 0 && rd(row(0)) == 2 &&
          rd(row(1)) == 9 && rd(row(3)) == 3, "the game draws its own rows, and the list is put back");
    check(icons == std::vector<int>({60002, 60003}) && drawn_text.back() == "ALL", "its icon");
    press(); price(); // the prompt is drawn before the mod's tick
    check(rd(vendor + 0x84u) == 0, "one press, no dialog");
    tick();
    check(balance == 55 && rd(ammo + 8u) == 10 && rd(ammo + 12u) == 10, "every weapon filled at normal prices");
    check(sounds == std::vector<int>({0, 7}), "purchase sounds");
    check(said.back() == "Thank you! Ammo bought for 45 bolts.", "purchase message");
    tick();
    check(balance == 55, "bought once");
    check(rd(row(0) + 4u) == 1 && name() == "All", "full: an ammo row that is maxed out");
    press(); tick();
    check(balance == 55 && sounds.back() == 2, "full: refused");
    wr(ammo + 8u, 0); balance = 12; tick();
    check(rd(row(0) + 4u) == 0 && name() == "All Ammo (partial)" && price() == 10, "a partial refill shows what it takes");
    press(); tick(); // the mod's tick comes before the draw
    check(balance == 2 && rd(ammo + 8u) == 2, "partial refill");
    check(price() == 40, "too few bolts: the full price");
    press(); tick();
    check(balance == 2 && sounds.back() == 2 && rd(ammo + 8u) == 2, "too few bolts: refused");
    wr(vendor + 0x80u, 1);
    check(price() == 777 && name() == "text 502", "other rows keep their name and price");
    balance = 5000; press(); tick();
    check(rd(vendor + 0x84u) == 2 && balance == 5000, "other rows keep the game's dialog");
    wr(vendor + 0x84u, 0);
    build(0); // after a purchase
    check(rows() == 4 && cursor() == 1 && rd(row(1)) == 9 && rd(row(2)) == 2, "a rebuilt list has the item once");
    wr(vendor + 0x50u, 3); // the armour vendor reads the same words as other things
    check(price() == 777, "other vendors are left alone");
    level_items = 64; open(); tick();
    check(rows() == 64 && cursor() == 32, "a list without room is left alone");
}
} // namespace

extern "C" int openrac_mod_load(const openrac_api*, openrac_mod*);

int main(int argc, char** argv) {
    check(argc == 3, "usage: game disc");
    rac1 = std::string(argv[1]) == "rac1";
    version = argv[2];
    auto api = make_api();
    auto* const handle = reinterpret_cast<openrac_mod*>(1);
    check(openrac_mod_load(&api, handle) == 0, "the mod loads");
    rac1 ? test_rac1() : test_rac2();

    // Without a function the item needs, or with the button style, only the Square prompt is there.
    for (const bool missing : {true, false}) {
        hooks.clear();
        functions_missing = missing;
        style = missing ? "item" : "button";
        check(openrac_mod_load(&api, handle) == 0, "the mod loads with the Square prompt");
        check(hooks.size() == (rac1 ? 0u : 1u), "the Square prompt takes no item hooks");
    }
    std::cout << argv[1] << ' ' << version << " vendor item passed\n";
}
