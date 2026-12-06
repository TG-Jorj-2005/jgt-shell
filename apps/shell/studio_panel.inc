namespace {

std::string_view panelError(std::optional<ErrorCode> error) {
    return error ? errorInfo(*error)->id : std::string_view{};
}

bool panelKey(View& view, const wayland::InputEvent& event) {
    using Kind = wayland::InputEvent::Kind;
    if (event.kind == Kind::KeyboardEnter || event.kind == Kind::KeyboardLeave) {
        view.keyboardEntered = event.kind == Kind::KeyboardEnter;
    }
    return view.keyboardEntered && event.kind == Kind::Key && event.pressed;
}

bool contrastWarning(const theme::Issue& issue) {
    return issue.code == ErrorCode::THEME_002;
}

std::filesystem::path userThemeDirectory(const os::XdgPaths& paths) {
    const auto& data = paths.path(os::XdgDir::Data);
    return data.empty() ? data : data / "themes";
}

Result<std::filesystem::path> studioDirectory(const os::XdgPaths& paths, std::string_view name) {
    if (auto ensured = paths.ensureDir(os::XdgDir::Data); !ensured) return std::unexpected(ensured.error());
    auto directory = paths.path(os::XdgDir::Data) / name;
    if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
        return fail(ErrorCode::THEME_003, "Could not create theme data directory", errno);
    }
    return directory;
}

} // namespace

Result<ipc::Json> Shell::pickerAction(desktop::LauncherMode mode, const ipc::Json& params) {
    auto result = launcherAction(mode, params);
    if (result && result->at("open").get<bool>()) {
        for (auto& output : outputs_) {
            closeStudio(output);
            closeSettings(output);
        }
    }
    return result;
}

void Shell::closePanelPeers(Output& output) {
    for (auto& other : outputs_) closeLauncher(other);
    leaveBarKeyboard();
    output.closePopup = true;
    output.wallpaperGallery.close = true;
    output.closeNotificationCenter = true;
    closeControlCenter_ = true;
}

ipc::Json Shell::studioStatus() const {
    const auto selected = studio_.input.selected();
    return {{"open", studio_.open}, {"previewing", studio_.previewing}, {"themes", studio_.catalogue.size()},
        {"selected", selected < studio_.catalogue.size() ? studio_.catalogue[selected].id : ""},
        {"contrast_warnings", std::ranges::count_if(themes_.active().issues, contrastWarning)},
        {"commits", studio_.commits}, {"error", panelError(studio_.error)}};
}

std::unique_ptr<Node> Shell::studioScene() const {
    std::vector<desktop::ListRow> rows;
    rows.reserve(studio_.catalogue.size());
    for (const auto& theme : studio_.catalogue) {
        const bool preview = studio_.previewing && theme.id == themes_.active().id;
        const bool active = theme.id == studio_.committed;
        rows.push_back({theme.name, theme.family + " · " + theme.variant + " · " + theme.appearance +
            (theme.builtin ? " · built-in" : " · user"), preview ? "Preview" : active ? "Active" : "", preview || active});
    }
    const auto& issues = themes_.active().issues;
    const auto warnings = std::ranges::count_if(issues, contrastWarning);
    std::string summary;
    if (warnings > 0) {
        summary = "Contrast warnings (" + std::to_string(warnings) + ")";
        std::set<std::string_view> roles;
        for (const auto& issue : issues) {
            if (contrastWarning(issue)) roles.insert(std::string_view(issue.pointer).substr(issue.pointer.rfind('/') + 1));
        }
        for (const auto role : roles) {
            summary += " · ";
            summary += role;
        }
    }
    auto message = panelError(studio_.error);
    if (message.empty()) {
        if (studio_.loading) message = "Loading…";
        else if (studio_.saving) message = "Saving theme…";
    }
    return desktop::listPanel(shaper_, style_, {"JGT Studio", summary, message,
        "↑ ↓ Preview · Enter Apply · C Cancel preview · R Roll back · Esc Close"}, studio_.input, rows);
}

Result<ipc::Json> Shell::toggleStudio() {
    for (auto& output : outputs_) {
        if (!output.studio.surface) continue;
        const bool open = !studio_.close && !output.studio.surface->current().closed;
        closeStudio(output);
        if (open) return ipc::Json{{"open", false}};
    }
    auto* output = actionOutput();
    if (!output) return fail(ErrorCode::THEME_001, "No display output for Studio");

    if (!studio_.previewing) studio_.committed = themes_.active().id;
    studio_.loading = true;
    auto opened = desktopPanel(*output, output->studio, studioScene(), "jgt-studio", {560, 440}, true);
    if (!opened) {
        studio_.loading = false;
        return std::unexpected(opened.error());
    }
    studio_.open = true;
    for (auto& other : outputs_) closeSettings(other);
    closePanelPeers(*output);
    loadStudioCatalogue();
    return ipc::Json{{"open", true}};
}

void Shell::closeStudio(Output& output) {
    if (!output.studio.surface) return;
    cancelStudioPreview();
    studio_.scan.cancel();
    ++studio_.scanGeneration;
    studio_.catalogue.clear();
    studio_.input = {};
    studio_.open = studio_.close = studio_.dirty = studio_.loading = false;
    detach(output.studio);
    schedule();
}

void Shell::syncStudio(Output& output) {
    if (!output.studio.surface) return;
    if (studio_.close || output.studio.surface->current().closed) {
        closeStudio(output);
    } else if (std::exchange(studio_.dirty, false)) {
        replacePanelScene(output.studio, studioScene());
    }
}

void Shell::loadStudioCatalogue() {
    const auto finish = [this](Result<std::vector<theme::ThemeInfo>> catalogue) {
        studio_.loading = false;
        if (catalogue) {
            studio_.catalogue = std::move(*catalogue);
            selectStudioTheme();
        } else {
            studio_.error = catalogue.error().code;
        }
        studio_.dirty = true;
        schedule();
    };
    if (auto ready = ensureWorkers(); !ready) {
        finish(std::unexpected(ready.error()));
        return;
    }
    studio_.loading = studio_.dirty = true;
    schedule();
    const auto stamp = ++studio_.scanGeneration;
    auto scan = workers_->submit<std::vector<theme::ThemeInfo>>({{0, 10}, stamp}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Interactive, 0,
        [directory = userThemeDirectory(paths_)](os::CancellationToken token)
            -> Result<std::vector<theme::ThemeInfo>> {
            if (token.stopRequested()) return fail(ErrorCode::THEME_001, "Theme catalogue load expired");
            // Own a registry with no persistence state in case the worker outlives shell shutdown.
            return theme::ThemeEngine(directory).catalogue();
        }, [this, finish, stamp](Result<std::vector<theme::ThemeInfo>> catalogue) {
            if (stamp == studio_.scanGeneration) finish(std::move(catalogue));
        });
    if (scan) studio_.scan = std::move(*scan);
    else finish(std::unexpected(scan.error()));
}

void Shell::selectStudioTheme() {
    studio_.input.setCount(studio_.catalogue.size());
    const auto active = std::ranges::find(studio_.catalogue, themes_.active().id, &theme::ThemeInfo::id);
    studio_.input.select(active == studio_.catalogue.end() ? 0 :
        static_cast<std::size_t>(active - studio_.catalogue.begin()));
}

void Shell::cancelStudioPreview() {
    if (!studio_.previewing) return;
    auto cancelled = themes_.cancelPreview();
    if (cancelled) {
        studio_.previewing = false;
        studio_.error.reset();
        selectStudioTheme();
    } else {
        studio_.error = cancelled.error().code;
    }
}

void Shell::handleStudioInput(Output& output, const wayland::InputEvent& event) {
    using enum desktop::ListInput::Action;
    if (!panelKey(output.studio, event) || studio_.close) return;
    const auto action = studio_.input.key(event.keysym, event.text, event.repeated);
    switch (action) {
    case Move: {
        const auto& id = studio_.catalogue[studio_.input.selected()].id;
        if (id == studio_.committed) {
            cancelStudioPreview();
        } else if (id != themes_.active().id) {
            auto preview = themes_.preview(id);
            if (preview) {
                studio_.previewing = true;
                studio_.error.reset();
            } else {
                studio_.error = preview.error().code;
            }
        }
        break;
    }
    case Activate:
    case Rollback: {
        // Keep one durable config write in flight, ordered with panel settings writes.
        if (studio_.saving) return;
        const bool apply = studio_.input.selected() < studio_.catalogue.size() && studio_.previewing &&
            studio_.catalogue[studio_.input.selected()].id == themes_.active().id;
        const bool rollback = action == Rollback;
        if (!rollback && !apply) return;
        auto changed = rollback ? themes_.rollback() : themes_.commitPreview();
        if (changed) {
            studio_.previewing = false;
            studio_.committed = themes_.active().id;
            studio_.error = changed->persistenceWarning ?
                std::optional(changed->persistenceWarning->code) : std::nullopt;
            selectStudioTheme();
            persistStudioTheme();
        } else {
            studio_.error = changed.error().code;
        }
        break;
    }
    case Cancel: cancelStudioPreview(); break;
    case Close: studio_.close = true; break;
    case None: case Decrease: case Increase: return;
    }
    studio_.dirty = true;
    schedule();
}

void Shell::persistStudioTheme() {
    const auto finish = [this](Result<void> saved) {
        studio_.saving = false;
        if (saved) ++studio_.commits;
        else studio_.error = saved.error().code;
        studio_.dirty = true;
        schedule();
    };
    if (auto ready = ensureWorkers(); !ready) {
        finish(std::unexpected(ready.error()));
        return;
    }
    const auto stamp = ++studio_.commitGeneration;
    auto commit = workers_->submit<void>({{0, 11}, stamp}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Interactive, 0, [paths = paths_, id = studio_.committed](os::CancellationToken token)
            -> Result<void> {
            // A one-key edit merges into the latest document, so a revision that changed between
            // open and commit (for example a Settings flush) is retried once from a fresh read.
            Result<void> saved;
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto model = config::SettingsModel::open(config::ConfigStore(paths));
                if (!model) return std::unexpected(model.error());
                if (auto staged = model->set("general.theme", id); !staged) return staged;
                if (token.stopRequested()) return fail(ErrorCode::THEME_001, "Theme config write expired");
                saved = model->apply();
                if (saved || saved.error().code != ErrorCode::CONFIG_004) break;
            }
            return saved;
        }, finish);
    if (commit) {
        studio_.saving = true;
        studio_.commit = std::move(*commit);
    } else {
        finish(std::unexpected(commit.error()));
    }
}

Result<ipc::Json> Shell::importStudioTheme(const ipc::Json& params) {
    const auto theme = themes_.importTheme(params.at("path").get_ref<const std::string&>());
    if (!theme) return std::unexpected(theme.error());
    if (auto directory = studioDirectory(paths_, "themes"); !directory) return std::unexpected(directory.error());
    if (auto installed = themes_.installTheme(*theme); !installed) return std::unexpected(installed.error());
    if (studio_.open) loadStudioCatalogue();
    return ipc::Json{{"id", theme->id}};
}

Result<ipc::Json> Shell::exportStudioTheme(const ipc::Json& params) {
    const auto& id = params.at("id").get_ref<const std::string&>();
    const auto theme = themes_.resolve(id);
    if (!theme.valid() || theme.id != id) return fail(ErrorCode::THEME_001, "No valid theme with this ID");
    auto bytes = themes_.exportTheme(theme);
    if (!bytes) return std::unexpected(bytes.error());
    auto directory = studioDirectory(paths_, "exports");
    if (!directory) return std::unexpected(directory.error());
    const auto filename = id.substr(id.find(':') + 1) + ".json";
    if (auto saved = os::atomicWrite(*directory / filename, *bytes); !saved) return std::unexpected(saved.error());
    return ipc::Json{{"ok", true}};
}
