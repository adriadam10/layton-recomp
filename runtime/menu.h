// The pause menu (Esc, the gamepad's Home button or Select + Start, the touch controls' menu button): saves, clock and
// settings. It pauses the game while open and is drawn over the last frame, with recomp-menu's screens (runtime/menu.cpp);
// what is drawn while the game plays is in runtime/overlay.cpp.
#pragma once
#include <SDL3/SDL.h>

#include <string>

namespace menu {
void init(SDL_Window *window, SDL_Renderer *renderer);
bool is_open();
bool keyboard_open();  // the game's software keyboard is up: the computer's types into it (swkbd.h)
void toggle();
bool handle_event(const SDL_Event &ev);  // true if the menu used the event (the game does not see it)
void update();                           // once per host frame: applies what the menu changed
void draw();                             // after the game screens, before SDL_RenderPresent
}  // namespace menu

namespace overlay {
void init(SDL_Window *window, SDL_Renderer *renderer);
bool keyboard_open();
bool handle_event(const SDL_Event &ev);
bool update();            // true: the game has just asked for its keyboard
void draw(bool paused);
void set_fps(float fps);  // the game's frame rate, for the counter
}  // namespace overlay

// frontend.cpp: what the menu changes
void frontend_set_layout(int layout);
void frontend_set_fullscreen(bool on);
bool frontend_typing();  // the game's own keyboard is up and the host keyboard types into it (profile "keyboard")
void frontend_set_split(bool on);  // separate windows, one per screen
// the program again, or another one in its place: straight into the game, or at its launcher
[[noreturn]] void frontend_restart(const std::string &program = "", bool play = true);
[[noreturn]] void frontend_quit();
