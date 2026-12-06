// Live theme switching and accessibility styling.

Result<void> Shell::watchTheme() {
    for (std::size_t group = 0; group < themeWatches_.size(); ++group) {
        auto watched = themes_.subscribe(static_cast<theme::TokenGroup>(group), [this, group](const auto&) {
            themeGroups_ |= 1U << group;
            schedule();
        });
        if (!watched) return std::unexpected(watched.error());
        themeWatches_[group] = std::move(*watched);
    }
    return {};
}

void Shell::applyTheme() {
    using enum theme::TokenGroup;
    const auto groups = std::exchange(themeGroups_, 0U);
    if (groups == 0) return;
    ++themeSwitches_;
    constexpr auto bit = [](theme::TokenGroup group) { return 1U << static_cast<unsigned>(group); };
    restyle((groups & ~(bit(Motion) | bit(Effects))) != 0);
}

void Shell::restyle(bool rebuild) {
    // Copies of the old Style in live nodes keep their own theme until they are rebuilt.
    style_ = desktop::Style(themes_.snapshot(), accessibility(liveAccessibility_));
    if (!rebuild) {
        // Motion and effects change no resolved widget style; refresh timelines and resolvers only.
        for (auto& output : outputs_) {
            for (auto* view : output.renderViews()) {
                if (view->scene) style_.apply(*view->scene, liveAccessibility_.reducedMotion);
            }
        }
        schedule();
        return;
    }
    // Widgets resolve colours and metrics when they are built, so rebuild the persistent views
    // and close transient panels; they reopen with the new style.
    closeControlCenter_ = true;
    for (auto& output : outputs_) {
        if (output.bar.scene) {
            if (auto rebuilt = buildBarScene(output); !rebuilt) {
                log(ModuleId::Theme, rebuilt.error().code);
                detach(output.bar);
            }
        }
        // The dock thickness depends on spacing and geometry tokens: let syncDock recreate it.
        if (output.dock.surface) detach(output.dock);
        output.closePopup = true;
        output.closeNotificationCenter = true;
        output.wallpaperGallery.close = true;
        // The launcher keeps its query and results; syncLauncher redraws it with the new style.
        if (output.launcher.surface) launcher_.dirty = true;
        if (output.studio.surface) studio_.dirty = true;
        if (output.settings.surface) settings_.dirty = true;
    }
    desktopChanged_ = true;
    schedule();
}
