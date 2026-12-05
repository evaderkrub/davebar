# SDL 3.2.28 pumps focus messages while creating a Win32 window. At that
# point the new window is already in the list but has no native handle yet.
set(file "${SDL_SOURCE}/src/video/windows/SDL_windowsclipboard.c")
file(READ "${file}" source)
set(original [=[    if (_this->windows) {
        hwnd = _this->windows->internal->hwnd;
    }]=])
set(fixed [=[    // DaveBar local fix: use a fully initialized clipboard owner.
    for (SDL_Window *window = _this->windows; window; window = window->next) {
        if (!window->is_destroying && window->internal && window->internal->hwnd) {
            hwnd = window->internal->hwnd;
            break;
        }
    }]=])
string(FIND "${source}" "${original}" pos)
if(NOT pos EQUAL -1)
  string(REPLACE "${original}" "${fixed}" source "${source}")
  file(WRITE "${file}" "${source}")
else()
  string(FIND "${source}" "${fixed}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "Review the SDL clipboard fix for this version of SDL.")
  endif()
endif()
