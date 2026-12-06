#include "doctor.hpp"
#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::ctl {
namespace {
namespace fs = std::filesystem;
using namespace std::chrono;
using os::UniqueFd;
constexpr auto timeout = milliseconds(400);

std::string_view env(const char* key) {
    const auto* value = std::getenv(key);
    return value ? value : "";
}

bool ready(int fd, short events, core::MonoTime deadline) {
    while (true) {
        const auto remaining = ceil<milliseconds>(deadline - core::MonoClock::now());
        if (remaining <= milliseconds::zero()) return false;
        pollfd waiter{fd, events, 0};
        const int result = ::poll(&waiter, 1, static_cast<int>(remaining.count()));
        if (result < 0 && errno == EINTR) continue;
        return result > 0 && ((waiter.revents & events) != 0 ||
            (events == POLLIN && (waiter.revents & POLLHUP) != 0));
    }
}

bool isSocket(const fs::path& path) {
    std::error_code ec;
    return path.is_absolute() && fs::is_socket(path, ec);
}

UniqueFd connectSocket(const fs::path& path, core::MonoTime deadline) {
    sockaddr_un address{};
    const auto& name = path.native();
    if (!path.is_absolute() || name.size() >= sizeof(address.sun_path)) return UniqueFd{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, name.c_str(), name.size() + 1);
    UniqueFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!fd) return fd;
    if (::connect(fd.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) return fd;
    if (errno != EINPROGRESS || !ready(fd.get(), POLLOUT, deadline)) return UniqueFd{};
    int error = 0;
    socklen_t size = sizeof(error);
    if (::getsockopt(fd.get(), SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error) return UniqueFd{};
    return fd;
}

struct Registry {
    std::array<std::uint32_t, 9> versions{};
    bool done = false;
};

constexpr std::array globals{"wl_compositor", "wl_shm", "zwlr_layer_shell_v1", "ext_session_lock_manager_v1",
    "ext_data_control_manager_v1", "zwlr_data_control_manager_v1", "wp_presentation",
    "wp_viewporter", "wp_fractional_scale_manager_v1"};

void registryGlobal(void* data, wl_registry*, std::uint32_t, const char* name, std::uint32_t version) {
    const auto index = std::ranges::find(globals, std::string_view(name)) - globals.begin();
    if (index != std::ssize(globals)) {
        auto& current = static_cast<Registry*>(data)->versions[static_cast<std::size_t>(index)];
        current = std::max(current, version);
    }
}

Json waylandGlobals(UniqueFd fd, core::MonoTime deadline) {
    // Load only for a registry query. The standalone CLI has no Wayland or EGL link edge.
    const std::unique_ptr<void, decltype([](void* handle) { ::dlclose(handle); })>
        library(::dlopen("libwayland-client.so.0", RTLD_LOCAL | RTLD_NOW));
    if (!library) return nullptr;

#define JGT_WL_FUNCTION(name) \
    const auto name = reinterpret_cast<decltype(&::name)>(::dlsym(library.get(), #name)); \
    if (!name) return nullptr
    JGT_WL_FUNCTION(wl_display_connect_to_fd);
    JGT_WL_FUNCTION(wl_display_disconnect);
    JGT_WL_FUNCTION(wl_display_get_fd);
    JGT_WL_FUNCTION(wl_display_flush);
    JGT_WL_FUNCTION(wl_display_dispatch_pending);
    JGT_WL_FUNCTION(wl_display_prepare_read);
    JGT_WL_FUNCTION(wl_display_cancel_read);
    JGT_WL_FUNCTION(wl_display_read_events);
    JGT_WL_FUNCTION(wl_proxy_marshal_flags);
    JGT_WL_FUNCTION(wl_proxy_add_listener);
    JGT_WL_FUNCTION(wl_proxy_destroy);
#undef JGT_WL_FUNCTION
    const auto* registryType = static_cast<const wl_interface*>(::dlsym(library.get(), "wl_registry_interface"));
    const auto* callbackType = static_cast<const wl_interface*>(::dlsym(library.get(), "wl_callback_interface"));
    if (!registryType || !callbackType) return nullptr;

    Registry result;
    const std::unique_ptr<wl_display, decltype(wl_display_disconnect)>
        display(wl_display_connect_to_fd(fd.release()), wl_display_disconnect);
    if (!display) return nullptr;
    auto* proxy = reinterpret_cast<wl_proxy*>(display.get());
    const std::unique_ptr<wl_proxy, decltype(wl_proxy_destroy)>
        registry(wl_proxy_marshal_flags(proxy, WL_DISPLAY_GET_REGISTRY, registryType, 1, 0, nullptr), wl_proxy_destroy),
        callback(wl_proxy_marshal_flags(proxy, WL_DISPLAY_SYNC, callbackType, 1, 0, nullptr), wl_proxy_destroy);
    constexpr wl_registry_listener registryListener{registryGlobal, [](void*, wl_registry*, std::uint32_t) {}};
    constexpr wl_callback_listener syncListener{[](void* data, wl_callback*, std::uint32_t) {
        static_cast<Registry*>(data)->done = true;
    }};
    if (!registry || !callback ||
        wl_proxy_add_listener(registry.get(), reinterpret_cast<void (**)(void)>(
            const_cast<wl_registry_listener*>(&registryListener)), &result) < 0 ||
        wl_proxy_add_listener(callback.get(), reinterpret_cast<void (**)(void)>(
            const_cast<wl_callback_listener*>(&syncListener)), &result) < 0) return nullptr;
    while (wl_display_flush(display.get()) < 0) {
        if (errno != EAGAIN || !ready(wl_display_get_fd(display.get()), POLLOUT, deadline)) return nullptr;
    }
    while (!result.done && core::MonoClock::now() < deadline) {
        if (wl_display_prepare_read(display.get()) == 0) {
            if (!ready(wl_display_get_fd(display.get()), POLLIN, deadline)) {
                wl_display_cancel_read(display.get());
                return nullptr;
            }
            if (wl_display_read_events(display.get()) < 0) return nullptr;
        }
        if (wl_display_dispatch_pending(display.get()) < 0) return nullptr;
    }
    if (!result.done) return nullptr;
    Json observed = Json::object();
    for (std::size_t i = 0; i < globals.size(); ++i) {
        if (result.versions[i]) observed[globals[i]] = result.versions[i];
    }
    return observed;
}

Json niriVersion(int fd, core::MonoTime deadline) {
    constexpr std::string_view request = "\"Version\"\n";
    std::size_t offset = 0;
    while (offset < request.size() && ready(fd, POLLOUT, deadline)) {
        const auto sent = ::send(fd, request.data() + offset, request.size() - offset, MSG_NOSIGNAL);
        if (sent > 0) offset += static_cast<std::size_t>(sent);
        else if (sent == 0 || (errno != EINTR && errno != EAGAIN)) break;
    }
    if (offset != request.size()) return nullptr;

    std::string line;
    std::array<char, 1024> bytes{};
    while (line.size() < 4096 && ready(fd, POLLIN, deadline)) {
        const auto received = ::recv(fd, bytes.data(), std::min(bytes.size(), 4096 - line.size()), 0);
        if (received < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (received <= 0) break;
        line.append(bytes.data(), static_cast<std::size_t>(received));
        const auto newline = line.find('\n');
        if (newline == line.npos) continue;
        if (newline >= 4096) break;
        const auto json = core::detail::BoundedJson::parse(std::string_view(line).substr(0, newline), 8);
        if (!json || !json->is_object() || json->size() != 1 || !json->contains("Ok")) break;
        const auto& response = (*json)["Ok"];
        if (!response.is_object() || response.size() != 1) break;
        const auto version = response.value("Version", Json(nullptr));
        if (token(version, 80, "._-+ ()")) return version;
        break;
    }
    return nullptr;
}

using Bus = std::unique_ptr<sd_bus, decltype(&sd_bus_unref)>;
using Message = std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)>;

Bus openBus(bool system) {
    Bus bus(nullptr, sd_bus_unref);
    auto address = std::string(env(system ? "DBUS_SYSTEM_BUS_ADDRESS" : "DBUS_SESSION_BUS_ADDRESS"));
    if (address.empty()) {
        if (system) address = "unix:path=/run/dbus/system_bus_socket";
        else {
            const fs::path runtime(env("XDG_RUNTIME_DIR"));
            if (!runtime.is_absolute() || runtime.native().find_first_of(";,=%") != std::string::npos) return bus;
            address = "unix:path=" + (runtime / "bus").native();
        }
    }
    if (!address.starts_with("unix:") || address.find(';') != address.npos) return bus;
    sd_bus* raw = nullptr;
    if (sd_bus_new(&raw) < 0) return bus;
    bus.reset(raw);
    if (sd_bus_set_address(raw, address.c_str()) < 0 || sd_bus_set_bus_client(raw, 1) < 0 ||
        sd_bus_set_method_call_timeout(raw, static_cast<std::uint64_t>(duration_cast<microseconds>(timeout).count())) < 0 ||
        sd_bus_start(raw) < 0) bus.reset();
    return bus;
}

Message busQuery(const Bus& bus, const char* method, const char* service) {
    sd_bus_message* raw = nullptr;
    if (bus) {
        // Query the bus daemon only and suppress activation of any destination.
        sd_bus_message* outgoing = nullptr;
        constexpr auto daemon = "org.freedesktop.DBus";
        if (sd_bus_message_new_method_call(bus.get(), &outgoing, daemon, "/org/freedesktop/DBus", daemon, method) >= 0) {
            const Message request(outgoing, sd_bus_message_unref);
            if (sd_bus_message_set_auto_start(outgoing, 0) >= 0 &&
                sd_bus_message_append(outgoing, "s", service) >= 0) {
                sd_bus_call(bus.get(), outgoing, 0, nullptr, &raw);
            }
        }
    }
    return Message(raw, sd_bus_message_unref);
}

Json hasOwner(const Bus& bus, const char* name) {
    const auto reply = busQuery(bus, "NameHasOwner", name);
    int owned = 0;
    return reply && sd_bus_message_read(reply.get(), "b", &owned) > 0 ? Json(owned != 0) : Json(nullptr);
}

Json ownerComm(const Bus& bus, const char* name) {
    const auto reply = busQuery(bus, "GetConnectionUnixProcessID", name);
    std::uint32_t pid = 0;
    if (!reply || sd_bus_message_read(reply.get(), "u", &pid) <= 0 || !pid) return nullptr;
    const auto bytes = os::readFileBounded(fs::path("/proc") / std::to_string(pid) / "comm", 64);
    if (!bytes || !bytes->ends_with('\n')) return nullptr;
    const Json comm = bytes->substr(0, bytes->size() - 1);
    return token(comm, 16, "._- +") ? comm : Json(nullptr);
}

} // namespace

void checkWayland(Report& report, bool listGlobals) {
    const fs::path runtime(env("XDG_RUNTIME_DIR"));
    const auto display = env("WAYLAND_DISPLAY");
    const fs::path name(display.empty() ? "wayland-0" : display);
    const auto path = name.is_absolute() ? name : runtime.is_absolute() ? runtime / name : fs::path{};
    const bool present = isSocket(path);
    const auto deadline = core::deadlineAfter(timeout);
    auto fd = present ? connectSocket(path, deadline) : UniqueFd{};
    const bool connected = static_cast<bool>(fd);
    report.check("wayland", "wayland.socket", connected ? Status::Ok : Status::Unavailable,
                 {{"socketPresent", present}, {"connectable", connected}},
                 connected ? "" : "Check the Wayland session environment.");
    if (listGlobals) {
        auto advertised = connected ? waylandGlobals(std::move(fd), deadline) : Json(nullptr);
        const auto state = advertised.is_object() ? Status::Ok : Status::Unavailable;
        report.check("wayland", "wayland.globals", state, {{"globals", std::move(advertised)}});
    }
}

void checkNiri(Report& report) {
    const fs::path path(env("NIRI_SOCKET"));
    const bool present = isSocket(path);
    const auto deadline = core::deadlineAfter(timeout);
    const auto fd = present ? connectSocket(path, deadline) : UniqueFd{};
    const auto version = fd ? niriVersion(fd.get(), deadline) : Json(nullptr);
    report.check("niri", "niri.version", version.is_string() ? Status::Ok :
                 present ? Status::Warning : Status::Unavailable,
                 {{"socketPresent", present}, {"version", version}},
                 present && version.is_null() ? "Check Niri's IPC listener and protocol version." : "",
                 present && version.is_null() ? std::optional(ErrorCode::NIRI_001) : std::nullopt);
}

void checkTools(Report& report) {
    Json tools = Json::object();
    for (const auto* name : {"pw-dump", "wpctl", "pw-cat", "niri", "swaylock", "wl-copy"}) {
        tools[name] = !findTool(name).empty();
    }
    report.check("deps", "deps.optional-tools", Status::Ok, std::move(tools));
}

void checkAudio(Report& report, bool probe) {
    fs::path runtime(env("PIPEWIRE_RUNTIME_DIR"));
    if (runtime.empty()) runtime = env("XDG_RUNTIME_DIR");
    const bool present = isSocket(runtime / "pipewire-0");
    report.check("audio", "audio.pipewire", present ? Status::Ok : Status::Unavailable,
                 {{"socketPresent", present}});
    if (probe) {
        const auto result = runAudioStatus();
        report.check("audio", "audio.wpctl", !result.exitStatus || result.state != Probe::State::Complete
            ? Status::Unavailable : *result.exitStatus ? Status::Warning : Status::Ok,
            {{"exitStatus", result.exitStatus ? Json(*result.exitStatus) : Json(nullptr)}});
    }
}

void checkSystemBus(Report& report, bool network, bool bluetooth) {
    const auto bus = openBus(true);
    if (network) {
        const auto owner = hasOwner(bus, "org.freedesktop.NetworkManager");
        report.check("network", "network.manager", owner == true ? Status::Ok : Status::Unavailable,
                     {{"hasOwner", owner}});
    }
    if (bluetooth) {
        const auto owner = hasOwner(bus, "org.bluez");
        report.check("bluetooth", "bluetooth.bluez", owner == true ? Status::Ok : Status::Unavailable,
                     {{"hasOwner", owner}});
    }
}

void checkSessionBus(Report& report) {
    const auto bus = openBus(false);
    for (const auto& [id, service] : std::array{
            std::pair{"services.notifications", "org.freedesktop.Notifications"},
            std::pair{"services.sni-watcher", "org.kde.StatusNotifierWatcher"}}) {
        const auto owner = ownerComm(bus, service);
        report.check("services", id, owner.is_null() ? Status::Unavailable : Status::Ok,
                     {{"ownerComm", owner}});
    }
}

} // namespace jgt::ctl
