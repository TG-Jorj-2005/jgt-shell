namespace {

using desktop::LauncherMode;
constexpr std::size_t launcherProviderLimit = 8;
constexpr std::size_t launcherProviderBytes = 8192;
constexpr std::size_t launcherResultLimit = 4 * launcherProviderLimit;

std::string_view launcherModeName(LauncherMode mode) {
    switch (mode) {
    case LauncherMode::Universal: return "launcher";
    case LauncherMode::Clipboard: return "clipboard";
    case LauncherMode::Emoji: return "emoji";
    }
    return "launcher";
}

std::string_view launcherIndexName(LauncherState::Index index) {
    using enum LauncherState::Index;
    switch (index) {
    case Unscanned: return "unscanned";
    case Scanning: return "scanning";
    case Ready: return "ready";
    case Failed: return "failed";
    }
    return "failed";
}

std::string clipboardPreview(std::string_view bytes) {
    constexpr std::size_t limit = 192;
    auto length = std::min(bytes.size(), limit);
    while (length < bytes.size() && (static_cast<unsigned char>(bytes[length]) & 0xC0) == 0x80) --length;
    auto text = std::string(bytes.substr(0, length));
    if (!validUtf8(text)) return "Clipboard text";
    for (auto& ch : text) {
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) ch = ' ';
    }
    if (length < bytes.size()) text += "…";
    return text;
}

} // namespace

Result<void> LauncherClipboard::writeText(std::string_view text, core::MonoTime deadline) noexcept try {
    if (core::monoNow() >= deadline || text.size() > clipboard::maxHistoryText || text.empty() || !validUtf8(text))
        return fail(ErrorCode::LAUNCHUI_003, "Invalid or expired clipboard action");
    return port_.setSelection({{"text/plain;charset=utf-8", std::string(text)}});
} catch (...) {
    return fail(ErrorCode::LAUNCHUI_003, "Could not prepare clipboard selection");
}

void Shell::initLauncherProviders() {
    if (launcher_.applications) return;
    launcher_.process.emplace(config_.launcher.terminal);
    launcher_.clipboardWriter.emplace(display_->clipboard());
    launcher_.applications.emplace(*launcher_.process);
    if (options_.noExtensions) return;
    launcher_.calculator.emplace(*launcher_.clipboardWriter);
    const auto* language = std::getenv("LC_ALL");
    if (!language || !*language) language = std::getenv("LC_MESSAGES");
    if (!language || !*language) language = std::getenv("LANG");
    const auto locale = std::string_view(language ? language : "");
    const bool romanian = locale == "ro" || locale.starts_with("ro_") || locale.starts_with("ro-");
    launcher_.emoji.emplace(*launcher_.clipboardWriter,
        romanian ? launcher::EmojiLanguage::Romanian : launcher::EmojiLanguage::English);
    if (compositor_) {
        launcher_.windows.emplace(compositor_->state(), [this](platform::WindowId id) {
            return compositor_->execute(platform::FocusWindow{id}, [this](Result<void> result) {
                if (!result) log(ModuleId::Desktop, result.error().code);
            });
        });
    }
}

ipc::Json Shell::launcherStatus() const {
    using ipc::Json;
    return {{"mode", launcher_.mode ? Json(launcherModeName(*launcher_.mode)) : Json(nullptr)},
        {"index", launcherIndexName(launcher_.index)}, {"applications", launcher_.applicationsCount},
        {"results", launcher_.rows.size()}, {"clipboard_entries", launcher_.history.entries().size()},
        {"capture_enabled", config_.clipboard.enabled && !options_.noExtensions},
        {"persistence_ready", launcher_.storageReady}};
}

std::string_view Shell::launcherMessage() const {
    if (!launcher_.message.empty()) return launcher_.message;
    if (launcher_.mode == LauncherMode::Universal) {
        if (launcher_.index == LauncherState::Index::Scanning) return "Indexing applications…";
        if (launcher_.index == LauncherState::Index::Failed) return "Application index unavailable. Press F5 to retry.";
    }
    if (!launcher_.rows.empty()) return {};
    if (launcher_.mode == LauncherMode::Clipboard && (!config_.clipboard.enabled || options_.noExtensions))
        return "Clipboard history is disabled";
    if (launcher_.mode == LauncherMode::Clipboard && launcher_.input.query().empty())
        return "Clipboard history is empty";
    return "No results";
}

Result<ipc::Json> Shell::launcherAction(LauncherMode mode, const ipc::Json& params) {
    if (!params.is_object() || !params.empty()) return fail(ErrorCode::IPC_004, "Picker toggle takes no parameters");
    if (options_.noExtensions && mode != LauncherMode::Universal)
        return fail(ErrorCode::LAUNCHUI_003, "Optional launcher providers are disabled");
    const bool sameMode = launcher_.mode == mode;
    for (auto& output : outputs_) {
        if (!output.launcher.surface) continue;
        const bool open = !launcher_.close && !output.launcher.surface->current().closed;
        closeLauncher(output);
        if (sameMode && open) return ipc::Json{{"open", false}};
    }
    auto* output = actionOutput();
    if (!output) return fail(ErrorCode::LAUNCHUI_003, "No display output for launcher");

    initLauncherProviders();
    auto node = desktop::launcherView(shaper_, style_, mode, launcher_.input, {}, {});
    auto opened = desktopPanel(*output, output->launcher, std::move(node), "jgt-launcher", {520, 360}, true);
    if (!opened) return std::unexpected(opened.error());
    leaveBarKeyboard();
    output->closePopup = true;
    output->wallpaperGallery.close = true;
    output->closeNotificationCenter = true;
    closeControlCenter_ = true;
    launcher_.mode = mode;
    if (mode == LauncherMode::Universal &&
        (launcher_.index == LauncherState::Index::Unscanned || launcher_.index == LauncherState::Index::Failed))
        rescanLauncher();
    queryLauncher();
    return ipc::Json{{"open", true}};
}

void Shell::cancelLauncherQuery() {
    ++launcher_.query;
    launcher_.cancellation.request_stop();
    launcher_.queryTimer.cancel();
    launcher_.actionTimer.cancel();
    launcher_.activation.cancel();
    for (auto& provider : launcher_.providers) provider.pending = false;
    for (auto& request : launcher_.requests) request.cancel();
}

void Shell::closeLauncher(Output& output) {
    if (!output.launcher.surface) return;
    cancelLauncherQuery();
    detach(output.launcher);
    launcher_.mode.reset();
    launcher_.input = {};
    launcher_.rows.clear();
    launcher_.targets.clear();
    launcher_.message = {};
    launcher_.close = false;
    launcher_.dirty = false;
    schedule();
}

void Shell::syncLauncher(Output& output) {
    if (!output.launcher.surface) return;
    if (launcher_.close || output.launcher.surface->current().closed) {
        closeLauncher(output);
        return;
    }
    if (launcher_.mode == LauncherMode::Universal && launcher_.windows && compositor_ &&
        launcher_.windowsRevision != compositor_->state().snapshot().number)
        queryLauncher();
    if (std::exchange(launcher_.dirty, false)) {
        replacePanelScene(output.launcher, desktop::launcherView(shaper_, style_, *launcher_.mode,
            launcher_.input, launcher_.rows, launcherMessage()));
    }
}

void Shell::handleLauncherInput(Output& output, const wayland::InputEvent& event) {
    using Kind = wayland::InputEvent::Kind;
    using enum desktop::LauncherInput::Action;
    if (event.kind == Kind::KeyboardEnter || event.kind == Kind::KeyboardLeave) {
        output.launcher.keyboardEntered = event.kind == Kind::KeyboardEnter;
        return;
    }
    if (launcher_.close || !output.launcher.keyboardEntered || event.kind != Kind::Key || !event.pressed) return;
    switch (launcher_.input.key(event.keysym, event.text, event.repeated)) {
    case None: return;
    case Search: queryLauncher(); return;
    case Rescan: if (launcher_.mode == LauncherMode::Universal) rescanLauncher(); return;
    case Move: launcher_.dirty = true; break;
    case Activate: activateLauncher(); return;
    case Close: launcher_.close = true; break;
    }
    schedule();
}

void Shell::rescanLauncher() {
    using enum LauncherState::Index;
    if (launcher_.index == Scanning) return;
    auto workers = ensureWorkers();
    if (!workers) {
        launcher_.index = Failed;
        launcher_.dirty = true;
        schedule();
        return;
    }
    launcher_.index = Scanning;
    launcher_.message = {};
    launcher_.dirty = true;
    schedule();
    const auto stamp = ++launcher_.scanGeneration;
    auto scan = workers_->submit<launcher::ApplicationIndex>({{0, 7}, stamp}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Interactive, 0,
        [options = AppLauncher::scanOptions()](os::CancellationToken token) {
            if (token.stopRequested()) return Result<launcher::ApplicationIndex>(
                fail(ErrorCode::LAUNCHUI_003, "Application scan cancelled"));
            return launcher::scanApplications(options);
        }, [this, stamp](Result<launcher::ApplicationIndex> index) {
            if (stamp != launcher_.scanGeneration) return;
            launcher_.index = index ? Ready : Failed;
            if (index) {
                launcher_.applicationsCount = index->entries().size();
                launcher_.applications->rescan(std::move(*index));
            } else log(ModuleId::Desktop, ErrorCode::LAUNCHUI_003);
            if (launcher_.mode == LauncherMode::Universal) queryLauncher();
        });
    if (scan) launcher_.scan = std::move(*scan);
    else {
        launcher_.index = Failed;
        log(ModuleId::Desktop, ErrorCode::LAUNCHUI_003);
    }
}

void Shell::queryLauncher() {
    cancelLauncherQuery();
    launcher_.rows.clear();
    launcher_.targets.clear();
    launcher_.input.resetSelection();
    launcher_.message = {};
    launcher_.dirty = true;
    schedule();
    if (launcher_.mode == LauncherMode::Clipboard) {
        const auto text = launcher_.input.query();
        const auto matches = launcher_.history.searchText(text, launcherProviderLimit);
        for (const auto& entry : launcher_.history.entries()) {
            const bool image = entry.kind == clipboard::HistoryKind::Png;
            if ((image && (memoryReduced_ || !text.empty())) || (!image && !std::ranges::contains(matches, entry.id))) continue;
            launcher_.rows.push_back({image ? "PNG image" : clipboardPreview(entry.bytes), {}});
            launcher_.targets.push_back({nullptr, entry.id});
            if (launcher_.rows.size() == launcherProviderLimit) break;
        }
        launcher_.input.setCount(launcher_.rows.size());
        return;
    }

    using extensions::LauncherProvider;
    auto* emoji = launcher_.emoji ? &*launcher_.emoji : nullptr;
    std::array<LauncherProvider*, 4> providers{&*launcher_.applications,
        launcher_.calculator ? &*launcher_.calculator : nullptr,
        launcher_.windows ? &*launcher_.windows : nullptr, emoji};
    if (launcher_.windows && compositor_) launcher_.windowsRevision = compositor_->state().snapshot().number;
    const auto query = launcher_.query;
    launcher_.cancellation = std::stop_source{};
    const auto deadline = core::deadlineAfter(milliseconds(80));
    auto timer = loop_.at(deadline, [this, query] {
        if (launcher_.query != query) return;
        launcher_.cancellation.request_stop();
        for (std::size_t i = 0; i < launcher_.requests.size(); ++i) {
            launcherProviderResult(i, core::RecoveryOutcome::Failed, ErrorCode::EXT_001);
            launcher_.requests[i].cancel();
        }
    });
    if (!timer) return;
    launcher_.queryTimer = std::move(*timer);
    for (std::size_t i = 0; i < providers.size(); ++i) {
        auto* provider = providers[i];
        auto& state = launcher_.providers[i];
        if (!provider || state.isolation.disabled() || (launcher_.mode == LauncherMode::Emoji && provider != emoji))
            continue;
        state.pending = true;
        const auto providerDeadline = std::min(deadline, core::deadlineAfter(milliseconds(20)));
        try {
#ifdef JGT_FAULT_INJECTION
            if (const auto* fault = std::getenv("JGT_FAULT");
                i == 1 && fault && std::string_view(fault) == "provider-failure") {
                launcherProviderResult(i, core::RecoveryOutcome::Failed, ErrorCode::EXT_001);
                continue;
            }
#endif
            auto request = provider->query({query, std::string(launcher_.input.query()), launcherProviderLimit,
                launcherProviderBytes, providerDeadline}, launcher_.cancellation.get_token(),
            [this, provider, i, query, providerDeadline](Result<extensions::LauncherResults> batch) {
                using core::RecoveryOutcome;
                if (query != launcher_.query || !launcher_.providers[i].pending) return;
                if (!batch) {
                    const auto code = batch.error().code;
                    const bool inputError = code == ErrorCode::LAUNCHER_005 || code == ErrorCode::LAUNCHER_006 ||
                        code == ErrorCode::LAUNCHER_007;
                    launcherProviderResult(i, inputError ? RecoveryOutcome::Succeeded : RecoveryOutcome::Failed, code);
                    return;
                }
                if (batch->query != query || core::monoNow() >= providerDeadline ||
                    batch->entries.size() > launcherProviderLimit) {
                    launcherProviderResult(i, RecoveryOutcome::Failed, ErrorCode::EXT_001);
                    return;
                }
                if (batch->availability != core::Availability::Available) {
                    launcherProviderResult(i, RecoveryOutcome::Deferred);
                    return;
                }
                launcherProviderResult(i, RecoveryOutcome::Succeeded);
                std::size_t bytes = launcherProviderBytes;
                for (auto& entry : batch->entries) {
                    const auto size = entry.id.size() + entry.title.size() + entry.subtitle.size() + entry.icon.size();
                    if (size > bytes || launcher_.rows.size() == launcherResultLimit) break;
                    bytes -= size;
                    if (entry.id.empty() || !validUtf8(entry.title) || !validUtf8(entry.subtitle)) continue;
                    launcher_.rows.push_back({std::move(entry.title), std::move(entry.subtitle)});
                    launcher_.targets.push_back({provider, std::move(entry.id)});
                }
                launcher_.input.setCount(launcher_.rows.size());
                launcher_.dirty = true;
                schedule();
            });
            if (request) launcher_.requests[i] = std::move(*request);
            else launcherProviderResult(i, core::RecoveryOutcome::Failed, request.error().code);
        } catch (const std::bad_alloc&) {
            launcherProviderResult(i, core::RecoveryOutcome::Failed, ErrorCode::CORE_003);
        } catch (...) {
            launcherProviderResult(i, core::RecoveryOutcome::Failed, ErrorCode::EXT_001);
        }
    }
}

void Shell::activateLauncher() {
    if (launcher_.activation || launcher_.input.selected() >= launcher_.targets.size()) return;
    const auto& target = launcher_.targets[launcher_.input.selected()];
    const auto deadline = core::deadlineAfter(seconds(1));
    const auto finish = [this](Result<extensions::ActionReceipt> receipt) {
        if (receipt) launcher_.close = true;
        else {
            launcher_.message = receipt.error().code == ErrorCode::LAUNCHUI_002 ?
                "Configure a terminal argv to open this application" : "Could not activate this result";
            launcher_.dirty = true;
        }
        schedule();
    };
    if (target.provider) {
        // Built-in providers deliver activation synchronously and revalidate their result generation.
        auto activated = target.provider->activate(target.id, {deadline, false}, finish);
        if (!activated) finish(std::unexpected(activated.error()));
        return;
    }

    const auto& entries = launcher_.history.entries();
    const auto entry = std::ranges::find(entries, target.id, &clipboard::HistoryEntry::id);
    if (entry == entries.end()) {
        finish(fail(ErrorCode::LAUNCHUI_003, "Clipboard result is stale"));
        return;
    }
    Result<void> copied;
    if (entry->kind == clipboard::HistoryKind::Png) {
        std::vector<platform::ClipboardData> contents;
        contents.push_back({"image/png", entry->bytes});
        copied = display_->clipboard().setSelection(std::move(contents));
    } else {
        copied = launcher_.clipboardWriter->writeText(entry->bytes, deadline);
    }
    if (!copied) finish(std::unexpected(copied.error()));
    else finish(extensions::ActionReceipt::Accepted);
}

void Shell::initClipboardCapture() {
    if (!config_.clipboard.enabled || options_.noExtensions) return;
    const clipboard::HistoryOptions options{.enabled = true, .images = config_.clipboard.images,
        .persist = config_.clipboard.persist};
    launcher_.history = clipboard::ClipboardHistory(options);
    if (options.persist && ensureWorkers()) {
        launcher_.storage = std::make_shared<clipboard::ClipboardHistory>(options);
        // Probe on a worker first: the restore is admitted for the size of the descriptor it reads.
        auto probed = workers_->submit<clipboard::HistoryFile>({{0, 8}, ++launcher_.loadGeneration},
            core::deadlineAfter(seconds(5)), os::JobPriority::Background, 0,
            [paths = paths_, storage = launcher_.storage](os::CancellationToken token) -> Result<clipboard::HistoryFile> {
                if (token.stopRequested()) return fail(ErrorCode::LAUNCHUI_003, "Clipboard restore cancelled");
                if (auto directory = paths.ensureDir(os::XdgDir::State); !directory)
                    return std::unexpected(directory.error());
                return storage->probe(paths.path(os::XdgDir::State));
            }, [this](Result<clipboard::HistoryFile> file) {
                if (!file || !restoreClipboardHistory(std::move(*file))) {
                    log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
                    startClipboardCapture();
                }
            });
        if (probed) {
            launcher_.load = std::move(*probed);
            return;
        }
    }
    if (options.persist) log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
    startClipboardCapture();
}

bool Shell::restoreClipboardHistory(clipboard::HistoryFile file) {
    // Restore holds the file text (1x), its JSON tree (1x) and the decoded entries (0.5x), then
    // copies the entries out of the storage object. The lexer's two token buffers can each grow
    // to twice the longest string, which load() bounds before parsing. The read never passes
    // file.size, and maxHistoryFileBytes bounds the products. The multipliers are estimates.
    const auto size = std::min(file.size, clipboard::maxHistoryFileBytes);
    const auto peak = 64 * 1024 + 3 * size + 4 * std::min(size, clipboard::maxHistoryTokenBytes);
    auto loaded = workers_->submit<clipboard::ClipboardHistory>({{0, 8}, ++launcher_.loadGeneration},
        core::deadlineAfter(seconds(5)), os::JobPriority::Background, peak,
        [paths = paths_, storage = launcher_.storage, file = std::move(file)](os::CancellationToken token) mutable
            -> Result<clipboard::ClipboardHistory> {
            if (token.stopRequested()) return fail(ErrorCode::LAUNCHUI_003, "Clipboard restore cancelled");
            if (auto result = storage->load(paths.path(os::XdgDir::State), std::move(file)); !result)
                return std::unexpected(result.error());
            // The storage object keeps only the file revision; the owning thread keeps the entries.
            auto restored = *storage;
            for (const auto& entry : restored.entries()) storage->erase(entry.id);
            return restored;
        }, [this](Result<clipboard::ClipboardHistory> history) {
            if (history) {
                launcher_.history = std::move(*history);
                launcher_.storageReady = true;
                if (launcher_.mode == LauncherMode::Clipboard) queryLauncher();
            } else log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
            startClipboardCapture();
        });
    if (!loaded) return false;
    launcher_.load = std::move(*loaded);
    return true;
}

void Shell::startClipboardCapture() {
    const auto& selection = display_->clipboard().selection();
    auto subscribed = selection.subscribe([this](const auto& revision) { clipboardOffer(revision.value.get()); });
    if (!subscribed) {
        log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
        return;
    }
    launcher_.selection = std::move(*subscribed);
    clipboardOffer(selection.snapshot().value.get());
}

void Shell::clipboardOffer(const platform::ClipboardSelection* selection) {
    launcher_.hintRead.cancel();
    launcher_.payloadRead.cancel();
    if (!selection) return;
    const auto plan = launcher_.history.plan(*selection);
    if (!plan) return;
    if (!plan->checkHint) {
        readClipboardPayload(*plan, {});
        return;
    }
    auto read = display_->clipboard().read(plan->generation, std::string(clipboard::passwordManagerHint),
        clipboard::maxHintBytes, core::deadlineAfter(seconds(2)),
        [this, plan = *plan](Result<std::string> hint) {
            if (hint && plan.mayRead(*hint)) readClipboardPayload(plan, std::move(*hint));
        });
    if (read) launcher_.hintRead = std::move(*read);
}

void Shell::readClipboardPayload(clipboard::CapturePlan plan, std::optional<std::string> hint) {
    auto& port = display_->clipboard();
    auto read = port.read(plan.generation, std::string(plan.mime), plan.maxBytes, core::deadlineAfter(seconds(2)),
        [this, plan, hint = std::move(hint)](Result<std::string> payload) {
            const auto selection = display_->clipboard().selection().snapshot().value;
            if (!payload || !selection) return;
            const auto recorded = launcher_.history.record(*selection, plan.generation,
                hint ? std::optional<std::string_view>(*hint) : std::nullopt, std::move(*payload));
            if (!recorded) {
                log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
                return;
            }
            // record() may also reorder a duplicate.
            if (launcher_.mode == LauncherMode::Clipboard) queryLauncher();
            if (launcher_.storageReady) {
                launcher_.saveDirty = true;
                saveClipboardHistory();
            }
        });
    if (read) launcher_.payloadRead = std::move(*read);
}

void Shell::saveClipboardHistory() {
    if (!launcher_.saveDirty || launcher_.saving || !launcher_.storageReady) return;
    // The snapshot copy is reserved before it is made. The worker writes the document into one
    // exactly sized string (hex doubles the payload) and streams the revision check of the
    // previous file. The job frees the snapshot and its reservation before it returns, so the
    // completion's next save never overlaps the previous one.
    const auto bytes = launcher_.history.bytes();
    auto reservation = decodeLedger_->reserve(bytes + 64 * 1024);
    if (!reservation) {
        log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
        return;
    }
    const auto peak = 2 * bytes + 128 * 1024;
    auto save = workers_->submit<void>({{0, 9}, ++launcher_.saveGeneration}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Background, peak,
        [storage = launcher_.storage, snapshot = std::optional(launcher_.history),
            copy = std::move(*reservation)](os::CancellationToken token) mutable {
            Result<void> saved = token.stopRequested() ?
                Result<void>(fail(ErrorCode::LAUNCHUI_003, "Clipboard save cancelled")) : storage->saveSnapshot(*snapshot);
            snapshot.reset();
            copy.reset();
            return saved;
        }, [this](Result<void> result) {
            launcher_.saving = false;
            if (!result) {
                launcher_.storageReady = false;
                log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
                return;
            }
            if (!launcher_.saveDirty) return;
            // The finished job and its admission are released after this completion returns:
            // start the next save on a later loop iteration so the two never overlap.
            auto next = loop_.at(core::monoNow(), [this] { saveClipboardHistory(); });
            if (next) launcher_.saveNext = std::move(*next);
            else log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
        });
    if (save) {
        launcher_.save = std::move(*save);
        launcher_.saving = true;
        launcher_.saveDirty = false;
    } else log(ModuleId::Desktop, ErrorCode::CLIPBOARD_001);
}
