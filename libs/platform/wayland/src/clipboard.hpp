#pragma once

#include "internal.hpp"

#include <ext-data-control-client-protocol.h>
#include <jgt/os/unique_fd.hpp>
#include <jgt/platform/clipboard.hpp>

namespace jgt::wayland::detail {

template<> struct Delete<ext_data_control_manager_v1> {
    void operator()(ext_data_control_manager_v1* proxy) const noexcept {
        ext_data_control_manager_v1_destroy(proxy);
    }
};
template<> struct Delete<ext_data_control_device_v1> {
    void operator()(ext_data_control_device_v1* proxy) const noexcept {
        ext_data_control_device_v1_destroy(proxy);
    }
};
template<> struct Delete<ext_data_control_offer_v1> {
    void operator()(ext_data_control_offer_v1* proxy) const noexcept {
        ext_data_control_offer_v1_destroy(proxy);
    }
};
template<> struct Delete<ext_data_control_source_v1> {
    void operator()(ext_data_control_source_v1* proxy) const noexcept {
        ext_data_control_source_v1_destroy(proxy);
    }
};

struct Offer {
    explicit Offer(Connection& owner, ext_data_control_offer_v1* offer)
        : connection(owner), proxy(offer) {}
    void mime(const char* type);
    Connection& connection;
    Handle<ext_data_control_offer_v1> proxy;
    std::vector<std::string> types;
    bool complete = true;
};

class Clipboard final : public platform::ClipboardPort {
public:
    explicit Clipboard(Connection& owner);
    void bind(std::uint32_t name);
    bool remove(std::uint32_t name);
    void seatChanged();
    void disconnected();

    const core::Observable<platform::ClipboardSelection>& selection() const noexcept override;
    Result<core::Subscription> read(std::uint64_t generation, std::string mime, std::size_t maxBytes,
                                    core::MonoTime deadline, Completion completion) override;
    Result<void> setSelection(std::vector<platform::ClipboardData> contents) override;

    Connection& connection;

private:
    struct Read {
        os::UniqueFd fd;
        std::string bytes;
        std::size_t limit;
        Completion complete;
        core::MonoTime deadline;
        core::WatchHandle watch;
        core::TimerHandle timer;
    };
    struct Write {
        os::UniqueFd fd;
        const std::string* bytes;
        std::size_t offset = 0;
        core::MonoTime deadline;
        core::WatchHandle watch;
        core::TimerHandle timer;
    };

    void offered(ext_data_control_offer_v1* proxy);
    void selected(ext_data_control_offer_v1* proxy);
    void primary(ext_data_control_offer_v1* proxy);
    void finished();
    void send(const char* mime, int fd);
    void cancelled();
    void finishRead(std::uint64_t id, Result<std::string> result);
    void readable(std::uint64_t id);
    void writable(std::uint64_t id);
    void publish();
    void resetDevice();

    Handle<ext_data_control_manager_v1> manager_;
    Handle<ext_data_control_device_v1> device_;
    std::optional<std::uint32_t> managerName_;
    std::optional<std::uint32_t> seatName_;
    std::unique_ptr<Offer> pendingOffer_;
    std::unique_ptr<Offer> selectionOffer_;
    Handle<ext_data_control_source_v1> source_;
    std::vector<platform::ClipboardData> contents_;
    std::map<std::uint64_t, Read> reads_;
    std::map<std::uint64_t, Write> writes_;
    std::uint64_t generation_ = 0;
    std::uint64_t requestId_ = 0;
    core::Publisher<platform::ClipboardSelection> publication_;
    // Keep cancellation handles valid after the display has gone away.
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

} // namespace jgt::wayland::detail
