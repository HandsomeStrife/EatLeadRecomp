// eatlead - hides the mouse pointer while the keyboard or a controller is in use and shows it again
// when the mouse moves (eatlead_cursor_logic.h), wherever the game's window shows it: the
// launcher's screens (save picker, shader preparation), the game's menus, PC Settings and gameplay.
// Mouse look is left to the SDK: the pointer stays captured and hidden there. Outside the window
// (windowed mode) the pointer is the desktop's and never hidden.

#pragma once

namespace rex::hid {
class IInputSystem;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::cursor {

// App::OnInit, before the launcher's screens: starts watching the window's keyboard and mouse.
void Init(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input);

// App::OnShutdown.
void Shutdown();

// Any thread: the controller was used (the game's pad read, or a launcher screen's own). Callers
// pass only a change on the pad (PadUse in eatlead_cursor_logic.h), not a pad that is merely held.
void NotePad();

// Any thread, after the port changed the SDK's pointer mode: the SDK shows the pointer when mouse
// look ends, so hide it again straight after if the keyboard or controller was used last.
void Reassert();

// Game thread, every frame: the same check four times a second, for anything else that shows the
// pointer behind the port's back (the SDK's idle timeout changed in PC Settings, a UI block).
void Tick();

}  // namespace eatlead::cursor
