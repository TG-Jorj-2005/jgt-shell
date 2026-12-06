// T6c adapters between the per-output shell host and the desktop modules.
namespace {

std::array<std::int32_t, 4> panelMargins(const Output& output) {
    std::array<std::int32_t, 4> margins{12, 12, 12, 12};
    if (output.layout.bar.enabled && !output.layout.bar.reserveSpace &&
        output.layout.bar.position == config::Edge::Top)
        margins[0] += static_cast<std::int32_t>(std::ceil(output.layout.bar.height + output.layout.bar.edgeMargin));
    return margins;
}

bool focusedFullscreen(const platform::CompositorSnapshot* snapshot, std::string_view name) {
    if (!snapshot || snapshot->windowsStale) return false;
    const auto window = std::ranges::find(snapshot->windows, true, &platform::WindowInfo::focused);
    // Niri 26.04 IPC snapshots omit fullscreen. Niri keeps the Top layer below
    // its focused fullscreen window, so the reveal edge stays covered there.
    if (window == snapshot->windows.end() || !window->fullscreen) return false;
    if (window->workspace && !snapshot->workspacesStale) {
        const auto workspace = std::ranges::find(snapshot->workspaces, *window->workspace, &platform::WorkspaceInfo::id);
        if (workspace != snapshot->workspaces.end() && workspace->outputName)
            return *workspace->outputName == name;
    }
    return snapshot->focusedOutput == name;
}

} // namespace

Output* Shell::actionOutput(std::optional<std::string_view> requested) {
    if (requested) {
        const auto found = std::ranges::find_if(outputs_, [&](const auto& output) {
            return output.identity.name == *requested && !output.background.surface->current().closed;
        });
        return found == outputs_.end() ? nullptr : &*found;
    }
    if (snapshot_ && snapshot_->focusedOutput) {
        if (auto* focused = actionOutput(*snapshot_->focusedOutput)) return focused;
    }
    const auto found = std::ranges::find_if(outputs_, [](const auto& output) {
        return !output.background.surface->current().closed;
    });
    return found == outputs_.end() ? nullptr : &*found;
}

void Shell::replacePanelScene(View& view, std::unique_ptr<Node> node) {
    view.scene = std::make_unique<SceneRoot>(std::move(node));
    style_.apply(*view.scene, reducedMotion());
    view.scene->focus(view.scene->node().id());
}

Result<void> Shell::desktopPanel(Output& output, View& view, std::unique_ptr<Node> node,
    std::string_view role, wayland::Size size, bool keyboard, bool pointer) {
    using wayland::Edge;
    auto surface = display_->createLayer({
        .output = output.identity.id, .layer = keyboard ? wayland::Layer::Overlay : wayland::Layer::Top,
        .anchors = Edge::Top | Edge::Right, .requestedSize = size, .margins = panelMargins(output),
        .exclusiveZone = 0, .exclusiveEdge = {},
        .keyboard = keyboard ? wayland::KeyboardMode::OnDemand : wayland::KeyboardMode::None,
        .roleNamespace = std::string(role), .acceptsPointerInput = pointer,
    });
    if (!surface) return std::unexpected(surface.error());
    view.surface = std::move(*surface);
    replacePanelScene(view, std::move(node));
    if (auto watched = observe(*view.surface, view.changes); !watched) {
        detach(view);
        return watched;
    }
    schedule();
    return {};
}

Result<void> Shell::initNotifications() {
    using Mode = config::ConfigSnapshot::Notifications::Mode;
    if (options_.safeMode || config_.notifications.mode == Mode::Disabled) return {};
    auto service = std::make_unique<services::NotificationService>(loop_,
        config_.notifications.mode == Mode::Server ? services::NotificationMode::Server
                                                   : services::NotificationMode::Bridge,
        std::nullopt, core::monoNow, config_.notifications.doNotDisturb);
    notifications_.service = service.get();
    if (auto added = notifications_.registry.add(std::move(service)); !added) return added;
    notifications_.registry.setChangeHandler([this] { schedule(); });
    using Snapshot = NotificationsState::Snapshot;
    notifications_.hub = std::make_unique<core::SubscriptionHub<bool, Snapshot>>(
        [this](const bool&, auto emit) -> Result<core::Subscription> {
            auto observer = notifications_.service->state().subscribe(
                [emit = std::move(emit)](const auto& revision) mutable { (void)emit(revision.value); });
            if (!observer) return std::unexpected(observer.error());
            if (auto active = notifications_.registry.activate(notifications_.capabilities); !active)
                return std::unexpected(active.error());
            return core::Subscription([this, subscription = std::move(*observer)]() mutable noexcept {
                subscription.cancel();
                notifications_.registry.deactivate();
            });
        });
    return {};
}

void Shell::updateNotificationDemand() {
    if (!notifications_.hub) return;
    using Mode = config::ConfigSnapshot::Notifications::Mode;
    const bool wantsToasts = config_.notifications.mode == Mode::Server && config_.notifications.popups &&
        actionOutput(config_.notifications.output ? std::optional<std::string_view>(*config_.notifications.output)
                                                  : std::nullopt);
    const bool wantsState = wantsToasts || std::ranges::any_of(outputs_, [](const auto& output) {
        return output.notificationCenter.surface ||
            (output.barNode() && std::ranges::contains(output.barNode()->widgets(), "notifications"));
    });
    if (wantsState && !notifications_.subscription) {
        auto subscribed = notifications_.hub->subscribe(true, [this](const auto& revision) {
            if (revision.value) notifications_.snapshot = *revision.value;
            notifications_.refresh = true;
            schedule();
        });
        if (subscribed) notifications_.subscription = std::move(*subscribed);
        else log(ModuleId::Desktop, subscribed.error().code);
    } else if (!wantsState && notifications_.subscription) {
        notifications_.subscription.cancel();
        notifications_.snapshot.reset();
        notifications_.refresh = true;
    }
    if (!notifications_.subscription) {
        notifications_.moduleTimer.cancel();
        notifications_.moduleArmed.reset();
        return;
    }
    notifications_.registry.update(notifications_.capabilities);
    const auto deadline = notifications_.registry.nextDeadline();
    if (deadline == notifications_.moduleArmed) return;
    notifications_.moduleTimer.cancel();
    notifications_.moduleArmed.reset();
    if (deadline) {
        auto timer = loop_.at(*deadline, [this] {
            notifications_.moduleTimer.cancel();
            notifications_.moduleArmed.reset();
            schedule();
        });
        if (timer) {
            notifications_.moduleTimer = std::move(*timer);
            notifications_.moduleArmed = deadline;
        }
    }
}

void Shell::dispatchNotificationCenter(View& view, const wayland::InputEvent& event) {
    using Kind = wayland::InputEvent::Kind;
    if (event.kind == Kind::Axis) {
        view.scene->dispatch(PointerAxis{{0, static_cast<float>(event.value)}});
    } else {
        dispatch(view, event, nullptr);
        if (event.kind == Kind::Key && event.pressed)
            desktop::revealNotificationFocus(*view.scene);
    }
    if (view.scene->needsFrame()) schedule();
}

void Shell::notificationAction(services::NotificationTarget target, std::string_view key) {
    if (!notifications_.service) return;
    const auto deadline = core::deadlineAfter(seconds(2));
    auto result = key.empty() ? notifications_.service->dismiss(target, deadline)
                              : notifications_.service->invokeAction(target, key, deadline);
    if (!result) log(ModuleId::Desktop, result.error().code);
}

Result<void> Shell::toggleNotifications(Output& output) {
    if (output.notificationCenter.surface) {
        output.closeNotificationCenter = true;
        schedule();
        return {};
    }
    leaveBarKeyboard();
    output.closePopup = true;
    output.wallpaperGallery.close = true;
    for (auto& other : outputs_) {
        if (&other != &output && other.notificationCenter.surface)
            other.closeNotificationCenter = true;
    }
    const auto state = notifications_.snapshot;
    auto node = desktop::notificationCenter(shaper_, style_, state ? *state : services::NotificationState{},
        [this](auto id, auto key) { notificationAction(id, key); },
        [this] {
            if (!notifications_.service) return;
            if (auto result = notifications_.service->dismissAll(core::deadlineAfter(seconds(2))); !result)
                log(ModuleId::Desktop, result.error().code);
        },
        [this, &output] { output.closeNotificationCenter = true; schedule(); });
    if (auto opened = desktopPanel(output, output.notificationCenter, std::move(node),
                                   "jgt-notifications", {400, 460}, true); !opened) return opened;
    notifications_.refresh = true;
    return {};
}

void Shell::syncNotifications() {
    for (auto& output : outputs_) {
        if (output.closeNotificationCenter ||
            (output.notificationCenter.surface && output.notificationCenter.surface->current().closed)) {
            detach(output.notificationCenter);
            output.closeNotificationCenter = false;
        }
    }
    updateNotificationDemand();
    if (notifications_.snapshot && notifications_.snapshot->unreadCount && notifications_.service &&
        std::ranges::any_of(outputs_, [](const auto& output) { return output.notificationCenter.surface != nullptr; }))
        notifications_.service->markRead();
    static const services::NotificationState unavailable{};
    const auto state = notifications_.snapshot;
    const auto& current = state ? *state : unavailable;
    const bool refresh = std::exchange(notifications_.refresh, false);
    if (refresh) notifications_.stack.update(current, config_.notifications.popups);
    const auto visible = notifications_.stack.visible();
    auto* destination = actionOutput(config_.notifications.output
        ? std::optional<std::string_view>(*config_.notifications.output) : std::nullopt);
    for (auto& output : outputs_) {
        if (auto* bar = output.barNode()) bar->setNotifications(
            current.availability == core::Availability::Available,
            current.hasLocalModel ? std::optional(current.unreadCount) : std::nullopt);
        if (output.notificationCenter.surface) {
            if (refresh) {
                replacePanelScene(output.notificationCenter, desktop::notificationCenter(shaper_, style_, current,
                    [this](auto id, auto key) { notificationAction(id, key); },
                    [this] {
                        if (!notifications_.service) return;
                        if (auto result = notifications_.service->dismissAll(core::deadlineAfter(seconds(2))); !result)
                            log(ModuleId::Desktop, result.error().code);
                    },
                    [this, &output] { output.closeNotificationCenter = true; schedule(); }));
            }
        }
        const bool closed = output.toast.surface && output.toast.surface->current().closed;
        const auto wanted = &output == destination && !closed ? visible : std::vector<services::NotificationTarget>{};
        if (wanted == output.toastTargets) continue;
        detach(output.toast);
        output.toastTargets.clear();
        if (wanted.empty()) continue;
        auto node = desktop::notificationToasts(shaper_, style_, current, wanted,
            [this](auto id, auto key) { notificationAction(id, key); });
        const bool clickable = std::ranges::any_of(wanted, [&](auto target) {
            const auto item = std::ranges::find(current.notifications, target, &services::Notification::target);
            return item != current.notifications.end() &&
                std::ranges::contains(item->actions, "default", &services::NotificationAction::key);
        });
        const auto height = static_cast<std::int32_t>(wanted.size()) * 98 - 6;
        if (auto opened = desktopPanel(output, output.toast, std::move(node), "jgt-notification-toasts",
                                       {340, height}, false, clickable); opened) {
            output.toastTargets = wanted;
        } else {
            log(ModuleId::Desktop, ErrorCode::NOTIFUI_001);
        }
    }
    const auto deadline = notifications_.stack.deadline();
    if (deadline == notifications_.armed) return;
    notifications_.timer.cancel();
    notifications_.armed.reset();
    if (deadline) {
        auto timer = loop_.at(*deadline, [this] {
            notifications_.timer.cancel();
            notifications_.armed.reset();
            schedule();
        });
        if (timer) {
            notifications_.armed = deadline;
            notifications_.timer = std::move(*timer);
        }
    }
}

void Shell::dockPointer(Output& output, const wayland::InputEvent& event, bool trigger) {
    using Kind = wayland::InputEvent::Kind;
    if (event.kind != Kind::PointerEnter && event.kind != Kind::PointerLeave && event.kind != Kind::Motion)
        return;
    auto& state = output.dockTrigger;
    const bool inside = event.kind != Kind::PointerLeave;
    if (trigger) state.visibility.edge(inside, core::monoNow());
    else state.visibility.dock(inside, core::monoNow());
    schedule();
}

Result<void> Shell::syncDock(Output& output) {
    using wayland::Edge;
    if (output.background.surface->current().closed) return {};
    auto& trigger = output.dockTrigger;
    auto& state = trigger.visibility;
    state.suppress(focusedFullscreen(snapshot_.get(), output.identity.name));
    state.expire(core::monoNow());
    if (!state.visible() || (output.dock.surface && output.dock.surface->current().closed)) {
        if (output.dock.surface) stats_.updateStartup(output.dock.surface.get());
        detach(output.dock);
    }
    if (state.visible() && !output.dock.surface) {
        if (auto opened = createDockView(output); !opened) return opened;
    }
    if (!state.trigger() || (trigger.surface && trigger.surface->current().closed)) {
        trigger.changes.cancel();
        trigger.surface.reset();
        trigger.buffer.reset();
        trigger.submitted = 0;
    }
    if (state.trigger() && !trigger.surface && !output.background.surface->current().closed) {
        const auto& settings = output.layout.dock;
        const bool vertical = settings.position == config::Edge::Left || settings.position == config::Edge::Right;
        const auto thickness = static_cast<std::int32_t>(std::ceil(settings.triggerSize));
        auto surface = display_->createLayer({
            .output = output.identity.id, .layer = wayland::Layer::Top,
            .anchors = vertical
                ? (settings.position == config::Edge::Left ? Edge::Left : Edge::Right) | Edge::Top | Edge::Bottom
                : (settings.position == config::Edge::Top ? Edge::Top : Edge::Bottom) | Edge::Left | Edge::Right,
            .requestedSize = vertical ? wayland::Size{thickness, 0} : wayland::Size{0, thickness},
            .exclusiveZone = -1, .exclusiveEdge = {}, .roleNamespace = "jgt-dock-trigger",
        });
        if (!surface) return std::unexpected(surface.error());
        trigger.surface = std::move(*surface);
        if (auto observed = observe(*trigger.surface, trigger.changes); !observed) return observed;
    }
    if (trigger.surface) {
        const auto& current = trigger.surface->current();
        if (current.configureSerial) {
            if (auto accepted = trigger.surface->acceptConfigure(*current.configureSerial); !accepted) return accepted;
        }
        if (current.configured && current.generation != trigger.submitted) {
            trigger.surface->requestRedraw();
            if (trigger.surface->canSubmit()) {
                // ADR-0014: retained shm, including this transparent strip, is charged to the image ledger.
                auto buffer = display_->createShm(current.pixels, decodeLedger_ ? &*decodeLedger_ : nullptr);
                if (!buffer) return std::unexpected(buffer.error());
                std::ranges::fill((*buffer)->writablePixels(), std::byte{0});
                if (auto committed = trigger.surface->commitShm(**buffer, current.generation); !committed)
                    return committed;
                trigger.buffer = std::move(*buffer);
                trigger.submitted = current.generation;
            }
        }
    }
    const auto deadline = state.deadline();
    if (deadline != trigger.armed) {
        trigger.timer.cancel();
        trigger.armed.reset();
        if (deadline) {
            auto timer = loop_.at(*deadline, [this, &trigger] {
                trigger.timer.cancel();
                trigger.armed.reset();
                schedule();
            });
            if (!timer) return std::unexpected(timer.error());
            trigger.timer = std::move(*timer);
            trigger.armed = deadline;
        }
    }
    return {};
}

Result<void> Shell::selectWallpaper(Output& output, std::string selection) {
    const auto& directory = output.layout.wallpaper.directory;
    if (!directory) return fail(ErrorCode::WALL_001, "Wallpaper directory is unset");
    auto name = desktop::wallpaperSelectionName(*directory, selection);
    if (!name) return std::unexpected(name.error());
    auto& gallery = output.wallpaperGallery;
    // Keep the rejection list bounded even when the directory changes on disk.
    if (gallery.rejected.contains(*name) || gallery.rejected.size() >= 512)
        return fail(ErrorCode::WALL_001, "Wallpaper was rejected under the current configuration");
    output.background.decode.cancel();
    output.background.image.reset();
    output.background.requestedGeometry.reset();
    gallery.pending = std::move(*name);
    ++gallery.selectionSequence;
    gallery.lastCandidate = *gallery.pending;
    gallery.failed = false;
    schedule();
    return {};
}

Result<void> Shell::scanGallery(Output& output, bool advance) {
    const auto& directory = output.layout.wallpaper.directory;
    if (options_.safeMode || !directory)
        return fail(ErrorCode::WALL_002, "Wallpaper gallery is unavailable");
    if (auto workers = ensureWorkers(); !workers) return workers;
    auto& gallery = output.wallpaperGallery;
    if (gallery.scan && !advance) return {};
    const auto selection = advance ? std::optional(++gallery.selectionSequence) : std::nullopt;
    auto request = workers_->submit<std::vector<std::string>>(
        {{output.background.surface->id(), 1}, ++gallery.sequence},
        core::deadlineAfter(seconds(4)), os::JobPriority::Interactive, 0,
        [directory = *directory](auto stop) { return desktop::scanWallpapers(directory, &stop); },
        [this, &output, selection](Result<std::vector<std::string>> files) {
            auto& current = output.wallpaperGallery;
            current.scan.cancel();
            if (!files || files->empty()) {
                current.failed = true;
                current.files.clear();
                if (!files) log(ModuleId::Desktop, files.error().code);
            } else {
                current.files = std::move(*files);
                current.failed = false;
                const auto maxPage = (current.files.size() - 1) / desktop::wallpaperPageSize;
                current.page = std::min(current.page, maxPage);
                if (selection && *selection == current.selectionSequence) {
                    auto previous = std::ranges::find(current.files, current.lastCandidate);
                    const auto& settings = output.layout.wallpaper;
                    if (current.lastCandidate.empty() && settings.path) {
                        if (auto name = desktop::wallpaperSelectionName(*settings.directory, *settings.path))
                            previous = std::ranges::find(current.files, *name);
                    }
                    auto next = previous == current.files.end() ? current.files.begin() : std::next(previous);
                    if (next == current.files.end()) next = current.files.begin();
                    if (auto selected = selectWallpaper(output, *next); !selected)
                        log(ModuleId::Desktop, selected.error().code);
                }
            }
            if (output.gallery.surface) requestThumbnails(output);
            schedule();
        });
    if (!request) return std::unexpected(request.error());
    gallery.scan = std::move(*request);
    return {};
}

void Shell::rotateWallpaper(Output& output) {
    auto& rotation = output.wallpaperGallery.rotation;
    rotation.cancel();
    const auto& config = output.layout.wallpaper;
    if (options_.safeMode || !config.directory || config.intervalMinutes == 0) return;
    auto timer = loop_.after(minutes(config.intervalMinutes), [this, &output] {
        if (auto advanced = scanGallery(output, true); !advanced) log(ModuleId::Desktop, advanced.error().code);
        rotateWallpaper(output);
    });
    if (timer) rotation = std::move(*timer);
    else log(ModuleId::Desktop, timer.error().code);
}

Result<void> Shell::toggleGallery(Output& output) {
    auto& gallery = output.wallpaperGallery;
    if (output.gallery.surface) {
        gallery.close = true;
        schedule();
        return {};
    }
    if (auto scan = scanGallery(output, false); !scan) return scan;
    leaveBarKeyboard();
    output.closePopup = true;
    output.closeNotificationCenter = true;
    for (auto& other : outputs_) {
        if (&other != &output && other.gallery.surface) other.wallpaperGallery.close = true;
    }
    gallery.close = false;
    auto node = desktop::wallpaperGallery(shaper_, style_, {}, {}, {}, {},
        [this, &gallery] { gallery.close = true; schedule(); }, false, false);
    return desktopPanel(output, output.gallery, std::move(node), "jgt-wallpaper-gallery", {390, 410}, true);
}

void Shell::requestThumbnails(Output& output) {
    auto& gallery = output.wallpaperGallery;
    gallery.thumbnails.cancel();
    gallery.images.reset();
    releaseGalleryTextures(output);
    gallery.refresh = true;
    schedule();
    if (memoryReduced_ || gallery.files.empty() || !ensureWorkers()) return;
    const auto begin = gallery.files.begin() + static_cast<std::ptrdiff_t>(gallery.page * desktop::wallpaperPageSize);
    const auto end = begin + std::min(std::distance(begin, gallery.files.end()),
                                      static_cast<std::ptrdiff_t>(desktop::wallpaperPageSize));
    auto request = workers_->submit<WallpaperGalleryState::Thumbnails>(
        {{output.background.surface->id(), 2}, ++gallery.pageSequence},
        core::deadlineAfter(seconds(5)), os::JobPriority::Background, 0,
        [names = std::vector<std::string>(begin, end), directory = *output.layout.wallpaper.directory,
         paths = paths_, ledger = *decodeLedger_](auto stop) -> Result<WallpaperGalleryState::Thumbnails> {
            WallpaperGalleryState::Thumbnails images;
            for (const auto& name : names) {
                if (stop.stopRequested()) break;
                auto image = desktop::wallpaperThumbnail(directory, name, paths, ledger, stop);
                if (image) images.emplace_back(std::move(*image));
                else images.emplace_back();
            }
            return images;
        }, [this, &gallery](Result<WallpaperGalleryState::Thumbnails> images) {
            gallery.thumbnails.cancel();
            if (images) gallery.images = std::move(*images);
            else log(ModuleId::Desktop, images.error().code);
            gallery.refresh = true;
            schedule();
        });
    if (request) gallery.thumbnails = std::move(*request);
    else log(ModuleId::Desktop, request.error().code);
}

void Shell::releaseGalleryTextures(Output& output) {
    for (const auto id : output.wallpaperGallery.textures) {
        if (id.value && renderer_) (void)renderer_->destroyTexture(id);
    }
    output.wallpaperGallery.textures.clear();
}

void Shell::syncGallery(Output& output) {
    auto& view = output.gallery;
    auto& gallery = output.wallpaperGallery;
    if (gallery.close || (view.surface && view.surface->current().closed)) {
        gallery.thumbnails.cancel();
        gallery.images.reset();
        releaseGalleryTextures(output);
        detach(view);
        gallery.close = false;
    }
    if (!view.surface || !gallery.refresh) return;
    if (gallery.images && !renderer_) return;
    if (gallery.images) {
        releaseGalleryTextures(output);
        for (auto& pending : *gallery.images) {
            TextureId id{};
            if (pending) {
                const auto& image = pending->image;
                auto texture = renderer_->createTexture(TextureFormat::RGBA8, image.size);
                if (texture) {
                    if (renderer_->updateTexture(*texture, {0, 0, image.size.width, image.size.height},
                                                 image.pixels, static_cast<std::size_t>(image.size.width) * 4)) {
                        id = *texture;
                    } else {
                        (void)renderer_->destroyTexture(*texture);
                    }
                }
            }
            gallery.textures.push_back(id);
        }
        gallery.images.reset();
    }
    gallery.refresh = false;
    const auto start = gallery.page * desktop::wallpaperPageSize;
    const auto names = std::span(gallery.files).subspan(std::min(start, gallery.files.size()));
    const auto page = names.first(std::min(names.size(), desktop::wallpaperPageSize));
    replacePanelScene(view, desktop::wallpaperGallery(shaper_, style_, page, gallery.textures,
        [this, &output](std::string name) {
            if (auto selected = selectWallpaper(output, std::move(name)); !selected)
                log(ModuleId::Desktop, selected.error().code);
        },
        [this, &output](int direction) {
            auto& state = output.wallpaperGallery;
            if (direction < 0 && state.page > 0) --state.page;
            if (direction > 0 && (state.page + 1) * desktop::wallpaperPageSize < state.files.size()) ++state.page;
            requestThumbnails(output);
        },
        [this, &gallery] { gallery.close = true; schedule(); }, gallery.page > 0, names.size() > page.size()));
}

ipc::Json::object_t Shell::desktopStatus(const Output& output) const {
    const auto& state = notifications_.snapshot;
    return {
        {"notifications_state", state && state->availability == core::Availability::Available
            ? (state->hasLocalModel ? "server" : "bridge") : "unavailable"},
        {"notifications_unread", state && state->hasLocalModel ? ipc::Json(state->unreadCount) : ipc::Json(nullptr)},
        {"notification_popups", output.toast.mapped() ? output.toastTargets.size() : 0},
        {"notification_center_open", output.notificationCenter.mapped()},
        {"notification_center_entries", output.notificationCenter.mapped() && state
            ? state->notifications.size() + state->history.size() : 0},
        {"dock_visible", output.dock.mapped()},
        {"dock_trigger", output.dockTrigger.submitted != 0},
        {"wallpaper_id", output.wallpaperGallery.id},
        {"wallpaper_selection", output.wallpaperGallery.pending ? "pending" :
            output.wallpaperGallery.failed ? "unavailable" : "idle"},
        {"wallpaper_gallery_open", output.gallery.mapped()},
        {"wallpaper_gallery_count", output.wallpaperGallery.files.size()},
        {"wallpaper_thumbnails", std::ranges::count_if(output.wallpaperGallery.textures,
            [](auto id) { return id.value != 0; })},
    };
}

bool Shell::desktopActionAllowed(std::string_view method, const ipc::Json& params) {
    if (method == "notifications.toggle" || method == "wallpaper.next" || method == "wallpaper.gallery")
        return params.empty();
    if (method != "wallpaper.set" || params.size() != 1) return false;
    const auto path = params.find("path");
    if (path == params.end() || !path->is_string()) return false;
    const auto& value = path->get_ref<const std::string&>();
    return !value.empty() && value.size() <= 4096 && !value.contains('\0');
}

Result<ipc::Json> Shell::desktopAction(std::string_view method, const ipc::Json& params) {
    auto* output = actionOutput();
    if (!output) return fail(method == "notifications.toggle" ? ErrorCode::NOTIFUI_001 : ErrorCode::WALL_001,
                             "No output is available");
    Result<void> result;
    if (method == "notifications.toggle") result = toggleNotifications(*output);
    else if (method == "wallpaper.gallery") result = toggleGallery(*output);
    else if (method == "wallpaper.next") result = scanGallery(*output, true);
    else if (options_.safeMode) return fail(ErrorCode::WALL_001, "Wallpaper selection unavailable in Safe Mode");
    else result = selectWallpaper(*output, params.at("path").get<std::string>());
    if (!result) return std::unexpected(result.error());
    return ipc::Json{{"accepted", true}};
}
