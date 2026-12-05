#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <sys/wait.h>

#include <jgt/clipboard/history.hpp>
#include <jgt/diagnostics/logger.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/process.hpp>
#include <jgt/os/xdg.hpp>
#include <jgt/wayland/wayland.hpp>

namespace {

using namespace jgt;
using namespace std::chrono_literals;
constexpr auto text = "text/plain";
constexpr auto copied = "clipboard-fixture";
constexpr auto reply = "selection-from-jgt";

bool privateRuntime(const char* runtime, const char* socket) {
    const auto* isolated = std::getenv("JGT_HEADLESS_SWAY_RUNTIME");
    return isolated && runtime && std::string_view(isolated) == runtime && socket &&
        std::string_view(socket).starts_with("wayland-") && !std::string_view(socket).contains('/') &&
        !std::getenv("WAYLAND_SOCKET");
}

} // namespace

int main(int argc, char** argv) {
    const auto* runtime = std::getenv("XDG_RUNTIME_DIR");
    const auto* socket = std::getenv("WAYLAND_DISPLAY");
    if (argc != 3 || !privateRuntime(runtime, socket)) {
        std::cerr << "The clipboard test requires the private headless-sway runtime and clipboard tools\n";
        return 1;
    }

    auto paths = os::XdgPaths::fromEnvironment();
    auto loop = os::EventLoop::create();
    if (!paths || !loop) {
        return 1;
    }
    diagnostics::Logger logger;
    auto display = wayland::Display::connect(**loop, logger, *paths);
    if (!display) {
        return 1;
    }
    auto& port = (*display)->clipboard();
    clipboard::ClipboardHistory history({.enabled = true});
    const std::vector<std::string> environment{std::string("XDG_RUNTIME_DIR=") + runtime,
                                               std::string("WAYLAND_DISPLAY=") + socket};
    std::unique_ptr<os::Process> source, secret, sink;
    core::Subscription activeRead;
    std::vector<core::Subscription> verificationReads;
    enum class Step { Starting, NormalOffer, VerifyingReads, SecretOffer, OurOffer, Paste };
    auto step = Step::Starting;
    int status = 1;
    auto stop = [&](const char* reason, int code = 1) {
        if (reason) {
            std::cerr << reason << '\n';
        }
        status = code;
        (*loop)->stop();
    };
    auto copy = [&](std::vector<std::string> args, std::unique_ptr<os::Process>& process) {
        auto started = os::Process::spawn(**loop, {std::move(args), environment}, {},
            [&](const Result<int>& result) {
                if (!result || !WIFEXITED(*result) || WEXITSTATUS(*result) != 0) {
                    stop("The fixture clipboard source failed");
                }
            });
        if (!started) {
            stop("Could not start the fixture clipboard source");
            return;
        }
        process = std::move(*started);
    };
    unsigned verifiedReads = 0;
    auto verifyRead = [&] {
        if (++verifiedReads == 3) {
            step = Step::SecretOffer;
            copy({argv[1], "--foreground", "--sensitive", "--type", text, "secret-fixture"}, secret);
        }
    };

    auto start = (*display)->capabilities().subscribe([&](const auto& caps) {
        if (!caps.value || step != Step::Starting) {
            return;
        }
        if (port.selection().snapshot().availability != core::Availability::Available) {
            stop("SKIP: private Sway does not expose ext_data_control_manager_v1 for a seat", 77);
            return;
        }
        step = Step::NormalOffer;
        copy({argv[1], "--foreground", "--type", text, copied}, source);
    });

    std::string pasted;
    auto changes = port.selection().subscribe([&](const auto& selection) {
        if (!selection.value) {
            return;
        }
        const auto plan = history.plan(*selection.value);
        if (!plan) {
            return;
        }
        if (step == Step::NormalOffer && !plan->checkHint) {
            step = Step::VerifyingReads;
            auto reading = port.read(plan->generation, std::string(plan->mime), plan->maxBytes,
                core::deadlineAfter(2s), [&, selected = selection.value](Result<std::string> bytes) {
                    if (!bytes || *bytes != copied ||
                        history.record(*selected, selected->generation, std::nullopt, std::move(*bytes)) != true) {
                        stop("Could not capture the fixture text");
                        return;
                    }
                    verifyRead();
                });
            auto small = port.read(plan->generation, std::string(plan->mime), 3, core::deadlineAfter(2s),
                [&](Result<std::string> bytes) {
                    if (bytes || bytes.error().message != "Clipboard data exceeds the read limit") {
                        stop("A bounded clipboard read accepted oversized data");
                        return;
                    }
                    verifyRead();
                });
            auto late = port.read(plan->generation, std::string(plan->mime), plan->maxBytes,
                core::deadlineAfter(30ms), [&](Result<std::string> bytes) {
                    if (bytes || bytes.error().message != "Clipboard read timed out") {
                        stop("The clipboard read accepted data after its deadline");
                        return;
                    }
                    verifyRead();
                });
            if (!reading || !small || !late) {
                stop("Could not start clipboard read verification");
                return;
            }
            verificationReads.push_back(std::move(*reading));
            verificationReads.push_back(std::move(*small));
            verificationReads.push_back(std::move(*late));
            // Let the private source make the pipe readable before dispatch resumes.
            std::this_thread::sleep_for(50ms);
        } else if (step == Step::SecretOffer && plan->checkHint) {
            auto reading = port.read(plan->generation, std::string(clipboard::passwordManagerHint),
                clipboard::maxHintBytes, core::deadlineAfter(2s), [&, capture = *plan](Result<std::string> hint) {
                    if (!hint || *hint != "secret" || capture.mayRead(*hint) || history.entries().size() != 1) {
                        stop("The secret hint did not block capture");
                        return;
                    }
                    step = Step::OurOffer;
                    if (!port.setSelection({{text, reply}})) {
                        stop("Could not publish the explicit clipboard copy");
                    }
                });
            if (!reading) {
                stop("Could not start the password-manager hint probe");
                return;
            }
            activeRead = std::move(*reading);
        } else if (step == Step::OurOffer && !plan->checkHint) {
            step = Step::Paste;
            auto started = os::Process::spawn(**loop, {{argv[2], "--type", text, "--no-newline"}, environment},
                [&](std::span<const std::byte> bytes) {
                    if (bytes.size() > 256 - pasted.size()) {
                        stop("The clipboard response exceeded the fixture size");
                        return;
                    }
                    pasted.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                },
                [&](Result<int> result) {
                    if (!result || !WIFEXITED(*result) || WEXITSTATUS(*result) != 0 || pasted != reply) {
                        stop("Could not paste the explicit clipboard copy");
                        return;
                    }
                    stop(nullptr, 0);
                });
            if (!started) {
                stop("Could not start the fixture clipboard target");
                return;
            }
            sink = std::move(*started);
        }
    });
    auto timeout = (*loop)->after(8s, [&] { stop("The clipboard fixture timed out"); });
    if (!start || !changes || !timeout || !(*display)->run()) {
        return 1;
    }
    return status;
}
