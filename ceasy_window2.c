#include "ceasy_window2.h"

#if defined(__WIN32__) || defined(_MSC_VER)
#    define CEASY_WINDOW_WINDOWS
#elif defined(__linux__)
#    if !defined(CEASY_WINDOW_X11) && !defined(CEASY_WINDOW_WAYLAND)
#        error "Must define either CEASY_WINDOW_X11 or CEASY_WINDOW_WAYLAND when on linux."
#    endif
#elif defined(__APPLE__)
#    define CEASY_WINDOW_COCOA
#endif

#define CZ_KEY_STATE_NOT_PRESSED    0
#define CZ_KEY_STATE_JUST_RELEASED  1
#define CZ_KEY_STATE_PRESSED        2
#define CZ_KEY_STATE_REPEATED       3
#define CZ_KEY_STATE_JUST_PRESSED   4

static void update_key_state(char *state, bool pressed, bool is_repeat) {
    if (pressed) {
        if (*state == CZ_KEY_STATE_NOT_PRESSED || *state == CZ_KEY_STATE_JUST_RELEASED) {
            *state = CZ_KEY_STATE_JUST_PRESSED;
        } else if (is_repeat) {
            *state = CZ_KEY_STATE_REPEATED;
        } else {
            *state = CZ_KEY_STATE_PRESSED;
        }
    } else {
        if (*state == CZ_KEY_STATE_PRESSED || *state == CZ_KEY_STATE_REPEATED || *state == CZ_KEY_STATE_JUST_PRESSED) {
            *state = CZ_KEY_STATE_JUST_RELEASED;
        } else {
            *state = CZ_KEY_STATE_NOT_PRESSED;
        }
    }
}


#ifdef CEASY_WINDOW_COCOA

#import <Cocoa/Cocoa.h>
#include <Carbon/Carbon.h>

struct czWindow {
    NSWindow *ns_window;
    id delegate;
    id view;
    bool should_close;
    NSMutableArray<NSNumber *> *event_queue;

    int flags;

    NSRect saved_frame;

    int mouse_x;
    int mouse_y;

    int mouse_delta_x;
    int mouse_delta_y;

    int scroll_delta_x;
    int scroll_delta_y;

    char clipboard_buffer[4096];

    char characters_typed[1024];
    int characters_typed_count;

    char key_states[CZ_KEY_UNKNOWN];
    char last_key_states[CZ_KEY_UNKNOWN];

    char mouse_button_states[CZ_MOUSE_BUTTON_UNKNOWN];
    char last_mouse_button_states[CZ_MOUSE_BUTTON_UNKNOWN];

    char **dropped_files;
    int dropped_files_count;


    czWindowMode window_mode;
    czMouseMode mouse_mode;
};

static void update_window_input_states(czWindow *w) {
    // Update keys
    for (unsigned int i = 0; i < CZ_KEY_UNKNOWN; i++) {
        char state = w->key_states[i];
        switch (state) {
            case CZ_KEY_STATE_JUST_PRESSED:
                w->key_states[i] = CZ_KEY_STATE_PRESSED;
                break;
            case CZ_KEY_STATE_JUST_RELEASED:
                w->key_states[i] = CZ_KEY_STATE_NOT_PRESSED;
                break;
            default:
                break;
        }
        w->last_key_states[i] = state;
    }

    // Update mouse buttons
    for (unsigned int i = 0; i < CZ_MOUSE_BUTTON_UNKNOWN; i++) {
        char state = w->mouse_button_states[i];
        switch (state) {
            case CZ_KEY_STATE_JUST_PRESSED:
                w->mouse_button_states[i] = CZ_KEY_STATE_PRESSED;
                break;
            case CZ_KEY_STATE_JUST_RELEASED:
                w->mouse_button_states[i] = CZ_KEY_STATE_NOT_PRESSED;
                break;
            default:
                break;
        }
        w->last_mouse_button_states[i] = state;
    }
}

@interface CZWindowDelegate : NSObject <NSWindowDelegate>
@property (nonatomic, assign) struct czWindow *cz_win;
@end

@implementation CZWindowDelegate
- (BOOL)windowShouldClose:(id)sender {
    self.cz_win->should_close = true;
    [self.cz_win->event_queue addObject:@(CZ_WINDOW_CLOSED)];
    return NO;
}
- (void)windowDidResize:(NSNotification *)notification {
    [self.cz_win->event_queue addObject:@(CZ_WINDOW_RESIZED)];
}
- (void)windowDidMove:(NSNotification *)notification {
    [self.cz_win->event_queue addObject:@(CZ_WINDOW_MOVED)];
}
@end

@interface CZContentView : NSView
@property (nonatomic, assign) struct czWindow *cz_win;
@property (nonatomic) unsigned int *pixelBuffer;
@property (nonatomic) int width;
@property (nonatomic) int height;
@end

@implementation CZContentView
- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [self registerForDraggedTypes:@[(NSString *)kUTTypeFileURL]];
#pragma clang diagnostic pop
    }
    return self;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if ([[pb types] containsObject:(NSString *)kUTTypeFileURL]) {
#pragma clang diagnostic pop
        return NSDragOperationCopy;
    }
    return NSDragOperationNone;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    NSArray *classes = @[[NSURL class]];
    NSDictionary *options = @{ NSPasteboardURLReadingFileURLsOnlyKey: @YES };
    NSArray<NSURL *> *files = [pb readObjectsForClasses:classes options:options];

    if (files.count > 0) {
        // Free previous dropped files if any
        if (self.cz_win->dropped_files) {
            for (int i = 0; i < self.cz_win->dropped_files_count; i++) {
                free(self.cz_win->dropped_files[i]);
            }
            free(self.cz_win->dropped_files);
            self.cz_win->dropped_files = NULL;
            self.cz_win->dropped_files_count = 0;
        }

        // Convert to C strings for czWindow
        self.cz_win->dropped_files_count = (int)files.count;
        self.cz_win->dropped_files = malloc(sizeof(char *) * files.count);

        for (NSUInteger i = 0; i < files.count; i++) {
            const char *path = [[files[i] path] UTF8String];
            self.cz_win->dropped_files[i] = strdup(path);
        }

        // Push event so cz_window_dropped_files() can return them
        [self.cz_win->event_queue addObject:@(CZ_WINDOW_FILE_DROPPED)];
    }

    return YES;
}

- (BOOL)acceptsFirstResponder {
    return YES;  // Important to receive key events
}

- (void)keyDown:(NSEvent *)event {
    // do nothing to avoid beep
}

- (void)drawRect:(NSRect)dirtyRect {
    [super drawRect:dirtyRect];

    if (!self.pixelBuffer) return;

    CGContextRef context = [[NSGraphicsContext currentContext] CGContext];
    CGFloat scale = [self.window backingScaleFactor];

    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();

    size_t pixelWidth = self.width * scale;
    size_t pixelHeight = self.height * scale;

    CGContextRef bitmapContext = CGBitmapContextCreate(
        self.pixelBuffer,
        pixelWidth,
        pixelHeight,
        8,
        pixelWidth * 4,
        colorSpace,
        kCGImageAlphaPremultipliedLast
    );

    CGImageRef image = CGBitmapContextCreateImage(bitmapContext);

    CGRect destRect = CGRectMake(0, 0, self.bounds.size.width, self.bounds.size.height);
    CGContextDrawImage(context, destRect, image);

    CGImageRelease(image);
    CGContextRelease(bitmapContext);
    CGColorSpaceRelease(colorSpace);
}

@end

static void push_event(czWindow *w, czWindowEvent ev) {
    if (ev == CZ_WINDOW_MOUSE_MOVED) {
        @autoreleasepool {
            NSPoint mouse_loc_global = [NSEvent mouseLocation];

            // Convert global mouse location to window coordinates (origin bottom-left)
            NSPoint mouse_loc_window = [w->ns_window convertRectFromScreen:NSMakeRect(mouse_loc_global.x, mouse_loc_global.y, 0, 0)].origin;

            // Get window height in points
            NSRect content_rect = [w->ns_window contentRectForFrameRect:[w->ns_window frame]];
            CGFloat window_height = content_rect.size.height;

            // Flip y so top-left is (0,0)
            int flipped_y = (int)(window_height - mouse_loc_window.y);

            w->mouse_x = (int)mouse_loc_window.x;
            w->mouse_y = flipped_y;
        }
    }

    [w->event_queue addObject:@(ev)];
}

static czWindowEvent convert_nsevent(NSEvent *event) {
    switch ([event type]) {
        case NSEventTypeKeyDown: return CZ_WINDOW_KEY_PRESSED;
        case NSEventTypeKeyUp:   return CZ_WINDOW_KEY_RELEASED;
        case NSEventTypeLeftMouseDown:
        case NSEventTypeRightMouseDown:
        case NSEventTypeOtherMouseDown:
            return CZ_WINDOW_MOUSE_PRESSED;
        case NSEventTypeLeftMouseUp:
        case NSEventTypeRightMouseUp:
        case NSEventTypeOtherMouseUp:
            return CZ_WINDOW_MOUSE_RELEASED;
        case NSEventTypeMouseMoved:
        case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDragged:
        case NSEventTypeOtherMouseDragged:
            return CZ_WINDOW_MOUSE_MOVED;
        case NSEventTypeMouseEntered:
            return CZ_WINDOW_MOUSE_ENTERED;
        case NSEventTypeMouseExited:
            return CZ_WINDOW_MOUSE_EXITED;
        case NSEventTypeScrollWheel:
            return CZ_WINDOW_WHEEL_SCROLLED;
        default:
            return CZ_WINDOW_NO_EVENT;
    }
}

czWindow *cz_window_create(const char *title,
                           int width,
                           int height,
                           int position_x,
                           int position_y,
                           int flags) {
    @autoreleasepool {
        static bool app_initialized = false;
        if (!app_initialized) {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp finishLaunching];
            app_initialized = true;
        }

        czWindow *w = calloc(1, sizeof(czWindow));
        w->flags = flags;
        w->event_queue = [[NSMutableArray alloc] init];

        NSUInteger style = NSWindowStyleMaskTitled |
                           NSWindowStyleMaskClosable |
                           NSWindowStyleMaskMiniaturizable;

        if (flags & CZ_WINDOW_FLAG_RESIZABLE) {
            style |= NSWindowStyleMaskResizable;
        }

        NSRect rect = NSMakeRect(0, 0, width, height);
        w->ns_window = [[NSWindow alloc] initWithContentRect:rect
                                                   styleMask:style
                                                     backing:NSBackingStoreBuffered
                                                       defer:NO];

        NSString *titleStr = [NSString stringWithUTF8String:title];
        [w->ns_window setTitle:titleStr];

        if (position_x >= 0 && position_y >= 0) {
            [w->ns_window setFrameOrigin:NSMakePoint(position_x, position_y)];
        } else {
            [w->ns_window center];
        }

        CZWindowDelegate *delegate = [[CZWindowDelegate alloc] init];
        delegate.cz_win = w;
        w->delegate = delegate;
        [w->ns_window setDelegate:delegate];

        CZContentView *contentView = [[CZContentView alloc] initWithFrame:[[w->ns_window contentView] frame]];
        contentView.cz_win = w;
        w->view = contentView;
        [w->ns_window setContentView:contentView];

        [w->ns_window makeFirstResponder:contentView];

        [w->ns_window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];

        return w;
    }
}

void cz_window_destroy(czWindow *window) {
    @autoreleasepool {
        [window->ns_window orderOut:nil];
        // release delegate and event_queue properly
        window->delegate = nil;  // this releases delegate (ARC)
        window->event_queue = nil;
        window->ns_window = nil;
        free(window);
    }
}

void cz_window_end_frame(czWindow *window) {
    update_window_input_states(window);

    window->characters_typed[0] = '\0';
    window->characters_typed_count = 0;

    window->scroll_delta_x = 0;
    window->scroll_delta_y = 0;

    window->mouse_delta_x = 0;
    window->mouse_delta_y = 0;
}

static czKey cocoa_keycode_to_cz(CGKeyCode keyCode) {
    switch (keyCode) {
        case kVK_ANSI_A: return CZ_KEY_A;
        case kVK_ANSI_B: return CZ_KEY_B;
        case kVK_ANSI_C: return CZ_KEY_C;
        case kVK_ANSI_D: return CZ_KEY_D;
        case kVK_ANSI_E: return CZ_KEY_E;
        case kVK_ANSI_F: return CZ_KEY_F;
        case kVK_ANSI_G: return CZ_KEY_G;
        case kVK_ANSI_H: return CZ_KEY_H;
        case kVK_ANSI_I: return CZ_KEY_I;
        case kVK_ANSI_J: return CZ_KEY_J;
        case kVK_ANSI_K: return CZ_KEY_K;
        case kVK_ANSI_L: return CZ_KEY_L;
        case kVK_ANSI_M: return CZ_KEY_M;
        case kVK_ANSI_N: return CZ_KEY_N;
        case kVK_ANSI_O: return CZ_KEY_O;
        case kVK_ANSI_P: return CZ_KEY_P;
        case kVK_ANSI_Q: return CZ_KEY_Q;
        case kVK_ANSI_R: return CZ_KEY_R;
        case kVK_ANSI_S: return CZ_KEY_S;
        case kVK_ANSI_T: return CZ_KEY_T;
        case kVK_ANSI_U: return CZ_KEY_U;
        case kVK_ANSI_V: return CZ_KEY_V;
        case kVK_ANSI_W: return CZ_KEY_W;
        case kVK_ANSI_X: return CZ_KEY_X;
        case kVK_ANSI_Y: return CZ_KEY_Y;
        case kVK_ANSI_Z: return CZ_KEY_Z;
        
        case kVK_ANSI_0: return CZ_KEY_0;
        case kVK_ANSI_1: return CZ_KEY_1;
        case kVK_ANSI_2: return CZ_KEY_2;
        case kVK_ANSI_3: return CZ_KEY_3;
        case kVK_ANSI_4: return CZ_KEY_4;
        case kVK_ANSI_5: return CZ_KEY_5;
        case kVK_ANSI_6: return CZ_KEY_6;
        case kVK_ANSI_7: return CZ_KEY_7;
        case kVK_ANSI_8: return CZ_KEY_8;
        case kVK_ANSI_9: return CZ_KEY_9;
        
        case kVK_ANSI_Minus: return CZ_KEY_MINUS;
        case kVK_ANSI_Equal: return CZ_KEY_EQUAL;
        case kVK_ANSI_LeftBracket: return CZ_KEY_OPEN_BRACKET;
        case kVK_ANSI_RightBracket: return CZ_KEY_CLOSE_BRACKET;
        case kVK_ANSI_Backslash: return CZ_KEY_BACKSLASH;
        case kVK_ANSI_Semicolon: return CZ_KEY_SEMICOLON;
        case kVK_ANSI_Quote: return CZ_KEY_APOSTROPHE;
        case kVK_ANSI_Comma: return CZ_KEY_COMMA;
        case kVK_ANSI_Period: return CZ_KEY_PERIOD;
        case kVK_ANSI_Slash: return CZ_KEY_SLASH;
        case kVK_ANSI_Grave: return CZ_KEY_BACKTICK;
        
        case kVK_Escape: return CZ_KEY_ESCAPE;
        case kVK_Return: return CZ_KEY_ENTER;
        case kVK_Delete: return CZ_KEY_BACKSPACE;
        case kVK_Tab: return CZ_KEY_TAB;
        case kVK_Space: return CZ_KEY_SPACE;
        
        case kVK_F1: return CZ_KEY_F1;
        case kVK_F2: return CZ_KEY_F2;
        case kVK_F3: return CZ_KEY_F3;
        case kVK_F4: return CZ_KEY_F4;
        case kVK_F5: return CZ_KEY_F5;
        case kVK_F6: return CZ_KEY_F6;
        case kVK_F7: return CZ_KEY_F7;
        case kVK_F8: return CZ_KEY_F8;
        case kVK_F9: return CZ_KEY_F9;
        case kVK_F10: return CZ_KEY_F10;
        case kVK_F11: return CZ_KEY_F11;
        case kVK_F12: return CZ_KEY_F12;
        
        case kVK_Shift: return CZ_KEY_LEFT_SHIFT;
        case kVK_RightShift: return CZ_KEY_RIGHT_SHIFT;
        case kVK_Control: return CZ_KEY_LEFT_CONTROL;
        case kVK_RightControl: return CZ_KEY_RIGHT_CONTROL;
        case kVK_Option: return CZ_KEY_LEFT_ALT;
        case kVK_RightOption: return CZ_KEY_RIGHT_ALT;
        case kVK_Command: return CZ_KEY_SUPER;
        case kVK_CapsLock: return CZ_KEY_CAPS_LOCK;
        
        case kVK_LeftArrow: return CZ_KEY_LEFT;
        case kVK_RightArrow: return CZ_KEY_RIGHT;
        case kVK_UpArrow: return CZ_KEY_UP;
        case kVK_DownArrow: return CZ_KEY_DOWN;
        
        case kVK_Home: return CZ_KEY_HOME;
        case kVK_End: return CZ_KEY_END;
        case kVK_PageUp: return CZ_KEY_PAGE_UP;
        case kVK_PageDown: return CZ_KEY_PAGE_DOWN;
        
        case kVK_ANSI_Keypad0: return CZ_KEY_NUMPAD_0;
        case kVK_ANSI_Keypad1: return CZ_KEY_NUMPAD_1;
        case kVK_ANSI_Keypad2: return CZ_KEY_NUMPAD_2;
        case kVK_ANSI_Keypad3: return CZ_KEY_NUMPAD_3;
        case kVK_ANSI_Keypad4: return CZ_KEY_NUMPAD_4;
        case kVK_ANSI_Keypad5: return CZ_KEY_NUMPAD_5;
        case kVK_ANSI_Keypad6: return CZ_KEY_NUMPAD_6;
        case kVK_ANSI_Keypad7: return CZ_KEY_NUMPAD_7;
        case kVK_ANSI_Keypad8: return CZ_KEY_NUMPAD_8;
        case kVK_ANSI_Keypad9: return CZ_KEY_NUMPAD_9;
        case kVK_ANSI_KeypadPlus: return CZ_KEY_NUMPAD_ADD;
        case kVK_ANSI_KeypadMinus: return CZ_KEY_NUMPAD_SUBTRACT;
        case kVK_ANSI_KeypadMultiply: return CZ_KEY_NUMPAD_MULTIPLY;
        case kVK_ANSI_KeypadDivide: return CZ_KEY_NUMPAD_DIVIDE;
        case kVK_ANSI_KeypadEnter: return CZ_KEY_NUMPAD_ENTER;
        case kVK_ANSI_KeypadDecimal: return CZ_KEY_NUMPAD_DECIMAL;
        
        // case kVK_Print: return CZ_KEY_PRINT_SCREEN;
        // case kVK_ScrollLock: return CZ_KEY_SCROLL_LOCK;
        // case kVK_Pause: return CZ_KEY_PAUSE;
        case kVK_Help: return CZ_KEY_INSERT;
        case kVK_ForwardDelete: return CZ_KEY_DELETE;
        
        default: return CZ_KEY_UNKNOWN;
    }
}

static NSUInteger cocoa_modifier_mask_for_keycode(CGKeyCode keyCode) {
    switch (keyCode) {
        case kVK_Shift:
        case kVK_RightShift:
            return NSEventModifierFlagShift;
        case kVK_Control:
        case kVK_RightControl:
            return NSEventModifierFlagControl;
        case kVK_Option:
        case kVK_RightOption:
            return NSEventModifierFlagOption;
        case kVK_Command:
            return NSEventModifierFlagCommand;
        case kVK_CapsLock:
            return NSEventModifierFlagCapsLock;
        case kVK_Function:
            return NSEventModifierFlagFunction;
        default:
            return 0;
    }
}

czWindowEvent cz_window_poll_next_event(czWindow *window) {
    @autoreleasepool {
        NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                            untilDate:nil
                                               inMode:NSDefaultRunLoopMode
                                              dequeue:YES];
        if (event) {
            // Update key states for key events
            NSEventType type = [event type];

            if (type == NSEventTypeKeyDown) {
                if (([event modifierFlags] & NSEventModifierFlagCommand) &&
                        [[event charactersIgnoringModifiers] isEqualToString:@"q"]) {
                    window->should_close = true;
                    [window->event_queue addObject:@(CZ_WINDOW_CLOSED)];
                    return CZ_WINDOW_CLOSED;
                }

                NSString *chars = [event characters];
                if (chars && [chars length] > 0) {
                    const char *utf8_chars = [chars UTF8String];
                    int len = (int)strlen(utf8_chars);

                    if (len == 1) {
                        unsigned char c = (unsigned char)utf8_chars[0];
                        if (c == 127) {
                            utf8_chars = "\b"; // map delete to backspace
                            len = 1;
                        } else if (c == '\r') {
                            utf8_chars = "\n"; // map return to newline
                            len = 1;
                        }
                    }

                    // Append to buffer without overflow
                    int space_left = sizeof(window->characters_typed) - window->characters_typed_count - 1; // reserve 1 for null terminator
                    if (space_left > 0) {
                        int copy_len = len < space_left ? len : space_left;
                        memcpy(window->characters_typed + window->characters_typed_count, utf8_chars, copy_len);
                        window->characters_typed_count += copy_len;
                        window->characters_typed[window->characters_typed_count] = '\0'; // keep null-terminated
                    }
                }
            }
            if (type == NSEventTypeMouseMoved ||
                type == NSEventTypeLeftMouseDragged ||
                type == NSEventTypeRightMouseDragged ||
                type == NSEventTypeOtherMouseDragged) {

                CGFloat dx = [event deltaX];
                CGFloat dy = [event deltaY];

                window->mouse_delta_x += dx;
                window->mouse_delta_y += dy;
            }

            if (type == NSEventTypeKeyDown || type == NSEventTypeKeyUp) {
                CGKeyCode keycode = [event keyCode];
                BOOL isRepeat = [event isARepeat];
                update_key_state(&window->key_states[cocoa_keycode_to_cz(keycode)], type == NSEventTypeKeyDown, isRepeat);
            } else if (type == NSEventTypeFlagsChanged) {
                CGKeyCode keycode = [event keyCode];
                NSUInteger mask = cocoa_modifier_mask_for_keycode(keycode);
                if (mask != 0) {
                    BOOL pressed = ([event modifierFlags] & mask) != 0;
                    update_key_state(&window->key_states[cocoa_keycode_to_cz(keycode)],
                            pressed,
                            false);
                }
            } else if (type == NSEventTypeLeftMouseDown || type == NSEventTypeLeftMouseUp) {
                update_key_state(&window->mouse_button_states[CZ_MOUSE_BUTTON_LEFT], type == NSEventTypeLeftMouseDown, false);
            } else if (type == NSEventTypeRightMouseDown || type == NSEventTypeRightMouseUp) {
                update_key_state(&window->mouse_button_states[CZ_MOUSE_BUTTON_RIGHT], type == NSEventTypeRightMouseDown, false);
            } else if (type == NSEventTypeOtherMouseDown || type == NSEventTypeOtherMouseUp) {
                update_key_state(&window->mouse_button_states[CZ_MOUSE_BUTTON_MIDDLE], type == NSEventTypeOtherMouseDown, false);
            } else if (type == NSEventTypeScrollWheel) {
                // Scroll delta is usually a floating point, scale or cast to int as needed
                CGFloat deltaX = [event scrollingDeltaX];
                CGFloat deltaY = [event scrollingDeltaY];

                // Accumulate or replace depending on your design. Here we replace:
                window->scroll_delta_x = (int)deltaX;
                window->scroll_delta_y = (int)deltaY;
            }

            czWindowEvent translated = convert_nsevent(event);

            if (translated != CZ_WINDOW_NO_EVENT) {
                push_event(window, translated);
            }
            [NSApp sendEvent:event];
            [NSApp updateWindows];
        }

        if ([window->event_queue count] > 0) {
            NSNumber *ev = window->event_queue[0];
            [window->event_queue removeObjectAtIndex:0];
            return (czWindowEvent)[ev intValue];
        }

        return CZ_WINDOW_NO_EVENT;
    }
}

bool cz_window_should_close(czWindow *window) {
    return window->should_close;
}

void cz_window_set_pixels(czWindow *window, unsigned int *pixels) {
    @autoreleasepool {
        CZContentView *view = (CZContentView *)window->view;
        NSSize size = [view bounds].size;

        // Store size (so view knows how big the buffer is)
        view.pixelBuffer = pixels;
        view.width = (int)size.width;
        view.height = (int)size.height;

        // Mark the view as needing display
        [view setNeedsDisplay:YES];
    }
}

void cz_window_mouse_position(czWindow *window, int *x, int *y) {
    if (x) *x = window->mouse_x;
    if (y) *y = window->mouse_y;
}

const char *cz_window_characters_typed(czWindow *window) {
    return window->characters_typed;
}

void cz_window_mouse_delta(czWindow *window, int *dx, int *dy) {
    if (dx) *dx = window->mouse_delta_x;
    if (dy) *dy = window->mouse_delta_y;
}

bool cz_window_contains_mouse(czWindow *window) {
    @autoreleasepool {
        // Get current global mouse location in screen coordinates
        NSPoint mouseGlobal = [NSEvent mouseLocation];

        // Get the window frame in screen coordinates
        NSRect windowFrame = [window->ns_window frame];

        // Check if the mouse is inside the window frame
        return NSPointInRect(mouseGlobal, windowFrame);
    }
}

void cz_window_position(czWindow *window, int *x, int *y, int *monitor) {
    @autoreleasepool {
        if (!window || !window->ns_window) {
            if (x) *x = 0;
            if (y) *y = 0;
            if (monitor) *monitor = -1;
            return;
        }

        NSRect frame = [window->ns_window frame];
        NSPoint origin = frame.origin;

        // macOS coordinate system: (0,0) is bottom-left of primary display

        if (x) *x = (int)origin.x;
        if (y) *y = (int)origin.y;

        if (monitor) {
            NSArray<NSScreen *> *screens = [NSScreen screens];
            NSInteger screenIndex = -1;

            for (NSUInteger i = 0; i < [screens count]; i++) {
                NSScreen *screen = screens[i];
                NSRect screenFrame = [screen frame];
                if (NSPointInRect(origin, screenFrame)) {
                    screenIndex = i;
                    break;
                }
            }

            *monitor = (int)screenIndex;
        }
    }
}

void cz_window_content_scale(czWindow *window, float *xscale, float *yscale) {
    @autoreleasepool {
        if (!window || !window->ns_window) {
            if (xscale) *xscale = 1.0f;
            if (yscale) *yscale = 1.0f;
            return;
        }

        NSScreen *screen = [window->ns_window screen];
        if (!screen) {
            if (xscale) *xscale = 1.0f;
            if (yscale) *yscale = 1.0f;
            return;
        }

        CGFloat scale = [screen backingScaleFactor];

        if (xscale) *xscale = (float)scale;
        if (yscale) *yscale = (float)scale;
    }
}

void cz_window_monitor_size(czWindow *window, int monitor, int *width, int *height) {
    (void) window;
    @autoreleasepool {
        NSArray<NSScreen *> *screens = [NSScreen screens];

        if (monitor < 0 || monitor >= (int)[screens count]) {
            if (width) *width = 0;
            if (height) *height = 0;
            return;
        }

        NSScreen *screen = screens[monitor];
        NSRect frame = [screen frame];                // in points

        // Convert points to pixels by multiplying by scale factor
        if (width)  *width  = (int)frame.size.width;
        if (height) *height = (int)frame.size.height;
    }
}

void cz_window_size(czWindow *window, int *width, int *height) {
    @autoreleasepool {
        if (!window || !window->ns_window) {
            if (width) *width = 0;
            if (height) *height = 0;
            return;
        }

        // Get the content rect size (drawable area inside the window)
        NSRect contentRect = [window->ns_window contentRectForFrameRect:[window->ns_window frame]];
        if (width) *width = (int)contentRect.size.width;
        if (height) *height = (int)contentRect.size.height;
    }
}

bool cz_window_set_title(czWindow *window, const char *title) {
    if (!title) {
        [window->ns_window setTitle:@""];
        return true;
    }

    NSString *titleStr = [NSString stringWithUTF8String:title];
    if (!titleStr) {
        // Conversion failed (invalid UTF-8), fallback to empty string
        // [window->ns_window setTitle:@"ERROR"];
        return false;
    }

    [window->ns_window setTitle:titleStr];
    return true;
}

bool cz_window_set_icon(czWindow *window, const char *small_icon_path, const char *big_icon_path) {
    @autoreleasepool {
        // Prefer the big icon if available, fallback to small icon
        const char *icon_path = big_icon_path && big_icon_path[0] ? big_icon_path : small_icon_path;
        if (!icon_path || !icon_path[0]) {
            // Clear icon by setting represented URL to nil
            [window->ns_window setRepresentedURL:nil];
            return true;
        }

        NSString *iconPathStr = [NSString stringWithUTF8String:icon_path];
        NSURL *iconURL = [NSURL fileURLWithPath:iconPathStr];

        NSImage *iconImage = [[NSImage alloc] initWithContentsOfFile:iconPathStr];
        if (!iconImage) {
            NSLog(@"cz_window_set_icon: Failed to load icon at path: %s", icon_path);
            return false;
        }

        // Set the window's represented URL so the icon appears in the title bar
        [window->ns_window setRepresentedURL:iconURL];

        // Set the document icon explicitly (shown left of title)
        [[window->ns_window standardWindowButton:NSWindowDocumentIconButton] setImage:iconImage];
    }

    return true;
}

void cz_window_set_size(czWindow *window, int width, int height) {
    @autoreleasepool {
        if (!window || !window->ns_window) return;

        NSRect frame = [window->ns_window frame];
        NSRect newFrame = [window->ns_window frameRectForContentRect:NSMakeRect(0, 0, width, height)];

        newFrame.origin = frame.origin;
        [window->ns_window setFrame:newFrame display:YES animate:NO];
    }
}

bool cz_window_set_mouse_mode(czWindow *window, czMouseMode mode) {
    if (window->mouse_mode == mode) return true;
    window->mouse_mode = mode;

    switch (mode) {
        case CZ_MOUSE_MODE_NORMAL: {
            [NSCursor unhide];
            CGAssociateMouseAndMouseCursorPosition(true);
        } break;
        
        case CZ_MOUSE_MODE_HIDDEN: {
            [NSCursor hide];
        } break;
        
        case CZ_MOUSE_MODE_CAPTURED: {
            int width, height;
            cz_window_size(window, &width, &height);
            CGWarpMouseCursorPosition(CGPointMake(width / 2, height / 2));
        } break;
        
        case CZ_MOUSE_MODE_DISABLED: {
            int width, height;
            cz_window_size(window, &width, &height);

            [NSCursor hide];
            CGWarpMouseCursorPosition(CGPointMake(width / 2, height / 2));
        } break;
    }
    return true;
}

czMouseMode cz_window_get_mouse_mode(czWindow *window) {
    return window->mouse_mode;
}

bool cz_window_set_window_mode(czWindow *window, czWindowMode mode) {
    if (window->window_mode == mode) return true;

    cz_window_set_mouse_mode(window, CZ_MOUSE_MODE_NORMAL);

    NSWindow *nsWindow = window->ns_window;
    NSScreen *screen = [nsWindow screen];

    switch (mode) {
        case CZ_WINDOW_MODE_WINDOWED: {
            // Restore the window to its original size and position
            if (window->saved_frame.size.width == 0 || window->saved_frame.size.height == 0) {
                NSLog(@"Saved frame data is invalid.\n");
                return false;
            }

            [nsWindow setFrame:window->saved_frame display:YES animate:YES];

            NSUInteger style = NSWindowStyleMaskTitled |
                               NSWindowStyleMaskClosable |
                               NSWindowStyleMaskMiniaturizable;

            if (window->flags & CZ_WINDOW_FLAG_RESIZABLE) {
                style |= NSWindowStyleMaskResizable;
            }

            [nsWindow setStyleMask:(style)];

            [nsWindow setLevel:NSNormalWindowLevel]; // Make sure it's in front of other windows
        } break;

        case CZ_WINDOW_MODE_FULLSCREEN: {
            // Save the current frame before switching to fullscreen
            window->saved_frame = [nsWindow frame];

            // Enter fullscreen mode
            [nsWindow setStyleMask:(NSWindowStyleMaskBorderless | NSWindowStyleMaskClosable)];
            [nsWindow setLevel:NSFloatingWindowLevel]; // Bring the window in front

            // Get the screen bounds and resize the window
            NSRect screenFrame = [screen frame];
            [nsWindow setFrame:screenFrame display:YES animate:YES];

            // Optional: Disable window resizing in fullscreen mode
            // [nsWindow setResizingMask:(NSViewWidthSizable | NSViewHeightSizable)];
        } break;

        case CZ_WINDOW_MODE_MINIMIZED: {
            // Save the current frame
            window->saved_frame = [nsWindow frame];

            // Minimize the window
            [nsWindow miniaturize:nil];
        } break;

        default:
            NSLog(@"Invalid window mode.\n");
            return false;
    }

    window->window_mode = mode; // Update the mode in the czWindow structure
    return true;
}

czWindowMode cz_window_get_window_mode(czWindow *window) {
    return window->window_mode;
}

void cz_window_set_clipboard_text(czWindow *window, const char *text) {
    (void) window;
    @autoreleasepool {
        if (!text) return;

        NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
        [pasteboard clearContents];

        NSString *nsText = [NSString stringWithUTF8String:text];
        [pasteboard setString:nsText forType:NSPasteboardTypeString];
    }
}

const char *cz_window_get_clipboard_text(czWindow *window) {
    @autoreleasepool {
        NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
        NSString *nsText = [pasteboard stringForType:NSPasteboardTypeString];
        if (!nsText) return NULL;

        // Return a UTF-8 C string. Must be copied because NSString storage may be freed.
        NSData *utf8Data = [nsText dataUsingEncoding:NSUTF8StringEncoding];
        NSUInteger length = MIN([utf8Data length], sizeof(window->clipboard_buffer) - 1);
        [utf8Data getBytes:window->clipboard_buffer length:length];
        window->clipboard_buffer[length] = '\0';

        return window->clipboard_buffer;
    }
}

void cz_window_set_cursor_shape(czWindow *window, czCursorShape cursor) {
    if (!window || !window->ns_window) return;

    @autoreleasepool {
        NSCursor *nsCursor = nil;

        switch (cursor.kind) {
            case CZ_CURSOR_DEFAULT:
            case CZ_CURSOR_ARROW:
                nsCursor = [NSCursor arrowCursor];
                break;
            case CZ_CURSOR_HAND:
                nsCursor = [NSCursor pointingHandCursor];
                break;
            case CZ_CURSOR_CROSS:
                nsCursor = [NSCursor crosshairCursor];
                break;
            case CZ_CURSOR_IBEAM:
                nsCursor = [NSCursor IBeamCursor];
                break;
            case CZ_CURSOR_WAIT:
                // macOS doesn't really have a "wait" cursor—spinning beach ball is OS-driven.
                // We'll fallback to arrow.
                nsCursor = [NSCursor arrowCursor];
                break;
            case CZ_CURSOR_MOVE:
                nsCursor = [NSCursor openHandCursor];
                break;
            case CZ_CURSOR_NONE:
                [NSCursor hide];
                return; // Don't set anything
            case CZ_CURSOR_VRESIZE:
                nsCursor = [NSCursor resizeUpDownCursor];
                break;
            case CZ_CURSOR_HRESIZE:
                nsCursor = [NSCursor resizeLeftRightCursor];
                break;
            case CZ_CURSOR_RESIZE:
                // Generic resize — fallback to diagonal
                nsCursor = [NSCursor closedHandCursor];
                break;
            case CZ_CURSOR_CUSTOM: {
                if (!cursor.pixels || cursor.width <= 0 || cursor.height <= 0) {
                    nsCursor = [NSCursor arrowCursor];
                    break;
                }

                // Create NSData from raw RGBA8 pixels
                NSUInteger dataSize = (NSUInteger)cursor.width * (NSUInteger)cursor.height * 4;
                NSData *data = [NSData dataWithBytes:cursor.pixels length:dataSize];

                CGDataProviderRef provider = CGDataProviderCreateWithCFData((CFDataRef)data);
                CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
                CGImageRef imageRef = CGImageCreate(
                    cursor.width, cursor.height,
                    8, 32,
                    cursor.width * 4,
                    colorSpace,
                    kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast,
                    provider,
                    NULL, false,
                    kCGRenderingIntentDefault
                );

                NSImage *img = [[NSImage alloc] initWithCGImage:imageRef size:NSMakeSize(cursor.width, cursor.height)];
                nsCursor = [[NSCursor alloc] initWithImage:img hotSpot:NSMakePoint(cursor.width / 2, cursor.height / 2)];

                CGImageRelease(imageRef);
                CGColorSpaceRelease(colorSpace);
                CGDataProviderRelease(provider);
                break;
            }
        }

        if (nsCursor) {
            [window->view discardCursorRects];
            [window->view addCursorRect:[window->view bounds] cursor:nsCursor];
        }
    }
}

bool cz_window_is_key_pressed(czWindow *window, czKey key) {
    return window->key_states[key] >= CZ_KEY_STATE_PRESSED;
}

bool cz_window_is_key_repeated(czWindow *window, czKey key) {
    return window->key_states[key] == CZ_KEY_STATE_REPEATED;
}

bool cz_window_is_key_just_pressed(czWindow *window, czKey key) {
    return window->key_states[key] == CZ_KEY_STATE_JUST_PRESSED;
}

bool cz_window_is_key_just_released(czWindow *window, czKey key) {
    return window->key_states[key] == CZ_KEY_STATE_JUST_RELEASED;
}

bool cz_window_is_mouse_button_pressed(czWindow *window, czMouseButton mouse_button) {
    return window->mouse_button_states[mouse_button] >= CZ_KEY_STATE_PRESSED;
}

bool cz_window_is_mouse_button_repeated(czWindow *window, czMouseButton mouse_button) {
    return window->mouse_button_states[mouse_button] == CZ_KEY_STATE_REPEATED;
}

bool cz_window_is_mouse_button_just_pressed(czWindow *window, czMouseButton mouse_button) {
    return window->mouse_button_states[mouse_button] == CZ_KEY_STATE_JUST_PRESSED;
}

bool cz_window_is_mouse_button_just_released(czWindow *window, czMouseButton mouse_button) {
    return window->mouse_button_states[mouse_button] == CZ_KEY_STATE_JUST_RELEASED;
}


void cz_window_scroll_wheel(czWindow *window, int *x, int *y) {
    if (x) *x = window->scroll_delta_x;
    if (y) *y = window->scroll_delta_y;
}

const char **cz_window_dropped_files(czWindow *window, int *count) {
    *count = window->dropped_files_count;
    return (const char **)window->dropped_files;
}

czWindowSafeAreaInsets cz_window_safe_area(czWindow *window) {
    czWindowSafeAreaInsets insets = {0, 0, 0, 0};

    if (!window || !window->ns_window) {
        return insets;
    }

    @autoreleasepool {
        if (@available(macOS 11.0, *)) {
            NSView *contentView = [window->ns_window contentView];
            if (contentView) {
                NSEdgeInsets safeInsets = contentView.safeAreaInsets;
                insets.left   = (int)safeInsets.left;
                insets.top    = (int)safeInsets.top;
                insets.right  = (int)safeInsets.right;
                insets.bottom = (int)safeInsets.bottom;
            }
        }
    }

    return insets;
}

czNativeWindow cz_window_get_native(czWindow *window) {
    czNativeWindow native = {0};
    if (!window) return native;

    native.ns_window = (__bridge void *)window->ns_window;
    if (window->ns_window) {
        native.ns_view = (__bridge void *)[window->ns_window contentView];
    }

    return native;
}

#endif // CEASY_WINDOW_COCOA


#ifdef CEASY_WINDOW_WINDOWS

#error TODO: windows support

#endif // CEASY_WINDOW_WINDOWS


#ifdef CEASY_WINDOW_X11

#error TODO: X11 support

#endif // CEASY_WINDOW_X11


#ifdef CEASY_WINDOW_WAYLAND

#error TODO: Wayland support

#endif // CEASY_WINDOW_WAYLAND
