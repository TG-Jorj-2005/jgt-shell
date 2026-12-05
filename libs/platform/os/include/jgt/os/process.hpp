#pragma once

#include <span>
#include <string>
#include <vector>
#include <sys/types.h>

#include <jgt/core/event_loop.hpp>

namespace jgt::os {

// The process, its callbacks, and its destruction belong to the loop thread.
class Process {
public:
    using Output = std::move_only_function<void(std::span<const std::byte>)>;
    // On success the value is a waitpid status. All available stdout precedes completion.
    using Exit = std::move_only_function<void(Result<int>)>;

    struct Options {
        std::vector<std::string> argv; // argv[0] must be an absolute executable path.
        std::vector<std::string> environment; // Explicit NAME=value allowlist.
    };

    static Result<std::unique_ptr<Process>> spawn(core::EventLoop& loop, Options options,
                                                  Output output, Exit exit);
    ~Process();

    pid_t pid() const noexcept;
    unsigned fdCount() const noexcept;

private:
    struct State;
    explicit Process(std::shared_ptr<State> state) : state_(std::move(state)) {}
    std::shared_ptr<State> state_;
};

} // namespace jgt::os
