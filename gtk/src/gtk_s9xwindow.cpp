/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gtk_compat.h"
#include "gtk_config.h"

#ifdef GDK_WINDOWING_X11
#include <X11/Xatom.h>
#endif

#ifdef USE_XV
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xv.h>
#include <X11/extensions/Xvlib.h>
#endif

#include "gtk_shader_parameters.h"
#include "gtk_state_preview_dialog.h"

#include "gtk_s9x.h"
#include "common/about_text.hpp"
#include "gtk_language.h"
#include "gtk_bios_manager.h"
#include "gtk_preferences.h"
#include "gtk_display.h"
#include "gtk_file.h"
#include "gtk_sound.h"
#include "gtk_control.h"
#include "gtk_cheat.h"
#include "gtk_netplay.h"
#include "gtk_movie.h"
#include "gtk_audio_waveform.h"
#include "gtk_ppu_viewer.h"
#include "gtk_lua_window.h"
#include "gtk_tool_windows.h"
#include "gtk_3d_view.h"
#include "lua/lua_engine.h"
#include "common/audio/audio_waveform.hpp"
#include "common/desktop/xdg_app_icon.hpp"
#include "gtk_logos.h"
#include "gtk_retroachievements.h"
#include "retroachievements.h"
#include "gtk_s9xwindow.h"

#include "fmt/format.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <unistd.h>
#include <utility>

#include "snes9x.h"
#include "msu1.h"
#include "ppu.h"
#include "controls.h"
#include "movie.h"
#include "snapshot.h"
#include "common/recording/avi_recorder.hpp"
#include "common/video/screen_content.hpp"
#include "apu/apu.h"
#include "memmap.h"
#include "cpuexec.h"
#include "gfx.h"
#include "snapshot.h"
#include "screenshot.h"
#include "netplay.h"
#include "display.h"
#include "voicekun.h"
#include "barcodereaders.h"
#include "gtk_barcodes.h"
#include "gtk_gb_printer.h"
#include "nss.h"
#include "sfcbox.h"
#include "superdisc.h"
#include "rp2040cart.h"
#include "upd7725.h"
#include "hg51b.h"
#include "sgb/sgb.h"

// Emulation -> Game Boy Model radio items, named in snes9x.ui. NULL for the
// retired values, which have no item any more (normalized away first).
static const char *bios_policy_item_name(int policy)
{
    static const char *names[S9X_NUM_GBBOOT_POLICIES] = {
        "bios_policy0_item", "bios_policy1_item", "bios_policy2_item", NULL,
        "bios_policy4_item", NULL, NULL, "bios_policy7_item",
        NULL, "bios_policy9_item"
    };
    return names[S9xNormalizeGBBootPolicy(policy)];
}

// S-PPU / GB-PPU layer switches toggle in place (defined with the GB-PPU menu).
static void keep_menu_open_on_toggle(Gtk::CheckMenuItem *item);
static void keep_menu_open_on_enter(Gtk::Menu *menu);

static Glib::RefPtr<Gtk::FileFilter> get_save_states_file_filter()
{
    const auto extensions = { "*.sst", "*.000", "*.001", "*.002", "*.003", "*.004",
                              "*.005", "*.006", "*.007", "*.008", "*.009" };
    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("Save States"));
    for (auto &ext : extensions)
        filter->add_pattern(ext);

    return filter;
}

static Glib::RefPtr<Gtk::FileFilter> get_all_files_filter()
{
    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("All Files"));
    filter->add_pattern("*.*");
    filter->add_pattern("*");
    return filter;
}

Snes9xWindow::Snes9xWindow(Snes9xConfig *config)
    : GtkBuilderWindow("main_window")
{
    user_pause = 0;
    sys_pause = 0;
    last_width = -1;
    last_height = -1;
    this->config = config;
    recent_menu = nullptr;
    fullscreen_state = 0;
    maximized_state = 0;
    focused = true;
    paused_from_focus_loss = false;
    cr = nullptr;
    cairo_owned = false;
    mouse_grabbed = false;

    apply_window_icon();

    drawing_area = get_object<Gtk::DrawingArea>("drawingarea").get();
    window->show();
    drawing_area->show();

    enable_widget("shader_parameters_item", false);

    connect_signals();

    if (config->window_width < 100 || config->window_height < 100)
    {
        config->window_width = 256;
        config->window_height = 224;
    }

    window->get_window()->set_cursor();

    resize(config->window_width, config->window_height);

    // After the saved size, so the lock pins that rather than the default one.
    apply_always_on_top();
    apply_resize_lock();
}

// File->Choose Icon: the four bundled logos, 1-4 like win32's Window:Icon.
static const char *launcher_icon_name = "snes9x"; // Icon= of super-snes9x-gtk.desktop

static int clamp_logo_index(int n)
{
    return (n < 1 || n > 4) ? 1 : n;
}

static Glib::RefPtr<Gdk::Pixbuf> logo_pixbuf(const LogoImage &img)
{
    auto loader = Gdk::PixbufLoader::create();
    loader->write(img.data, *img.length);
    loader->close();
    return loader->get_pixbuf();
}

void Snes9xWindow::apply_window_icon()
{
    int index = clamp_logo_index(config->window_icon);
    if (index == 1)
    {
        // Stock look: an icon theme that ships its own snes9x icon still wins
        // here, as it always has.
        Gtk::Window::set_default_icon_list({});
        if (Gtk::IconTheme::get_default()->has_icon("snes9x"))
        {
            Gtk::Window::set_default_icon_name("snes9x");
        }
        else
        {
            extern int mini_icon_size;
            extern unsigned char mini_icon[];
            auto loader = Gdk::PixbufLoader::create();
            loader->write(mini_icon, mini_icon_size);
            loader->close();
            if (auto pixbuf = loader->get_pixbuf())
                Gtk::Window::set_default_icon(pixbuf);
        }
        return;
    }

    std::vector<Glib::RefPtr<Gdk::Pixbuf>> icons;
    for (const auto &img : logo_images[index - 1])
        if (auto pixbuf = logo_pixbuf(img))
            icons.push_back(pixbuf);
    Gtk::Window::set_default_icon_list(icons);
}

void Snes9xWindow::choose_window_icon(int index)
{
    index = clamp_logo_index(index);
    if (index == clamp_logo_index(config->window_icon))
        return;
    config->window_icon = index;
    apply_window_icon();
    config->save_config_file();
    if (config->write_icon_to_launcher)
        sync_launcher_icon();
}

void Snes9xWindow::set_write_icon_to_launcher(bool enabled)
{
    config->write_icon_to_launcher = enabled;
    config->save_config_file();
    sync_launcher_icon();
}

// The Linux stand-in for win32 rewriting the .exe icon: put the chosen logo
// into the user's icon theme (or take it out again when the option is off) so
// the launcher, dock and task bar follow the window.
void Snes9xWindow::sync_launcher_icon()
{
    // What the shipped super-snes9x-gtk.desktop says, for the entry written
    // when the program is not installed.
    static const XdgAppIcon::DesktopEntry entry = {
        "super-snes9x-gtk", "Super Snes9x", "A Super Nintendo emulator", "Game;Emulator;",
        "application/vnd.nintendo.snes.rom;application/x-snes-rom;application/x-gameboy-rom;"
        "application/x-gameboy-color-rom;"
    };
    std::string error;
    bool ok;
    if (!config->write_icon_to_launcher)
    {
        ok = XdgAppIcon::Restore(launcher_icon_name, entry, error);
    }
    else
    {
        int index = clamp_logo_index(config->window_icon);
        std::vector<XdgAppIcon::Image> images;
        for (const auto &img : logo_images[index - 1])
            images.push_back({ img.size, std::vector<uint8_t>(img.data, img.data + *img.length) });
        ok = XdgAppIcon::Install(launcher_icon_name, images, entry, error);
    }
    if (!ok)
    {
        Gtk::MessageDialog msg(*window.get(), _("Couldn't update the launcher icon."), false,
                               Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK, true);
        msg.set_secondary_text(error);
        msg.run();
    }
}

void Snes9xWindow::update_icon_menu()
{
    refreshing_icon_menu = true;
    std::string name = "window_icon_" + std::to_string(clamp_logo_index(config->window_icon)) + "_item";
    get_object<Gtk::RadioMenuItem>(name.c_str())->set_active(true);
    get_object<Gtk::CheckMenuItem>("write_icon_to_launcher_item")->set_active(config->write_icon_to_launcher);
    refreshing_icon_menu = false;
}

// Devices that leave Joypad #1 in port 1 and take port 2: their menu items
// toggle, and Use SNES Joypad(s) stays checked with them.
static const char *Port2DeviceName(int option)
{
    switch (option)
    {
    case CONTROLLER_MOUSE_SWAPPED:   return "SNES Mouse";
    case CONTROLLER_SUPERSCOPE:      return "Super Scope";
    case CONTROLLER_MULTITAP5:       return "Super Multitap";
    case CONTROLLER_JUSTIFIER:       return "Konami Justifier";
    case CONTROLLER_DUAL_JUSTIFIERS: return "Dual Justifiers";
    case CONTROLLER_MACSRIFLE:       return "M.A.C.S. Rifle";
    case CONTROLLER_PACHINKO:        return "Sunsoft Pachinko";
    }
    return nullptr;
}

static bool Port2Device(int option)
{
    return Port2DeviceName(option) != nullptr;
}

// An Input menu pick, with an OSD for what came into or left port 2.
static void SelectInputDevice(Snes9xConfig *config, int option)
{
    const int previous = config->controller_option;
    S9xSetControllerOption(option);
    if (option == previous)
        return;
    if (Port2Device(option))
        S9xSetInfoString((std::string(Port2DeviceName(option)) + " connected to Port 2").c_str());
    else if (Port2Device(previous))
        S9xSetInfoString((std::string(Port2DeviceName(previous)) + " disconnected from Port 2").c_str());
}

void Snes9xWindow::connect_signals()
{
    drawing_area->signal_draw().connect(sigc::mem_fun(*this, &Snes9xWindow::draw));
    window->signal_delete_event().connect([](GdkEventAny *event) -> bool {
        if (!S9xLuaWindowConfirmClose())
            return true;
        S9xExit();
        return false;
    });
    get_object<Gtk::MenuItem>("exit_item")->signal_activate().connect([] {
        if (S9xLuaWindowConfirmClose())
            S9xExit();
    });

    window->signal_window_state_event().connect([&](GdkEventWindowState *state) -> bool {
        fullscreen_state = state->new_window_state & GDK_WINDOW_STATE_FULLSCREEN;
        maximized_state = state->new_window_state & GDK_WINDOW_STATE_MAXIMIZED;
        return false;
    });

    window->signal_focus_in_event().connect([&](GdkEventFocus *event) -> bool {
        focus_notify(true);
        return false;
    });

    window->signal_focus_out_event().connect([&](GdkEventFocus *event) -> bool {
        focus_notify(false);
        return false;
    });

    last_key_pressed_keyval = 0;
    last_key_pressed_type = GDK_NOTHING;
    window->signal_key_press_event().connect(sigc::mem_fun(*this, &Snes9xWindow::event_key), false);
    window->signal_key_release_event().connect(sigc::mem_fun(*this, &Snes9xWindow::event_key), false);

    drawing_area->signal_button_press_event().connect(sigc::mem_fun(*this, &Snes9xWindow::button_press));
    drawing_area->signal_button_release_event().connect(sigc::mem_fun(*this, &Snes9xWindow::button_release));
    drawing_area->signal_motion_notify_event().connect(sigc::mem_fun(*this, &Snes9xWindow::motion_notify));
    // Video -> 3D zooms and spreads its stack with the wheel.
    drawing_area->add_events(Gdk::SCROLL_MASK | Gdk::LEAVE_NOTIFY_MASK);
    drawing_area->signal_scroll_event().connect([](GdkEventScroll *event) { return S9x3DViewScroll(event); });
    drawing_area->signal_leave_notify_event().connect([](GdkEventCrossing *event) { return S9x3DViewLeave(event); });

    get_object<Gtk::MenuItem>("continue_item")->signal_activate().connect([&] {
        unpause_from_user();
    });

    get_object<Gtk::MenuItem>("pause_item")->signal_activate().connect([&] {
        pause_from_user();
    });

    get_object<Gtk::MenuItem>("fullscreen_item")->signal_activate().connect([&] {
        toggle_fullscreen_mode();
    });

    get_object<Gtk::MenuItem>("bios_manager_item")->signal_activate().connect([&] {
        open_bios_manager();
    });

    get_object<Gtk::MenuItem>("open_rom_item")->signal_activate().connect([&] {
        open_rom_dialog();
    });

    // As on win32's Emulation->Reset: a movie being recorded gets the reset
    // as an input event, and a movie being played back ends.
    auto movie_reset_hook = [] {
        S9xMovieUpdateOnReset();
        if (S9xMoviePlaying())
            S9xMovieStop(true);
    };

    get_object<Gtk::MenuItem>("reset_item")->signal_activate().connect([&, movie_reset_hook] {
        movie_reset_hook();
        S9xSoftReset();
#ifdef RETROACHIEVEMENTS_SUPPORT
        RA_OnReset();
#endif
        S9xLuaNotifyReset(false);
    });

    get_object<Gtk::MenuItem>("hard_reset_item")->signal_activate().connect([&, movie_reset_hook] {
        movie_reset_hook();
        // A BIOS assigned since the cart loaded is only read by a load, and a
        // power cycle is when it should take over. Reload or reset, never both:
        // a failed reload has already unloaded the cart.
        if (S9xBiosChangedSinceLoad())
            reload_loaded_game();
        else
        {
            S9xReset();
            // Only a power-cycle the user asked for: S9xReset also runs inside
            // every non-fast state load, soft reset included.
            S9xAnnounceGBBios();
        }
#ifdef RETROACHIEVEMENTS_SUPPORT
        RA_OnReset();
#endif
        S9xLuaNotifyReset(true);
    });

    // Which console GB content runs on. Its BIOS is used when one is assigned
    // and skipped when not, so there is nothing else to pick here. GTK persists
    // straight out of Settings, so there's no config field to mirror.
    for (int n = 0; n < S9xGBBootPolicyMenuCount; n++)
    {
        const int i = S9xGBBootPolicyMenuOrder[n];
        auto item = get_object<Gtk::RadioMenuItem>(bios_policy_item_name(i));
        item->signal_toggled().connect([this, i, item] {
            if (refreshing_bios_menu || !item->get_active())
                return;
            set_gb_boot_policy(i);
        });
    }

    // Checked while the printer's window is open; the toggle also comes from syncing the check.
    auto gb_printer_item = get_object<Gtk::CheckMenuItem>("gb_printer_item");
    gb_printer_item->signal_toggled().connect([gb_printer_item] {
        if (gb_printer_item->get_active() != S9xGBPrinterWindowOpen())
            S9xToggleGBPrinterWindow();
        // Kept closed: the reader stays in the port.
        if (gb_printer_item->get_active() != S9xGBPrinterWindowOpen())
            gb_printer_item->set_active(S9xGBPrinterWindowOpen());
    });

    // Emulation -> Real Time Clock: where an MBC3/HuC3/TAMA5 cart's clock is saved. The clock
    // moves to its new place with the next battery save.
    auto rtc_toggle = [this](const char *name, bool separate) {
        auto item = get_object<Gtk::RadioMenuItem>(name);
        item->signal_toggled().connect([this, item, separate] {
            if (refreshing_rtc_menu || !item->get_active())
                return;
            Settings.GBRTCSeparate = separate;
            S9xSetInfoString(separate ? _("RTC: saved separately (.rtc)")
                                      : _("RTC: saved in the battery save (.sav)"));
        });
    };
    rtc_toggle("rtc_sav_item", false);
    rtc_toggle("rtc_file_item", true);

    get_object<Gtk::MenuItem>("rtc_settings_item")->signal_activate().connect([&] {
        open_rtc_settings();
    });

    for (int i = 0; i <= 4; i++)
    {
        std::string name = "run_ahead_" + std::to_string(i) + "_item";
        get_object<Gtk::RadioMenuItem>(name.c_str())->signal_toggled().connect([&, name, i] {
            if (refreshing_runahead_menu)
                return;
            if (get_object<Gtk::RadioMenuItem>(name.c_str())->get_active())
                Settings.RunAhead = i;
        });
    }
    // The preferences dialog can also change Settings.RunAhead, so sync the
    // radio state whenever the menu opens.
    get_object<Gtk::Menu>("emulation_menu_item_menu")->signal_show().connect([&] {
        int clamped = Settings.RunAhead < 0 ? 0 : (Settings.RunAhead > 4 ? 4 : Settings.RunAhead);
        std::string name = "run_ahead_" + std::to_string(clamped) + "_item";
        refreshing_runahead_menu = true;
        get_object<Gtk::RadioMenuItem>(name.c_str())->set_active(true);
        refreshing_runahead_menu = false;
    });

    // win32's File->Choose Icon. The logo is drawn next to each label like
    // win32's menu bitmaps; the check mark comes from the radio item itself.
    for (int i = 1; i <= NUM_LOGOS; i++)
    {
        std::string name = "window_icon_" + std::to_string(i) + "_item";
        auto item = get_object<Gtk::RadioMenuItem>(name.c_str());
        if (auto label = dynamic_cast<Gtk::Label *>(item->get_child()))
        {
            Glib::ustring text = label->get_label();
            item->remove();
            auto box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
            auto image = Gtk::manage(new Gtk::Image(logo_pixbuf(logo_images[i - 1][0])));
            auto new_label = Gtk::manage(new Gtk::Label(text, true));
            new_label->set_xalign(0.0);
            new_label->set_mnemonic_widget(*item.get());
            box->pack_start(*image, false, false);
            box->pack_start(*new_label, true, true);
            item->add(*box);
            box->show_all();
        }
        item->signal_toggled().connect([this, item, i] {
            if (refreshing_icon_menu || !item->get_active())
                return;
            choose_window_icon(i);
        });
    }
    auto launcher_item = get_object<Gtk::CheckMenuItem>("write_icon_to_launcher_item");
    launcher_item->signal_toggled().connect([this, launcher_item] {
        if (refreshing_icon_menu)
            return;
        set_write_icon_to_launcher(launcher_item->get_active());
    });
    get_object<Gtk::Menu>("choose_icon_menu")->signal_show().connect([this] {
        update_icon_menu();
    });
    update_icon_menu();

    // File->Language, after Choose Icon as on win32 and Qt; it applies at the next start.
    const auto languages = S9xAvailableLanguages();
    auto icon_item = get_object<Gtk::MenuItem>("choose_icon_item");
    auto file_menu = dynamic_cast<Gtk::Menu *>(icon_item->get_parent());
    if (languages.size() > 1 && file_menu)
    {
        const std::string running = S9xCurrentLanguage().empty() ? "en" : S9xCurrentLanguage();
        auto language_item = Gtk::manage(new Gtk::MenuItem(_("_Language"), true));
        auto language_menu = Gtk::manage(new Gtk::Menu);
        language_item->set_submenu(*language_menu);
        Gtk::RadioMenuItem::Group group;
        for (const auto &lang : languages)
        {
            auto item = Gtk::manage(new Gtk::RadioMenuItem(group, lang.second));
            item->set_active(lang.first == running);
            const std::string code = lang.first;
            item->signal_toggled().connect([this, item, code, running] {
                if (!item->get_active() || code == config->language)
                    return;
                config->language = code;
                config->save_config_file();
                if (code == running)
                    return;
                Gtk::MessageDialog msg(*window.get(), _("The language change will take effect after you restart SuperSnes9x."),
                                       false, Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK, true);
                msg.set_title(_("Language"));
                msg.run();
            });
            language_menu->append(*item);
        }
        const auto children = file_menu->get_children();
        const int at = (int) (std::find(children.begin(), children.end(), icon_item.get()) - children.begin());
        file_menu->insert(*language_item, at + 1);
        language_item->show_all();
    }

    // Quit, Fullscreen and Preferences are GTK stock items, whose text comes
    // from the system's GTK translations, often not installed. The catalog's
    // text when it has one; the stock icon stays.
    static const std::pair<const char *, const char *> stock_items[] = {
        { "exit_item", N_("_Quit") },
        { "fullscreen_item", N_("_Fullscreen") },
        { "preferences_item", N_("_Preferences") },
    };
    for (const auto &[name, english] : stock_items)
    {
        const char *text = _(english);
        if (text == english)   // not in the catalog: GTK's own
            continue;
        auto item = get_object<Gtk::MenuItem>(name);
        item->set_property("use-stock", false);
        item->set_label(text);
    }

    get_object<Gtk::MenuItem>("shader_parameters_item")->signal_activate().connect([&] {
        gtk_shader_parameters_dialog(get_window());
    });

    // win32's Input menu device list: what is plugged into the two
    // controller ports. Joypads, Mouse and Multitaps are radio items drawn as
    // checks, as on win32; the port-2 devices are check items that toggle.
    const std::pair<const char *, int> device_items[] = {
        { "input_joypad_item", CONTROLLER_JOYPADS },
        { "input_mouse_item", CONTROLLER_MOUSE },
        { "input_superscope_enable_item", CONTROLLER_SUPERSCOPE },
        { "input_multitap5_item", CONTROLLER_MULTITAP5 },
        { "input_justifier_item", CONTROLLER_JUSTIFIER },
        { "input_mouse_swapped_item", CONTROLLER_MOUSE_SWAPPED },
        { "input_multitap8_item", CONTROLLER_MULTITAP8 },
        { "input_dual_justifiers_item", CONTROLLER_DUAL_JUSTIFIERS },
        { "input_macsrifle_item", CONTROLLER_MACSRIFLE },
        { "input_pachinko_item", CONTROLLER_PACHINKO },
    };
    for (auto &[name, option] : device_items)
    {
        auto item = get_object<Gtk::CheckMenuItem>(name);
        item->signal_toggled().connect([this, item, option] {
            // A radio item losing its check to another does nothing
            if (refreshing_controller_menu || (!item->get_active() && !Port2Device(option)))
                return;
            if (S9xMovieActive())
            {
                Gtk::MessageDialog msg(*window.get(), _("That setting is locked while a movie is active."), false,
                                       Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK, true);
                msg.run();
            }
            else
            {
                SelectInputDevice(config, item->get_active() ? option : CONTROLLER_JOYPADS);
            }
            update_controller_option_menu();
        });
    }

    // Joypad(s) stays checked with a port-2 device, so clicking it doesn't toggle:
    // take the device out here, back to joypads in both ports.
    auto joypad_item = get_object<Gtk::RadioMenuItem>("input_joypad_item");
    joypad_item->signal_activate().connect([this] {
        if (refreshing_controller_menu || !Port2Device(config->controller_option))
            return;
        if (S9xMovieActive())
        {
            Gtk::MessageDialog msg(*window.get(), _("That setting is locked while a movie is active."), false,
                                   Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK, true);
            msg.run();
        }
        else
        {
            SelectInputDevice(config, CONTROLLER_JOYPADS);
        }
        update_controller_option_menu();
    });

    auto crosshair_item = get_object<Gtk::CheckMenuItem>("input_superscope_crosshair_item");
    crosshair_item->signal_toggled().connect([this, crosshair_item] {
        if (refreshing_controller_menu)
            return;
        config->superscope_crosshair_visible = crosshair_item->get_active();
        S9xApplySuperScopeCrosshair();
    });

    get_object<Gtk::Menu>("input_menu_item_menu")->signal_show().connect([this] {
        update_controller_option_menu();
    });

    build_state_menus();

    get_object<Gtk::MenuItem>("from_file1")->signal_activate().connect([&] {
        load_state_dialog();
    });

    get_object<Gtk::MenuItem>("to_file1")->signal_activate().connect([&] {
        save_state_dialog();
    });

    get_object<Gtk::MenuItem>("save_state_preview_item")->signal_activate().connect([&] {
        state_preview_dialog(true);
    });

    get_object<Gtk::MenuItem>("load_state_preview_item")->signal_activate().connect([&] {
        state_preview_dialog(false);
    });

    get_object<Gtk::MenuItem>("load_state_undo")->signal_activate().connect([&] {
        S9xUnfreezeGame(S9xGetFilename(".undo", SNAPSHOT_DIR).c_str());
    });

    get_object<Gtk::MenuItem>("save_spc_item")->signal_activate().connect([&] {
        save_spc_dialog();
    });

    get_object<Gtk::MenuItem>("save_screenshot_item")->signal_activate().connect([&] {
        save_screenshot();
    });

    get_object<Gtk::MenuItem>("save_sram_item")->signal_activate().connect([&] {
        save_sram();
    });

    get_object<Gtk::MenuItem>("save_mempack_item")->signal_activate().connect([&] {
        save_memory_pack();
    });

    get_object<Gtk::MenuItem>("open_movie_item")->signal_activate().connect([&] {
        play_movie_dialog();
    });

    get_object<Gtk::MenuItem>("stop_recording_item")->signal_activate().connect([&] {
        stop_movie();
    });

    get_object<Gtk::MenuItem>("jump_to_frame_item")->signal_activate().connect([&] {
        movie_seek_dialog();
    });

    get_object<Gtk::MenuItem>("record_movie_item")->signal_activate().connect([&] {
        record_movie_dialog();
    });

    get_object<Gtk::MenuItem>("avi_recording_item")->signal_activate().connect([&] {
        toggle_avi_recording();
    });

    get_object<Gtk::Menu>("file_menu_item_menu")->signal_show().connect([this] {
        update_movie_menu();
    });

    get_object<Gtk::MenuItem>("preferences_item")->signal_activate().connect([&] {
        snes9x_preferences_open(this);
    });

    // win32's Input->Input Configuration... and Customize Hotkeys...: the
    // Joypads and Shortcuts tabs of the preferences dialog.
    get_object<Gtk::MenuItem>("input_configuration_item")->signal_activate().connect([&] {
        snes9x_preferences_open(this, 4);
    });

    get_object<Gtk::MenuItem>("customize_hotkeys_item")->signal_activate().connect([&] {
        snes9x_preferences_open(this, 5);
    });

    get_object<Gtk::MenuItem>("open_netplay_item")->signal_activate().connect([&] {
        S9xNetplayDialogOpen();
    });

    get_object<Gtk::MenuItem>("rom_info_item")->signal_activate().connect([&] {
        show_rom_info();
    });

    get_object<Gtk::MenuItem>("about_item")->signal_activate().connect([&] {
        show_about_dialog();
    });

    get_object<Gtk::MenuItem>("sync_clients_item")->signal_activate().connect([&] {
        S9xNetplaySyncClients();
    });

    get_object<Gtk::MenuItem>("hide_ui")->signal_activate().connect([&] {
        toggle_ui();
    });

    for (int i = 1; i <= 10; i++)
    {
        std::string name = "exact_pixels_" + std::to_string(i) + "x_item";
        get_object<Gtk::MenuItem>(name.c_str())->signal_activate().connect([i, this] {
            // The menu-open sync ticks these too; only a click resizes.
            if (!syncing_menu)
                resize_to_multiple(i);
        });
    }

    // win32's Video->Always on Top and Lock Screen Resize.
    auto always_on_top_item = get_object<Gtk::CheckMenuItem>("always_on_top_item");
    always_on_top_item->signal_toggled().connect([this, always_on_top_item] {
        if (syncing_menu)
            return;
        config->always_on_top = always_on_top_item->get_active();
        apply_always_on_top();
    });

    auto lock_resize_item = get_object<Gtk::CheckMenuItem>("lock_screen_resize_item");
    lock_resize_item->signal_toggled().connect([this, lock_resize_item] {
        if (syncing_menu)
            return;
        config->lock_screen_resize = lock_resize_item->get_active();
        apply_resize_lock();
    });

    // win32's Video->Show Input; the hotkey shows as its accelerator.
    auto show_input_item = get_object<Gtk::CheckMenuItem>("show_input_item");
    show_input_item->signal_toggled().connect([this] {
        if (!syncing_menu)
            toggle_input_display();
    });

    // win32's Video->3D Display: the switches flip in place, the menu staying open; the rest
    // greyed while it is off.
    static const struct { const char *item; int which; } switches_3d[] = {
        { "view_3d_shadows_item", S9X_3D_SHADOWS }, { "view_3d_lights_item", S9X_3D_GAME_LIGHTS },
        { "view_3d_occlusion_item", S9X_3D_OCCLUSION }, { "view_3d_diorama_item", S9X_3D_DIORAMA },
        { "view_3d_tilt_item", S9X_3D_TILT_SHIFT }, { "view_3d_haze_item", S9X_3D_HAZE },
        { "view_3d_turntable_item", S9X_3D_TURNTABLE }, { "view_3d_lean_mouse_item", S9X_3D_LEAN_MOUSE },
        { "view_3d_sway_item", S9X_3D_SWAY }, { "view_3d_lean_scroll_item", S9X_3D_LEAN_SCROLL },
        { "view_3d_lean_tilt_item", S9X_3D_LEAN_TILT }, { "view_3d_mode7_item", S9X_3D_MODE7_FLOOR },
        { "view_3d_painter_item", S9X_3D_PAINTER }, { "view_3d_round_item", S9X_3D_ROUND_EDGES } };
    static const char *const shape_items_3d[layer3d::kShapeCount] = {
        "view_3d_shape_slabs_item", "view_3d_shape_clay_item", "view_3d_shape_voxels_item" };
    static const char *const stereo_items_3d[layer3d::kStereoCount] = {
        "view_3d_stereo_off_item", "view_3d_stereo_anaglyph_item", "view_3d_stereo_sbs_item", "view_3d_stereo_crosseye_item" };
    // The 3D items as the options stand; the caller holds syncing_menu.
    auto update_3d_menu = [this] {
        const bool on = S9x3DViewOn(), game = on && config->rom_loaded;
        get_object<Gtk::CheckMenuItem>("view_3d_enable_item")->set_active(on);
        get_object<Gtk::CheckMenuItem>("view_3d_depth_item")->set_active(S9x3DViewDepth());
        get_object<Gtk::CheckMenuItem>("view_3d_smooth_item")->set_active(S9x3DViewSmooth());
        get_object<Gtk::CheckMenuItem>("view_3d_aa_item")->set_active(S9x3DViewAntiAlias());
        get_object<Gtk::CheckMenuItem>("view_3d_osd_item")->set_active(S9x3DViewFrames());
        for (const char *name : { "view_3d_reset_item", "view_3d_depth_item", "view_3d_smooth_item", "view_3d_aa_item",
                                  "view_3d_osd_item", "view_3d_shape_item", "view_3d_stereo_item", "view_3d_motion_item" })
            get_object<Gtk::MenuItem>(name)->set_sensitive(on);
        for (const auto &s : switches_3d)
        {
            auto item = get_object<Gtk::CheckMenuItem>(s.item);
            item->set_active(S9x3DViewSwitch(s.which));
            item->set_sensitive(on);
        }
        get_object<Gtk::CheckMenuItem>(shape_items_3d[std::clamp(S9x3DViewShape(), 0, layer3d::kShapeCount - 1)])->set_active(true);
        get_object<Gtk::CheckMenuItem>(stereo_items_3d[std::clamp(S9x3DViewStereo(), 0, layer3d::kStereoCount - 1)])->set_active(true);
        for (const char *name : { "view_3d_clear_paint_item", "view_3d_turntable_gif_item", "view_3d_export_model_item" })
            get_object<Gtk::MenuItem>(name)->set_sensitive(game);
    };
    auto view_3d_enable = get_object<Gtk::CheckMenuItem>("view_3d_enable_item");
    view_3d_enable->signal_toggled().connect([this, view_3d_enable, update_3d_menu] {
        if (syncing_menu)
            return;
        S9xSet3DView(view_3d_enable->get_active());
        syncing_menu = true;
        update_3d_menu();   // the capture may not have started
        syncing_menu = false;
    });
    keep_menu_open_on_toggle(view_3d_enable.get());
    for (const auto &s : switches_3d)
    {
        auto item = get_object<Gtk::CheckMenuItem>(s.item);
        const int which = s.which;
        item->signal_toggled().connect([this, item, which] {
            if (!syncing_menu)
                S9xSet3DViewSwitch(which, item->get_active());
        });
        keep_menu_open_on_toggle(item.get());
    }
    for (int i = 0; i < layer3d::kShapeCount; i++)
    {
        auto item = get_object<Gtk::RadioMenuItem>(shape_items_3d[i]);
        item->signal_toggled().connect([this, item, i] {
            if (!syncing_menu && item->get_active())
                S9xSet3DViewShape(i);
        });
    }
    for (int i = 0; i < layer3d::kStereoCount; i++)
    {
        auto item = get_object<Gtk::RadioMenuItem>(stereo_items_3d[i]);
        item->signal_toggled().connect([this, item, i] {
            if (!syncing_menu && item->get_active())
                S9xSet3DViewStereo(i);
        });
    }
    keep_menu_open_on_enter(get_object<Gtk::Menu>("view_3d_motion_menu").get());
    get_object<Gtk::MenuItem>("view_3d_clear_paint_item")->signal_activate().connect([] { S9xClear3DPaint(); });
    get_object<Gtk::MenuItem>("view_3d_turntable_gif_item")->signal_activate().connect([] { S9xSave3DTurntable(); });
    get_object<Gtk::MenuItem>("view_3d_export_model_item")->signal_activate().connect([] { S9xExport3DModel(); });
    auto view_3d_depth = get_object<Gtk::CheckMenuItem>("view_3d_depth_item");
    view_3d_depth->signal_toggled().connect([this, view_3d_depth] {
        if (!syncing_menu)
            S9xSet3DViewDepth(view_3d_depth->get_active());
    });
    keep_menu_open_on_toggle(view_3d_depth.get());
    auto view_3d_smooth = get_object<Gtk::CheckMenuItem>("view_3d_smooth_item");
    view_3d_smooth->signal_toggled().connect([this, view_3d_smooth] {
        if (!syncing_menu)
            S9xSet3DViewSmooth(view_3d_smooth->get_active());
    });
    keep_menu_open_on_toggle(view_3d_smooth.get());
    auto view_3d_aa = get_object<Gtk::CheckMenuItem>("view_3d_aa_item");
    view_3d_aa->signal_toggled().connect([this, view_3d_aa] {
        if (!syncing_menu)
            S9xSet3DViewAntiAlias(view_3d_aa->get_active());
    });
    keep_menu_open_on_toggle(view_3d_aa.get());
    auto view_3d_osd = get_object<Gtk::CheckMenuItem>("view_3d_osd_item");
    view_3d_osd->signal_toggled().connect([this, view_3d_osd] {
        if (!syncing_menu)
            S9xSet3DViewFrames(view_3d_osd->get_active());
    });
    keep_menu_open_on_toggle(view_3d_osd.get());
    keep_menu_open_on_enter(get_object<Gtk::Menu>("view_3d_menu").get());
    get_object<Gtk::MenuItem>("view_3d_reset_item")->signal_activate().connect([] { S9xReset3DView(); });
    get_object<Gtk::MenuItem>("view_3d_settings_item")->signal_activate().connect([] { S9xOpen3DSettings(); });

    get_object<Gtk::Menu>("view_menu_menu")->signal_show().connect([this, update_3d_menu] {
        syncing_menu = true;
        get_object<Gtk::CheckMenuItem>("always_on_top_item")->set_active(config->always_on_top);
        get_object<Gtk::CheckMenuItem>("lock_screen_resize_item")->set_active(config->lock_screen_resize);
        get_object<Gtk::CheckMenuItem>("show_input_item")->set_active(Settings.DisplayPressedKeys != 0);
        update_3d_menu();

        int current = current_size_multiple();
        for (int i = 1; i <= 10; i++)
        {
            std::string name = "exact_pixels_" + std::to_string(i) + "x_item";
            get_object<Gtk::CheckMenuItem>(name.c_str())->set_active(i == current);
        }
        syncing_menu = false;
    });

    /* win32's Emulation->S-PPU. The layer hotkeys drive the same mask and say
     * nothing about what is currently hidden, so the toggles get a menu that
     * does: four graphics layers, sprites, and the clipping windows switch.
     * No renderer work -- Settings.BG_Forced and DisableGraphicWindows have
     * always been there.
     *
     * They run the core commands the hotkeys carry, so menu and hotkey are one
     * code path and print the same message. The layer mask hides a layer on the
     * main and the sub screen at once, which is what every other emulator that
     * offers this does. Transparency stays out of the menu: the preferences
     * dialog already has a checkbox for it. */
    static const struct { const char *item; const char *command; } graphics_toggles[] = {
        { "layer_1_item",       "ToggleBG0"     },
        { "layer_2_item",       "ToggleBG1"     },
        { "layer_3_item",       "ToggleBG2"     },
        { "layer_4_item",       "ToggleBG3"     },
        { "sprites_layer_item", "ToggleSprites" },
        { "clip_windows_item",  "ClipWindows"   },
    };
    for (auto &toggle : graphics_toggles)
    {
        const char *command = toggle.command;
        auto item = get_object<Gtk::CheckMenuItem>(toggle.item);
        item->signal_toggled().connect([this, command] {
            if (syncing_menu)
                return;
            S9xApplyCommand(S9xGetCommandT(command), 1, 0);
            redraw_if_paused();
        });
        keep_menu_open_on_toggle(item.get());
    }
    keep_menu_open_on_enter(get_object<Gtk::Menu>("sppu_menu").get());
    get_object<Gtk::Menu>("sppu_menu")->prepend(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    get_object<Gtk::Menu>("sppu_menu")->prepend(*create_backdrop_menu(0));
    get_object<Gtk::Menu>("sppu_menu")->show_all();

    get_object<Gtk::Menu>("emulation_menu_item_menu")->signal_show().connect([this] {
        // Checkmarks are derived rather than stamped when clicked, so the menu
        // reads the state the hotkeys leave behind, and follows the core
        // clearing the mask on every ROM load.
        syncing_menu = true;
        for (int i = 0; i < 5; i++)
            get_object<Gtk::CheckMenuItem>(graphics_toggles[i].item)
                ->set_active(!(Settings.BG_Forced & (1 << i)));
        get_object<Gtk::CheckMenuItem>("clip_windows_item")
            ->set_active(!Settings.DisableGraphicWindows);
        syncing_menu = false;

        const bool printer_open = S9xGBPrinterWindowOpen();
        show_widget("gb_printer_item", printer_open || Settings.GBRomPath[0] != '\0');
        enable_widget("gb_printer_item", printer_open || S9xSGBBarcodeBoyHasPort());
        get_object<Gtk::CheckMenuItem>("gb_printer_item")->set_active(printer_open);

        // Nothing here reaches a Game Boy picture: the S-PPU is not drawing it.
        const bool sppu = config->rom_loaded && !S9xContentIsGameBoy();
        // SGB BIOS mode runs both PPUs, so an SGB game gets both menus.
        const bool gbppu = config->rom_loaded &&
                           (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive);
        show_widget("sppu_separator", sppu || gbppu);
        show_widget("sppu_item", sppu);
        gbppu_item->set_visible(gbppu);
        syncing_menu = true;
        for (int layer = 0; layer < 3; layer++)
            gb_layer_items[layer]->set_active(S9xSGBGetLayerEnabled(layer));
        syncing_menu = false;
        sync_backdrop_menus();

        refresh_arcade_menus();
    });

    get_object<Gtk::MenuItem>("open_multicart_item")->signal_activate().connect([&] {
        open_multicart_dialog();
    });

    get_object<Gtk::MenuItem>("voicekun_attach_item")->signal_activate().connect([&] {
        open_voicekun_dialog();
    });

    get_object<Gtk::MenuItem>("voicekun_detach_item")->signal_activate().connect([&] {
        if (S9xVoiceKunAttached())
        {
            S9xVoiceKunDetach();
            S9xSetInfoString(_("Voicer-kun: audio CD ejected"));
        }
        configure_widgets();
    });

    // Barcodes: the loaded game's system picks the reader - the Barcode
    // Battler II on port 2 for a SNES game, Barcode Taisen Bardigun's reader
    // for that game, the Barcode Boy on the link port for any other Game Boy
    // game. Connect needs a game loaded, toggles in place and stays across
    // loads; scanning is only offered to a game that reads its reader.
    auto barcode_port_free = [](S9xBarcodeReader reader) {
        const char *busy = S9xBarcodeReaderPortBusy(reader);
        if (busy)
            S9xSetInfoString(fmt::format("{}: {}", S9xBarcodeReaderName(reader), busy).c_str());
        return !busy;
    };

    get_object<Gtk::Menu>("barcodes_menu")->signal_show().connect([this] { update_barcode_menu(); });

    auto barcodes_connect = get_object<Gtk::CheckMenuItem>("barcodes_connect_item");
    barcodes_connect->signal_toggled().connect([this, barcodes_connect, barcode_port_free] {
        if (syncing_menu)
            return;
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(config->rom_loaded);
        const bool connect = barcodes_connect->get_active();
        if (reader == S9X_BARCODE_NONE || (connect && !barcode_port_free(reader)))
        {
            syncing_menu = true;
            barcodes_connect->set_active(S9xBarcodeReaderConnected());
            syncing_menu = false;
            return;
        }
        if (connect && reader != S9X_BARCODE_BATTLER && S9xGBPrinterWindowOpen())
        {
            // The menu stays open and holds the mouse: it goes before the prompt.
            syncing_menu = true;
            barcodes_connect->set_active(false);
            syncing_menu = false;
            get_object<Gtk::MenuBar>("menubar")->deactivate();
            Glib::signal_timeout().connect_once([this, reader] {
                if (S9xGBPrinterWindowOpen() && !S9xTakeGBLinkPort(_("Game Boy Printer")))
                    return;
                S9xCloseGBPrinterWindow();
                if (S9xBarcodeReaderFor(config->rom_loaded) != reader)
                    return;
                S9xBarcodeReaderConnect(true);
                S9xSetInfoString(fmt::format("{} connected to {}", S9xBarcodeReaderName(reader), S9xBarcodeReaderPort(reader)).c_str());
                S9xBarcodeConnectChanged();
            }, 0);
            return;
        }
        S9xBarcodeReaderConnect(connect);
        S9xSetInfoString(connect ? fmt::format("{} connected to {}", S9xBarcodeReaderName(reader), S9xBarcodeReaderPort(reader)).c_str()
                                 : fmt::format("{} disconnected", S9xBarcodeReaderName(reader)).c_str());
        // The menu stays open: Use Last Barcode Again follows Connect there.
        update_barcode_menu();
        S9xBarcodeConnectChanged();
    });
    // Flipped here instead of by activation, which would close the menu.
    barcodes_connect->signal_button_release_event().connect([barcodes_connect](GdkEventButton *) {
        barcodes_connect->set_active(!barcodes_connect->get_active());
        return true;
    }, false);

    get_object<Gtk::MenuItem>("barcodes_scan_item")->signal_activate().connect([this, barcode_port_free] {
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(config->rom_loaded);
        if (!S9xBarcodeReaderGameReads(reader) || !barcode_port_free(reader))
            return;
        // Modeless: the game runs on while cards are browsed and scanned.
        S9xShowBarcodeDialog(*window.get(), reader);
    });

    get_object<Gtk::MenuItem>("barcodes_rescan_item")->signal_activate().connect([this, barcode_port_free] {
        const S9xBarcodeReader reader = S9xBarcodeReaderFor(config->rom_loaded);
        const std::string code = S9xBarcodeReaderLastCode(reader);
        if (!S9xBarcodeReaderConnected() || !S9xBarcodeReaderGameReads(reader) || !barcode_port_free(reader) ||
            !S9xBarcodeReaderScan(reader, code.c_str()))
            return;
        const S9xBarcodeReaderCard *card = S9xBarcodeReaderCardFind(reader, code.c_str());
        S9xSetInfoString(fmt::format("{}: {} scanned", S9xBarcodeReaderName(reader), card ? card->name : code).c_str());
    });

    create_arcade_menus();
    create_gbppu_menu();
    create_gb_revision_menu();

    // Tools, built from the tool table (gtk_tool_windows.cpp), before Netplay.
    auto menubar = get_object<Gtk::MenuBar>("menubar");
    auto netplay_menu_item = get_object<Gtk::MenuItem>("netplay_menu_item");
    auto menubar_items = menubar->get_children();
    for (size_t i = 0; i < menubar_items.size(); i++)
        if (menubar_items[i] == netplay_menu_item.get())
        {
            menubar->insert(*S9xToolWindowsCreateMenu(), (int)i);
            break;
        }

    get_object<Gtk::MenuItem>("superdisc_insert_item")->signal_activate().connect([&] {
        open_superdisc_dialog();
    });

    get_object<Gtk::MenuItem>("superdisc_eject_item")->signal_activate().connect([&] {
        eject_superdisc();
    });

    // The BIOS monitor: reset, then A+X at the title screen.
    get_object<Gtk::MenuItem>("superdisc_debug_item")->signal_activate().connect([&] {
        if (!Settings.SuperDisc)
            return;
        get_object<Gtk::MenuItem>("reset_item")->activate();
        S9xSuperDiscEnterMonitor();
        S9xSetInfoString(_("Debug menu"));
    });

    // Sound Channels submenu, as on win32's Sound->Channels popup.
    for (int i = 0; i < 8; i++)
    {
        std::string name = "sound_channel_" + std::to_string(i + 1) + "_item";
        auto item = get_object<Gtk::CheckMenuItem>(name.c_str());
        item->signal_toggled().connect([i, item] {
            uint8_t mask = S9xGetSoundChannelMask();
            uint8_t new_mask = item->get_active() ? mask | (1 << i)
                                                  : mask & ~(1 << i);
            // The menu-open sync also flips items; only apply real changes.
            if (new_mask != mask)
                S9xSetSoundChannelMask(new_mask);
        });
    }

    get_object<Gtk::MenuItem>("enable_all_channels_item")->signal_activate().connect([] {
        // All on audibly: also drops any solo engaged in the waveform viewer.
        audiowave::enable_all_channels();
    });

    // win32's Sound->Show Audio Waveform: the track viewer of the audio rings.
    auto waveform_item = get_object<Gtk::CheckMenuItem>("audio_waveform_item");
    waveform_item->signal_toggled().connect([waveform_item] {
        // The menu-open sync also flips the item; only act on real changes.
        if (waveform_item->get_active() != S9xAudioWaveformWindowOpen())
            S9xToggleAudioWaveformWindow();
    });

    get_object<Gtk::MenuItem>("color_correction_item")->signal_activate().connect([this] {
        show_color_correction_dialog();
    });

    // Same setting as the preferences dialog's "Mute sound output" checkbox.
    auto mute_item = get_object<Gtk::CheckMenuItem>("mute_item");
    mute_item->signal_toggled().connect([mute_item] {
        bool active = mute_item->get_active();
        // The menu-open sync also flips the item; only apply real changes.
        if (gui_config->mute_sound != active)
        {
            gui_config->mute_sound = active;
            S9xPortSoundReinit();
        }
    });

    get_object<Gtk::MenuItem>("sound_settings_item")->signal_activate().connect([&] {
        snes9x_preferences_open(this, 1); // the Sound tab
    });

    // win32's Input->Enable Rumble (Shake): pass LRG rumble-cart motor
    // effects to the port-1 gamepad.
    auto rumble_item = get_object<Gtk::CheckMenuItem>("enable_rumble_item");
    rumble_item->set_active(gui_config->enable_rumble);
    rumble_item->signal_toggled().connect([rumble_item] {
        gui_config->enable_rumble = rumble_item->get_active();
    });
    // Input -> Rumble (Shake) -> Swap R/L Motors: for pads wired the other way round.
    auto swap_item = get_object<Gtk::CheckMenuItem>("swap_rumble_motors_item");
    swap_item->set_active(gui_config->swap_rumble_motors);
    swap_item->signal_toggled().connect([swap_item] {
        gui_config->swap_rumble_motors = swap_item->get_active();
    });

    get_object<Gtk::MenuItem>("sound_menu_item")->signal_activate().connect([this] {
        // Checkmarks show the effective state — the user mask composed with
        // any waveform-viewer solo — so soloing V3 leaves only Channel 3 checked.
        uint8_t spc_mask, gb_mask;
        audiowave::effective_masks(&spc_mask, &gb_mask);
        // Channels 1-4 drive both SPC voices 1-4 and the GB APU's CH1-CH4.
        // In BIOS-less GB mode the SPC isn't running, so 5-8 control
        // nothing — grey them there, as on win32.
        bool gb_only = Settings.SuperGameBoy && !Settings.SGB_BIOSModeActive;
        const uint8_t low_bits = gb_only ? gb_mask : spc_mask;
        for (int i = 0; i < 8; i++)
        {
            std::string name = "sound_channel_" + std::to_string(i + 1) + "_item";
            auto item = get_object<Gtk::CheckMenuItem>(name.c_str());
            item->set_active(((i < 4 ? low_bits : spc_mask) & (1 << i)) != 0);
            if (i >= 4)
                item->set_sensitive(!gb_only);
        }
        get_object<Gtk::CheckMenuItem>("mute_item")->set_active(gui_config->mute_sound);
        get_object<Gtk::CheckMenuItem>("audio_waveform_item")->set_active(S9xAudioWaveformWindowOpen());
    });

#ifdef RETROACHIEVEMENTS_SUPPORT
    get_object<Gtk::CheckMenuItem>("ra_enabled_item")->set_active(gui_config->ra_enabled);
    get_object<Gtk::CheckMenuItem>("ra_enabled_item")->signal_toggled().connect([this] {
        bool checked = get_object<Gtk::CheckMenuItem>("ra_enabled_item")->get_active();
        if (checked == gui_config->ra_enabled)
            return;
        gui_config->ra_enabled = checked;
        gui_config->save_config_file();
        RA_SetEnabled(checked);
        if (checked)
        {
            RA_Gtk_RegisterCallbacks();
            RA_Init();
            RA_SetHardcoreEnabled(gui_config->ra_hardcore_mode);
            RA_AttemptLogin(gui_config->ra_username.c_str(), gui_config->ra_api_token.c_str());
            if (gui_config->rom_loaded)
                RA_OnLoadROM();
        }
        else
        {
            RA_Shutdown();
        }
    });

    get_object<Gtk::MenuItem>("ra_login_item")->signal_activate().connect([this] {
        RA_Gtk_RegisterCallbacks();
        RA_Init();
        if (RA_IsLoggedIn())
        {
            RA_Logout();
            get_object<Gtk::MenuItem>("ra_login_item")->set_label(_("_Login..."));
        }
        else
        {
            RA_ShowLoginDialog();
        }
    });

    get_object<Gtk::CheckMenuItem>("ra_hardcore_item")->set_active(gui_config->ra_hardcore_mode);
    get_object<Gtk::CheckMenuItem>("ra_hardcore_item")->signal_toggled().connect([this] {
        bool checked = get_object<Gtk::CheckMenuItem>("ra_hardcore_item")->get_active();
        gui_config->ra_hardcore_mode = checked;
        RA_SetHardcoreEnabled(checked);
    });

    // Informational, as on win32/Qt: shows the exact User-Agent sent to the
    // RetroAchievements server (see gtk_retroachievements.cpp). Built from the
    // same macros as the HTTP header so it can never drift from what is sent.
    // It is always checked and clicking it does not change anything.
    auto ra_ua_item = get_object<Gtk::CheckMenuItem>("ra_user_agent_item");
    ra_ua_item->set_label("User Agent: SuperSnes9x/" VERSION "." RA_MINOR_VERSION);
    ra_ua_item->set_active(true);
    ra_ua_item->signal_toggled().connect([ra_ua_item] {
        if (!ra_ua_item->get_active())
            ra_ua_item->set_active(true);
    });

    get_object<Gtk::MenuItem>("ra_achievement_list_item")->signal_activate().connect([] {
        RA_ShowAchievementList();
    });

    get_object<Gtk::MenuItem>("ra_view_profile_item")->signal_activate().connect([] {
        rc_client_t *client = RA_GetClient();
        const rc_client_user_t *user = client ? rc_client_get_user_info(client) : nullptr;
        if (user && user->username && user->username[0])
        {
            std::string url = std::string("https://retroachievements.org/user/") + user->username;
            g_app_info_launch_default_for_uri(url.c_str(), nullptr, nullptr);
        }
    });

    // Stored credentials imply we auto-login at startup; reflect that in the label.
    if (!gui_config->ra_username.empty() && !gui_config->ra_api_token.empty())
        get_object<Gtk::MenuItem>("ra_login_item")->set_label(_("_Logout"));
#else
    get_object<Gtk::Widget>("retroachievements_menu_item")->hide();
    get_object<Gtk::Widget>("netplay_ra_separator")->hide();
#endif
}

bool Snes9xWindow::button_press(GdkEventButton *event)
{
    if (S9x3DViewButton(event))   // Video -> 3D takes the mouse while on
        return true;

    if (!S9xIsMousePluggedIn() && event->button == 3)
    {
        get_object<Gtk::Menu>("view_menu_menu")->popup_at_pointer(nullptr);
        return false;
    }

    S9xReportButton(BINDING_MOUSE_BUTTON0 + event->button - 1, true);

    return false;
}

bool Snes9xWindow::button_release(GdkEventButton *event)
{
    if (S9x3DViewButton(event))
        return true;

    S9xReportButton(BINDING_MOUSE_BUTTON0 + event->button - 1, false);

    return false;
}

bool Snes9xWindow::motion_notify(GdkEventMotion *event)
{
    if (S9x3DViewMotion(event))
        return true;

    if (!config->rom_loaded || last_width <= 0 || last_height <= 0)
        return false;

    if (mouse_grabbed)
    {
        if (event->x_root == gdk_mouse_x && event->y_root == gdk_mouse_y)
            return false;

        snes_mouse_x += (event->x_root - gdk_mouse_x);
        snes_mouse_y += (event->y_root - gdk_mouse_y);
        center_mouse();

        return false;
    }

    int scale_factor = window->get_scale_factor();

    snes_mouse_x = ((int)(event->x * scale_factor) - mouse_region_x) * 256 /
                   (mouse_region_width <= 0 ? 1 : mouse_region_width);

    snes_mouse_y = ((int)(event->y * scale_factor) - mouse_region_y) * (gui_config->overscan ? SNES_HEIGHT_EXTENDED : SNES_HEIGHT) /
                   (mouse_region_height <= 0 ? 1 : mouse_region_height);

    if (!config->pointer_is_visible)
    {
        if (!S9xIsMousePluggedIn())
            show_mouse_cursor();
    }

    config->pointer_timestamp = g_get_monotonic_time();

    return false;
}

void Snes9xWindow::update_controller_option_menu()
{
    const std::pair<const char *, int> device_items[] = {
        { "input_joypad_item", CONTROLLER_JOYPADS },
        { "input_mouse_item", CONTROLLER_MOUSE },
        { "input_superscope_enable_item", CONTROLLER_SUPERSCOPE },
        { "input_multitap5_item", CONTROLLER_MULTITAP5 },
        { "input_justifier_item", CONTROLLER_JUSTIFIER },
        { "input_mouse_swapped_item", CONTROLLER_MOUSE_SWAPPED },
        { "input_multitap8_item", CONTROLLER_MULTITAP8 },
        { "input_dual_justifiers_item", CONTROLLER_DUAL_JUSTIFIERS },
        { "input_macsrifle_item", CONTROLLER_MACSRIFLE },
        { "input_pachinko_item", CONTROLLER_PACHINKO },
    };

    // As on win32: a ROM's NSRT header greys the devices it doesn't support,
    // and nothing can be swapped once a movie is past its first frame.
    const bool movie_locked = S9xMovieActive() && S9xMovieGetFrameCounter();

    refreshing_controller_menu = true;
    for (auto &[name, option] : device_items)
    {
        // A port-2 device leaves Joypad #1 in port 1, so Joypad(s) stays checked with it
        const bool joypad_too = option == CONTROLLER_JOYPADS && Port2Device(config->controller_option);
        auto item = get_object<Gtk::CheckMenuItem>(name);
        item->set_active(config->controller_option == option || joypad_too);
        item->set_sensitive(S9xControllerOptionValid(option) && !movie_locked);
    }

    auto crosshair_item = get_object<Gtk::CheckMenuItem>("input_superscope_crosshair_item");
    crosshair_item->set_active(config->superscope_crosshair_visible);
    crosshair_item->set_sensitive(config->controller_option == CONTROLLER_SUPERSCOPE);
    refreshing_controller_menu = false;
}

bool Snes9xWindow::event_key(GdkEventKey *event)
{
    Binding b;
    s9xcommand_t cmd;

    // Ignore multiple identical keypresses to discard repeating keys
    if (event->keyval == last_key_pressed_keyval && event->type == last_key_pressed_type)
    {
        return true;
    }

    // Provide escape key to get out of fullscreen
    if (event->keyval == GDK_Escape)
    {
        if (event->type == GDK_KEY_RELEASE)
        {
            if (config->default_esc_behavior == ESC_EXIT_FULLSCREEN)
                leave_fullscreen_mode();
            else if (config->default_esc_behavior == ESC_EXIT_SNES9X)
                S9xExit();
            else
                toggle_ui();
        }

        return true;
    }

    last_key_pressed_keyval = event->keyval;
    last_key_pressed_type = event->type;

    b = Binding(event);

    // If no mapping for modifier version exists, try non-modifier
    cmd = S9xGetMapping(b.hex());
    if (cmd.type == S9xNoMapping)
    {
        b = Binding(event->keyval, false, false, false);
        cmd = S9xGetMapping(b.hex());
    }

    if (cmd.type != S9xNoMapping)
    {
        S9xReportButton(b.hex(), (event->type == GDK_KEY_PRESS));
        return true;
    }

    return false; // Pass the key to GTK
}

extern int gtk_splash_smtpe_size;
extern unsigned char gtk_splash_smtpe[];
extern int gtk_splash_combo_size;
extern unsigned char gtk_splash_combo[];
extern int gtk_splash_pattern_size;
extern unsigned char gtk_splash_pattern[];

void Snes9xWindow::setup_splash()
{
    uint16 *screen_ptr = GFX.Screen;
    if (!screen_ptr)
        return;

    // Load splash image (RGB24) into Snes9x buffer (RGB15)
    last_width = 256;
    last_height = 224;

    if (config->splash_image == SPLASH_IMAGE_PATTERN ||
        config->splash_image == SPLASH_IMAGE_SMTPE   ||
        config->splash_image == SPLASH_IMAGE_COMBO) {
        unsigned char *pattern = nullptr;
        int pattern_size = 0;

        if (config->splash_image == SPLASH_IMAGE_PATTERN) {
            pattern = gtk_splash_pattern;
            pattern_size = gtk_splash_pattern_size;
        } else if (config->splash_image == SPLASH_IMAGE_SMTPE) {
            pattern = gtk_splash_smtpe;
            pattern_size = gtk_splash_smtpe_size;
        } else {
            pattern = gtk_splash_combo;
            pattern_size = gtk_splash_combo_size;
        }

        auto pixbuf_loader = gdk_pixbuf_loader_new_with_type("png", nullptr);
        gdk_pixbuf_loader_write(pixbuf_loader, pattern, pattern_size, nullptr);
        gdk_pixbuf_loader_close(pixbuf_loader, nullptr);
        auto pixbuf = gdk_pixbuf_loader_get_pixbuf(pixbuf_loader);
        const unsigned char *splash_ptr = gdk_pixbuf_get_pixels(pixbuf);
        const int channels = gdk_pixbuf_get_n_channels(pixbuf);

        for (int y = 0; y < 224; y++, screen_ptr += (GFX.Pitch / 2)) {
            for (int x = 0; x < 256; x++) {
                unsigned int red = splash_ptr[0];
                unsigned int green = splash_ptr[1];
                unsigned int blue = splash_ptr[2];

                screen_ptr[x] = ((red & 0xF8) << 8) +
                                ((green & 0xF8) << 3) +
                                ((green & 0x80) >> 2) +
                                ((blue & 0xF8) >> 3);

                splash_ptr += channels;
            }
        }

        g_object_unref(pixbuf_loader);

        return;
    }

    if (config->splash_image == SPLASH_IMAGE_BLUE) {
        for (int y = 0; y < 224; y++, screen_ptr += (GFX.Pitch / 2)) {
            uint16 colora = (uint16)y / 7;
            uint16 colorb = ((uint16)y - 3) / 7;
            if (colorb > 32)
                colorb = 0;

            for (int x = 0; x < 256; x++) {
                screen_ptr[x] = ((x ^ y) & 1) ? colorb : colora;
            }
        }

        return;
    }
}

bool Snes9xWindow::draw(const Cairo::RefPtr<Cairo::Context> &cr)
{
    this->cr = cr->cobj();
    cairo_owned = false;

    if (!(config->fullscreen) && !(maximized_state))
    {
        auto vbox = get_object<Gtk::VBox>("main_window_vbox");
        config->window_width = vbox->get_width();
        config->window_height = vbox->get_height();
    }

    if (last_width < 0)
    {
        setup_splash();
    }

    S9xDisplayRefresh();

    if ((is_paused() || NetPlay.Paused) && (gui_config->splash_image < SPLASH_IMAGE_STARFIELD || gui_config->rom_loaded))
    {
        S9xDeinitUpdate(last_width, last_height);
    }

    this->cr = nullptr;

    return true;
}

void Snes9xWindow::focus_notify(bool state)
{
    focused = state;

    // Focus moving to the audio waveform viewer or the printer is not leaving the emulator,
    // so the focus-loss pause is suspended for as long as the viewer is open.
    if (!state && config->pause_emulation_on_switch && !paused_from_focus_loss &&
        !S9xAudioWaveformWindowOpen() && !S9xGBPrinterWindowOpen() && !S9xLuaWindowOpen())
    {
        sys_pause++;
        propagate_pause_state();
        paused_from_focus_loss = true;
    }

    if (state && paused_from_focus_loss)
    {
        unpause_from_focus_change();
        paused_from_focus_loss = false;
    }
}

void Snes9xWindow::open_voicekun_dialog()
{
    if (S9xVoiceKunAttached())
        return;

    pause_from_focus_change();

    Gtk::FileChooserDialog dialog(*window.get(),
                                  _("Attach Audio CD (.cue or .zip)"),
                                  Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("Audio CD Images"));
    for (const char *ext : { "*.cue", "*.CUE", "*.zip", "*.ZIP" })
        filter->add_pattern(ext);
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    if (!gui_config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        auto filename = dialog.get_filename();
        if (S9xVoiceKunAttach(filename.c_str()))
        {
            auto message = fmt::format("Voicer-kun: {} verified, {} tracks ({})",
                                       S9xVoiceKunDiscLabel(),
                                       S9xVoiceKunTrackCount(),
                                       S9xVoiceKunGameTitle());
            S9xSetInfoString(message.c_str());
        }
        else
        {
            auto message = fmt::format(fmt::runtime(_("This audio CD was not accepted:\n{}")),
                                       S9xVoiceKunLastError());
            Gtk::MessageDialog msg(*window.get(), message, false,
                                   Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
            msg.set_title(_("Voicer-kun"));
            msg.run();
        }
    }

    unpause_from_focus_change();
    configure_widgets();
}

// SFC-Box rotary keyswitch in panel order 1/OFF/ON/2/3/4, mapped to the KROM's
// position index as win32 does (4 = Power OFF, which only the menu offers).
static const uint8 sfcbox_keyswitch_map[6] = { 4, 0, 1, 2, 3, SFCBOX_KEY_POWER_OFF };
static const char *sfcbox_keyswitch_names[6] = { N_("Options"), N_("OFF"), N_("ON"), N_("Check Play"), N_("Self Test"),
                                                 N_("Power OFF") };

// Cartridge titles go into mnemonic labels, where '_' marks the access key.
static std::string mnemonic_escape(const char *s)
{
    std::string out;
    for (const char *p = s ? s : ""; *p; p++)
    {
        out += *p;
        if (*p == '_')
            out += '_';
    }
    return out;
}

/* The layer switches toggle in place, as win32's: a click or Enter flips the
 * check and the menu stays open. Returning true from the item's button
 * release keeps it from reaching the menu, which would activate the item and
 * close; the menu's own Enter handling is skipped the same way. */
static void keep_menu_open_on_toggle(Gtk::CheckMenuItem *item)
{
    item->signal_button_release_event().connect([item](GdkEventButton *event) {
        if (event->button != 1)
            return false;
        item->set_active(!item->get_active());
        return true;
    }, false);
}

static void keep_menu_open_on_enter(Gtk::Menu *menu)
{
    menu->signal_key_press_event().connect([menu](GdkEventKey *event) {
        if (event->keyval != GDK_KEY_Return && event->keyval != GDK_KEY_KP_Enter &&
            event->keyval != GDK_KEY_ISO_Enter && event->keyval != GDK_KEY_space)
            return false;
        GtkWidget *selected = gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(menu->gobj()));
        // Only a check item that stays put: radio picks (the backdrops) close the menu as usual.
        if (!selected || !GTK_IS_CHECK_MENU_ITEM(selected) || GTK_IS_RADIO_MENU_ITEM(selected) ||
            !gtk_widget_is_sensitive(selected))
            return false;
        auto check = GTK_CHECK_MENU_ITEM(selected);
        gtk_check_menu_item_set_active(check, !gtk_check_menu_item_get_active(check));
        return true;
    }, false);
}

void Snes9xWindow::toggle_input_display()
{
    Settings.DisplayPressedKeys = Settings.DisplayPressedKeys ? 0 : 2;
    S9xSetInfoString(Settings.DisplayPressedKeys ? _("Input display enabled.") : _("Input display disabled."));
}

void Snes9xWindow::redraw_if_paused()
{
    if (config->rom_loaded && is_paused())
        S9xRedrawFrameInPlace();
}

/* S-PPU / GB-PPU -> Backdrop: Toggle backdrop's steps, picked directly. The
 * hotkey and both menus share S9xGet/SetBackdropStep; the checks are read
 * back from it each time the Emulation menu opens. */
Gtk::MenuItem *Snes9xWindow::create_backdrop_menu(int group)
{
    const char *labels[5] = { _("_Game's Own"), _("_Magenta"), _("G_reen"), _("_Cyan"), _("C_heckerboard") };
    auto menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group radio_group;
    for (int step = 0; step < 5; step++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(radio_group, labels[step], true));
        item->signal_toggled().connect([this, item, step] {
            if (syncing_menu || !item->get_active())
                return;
            S9xSetBackdropStep(step);
            redraw_if_paused();
        });
        backdrop_items[group][step] = item;
        menu->append(*item);
    }
    auto item = Gtk::manage(new Gtk::MenuItem(_("_Backdrop"), true));
    item->set_submenu(*menu);
    item->show_all();
    return item;
}

void Snes9xWindow::sync_backdrop_menus()
{
    const int step = S9xGetBackdropStep();
    syncing_menu = true;
    for (auto &group : backdrop_items)
        if (group[step])
            group[step]->set_active(true);
    syncing_menu = false;
}

/* Emulation -> Game Boy Model -> Chip Revision, as win32's: the Game Boy Color
 * and Game Boy chip revisions. A and B have no reference data and stay greyed.
 * The revision holds from power-on, so a change reloads the game. */
void Snes9xWindow::create_gb_revision_menu()
{
    auto menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group cgb_group, dmg_group;

    for (const char *label : { _("Game Boy Color: CPU CGB A"), _("Game Boy Color: CPU CGB B") })
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(cgb_group, label, false));
        item->set_sensitive(false);
        menu->append(*item);
    }
    // GBCgbRevision: 0 = E, 1 = C, 2 = D. Menu order C, D, E.
    static const int cgb_order[3] = { 1, 2, 0 };
    const char *cgb_labels[3] = { _("Game Boy Color: CPU CGB _C"), _("Game Boy Color: CPU CGB _D"),
                                  _("Game Boy Color: CPU CGB _E (default)") };
    for (int n = 0; n < 3; n++)
    {
        const int revision = cgb_order[n];
        auto item = Gtk::manage(new Gtk::RadioMenuItem(cgb_group, cgb_labels[n], true));
        item->signal_toggled().connect([this, item, revision] {
            if (!refreshing_bios_menu && item->get_active())
                set_gb_revision(true, revision);
        });
        cgb_revision_items[revision] = item;
        menu->append(*item);
    }
    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    const char *dmg_labels[2] = { _("Game Boy: _Automatic (default)"), _("Game Boy: DMG-CPU-_08") };
    for (int revision = 0; revision < 2; revision++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(dmg_group, dmg_labels[revision], true));
        item->signal_toggled().connect([this, item, revision] {
            if (!refreshing_bios_menu && item->get_active())
                set_gb_revision(false, revision);
        });
        dmg_revision_items[revision] = item;
        menu->append(*item);
    }

    auto bios_menu = get_object<Gtk::Menu>("bios_menu");
    bios_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    auto item = Gtk::manage(new Gtk::MenuItem(_("Chip _Revision"), true));
    item->set_submenu(*menu);
    bios_menu->append(*item);
    bios_menu->show_all();
}

void Snes9xWindow::set_gb_revision(bool cgb, int revision)
{
    uint8 &current = cgb ? Settings.GBCgbRevision : Settings.GBDmgRevision;
    if (current == revision)
        return;
    current = (uint8) revision;
    config->save_config_file();
    if (Settings.GBRomPath[0])
        reload_loaded_game();
}

/* win32's Emulation->GB-PPU, after S-PPU: the Game Boy core's layer switches
 * (its viewers are in Tools). The layer state lives in the core, so the
 * checkmarks are read back from it whenever the menu opens. */
void Snes9xWindow::create_gbppu_menu()
{
    auto menu = Gtk::manage(new Gtk::Menu());
    menu->append(*create_backdrop_menu(1));
    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    const char *labels[3] = { _("Show _Background"), _("Show _Window"), _("Show S_prites") };
    for (int layer = 0; layer < 3; layer++)
    {
        gb_layer_items[layer] = Gtk::manage(new Gtk::CheckMenuItem(labels[layer], true));
        gb_layer_items[layer]->signal_toggled().connect([this, layer] {
            if (syncing_menu)
                return;
            static const char *names[3] = { "GB Background", "GB Window", "GB Sprites" };
            const bool on = gb_layer_items[layer]->get_active();
            S9xSGBSetLayerEnabled(layer, on);
            S9xSetInfoString((std::string(names[layer]) + (on ? " on" : " off")).c_str());
            redraw_if_paused();
        });
        keep_menu_open_on_toggle(gb_layer_items[layer]);
        menu->append(*gb_layer_items[layer]);
    }
    keep_menu_open_on_enter(menu);

    gbppu_item = Gtk::manage(new Gtk::MenuItem(_("_GB-PPU"), true));
    gbppu_item->set_submenu(*menu);
    // S-PPU is the last entry, so this lands right after it.
    get_object<Gtk::Menu>("emulation_menu_item_menu")->append(*gbppu_item);
    gbppu_item->show_all();
    gbppu_item->hide();
}

void Snes9xWindow::create_arcade_menus()
{
    auto emulation_menu = get_object<Gtk::Menu>("emulation_menu_item_menu");
    auto children = emulation_menu->get_children();
    Gtk::Widget *voicekun_item = get_object<Gtk::MenuItem>("voicekun_item").get();
    int pos = 0;
    for (int i = 0; i < (int)children.size(); i++)
        if (children[i] == voicekun_item)
            pos = i + 1;

    auto add_item = [](Gtk::Menu *menu, const std::string &label) {
        auto item = Gtk::manage(new Gtk::MenuItem(label, true));
        menu->append(*item);
        return item;
    };
    auto add_check = [](Gtk::Menu *menu, const std::string &label) {
        auto item = Gtk::manage(new Gtk::CheckMenuItem(label, true));
        menu->append(*item);
        return item;
    };

    // Super Famicom Box: win32 keeps these rows in its Emulation settings
    // dialog, shown only while the KROM supervisor runs.
    auto sfcbox_menu = Gtk::manage(new Gtk::Menu());
    auto coin = add_item(sfcbox_menu, _("_Insert Coin"));
    coin->set_tooltip_text(_("Drop a 100-yen coin into the box. Play time per coin is set in the attendant menus."));
    coin->signal_activate().connect([this] { insert_coin(0); });
    auto reset = add_item(sfcbox_menu, _("_Reset Switch"));
    reset->set_tooltip_text(_("Front-panel reset: restarts the game in play, or backs out of the game select screens."));
    reset->signal_activate().connect([this] { sfcbox_press_switch(SFCBOX_RESET_SWITCH); });
    // Checked while the TV indicator is lit (RF installs only).
    sfcbox_tvgame_item = add_check(sfcbox_menu, _("_GAME/TV Switch"));
    sfcbox_tvgame_item->set_tooltip_text(_("Switches the TV between the games and broadcast TV. Works only when the "
                                           "attendant menus set the TV connection to RF."));
    sfcbox_tvgame_item->signal_toggled().connect([this] {
        if (!syncing_menu)
            sfcbox_press_switch(SFCBOX_TVGAME_SWITCH);
    });
    sfcbox_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    for (int slot = 0; slot < 2; slot++)
    {
        sfcbox_slot_items[slot] = add_item(sfcbox_menu, fmt::format(fmt::runtime(_("Slot {}: Mount...")), slot + 1));
        sfcbox_slot_items[slot]->signal_activate().connect([this, slot] { sfcbox_mount_eject(slot); });
    }
    sfcbox_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    auto krom_item = add_item(sfcbox_menu, _("BI_OS"));
    auto krom_menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group krom_group;
    for (int v = 0; v < 2; v++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(krom_group, v ? _("v_2.00") : _("v_1.00"), true));
        item->signal_toggled().connect([this, v, item] {
            if (syncing_menu || !item->get_active())
                return;
            sfcbox_set_krom_version(v + 1);
        });
        krom_menu->append(*item);
        sfcbox_krom_items[v] = item;
    }
    krom_item->set_submenu(*krom_menu);

    auto keyswitch_item = add_item(sfcbox_menu, _("_Keyswitch"));
    keyswitch_item->set_tooltip_text(_("Options opens the attendant setup menus, Self Test the self-test; "
                                       "OFF/ON/Check Play are play modes; Power OFF cuts the power and turning back boots the box."));
    auto keyswitch_menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group keyswitch_group;
    for (int i = 0; i < 6; i++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(keyswitch_group, _(sfcbox_keyswitch_names[i])));
        item->signal_toggled().connect([this, i, item] {
            if (syncing_menu || !item->get_active())
                return;
            sfcbox_set_keyswitch(i);
        });
        keyswitch_menu->append(*item);
        sfcbox_keyswitch_items[i] = item;
    }
    keyswitch_item->set_submenu(*keyswitch_menu);

    auto language_item = add_item(sfcbox_menu, _("OSD _Language"));
    auto language_menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group language_group;
    sfcbox_japanese_item = Gtk::manage(new Gtk::RadioMenuItem(language_group, _("_Japanese"), true));
    sfcbox_english_item = Gtk::manage(new Gtk::RadioMenuItem(language_group, _("_English"), true));
    sfcbox_english_item->set_tooltip_text(_("Translate the supervisor's on-screen text to English. Game text and "
                                            "the game-select menus are drawn by the games and stay Japanese."));
    for (auto item : { sfcbox_japanese_item, sfcbox_english_item })
    {
        item->signal_toggled().connect([this, item] {
            if (syncing_menu || !item->get_active())
                return;
            Settings.SFCBoxOSDEnglish = (item == sfcbox_english_item);
        });
        language_menu->append(*item);
    }
    language_item->set_submenu(*language_menu);

    sfcbox_backdrop_item = add_check(sfcbox_menu, _("OSD _Backdrop"));
    sfcbox_backdrop_item->set_tooltip_text(_("Draw the supervisor screens over the MB90082 OSD chip's solid "
                                             "background raster instead of superimposing the text on the SNES video."));
    sfcbox_backdrop_item->signal_toggled().connect([this] {
        if (!syncing_menu)
            Settings.SFCBoxOSDBackdrop = sfcbox_backdrop_item->get_active();
    });

    sfcbox_item = Gtk::manage(new Gtk::MenuItem(_("Super _Famicom Box"), true));
    sfcbox_item->set_submenu(*sfcbox_menu);
    emulation_menu->insert(*sfcbox_item, pos++);

    // Nintendo Super System, laid out as win32's Emulation menu.
    auto nss_menu = Gtk::manage(new Gtk::Menu());
    add_item(nss_menu, _("_Insert Coin"))->signal_activate().connect([this] { insert_coin(0); });
    add_item(nss_menu, _("Insert Coin (Slot _2)"))->signal_activate().connect([this] { insert_coin(1); });
    add_item(nss_menu, _("_Service Credit"))->signal_activate().connect([this] {
        nss_pulse(NSS_BTN_SERVICE, false);
    });
    // Service and Restart together open the operator menu.
    add_item(nss_menu, _("_Operational Guide"))->signal_activate().connect([this] {
        nss_pulse(NSS_BTN_SERVICE | NSS_BTN_RESTART, false);
    });
    nss_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    for (int slot = 0; slot < 3; slot++)
    {
        nss_game_items[slot] = add_item(nss_menu, fmt::format(fmt::runtime(_("Game _{}")), slot + 1));
        nss_game_items[slot]->signal_activate().connect([this, slot] { nss_game(slot); });
    }
    nss_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    for (int slot = 0; slot < 3; slot++)
    {
        nss_eject_items[slot] = add_item(nss_menu, fmt::format(fmt::runtime(_("Slot {}")), slot + 1));
        nss_eject_items[slot]->signal_activate().connect([this, slot] { nss_mount_eject(slot); });
    }
    nss_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    struct GameOnly { const char *label; uint16 button; };
    static const GameOnly game_only[3] = {
        { N_("I_nstructions"), NSS_BTN_INSTRUCTIONS },
        { N_("Page _Up"),      NSS_BTN_PAGEUP },
        { N_("Page _Down"),    NSS_BTN_PAGEDOWN },
    };
    for (int i = 0; i < 3; i++)
    {
        const uint16 button = game_only[i].button;
        nss_game_only_items[i] = add_item(nss_menu, _(game_only[i].label));
        nss_game_only_items[i]->signal_activate().connect([this, button] { nss_pulse(button, true); });
    }
    // Restart also leaves each operator page and adds Free Play credits.
    add_item(nss_menu, _("_Restart Game"))->signal_activate().connect([this] {
        nss_pulse(NSS_BTN_RESTART, false);
    });
    nss_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    nss_dips_item = add_item(nss_menu, _("Cartridge _DIP Switches"));
    auto dips_menu = Gtk::manage(new Gtk::Menu());
    for (int sw = 0; sw < 8; sw++)
    {
        nss_dip_items[sw] = add_check(dips_menu, fmt::format(fmt::runtime(_("Switch _{}")), sw + 1));
        nss_dip_items[sw]->signal_toggled().connect([this, sw] {
            if (!syncing_menu)
                nss_toggle_dip(sw);
        });
        // Flipped here instead of by activation, which would close the menu,
        // so a block of switches can be set without reopening it each time.
        nss_dip_items[sw]->signal_button_release_event().connect([this, sw](GdkEventButton *) {
            nss_dip_items[sw]->set_active(!nss_dip_items[sw]->get_active());
            return true;
        }, false);
    }
    nss_dips_item->set_submenu(*dips_menu);

    nss_item = Gtk::manage(new Gtk::MenuItem(_("_Nintendo Super System"), true));
    nss_item->set_submenu(*nss_menu);
    emulation_menu->insert(*nss_item, pos++);

    // Event carts: win32's Emulation dialog rows, named for the loaded board.
    auto event_menu = Gtk::manage(new Gtk::Menu());
    auto minutes_item = add_item(event_menu, _("Time _Limit"));
    minutes_item->set_tooltip_text(_("Session length, set on the board's DIP switches. "
                                     "Takes effect immediately, even mid-session."));
    auto minutes_menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group minutes_group;
    for (int m = 3; m <= 18; m++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(minutes_group, fmt::format(fmt::runtime(_("{} minutes")), m)));
        item->signal_toggled().connect([this, m, item] {
            if (!syncing_menu && item->get_active())
                set_event_timer(m, -1);
        });
        minutes_menu->append(*item);
        event_minutes_items[m - 3] = item;
    }
    minutes_item->set_submenu(*minutes_menu);

    auto display_item = add_item(event_menu, _("Timer _Display"));
    auto display_menu = Gtk::manage(new Gtk::Menu());
    Gtk::RadioMenuItem::Group display_group;
    static const char *display_names[3] = { N_("_None"), N_("On _Screen"), N_("_Window Title") };
    for (int d = 0; d < 3; d++)
    {
        auto item = Gtk::manage(new Gtk::RadioMenuItem(display_group, _(display_names[d]), true));
        item->signal_toggled().connect([this, d, item] {
            if (!syncing_menu && item->get_active())
                set_event_timer(-1, d);
        });
        display_menu->append(*item);
        event_display_items[d] = item;
    }
    display_item->set_submenu(*display_menu);

    event_item = Gtk::manage(new Gtk::MenuItem(_("_PowerFest '94"), true));
    event_item->set_submenu(*event_menu);
    emulation_menu->insert(*event_item, pos++);

    sfcbox_item->show_all();
    nss_item->show_all();
    event_item->show_all();
    sfcbox_item->hide();
    nss_item->hide();
    event_item->hide();

    Glib::signal_timeout().connect([this] { return update_event_title(); }, 500);
}

void Snes9xWindow::set_event_timer(int minutes, int display)
{
    const bool cc92 = (PF94.board == EVENT_BOARD_CC92);
    if (minutes >= 0)
    {
        (cc92 ? Settings.CC92TimerMinutes : Settings.PF94TimerMinutes) = minutes;
        // A new limit reaches a session already under way.
        if (PF94.active)
            PF94.timerFrames = minutes * 60 * (Settings.PAL ? 50 : 60);
    }
    if (display >= 0)
        (cc92 ? Settings.CC92TimerDisplay : Settings.PF94TimerDisplay) = display;
    update_event_title();
}

// Super Disc and Super Famicom Box sessions name the machine and what's in it.
std::string Snes9xWindow::rom_title()
{
    // The game on screen runs a DSP or Cx4 as the chip, native or its dump, not the HLE.
    const char *chip = S9xEnhancedChipTag();
    const std::string name = Settings.SuperDisc  ? std::string(S9xSuperDiscTitle())
                           : SFCBox.Active       ? std::string(S9xSFCBoxTitle()) + chip
                           : Settings.RP2040Cart ? std::string(S9xRP2040CartTitle())
                                                 : S9xBasenameNoExt(Memory.ROMFilename) + chip;
    return name + " - SuperSnes9x " VERSION_DISPLAY;
}

bool Snes9xWindow::update_event_title()
{
    // The countdown rides on whatever title configure_widgets put up.
    std::string suffix;
    if (config->rom_loaded && PF94.active && S9xEventTimerDisplay() == 2)
    {
        const int secs = S9xPF94TimeRemaining();
        if (secs >= 0)
            suffix = fmt::format(" ({:02}:{:02})", secs / 60, secs % 60);
    }

    const std::string shown = window->get_title();
    std::string title = shown;
    if (!event_title_suffix.empty() && title.size() >= event_title_suffix.size() &&
        title.compare(title.size() - event_title_suffix.size(), event_title_suffix.size(), event_title_suffix) == 0)
        title.erase(title.size() - event_title_suffix.size());
    event_title_suffix = suffix;
    // The Super Famicom Box swaps games under the SNES, and whether the game on
    // screen runs its chip, and how, changes with that or a state saved under
    // the HLE; the title follows both.
    static int shown_chip = -1;
    const int  chip = S9xEnhancedChip();
    if (config->rom_loaded && (SFCBox.Active || chip != shown_chip))
    {
        shown_chip = chip;
        title = rom_title();
    }
    if (title + suffix != shown)
        window->set_title(title + suffix);

    return true;
}

void Snes9xWindow::refresh_arcade_menus()
{
    syncing_menu = true;

    const bool box = config->rom_loaded && SFCBox.Active;
    sfcbox_item->set_visible(box);
    if (box)
    {
        for (int i = 0; i < 6; i++)
            if (sfcbox_keyswitch_map[i] == SFCBox.Keyswitch)
                sfcbox_keyswitch_items[i]->set_active(true);
        sfcbox_backdrop_item->set_active(Settings.SFCBoxOSDBackdrop);
        (Settings.SFCBoxOSDEnglish ? sfcbox_english_item : sfcbox_japanese_item)->set_active(true);
        sfcbox_tvgame_item->set_active(S9xSFCBoxTVMode());

        for (int slot = 0; slot < 2; slot++)
            sfcbox_slot_items[slot]->set_label(SFCBox.SlotPresent[slot]
                ? fmt::format(fmt::runtime(_("Slot {}: Eject ({})")), slot + 1, mnemonic_escape(S9xSFCBoxSlotName(slot)))
                : fmt::format(fmt::runtime(_("Slot {}: Mount...")), slot + 1));

        // A KROM file with one version only boots that one, and the choice follows it.
        const uint8 krom = S9xSFCBoxResolveKROMVersion();
        const uint8 have = S9xSFCBoxKROMVersions();
        for (int v = 0; v < 2; v++)
        {
            if (krom == v + 1)
                sfcbox_krom_items[v]->set_active(true);
            sfcbox_krom_items[v]->set_sensitive(have & (1 << v));
        }
    }

    const bool event_cart = config->rom_loaded && PF94.active;
    event_item->set_visible(event_cart);
    if (event_cart)
    {
        event_item->set_label(PF94.board == EVENT_BOARD_CC92 ? _("_Campus Challenge '92")
                                                             : _("_PowerFest '94"));
        event_minutes_items[S9xEventTimerMinutes() - 3]->set_active(true);
        event_display_items[S9xEventTimerDisplay()]->set_active(true);
    }

    const bool nss = config->rom_loaded && NSS.Active;
    nss_item->set_visible(nss);
    if (nss)
    {
        const bool running = S9xNSSGameRunning();
        for (int slot = 0; slot < 3; slot++)
        {
            const bool present = S9xNSSSlotPresent(slot);
            const std::string name = mnemonic_escape(S9xNSSSlotName(slot));
            // The supervisor ignores the game buttons while a paid game runs.
            nss_game_items[slot]->set_label(present
                ? fmt::format(fmt::runtime(_("Game _{} ({})")), slot + 1, name)
                : fmt::format(fmt::runtime(_("Game _{}")), slot + 1));
            nss_game_items[slot]->set_sensitive(!running);

            nss_eject_items[slot]->set_label(present
                ? fmt::format(fmt::runtime(_("Slot {}: Eject ({})")), slot + 1, name)
                : fmt::format(fmt::runtime(_("Slot {}: Mount...")), slot + 1));
            // The cabinet keeps its last cartridge.
            nss_eject_items[slot]->set_sensitive(!present || S9xNSSCanEject(slot));
        }

        for (auto item : nss_game_only_items)
            item->set_sensitive(running);

        const char *label0 = S9xNSSDipSwitchLabel(0);
        nss_dips_item->set_label(label0 ? _("Cartridge _DIP Switches")
                                        : _("Cartridge _DIP Switches (none on this board)"));
        nss_dips_item->set_sensitive(label0 != nullptr);
        refresh_nss_dips();
    }

    syncing_menu = false;
}

void Snes9xWindow::insert_coin(int slot)
{
    // One coin key serves whichever supervisor is running.
    if (!config->rom_loaded)
        return;
    if (slot == 0 && SFCBox.Active)
        S9xSFCBoxInsertCoin();
    else if (NSS.Active)
        S9xNSSInsertCoin(slot);
    else
        return;
    S9xSetInfoString(_("Coin inserted"));
}

void Snes9xWindow::sfcbox_set_keyswitch(int panel_pos)
{
    if (!config->rom_loaded || !SFCBox.Active)
        return;
    // Only leaving Power OFF needs a reset: the box boots from cold.
    if (S9xSFCBoxTurnKey(sfcbox_keyswitch_map[panel_pos]))
        S9xReset();
    auto message = fmt::format("SFC-Box keyswitch: {}", sfcbox_keyswitch_names[panel_pos]);
    S9xSetInfoString(message.c_str());
}

void Snes9xWindow::sfcbox_press_switch(int sw)
{
    if (config->rom_loaded && SFCBox.Active)
        S9xSFCBoxPressSwitch(sw);
}

void Snes9xWindow::sfcbox_set_krom_version(int version)
{
    if (!config->rom_loaded || !SFCBox.Active || Settings.SFCBoxKROMVersion == (uint32)version)
        return;
    Settings.SFCBoxKROMVersion = version;
    reload_loaded_game();
}

void Snes9xWindow::sfcbox_mount_eject(int slot)
{
    if (!config->rom_loaded || !SFCBox.Active)
        return;

    // A filled slot gives up its cartridge; the real box then shows its error.
    if (SFCBox.SlotPresent[slot])
    {
        S9xSFCBoxSetSlot(slot, Memory.ROMFilename.c_str(), "");
        if (reload_loaded_game())
            S9xSetInfoString(slot ? "Slot 2 ejected" : "Slot 1 ejected");
        return;
    }

    pause_from_focus_change();

    auto title = fmt::format(fmt::runtime(_("Super Famicom Box - cartridge for slot {}")), slot + 1);
    Gtk::FileChooserDialog dialog(*window.get(), title, Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("SFC-Box Cartridges"));
    for (const char *ext : { "*.zip", "*.ZIP", "*.sfc", "*.SFC", "*.bin", "*.BIN" })
        filter->add_pattern(ext);
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    if (!gui_config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    auto result = dialog.run();
    dialog.hide();
    unpause_from_focus_change();
    if (result != Gtk::RESPONSE_ACCEPT)
        return;

    const std::string filename = dialog.get_filename();
    std::vector<uint8> carts[2];
    bool fits = false;
    if (S9xSFCBoxReadCarts(filename.c_str(), carts) > 0)
        for (int c = 0; c < 2; c++)
            if (!carts[c].empty() && (S9xSFCBoxIsMainCart(carts[c].data()) != 0) == (slot == 0))
                fits = true;
    if (!fits)
    {
        Gtk::MessageDialog msg(*window.get(),
                               slot ? _("That is not a Super Famicom Box slot 2 cartridge (PSS-62, PSS-63 or PSS-64).")
                                    : _("That is not a Super Famicom Box slot 1 cartridge (PSS-61)."),
                               false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_CLOSE, true);
        msg.set_title(_("Super Famicom Box"));
        msg.run();
        return;
    }
    S9xSFCBoxSetSlot(slot, Memory.ROMFilename.c_str(), filename.c_str());
    if (reload_loaded_game())
    {
        auto message = fmt::format("Slot {}: {}", slot + 1, S9xSFCBoxSlotName(slot));
        S9xSetInfoString(message.c_str());
    }
}

void Snes9xWindow::nss_pulse(uint16_t buttons, bool game_only)
{
    // Instructions and the paging keys act on the paid game only.
    if (!config->rom_loaded || !NSS.Active || (game_only && !S9xNSSGameRunning()))
        return;
    S9xNSSPulseButton(buttons);
}

void Snes9xWindow::nss_game(int slot)
{
    // Only ever a panel button, filled socket or not: the operator pages
    // use all three as page keys. Cartridges go in via Mount/Eject.
    static const uint16 game_buttons[3] = { NSS_BTN_GAME1, NSS_BTN_GAME2, NSS_BTN_GAME3 };
    if (config->rom_loaded && NSS.Active && !S9xNSSGameRunning())
        S9xNSSPulseButton(game_buttons[slot]);
}

void Snes9xWindow::nss_mount_eject(int slot)
{
    if (!config->rom_loaded || !NSS.Active)
        return;

    // A filled socket gives up its cartridge; an empty one takes a
    // cartridge, which is a file to pick.
    if (S9xNSSSlotPresent(slot))
    {
        if (S9xNSSCanEject(slot))
            S9xNSSEjectCart(slot);
        return;
    }

    pause_from_focus_change();

    auto title = fmt::format(fmt::runtime(_("Nintendo Super System - cartridge for slot {}")), slot + 1);
    Gtk::FileChooserDialog dialog(*window.get(), title, Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("NSS Cartridges"));
    for (const char *ext : { "*.zip", "*.ZIP", "*.bin", "*.BIN", "*.sfc", "*.SFC" })
        filter->add_pattern(ext);
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    if (!gui_config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        auto filename = dialog.get_filename();
        if (S9xNSSInsertCart(slot, filename.c_str()))
        {
            auto message = fmt::format("Slot {}: {}", slot + 1, S9xNSSSlotName(slot));
            S9xSetInfoString(message.c_str());
        }
        else
        {
            Gtk::MessageDialog msg(*window.get(),
                                   _("That is not a Nintendo Super System cartridge, or the same game "
                                     "is already in another slot."),
                                   false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_CLOSE, true);
            msg.set_title(_("Nintendo Super System"));
            msg.run();
        }
    }

    unpause_from_focus_change();
}

void Snes9xWindow::nss_toggle_dip(int sw)
{
    // The DIP block the game reads at $4100; the menu names each switch.
    Settings.NSSDipSwitches = (Settings.NSSDipSwitches ^ (1u << sw)) & 0xff;
    NSS.DipSwitches = (uint8)Settings.NSSDipSwitches;
    refresh_nss_dips();
}

// Each switch is named for what the cartridge in play does with it, in its
// current position, so both switches of a pair read as the one setting.
void Snes9xWindow::refresh_nss_dips()
{
    const bool was_syncing = syncing_menu;
    syncing_menu = true;
    for (int sw = 0; sw < 8; sw++)
    {
        const char *label = S9xNSSDipSwitchLabel(sw);
        nss_dip_items[sw]->set_label((label && *label)
            ? fmt::format(fmt::runtime(_("Switch _{} - {}")), sw + 1, mnemonic_escape(label))
            : fmt::format(fmt::runtime(_("Switch _{}")), sw + 1));
        nss_dip_items[sw]->set_active(Settings.NSSDipSwitches & (1 << sw));
    }
    syncing_menu = was_syncing;
}

// A disc game can't run on without its disc: eject through the Reset item,
// so the BIOS reboots to its home screen and reports the open tray.
void Snes9xWindow::update_barcode_menu()
{
    const S9xBarcodeReader reader = S9xBarcodeReaderFor(config->rom_loaded);
    const bool reads = S9xBarcodeReaderGameReads(reader);
    syncing_menu = true;
    get_object<Gtk::CheckMenuItem>("barcodes_connect_item")->set_active(S9xBarcodeReaderConnected());
    syncing_menu = false;
    enable_widget("barcodes_connect_item", reader != S9X_BARCODE_NONE);
    enable_widget("barcodes_scan_item", reads);
    // Use Last Barcode Again: Connect on, and a code scanned before.
    enable_widget("barcodes_rescan_item", reads && S9xBarcodeReaderConnected() && *S9xBarcodeReaderLastCode(reader) != 0);
}

void Snes9xWindow::barcode_shortcut(int which)
{
    static const char *items[3] = { "barcodes_connect_item", "barcodes_scan_item", "barcodes_rescan_item" };
    if (which < 0 || which >= 3)
        return;

    update_barcode_menu();
    auto item = get_object<Gtk::MenuItem>(items[which]);
    if (!item->get_sensitive())
        return;
    if (which == 0)
    {
        auto check = get_object<Gtk::CheckMenuItem>(items[0]);
        check->set_active(!check->get_active());
    }
    else
        item->activate();
}

void Snes9xWindow::eject_superdisc()
{
    if (Settings.SuperDisc && S9xSuperDiscHasDisc())
    {
        S9xSuperDiscEjectDisc();
        get_object<Gtk::MenuItem>("reset_item")->activate();
        S9xSetInfoString(_("Disc ejected"));
    }
    configure_widgets();
}

void Snes9xWindow::open_superdisc_dialog()
{
    if (!Settings.SuperDisc || S9xSuperDiscHasDisc())
        return;

    pause_from_focus_change();

    Gtk::FileChooserDialog dialog(*window.get(),
                                  _("Super Disc - insert disc"),
                                  Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("CD Images"));
    for (const char *ext : { "*.cue", "*.CUE", "*.iso", "*.ISO", "*.bin", "*.BIN" })
        filter->add_pattern(ext);
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    if (!gui_config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        auto filename = dialog.get_filename();
        if (S9xSuperDiscInsertDisc(filename.c_str()))
            S9xSetInfoString(_("Disc inserted"));
        else
        {
            Gtk::MessageDialog msg(*window.get(), _("That file is not a readable CD image."), false,
                                   Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
            msg.set_title(_("Super Disc"));
            msg.run();
        }
    }

    unpause_from_focus_change();
    configure_widgets();
}

void Snes9xWindow::open_multicart_dialog()
{
    GtkBuilderWindow dialog_builder("multicart_dialog");
    auto dialog = Glib::RefPtr<Gtk::Dialog>::cast_static(dialog_builder.window);

    dialog->set_transient_for(*window.get());

    pause_from_focus_change();

    auto slota = get_object<Gtk::FileChooserDialog>("multicart_slota");
    auto slotb = get_object<Gtk::FileChooserDialog>("multicart_slotb");

    slota->set_current_folder(config->last_directory);
    slotb->set_current_folder(config->last_directory);

    int result = dialog->run();
    dialog->hide();

    if (result == GTK_RESPONSE_OK)
    {
        auto filename = slota->get_filename();
        if (!filename.empty())
            strncpy(Settings.CartAName, filename.c_str(), PATH_MAX);
        else
            Settings.CartAName[0] = '\0';

        filename = slotb->get_filename();
        if (!filename.empty())
            strncpy(Settings.CartBName, filename.c_str(), PATH_MAX);
        else
            Settings.CartBName[0] = '\0';

        Settings.Multi = true;

        if (S9xOpenROM(nullptr))
        {
            auto msg = Gtk::MessageDialog(*window.get(),
                                          _("Couldn't load files."),
                                          false,
                                          Gtk::MESSAGE_ERROR,
                                          Gtk::BUTTONS_CLOSE,
                                          true);
            msg.run();
        }
    }

    unpause_from_focus_change();
}

void Snes9xWindow::play_movie_dialog()
{
    if (!config->rom_loaded)
        return;
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!RA_WarnDisableHardcore(_("Movie playback")))
        return;
#endif

    pause_from_focus_change();

    MoviePlayChoice choice;
    if (S9xPlayMovieDialog(choice))
    {
        if (S9xMovieActive())
            S9xMovieStop(true);

        int result = S9xMovieOpen(choice.path.c_str(), choice.read_only);
        if (result != SUCCESS)
        {
            Gtk::MessageDialog msg(*window.get(), S9xMovieErrorString(result, false), false,
                                   Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
            msg.run();
        }
    }

    unpause_from_focus_change();
}

void Snes9xWindow::record_movie_dialog()
{
    if (!config->rom_loaded)
        return;
#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!RA_WarnDisableHardcore(_("Movie recording")))
        return;
#endif

    pause_from_focus_change();

    // Written out first so the dialog can tell whether there is a battery
    // save that "Clear SRAM" would remove, as win32 does.
    auto sram_filename = S9xGetFilename(".srm", SRAM_DIR);
    Memory.SaveSRAM(sram_filename.c_str());
    const bool sram_exists = access(sram_filename.c_str(), R_OK | W_OK) == 0;

    MovieRecordChoice choice;
    if (S9xRecordMovieDialog(sram_exists, choice))
    {
        if (S9xMovieActive())
            S9xMovieStop(true);

        if (choice.from_reset && choice.clear_sram)
        {
            // A movie from reset with clean SRAM: drop the battery save on
            // disk and reload, which leaves the SRAM zeroed. Same as win32.
            std::error_code ec;
            std::filesystem::remove(sram_filename, ec);
            std::filesystem::remove(S9xGetFilename(".srm", ROMFILENAME_DIR), ec);
            Memory.LoadSRAM(sram_filename.c_str());
        }

        // win32 pads the author text to 32 characters; keep the files identical.
        std::wstring metadata = choice.metadata;
        while (metadata.size() < 32)
            metadata += L' ';
        if (metadata.size() > MOVIE_MAX_METADATA)
            metadata.resize(MOVIE_MAX_METADATA);

        int result = S9xMovieCreate(choice.path.c_str(), choice.controllers_mask,
                                    choice.from_reset ? MOVIE_OPT_FROM_RESET : MOVIE_OPT_FROM_SNAPSHOT,
                                    metadata.c_str(), (int)metadata.size());
        if (result != SUCCESS)
        {
            Gtk::MessageDialog msg(*window.get(), S9xMovieErrorString(result, false), false,
                                   Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
            msg.run();
        }
    }

    unpause_from_focus_change();
}

void Snes9xWindow::stop_movie()
{
    if (S9xMovieActive())
        S9xMovieStop(false);
}

void Snes9xWindow::toggle_avi_recording()
{
    if (!config->rom_loaded)
        return;

    if (S9xAVIRecording())
    {
        S9xAVIStop();
        return;
    }

    pause_from_focus_change();

    Gtk::FileChooserDialog dialog(*window.get(), _("Record AVI"), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_do_overwrite_confirmation(true);
    dialog.set_current_folder(S9xGetDirectory(SCREENSHOT_DIR));
    dialog.set_current_name(S9xBasename(S9xGetFilename(".avi", SCREENSHOT_DIR)));

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("AVI Files"));
    filter->add_pattern("*.avi");
    filter->add_pattern("*.AVI");
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        S9xAVIOptions options;
        options.hires = config->avi_hires;
        options.overscan = config->overscan;
        // Like win32, a muted emulator records a silent movie.
        options.include_audio = !config->mute_sound;

        std::string error;
        if (!S9xAVIStart(dialog.get_filename(), options, &error))
        {
            Gtk::MessageDialog msg(*window.get(), error, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
            msg.run();
        }
    }

    unpause_from_focus_change();
}

/* Movie Stop only applies to a running movie, and the AVI item reads Start
 * or Stop for whichever comes next, as on win32. */
void Snes9xWindow::update_movie_menu()
{
    enable_widget("stop_recording_item", config->rom_loaded && S9xMovieActive());
    get_object<Gtk::MenuItem>("avi_recording_item")->set_label(S9xAVIRecording() ? _("Stop _AVI Recording")
                                                                                : _("Start _AVI Recording…"));
}

std::string Snes9xWindow::open_rom_dialog(bool run)
{
    // Gtk::FileFilter patterns are case-sensitive, hence the doubled entries.
    const auto snes_extensions = {
        "*.smc", "*.SMC", "*.fig", "*.FIG", "*.sfc", "*.SFC",
        "*.swc", "*.SWC", "*.gd3", "*.GD3", "*.bs", "*.BS",
        "*.st", "*.ST", "*.bin", "*.BIN",
        "*.cue", "*.CUE", "*.iso", "*.ISO"   // Super Disc CD images
    };
    // .gb/.gbc route into the SGB subsystem in CMemory::LoadROM, and .sgb (plus
    // any GB dump under a foreign extension) is caught by the Nintendo-logo
    // content sniff, so Game Boy carts load straight from here.
    const auto gb_extensions = {
        "*.gb", "*.GB", "*.gbc", "*.GBC", "*.sgb", "*.SGB"
    };
    const auto archive_extensions = {
        "*.jma", "*.JMA", "*.zip", "*.ZIP", "*.gz", "*.GZ",
        "*.msu1", "*.MSU1"
    };

    pause_from_focus_change();

    auto dialog = Gtk::FileChooserDialog(*top_level->window.get(),
                                         _("Open ROM Image"));
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    auto add_patterns = [](const Glib::RefPtr<Gtk::FileFilter> &filter,
                           const std::initializer_list<const char *> &extensions) {
        for (const auto &ext : extensions)
            filter->add_pattern(ext);
    };

    auto filter = Gtk::FileFilter::create();
    filter->set_name(_("ROM Images"));
    add_patterns(filter, snes_extensions);
    add_patterns(filter, gb_extensions);
    add_patterns(filter, archive_extensions);
    dialog.add_filter(filter);

    auto snes_filter = Gtk::FileFilter::create();
    snes_filter->set_name(_("Super Nintendo ROM Images"));
    add_patterns(snes_filter, snes_extensions);
    dialog.add_filter(snes_filter);

    auto gb_filter = Gtk::FileFilter::create();
    gb_filter->set_name(_("Game Boy ROM Images"));
    add_patterns(gb_filter, gb_extensions);
    dialog.add_filter(gb_filter);

    dialog.add_filter(get_all_files_filter());

    if (!gui_config->last_directory.empty())
        dialog.set_current_folder(config->last_directory);

    auto result = dialog.run();
    dialog.hide();

    std::string filename;

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        std::string directory = dialog.get_current_folder();

        if (!directory.empty())
            gui_config->last_directory = directory;

        filename = dialog.get_filename();

        if (!filename.empty())
        {
            if (run)
            {
                Settings.Multi = false;
                try_open_rom(filename);
            }
        }
    }

    unpause_from_focus_change();
    return filename;
}

// An MSU-1 pack handed over as a plain .zip can't work: LoadZip() picks the
// largest entry, which is a multi-megabyte .pcm track rather than the cartridge,
// and S9xMSU1OpenFile() only reaches into an archive named <rom>.msu1. Renaming
// the archive fixes both at once, so offer that instead of loading garbage.
std::string Snes9xWindow::prompt_rename_msu1_pack(const std::string &filename)
{
    std::filesystem::path path(filename);
    std::string extension = path.extension().string();

    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    if (extension != ".zip")
        return filename;

    if (!S9xMSU1ZipHasMSU1Data(filename.c_str()))
        return filename;

    auto renamed = std::filesystem::path(path).replace_extension(".msu1");

    if (std::filesystem::exists(renamed))
    {
        std::string message = _("This archive holds MSU-1 audio data, but ") +
                              renamed.filename().string() +
                              _(" already exists, so it can't be renamed. Load that file instead, or unpack the archive and load the ROM from the folder.");
        Gtk::MessageDialog msg(*window.get(), message, false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_CLOSE, true);
        msg.run();
        return filename;
    }

    std::string message = path.filename().string() +
                          _(" holds MSU-1 audio data. SuperSnes9x can only stream MSU-1 tracks out of an archive named \".msu1\".\n\nRename it to ") +
                          renamed.filename().string() + _(" and load it?");
    Gtk::MessageDialog msg(*window.get(), message, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_YES_NO, true);

    if (msg.run() != Gtk::RESPONSE_YES)
        return filename;

    std::error_code error;
    std::filesystem::rename(path, renamed, error);

    if (error)
    {
        std::string failure = _("Couldn't rename the archive: ") + error.message();
        Gtk::MessageDialog fail_msg(*window.get(), failure, false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_CLOSE, true);
        fail_msg.run();
        return filename;
    }

    return renamed.string();
}

bool Snes9xWindow::try_open_rom(const std::string &original_filename)
{
    pause_from_focus_change();

    auto filename = prompt_rename_msu1_pack(original_filename);

    Settings.Multi = false;

    if (S9xOpenROM(filename.c_str()))
    {
        std::string message = _("Couldn't load file: ") + filename;
        Gtk::MessageDialog msg(*window.get(), message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
        msg.run();
        unpause_from_focus_change();
        return false;
    }

    // The load has already happened, so the SGB flags say what kind of cart it
    // is — more reliable than the extension (a GB dump can arrive as .sgb, or
    // zipped, and still be routed to the GB core by the content sniff).
    const bool gb_cart = Settings.SuperGameBoy || Settings.SGB_BIOSModeActive;

    Gtk::RecentManager::Data data;
    data.description = gb_cart ? "Game Boy ROM" : "SNES ROM";
    data.mime_type = gb_cart ? "application/x-gameboy-rom" : "application/x-snes-rom";
    data.app_name = "SuperSnes9x";
    data.groups = { "cartridge" };
    data.is_private = false;
    data.app_exec = Glib::get_prgname() + " %f";
    auto uri = Glib::filename_to_uri(filename);
    Gtk::RecentManager::get_default()->add_item(uri, data);

    unpause_from_user();
    unpause_from_focus_change();

    return true;
}

void Snes9xWindow::load_state_dialog()
{
    this->pause_from_focus_change();

    Gtk::FileChooserDialog dialog(*window.get(), _("Load Saved State"));
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-open"), Gtk::RESPONSE_ACCEPT);

    dialog.add_filter(get_save_states_file_filter());
    dialog.add_filter(get_all_files_filter());
    dialog.set_current_folder(S9xGetDirectory(SNAPSHOT_DIR));

    auto result = dialog.run();
    dialog.hide();
    if (result == Gtk::RESPONSE_ACCEPT)
    {
#ifdef RETROACHIEVEMENTS_SUPPORT
        if (!RA_WarnDisableHardcore(_("Loading save states")))
        {
            unpause_from_focus_change();
            return;
        }
#endif
        std::string filename = dialog.get_filename();
        S9xLoadState(filename.c_str());
#ifdef RETROACHIEVEMENTS_SUPPORT
        RA_OnLoadState(filename.c_str());
#endif
    }

    unpause_from_focus_change();
}

/* win32's "Save/Load with Preview": pick a slot from a thumbnail grid. */
void Snes9xWindow::state_preview_dialog(bool is_save)
{
    if (!config->rom_loaded)
        return;

#ifdef RETROACHIEVEMENTS_SUPPORT
    if (!is_save && !RA_WarnDisableHardcore(_("Loading save states")))
        return;
#endif

    pause_from_focus_change();

    int slot = S9xStatePreviewDialog(*window.get(), is_save);

    if (slot >= 0)
    {
        if (is_save)
            S9xQuickSaveSlot(slot);
        else
            S9xQuickLoadSlot(slot);
    }

    unpause_from_focus_change();
}

void Snes9xWindow::movie_seek_dialog()
{
    if (!S9xMovieActive())
        return;

    pause_from_focus_change();

    GtkBuilderWindow seek_dialog("frame_advance_dialog");

    {
        std::string str;
        str = fmt::format(fmt::runtime(_("The current frame in the movie is <b>{0:Ld}</b>.")), S9xMovieGetFrameCounter());
        seek_dialog.get_object<Gtk::Label>("current_frame_label")->set_label(str);

        str = fmt::format("{0:d}", S9xMovieGetFrameCounter());
        seek_dialog.set_entry_text("frame_entry", str);
    }

    auto dialog = Glib::RefPtr<Gtk::Dialog>::cast_static(seek_dialog.window);

    dialog->set_transient_for(*window.get());
    auto result = dialog->run();

    int entry_value = seek_dialog.get_entry_value("frame_entry");

    if (result == Gtk::RESPONSE_OK)
    {
        if (entry_value > 0 &&
            entry_value > (int)S9xMovieGetFrameCounter())
        {
            Settings.HighSpeedSeek =
                entry_value - S9xMovieGetFrameCounter();
        }
    }

    unpause_from_focus_change();
}

void Snes9xWindow::save_state_dialog()
{
    pause_from_focus_change();

    auto dialog = Gtk::FileChooserDialog(*window.get(), _("Save State"), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_current_folder(S9xGetDirectory(SNAPSHOT_DIR));
    dialog.set_current_name(S9xBasename(S9xGetFilename(".sst", SNAPSHOT_DIR)));
    dialog.add_filter(get_save_states_file_filter());
    dialog.add_filter(get_all_files_filter());

    auto result = dialog.run();
    dialog.hide();

    if (result == GTK_RESPONSE_ACCEPT)
    {
        std::string filename = dialog.get_filename();
        S9xSaveState(filename.c_str());
#ifdef RETROACHIEVEMENTS_SUPPORT
        RA_OnSaveState(filename.c_str());
#endif
    }

    unpause_from_focus_change();
}

void Snes9xWindow::save_spc_dialog()
{
    pause_from_focus_change();

    auto dialog = Gtk::FileChooserDialog(*window.get(), _("Save SPC file..."), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.add_button(Gtk::StockID("gtk-cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(Gtk::StockID("gtk-save"), Gtk::RESPONSE_ACCEPT);
    dialog.set_current_folder(S9xGetDirectory(SNAPSHOT_DIR));
    dialog.set_current_name(S9xGetFilename(".spc", SNAPSHOT_DIR));
    auto filter = Gtk::FileFilter::create();
    filter->add_pattern("*.spc");
    filter->add_pattern("*.SPC");
    dialog.add_filter(filter);
    dialog.add_filter(get_all_files_filter());

    auto result = dialog.run();
    dialog.hide();

    if (result == Gtk::RESPONSE_ACCEPT)
    {
        if (S9xSPCDump(dialog.get_filename().c_str()))
        {
            /* Success ? */
        }
        else
        {
            std::string message = _("Couldn't save SPC file:");
            message += " " + dialog.get_filename();
            Gtk::MessageDialog(*window.get(), message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true).run();
        }
    }

    unpause_from_focus_change();
}

/* File->Save Other: the dialog-less exports from the win32 File menu. */
void Snes9xWindow::save_screenshot()
{
    /* The next rendered frame writes the file (S9xEndScreenRefresh), which
     * for a paused game would only happen on resume: capture it right away. */
    Settings.TakeScreenshot = true;
    if (is_paused())
        S9xDoScreenshot(IPPU.RenderedScreenWidth, IPPU.RenderedScreenHeight);
}

void Snes9xWindow::save_sram()
{
    auto filename = S9xGetFilename(".srm", SRAM_DIR);

    if (Memory.SaveSRAM(filename.c_str()))
    {
        auto info_string = filename + " saved";
        S9xSetInfoString(info_string.c_str());
        return;
    }

    pause_from_focus_change();
    std::string message = _("Couldn't save S-RAM file:");
    message += " " + filename;
    Gtk::MessageDialog(*window.get(), message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true).run();
    unpause_from_focus_change();
}

void Snes9xWindow::save_memory_pack()
{
    /* Numbered like win32 so repeated dumps never overwrite each other. */
    auto filename = S9xGetFilenameInc(".bs", SRAM_DIR);

    if (Memory.SaveMPAK(filename.c_str()))
    {
        auto info_string = filename + " saved";
        S9xSetInfoString(info_string.c_str());
        return;
    }

    pause_from_focus_change();
    std::string message = _("Couldn't save Memory Pack file:");
    message += " " + filename;
    Gtk::MessageDialog(*window.get(), message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true).run();
    unpause_from_focus_change();
}

void Snes9xWindow::set_menu_item_selected(const char *name)
{
    get_object<Gtk::CheckMenuItem>(name)->set_active(true);
}

// Help > About: win32's About box, in English as there but for its OK button.
void Snes9xWindow::show_about_dialog()
{
    Gtk::Dialog dialog("About SuperSnes9x", *window.get(), true);
    auto scrolled = Gtk::manage(new Gtk::ScrolledWindow());
    scrolled->set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scrolled->set_shadow_type(Gtk::SHADOW_IN);
    auto view = Gtk::manage(new Gtk::TextView());
    view->set_editable(false);
    view->set_left_margin(4);
    view->set_right_margin(4);
    view->get_buffer()->set_text(S9xAboutText());
    scrolled->add(*view);
    dialog.get_content_area()->set_border_width(6);
    dialog.get_content_area()->pack_start(*scrolled, true, true);
    dialog.add_button(_("OK"), Gtk::RESPONSE_OK);
    dialog.set_default_size(560, 380);
    dialog.show_all();
    dialog.run();
}

void Snes9xWindow::show_rom_info()
{
const char *markup = _(R"(<b>Information for %s</b>

<i>Name:</i> %s
<i>Speed:</i> %02X/%s
<i>Map:</i> %s
<i>Type:</i> %02x
<i>Contents:</i> %s
<i>ROM Size:</i> %s
<i>Calculated Size:</i> %d
<i>SRAM Size:</i> %s
<i>Header Checksum:</i> %04X
<i>Checksum Complement:</i> %04X
<i>Actual Checksum:</i> %04X
<i>Video:</i> %s
<i>CRC32:</i> %08X
<i>Revision:</i> %s
<b><i>%s%s</i></b>)");
    char output[2048];

    snprintf(output, 2048, markup,
             Memory.ROMFilename.c_str(),
             Glib::convert(Memory.ROMName, "utf8", "shift-jis").c_str(),
             Memory.ROMSpeed,
             ((Memory.ROMSpeed & 0x10) != 0) ? "FastROM" : "SlowROM",
             (Memory.HiROM) ? "HiROM" : "LoROM",
             Memory.ROMType,
             Memory.KartContents(),
             Memory.Size(),
             Memory.CalculatedSize / 0x20000,
             Memory.StaticRAMSize(),
             Memory.ROMChecksum,
             Memory.ROMComplementChecksum,
             Memory.CalculatedChecksum,
             (Memory.ROMRegion > 12 || Memory.ROMRegion < 2) ? "NTSC 60Hz" : "PAL 50Hz",
             Memory.ROMCRC32,
             Memory.Revision(),
             (Settings.IsPatched) ? _("\n\nThis ROM has been auto-patched with ") : (Memory.ROMChecksum != Memory.CalculatedChecksum) ? _("\n\nThis ROM has been modified or damaged") : "",
             Settings.IsPatched == 1 ? "IPS" : Settings.IsPatched == 2 ? "BPS" : Settings.IsPatched == 3 ? "UPS" : "");

    std::string str_output(output);

    for (size_t i = 0; i < str_output.length(); i++)
    {
        if (str_output[i] == '&')
            str_output.insert(i + 1, "amp;");
    }

    pause_from_focus_change();

    auto dialog = Gtk::MessageDialog(*window.get(), str_output, true, Gtk::MESSAGE_OTHER, Gtk::BUTTONS_CLOSE, true);
    dialog.set_title(_("File Information"));
    dialog.run();

    unpause_from_focus_change();
}

/* win32's Video->Color Correction dialog: an accurate-SNES-colors toggle plus
 * optional gamma/contrast/saturation adjustments. Values apply on OK. */
void Snes9xWindow::show_color_correction_dialog()
{
    const int RESPONSE_DEFAULTS = 1;

    pause_from_focus_change();

    Gtk::Dialog dialog(_("Color Correction"), *window.get(), true);
    dialog.add_button(_("Defaults"), RESPONSE_DEFAULTS);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_OK"), Gtk::RESPONSE_OK);
    dialog.set_default_response(Gtk::RESPONSE_OK);

    auto vbox = Gtk::manage(new Gtk::VBox);
    vbox->set_spacing(6);
    vbox->set_border_width(12);

    /* Correction means whichever screen is being emulated, so the checkbox
     * says which one it stands for: a Game Boy game rendering in color gets
     * the Game Boy Color LCD curve, everything else the SNES one, SGB sessions
     * included, since there the SNES draws the picture. It greys out when
     * there is no screen to model -- nothing loaded, or a Game Boy picture in
     * plain shades. */
    const char *system = S9xColorCorrectionSystem(config->rom_loaded);
    std::string correction_label =
        !system ? std::string(_("Enable color correction"))
        : !strcmp(system, "GBC") ? std::string(_("Enable color correction (GBC LCD colors)"))
        : std::string(_("Enable color correction (accurate SNES colors)"));
    auto correction_check = Gtk::manage(new Gtk::CheckButton(correction_label));
    correction_check->set_active(Settings.ColorCorrection);
    correction_check->set_sensitive(system != nullptr);
    vbox->pack_start(*correction_check, Gtk::PACK_SHRINK);

    auto frame = Gtk::manage(new Gtk::Frame(_("Adjustments")));
    auto grid = Gtk::manage(new Gtk::Grid);
    grid->set_row_spacing(6);
    grid->set_column_spacing(12);
    grid->set_border_width(12);

    auto adjustments_check = Gtk::manage(new Gtk::CheckButton(_("Apply adjustments")));
    adjustments_check->set_active(Settings.AdjustmentsEnabled);
    grid->attach(*adjustments_check, 0, 0, 2, 1);

    const std::pair<const char *, int> rows[] = {
        { _("Gamma:"), Settings.Gamma },
        { _("Contrast:"), Settings.Contrast },
        { _("Saturation:"), Settings.Saturation },
    };

    std::array<Gtk::Scale *, 3> scales{};
    for (int i = 0; i < 3; i++)
    {
        auto label = Gtk::manage(new Gtk::Label(rows[i].first));
        label->set_halign(Gtk::ALIGN_END);

        auto scale = Gtk::manage(new Gtk::Scale(
            Gtk::Adjustment::create(rows[i].second, -100.0, 100.0, 1.0, 10.0, 0.0)));
        scale->set_digits(0);
        scale->set_value_pos(Gtk::POS_RIGHT);
        scale->set_size_request(300, -1);
        scale->set_hexpand(true);
        scale->add_mark(0.0, Gtk::POS_BOTTOM, "");
        scale->signal_format_value().connect([](double value) -> Glib::ustring {
            int v = (int)value;
            return (v > 0 ? "+" : "") + std::to_string(v);
        });
        scales[i] = scale;

        grid->attach(*label, 0, i + 1, 1, 1);
        grid->attach(*scale, 1, i + 1, 1, 1);
    }

    // Sliders mean nothing until "Apply adjustments" is on, as on win32.
    auto sync_sensitive = [adjustments_check, scales] {
        for (auto *scale : scales)
            scale->set_sensitive(adjustments_check->get_active());
    };
    adjustments_check->signal_toggled().connect(sync_sensitive);
    sync_sensitive();

    frame->add(*grid);
    vbox->pack_start(*frame, Gtk::PACK_SHRINK);

    dialog.get_content_area()->pack_start(*vbox, Gtk::PACK_EXPAND_WIDGET);
    dialog.show_all();

    int result;
    while ((result = dialog.run()) == RESPONSE_DEFAULTS)
    {
        correction_check->set_active(false);
        adjustments_check->set_active(false);
        for (auto *scale : scales)
            scale->set_value(0.0);
    }

    if (result == Gtk::RESPONSE_OK)
    {
        Settings.ColorCorrection = correction_check->get_active();
        Settings.AdjustmentsEnabled = adjustments_check->get_active();
        Settings.Gamma = (int)scales[0]->get_value();
        Settings.Contrast = (int)scales[1]->get_value();
        Settings.Saturation = (int)scales[2]->get_value();
        // The palette tables bake these in; rebuild them so the change shows.
        if (config->rom_loaded)
            S9xFixColourBrightness();
    }

    unpause_from_focus_change();
}

void Snes9xWindow::configure_widgets()
{
    auto enable_when_rom_loaded = {
        "continue_item",
        "pause_item",
        "reset_item",
        "load_state_item",
        "save_state_item",
        "save_state_preview_item",
        "load_state_preview_item",
        "save_other_item",
        "save_spc_item",
        "save_screenshot_item",
        "save_sram_item",
        "hard_reset_item",
        "record_movie_item",
        "stop_recording_item",
        "open_movie_item",
        "jump_to_frame_item",
        "avi_recording_item",
        "rom_info_item",
        "run_ahead_item"
    };
    for (auto &widget : enable_when_rom_loaded)
        enable_widget(widget, config->rom_loaded);

    /* Only BS-X and Sufami-style multicarts carry a memory pack; this is the
     * same test CMemory::SaveMPAK makes before it agrees to write one. */
    const bool has_memory_pack = Settings.BS || (Multi.cartSizeB && Multi.cartType == 3);
    enable_widget("save_mempack_item", config->rom_loaded && has_memory_pack);

#ifdef RETROACHIEVEMENTS_SUPPORT
    // The achievement list only makes sense with a game loaded and a user
    // logged in (win32 gates it on a running game); View Profile needs a login.
    enable_widget("ra_achievement_list_item", config->rom_loaded && RA_IsLoggedIn());
    enable_widget("ra_view_profile_item", RA_IsLoggedIn());
#endif

    enable_widget("sync_clients_item",
                  config->rom_loaded &&
                      Settings.NetPlay &&
                      Settings.NetPlayServer);

    // Without a cartridge the BIOS opened is the console: no model to choose.
    const bool gb_loaded = (Settings.GBRomPath[0] != '\0') && !S9xNoCartActive();
    show_widget("bios_item", gb_loaded);
    show_widget("bios_separator", gb_loaded);
    if (gb_loaded)
    {
        // Check the chosen console, not the one that ended up running: this is a
        // saved preference, and one whose BIOS has gone missing stays checked
        // but greyed, so the menu says what was picked and that it cannot be
        // honoured. Refreshed with the rest of the widgets, so a BIOS that
        // appears mid-session shows up on the next load rather than at once.
        const uint8_t policy = S9xNormalizeGBBootPolicy(Settings.GBBootPolicy);
        const std::string missing      = _(" (Missing BIOS)");
        const std::string experimental = _(" (Experimental)");
        const std::string unsupported  = _(" (game not supported)");
        for (int n = 0; n < S9xGBBootPolicyMenuCount; n++)
        {
            const int i = S9xGBBootPolicyMenuOrder[n];
            const S9xGBPolicyBlock why =
                S9xGBBootPolicyBlocked(i, Settings.GBRomPath);
            const bool have = (why == S9X_GBPOLICY_OK);
            auto item = get_object<Gtk::RadioMenuItem>(bios_policy_item_name(i));
            item->set_sensitive(have);

            // Say why it is greyed, on the item. Taken off the current label
            // rather than a cached original, so a retranslation still lands on
            // the base.
            std::string base = item->get_label();
            for (const std::string *tail : { &missing, &experimental, &unsupported })
                if (base.size() > tail->size() &&
                    base.compare(base.size() - tail->size(), tail->size(), *tail) == 0)
                    base.erase(base.size() - tail->size());
            // A cart that cannot use the entry outranks a missing BIOS, which
            // installing would not cure. The experimental tag yields to both
            // rather than stacking.
            item->set_label(why == S9X_GBPOLICY_CART    ? base + unsupported :
                            why == S9X_GBPOLICY_NO_BIOS ? base + missing :
                            i == S9X_GBBOOT_SGBC        ? base + experimental : base);
        }
        refreshing_bios_menu = true;
        get_object<Gtk::RadioMenuItem>(bios_policy_item_name(policy))->set_active(true);
        if (cgb_revision_items[0])
        {
            cgb_revision_items[Settings.GBCgbRevision == 1 || Settings.GBCgbRevision == 2 ? Settings.GBCgbRevision : 0]
                ->set_active(true);
            dmg_revision_items[Settings.GBDmgRevision == 1 ? 1 : 0]->set_active(true);
        }
        refreshing_bios_menu = false;
    }

    // Emulation -> Real Time Clock: only for a cart with a clock (MBC3, MBC30, HuC3, TAMA5).
    const bool rtc_cart = gb_loaded && S9xSGBCartHasClock();
    show_widget("rtc_item", rtc_cart);
    if (rtc_cart)
    {
        refreshing_rtc_menu = true;
        get_object<Gtk::RadioMenuItem>(Settings.GBRTCSeparate ? "rtc_file_item" : "rtc_sav_item")->set_active(true);
        refreshing_rtc_menu = false;
    }

    // Koei Voicer-kun audio CD: only offered while a supported game is loaded,
    // mirroring win32. Attach/eject toggle on whether a disc is mounted.
    const bool voicekun_supported = config->rom_loaded && S9xVoiceKunGameSupported();
    show_widget("voicekun_item", voicekun_supported);
    if (voicekun_supported)
    {
        const bool attached = S9xVoiceKunAttached();
        enable_widget("voicekun_attach_item", !attached);
        enable_widget("voicekun_detach_item", attached);
    }

    // Super Disc drive: only offered while its BIOS cart is loaded, and one
    // disc at a time.
    const bool superdisc = config->rom_loaded && Settings.SuperDisc;
    show_widget("superdisc_item", superdisc);
    if (superdisc)
    {
        enable_widget("superdisc_insert_item", !S9xSuperDiscHasDisc());
        enable_widget("superdisc_eject_item", S9xSuperDiscHasDisc());
    }

    if (config->default_esc_behavior != ESC_TOGGLE_MENUBAR)
    {
        enable_widget("fullscreen_item", config->rom_loaded);

        config->ui_visible = true;

        show_widget("menubar", !config->fullscreen);
        show_widget("hide_ui", false);
        show_widget("hide_ui_separator", false);
    }
    else
    {
        enable_widget("fullscreen_item", true);

        show_widget("hide_ui", true);
        show_widget("hide_ui_separator", true);
        show_widget("menubar", config->ui_visible);
    }

    propagate_pause_state();
    update_controller_option_menu();

    if (config->rom_loaded && !Settings.Paused)
        hide_mouse_cursor();
    else
        show_mouse_cursor();

    if (config->rom_loaded)
        window->set_title(rom_title());
    else
    {
        window->set_title("SuperSnes9x " VERSION_DISPLAY);
    }
}

void Snes9xWindow::set_mouseable_area(int x, int y, int width, int height)
{
    mouse_region_x = x;
    mouse_region_y = y;
    mouse_region_width = width;
    mouse_region_height = height;
}

void Snes9xWindow::reset_screensaver()
{
    if (!focused)
        return;

    GdkDisplay *gdk_display = window->get_display()->gobj();

#ifdef GDK_WINDOWING_X11
    if (is_x11())
    {
        XResetScreenSaver(GDK_DISPLAY_XDISPLAY(gdk_display));
    }
#endif

    config->screensaver_needs_reset = false;
}

void Snes9xWindow::toggle_fullscreen_mode()
{
    if (config->fullscreen)
        leave_fullscreen_mode();
    else
        enter_fullscreen_mode();
}

static double XRRGetExactRefreshRate(Display *dpy, Window window)
{
    XRRScreenResources *resources = nullptr;
    XRRCrtcInfo *crtc_info = nullptr;
    int event_base;
    int error_base;
    int version_major;
    int version_minor;
    double refresh_rate = 0.0;

    if (!XRRQueryExtension(dpy, &event_base, &error_base) ||
        !XRRQueryVersion(dpy, &version_major, &version_minor))
    {
        return refresh_rate;
    }

    if (version_minor < 3)
        return refresh_rate;

    resources = XRRGetScreenResourcesCurrent(dpy, window);
    crtc_info = XRRGetCrtcInfo(dpy, resources, resources->crtcs[0]);

    for (int i = 0; i < resources->nmode; i++)
    {
        if (resources->modes[i].id == crtc_info->mode)
        {
            XRRModeInfo *m = &resources->modes[i];

            refresh_rate = (double)m->dotClock / m->hTotal / m->vTotal;
            refresh_rate /= m->modeFlags & RR_DoubleScan ? 2 : 1;
            refresh_rate /= m->modeFlags & RR_ClockDivideBy2 ? 2 : 1;
            refresh_rate *= m->modeFlags & RR_DoubleClock ? 2 : 1;

            break;
        }
    }

    XRRFreeCrtcInfo(crtc_info);
    XRRFreeScreenResources(resources);

    return refresh_rate;
}

double
Snes9xWindow::get_refresh_rate()
{
    double refresh_rate = 0.0;
#if defined GDK_WINDOWING_X11 || defined GDK_WINDOWING_WAYLAND
    GdkDisplay *gdk_display = window->get_display()->gobj();
    GdkWindow *gdk_window = window->get_window()->gobj();
#endif

#ifdef GDK_WINDOWING_X11
    if (is_x11())
    {
        Window xid = gdk_x11_window_get_xid(gdk_window);
        Display *dpy = gdk_x11_display_get_xdisplay(gdk_display);
        refresh_rate = XRRGetExactRefreshRate(dpy, xid);
    }
#endif

#ifdef GDK_WINDOWING_WAYLAND
    if (is_wayland())
    {
        GdkMonitor *monitor = gdk_display_get_monitor_at_window(gdk_display, gdk_window);
        refresh_rate = (double)gdk_monitor_get_refresh_rate(monitor) / 1000.0;
    }
#endif

    if (refresh_rate < 10.0)
    {
        printf("Warning: Couldn't read refresh rate.\n");
        refresh_rate = 60.0;
    }

    return refresh_rate;
}

int Snes9xWindow::get_auto_input_rate()
{
    double refresh_rate = get_refresh_rate();

    if (refresh_rate == 0.0)
        return 0;

    // Try for a close multiple of 60hz
    if (refresh_rate > 119.0 && refresh_rate < 121.0)
        refresh_rate /= 2.0;
    if (refresh_rate > 179.0 && refresh_rate < 181.0)
        refresh_rate /= 3.0;
    if (refresh_rate > 239.0 && refresh_rate < 241.0)
        refresh_rate /= 4.0;

    double new_input_rate = refresh_rate * 32040.0 / 60.09881389744051 + 0.5;

    if (new_input_rate > 32040.0 * 1.05 || new_input_rate < 32040.0 * 0.95)
        new_input_rate = 32040.0;

    return static_cast<int>(new_input_rate);
}


void Snes9xWindow::set_bypass_compositor(bool bypass)
{
#ifdef GDK_WINDOWING_X11
    auto gdk_window = window->get_window()->gobj();
    if (is_x11() && config->default_esc_behavior != ESC_TOGGLE_MENUBAR)
    {
        auto gdk_display = window->get_display()->gobj();
        Display *dpy = gdk_x11_display_get_xdisplay(gdk_display);
        Window window = gdk_x11_window_get_xid(gdk_window);
        uint32 value = bypass;
        Atom net_wm_bypass_compositor = XInternAtom(dpy, "_NET_WM_BYPASS_COMPOSITOR", False);
        XChangeProperty(dpy, window, net_wm_bypass_compositor, XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)&value, 1);
    }
#endif
}

void Snes9xWindow::set_custom_video_mode(bool enable)
{
#ifdef GDK_WINDOWING_X11
    GdkDisplay *gdk_display = window->get_display()->gobj();

    if (!is_x11())
        return;

    Display *dpy = gdk_x11_display_get_xdisplay(gdk_display);

    RRMode id = 0;
    if (enable)
        id = config->xrr_screen_resources->modes[config->xrr_index].id;
    else
        id = config->xrr_crtc_info->mode;

    if (XRRSetCrtcConfig(dpy,
                         config->xrr_screen_resources,
                         config->xrr_screen_resources->crtcs[0],
                         CurrentTime,
                         config->xrr_crtc_info->x,
                         config->xrr_crtc_info->y,
                         id,
                         config->xrr_crtc_info->rotation,
                         &config->xrr_crtc_info->outputs[0],
                         1) != 0)
    {
        config->change_display_resolution = false;
    }

    if (gui_config->auto_input_rate)
    {
        Settings.SoundInputRate = top_level->get_auto_input_rate();
        S9xUpdateDynamicRate(1, 2);
    }
#endif
}

void Snes9xWindow::enter_fullscreen_mode()
{
    bool rom_loaded = config->rom_loaded;

    if (config->fullscreen)
        return;


    config->rom_loaded = false;
    config->fullscreen = true;

    if (config->change_display_resolution)
        set_custom_video_mode(true);

    /* Make sure everything is done synchronously */
    GdkDisplay *gdk_display = window->get_display()->gobj();
    gdk_display_sync(gdk_display);
    // config->fullscreen is already set, so this lifts a Lock Screen Resize --
    // pinned geometry would keep the window at its windowed size.
    apply_resize_lock();
    window->fullscreen();
    gdk_display_sync(gdk_display);
    window->present();

    if (config->auto_vrr)
    {
        autovrr_saved_frameskip = Settings.SkipFrames;
        autovrr_saved_sound_input_rate = Settings.SoundInputRate;
        autovrr_saved_sync_to_vblank = gui_config->sync_to_vblank;
        autovrr_saved_sound_sync = Settings.SoundSync;

        Settings.SoundSync = false;
        Settings.SkipFrames = THROTTLE_TIMER;
        Settings.SoundInputRate = 32040;
        S9xUpdateDynamicRate(1, 2);
        gui_config->sync_to_vblank = true;
        S9xDisplayRefresh();
    }

    set_bypass_compositor(true);
    config->rom_loaded = rom_loaded;

    /* If we're running a game, disable ui when entering fullscreen */
    if (!Settings.Paused && config->rom_loaded)
        config->ui_visible = false;

    configure_widgets();
}

void Snes9xWindow::leave_fullscreen_mode()
{
    bool rom_loaded = config->rom_loaded;

    if (!config->fullscreen)
        return;

    if (config->auto_vrr)
    {
        Settings.SkipFrames = autovrr_saved_frameskip;
        Settings.SoundInputRate = autovrr_saved_sound_input_rate;
        gui_config->sync_to_vblank = autovrr_saved_sync_to_vblank;
        Settings.SoundSync = autovrr_saved_sound_sync;
        S9xUpdateDynamicRate(1, 2);
        S9xDisplayRefresh();
    }

    config->rom_loaded = false;

    if (config->change_display_resolution)
        set_custom_video_mode(false);

    // If the window is covered by a subsurface, for some reason Gtk doesn't
    // send any resize events or do anything to resize the window. So shrink
    // the subsurface's viewport to 2x2 temporarily.
    auto driver = S9xDisplayGetDriver();
    if (driver)
        driver->shrink();

    window->unfullscreen();
    window->show();

    set_bypass_compositor(false);

    config->rom_loaded = rom_loaded;
    config->fullscreen = false;
    configure_widgets();
    window->show();

    if (driver)
        driver->regrow();

    // The window is its own size again, so the lock can go back on it.
    apply_resize_lock();
}

/* Refuse every size but this one, which is how the frame is locked. */
void Snes9xWindow::set_window_size_pin(int width, int height)
{
    Gdk::Geometry geometry = {};
    geometry.min_width = geometry.max_width = width;
    geometry.min_height = geometry.max_height = height;
    window->set_geometry_hints(*window.get(), geometry,
                               Gdk::HINT_MIN_SIZE | Gdk::HINT_MAX_SIZE);
}

void Snes9xWindow::resize_viewport(int width, int height)
{
    auto menubar = get_object<Gtk::MenuBar>("menubar");
    if (menubar->get_visible())
        height += menubar->get_height();

    /* Lock Screen Resize pins the frame with geometry hints, which the window
     * manager applies to a programmatic resize too, so move the pin to the new
     * size before asking for it. */
    if (config->lock_screen_resize && !config->fullscreen)
        set_window_size_pin(width, height);

    resize(width, height);
}

/* Always on Top. X11 window managers honour this; Wayland compositors decide
 * the stacking order themselves and mostly ignore it. */
void Snes9xWindow::apply_always_on_top()
{
    window->set_keep_above(config->always_on_top);
    S9xToolWindowsUpdateOwners();   // tools stay above it while it is
}

/* Lock Screen Resize. The frame is pinned with min == max geometry hints
 * rather than gtk_window_set_resizable(), which would also hand the window's
 * size over to whatever its contents ask for. Only the mouse loses the ability
 * to resize: resize_viewport() moves the pin, and fullscreen lifts it.
 *
 * The size to pin comes from the config rather than from the window, which
 * still reports the old one right after a resize request or a fullscreen exit;
 * draw() keeps that pair at whatever size the window last had while windowed.
 */
void Snes9xWindow::apply_resize_lock()
{
    if (config->lock_screen_resize && !config->fullscreen)
    {
        set_window_size_pin(config->window_width, config->window_height);
        return;
    }

    Gdk::Geometry geometry = {};
    geometry.min_width = geometry.min_height = 1;
    geometry.max_width = geometry.max_height = G_MAXINT;
    window->set_geometry_hints(*window.get(), geometry,
                               Gdk::HINT_MIN_SIZE | Gdk::HINT_MAX_SIZE);
}

void Snes9xWindow::hide_mouse_cursor()
{
    auto blank = Gdk::Cursor::create(Gdk::BLANK_CURSOR);
    drawing_area->get_window()->set_cursor(blank);
    config->pointer_is_visible = false;
}

void Snes9xWindow::show_mouse_cursor()
{
    auto left_ptr = Gdk::Cursor::create(Gdk::LEFT_PTR);
    drawing_area->get_window()->set_cursor(left_ptr);
    config->pointer_is_visible = true;
}

void Snes9xWindow::center_mouse()
{
    int x;
    int y;

    window->get_window()->get_origin(x, y);
    int half_w = window->get_width() / 2;
    int half_h = window->get_height() / 2;

    gdk_mouse_x = x + half_w;
    gdk_mouse_y = y + half_h;

    window->get_display()->get_default_seat()->get_pointer()->warp(window->get_screen(), gdk_mouse_x, gdk_mouse_y);
}

void Snes9xWindow::set_gb_boot_policy(int policy)
{
    // Same gates the menu shows: nothing to switch with no Game Boy content
    // loaded, and nothing to switch to when the console has no BIOS installed.
    if (!Settings.GBRomPath[0] || S9xNoCartActive() || Settings.GBBootPolicy == (uint8_t) policy)
        return;
    if (!S9xGBBootPolicyAvailable(policy, Settings.GBRomPath))
        return;

    Settings.GBBootPolicy = (uint8_t) policy;
    try_open_rom(std::string(Settings.GBRomPath));
}

void Snes9xWindow::open_bios_manager()
{
    S9xGtkBiosManagerDialog(window.get());
}

// Emulation -> Real Time Clock -> Settings: the PC's clock, or (RTC off) a date and time
// picked to stand in for it, kept as Unix seconds and shown in local time.
void Snes9xWindow::open_rtc_settings()
{
    pause_from_focus_change();

    Gtk::Dialog dialog(_("RTC Settings"), *window.get(), true);
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_OK"), Gtk::RESPONSE_OK);
    dialog.set_default_response(Gtk::RESPONSE_OK);

    auto vbox = Gtk::manage(new Gtk::VBox);
    vbox->set_spacing(6);
    vbox->set_border_width(12);

    auto on_check = Gtk::manage(new Gtk::CheckButton(_("RTC _on: the cart's clock follows the PC's clock"), true));
    on_check->set_active(!Settings.GBRTCOff);
    vbox->pack_start(*on_check, Gtk::PACK_SHRINK);

    time_t picked = Settings.GBRTCTime ? (time_t)Settings.GBRTCTime : time(nullptr);
    struct tm local = {};
    localtime_r(&picked, &local);

    auto frame = Gtk::manage(new Gtk::Frame(_("Date")));
    auto grid = Gtk::manage(new Gtk::Grid);
    grid->set_row_spacing(6);
    grid->set_column_spacing(6);
    grid->set_border_width(12);

    auto calendar = Gtk::manage(new Gtk::Calendar);
    calendar->select_month(local.tm_mon, local.tm_year + 1900);
    calendar->select_day(local.tm_mday);
    grid->attach(*calendar, 0, 0, 6, 1);

    auto time_label = Gtk::manage(new Gtk::Label(_("Time:")));
    time_label->set_halign(Gtk::ALIGN_END);
    grid->attach(*time_label, 0, 1, 1, 1);

    const int start[3] = { local.tm_hour, local.tm_min, local.tm_sec };
    const int top[3]   = { 23, 59, 59 };
    std::array<Gtk::SpinButton *, 3> hms{};
    for (int i = 0; i < 3; i++)
    {
        auto spin = Gtk::manage(new Gtk::SpinButton(
            Gtk::Adjustment::create(start[i], 0.0, top[i], 1.0, 10.0, 0.0)));
        spin->set_numeric(true);
        spin->set_wrap(true);
        // Two digits, as a clock shows them.
        spin->signal_output().connect([spin] {
            spin->set_text(fmt::format("{:02}", spin->get_value_as_int()));
            return true;
        });
        hms[i] = spin;
        grid->attach(*spin, 1 + i * 2, 1, 1, 1);
        if (i < 2)
            grid->attach(*Gtk::manage(new Gtk::Label(":")), 2 + i * 2, 1, 1, 1);
    }

    frame->add(*grid);
    vbox->pack_start(*frame, Gtk::PACK_SHRINK);

    auto note = Gtk::manage(new Gtk::Label(
        _("With the RTC off, this date and time stand in for the PC's clock: "
          "the game's clock runs only while it plays, and moving the date forward "
          "runs it forward the next time the game loads.")));
    note->set_line_wrap(true);
    note->set_max_width_chars(50);
    note->set_halign(Gtk::ALIGN_START);
    vbox->pack_start(*note, Gtk::PACK_SHRINK);

    auto huc3_label = Gtk::manage(new Gtk::Label(_("_HuC-3 clock format (Robopon, Pocket Family):"), true));
    huc3_label->set_halign(Gtk::ALIGN_START);
    // By size; the id is the format's number in Settings.GBRTCHuC3Format.
    auto huc3 = Gtk::manage(new Gtk::ComboBoxText);
    huc3->append("1", _("17 bytes (BGB, SameBoy compatible)"));
    huc3->append("0", _("24 bytes (VBA-M compatible)"));
    huc3->append("2", _("136 bytes (mGBA compatible)"));
    if (!huc3->set_active_id(std::to_string(Settings.GBRTCHuC3Format)))
        huc3->set_active_id("0");
    huc3_label->set_mnemonic_widget(*huc3);
    vbox->pack_start(*huc3_label, Gtk::PACK_SHRINK);
    vbox->pack_start(*huc3, Gtk::PACK_SHRINK);
    auto huc3_note = Gtk::manage(new Gtk::Label(
        _("Any of these loads here. Each emulator reads only its own: "
          "BGB and mGBA then keep just the RAM, and VBA-M won't load the save.")));
    huc3_note->set_line_wrap(true);
    huc3_note->set_max_width_chars(50);
    huc3_note->set_halign(Gtk::ALIGN_START);
    vbox->pack_start(*huc3_note, Gtk::PACK_SHRINK);

    // The pickers only matter with the RTC off.
    auto sync_sensitive = [on_check, frame] {
        frame->set_sensitive(!on_check->get_active());
    };
    on_check->signal_toggled().connect(sync_sensitive);
    sync_sensitive();

    dialog.get_content_area()->pack_start(*vbox, Gtk::PACK_EXPAND_WIDGET);
    dialog.show_all();

    if (dialog.run() == Gtk::RESPONSE_OK)
    {
        guint year, month, day;
        calendar->get_date(year, month, day);
        // From 1997, when the first RTC carts came out, to where 32-bit Unix
        // seconds end.
        year = std::clamp(year, 1997u, 2105u);

        struct tm t = {};
        t.tm_year  = (int)year - 1900;
        t.tm_mon   = (int)month;
        t.tm_mday  = (int)day;
        t.tm_hour  = hms[0]->get_value_as_int();
        t.tm_min   = hms[1]->get_value_as_int();
        t.tm_sec   = hms[2]->get_value_as_int();
        t.tm_isdst = -1;
        const time_t secs = mktime(&t);

        Settings.GBRTCOff  = !on_check->get_active();
        Settings.GBRTCTime = secs > 0 ? (uint32)secs : 0;
        Settings.GBRTCHuC3Format = (uint8)std::stoi(huc3->get_active_id().raw());
        S9xSetInfoString(Settings.GBRTCOff ? _("RTC off: the picked date and time stand in for the PC's clock")
                                           : _("RTC on: the PC's clock"));
    }

    unpause_from_focus_change();
}

// Load the running game from its file(s) again, the way File -> Load Game or
// Load MultiCart did, for what only a load reads: the BIOS Manager's paths.
bool Snes9xWindow::reload_loaded_game()
{
    if (Settings.GBRomPath[0])
        return try_open_rom(std::string(Settings.GBRomPath));

    // Only a two-file load fills slot B's name; a cart the loader paired with
    // its BIOS has just A, and reloads as a single file.
    if (Multi.fileNameB[0])
    {
        snprintf(Settings.CartAName, sizeof Settings.CartAName, "%s", Multi.fileNameA);
        snprintf(Settings.CartBName, sizeof Settings.CartBName, "%s", Multi.fileNameB);
        Settings.Multi = true;
        pause_from_focus_change();
        const bool ok = (S9xOpenROM(nullptr) == 0);
        unpause_from_focus_change();
        return ok;
    }

    if (Memory.ROMFilename.empty())
        return false;
    return try_open_rom(Memory.ROMFilename);
}

void Snes9xWindow::toggle_grab_mouse()
{
    if ((!mouse_grabbed && !S9xIsMousePluggedIn()) || !config->rom_loaded)
        return;

    auto seat = window->get_display()->get_default_seat();
    if (!mouse_grabbed)
        seat->grab(window->get_window(), Gdk::SEAT_CAPABILITY_ALL_POINTING, true, Gdk::Cursor::create(Gdk::BLANK_CURSOR));
    else
        seat->ungrab();

    S9xReportPointer(BINDING_MOUSE_POINTER, 0, 0);
    snes_mouse_x = 0.0;
    snes_mouse_y = 0.0;
    mouse_grabbed = !mouse_grabbed;
    if (mouse_grabbed)
        center_mouse();
}

void Snes9xWindow::show()
{
    window->show();
    configure_widgets();

    if (!recent_menu)
    {
        auto manager = Gtk::RecentManager::get_default();
        recent_menu = new Gtk::RecentChooserMenu(manager);

        auto filter = Gtk::RecentFilter::create();
        filter->add_group("cartridge");
        recent_menu->add_filter(filter);
        recent_menu->set_local_only();
        recent_menu->set_show_icons(false);
        recent_menu->set_sort_type(Gtk::RECENT_SORT_MRU);
        get_object<Gtk::MenuItem>("open_recent_item")->set_submenu(*recent_menu);
        recent_menu->signal_item_activated().connect([&] {
            try_open_rom(Glib::filename_from_uri(recent_menu->get_current_uri()));
        });

        recent_menu->show();

        auto clear_recent = get_object<Gtk::MenuItem>("clear_recent_items");
        clear_recent->signal_activate().connect([] {
            auto manager = Gtk::RecentManager::get_default();
            auto items = manager->get_items();
            for (auto &i : items)
            {
                auto groups = i->get_groups();
                if (groups.end() != std::find_if(groups.begin(), groups.end(), [](Glib::ustring &name) -> bool { return name == "cartridge"; }))
                    manager->remove_item(i->get_uri());
            }
        });
    }
}

void Snes9xWindow::propagate_pause_state()
{
    int oldpause = Settings.Paused;

    Settings.Paused = (sys_pause || user_pause || !(config->rom_loaded));

    if (Settings.Paused != oldpause)
    {
        if (!is_paused())
        {
            S9xSoundStart();
            if (config->rom_loaded)
                enable_widget("pause_item", true);
        }
        else
        {
            S9xSoundStop();
            enable_widget("pause_item", false);
        }

        configure_widgets();
    }
}

void Snes9xWindow::toggle_ui()
{
    config->ui_visible = !config->ui_visible;
    configure_widgets();
}

/* gui_[un]pause Handles when system needs to pause the emulator */
void Snes9xWindow::pause_from_focus_change()
{
    sys_pause += config->modal_dialogs;
    propagate_pause_state();
}

void Snes9xWindow::unpause_from_focus_change()
{
    if (--sys_pause < 0)
        sys_pause = 0;
    propagate_pause_state();
}

/* client_[un]pause Handles when user manually chooses to pause */
void Snes9xWindow::pause_from_user()
{
    user_pause = true;
    propagate_pause_state();
}

void Snes9xWindow::unpause_from_user()
{
    user_pause = false;
    propagate_pause_state();
}

bool Snes9xWindow::is_paused()
{
    if (user_pause || sys_pause || Settings.Paused || !(config->rom_loaded))
        return true;

    return false;
}

void Snes9xWindow::set_accelerator_to_binding(Gtk::MenuItem *item, const char *binding)
{
    Binding bin;

    if (!strcmp(binding, "Escape Key"))
    {
        bin = Binding(GDK_Escape, false, false, false);
    }
    else
    {
        bin = S9xGetBindingByName(binding);
    }

    if (!(bin.is_key()))
        return;

    AcceleratorEntry entry{};
    entry.item = item;
    entry.key = bin.get_key();
    entry.modifiers = bin.get_gdk_modifiers();

    item->add_accelerator("activate", accel_group, entry.key, entry.modifiers, Gtk::ACCEL_VISIBLE);
    accelerators.push_back(entry);
}

void Snes9xWindow::set_accelerator_to_binding(const char *name, const char *binding)
{
    set_accelerator_to_binding(get_object<Gtk::MenuItem>(name).get(), binding);
}

/* Populates File->Save State and File->Load State with a submenu per bank,
 * each holding one item per slot, mirroring the win32 layout. */
void Snes9xWindow::build_state_menus()
{
    auto save_menu = get_object<Gtk::Menu>("save_state_item_menu");
    auto load_menu = get_object<Gtk::Menu>("load_state_item_menu");

    for (int bank = 0; bank < NUM_SAVE_BANKS; bank++)
    {
        auto bank_label = fmt::format(fmt::runtime(_("Bank #_{}")), bank);

        auto save_bank_item = Gtk::manage(new Gtk::MenuItem(bank_label, true));
        auto load_bank_item = Gtk::manage(new Gtk::MenuItem(bank_label, true));
        auto save_bank_menu = Gtk::manage(new Gtk::Menu());
        auto load_bank_menu = Gtk::manage(new Gtk::Menu());

        for (int slot = 0; slot < SAVE_SLOTS_PER_BANK; slot++)
        {
            int index = bank * SAVE_SLOTS_PER_BANK + slot;
            auto slot_label = fmt::format(fmt::runtime(_("Slot #_{}")), slot);

            auto save_item = Gtk::manage(new Gtk::MenuItem(slot_label, true));
            save_item->signal_activate().connect([index] {
                S9xQuickSaveSlot(index);
            });
            save_bank_menu->append(*save_item);
            save_state_items[index] = save_item;

            auto load_item = Gtk::manage(new Gtk::MenuItem(slot_label, true));
            load_item->signal_activate().connect([index] {
#ifdef RETROACHIEVEMENTS_SUPPORT
                if (!RA_WarnDisableHardcore(_("Loading save states")))
                    return;
#endif
                S9xQuickLoadSlot(index);
            });
            load_bank_menu->append(*load_item);
            load_state_items[index] = load_item;
        }

        save_bank_item->set_submenu(*save_bank_menu);
        load_bank_item->set_submenu(*load_bank_menu);

        /* Insert ahead of the separator and the "…File…" items from the .ui. */
        save_menu->insert(*save_bank_item, bank);
        load_menu->insert(*load_bank_item, bank);
    }

    save_menu->show_all();
    load_menu->show_all();
}

void Snes9xWindow::update_accelerators()
{
    if (!accel_group)
    {
        accel_group = Gtk::AccelGroup::create();
        window->add_accel_group(accel_group);
    }

    for (auto &entry : accelerators)
    {
        entry.item->remove_accelerator(accel_group, entry.key, entry.modifiers);
    }
    accelerators.clear();

    /* A plain struct array rather than std::initializer_list<const char *[2]>:
     * GCC 11 (Ubuntu 22.04, the AppImage baseline) cannot brace-initialize
     * array elements inside an initializer_list. */
    struct AcceleratorBinding
    {
        const char *accelerator;
        const char *binding;
    };
    const AcceleratorBinding pairs[] =
    {
        { "fullscreen_item", "GTK_fullscreen" },
        { "reset_item", "SoftReset" },
        { "pause_item", "GTK_pause" },
        { "save_state_preview_item", "GTK_state_dialog_save" },
        { "load_state_preview_item", "GTK_state_dialog_load" },
        { "from_file1", "GTK_state_file_load" },
        { "to_file1", "GTK_state_file_save" },
        { "save_spc_item", "GTK_save_spc" },
        { "save_screenshot_item", "Screenshot" },
        { "open_rom_item", "GTK_open_rom" },
        { "record_movie_item", "BeginRecordingMovie" },
        { "open_movie_item", "LoadMovie" },
        { "stop_recording_item", "EndRecordingMovie" },
        { "jump_to_frame_item", "GTK_seek_to_frame" },
        { "reset_item", "SoftReset" },
        { "hard_reset_item", "Reset" },
        { "exit_item", "GTK_quit" },
        { "show_input_item", "GTK_show_input" },
        { "view_3d_enable_item", "GTK_3d_enable" },
        { "view_3d_osd_item", "GTK_3d_osd" },
        { "view_3d_reset_item", "GTK_3d_reset" },
        // Special UI assignment
        { "hide_ui", "Escape Key" }
    };

    for (auto &[accelerator, binding_name] : pairs) {
        set_accelerator_to_binding(accelerator, binding_name);
    }

    /* The numbered quick save/load hotkeys act on the current bank, so show
     * them on that bank's slot items only. */
    for (int slot = 0; slot < SAVE_SLOTS_PER_BANK; slot++)
    {
        int index = config->current_save_bank * SAVE_SLOTS_PER_BANK + slot;
        auto save_binding = fmt::format("QuickSave{:03d}", slot);
        auto load_binding = fmt::format("QuickLoad{:03d}", slot);

        set_accelerator_to_binding(save_state_items[index], save_binding.c_str());
        set_accelerator_to_binding(load_state_items[index], load_binding.c_str());
    }
}

/* Multiples of the loaded content's own picture, so a Game Boy cart gets
 * 160x144 steps rather than the SNES's, in the shape S9xGetAspect holds that
 * content to -- so a window sized from Change Size has no bars. */
void Snes9xWindow::size_for_multiple(int factor, int *width, int *height)
{
    int content_height;
    S9xGetContentSize(config->overscan, nullptr, &content_height);

    *height = content_height * factor;
    *width = *height * S9xGetAspect() + 0.5;
}

void Snes9xWindow::resize_to_multiple(int factor)
{
    int w, h;
    size_for_multiple(factor, &w, &h);

    resize_viewport(w, h);
}

/* Which Change Size the window currently has, or 0 for none of them. Measured
 * off the window rather than remembered, so dragging the frame to any other
 * size, or loading content whose picture is a different size, simply leaves
 * none ticked. */
int Snes9xWindow::current_size_multiple()
{
    if (config->fullscreen)
        return 0;

    auto menubar = get_object<Gtk::MenuBar>("menubar");
    int chrome = menubar->get_visible() ? menubar->get_height() : 0;

    for (int factor = 1; factor <= 10; factor++)
    {
        int w, h;
        size_for_multiple(factor, &w, &h);

        /* A window manager may be a pixel off what it was asked for. */
        if (abs(window->get_width() - w) <= 1 &&
            abs(window->get_height() - (h + chrome)) <= 1)
            return factor;
    }

    return 0;
}

cairo_t *Snes9xWindow::get_cairo()
{
    if (cr)
        return cr;

    auto allocation = drawing_area->get_allocation();

    Cairo::RectangleInt rect = { 0, 0, allocation.get_width(), allocation.get_height() };
    gdk_drawing_context = drawing_area->get_window()->begin_draw_frame(Cairo::Region::create(rect));
    cr = gdk_drawing_context->get_cairo_context()->cobj();

    cairo_owned = true;
    return cr;
}

void Snes9xWindow::release_cairo()
{
    if (cairo_owned)
    {
        drawing_area->get_window()->end_draw_frame(gdk_drawing_context);
        gdk_drawing_context.clear();
        cairo_owned = false;
        cr = nullptr;
    }
}
