#include "auth.hpp"
#include "password.hpp"
#include "ext-session-lock-client-protocol.h"

#include <jgt/core/error_codes.hpp>

#include <algorithm>
#include <cairo.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <map>
#include <memory>
#include <poll.h>
#include <signal.h>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#if defined(__SANITIZE_ADDRESS__)
#define JGT_LOCK_LEAK_CHECK 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define JGT_LOCK_LEAK_CHECK 1
#endif
#endif

namespace jgt::lock {
namespace {

using Clock = std::chrono::steady_clock;

int report(ErrorCode code) {
    const auto& info = *errorInfo(code);
    std::fprintf(stderr, "%.*s %.*s\n", static_cast<int>(info.id.size()), info.id.data(),
                 static_cast<int>(info.title.size()), info.title.data());
    return static_cast<int>(code) - static_cast<int>(ErrorCode::LOCK_001) + 1;
}

template <auto Destroy>
struct Delete {
    template <class T>
    void operator()(T* object) const { Destroy(object); }
};

template <class T, auto Destroy>
using Handle = std::unique_ptr<T, Delete<Destroy>>;

struct File {
    int fd;
    ~File() { if (fd >= 0) close(fd); }
};

struct Mapping {
    void* data;
    std::size_t length;
    ~Mapping() { if (data != MAP_FAILED) munmap(data, length); }
};

struct Signals {
    bool stop = false;
    bool child = false;
};

Signals consumeSignals(int fd) {
    Signals signals;
    signalfd_siginfo event{};
    while (true) {
        const auto count = read(fd, &event, sizeof(event));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count != sizeof(event)) {
            return signals;
        }
        if (event.ssi_signo == SIGCHLD) {
            signals.child = true;
        } else {
            signals.stop = true;
        }
    }
}

enum class View { securing, ready, entered, checking, rejected, full };

void releaseOutput(wl_output* output) {
    if (wl_output_get_version(output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
        wl_output_release(output);
    } else {
        wl_output_destroy(output);
    }
}

struct Output {
    Handle<wl_output, releaseOutput> native;
    Handle<wl_surface, wl_surface_destroy> surface;
    Handle<ext_session_lock_surface_v1, ext_session_lock_surface_v1_destroy> role;
    int width = 0;
    int height = 0;
};

struct Seat {
    Handle<wl_seat, wl_seat_release> native;
    Handle<wl_keyboard, wl_keyboard_release> keyboard;
    Handle<xkb_state, xkb_state_unref> state;
    wl_surface* focus = nullptr;
};

struct ScreenText {
    const char* heading;
    const char* detail;
    bool error;
};

ScreenText textFor(View view) {
    switch (view) {
    case View::securing: return {"Securing session", "", false};
    case View::ready: return {"Session locked", "Type your password and press Enter", false};
    case View::entered: return {"Session locked", "Password entered  /  Enter to submit  /  Esc to clear", false};
    case View::checking: return {"Session locked", "Checking password  /  Esc to cancel", false};
    case View::rejected: return {"Session locked", "Authentication failed. Wait to retry.", true};
    case View::full: return {"Session locked", "Input full. Use Backspace or Escape.", true};
    }
    std::abort();
}

void centered(cairo_t* context, const char* text, double width, double y, double size) {
    cairo_set_font_size(context, size);
    cairo_text_extents_t extents{};
    cairo_text_extents(context, text, &extents);
    cairo_move_to(context, (width - extents.width) / 2 - extents.x_bearing, y);
    cairo_show_text(context, text);
}

bool draw(Output& output, wl_shm* shm, View view) {
    const auto stride = cairo_format_stride_for_width(CAIRO_FORMAT_RGB24, output.width);
    constexpr int maxBytes = 256 * 1024 * 1024;
    if (stride <= 0 || output.height <= 0 || output.height > maxBytes / stride) {
        return false;
    }
    const auto size = stride * output.height;
    const File file{memfd_create("jgt-lock-surface", MFD_CLOEXEC | MFD_ALLOW_SEALING)};
    if (file.fd < 0 || ftruncate(file.fd, size) < 0 || posix_fallocate(file.fd, 0, size) != 0 ||
        fcntl(file.fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW) < 0) {
        return false;
    }
    const Mapping map{mmap(nullptr, static_cast<std::size_t>(size), PROT_READ | PROT_WRITE,
                           MAP_SHARED, file.fd, 0), static_cast<std::size_t>(size)};
    if (map.data == MAP_FAILED) {
        return false;
    }
    const Handle<cairo_surface_t, cairo_surface_destroy> image(cairo_image_surface_create_for_data(
        static_cast<unsigned char*>(map.data), CAIRO_FORMAT_RGB24, output.width, output.height, stride));
    const Handle<cairo_t, cairo_destroy> context(cairo_create(image.get()));
    const auto screen = textFor(view);
    cairo_set_source_rgb(context.get(), 0.058, 0.085, 0.12);
    cairo_paint(context.get());
    cairo_select_font_face(context.get(), "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(context.get(), 0.94, 0.96, 0.98);
    const auto mid = output.height / 2.0;
    centered(context.get(), screen.heading, output.width, mid, std::min(32.0, output.width / 12.0));
    if (screen.error) {
        cairo_set_source_rgb(context.get(), 1.0, 0.65, 0.49);
    } else {
        cairo_set_source_rgb(context.get(), 0.72, 0.79, 0.85);
    }
    centered(context.get(), screen.detail, output.width, mid + 33, std::min(16.0, output.width / 31.0));
    cairo_surface_flush(image.get());
    if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS || cairo_surface_status(image.get()) != CAIRO_STATUS_SUCCESS) {
        return false;
    }

    const Handle<wl_shm_pool, wl_shm_pool_destroy> pool(wl_shm_create_pool(shm, file.fd, size));
    if (!pool) {
        return false;
    }
    const Handle<wl_buffer, wl_buffer_destroy> buffer(wl_shm_pool_create_buffer(
        pool.get(), 0, output.width, output.height, stride, WL_SHM_FORMAT_XRGB8888));
    if (!buffer) {
        return false;
    }
    wl_surface_attach(output.surface.get(), buffer.get(), 0, 0);
    wl_surface_damage(output.surface.get(), 0, 0, output.width, output.height);
    wl_surface_commit(output.surface.get());
    // Each commit owns fresh backing storage. The compositor can retain it after wl_buffer.destroy.
    return true;
}

class Locker {
public:
    explicit Locker(const File& signals) : signalFd_(signals.fd) {}

    ~Locker() {
        // Disconnecting after confirmation leaves the compositor locked.
        if (lock_) {
            wl_proxy_destroy(reinterpret_cast<wl_proxy*>(lock_));
        }
    }

    int run(const char* service) {
        if (!password_.available()) {
            return report(ErrorCode::LOCK_004);
        }
        display_.reset(wl_display_connect(nullptr));
        if (!display_ || !xkb_) {
            return report(ErrorCode::LOCK_006);
        }
        // Keymap parser diagnostics may include compositor-supplied text.
        xkb_context_set_log_fn(xkb_.get(), [](xkb_context*, xkb_log_level, const char*, va_list) {});
        registry_.reset(wl_display_get_registry(display_.get()));
        if (!registry_ || wl_registry_add_listener(registry_.get(), &registryListener_, this) < 0 ||
            wl_display_roundtrip(display_.get()) < 0) {
            return report(ErrorCode::LOCK_006);
        }
        if (!manager_) {
            return report(ErrorCode::LOCK_001);
        }
        if (!compositor_ || !shm_ || broken_) {
            return report(ErrorCode::LOCK_006);
        }
        if (consumeSignals(signalFd_).stop) {
            return EXIT_FAILURE;
        }
        auth_ = makeAuthenticator(service);
        lock_ = ext_session_lock_manager_v1_lock(manager_.get());
        if (!lock_ || ext_session_lock_v1_add_listener(lock_, &lockListener_, this) < 0) {
            return report(ErrorCode::LOCK_006);
        }
        for (auto& [name, output] : outputs_) {
            makeSurface(output);
        }
        return loop();
    }

private:
    static void global(void* data, wl_registry* registry, std::uint32_t name,
                       const char* interface, std::uint32_t version) {
        auto& self = *static_cast<Locker*>(data);
        const std::string_view type(interface);
        if (type == ext_session_lock_manager_v1_interface.name && !self.manager_) {
            self.manager_.reset(static_cast<ext_session_lock_manager_v1*>(
                wl_registry_bind(registry, name, &ext_session_lock_manager_v1_interface, 1)));
        } else if (type == wl_compositor_interface.name && !self.compositor_) {
            self.compositor_.reset(static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, 1)));
        } else if (type == wl_shm_interface.name && !self.shm_) {
            self.shm_.reset(static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1)));
        } else if (type == wl_output_interface.name) {
            auto [entry, added] = self.outputs_.try_emplace(name);
            auto& output = entry->second;
            if (added) {
                output.native.reset(static_cast<wl_output*>(wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 3U))));
                self.broken_ |= !output.native;
                if (self.lock_ && !self.finished_ && !self.broken_) {
                    self.makeSurface(output);
                }
            }
        } else if (type == wl_seat_interface.name && version >= 5) {
            auto [entry, added] = self.seats_.try_emplace(name);
            auto& seat = entry->second;
            if (added) {
                seat.native.reset(static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, 5)));
                self.broken_ |= !seat.native || wl_seat_add_listener(seat.native.get(), &seatListener_, &self) < 0;
            }
        }
    }

    static void remove(void* data, wl_registry*, std::uint32_t name) {
        auto& self = *static_cast<Locker*>(data);
        if (auto output = self.outputs_.find(name); output != self.outputs_.end()) {
            for (auto& [seatName, seat] : self.seats_) {
                if (seat.focus && seat.focus == output->second.surface.get()) {
                    seat.focus = nullptr;
                    self.loseInput(seat);
                }
            }
            self.outputs_.erase(output);
        }
        if (auto seat = self.seats_.find(name); seat != self.seats_.end()) {
            self.loseInput(seat->second);
            self.seats_.erase(seat);
        }
    }

    void makeSurface(Output& output) {
        output.surface.reset(wl_compositor_create_surface(compositor_.get()));
        if (output.surface) {
            output.role.reset(ext_session_lock_v1_get_lock_surface(lock_, output.surface.get(), output.native.get()));
        }
        broken_ |= !output.role || ext_session_lock_surface_v1_add_listener(output.role.get(), &surfaceListener_, this) < 0;
    }

    static void configure(void* data, ext_session_lock_surface_v1* role, std::uint32_t serial,
                          std::uint32_t width, std::uint32_t height) {
        auto& self = *static_cast<Locker*>(data);
        if (self.finished_ || self.broken_) {
            return;
        }
        const auto found = std::ranges::find_if(self.outputs_, [role](const auto& entry) {
            return entry.second.role.get() == role;
        });
        if (found == self.outputs_.end() || width == 0 || height == 0 ||
            width > static_cast<unsigned>(std::numeric_limits<int>::max()) ||
            height > static_cast<unsigned>(std::numeric_limits<int>::max())) {
            self.broken_ = true;
            return;
        }
        auto& output = found->second;
        output.width = static_cast<int>(width);
        output.height = static_cast<int>(height);
        ext_session_lock_surface_v1_ack_configure(role, serial);
        self.broken_ |= !draw(output, self.shm_.get(), self.view_);
    }

    static void locked(void* data, ext_session_lock_v1*) {
        auto& self = *static_cast<Locker*>(data);
        self.locked_ = true;
        if (!self.finished_ && !self.broken_) {
            std::puts("locked");
            std::fflush(stdout);
            self.setView(View::ready);
        }
    }

    static void finished(void* data, ext_session_lock_v1*) {
        auto& self = *static_cast<Locker*>(data);
        self.finished_ = true;
    }

    static void capabilities(void* data, wl_seat* native, std::uint32_t caps) {
        auto& self = *static_cast<Locker*>(data);
        auto it = std::ranges::find_if(self.seats_, [native](const auto& entry) {
            return entry.second.native.get() == native;
        });
        if (it == self.seats_.end()) {
            return;
        }
        auto& seat = it->second;
        if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0) {
            if (!seat.keyboard) {
                seat.keyboard.reset(wl_seat_get_keyboard(native));
                self.broken_ |= !seat.keyboard ||
                    wl_keyboard_add_listener(seat.keyboard.get(), &keyboardListener_, &self) < 0;
            }
        } else if (seat.keyboard) {
            seat.keyboard.reset();
            seat.state.reset();
            seat.focus = nullptr;
            self.loseInput(seat);
        }
    }

    Seat* seatFor(wl_keyboard* keyboard) {
        const auto found = std::ranges::find_if(seats_, [keyboard](const auto& entry) {
            return entry.second.keyboard.get() == keyboard;
        });
        return found == seats_.end() ? nullptr : &found->second;
    }

    static void keymap(void* data, wl_keyboard* keyboard, std::uint32_t format, int fd, std::uint32_t size) {
        const File file{fd};
        auto& self = *static_cast<Locker*>(data);
        auto* seat = self.seatFor(keyboard);
        if (!seat) {
            return;
        }
        seat->state.reset();
        self.loseInput(*seat);
        struct stat status {};
        if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size < 2 || size > 1024 * 1024 ||
            fstat(file.fd, &status) < 0 || !S_ISREG(status.st_mode) || status.st_size < size) {
            return;
        }
        // Copy the keymap so compositor-side truncation cannot SIGBUS the locker.
        std::string text(size, '\0');
        std::size_t offset = 0;
        while (offset < size) {
            const auto count = pread(file.fd, text.data() + offset, size - offset, static_cast<off_t>(offset));
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                return;
            }
            offset += static_cast<std::size_t>(count);
        }
        if (text.back() != '\0') {
            return;
        }
        const Handle<xkb_keymap, xkb_keymap_unref> parsed(xkb_keymap_new_from_buffer(
            self.xkb_.get(), text.data(), text.size() - 1, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS));
        if (parsed) {
            seat->state.reset(xkb_state_new(parsed.get()));
        }
    }

    static void enter(void* data, wl_keyboard* keyboard, std::uint32_t, wl_surface* surface, wl_array*) {
        auto& self = *static_cast<Locker*>(data);
        if (auto* seat = self.seatFor(keyboard)) {
            const bool ownSurface = surface && std::ranges::any_of(self.outputs_, [surface](const auto& entry) {
                return entry.second.surface.get() == surface;
            });
            auto* nextFocus = ownSurface ? surface : nullptr;
            if (seat->focus != nextFocus) {
                self.loseInput(*seat);
                seat->focus = nextFocus;
            }
        }
    }

    static void leave(void* data, wl_keyboard* keyboard, std::uint32_t, wl_surface*) {
        auto& self = *static_cast<Locker*>(data);
        if (auto* seat = self.seatFor(keyboard)) {
            seat->focus = nullptr;
            self.loseInput(*seat);
        }
    }

    static void modifiers(void* data, wl_keyboard* keyboard, std::uint32_t, std::uint32_t depressed,
                          std::uint32_t latched, std::uint32_t lockedMods, std::uint32_t group) {
        auto& self = *static_cast<Locker*>(data);
        if (const auto* seat = self.seatFor(keyboard); seat && seat->state) {
            xkb_state_update_mask(seat->state.get(), depressed, latched, lockedMods, 0, 0, group);
        }
    }

    static void key(void* data, wl_keyboard* keyboard, std::uint32_t, std::uint32_t,
                    std::uint32_t code, std::uint32_t state) {
        auto& self = *static_cast<Locker*>(data);
        auto* seat = self.seatFor(keyboard);
        if (!self.locked_ || self.finished_ || self.broken_ || !seat || !seat->focus || !seat->state ||
            state != WL_KEYBOARD_KEY_STATE_PRESSED || code > std::numeric_limits<std::uint32_t>::max() - 8) {
            return;
        }
        self.input(*seat, code + 8);
    }

    void input(Seat& seat, xkb_keycode_t code) {
        auto* state = seat.state.get();
        const auto symbol = xkb_state_key_get_one_sym(state, code);
        if (symbol == XKB_KEY_Escape) {
            cancelInput();
            return;
        }
        if (view_ == View::checking || view_ == View::rejected) {
            return;
        }
        if (inputSeat_ != &seat) {
            clearInput();
            inputSeat_ = &seat;
        }
        switch (symbol) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (auth_->start(password_)) {
                deadline_ = Clock::now() + std::chrono::seconds(30);
                setView(View::checking);
            } else {
                reject(AuthResult::error);
            }
            return;
        case XKB_KEY_BackSpace:
            password_.eraseLast();
            setView(password_.size() == 0 ? View::ready : View::entered);
            return;
        default:
            break;
        }
        const auto unicode = xkb_state_key_get_utf32(state, code);
        if (unicode < 0x20 || (unicode >= 0x7f && unicode <= 0x9f)) {
            return;
        }
        const auto count = xkb_state_key_get_utf8(state, code, nullptr, 0);
        if (count <= 0) {
            return;
        }
        const auto length = static_cast<std::size_t>(count);
        if (length > password_.remaining()) {
            if (view_ != View::full) {
                (void)report(ErrorCode::LOCK_005);
            }
            setView(View::full);
            return;
        }
        if (xkb_state_key_get_utf8(state, code, password_.tail(), length + 1) != count ||
            !password_.commit(length)) {
            clearInput();
            return;
        }
        setView(View::entered);
    }

    void clearInput() {
        password_.clear();
        inputSeat_ = nullptr;
        if (view_ == View::entered || view_ == View::full) {
            setView(View::ready);
        }
    }

    void loseInput(const Seat& seat) {
        if (inputSeat_ == &seat) {
            cancelInput();
        }
    }

    void cancelInput() {
        if (view_ == View::checking) {
            auth_->cancel();
            reject(AuthResult::denied);
        } else {
            clearInput();
        }
    }

    void reject(AuthResult result) {
        clearInput();
        if (result == AuthResult::error) {
            (void)report(ErrorCode::LOCK_004);
        }
        deadline_ = Clock::now() + backoff_.failure();
        setView(View::rejected);
    }

    void setView(View view) {
        if (view_ == view || finished_ || broken_) {
            return;
        }
        view_ = view;
        // Apply visual changes once per dispatch batch, including bursts of keyboard events.
        redraw_ = true;
    }

    int loop() {
        const auto displayFd = wl_display_get_fd(display_.get());
        while (true) {
            if (wl_display_dispatch_pending(display_.get()) < 0 || broken_) {
                return report(ErrorCode::LOCK_006);
            }
            if (finished_) {
                return report(ErrorCode::LOCK_003);
            }
            const auto signals = consumeSignals(signalFd_);
            if (signals.stop) {
                return EXIT_FAILURE;
            }
            if (signals.child) {
                if (const auto result = auth_->reap(); result && view_ == View::checking) {
                    if (*result == AuthResult::success && deadline_ && Clock::now() < *deadline_ &&
                        inputSeat_ && inputSeat_->focus && inputSeat_->state) {
                        if (consumeSignals(signalFd_).stop) {
                            return EXIT_FAILURE;
                        }
                        locked_ = false;
                        ext_session_lock_v1_unlock_and_destroy(lock_);
                        lock_ = nullptr;
                        outputs_.clear();
                        return wl_display_roundtrip(display_.get()) < 0 ? report(ErrorCode::LOCK_006) : EXIT_SUCCESS;
                    }
                    reject(*result == AuthResult::success ? AuthResult::error : *result);
                }
            }

            const auto now = Clock::now();
            if (deadline_ && now >= *deadline_) {
                deadline_.reset();
                if (view_ == View::checking) {
                    auth_->cancel();
                    reject(AuthResult::error);
                } else if (view_ == View::rejected) {
                    setView(View::ready);
                }
            }
            if (redraw_) {
                redraw_ = false;
                for (auto& [name, output] : outputs_) {
                    if (output.width && !draw(output, shm_.get(), view_)) {
                        return report(ErrorCode::LOCK_006);
                    }
                }
            }

            if (wl_display_prepare_read(display_.get()) < 0) {
                continue;
            }
            short events = POLLIN;
            if (wl_display_flush(display_.get()) < 0) {
                if (errno != EAGAIN) {
                    wl_display_cancel_read(display_.get());
                    return report(ErrorCode::LOCK_006);
                }
                events |= POLLOUT;
            }
            pollfd fds[]{{displayFd, events, 0}, {signalFd_, POLLIN, 0}};
            const auto timeout = deadline_ ? static_cast<int>(std::max<std::int64_t>(0,
                std::chrono::ceil<std::chrono::milliseconds>(*deadline_ - Clock::now()).count())) : -1;
            const auto result = poll(fds, 2, timeout);
            if (result > 0 && (fds[0].revents & POLLIN) != 0) {
                if (wl_display_read_events(display_.get()) < 0) {
                    return report(ErrorCode::LOCK_006);
                }
            } else {
                wl_display_cancel_read(display_.get());
            }
            if ((result < 0 && errno != EINTR) ||
                ((fds[0].revents | fds[1].revents) & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                return report(ErrorCode::LOCK_006);
            }
        }
    }

    static constexpr wl_registry_listener registryListener_{global, remove};
    static constexpr ext_session_lock_v1_listener lockListener_{locked, finished};
    static constexpr ext_session_lock_surface_v1_listener surfaceListener_{configure};
    static constexpr wl_seat_listener seatListener_{capabilities, [](void*, wl_seat*, const char*) {}};
    static constexpr wl_keyboard_listener keyboardListener_{
        keymap, enter, leave, key, modifiers, [](void*, wl_keyboard*, std::int32_t, std::int32_t) {}};

    int signalFd_;
    Password password_;
    Backoff backoff_;
    std::optional<Clock::time_point> deadline_;
    Handle<wl_display, wl_display_disconnect> display_;
    Handle<wl_registry, wl_registry_destroy> registry_;
    Handle<ext_session_lock_manager_v1, ext_session_lock_manager_v1_destroy> manager_;
    Handle<wl_compositor, wl_compositor_destroy> compositor_;
    Handle<wl_shm, wl_shm_destroy> shm_;
    Handle<xkb_context, xkb_context_unref> xkb_{xkb_context_new(XKB_CONTEXT_NO_FLAGS)};
    std::map<std::uint32_t, Output> outputs_;
    std::map<std::uint32_t, Seat> seats_;
    Seat* inputSeat_ = nullptr;
    std::unique_ptr<Authenticator> auth_;
    ext_session_lock_v1* lock_ = nullptr;
    View view_ = View::securing;
    bool locked_ = false;
    bool finished_ = false;
    bool broken_ = false;
    bool redraw_ = false;
};

} // namespace
} // namespace jgt::lock

int main(int argc, char** argv) {
    using namespace jgt::lock;
    const char* service = "jgt-lock";
    if (argc == 3 && std::string_view(argv[1]) == "--pam-service") {
        service = argv[2];
    } else if (argc != 1) {
        std::fputs("Usage: jgt-lock [--pam-service NAME]\n", stderr);
        return 64;
    }

    try {
        if (!pamServiceExists(service)) {
            return report(jgt::ErrorCode::LOCK_002);
        }
        sigset_t mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGTERM);
        sigaddset(&mask, SIGINT);
        sigaddset(&mask, SIGCHLD);
        struct sigaction action {};
        action.sa_handler = SIG_DFL;
        sigemptyset(&action.sa_mask);
        if (prctl(PR_SET_DUMPABLE, 0) < 0 || sigprocmask(SIG_BLOCK, &mask, nullptr) < 0 ||
            sigaction(SIGCHLD, &action, nullptr) < 0 || sigaction(SIGINT, &action, nullptr) < 0 ||
            sigaction(SIGTERM, &action, nullptr) < 0) {
            return report(jgt::ErrorCode::LOCK_004);
        }
        action.sa_handler = SIG_IGN;
        if (sigaction(SIGPIPE, &action, nullptr) < 0 || unsetenv("WAYLAND_DEBUG") < 0 ||
            unsetenv("__EGL_VENDOR_LIBRARY_FILENAMES") < 0) {
            return report(jgt::ErrorCode::LOCK_004);
        }
        wl_log_set_handler_client([](const char*, va_list) {});
        const File signals{signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK)};
        if (signals.fd < 0) {
            return report(jgt::ErrorCode::LOCK_004);
        }
        const auto status = Locker(signals).run(service);
#ifdef JGT_LOCK_LEAK_CHECK
        // Leak-checked builds only: release cairo's process-wide font caches once every cairo object
        // is gone, so LeakSanitizer reports only the locker's own allocations.
        cairo_debug_reset_static_data();
#endif
        return status;
    } catch (...) {
        return report(jgt::ErrorCode::LOCK_006);
    }
}
