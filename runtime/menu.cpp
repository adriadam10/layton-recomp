// The pause menu (menu.h): the pages are recomp-menu's and menu_pages.cpp's; here, when it opens, and how a new setting reaches
// the running game.
#include "menu.h"

#include <memory>

#include "audio_iface.h"
#include "frontend.h"
#include "host/host.h"
#include "menu/settings_page.h"
#include "menu_pages.h"
#include "settings.h"

using namespace rmenu;

namespace menu {
namespace {

SDL_Window *win;
SDL_Renderer *ren;
bool open_ = false, changed = false, reload = false;
std::unique_ptr<Host> host;  // made the first time the menu opens: its text takes a moment to rasterise
std::unique_ptr<Menu> pause;
std::unique_ptr<Ini> ini;

// what a player loses is said before it is lost
Row leaving(const char *id, const char *label, std::function<void()> act) {
    return Action(id, T(label), [label, act] { pause->Ask({T(label), T("What the game has not saved is lost."), T(label), "", false, act}); });
}

Page page(const std::string &id) {
    if (id == "settings") {
        Page p = SettingsPage(pages::manifest(), *ini, [] { changed = true; });
        for (Row &r : pages::more_settings(*pause)) p.rows.push_back(std::move(r));
        return p;
    }
    if (!id.empty()) return pages::page(id, *pause, [] { frontend_restart(); });
    Page p;
    p.title = T("Paused");
    p.rows.push_back(Action("play", T("Resume"), [] { toggle(); }));
    for (Row &r : pages::updates(*pause)) p.rows.push_back(std::move(r));
    p.rows.push_back(Link("settings", T("Settings")));
    p.rows.push_back(Link("saves", T("Saves"), pages::last_save()));
    p.rows.push_back(leaving("restart", "Restart the game", [] { frontend_restart(); }));
    const bool launcher = !getenv("RECOMPLAUNCHER") && g_player;
    if (launcher) p.rows.push_back(Apart(leaving("home", "Back to the start", [] { frontend_restart("", false); })));
    Row quit = leaving("quit", "Quit", [] { frontend_quit(); });
    p.rows.push_back(launcher ? quit : Apart(quit));
    return p;
}

// the settings file has a new value: what can change while the game runs does (the language waits for the next start)
void apply() {
    const Settings old = g_settings;
    settings_load();
    const Settings &s = g_settings;
    if (s.layout != old.layout) frontend_set_layout(s.layout);
    if (s.fullscreen != old.fullscreen) frontend_set_fullscreen(s.fullscreen);
    if (s.split != old.split) frontend_set_split(s.split);
    if (s.volume != old.volume) audio::set_volume(s.volume / 100.0f);
}

}  // namespace

void init(SDL_Window *w, SDL_Renderer *r) {
    win = w, ren = r;
    overlay::init(w, r);
}

bool is_open() { return open_; }
bool keyboard_open() { return overlay::keyboard_open(); }

void toggle() {
    open_ = !open_;
    settings_save();
    if (!open_) return;
    const Look look = pages::look();
    if (!host) host = std::make_unique<Host>(win, ren, MakeTheme(look.colours));
    host->Opened();
    ini = std::make_unique<Ini>(pages::settings_file());
    if (!pause) {
        pause = std::make_unique<Menu>(look, Menu::Mode::Paused);
        pause->pages = page;
        pause->on_back = [] { toggle(); };
    }
    pause->Home();
}

bool handle_event(const SDL_Event &ev) {
    if (overlay::handle_event(ev)) return true;
    if (host && (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED)) host->Event(ev);
    if (!open_) {
        if ((ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_ESCAPE) ||
            (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE)) {
            toggle();
            return true;
        }
        return false;
    }
    switch (ev.type) {
    case SDL_EVENT_KEY_DOWN:
        if (ev.key.scancode >= SDL_SCANCODE_F1 && ev.key.scancode <= SDL_SCANCODE_F12) {  // they keep working, and change settings too
            reload = true;
            return false;
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE || ev.gbutton.button == SDL_GAMEPAD_BUTTON_START) toggle();
        return true;  // (the other buttons are read as they are held: rmenu::InputMap)
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (ev.motion.windowID != SDL_GetWindowID(win)) return true;  // the bottom screen's window
        break;
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: break;
    default: host->Event(ev); return false;
    }
    host->Event(ev);
    return true;
}

void update() {
    if (overlay::update() && open_) toggle();  // the game waits for its keyboard: the menu would pause it
    if (changed) apply();
    if (reload && ini) ini->Load();
    changed = reload = false;
}

void draw() {
    int lw, lh;
    SDL_RendererLogicalPresentation mode;
    SDL_GetRenderLogicalPresentation(ren, &lw, &lh, &mode);
    SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    overlay::draw(open_);
    if (open_) host->Frame([](kit::Ui &ui) { pause->Draw(ui); });
    SDL_SetRenderLogicalPresentation(ren, lw, lh, mode);
}

}  // namespace menu
