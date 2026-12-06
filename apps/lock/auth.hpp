#pragma once

#include <memory>
#include <optional>

namespace jgt::lock {

class Password;
enum class AuthResult { success, denied, error };

class Authenticator {
public:
    virtual ~Authenticator() = default;
    virtual bool start(Password& password) = 0;
    virtual void cancel() = 0;
    [[nodiscard]] virtual std::optional<AuthResult> reap() = 0;
};

bool pamServiceExists(const char* name);
std::unique_ptr<Authenticator> makeAuthenticator(const char* service, int displayFd, int signalFd);

} // namespace jgt::lock
