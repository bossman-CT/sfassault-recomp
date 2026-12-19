// The game window's icon on Windows: the exe's own icon (src/sfassault.rc, original art in
// assets/icon/), so the title bar and the taskbar show what Explorer shows.
//
// SDL2 (2.30) gives its window class an icon only when the hint SDL_WINDOWS_INTRESOURCE_ICON
// names an icon resource of the exe; without it the window has Windows' default icon. SDL
// reads the hint when its video starts, and takes a hint nobody set from the environment.
// So a static initializer puts it there before main() runs, unless it is already set. This
// file needs no SDL header, so the headless benchmark, which has no SDL, compiles it too.
// The small icon (title bar) is left to Windows, which takes the 16 px image from the same
// resource.
#ifdef _WIN32
#include <cstdlib>

namespace {

struct Init {
    Init() {
        if (!std::getenv("SDL_WINDOWS_INTRESOURCE_ICON"))
            _putenv_s("SDL_WINDOWS_INTRESOURCE_ICON", "1");  // "1": ICON 1 in sfassault.rc
    }
} s_init;

}  // namespace
#endif
