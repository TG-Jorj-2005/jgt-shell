#pragma once

#include <jgt/launcher/applications.hpp>

namespace jgt::shell {

class AppLauncher final : public launcher::ApplicationLauncher {
public:
    explicit AppLauncher(std::vector<std::string> terminal);
    Result<void> launch(launcher::ApplicationLaunch request, core::MonoTime deadline) noexcept override;
    static launcher::ApplicationScanOptions scanOptions();

private:
    std::vector<std::string> terminal_;
};

} // namespace jgt::shell
