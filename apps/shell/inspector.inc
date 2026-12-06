namespace {

using ipc::Json;

Json rectJson(LogicalRect rect) {
    return {rect.x, rect.y, rect.width, rect.height};
}

struct CloseDirectory {
    void operator()(DIR* value) const noexcept { ::closedir(value); }
};

Json inspectProc() {
    constexpr std::size_t scanLimit = 4096;
    Json threads = nullptr;
    auto tasks = std::unique_ptr<DIR, CloseDirectory>(::opendir("/proc/self/task"));
    if (tasks) {
        std::size_t count = 0;
        while (count < scanLimit) {
            const auto* entry = ::readdir(tasks.get());
            if (!entry) break;
            if (entry->d_name[0] != '.') ++count;
        }
        threads = count;
    }
    tasks.reset();

    auto descriptors = std::unique_ptr<DIR, CloseDirectory>(::opendir("/proc/self/fd"));
    if (!descriptors) return {{"threads", threads}, {"fds_by_type", nullptr}, {"scan_limit", scanLimit}};
    std::array<std::size_t, static_cast<std::size_t>(DescriptorType::Count)> counts{};
    const auto directoryFd = ::dirfd(descriptors.get());
    const auto ownEntry = std::to_string(directoryFd);
    std::size_t scanned = 0;
    while (scanned < scanLimit) {
        const auto* entry = ::readdir(descriptors.get());
        if (!entry) break;
        if (entry->d_name[0] == '.' || ownEntry == entry->d_name) continue;
        ++scanned;
        std::array<char, 96> target{};
        const auto length = ::readlinkat(directoryFd, entry->d_name, target.data(), target.size());
        if (length <= 0) continue; // An fd may have closed since readdir.
        const auto type = descriptorType({target.data(), static_cast<std::size_t>(length)});
        ++counts[static_cast<std::size_t>(type)];
    }
    return {{"threads", threads}, {"fds_by_type", {{"socket", counts[0]}, {"pipe", counts[1]},
        {"memfd", counts[2]}, {"dmabuf", counts[3]}, {"other", counts[4]}}}, {"scan_limit", scanLimit},
        {"truncated", scanned == scanLimit || threads == scanLimit}};
}

void inspectNodes(const Node& node, Json& nodes, std::size_t& remaining, unsigned depth = 0) {
    if (remaining == 0 || depth == 32) return;
    --remaining;
    nodes.push_back({{"id", node.id().value}, {"parent", node.parent() ? Json(node.parent()->id().value) : Json(nullptr)},
        {"rect", rectJson(node.bounds())}, {"dirty", static_cast<unsigned>(node.dirty())}, {"visible", node.visible()}});
    for (const auto& child : node.children()) {
        if (remaining == 0) break;
        inspectNodes(*child, nodes, remaining, depth + 1);
    }
}

} // namespace

ipc::Json Shell::inspectSummary() const {
    const auto latency = loop_.timerLatency();
    auto render = stats_.json();
    render["frame_cpu_us"] = stats_.frameCpu.json(true);
    return {{"version", build::version}, {"revision", build::revision}, {"compiler", build::compiler},
        {"build_type", build::type}, {"uptime_ms", duration_cast<milliseconds>(core::monoNow() - inspectStarted_).count()},
        {"timer_lateness_us", {{"samples", latency.samples}, {"capacity", os::TimerLatency::capacity},
            {"p50", latency.p50}, {"p95", latency.p95}, {"p99", latency.p99}, {"max", latency.max}}},
        {"render", std::move(render)}, {"rss_bytes", residentBytes()}, {"diagnostics_memory", diagnosticsMemory()}};
}

ipc::Json Shell::inspectScene() const {
    constexpr std::size_t outputLimit = 16;
    constexpr std::size_t nodeLimit = 512;
    auto outputs = Json::array();
    auto seats = Json::array();
    std::map<std::uint64_t, std::string_view> roles;
    auto remaining = nodeLimit;
    for (const auto& output : outputs_) {
        if (outputs.size() == outputLimit) break;
        auto surfaces = Json::array();
        const auto add = [&](std::string_view role, const wayland::Surface* surface, const View* view = nullptr) {
            if (!surface) return;
            roles.emplace(surface->id(), role);
            const auto state = surface->current();
            Json item{{"role", role}, {"id", surface->id()}, {"mapped", view ? view->mapped() : state.configured && !state.closed},
                      {"logical_size", {state.logical.width, state.logical.height}}};
            if (view && view->scene) {
                auto nodes = Json::array();
                inspectNodes(view->scene->node(), nodes, remaining);
                const auto damage = view->scene->damage();
                item["view"] = {{"nodes", std::move(nodes)}, {"focused_node", view->scene->focused().value},
                    {"dirty_region", damage && view->scene->needsFrame() ? rectJson(*damage) : Json(nullptr)},
                    {"last_damage", damage ? rectJson(*damage) : Json(nullptr)},
                    {"last_swap_damage_px", lastSwapDamage(*view)}};
            }
            surfaces.push_back(std::move(item));
        };
        add("wallpaper", output.background.surface.get());
        add("dock-trigger", output.dockTrigger.surface.get());
        const std::pair<std::string_view, const View*> views[]{
            {"bar", &output.bar}, {"dock", &output.dock}, {"calendar", &output.popup},
            {"control-center", &output.controlCenter}, {"volume-osd", &output.volumeOsd}, {"toast", &output.toast},
            {"notification-center", &output.notificationCenter}, {"gallery", &output.gallery},
            {"launcher", &output.launcher}, {"studio", &output.studio}, {"settings", &output.settings}};
        for (const auto& [role, view] : views) add(role, view->surface.get(), view);
        outputs.push_back({{"name", output.identity.name}, {"surfaces", std::move(surfaces)}});
    }
    const auto role = [&](std::uint64_t id) -> Json {
        const auto found = roles.find(id);
        return found == roles.end() ? Json(nullptr) : Json(found->second);
    };
    for (const auto& seat : display_->seatFocus(32)) {
        seats.push_back({{"seat", seat.seat}, {"pointer_role", role(seat.pointerSurface)},
            {"keyboard_role", role(seat.keyboardSurface)}});
    }
    return {{"outputs", std::move(outputs)}, {"focus", std::move(seats)}, {"overlay", damageOverlay_},
            {"truncated", remaining == 0 || outputs_.size() > outputLimit}};
}

ipc::Json Shell::inspectResources() const {
    const auto worker = workers_ ? workers_->usage() : os::WorkerPool::Usage{};
    const auto atlas = atlas_ ? atlas_->usage() : GlyphAtlas::Usage{};
    const auto bytes = atlas_ ? atlas_->bytes() : AtlasByteBudget{};
    return {{"process", inspectProc()},
        {"workers", {{"threads", workers_ ? workers_->workerCount() : 0}, {"interactive_queued", worker.interactiveQueued},
            {"background_queued", worker.backgroundQueued}, {"active", worker.active},
            {"completed_queued", worker.completedQueued}, {"completed", worker.completed}, {"timeouts", worker.timeouts}}},
        {"caches", {{"textures", {{"entries", textures_ ? textures_->entries() : 0}, {"bytes", textures_ ? textures_->bytes() : 0}}},
            {"glyphs", {{"entries", atlas.glyphs}, {"record_bytes", atlas.glyphRecordBytes}}},
            {"atlas", {{"entries", atlas.pages}, {"bytes", bytes.coverage + bytes.color}}}}},
        {"image_ledger", {{"used_bytes", decodeLedger_ ? decodeLedger_->used() : 0},
            {"peak_bytes", decodeLedger_ ? decodeLedger_->peak() : 0}, {"limit_bytes", decodeLedger_ ? decodeLedger_->limit() : 0}}},
        {"services", {{"subscriptions", {{"desktop", desktopServices_.subscriptionCount()},
                {"notifications", notifications_.subscription ? 1 : 0},
                {"compositor", static_cast<unsigned>(bool(compositorState_)) +
                               static_cast<unsigned>(bool(compositorStatus_))}}},
            {"dbus_matches", {{"system", desktopServices_.systemMatches()},
                {"session", desktopServices_.sessionMatches()},
                {"notifications", notifications_.service ? notifications_.service->matchCount() : 0}}}}}};
}

ipc::Json Shell::diagnosticsMemory() const {
    const auto history = supervision_.history();
    const auto retained = logger_.retainedBytes();
    const auto historyBytes = history ? history->inspectionBytes() : 0;
    const auto timerBytes = options_.inspect ? sizeof(os::TimerLatency) : 0;
    const auto frameBytes = stats_.frameCpu.retainedBytes() + stats_.presentedIntervals.retainedBytes();
    return {{"inspection_enabled", options_.inspect}, {"ring_capacity_bytes", diagnostics::Logger::ringCapacity},
        {"ring_used_bytes", logger_.ringBytes()}, {"logger_retained_bytes", retained},
        {"inspector_timer_bytes", timerBytes}, {"inspector_history_bytes", historyBytes},
        {"frame_samples_bytes", frameBytes},
        {"tracked_retained_bytes", retained + historyBytes + timerBytes + frameBytes}};
}

ipc::Json Shell::inspectRecovery() const {
    auto entries = Json::array();
    if (const auto history = supervision_.history()) {
        for (const auto& entry : history->recent()) {
            entries.push_back({{"ts_wall", entry.at}, {"code", errorInfo(entry.code)->id},
                {"strategy", recovery::strategyName(entry.strategy)}, {"attempt", entry.attempt},
                {"result", recovery::recoveryName(entry.result)}, {"detail", recovery::detailName(entry.detail)}});
        }
    }
    const auto niri = compositor_ ? compositor_->status().snapshot().value : nullptr;
    const auto audio = desktopServices_.health()[static_cast<std::size_t>(DesktopServices::Topic::Audio)];
    auto providers = Json::object();
    for (std::size_t i = 0; i < launcher_.providers.size(); ++i) {
        const auto& provider = launcher_.providers[i];
        providers[providerNames[i]] = {{"exhausted", provider.isolation.disabled()},
                                      {"health", healthJson(provider.health)}};
    }
    const auto graphics = graphicsHealth();
    const auto health = serviceHealth(niri.get());
    return {{"history", std::move(entries)}, {"budgets", {
        {"niri-resync", niri ? Json{{"attempts", niri->recoveryAttempt}, {"exhausted", niri->retriesSuspended},
            {"result", recovery::recoveryName(niri->recovery)}} : Json(nullptr)},
        {"audio-reconnect", {{"exhausted", audio.reason == ErrorCode::AUDIO_004}, {"health", healthJson(audio)}}},
        {"graphics-recreation", {{"attempts", graphics_.recoveryAttempt}, {"limit", 1},
            {"exhausted", graphics_.recoveryAttempt >= 1}, {"health", graphics}}},
        {"provider-isolation", std::move(providers)},
        {"memory-shedding", {{"reduced", memoryReduced_}, {"health", healthJson(memoryHealth_)}}},
        {"wallpaper-fallback", health.at("wallpaper")},
        {"startup", {{"mode", recovery::modeName(supervision_.mode())},
            {"health", healthJson(supervision_.health())}}}}}};
}

Result<ipc::Json> Shell::inspectWindows(const ipc::Json& params) const {
    const auto requested = params.find("titles");
    if (!params.empty() && (params.size() != 1 || requested == params.end() || !requested->is_boolean())) {
        return fail(ErrorCode::INSPECT_001, "Expected an optional titles boolean");
    }
    const bool titles = requested != params.end() && requested->get<bool>();
    auto windows = Json::array();
    constexpr std::size_t payloadBudget = 240 * 1024;
    std::size_t bytes = 0;
    bool truncated = false;
    const bool available = snapshot_ && !snapshot_->windowsStale;
    if (available) {
        for (const auto& window : snapshot_->windows) {
            Json row{{"app_id", window.appId ? Json(*window.appId) : Json(nullptr)}};
            if (titles) row["title"] = window.title ? Json(*window.title) : Json(nullptr);
            const auto size = row.dump().size() + 1;
            if (size > payloadBudget - bytes) {
                truncated = true;
                break;
            }
            bytes += size;
            windows.push_back(std::move(row));
        }
    }
    return Json{{"windows", std::move(windows)}, {"available", available}, {"truncated", truncated}};
}

Result<ipc::Json> Shell::inspectOverlay(const ipc::Json& params) {
    const auto requested = params.find("enabled");
    if (params.size() != 1 || requested == params.end() || !requested->is_boolean()) {
        return fail(ErrorCode::INSPECT_001, "Expected an enabled boolean");
    }
    const auto enabled = requested->get<bool>();
    if (damageOverlay_ != enabled) {
        damageOverlay_ = enabled;
        for (auto& output : outputs_) {
            for (auto* view : output.renderViews()) {
                if (view->scene) view->scene->redraw();
            }
        }
        schedule();
    }
    return Json{{"enabled", damageOverlay_}};
}
