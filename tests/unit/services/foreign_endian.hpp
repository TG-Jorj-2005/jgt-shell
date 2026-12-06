#pragma once

// Builds a D-Bus signal in the byte order opposite to the host and receives it through a
// private sd-bus server connection, so decoders read a message that sd-bus must byte-swap.

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::test {

class ForeignWriter {
public:
    std::vector<std::uint8_t> bytes;

    void align(std::size_t alignment) {
        while (bytes.size() % alignment != 0) bytes.push_back(0);
    }
    void byte(std::uint8_t value) { bytes.push_back(value); }
    template <class T>
    void put(T value) {
        align(sizeof(T));
        auto raw = std::bit_cast<std::array<std::uint8_t, sizeof(T)>>(value);
        std::ranges::reverse(raw); // the host order reversed is the foreign order
        bytes.insert(bytes.end(), raw.begin(), raw.end());
    }
    void string(std::string_view value) {
        put(static_cast<std::uint32_t>(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
        bytes.push_back(0);
    }
    void signature(std::string_view value) {
        byte(static_cast<std::uint8_t>(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
        bytes.push_back(0);
    }
    // Returns the length slot and the first element offset for endArray().
    std::pair<std::size_t, std::size_t> beginArray(std::size_t elementAlignment) {
        put(std::uint32_t{0});
        const auto slot = bytes.size() - 4;
        align(elementAlignment);
        return {slot, bytes.size()};
    }
    void endArray(std::pair<std::size_t, std::size_t> array) {
        auto raw = std::bit_cast<std::array<std::uint8_t, 4>>(static_cast<std::uint32_t>(bytes.size() - array.second));
        std::ranges::reverse(raw);
        std::ranges::copy(raw, bytes.begin() + static_cast<std::ptrdiff_t>(array.first));
    }
};

struct ForeignMessage {
    std::unique_ptr<sd_bus, decltype(&sd_bus_close_unref)> bus{nullptr, sd_bus_close_unref};
    std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)> message{nullptr, sd_bus_message_unref};
    os::UniqueFd peer;

    // body must start at an 8-byte boundary of the message, which ForeignWriter offsets assume.
    ForeignMessage(std::string_view signature, const std::vector<std::uint8_t>& body) {
        int pair[2];
        REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
        os::UniqueFd server(pair[0]);
        peer = os::UniqueFd(pair[1]);
        sd_bus* raw{};
        REQUIRE(sd_bus_new(&raw) >= 0);
        bus.reset(raw);
        sd_id128_t id{};
        REQUIRE(sd_id128_randomize(&id) >= 0);
        REQUIRE(sd_bus_set_fd(raw, server.get(), server.get()) >= 0);
        (void)server.release();
        REQUIRE(sd_bus_set_server(raw, 1, id) >= 0);
        REQUIRE(sd_bus_set_anonymous(raw, 1) >= 0);
        REQUIRE(sd_bus_negotiate_fds(raw, 0) >= 0);
        REQUIRE(sd_bus_start(raw) >= 0);

        ForeignWriter header;
        header.byte(std::endian::native == std::endian::little ? 'B' : 'l');
        header.byte(4); // signal
        header.byte(0);
        header.byte(1);
        header.put(static_cast<std::uint32_t>(body.size()));
        header.put(std::uint32_t{1});
        const auto fields = header.beginArray(8);
        const auto field = [&](std::uint8_t code, char type, std::string_view value) {
            header.align(8);
            header.byte(code);
            header.signature(std::string(1, type));
            if (type == 'g') header.signature(value);
            else header.string(value);
        };
        field(1, 'o', "/test");
        field(2, 's', "org.jgt.Test");
        field(3, 's', "Payload");
        field(8, 'g', signature);
        header.endArray(fields);
        header.align(8);

        std::string wire("\0AUTH ANONYMOUS\r\nBEGIN\r\n", 24);
        wire.append(header.bytes.begin(), header.bytes.end());
        wire.append(body.begin(), body.end());
        REQUIRE(::write(peer.get(), wire.data(), wire.size()) == static_cast<ssize_t>(wire.size()));

        for (int attempt = 0; attempt < 200 && !message; ++attempt) {
            sd_bus_message* received{};
            const int processed = sd_bus_process(raw, &received);
            REQUIRE(processed >= 0);
            if (received) message.reset(received);
            else if (processed == 0) REQUIRE(sd_bus_wait(raw, 10'000) >= 0);
        }
        REQUIRE(message);
        REQUIRE(sd_bus_message_is_signal(message.get(), "org.jgt.Test", "Payload") > 0);
    }
};

} // namespace jgt::test
