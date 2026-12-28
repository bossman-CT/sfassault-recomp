// Controls > Presets > Keyboard and mouse (issue #297). See keyboard_mouse.cpp.
#pragma once

namespace keyboard_mouse {

// The page's two buttons: the keys and the mouse, and back to the port's own keys. Main thread.
void press();
void own_keys();
// Puts them on Controls > Presets. From a static initializer.
void add_to_menu();

}  // namespace keyboard_mouse
