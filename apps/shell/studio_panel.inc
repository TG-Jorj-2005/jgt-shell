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

Result<void> checkStudioDirectory(int fd, mode_t forbidden) {
    struct stat status {};
    if (::fstat(fd, &status) != 0) {
        return fail(ErrorCode::THEME_003, "Could not inspect theme data directory", errno);
    }
    if (status.st_uid != ::geteuid() || (status.st_mode & forbidden) != 0) {
        return fail(ErrorCode::THEME_003, "Unsafe theme data directory ownership or permissions");
    }
    return {};
}

Result<os::UniqueFd> studioDirectory(const os::XdgPaths& paths, const char* name) {
    if (const auto ensured = paths.ensureDir(os::XdgDir::Data); !ensured) {
        return fail(ErrorCode::THEME_003, "Could not prepare application data directory", ensured.error().systemError);
    }
    const auto parent = os::openStorageDirectory(paths.path(os::XdgDir::Data));
    if (!parent) {
        return fail(ErrorCode::THEME_003, "Could not open application data directory", parent.error().systemError);
    }
    if (const auto checked = checkStudioDirectory(parent->get(), 0022); !checked) {
        return std::unexpected(checked.error());
    }
    if (::mkdirat(parent->get(), name, 0700) != 0 && errno != EEXIST) {
        return fail(ErrorCode::THEME_003, "Could not create theme data directory", errno);
    }
    os::UniqueFd directory(::openat(parent->get(), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!directory) return fail(ErrorCode::THEME_003, "Could not open theme data directory", errno);
    if (const auto checked = checkStudioDirectory(directory.get(), 0077); !checked) {
        return std::unexpected(checked.error());
    }
    return directory;
}

Result<void> checkStudioThemeQuota(int directory) {
    constexpr std::size_t maxThemes = 256;
    constexpr std::size_t scanLimit = 512;
    os::UniqueFd listing(::openat(directory, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!listing) return fail(ErrorCode::THEME_003, "Could not list installed themes", errno);
    const auto close = [](DIR* stream) { ::closedir(stream); };
    const std::unique_ptr<DIR, decltype(close)> stream(::fdopendir(listing.get()), close);
    if (!stream) return fail(ErrorCode::THEME_003, "Could not list installed themes", errno);
    listing.release();

    std::size_t themes = 0;
    std::size_t visited = 0;
    while (visited < scanLimit) {
        errno = 0;
        const auto* entry = ::readdir(stream.get());
        if (!entry) {
            if (errno != 0) return fail(ErrorCode::THEME_003, "Could not read installed themes", errno);
            return {};
        }
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") continue;
        ++visited;
        if (!name.ends_with(".json")) continue;
        struct stat status {};
        if (::fstatat(directory, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
            return fail(ErrorCode::THEME_003, "Could not inspect installed theme", errno);
        }
        if (S_ISREG(status.st_mode) && ++themes >= maxThemes) {
            return fail(ErrorCode::THEME_003, "Installed theme quota reached");
        }
    }
    return fail(ErrorCode::THEME_003, "Installed theme scan limit reached");
}

Result<std::string> importStudioFile(const theme::ThemeEngine& engine, const os::XdgPaths& paths,
                                    const std::string& path, bool install, os::CancellationToken token) {
    auto candidate = engine.importTheme(path);
    if (!candidate) return std::unexpected(candidate.error());
    if (install) {
        if (token.stopRequested()) return fail(ErrorCode::CORE_003, "Studio import expired");
        auto directory = studioDirectory(paths, "themes");
        if (!directory) return std::unexpected(directory.error());
        const auto quota = checkStudioThemeQuota(directory->get());
        if (!quota) return std::unexpected(quota.error());
        if (token.stopRequested()) return fail(ErrorCode::CORE_003, "Studio import expired");
        // The quota pins the verified directory. ThemeEngine still reopens its path for the install.
        if (const auto installed = engine.installTheme(*candidate); !installed) {
            return std::unexpected(installed.error());
        }
    }
    return std::move(candidate->id);
}

Result<std::string> exportStudioFile(const theme::ThemeEngine& engine, const os::XdgPaths& paths,
                                    const std::string& id, os::CancellationToken token) {
    const auto candidate = engine.resolve(id);
    if (!candidate.valid() || candidate.id != id) return fail(ErrorCode::THEME_001, "No valid theme with this ID");
    const auto bytes = engine.exportTheme(candidate);
    if (!bytes) return std::unexpected(bytes.error());
    if (token.stopRequested()) return fail(ErrorCode::CORE_003, "Studio export expired");
    auto directory = studioDirectory(paths, "exports");
    if (!directory) return std::unexpected(directory.error());
    auto filename = id + ".json";
    filename[id.find(':')] = '-';
    if (token.stopRequested()) return fail(ErrorCode::CORE_003, "Studio export expired");
    if (const auto saved = os::atomicWriteAt(directory->get(), filename, *bytes); !saved) {
        return std::unexpected(saved.error());
    }
    return id;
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
    ipc::Json fileAction = nullptr;
    if (studio_.fileAction) {
        const auto& [request, action, install, result] = *studio_.fileAction;
        const bool done = result && result->has_value();
        fileAction = {{"request", request}, {"action", action},
            {"state", !result ? "pending" : done ? "done" : "failed"},
            {"id", done ? ipc::Json(**result) : ipc::Json(nullptr)}, {"installed", done && install},
            {"error", result && !done ? ipc::Json(errorInfo(result->error().code)->id) : ipc::Json(nullptr)}};
    }
    return {{"open", studio_.open}, {"previewing", studio_.previewing}, {"themes", studio_.catalogue.size()},
        {"selected", selected < studio_.catalogue.size() ? studio_.catalogue[selected].id : ""},
        {"contrast_warnings", std::ranges::count_if(themes_.active().issues, contrastWarning)},
        {"commits", studio_.commits}, {"error", panelError(studio_.error)}, {"file_action", std::move(fileAction)}};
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
            // Give up on a contended store lock well before the 5 s job deadline, so a timed-out
            // job never commits after the panel has reported the failure.
            const auto lockDeadline = core::deadlineAfter(seconds(3));
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto model = config::SettingsModel::open(config::ConfigStore(paths));
                if (!model) return std::unexpected(model.error());
                if (auto staged = model->set("general.theme", id); !staged) return staged;
                if (token.stopRequested()) return fail(ErrorCode::THEME_001, "Theme config write expired");
                saved = model->apply(lockDeadline);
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
    return startStudioFileAction("import", params.at("path").get_ref<const std::string&>(),
                                 params.value("install", false));
}

Result<ipc::Json> Shell::exportStudioTheme(const ipc::Json& params) {
    return startStudioFileAction("export", params.at("id").get_ref<const std::string&>(), false);
}

Result<ipc::Json> Shell::startStudioFileAction(std::string_view action, std::string input, bool install) {
    // A worker can report timeout before its storage call has returned. Keep the action exclusive.
    if (!studio_.fileInput.expired() || (studio_.fileAction && !studio_.fileAction->result)) {
        return fail(ErrorCode::IPC_002, "Studio file action pending");
    }
    if (const auto ready = ensureWorkers(); !ready) return std::unexpected(ready.error());
    const auto request = ++studio_.fileGeneration;
    auto argument = std::make_shared<const std::string>(std::move(input));
    auto job = workers_->submit<std::string>({{0, 13}, request}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Interactive, 0,
        [paths = paths_, argument, action, install](os::CancellationToken token) -> Result<std::string> {
            if (token.stopRequested()) return fail(ErrorCode::CORE_003, "Studio file action expired");
            const theme::ThemeEngine engine(userThemeDirectory(paths));
            return action == "import" ? importStudioFile(engine, paths, *argument, install, token) :
                                        exportStudioFile(engine, paths, *argument, token);
        }, [this, request](Result<std::string> result) {
            if (!studio_.fileAction || studio_.fileAction->request != request) return;
            auto& actionStatus = *studio_.fileAction;
            actionStatus.result.emplace(std::move(result));
            if (*actionStatus.result && actionStatus.install && studio_.open) loadStudioCatalogue();
        });
    if (!job) return std::unexpected(job.error());
    studio_.fileInput = argument;
    studio_.fileAction = StudioState::FileAction{request, action, install, std::nullopt};
    studio_.fileJob = std::move(*job);
    return ipc::Json{{"request", request}};
}
