#pragma once

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

#include <catch2/catch_test_macros.hpp>

namespace jgt::test {

class TempDirectory {
public:
    TempDirectory() {
        auto pattern = (std::filesystem::temp_directory_path() / "jgt-unit-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()) != nullptr);
        path = std::move(pattern);
    }

    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    std::filesystem::path path;
};

class EnvironmentVariable {
public:
    explicit EnvironmentVariable(const char* name) : name_(name) {
        if (const auto* saved = std::getenv(name)) {
            original_ = saved;
        }
    }

    ~EnvironmentVariable() {
        if (original_) {
            ::setenv(name_, original_->c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }

    EnvironmentVariable(const EnvironmentVariable&) = delete;
    EnvironmentVariable& operator=(const EnvironmentVariable&) = delete;

    void set(const std::filesystem::path& value) const {
        REQUIRE(::setenv(name_, value.c_str(), 1) == 0);
    }

    void unset() const { REQUIRE(::unsetenv(name_) == 0); }

private:
    const char* name_;
    std::optional<std::string> original_;
};

} // namespace jgt::test
