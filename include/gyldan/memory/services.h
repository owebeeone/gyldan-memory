#pragma once

#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <gyldan/base/uuid_source.h>
#include <gyldan/core/errors.h>
#include <gyldan/engine/storage.h>
#include <gyldan/generations/generations.h>
#include <gyldan/memory/platform.h>
#include <gyldan/memory/service_types.h>

namespace gyldan::memory {
struct Options {
    std::optional<base::ByteCount> segment_size;
};

class InvalidSegmentSize : public core::ValueError {
    base::ByteCount requested_;
    std::string description_;

  public:
    explicit InvalidSegmentSize(base::ByteCount requested)
        : core::ValueError(core::ValueFault::invalid_segment_size), requested_(requested),
          description_(
              "segment size must be a nonzero multiple of " +
              std::to_string(base::NumberAccess::raw(generations::SegmentSize::unit())) +
              " bytes and no larger than " +
              std::to_string(base::NumberAccess::raw(generations::SegmentSize::largest().bytes())) +
              " bytes") {}

    const char *what() const noexcept override {
        return description_.c_str();
    }

    base::ByteCount requested() const noexcept {
        return requested_;
    }

    static base::ByteCount allowed_unit() noexcept {
        return generations::SegmentSize::unit();
    }

    static generations::SegmentSize largest_allowed() noexcept {
        return generations::SegmentSize::largest();
    }

    static generations::SegmentSize default_capacity() noexcept {
        return generations::SegmentSize::standard();
    }
};

inline generations::SegmentSize segment_capacity(const Options &options) {
    if (!options.segment_size) {
        return generations::SegmentSize::standard();
    }
    if (!generations::SegmentSize::allows(*options.segment_size)) {
        throw InvalidSegmentSize(*options.segment_size);
    }
    return generations::SegmentSize::of(*options.segment_size);
}

template <class Source>
concept UuidSource = base::UuidSource<Source>;
using CountingUuidSource = base::CountingUuidSource;

template <class Source>
concept EntropySource = requires(Source &source, base::Uuid::Bytes &bytes) {
    { source.fill(bytes) } -> std::same_as<void>;
};

template <EntropySource Entropy = SystemEntropy> class BasicUuidSource {
    Entropy entropy_;
    static constexpr auto version_byte = 6;
    static constexpr auto variant_byte = 8;
    static constexpr std::uint8_t version_payload_mask = 0x0f;
    static constexpr std::uint8_t version_four = 0x40;
    static constexpr std::uint8_t variant_payload_mask = 0x3f;
    static constexpr std::uint8_t standard_variant = 0x80;

  public:
    BasicUuidSource()
        requires std::default_initializable<Entropy>
    = default;

    explicit BasicUuidSource(Entropy entropy) : entropy_(std::move(entropy)) {}

    base::Uuid next() {
        base::Uuid::Bytes bytes{};
        entropy_.fill(bytes);
        bytes[version_byte] =
            static_cast<std::uint8_t>((bytes[version_byte] & version_payload_mask) | version_four);
        bytes[variant_byte] = static_cast<std::uint8_t>(
            (bytes[variant_byte] & variant_payload_mask) | standard_variant);
        return base::Uuid::from_bytes(bytes);
    }
};

using SystemUuidSource = BasicUuidSource<SystemEntropy>;

template <class Probe>
concept ProcessProbe = requires(const Probe &probe) {
    { probe.current() } -> std::same_as<ProcessToken>;
};

template <ProcessProbe Probe = SystemProcessProbe> class CapturedProcess {
    Probe probe_;
    ProcessToken captured_;

  public:
    explicit CapturedProcess(Probe probe = {})
        : probe_(std::move(probe)), captured_(probe_.current()) {}

    ProcessToken captured() const noexcept {
        return captured_;
    }

    bool matches() const {
        return probe_.current() == captured_;
    }

    void check() const {
        if (!matches()) {
            throw core::StateError(core::StateFault::forked_session);
        }
    }
};

struct HeapUnitTraits {
    using Provider = generations::GenerationStore<generations::HeapSegments>;
    using Storage = engine::UnitStorage<Provider>;
    using Capacity = generations::SegmentSize;

    static std::shared_ptr<Provider> provider(Capacity capacity) {
        return std::make_shared<Provider>(capacity);
    }
};

template <class Traits = HeapUnitTraits> class BasicHeapUnitFactory {
    typename Traits::Capacity capacity_;

  public:
    using Storage = typename Traits::Storage;
    using Provider = typename Traits::Provider;
    using Capacity = typename Traits::Capacity;

    explicit BasicHeapUnitFactory(Capacity capacity = Capacity::standard()) : capacity_(capacity) {}

    explicit BasicHeapUnitFactory(const Options &options) : capacity_(segment_capacity(options)) {}

    Capacity capacity() const noexcept {
        return capacity_;
    }

    Storage make(const base::Uuid &) const {
        return Storage(Traits::provider(capacity_));
    }
};

using HeapUnitFactory = BasicHeapUnitFactory<>;

static_assert(UuidSource<SystemUuidSource>);
static_assert(ProcessProbe<SystemProcessProbe>);
} // namespace gyldan::memory
