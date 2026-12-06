#include "auth.hpp"
#include "password.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <string>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace jgt::lock {
namespace {

class Fd {
public:
    explicit Fd(int value = -1) : value_(value) {}
    ~Fd() { closeNow(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    [[nodiscard]] int get() const { return value_; }
    void reset(int value) {
        closeNow();
        value_ = value;
    }
    void closeNow() {
        if (value_ >= 0) {
            close(value_);
            value_ = -1;
        }
    }

private:
    int value_;
};

using Backend = AuthResult (*)(const char*, Password&);

std::optional<std::size_t> readUpTo(int fd, void* data, std::size_t capacity) {
    auto* bytes = static_cast<unsigned char*>(data);
    std::size_t received = 0;
    while (received < capacity) {
        const auto count = read(fd, bytes + received, capacity - received);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return std::nullopt;
        }
        if (count == 0) {
            break;
        }
        received += static_cast<std::size_t>(count);
    }
    return received;
}

bool writeAll(int fd, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::size_t sent = 0;
    while (sent < size) {
        const auto count = write(fd, bytes + sent, size - sent);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }
    return true;
}

constexpr int credentialFd = STDERR_FILENO + 1;
constexpr int resultFd = credentialFd + 1;

bool isolateDescriptors(int source, int reply) {
    // Move both endpoints out of the way before replacing any existing descriptors.
    const auto input = fcntl(source, F_DUPFD_CLOEXEC, resultFd + 1);
    const auto output = fcntl(reply, F_DUPFD_CLOEXEC, resultFd + 1);
    if (input < 0 || output < 0 || dup3(input, credentialFd, O_CLOEXEC) < 0 ||
        dup3(output, resultFd, O_CLOEXEC) < 0) {
        return false;
    }
    closefrom(resultFd + 1);
    for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
        close(fd);
    }
    // Keep PAM and any programs it invokes off the launcher's standard streams.
    if (open("/dev/null", O_RDWR) != STDIN_FILENO) {
        return false;
    }
    return dup2(STDIN_FILENO, STDOUT_FILENO) >= 0 && dup2(STDIN_FILENO, STDERR_FILENO) >= 0;
}

struct Conversation {
    Password& password;
    bool supplied = false;
    bool failed = false;
};

int converse(int count, const pam_message** messages, pam_response** replies, void* context) {
    auto& conversation = *static_cast<Conversation*>(context);
    if (count < 1 || count > PAM_MAX_NUM_MSG || conversation.failed) {
        conversation.failed = true;
        return PAM_CONV_ERR;
    }
    int prompt = -1;
    for (int i = 0; i < count; ++i) {
        switch (messages[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF:
            if (prompt >= 0 || conversation.supplied) {
                conversation.failed = true;
                return PAM_CONV_ERR;
            }
            prompt = i;
            break;
        case PAM_TEXT_INFO:
        case PAM_ERROR_MSG:
            break;
        default: // Includes interactive username and other unsupported prompts.
            conversation.failed = true;
            return PAM_CONV_ERR;
        }
    }
    auto* response = static_cast<pam_response*>(calloc(static_cast<std::size_t>(count), sizeof(pam_response)));
    if (!response) {
        conversation.failed = true;
        return PAM_BUF_ERR;
    }
    if (prompt >= 0) {
        // PAM owns the malloc-compatible reply and frees it through its conversation ABI.
        response[prompt].resp = strdup(conversation.password.data());
        conversation.password.clear();
        if (!response[prompt].resp) {
            free(response);
            conversation.failed = true;
            return PAM_BUF_ERR;
        }
        conversation.supplied = true;
    }
    *replies = response;
    return PAM_SUCCESS;
}

AuthResult authenticatePam(const char* service, Password& password) {
    if (!pamServiceExists(service)) {
        return AuthResult::error;
    }
    const auto* user = getpwuid(getuid());
    if (!user || !user->pw_name) {
        return AuthResult::error;
    }

    Conversation state{password};
    const pam_conv conversation{converse, &state};
    pam_handle_t* handle = nullptr;
    const auto started = pam_start(service, user->pw_name, &conversation, &handle);
    if (started != PAM_SUCCESS) {
        return AuthResult::error;
    }
    const auto status = pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
    password.clear();
    if (pam_end(handle, status) != PAM_SUCCESS) {
        return AuthResult::error;
    }
    if (status == PAM_SUCCESS && state.supplied && !state.failed) {
        return AuthResult::success;
    }
    if (state.failed || status == PAM_SUCCESS || status == PAM_AUTH_ERR ||
        status == PAM_MAXTRIES || status == PAM_USER_UNKNOWN || status == PAM_CONV_ERR ||
        status == PAM_CRED_INSUFFICIENT) {
        return AuthResult::denied;
    }
    return AuthResult::error;
}

#ifdef JGT_LOCK_TEST_AUTH
AuthResult authenticateFixture(const char* path, Password& password) {
    const Fd file(open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
    struct stat status {};
    Password expected;
    if (file.get() < 0 || fstat(file.get(), &status) < 0 || !S_ISREG(status.st_mode) ||
        status.st_size <= 0 || status.st_size >= static_cast<off_t>(Password::capacity) || !expected.available()) {
        return AuthResult::error;
    }
    const auto length = static_cast<std::size_t>(status.st_size);
    if (readUpTo(file.get(), expected.tail(), length) != length || !expected.commit(length)) {
        return AuthResult::error;
    }
    return expected.size() == password.size() && memcmp(expected.data(), password.data(), length) == 0
               ? AuthResult::success : AuthResult::denied;
}
#endif

class ForkAuthenticator final : public Authenticator {
public:
    ForkAuthenticator(Backend backend, const char* argument) : backend_(backend), argument_(argument) {}

    ~ForkAuthenticator() override {
        cancel();
        if (child_ > 0) {
            while (waitpid(child_, nullptr, 0) < 0 && errno == EINTR) {
            }
        }
    }

    bool start(Password& password) override {
        int fds[2];
        if (child_ > 0 || pipe2(fds, O_CLOEXEC | O_NONBLOCK) < 0) {
            password.clear();
            return false;
        }
        Fd source(fds[0]);
        Fd destination(fds[1]);
        if (pipe2(fds, O_CLOEXEC | O_NONBLOCK) < 0) {
            password.clear();
            return false;
        }
        result_.reset(fds[0]);
        Fd reply(fds[1]);
        // Only the writer needs to be nonblocking. The helper can wait for the full input.
        if (fcntl(source.get(), F_SETFL, 0) < 0) {
            password.clear();
            result_.closeNow();
            return false;
        }
        const auto parent = getpid();
        child_ = fork();
        if (child_ == 0) {
            runChild(source.get(), reply.get(), parent);
        }
        reply.closeNow();
        source.closeNow();
        if (child_ < 0) {
            result_.closeNow();
            password.clear();
            return false;
        }
        cancelled_ = false;
        // A fresh nonblocking pipe can accept the maximum credential in one atomic write.
        static_assert(Password::capacity <= PIPE_BUF);
        const auto length = password.size() + 1;
        const bool sent = writeAll(destination.get(), password.data(), length);
        password.clear();
        if (!sent) {
            cancel();
        }
        return true;
    }

    void cancel() override {
        if (child_ > 0) {
            cancelled_ = true;
            (void)kill(child_, SIGKILL);
        }
    }

    std::optional<AuthResult> reap() override {
        if (child_ <= 0) {
            return std::nullopt;
        }
        int status = 0;
        pid_t result;
        do {
            result = waitpid(child_, &status, WNOHANG);
        } while (result < 0 && errno == EINTR);
        if (result == 0) {
            return std::nullopt;
        }
        child_ = -1;
        unsigned char outcome = 0;
        const auto received = readUpTo(result_.get(), &outcome, sizeof(outcome));
        result_.closeNow();
        if (cancelled_ || result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != EXIT_SUCCESS ||
            received != sizeof(outcome)) {
            return AuthResult::error;
        }
        switch (outcome) {
        case static_cast<int>(AuthResult::success):
            return AuthResult::success;
        case static_cast<int>(AuthResult::denied):
            return AuthResult::denied;
        default:
            return AuthResult::error;
        }
    }

private:
    [[noreturn]] void runChild(int input, int output, pid_t parent) const {
        sigset_t signals;
        sigemptyset(&signals);
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != parent ||
            prctl(PR_SET_DUMPABLE, 0) < 0 || !isolateDescriptors(input, output) ||
            sigprocmask(SIG_SETMASK, &signals, nullptr) < 0 || clearenv() != 0) {
            _exit(EXIT_FAILURE);
        }
        const auto outcome = static_cast<unsigned char>(authenticate(Fd(credentialFd)));
        _exit(writeAll(resultFd, &outcome, sizeof(outcome)) ? EXIT_SUCCESS : EXIT_FAILURE);
    }

    AuthResult authenticate(Fd source) const {
        Password password;
        if (!password.available()) {
            return AuthResult::error;
        }
        const auto received = readUpTo(source.get(), password.tail(), Password::capacity);
        source.closeNow();
        if (!received || *received == 0 || password.data()[*received - 1] != '\0' ||
            memchr(password.data(), '\0', *received - 1) || !password.commit(*received - 1)) {
            return AuthResult::error;
        }
        return backend_(argument_.c_str(), password);
    }

    Backend backend_;
    const std::string argument_;
    Fd result_;
    pid_t child_ = -1;
    bool cancelled_ = false;
};

} // namespace

bool pamServiceExists(const char* name) {
    if (!validService(name)) {
        return false;
    }
    const Fd directory(open("/etc/pam.d", O_PATH | O_DIRECTORY | O_CLOEXEC));
    if (directory.get() < 0) {
        return false;
    }
    const Fd fd(openat(directory.get(), name, O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat status {};
    return fd.get() >= 0 && fstat(fd.get(), &status) == 0 && S_ISREG(status.st_mode);
}

std::unique_ptr<Authenticator> makeAuthenticator(const char* service) {
#ifdef JGT_LOCK_TEST_AUTH
    if (const auto* fixture = getenv("JGT_LOCK_TEST_PASSWORD_FILE")) {
        return std::make_unique<ForkAuthenticator>(authenticateFixture, fixture);
    }
#endif
    return std::make_unique<ForkAuthenticator>(authenticatePam, service);
}

} // namespace jgt::lock
