// 
// Platforms currently supported:
//     - Cocoa
//
// Platforms I hope to support in the future:
//     - Windows
//     - X11
//     - Wayland
//     - Android
//     - iphone
//

#ifndef CEASY_WINDOW2_H
#define CEASY_WINDOW2_H

#include <stdbool.h>

typedef struct czWindow czWindow;

typedef enum czKey {
    CZ_KEY_A = 'A',
    CZ_KEY_B = 'B',
    CZ_KEY_C = 'C',
    CZ_KEY_D = 'D',
    CZ_KEY_E = 'E',
    CZ_KEY_F = 'F',
    CZ_KEY_G = 'G',
    CZ_KEY_H = 'H',
    CZ_KEY_I = 'I',
    CZ_KEY_J = 'J',
    CZ_KEY_K = 'K',
    CZ_KEY_L = 'L',
    CZ_KEY_M = 'M',
    CZ_KEY_N = 'N',
    CZ_KEY_O = 'O',
    CZ_KEY_P = 'P',
    CZ_KEY_Q = 'Q',
    CZ_KEY_R = 'R',
    CZ_KEY_S = 'S',
    CZ_KEY_T = 'T',
    CZ_KEY_U = 'U', 
    CZ_KEY_V = 'V',
    CZ_KEY_W = 'W',
    CZ_KEY_X = 'X',
    CZ_KEY_Y = 'Y',
    CZ_KEY_Z = 'Z',
   
    CZ_KEY_0 = '0',
    CZ_KEY_1 = '1',
    CZ_KEY_2 = '2',
    CZ_KEY_3 = '3',
    CZ_KEY_4 = '4',
    CZ_KEY_5 = '5',
    CZ_KEY_6 = '6',
    CZ_KEY_7 = '7',
    CZ_KEY_8 = '8',
    CZ_KEY_9 = '9',
   
    CZ_KEY_MINUS = '-',
    CZ_KEY_EQUAL = '=',
    CZ_KEY_OPEN_BRACKET = '[',
    CZ_KEY_CLOSE_BRACKET = ']',
    CZ_KEY_BACKSLASH = '\\',
    CZ_KEY_SEMICOLON = ';',
    CZ_KEY_APOSTROPHE = '\'',
    CZ_KEY_COMMA = ',',
    CZ_KEY_PERIOD = '.',
    CZ_KEY_SLASH = '/',
    CZ_KEY_BACKTICK = '`',
    CZ_KEY_ESCAPE = 27,
    CZ_KEY_ENTER = '\n',
    CZ_KEY_BACKSPACE = '\b',
    CZ_KEY_TAB = '\t',
    CZ_KEY_SPACE = ' ',
   
    CZ_KEY_F1 = 128,
    CZ_KEY_F2 = 129,
    CZ_KEY_F3 = 130,
    CZ_KEY_F4 = 131,
    CZ_KEY_F5 = 132,
    CZ_KEY_F6 = 133,
    CZ_KEY_F7 = 134,
    CZ_KEY_F8 = 135,
    CZ_KEY_F9 = 136,
    CZ_KEY_F10 = 137,
    CZ_KEY_F11 = 138,
    CZ_KEY_F12 = 139,
   
    CZ_KEY_LEFT_SHIFT = 140,
    CZ_KEY_RIGHT_SHIFT = 141,
    CZ_KEY_LEFT_CONTROL = 142,
    CZ_KEY_RIGHT_CONTROL = 143,
    CZ_KEY_LEFT_ALT = 144,
    CZ_KEY_RIGHT_ALT = 145,
    CZ_KEY_SUPER = 146,
    CZ_KEY_CAPS_LOCK = 147,
   
    CZ_KEY_LEFT = 148,
    CZ_KEY_RIGHT = 149,
    CZ_KEY_UP = 150,
    CZ_KEY_DOWN = 151,

    CZ_KEY_HOME = 152,
    CZ_KEY_END = 153,
    CZ_KEY_PAGE_UP = 154,
    CZ_KEY_PAGE_DOWN = 155,
   
    CZ_KEY_NUMPAD_0 = 156,
    CZ_KEY_NUMPAD_1 = 157,
    CZ_KEY_NUMPAD_2 = 158,
    CZ_KEY_NUMPAD_3 = 159,
    CZ_KEY_NUMPAD_4 = 160,
    CZ_KEY_NUMPAD_5 = 161,
    CZ_KEY_NUMPAD_6 = 162,
    CZ_KEY_NUMPAD_7 = 163,
    CZ_KEY_NUMPAD_8 = 164,
    CZ_KEY_NUMPAD_9 = 165,

    CZ_KEY_NUMPAD_ADD = 166,
    CZ_KEY_NUMPAD_SUBTRACT = 167,
    CZ_KEY_NUMPAD_MULTIPLY = 168,
    CZ_KEY_NUMPAD_DIVIDE = 169,
    CZ_KEY_NUMPAD_ENTER = 170,
    CZ_KEY_NUMPAD_DECIMAL = 171,
   
    CZ_KEY_PRINT_SCREEN = 172,
    CZ_KEY_SCROLL_LOCK = 173,
    CZ_KEY_PAUSE = 174,
    CZ_KEY_INSERT = 175,
    CZ_KEY_DELETE = 176,

    CZ_KEY_UNKNOWN = 255
} czKey;

typedef enum czMouseButton {
    CZ_MOUSE_BUTTON_LEFT,
    CZ_MOUSE_BUTTON_MIDDLE,
    CZ_MOUSE_BUTTON_RIGHT,
    CZ_MOUSE_BUTTON_1,
    CZ_MOUSE_BUTTON_2,
    CZ_MOUSE_BUTTON_3,
    CZ_MOUSE_BUTTON_4,
    CZ_MOUSE_BUTTON_5,
    CZ_MOUSE_BUTTON_UNKNOWN,
} czMouseButton;

typedef enum czWindowEvent {
    CZ_WINDOW_NO_EVENT, // There are no more events to poll this frame.
    CZ_WINDOW_CLOSED,
    CZ_WINDOW_RESIZED,
    CZ_WINDOW_MOVED,
    CZ_WINDOW_KEY_PRESSED,
    CZ_WINDOW_KEY_RELEASED,
    CZ_WINDOW_MOUSE_MOVED,
    CZ_WINDOW_WHEEL_SCROLLED,
    CZ_WINDOW_MOUSE_PRESSED,
    CZ_WINDOW_MOUSE_RELEASED,
    CZ_WINDOW_MOUSE_ENTERED,
    CZ_WINDOW_MOUSE_EXITED,
    CZ_WINDOW_FILE_DROPPED,
} czWindowEvent;

typedef enum czWindowMode {
    CZ_WINDOW_MODE_WINDOWED,
    CZ_WINDOW_MODE_FULLSCREEN,
    CZ_WINDOW_MODE_MINIMIZED,
} czWindowMode;

typedef enum czMouseMode {
    CZ_MOUSE_MODE_NORMAL,
    CZ_MOUSE_MODE_CAPTURED, // The mouse cannot leave the window.
    CZ_MOUSE_MODE_DISABLED, // The mouse is not visible and locked to the center of the screen. Useful for 3D games.
    CZ_MOUSE_MODE_HIDDEN,   // The mouse is not visible.
} czMouseMode;

typedef enum czCursorShapeKind {
    CZ_CURSOR_DEFAULT,
    CZ_CURSOR_ARROW,
    CZ_CURSOR_HAND,
    CZ_CURSOR_CROSS,
    CZ_CURSOR_IBEAM,
    CZ_CURSOR_WAIT,
    CZ_CURSOR_MOVE,
    CZ_CURSOR_VRESIZE,
    CZ_CURSOR_HRESIZE,
    CZ_CURSOR_RESIZE,
    CZ_CURSOR_NONE,
    CZ_CURSOR_CUSTOM,
} czCursorShapeKind;

typedef struct czCursorShape {
    czCursorShapeKind kind;

    // For CZ_CURSOR_CUSTOM An RGBA image is constructed out of the following:
    const char *pixels; // RGBA8
    int width;
    int height;
} czCursorShape;

enum czWindowFlags {
    CZ_WINDOW_FLAG_RESIZABLE = 1 << 0,
};

czWindow *cz_window_create(const char *title, 
                           int width, 
                           int height, 
                           int position_x, // Set to -1 for default position.
                           int position_y, // Set to -1 for default position.
                           int flags);

void cz_window_destroy(czWindow *window);

// Polls the next OS-event and returns the type. If there are no more
// events to process CZ_WINDOW_NO_EVENT is returned and you can stop 
// calling this for the frame.
czWindowEvent cz_window_poll_next_event(czWindow *window);

// Must be called once at the end of each frame.
void cz_window_end_frame(czWindow *window);

// Returns true if the user has pressed the close button.
bool cz_window_should_close(czWindow *window);

// The array of pixels must be of size (size.x * size.y * content_scale.x * content_scale.y).
// The pixels are expected to be in the format RGBA8.
void cz_window_set_pixels(czWindow *window, unsigned int *pixels);

 // Returns the size in pixels of the window.
void cz_window_size(czWindow *window, int *width, int *height);
void cz_window_set_size(czWindow *window, int width, int height);

void cz_window_mouse_position(czWindow *window, int *x, int *y);
void cz_window_mouse_delta(czWindow *window, int *dx, int *dy);

void cz_window_scroll_wheel(czWindow *window, int *x, int *y);

bool cz_window_is_key_pressed(czWindow *window, czKey key);
bool cz_window_is_key_repeated(czWindow *window, czKey key);
bool cz_window_is_key_just_pressed(czWindow *window, czKey key);
bool cz_window_is_key_just_released(czWindow *window, czKey key);

bool cz_window_is_mouse_button_pressed(czWindow *window, czMouseButton button);
bool cz_window_is_mouse_button_just_pressed(czWindow *window, czMouseButton button);

bool cz_window_contains_mouse(czWindow *window);

void cz_window_position(czWindow *window, int *x, int *y, int *monitor);

bool cz_window_set_title(czWindow *window, const char *title);
bool cz_window_set_icon(czWindow *window, const char *small_icon_path, const char *big_icon_path);

void cz_window_set_cursor_shape(czWindow *window, czCursorShape cursor);

const char *cz_window_characters_typed(czWindow *window);

bool cz_window_set_window_mode(czWindow *window, czWindowMode mode);
czWindowMode cz_window_get_window_mode(czWindow *window);

bool cz_window_set_mouse_mode(czWindow *window, czMouseMode mode);
czMouseMode cz_window_get_mouse_mode(czWindow *window);

void cz_window_set_clipboard_text(czWindow *window, const char *text);
const char *cz_window_get_clipboard_text(czWindow *window);

void cz_window_content_scale(czWindow *window, float *xscale, float *yscale); // For retina and HiDPI displays.
void cz_window_monitor_size(czWindow *window, int monitor, int *width, int *height);

const char **cz_window_dropped_files(czWindow *window, int *count);

typedef struct czWindowSafeAreaInsets {
    int left;   // pixels to avoid on left
    int top;    // pixels to avoid on top
    int right;  // pixels to avoid on right
    int bottom; // pixels to avoid on bottom
} czWindowSafeAreaInsets;

czWindowSafeAreaInsets cz_window_safe_area(czWindow *window);

// Fields that do not apply for the current platform are left NULL.
typedef struct czNativeWindow {
    void *win32_hwnd;         // Windows HWND
    void *x11_display;        // X11 Display*
    unsigned long x11_window; // X11 Window
    void *wl_display;         // Wayland display
    void *wl_surface;         // Wayland surface
    void *ns_window;          // macOS NSWindow*
    void *ns_view;            // macOS NSView*
} czNativeWindow;

// Get native OS handles for graphics API creation.
// Only valid while window is alive.
czNativeWindow cz_window_get_native(czWindow *window);

#endif // CEASY_WINDOW2_H
