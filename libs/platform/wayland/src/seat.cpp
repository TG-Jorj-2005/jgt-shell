#include "internal.hpp"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include <jgt/os/unique_fd.hpp>

namespace jgt::wayland::detail {
namespace {

using Kind = InputEvent::Kind;
constexpr wl_seat_listener seatListener{
    listen<Seat, &Seat::capabilities>, listen<Seat, &Seat::name>};
constexpr wl_pointer_listener pointerListener{
    listen<Seat, &Seat::pointerEnter>, listen<Seat, &Seat::pointerLeave>,
    listen<Seat, &Seat::motion>, listen<Seat, &Seat::button>, listen<Seat, &Seat::axis>,
    listen<Seat, &Seat::pointerFrame>, listen<Seat, &Seat::axisSource>, listen<Seat, &Seat::axisStop>,
    listen<Seat, &Seat::axisDiscrete>,
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
    listen<Seat, &Seat::axisValue>,
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
    listen<Seat, &Seat::axisDirection>,
#endif
#ifdef WL_POINTER_WARP_SINCE_VERSION
    // wl_pointer.warp needs wl_seat v11. display.cpp binds wl_seat at most at v9, so the
    // compositor never sends it. Raise that limit only after adding a handler here.
    nullptr,
#endif
};
constexpr wl_keyboard_listener keyboardListener{
    listen<Seat, &Seat::keymap>, listen<Seat, &Seat::keyboardEnter>, listen<Seat, &Seat::keyboardLeave>,
    listen<Seat, &Seat::key>, listen<Seat, &Seat::modifiers>, listen<Seat, &Seat::repeatInfo>};

struct ReadOnlyMapping {
    void* address;
    std::size_t length;
    ~ReadOnlyMapping() {
        if (address != MAP_FAILED) {
            ::munmap(address, length);
        }
    }
};

xkb_keymap* parseKeymap(xkb_context* context, const char* text, std::size_t length) {
    if (text[length - 1] != '\0') {
        return nullptr;
    }
    return xkb_keymap_new_from_buffer(context, text, length - 1, XKB_KEYMAP_FORMAT_TEXT_V1,
                                      XKB_KEYMAP_COMPILE_NO_FLAGS);
}

xkb_keymap* loadKeymap(xkb_context* context, int fd, std::uint32_t size) {
    struct stat status {};
    if (::fstat(fd, &status) < 0 || !S_ISREG(status.st_mode) || !validKeymapSize(size, status.st_size)) {
        return nullptr;
    }
    constexpr int immutable = F_SEAL_SHRINK | F_SEAL_WRITE;
    const auto seals = ::fcntl(fd, F_GET_SEALS);
    if (seals >= 0 && (seals & immutable) == immutable) {
        // Recheck after observing the seal, which could have been applied after the first fstat.
        if (::fstat(fd, &status) < 0 || !validKeymapSize(size, status.st_size)) {
            return nullptr;
        }
        const ReadOnlyMapping map{::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0), size};
        return map.address == MAP_FAILED ? nullptr :
               parseKeymap(context, static_cast<const char*>(map.address), size);
    }
    // A compositor may send an unsealed file. Snapshot it to avoid a SIGBUS if it shrinks.
    std::string snapshot(size, '\0');
    std::size_t offset = 0;
    while (offset < size) {
        const auto count = ::pread(fd, snapshot.data() + offset, size - offset, static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return nullptr;
        }
        offset += static_cast<std::size_t>(count);
    }
    return parseKeymap(context, snapshot.data(), size);
}

} // namespace

Seat::Seat(Connection& connection, wl_seat* native, std::uint64_t id)
    : connection(connection), id(id), native(native) {
    wl_seat_add_listener(native, &seatListener, this);
}

Seat::~Seat() {
    stopRepeat();
    cursor.reset();
    if (pointer) {
        if (wl_pointer_get_version(pointer) >= WL_POINTER_RELEASE_SINCE_VERSION) {
            wl_pointer_release(pointer);
        } else {
            wl_pointer_destroy(pointer);
        }
    }
    if (keyboard) {
        if (wl_keyboard_get_version(keyboard) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
            wl_keyboard_release(keyboard);
        } else {
            wl_keyboard_destroy(keyboard);
        }
    }
    if (wl_seat_get_version(native) >= WL_SEAT_RELEASE_SINCE_VERSION) {
        wl_seat_release(native);
    } else {
        wl_seat_destroy(native);
    }
}

void Seat::capabilities(std::uint32_t flags) {
    if ((flags & WL_SEAT_CAPABILITY_POINTER) != 0) {
        if (!pointer) {
            pointer = wl_seat_get_pointer(native);
            if (!pointer || wl_pointer_add_listener(pointer, &pointerListener, this) < 0) {
                connection.rejected({ErrorCode::WAYLAND_004, "Could not initialize the Wayland pointer"});
            }
        }
    } else if (pointer) {
        dropPointer();
    }
    if ((flags & WL_SEAT_CAPABILITY_KEYBOARD) != 0) {
        if (!keyboard) {
            keyboard = wl_seat_get_keyboard(native);
            if (!keyboard || wl_keyboard_add_listener(keyboard, &keyboardListener, this) < 0) {
                connection.rejected({ErrorCode::WAYLAND_004, "Could not initialize the Wayland keyboard"});
            }
        }
    } else if (keyboard) {
        dropKeyboard();
    }
}

void Seat::dropPointer() {
    if (!pointer) {
        return;
    }
    if (pointerFocus) {
        pointerLeave(0, nullptr);
        pointerFrame();
    }
    pointerEvents.clear();
    cursor.reset();
    if (wl_pointer_get_version(pointer) >= WL_POINTER_RELEASE_SINCE_VERSION) {
        wl_pointer_release(pointer);
    } else {
        wl_pointer_destroy(pointer);
    }
    pointer = nullptr;
}

void Seat::dropKeyboard() {
    if (!keyboard) {
        return;
    }
    keyboardLeave(0, nullptr);
    keyState.reset();
    rate = 0;
    if (wl_keyboard_get_version(keyboard) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
        wl_keyboard_release(keyboard);
    } else {
        wl_keyboard_destroy(keyboard);
    }
    keyboard = nullptr;
}

void Seat::pointerEnter(std::uint32_t serial, wl_surface* surface, wl_fixed_t sx, wl_fixed_t sy) {
    pointerFocus = connection.findSurface(surface);
    enterSerial = pointerFocus ? std::optional(serial) : std::nullopt;
    x = wl_fixed_to_double(sx);
    y = wl_fixed_to_double(sy);
    addPointer({.kind = Kind::PointerEnter, .serial = serial});
}

void Seat::pointerLeave(std::uint32_t serial, wl_surface*) {
    addPointer({.kind = Kind::PointerLeave, .serial = serial});
    if (pressSurface == pointerFocus) {
        pressSerial.reset();
    }
    pointerFocus = 0;
    enterSerial.reset();
}

void Seat::motion(std::uint32_t time, wl_fixed_t sx, wl_fixed_t sy) {
    x = wl_fixed_to_double(sx);
    y = wl_fixed_to_double(sy);
    addPointer({.kind = Kind::Motion, .timeMs = time});
}

void Seat::button(std::uint32_t serial, std::uint32_t time, std::uint32_t code, std::uint32_t state) {
    const bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
    if (pressed && pointerFocus) {
        pressSurface = pointerFocus;
        pressSerial = serial;
    }
    addPointer({.kind = Kind::Button, .serial = serial, .timeMs = time, .code = code, .pressed = pressed});
}

void Seat::axis(std::uint32_t time, std::uint32_t axis, wl_fixed_t value) {
    addPointer({.kind = Kind::Axis, .timeMs = time, .value = wl_fixed_to_double(value), .code = axis});
}

void Seat::axisSource(std::uint32_t source) { addPointer({.kind = Kind::AxisSource, .code = source}); }

void Seat::axisStop(std::uint32_t time, std::uint32_t axis) {
    addPointer({.kind = Kind::AxisStop, .timeMs = time, .code = axis});
}

void Seat::axisDiscrete(std::uint32_t axis, std::int32_t value) {
    addPointer({.kind = Kind::AxisDiscrete, .value = static_cast<double>(value), .code = axis});
}

void Seat::axisValue(std::uint32_t axis, std::int32_t value) {
    addPointer({.kind = Kind::AxisValue120, .value = static_cast<double>(value), .code = axis});
}

void Seat::axisDirection(std::uint32_t axis, std::uint32_t direction) {
    addPointer({.kind = Kind::AxisRelativeDirection, .value = static_cast<double>(direction), .code = axis});
}

void Seat::addPointer(InputEvent event) {
    if (!pointerFocus) {
        return;
    }
    if (pointerEvents.size() >= 256) {
        connection.rejected({ErrorCode::WAYLAND_004, "Wayland pointer frame exceeded its limit"});
        return;
    }
    event.surface = pointerFocus;
    event.seat = id;
    event.x = x;
    event.y = y;
    pointerEvents.push_back(std::move(event));
    if (wl_pointer_get_version(pointer) < WL_POINTER_FRAME_SINCE_VERSION) {
        pointerFrame();
    }
}

void Seat::pointerFrame() {
    if (pointerEvents.empty()) {
        return;
    }
    const auto surface = pointerEvents.back().surface;
    for (auto& event : pointerEvents) {
        connection.record(std::move(event));
    }
    pointerEvents.clear();
    connection.record({.kind = Kind::PointerFrame, .surface = surface, .seat = id});
}

void Seat::keymap(std::uint32_t format, int fd, std::uint32_t size) {
    os::UniqueFd source(fd);
    stopRepeat();
    keyState.reset();
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || !source) {
        connection.report(ErrorCode::WAYLAND_003, diagnostics::Level::Warn);
        return;
    }
    if (!context) {
        context.reset(xkb_context_new(static_cast<xkb_context_flags>(
            XKB_CONTEXT_NO_DEFAULT_INCLUDES | XKB_CONTEXT_NO_ENVIRONMENT_NAMES)));
        if (!context) {
            connection.report(ErrorCode::WAYLAND_004, diagnostics::Level::Error);
            return;
        }
        xkb_context_set_log_fn(context.get(), [](xkb_context*, xkb_log_level, const char*, va_list) {});
    }
    const Handle<xkb_keymap> map(loadKeymap(context.get(), source.get(), size));
    if (map) {
        keyState.reset(xkb_state_new(map.get()));
    }
    if (!keyState) {
        connection.report(ErrorCode::WAYLAND_004, diagnostics::Level::Error);
    }
}

void Seat::keyboardEnter(std::uint32_t serial, wl_surface* surface, wl_array*) {
    stopRepeat();
    keyFocus = connection.findSurface(surface);
    if (keyFocus) {
        connection.record({.kind = Kind::KeyboardEnter, .surface = keyFocus, .seat = id, .serial = serial});
    }
}

void Seat::keyboardLeave(std::uint32_t serial, wl_surface*) {
    stopRepeat();
    if (keyFocus) {
        connection.record({.kind = Kind::KeyboardLeave, .surface = keyFocus, .seat = id, .serial = serial});
        if (pressSurface == keyFocus) {
            pressSerial.reset();
        }
    }
    keyFocus = 0;
}

void Seat::key(std::uint32_t serial, std::uint32_t time, std::uint32_t code, std::uint32_t state) {
    if (!keyFocus || code > KEY_MAX) {
        return;
    }
    const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED && state != WL_KEYBOARD_KEY_STATE_RELEASED) {
        return;
    }
    emitKey(serial, time, code, pressed, false);
    if (pressed) {
        pressSurface = keyFocus;
        pressSerial = serial;
        stopRepeat();
        if (rate > 0 && keyState && xkb_keymap_key_repeats(xkb_state_get_keymap(keyState.get()), code + 8)) {
            repeatingKey = code;
            repeatSerial = serial;
            repeatTime = time + static_cast<std::uint32_t>(delay);
            scheduleRepeat(std::chrono::milliseconds(delay));
        }
    } else if (repeatingKey == code) {
        stopRepeat();
    }
}

void Seat::modifiers(std::uint32_t serial, std::uint32_t depressed, std::uint32_t latched,
                     std::uint32_t locked, std::uint32_t group) {
    if (keyState) {
        xkb_state_update_mask(keyState.get(), depressed, latched, locked, 0, 0, group);
    }
    if (keyFocus) {
        connection.record({.kind = Kind::Modifiers, .surface = keyFocus, .seat = id, .serial = serial,
                          .depressed = depressed, .latched = latched, .locked = locked, .group = group});
    }
}

void Seat::repeatInfo(int newRate, int newDelay) {
    stopRepeat();
    rate = std::clamp(newRate, 0, 1000);
    delay = std::max(newDelay, 0);
}

void Seat::scheduleRepeat(core::MonoDuration duration) {
    auto timer = connection.loop.after(duration, [this] {
        if (!repeatingKey || !keyFocus || connection.failure) {
            return;
        }
        emitKey(repeatSerial, repeatTime, *repeatingKey, true, true);
        const auto interval = std::chrono::milliseconds(1000 / rate);
        repeatTime += static_cast<std::uint32_t>(interval.count());
        scheduleRepeat(interval);
    });
    if (timer) {
        repeatTimer = std::move(*timer);
    } else {
        stopRepeat();
        connection.report(ErrorCode::WAYLAND_004, diagnostics::Level::Error, timer.error().systemError);
    }
}

void Seat::stopRepeat() {
    repeatTimer.cancel();
    repeatingKey.reset();
}

void Seat::emitKey(std::uint32_t serial, std::uint32_t time, std::uint32_t code, bool pressed, bool repeat) {
    InputEvent event{.kind = Kind::Key, .surface = keyFocus, .seat = id, .serial = serial,
                     .timeMs = time, .code = code, .pressed = pressed, .repeated = repeat};
    if (keyState) {
        event.keysym = xkb_state_key_get_one_sym(keyState.get(), code + 8);
        if (pressed) {
            std::array<char, 64> text{};
            const int length = xkb_state_key_get_utf8(keyState.get(), code + 8, text.data(), text.size());
            if (length > 0 && static_cast<std::size_t>(length) < text.size()) {
                event.text.assign(text.data(), static_cast<std::size_t>(length));
            }
        }
    }
    connection.record(std::move(event));
}

Result<void> Seat::setCursor(Cursor shape) {
    if (!connection.caps.cursorShape) {
        return {};
    }
    if (!pointer || !enterSerial) {
        return invalid("Wayland pointer has no focused surface");
    }
    std::uint32_t value;
    switch (shape) {
    case Cursor::Default: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT; break;
    case Cursor::Pointer: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER; break;
    case Cursor::Text: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT; break;
    case Cursor::Crosshair: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR; break;
    case Cursor::Move: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE; break;
    case Cursor::Wait: value = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT; break;
    default: return invalid("Invalid cursor shape");
    }
    if (!cursor) {
        cursor.reset(wp_cursor_shape_manager_v1_get_pointer(connection.cursorShape.get(), pointer));
        if (!cursor) {
            return invalid("Could not create the Wayland cursor shape device");
        }
    }
    wp_cursor_shape_device_v1_set_shape(cursor.get(), *enterSerial, value);
    return {};
}

void Seat::invalidate(std::uint64_t surface) {
    if (pointerFocus == surface) {
        pointerFocus = 0;
        enterSerial.reset();
    }
    if (keyFocus == surface) {
        keyFocus = 0;
        stopRepeat();
    }
    if (pressSurface == surface) {
        pressSerial.reset();
    }
    std::erase_if(pointerEvents, [surface](const InputEvent& event) { return event.surface == surface; });
    std::erase_if(connection.events, [surface](const InputEvent& event) { return event.surface == surface; });
}

} // namespace jgt::wayland::detail
