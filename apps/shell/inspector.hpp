#pragma once

#include <string_view>

namespace jgt::shell {

enum class DescriptorType { Socket, Pipe, Memfd, Dmabuf, Other, Count };

constexpr DescriptorType descriptorType(std::string_view target) noexcept {
    if (target.starts_with("socket:[")) return DescriptorType::Socket;
    if (target.starts_with("pipe:[")) return DescriptorType::Pipe;
    if (target.starts_with("/memfd:") || target.starts_with("memfd:")) return DescriptorType::Memfd;
    if (target.starts_with("/dmabuf:") || target.starts_with("dmabuf:") ||
        target == "anon_inode:[dmabuf]") return DescriptorType::Dmabuf;
    return DescriptorType::Other;
}

} // namespace jgt::shell
