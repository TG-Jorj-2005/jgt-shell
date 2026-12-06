#pragma once

#include <set>

#include <jgt/core/resource_policy.hpp>
#include <jgt/core/subscription_hub.hpp>
#include <jgt/desktop/dock_visibility.hpp>
#include <jgt/desktop/notification_views.hpp>
#include <jgt/desktop/wallpaper_gallery.hpp>
#include <jgt/wayland/wayland.hpp>

namespace jgt::shell {

struct DockTrigger {
    desktop::DockVisibility visibility;
    std::unique_ptr<wayland::LayerSurface> surface;
    std::unique_ptr<wayland::ShmBuffer> buffer;
    core::Subscription changes;
    core::TimerHandle timer;
    std::optional<core::MonoTime> armed;
    std::uint64_t submitted = 0;
};

struct WallpaperGalleryState {
    std::optional<std::string> selected;
    std::optional<std::string> pending;
    std::uint64_t id = 0;
    std::uint64_t sequence = 0;
    std::uint64_t selectionSequence = 0;
    std::uint64_t pageSequence = 0;
    std::uint64_t decodeSequence = 0;
    std::size_t page = 0;
    std::vector<std::string> files;
    std::vector<engine::TextureId> textures;
    using Thumbnails = std::vector<std::optional<engine::ReservedImage>>;
    std::optional<Thumbnails> images;
    os::RequestHandle scan, thumbnails;
    core::TimerHandle rotation;
    bool refresh = false;
    bool failed = false;
    std::string lastCandidate;
    std::set<std::string> rejected;
    bool close = false;
};

struct NotificationsState {
    using Snapshot = std::shared_ptr<const services::NotificationState>;
    core::ModuleRegistry registry;
    core::CapabilitySet capabilities;
    services::NotificationService* service = nullptr;
    std::unique_ptr<core::SubscriptionHub<bool, Snapshot>> hub;
    core::Subscription subscription;
    Snapshot snapshot;
    desktop::ToastStack stack;
    core::TimerHandle timer, moduleTimer;
    std::optional<core::MonoTime> armed, moduleArmed;
    bool refresh = false;
};

} // namespace jgt::shell
