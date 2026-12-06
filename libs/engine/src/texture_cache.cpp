#include <jgt/engine/texture_cache.hpp>

#include "image_file.hpp"

#include <algorithm>
#include <cmath>
#include <list>
#include <string>

namespace jgt::engine {
namespace {

using detail::ImageIdentity;
constexpr std::size_t mib = 1024 * 1024;
constexpr std::size_t entryLimit = 256;
constexpr Error capacity{ErrorCode::RES_002, "Texture cache capacity reached"};
std::atomic_uint64_t nextOwner{std::uint64_t{1} << 63};

struct Key {
    std::filesystem::path path;
    PhysicalSize size;
    bool operator==(const Key&) const = default;
};

Result<PhysicalSize> targetSize(LogicalSize size, Scale scale) {
    const auto width = std::ceil(static_cast<double>(size.width) * scale.x);
    const auto height = std::ceil(static_cast<double>(size.height) * scale.y);
    if (!(size.width > 0 && size.height > 0 && scale.x > 0 && scale.y > 0) ||
        !(width > 0 && height > 0 && width <= ImageDecoder::sideLimit &&
          height <= ImageDecoder::sideLimit)) {
        return fail(ErrorCode::IMG_002, "Invalid logical texture size or scale");
    }
    return PhysicalSize{static_cast<int>(width), static_cast<int>(height)};
}

bool isSvg(const std::filesystem::path& path) {
    auto ext = path.extension().string();
    for (auto& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return ext == ".svg";
}

struct Candidate {
    ImageIdentity identity;
    TextureId texture;
};

struct Load {
    ImageIdentity identity;
    std::optional<ReservedImage> pixels;
    TextureId hit{};
};

Result<Load> loadImage(const Key& key, const std::optional<Candidate>& candidate,
                       const os::MemoryLedger& ledger, const SvgRasterizer* svg,
                       const os::CancellationToken& stop) {
    const auto vector = isSvg(key.path);
    auto file = detail::ImageFile::open(key.path, vector ? SvgRasterizer::encodedLimit : ImageDecoder::encodedLimit);
    if (!file) {
        return std::unexpected(file.error());
    }
    if (candidate && candidate->identity == file->identity) {
        return Load{file->identity, {}, candidate->texture};
    }
    if (vector && !svg) {
        return fail(ErrorCode::IMG_001, "No SVG rasterizer is available");
    }
    if (vector && (key.size.width > SvgRasterizer::sideLimit || key.size.height > SvgRasterizer::sideLimit)) {
        return fail(ErrorCode::IMG_002, "SVG icon target exceeds size limit");
    }
    const auto bytes = ImageDecoder::pixelBytes(key.size);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto output = ledger.reserve(*bytes);
    if (!output) {
        return std::unexpected(output.error());
    }
    if (!vector) {
        auto decoded = file->decodeRaster(key.size, ledger, std::move(*output), stop);
        if (!decoded) {
            return std::unexpected(decoded.error());
        }
        return Load{file->identity, std::move(*decoded)};
    }

    auto scratch = ledger.reserve(8 * mib + 5 * file->identity.bytes + 3 * *bytes);
    if (!scratch) {
        return std::unexpected(scratch.error());
    }
    auto input = file->read(stop);
    if (!input) {
        return std::unexpected(input.error());
    }
    auto decoded = svg->rasterize({reinterpret_cast<const char*>(input->data()), input->size()}, key.size, &stop);
    if (!decoded) {
        return std::unexpected(decoded.error());
    }
    return Load{file->identity, ReservedImage{std::move(*output), std::move(*decoded)}};
}

} // namespace

struct TextureCache::Impl : std::enable_shared_from_this<TextureCache::Impl> {
    struct Resident {
        Key key;
        ImageIdentity identity;
        TextureId texture;
        std::size_t bytes;
        std::uint64_t serial;
        bool pinned = false;
    };

    struct Waiter {
        os::Completion<TextureId> complete;
    };

    struct Pending {
        std::uint64_t serial;
        Key key;
        os::JobPriority priority;
        std::vector<std::shared_ptr<Waiter>> waiters;
        os::RequestHandle job;
        std::optional<Load> loaded;
        TextureId partial{};
        std::size_t sent = 0;
    };

    Impl(RenderBackend& renderer, os::WorkerPool& pool, os::MemoryLedger memory, std::size_t maximum,
         std::function<void()> callback, std::unique_ptr<SvgRasterizer> rasterizer)
        : backend(renderer), workers(pool), ledger(std::move(memory)), budget(maximum),
          wake(std::move(callback)), svg(std::move(rasterizer)) {}

    RenderBackend& backend;
    os::WorkerPool& workers;
    os::MemoryLedger ledger;
    std::size_t budget;
    std::function<void()> wake;
    std::shared_ptr<const SvgRasterizer> svg; // Worker jobs can outlive cache teardown.
    const std::uint64_t owner = nextOwner.fetch_add(1, std::memory_order_relaxed);
    std::uint64_t nextSerial = 1;
    std::uint64_t generation = 1;
    std::size_t used = 0;
    std::list<Resident> residents; // Least to most recently used.
    std::list<Pending> pending;

    auto findPending(std::uint64_t serial) {
        return std::ranges::find(pending, serial, &Pending::serial);
    }

    auto findResident(TextureId id) {
        return std::ranges::find(residents, id, &Resident::texture);
    }

    void destroyPartial(Pending& request) {
        if (request.partial.value) {
            (void)backend.destroyTexture(request.partial);
            used -= request.loaded->pixels->image.pixels.size();
            request.partial = {};
        }
    }

    void unsubscribe(std::uint64_t serial, const std::shared_ptr<Waiter>& waiter) {
        auto entry = findPending(serial);
        if (entry == pending.end()) {
            return;
        }
        std::erase(entry->waiters, waiter);
        if (entry->waiters.empty()) {
            destroyPartial(*entry);
            pending.erase(entry);
        }
    }

    void finish(std::list<Pending>::iterator entry, Result<TextureId> result) {
        if (!result) {
            destroyPartial(*entry);
        }
        auto waiters = std::move(entry->waiters);
        pending.erase(entry);
        const auto completedGeneration = generation;
        for (auto& waiter : waiters) {
            if (waiter->complete && generation == completedGeneration) {
                auto complete = std::move(waiter->complete);
                complete(result);
            }
        }
        if (wake && generation == completedGeneration) {
            wake();
        }
    }

    Result<void> start(Pending& entry, std::optional<Candidate> candidate) try {
        auto job = workers.submit<Load>({{owner, entry.serial}, generation},
            core::deadlineAfter(std::chrono::seconds(3)), entry.priority, 0,
            [key = entry.key, candidate, memory = ledger, rasterizer = svg](os::CancellationToken stop) {
                return loadImage(key, candidate, memory, rasterizer.get(), stop);
            }, [weak = weak_from_this(), serial = entry.serial, started = generation](Result<Load> result) {
                if (auto self = weak.lock(); self && self->generation == started) {
                    self->decoded(serial, std::move(result));
                }
            }, isSvg(entry.key.path) ? os::JobLane::Uncancellable : os::JobLane::Shared);
        if (!job) {
            return std::unexpected(job.error());
        }
        entry.job = std::move(*job);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected(capacity);
    }

    void decoded(std::uint64_t serial, Result<Load> result) {
        auto entry = findPending(serial);
        if (entry == pending.end()) {
            return;
        }
        if (!result) {
            finish(entry, std::unexpected(result.error()));
            return;
        }
        if (result->hit.value) {
            auto hit = findResident(result->hit);
            if (hit != residents.end()) {
                residents.splice(residents.end(), residents, hit);
                finish(entry, result->hit);
            } else if (auto restarted = start(*entry, {}); !restarted) {
                finish(entry, std::unexpected(restarted.error()));
            }
            return;
        }
        entry->loaded = std::move(*result);
        if (wake) {
            wake();
        }
    }

    bool makeRoom(std::size_t incoming, bool addingEntry) {
        if (incoming > budget) {
            return false;
        }
        while (used > budget - incoming || (addingEntry && residents.size() >= entryLimit)) {
            const auto victim = std::ranges::find_if(residents, [](const auto& item) { return !item.pinned; });
            if (victim == residents.end()) {
                return false;
            }
            if (!backend.destroyTexture(victim->texture)) {
                return false;
            }
            used -= victim->bytes;
            residents.erase(victim);
        }
        return true;
    }

    Result<void> allocate(Pending& entry) {
        const auto& image = entry.loaded->pixels->image;
        if (!makeRoom(image.pixels.size(), true)) {
            return std::unexpected(capacity);
        }
        auto texture = backend.createTexture(TextureFormat::RGBA8, image.size);
        if (!texture) {
            return std::unexpected(texture.error());
        }
        entry.partial = *texture;
        used += image.pixels.size();
        return {};
    }

    Result<void> upload(Pending& entry, std::size_t allowance, std::size_t& attempted) {
        const auto& image = entry.loaded->pixels->image;
        const auto width = static_cast<std::size_t>(image.size.width);
        const auto stride = width * 4;
        const auto x = (entry.sent % stride) / 4;
        const auto y = entry.sent / stride;
        const auto available = std::min(allowance, image.pixels.size() - entry.sent);
        const auto rows = x == 0 ? available / stride : 0;
        const auto columns = rows ? width : std::min(width - x, available / 4);
        const auto count = columns * 4 * std::max(rows, std::size_t{1});
        const PhysicalRect region{static_cast<int>(x), static_cast<int>(y),
                                  static_cast<int>(columns), static_cast<int>(std::max(rows, std::size_t{1}))};
        attempted += count;
        auto emitted = backend.updateTexture(entry.partial, region,
            std::span(image.pixels).subspan(entry.sent, count), columns * 4);
        if (!emitted) {
            return std::unexpected(emitted.error());
        }
        entry.sent += count;
        return {};
    }

    void install(std::list<Pending>::iterator entry) {
        try {
            residents.push_back({entry->key, entry->loaded->identity, entry->partial, entry->sent, entry->serial});
        } catch (const std::bad_alloc&) {
            finish(entry, std::unexpected(capacity));
            return;
        }
        finish(entry, entry->partial);
    }

    void clear(bool deviceLost) noexcept {
        ++generation;
        if (!deviceLost) {
            for (auto& entry : pending) {
                destroyPartial(entry);
            }
            for (const auto& resident : residents) {
                (void)backend.destroyTexture(resident.texture);
            }
        }
        pending.clear();
        residents.clear();
        used = 0;
    }
};

std::size_t TextureCache::profileBudget(os::WorkerProfile profile) noexcept {
    switch (profile) {
    case os::WorkerProfile::Lite: return 16 * mib;
    case os::WorkerProfile::Balanced: return 32 * mib;
    case os::WorkerProfile::Ultra: return 64 * mib;
    }
    return 0;
}

TextureCache::TextureCache(RenderBackend& backend, os::WorkerPool& workers, os::MemoryLedger ledger,
                           std::size_t budget, std::function<void()> wake, std::unique_ptr<SvgRasterizer> svg) {
    if (!svg) {
        if (auto byDefault = SvgRasterizer::createDefault(); byDefault) {
            svg = std::move(*byDefault);
        }
    }
    impl_ = std::make_shared<Impl>(backend, workers, std::move(ledger), budget, std::move(wake), std::move(svg));
}

TextureCache::~TextureCache() {
    impl_->clear(false);
}

Result<os::RequestHandle> TextureCache::request(const ImageRequest& request, os::Completion<TextureId> complete) try {
    if (!complete || request.source.empty() || request.source.native().size() > 4096 ||
        request.source.native().find('\0') != std::string::npos) {
        return fail(ErrorCode::IMG_001, "Invalid texture source or callback");
    }
    const auto size = targetSize(request.target, request.scale);
    if (!size) {
        return std::unexpected(size.error());
    }
    const auto bytes = ImageDecoder::pixelBytes(*size);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto& p = *impl_;
    if (*bytes > p.budget) {
        return std::unexpected(capacity);
    }
    // Preserve path traversal semantics in the presence of symlinks.
    Key key{request.source, *size};
    auto entry = std::ranges::find(p.pending, key, &Impl::Pending::key);
    const bool fresh = entry == p.pending.end();
    if (fresh ? p.pending.size() >= entryLimit : entry->waiters.size() >= entryLimit) {
        return std::unexpected(capacity);
    }

    const auto serial = fresh ? p.nextSerial++ : entry->serial;
    auto waiter = std::make_shared<Impl::Waiter>(Impl::Waiter{std::move(complete)});
    os::RequestHandle requestHandle([weak = std::weak_ptr(impl_), slot = std::weak_ptr(waiter), serial]() noexcept {
        if (auto registered = slot.lock()) {
            registered->complete = {};
            if (auto self = weak.lock()) {
                self->unsubscribe(serial, registered);
            }
        }
    });
    if (!fresh) {
        entry->waiters.push_back(std::move(waiter));
        return requestHandle;
    }

    std::optional<Candidate> candidate;
    std::uint64_t newest = 0;
    for (const auto& resident : p.residents) {
        if (resident.key == key && resident.serial > newest) {
            candidate = Candidate{resident.identity, resident.texture};
            newest = resident.serial;
        }
    }
    p.pending.push_back({serial, std::move(key), request.priority, {std::move(waiter)}, {}, {}});
    entry = std::prev(p.pending.end());
    if (auto queued = p.start(*entry, candidate); !queued) {
        p.pending.erase(entry);
        return std::unexpected(queued.error());
    }
    return requestHandle;
} catch (const std::bad_alloc&) {
    return std::unexpected(capacity);
}

std::size_t TextureCache::uploadFrame(std::size_t byteCap) {
    auto owner = impl_; // Completion callbacks may release their cache owner.
    auto& p = *owner;
    const auto started = p.generation;
    std::size_t attempted = 0;
    std::size_t steps = 0;
    while (byteCap - attempted >= 4 && p.generation == started && steps++ < 32) {
        auto entry = std::ranges::find_if(p.pending, [](const auto& item) { return item.loaded.has_value(); });
        if (entry == p.pending.end()) {
            break;
        }
        if (!entry->partial.value) {
            if (auto allocated = p.allocate(*entry); !allocated) {
                p.finish(entry, std::unexpected(allocated.error()));
                continue;
            }
        }
        if (auto uploaded = p.upload(*entry, byteCap - attempted, attempted); !uploaded) {
            p.finish(entry, std::unexpected(uploaded.error()));
        } else if (entry->sent == entry->loaded->pixels->image.pixels.size()) {
            p.install(entry);
        }
    }
    return attempted;
}

bool TextureCache::hasPendingUploads() const noexcept {
    return std::ranges::any_of(impl_->pending, [](const auto& item) { return item.loaded.has_value(); });
}

bool TextureCache::pinForFrame(TextureId texture) noexcept {
    auto& p = *impl_;
    auto resident = p.findResident(texture);
    if (resident == p.residents.end()) {
        return false;
    }
    resident->pinned = true;
    p.residents.splice(p.residents.end(), p.residents, resident);
    return true;
}

void TextureCache::endFrame() noexcept {
    for (auto& resident : impl_->residents) {
        resident.pinned = false;
    }
    impl_->makeRoom(0, false);
}

void TextureCache::setBudget(std::size_t bytes) {
    auto& p = *impl_;
    p.budget = bytes;
    for (auto& entry : p.pending) {
        if (p.used <= bytes) {
            break;
        }
        // Keep the decoded result and restart its upload if the budget recovers.
        p.destroyPartial(entry);
        entry.sent = 0;
    }
    p.makeRoom(0, false);
}

std::size_t TextureCache::bytes() const noexcept {
    return impl_->used;
}

std::size_t TextureCache::entries() const noexcept { return impl_->residents.size(); }

void TextureCache::invalidate() noexcept {
    impl_->clear(true);
}

std::uint64_t TextureCache::generation() const noexcept {
    return impl_->generation;
}

} // namespace jgt::engine
