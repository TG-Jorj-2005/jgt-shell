namespace {

constexpr auto settingsDebounce = milliseconds(400);

bool liveSetting(std::string_view id) {
    return id == "accessibility.reduceMotion" || id == "accessibility.textScale" || id == "accessibility.highContrast";
}

} // namespace

ipc::Json Shell::settingsStatus() const {
    const auto selected = settings_.input.selected();
    const auto queued = std::ranges::count_if(settings_.queued, [this](const auto& entry) {
        return !settings_.staged.contains(entry.first);
    });
    return {{"open", settings_.open}, {"entries", settings_.entries.size()},
        {"selected", selected < settings_.entries.size() ? settings_.entries[selected].spec->id : ""},
        {"staged", settings_.staged.size() + static_cast<std::size_t>(queued)}, {"committing", settings_.committing},
        {"commits", settings_.commits}, {"error", panelError(settings_.error)}};
}

std::unique_ptr<Node> Shell::settingsScene() const {
    std::vector<desktop::ListRow> rows;
    rows.reserve(settings_.entries.size());
    for (std::size_t i = 0; i < settings_.entries.size(); ++i) {
        const auto& [spec, value] = settings_.entries[i];
        rows.push_back({std::string(spec->id), liveSetting(spec->id) ? "Applies now" : "Applies after restart",
            desktop::formatSetting(*spec, value), settings_.staged.contains(i) || settings_.queued.contains(i)});
    }
    const auto message = panelError(settings_.error);
    const auto summary = settings_.loading ? "Loading…" :
        settings_.committing ? "Saving settings…" : !settings_.staged.empty() ? "Changes pending" : "";
    return desktop::listPanel(shaper_, style_, {"Settings", summary, message,
        "↑ ↓ Select · ← → Change · Enter Toggle or cycle · Esc Close"}, settings_.input, rows);
}

Result<ipc::Json> Shell::toggleSettings() {
    for (auto& output : outputs_) {
        if (!output.settings.surface) continue;
        const bool open = !settings_.close && !output.settings.surface->current().closed;
        closeSettings(output);
        if (open) return ipc::Json{{"open", false}};
    }
    auto* output = actionOutput();
    if (!output) return fail(ErrorCode::SETTINGS_001, "No display output for Settings");

    auto opened = desktopPanel(*output, output->settings, settingsScene(), "jgt-settings", {560, 440}, true);
    if (!opened) return std::unexpected(opened.error());
    settings_.open = true;
    for (auto& other : outputs_) closeStudio(other);
    closePanelPeers(*output);
    if (!settings_.model && !settings_.loading && !settings_.committing) loadSettings();
    return ipc::Json{{"open", true}};
}

void Shell::closeSettings(Output& output) {
    if (!output.settings.surface) return;
    settings_.open = settings_.close = settings_.dirty = false;
    settings_.input.select(0);
    detach(output.settings);
    scheduleSettingsCommit();
    if (!settings_.committing && !settings_.loading) {
        settings_.model.reset();
        settings_.entries.clear();
        settings_.input.setCount(0);
    }
    schedule();
}

void Shell::syncSettings(Output& output) {
    if (!output.settings.surface) return;
    if (settings_.close || output.settings.surface->current().closed) {
        closeSettings(output);
    } else if (std::exchange(settings_.dirty, false)) {
        replacePanelScene(output.settings, settingsScene());
    }
}

void Shell::handleSettingsInput(Output& output, const wayland::InputEvent& event) {
    using enum desktop::ListInput::Action;
    if (!panelKey(output.settings, event) || settings_.close) return;
    const auto action = settings_.input.key(event.keysym, event.text, event.repeated);
    switch (action) {
    case Activate: case Decrease: case Increase: {
        if (settings_.loading || (!settings_.model && !settings_.committing)) return;
        const auto index = settings_.input.selected();
        const auto& [spec, value] = settings_.entries[index];
        const int direction = action == Decrease ? -1 : action == Increase ? 1 : 0;
        auto next = desktop::stepSetting(*spec, value, direction);
        if (!next) return;
        settings_.error.reset();
        stageSetting(index, std::move(*next));
        settings_.commitDue = core::deadlineAfter(settingsDebounce);
        syncSettingsAccessibility();
        scheduleSettingsCommit();
        break;
    }
    case Move: break;
    case Close: settings_.close = true; break;
    case None: case Cancel: case Rollback: return;
    }
    settings_.dirty = true;
    schedule();
}

void Shell::loadSettings() {
    const auto finish = [this](Result<config::SettingsModel> model) {
        settings_.loading = false;
        if (model) {
            settings_.model.emplace(std::move(*model));
            replaySettings();
        } else {
            if (!settings_.error) settings_.error = model.error().code;
            settings_.queued.clear();
            settings_.entries.clear();
            settings_.input.setCount(0);
            if (settings_.savedAccessibility) setLiveAccessibility(*settings_.savedAccessibility);
        }
        settings_.dirty = true;
        schedule();
    };
    if (auto ready = ensureWorkers(); !ready) {
        finish(std::unexpected(ready.error()));
        return;
    }
    settings_.loading = settings_.dirty = true;
    schedule();
    auto load = workers_->submit<config::SettingsModel>({{0, 12}, ++settings_.generation},
        core::deadlineAfter(seconds(5)), os::JobPriority::Interactive, 0,
        [paths = paths_](os::CancellationToken token) -> Result<config::SettingsModel> {
            if (token.stopRequested()) return fail(ErrorCode::SETTINGS_001, "Settings load expired");
            return config::SettingsModel::open(config::ConfigStore(paths));
        }, finish);
    if (load) settings_.job = std::move(*load);
    else finish(std::unexpected(load.error()));
}

void Shell::stageSetting(std::size_t index, config::SettingValue value) {
    auto& entry = settings_.entries[index];
    if (entry.value == value) return;
    if (settings_.committing) {
        // Keep the latest accepted value for each field until the worker returns the model.
        settings_.queued.insert_or_assign(index, value);
    } else {
        auto staged = settings_.model->set(entry.spec->id, value);
        if (!staged) {
            settings_.error = staged.error().code;
            return;
        }
        settings_.staged.insert(index);
    }
    entry.value = std::move(value);
}

void Shell::replaySettings() {
    settings_.savedAccessibility = settings_.model->current()->accessibility;
    settings_.entries.clear();
    for (const auto& spec : config::settingsSchema()) {
        if (!desktop::panelEditable(spec)) continue;
        auto value = settings_.model->get(spec.id);
        if (!value) {
            settings_.error = value.error().code;
            settings_.entries.clear();
            settings_.input.setCount(0);
            settings_.queued.clear();
            settings_.model.reset();
            setLiveAccessibility(*settings_.savedAccessibility);
            return;
        }
        settings_.entries.push_back({&spec, std::move(*value)});
    }
    settings_.input.setCount(settings_.entries.size());
    for (auto& [index, value] : std::exchange(settings_.queued, {})) stageSetting(index, std::move(value));
    syncSettingsAccessibility();
    scheduleSettingsCommit();
    if (!settings_.open && !settings_.committing && !settings_.loading) {
        settings_.model.reset();
        settings_.entries.clear();
        settings_.input.setCount(0);
    }
}

void Shell::scheduleSettingsCommit() {
    settings_.timer.cancel();
    if (settings_.committing || settings_.loading || settings_.staged.empty()) return;
    if (!settings_.open || settings_.commitDue <= core::monoNow()) {
        commitSettings();
        return;
    }
    auto timer = loop_.at(settings_.commitDue, [this] { commitSettings(); });
    if (timer) settings_.timer = std::move(*timer);
    else commitSettings();
}

void Shell::commitSettings() {
    settings_.timer.cancel();
    const auto finish = [this](Result<config::SettingsModel> model) {
        settings_.committing = false;
        settings_.staged.clear();
        if (model) {
            ++settings_.commits;
            settings_.model.emplace(std::move(*model));
            replaySettings();
        } else {
            settings_.error = model.error().code;
            settings_.model.reset();
            loadSettings();
        }
        settings_.dirty = true;
        schedule();
    };
    auto model = std::move(*settings_.model);
    settings_.model.reset();
    settings_.committing = settings_.dirty = true;
    schedule();
    const auto lockDeadline = core::deadlineAfter(seconds(3));
    auto commit = workers_->submit<config::SettingsModel>({{0, 12}, ++settings_.generation},
        core::deadlineAfter(seconds(5)), os::JobPriority::Interactive, 0,
        [model = std::move(model), lockDeadline](os::CancellationToken token) mutable -> Result<config::SettingsModel> {
            if (token.stopRequested()) return fail(ErrorCode::SETTINGS_001, "Settings commit expired");
            if (auto saved = model.apply(lockDeadline); !saved) return std::unexpected(saved.error());
            return std::move(model);
        }, finish);
    if (commit) settings_.job = std::move(*commit);
    else finish(std::unexpected(commit.error()));
}

void Shell::syncSettingsAccessibility() {
    auto next = liveAccessibility_;
    for (const auto& [spec, value] : settings_.entries) {
        if (spec->id == "accessibility.reduceMotion") next.reducedMotion = std::get<bool>(value);
        else if (spec->id == "accessibility.textScale") next.textScale = static_cast<float>(std::get<double>(value));
        else if (spec->id == "accessibility.highContrast") next.highContrast = std::get<bool>(value);
    }
    setLiveAccessibility(next);
}

void Shell::setLiveAccessibility(config::ConfigSnapshot::Accessibility next) {
    next.reducedMotion |= options_.noEffects;
    const bool rebuild = next.textScale != liveAccessibility_.textScale ||
        next.highContrast != liveAccessibility_.highContrast;
    const bool motion = next.reducedMotion != liveAccessibility_.reducedMotion;
    liveAccessibility_ = next;
    if (rebuild || motion) restyle(rebuild);
}
