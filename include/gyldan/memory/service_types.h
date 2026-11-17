#pragma once

#include <cstdint>
#include <stdexcept>
#include <gyldan/base/number.h>

namespace gyldan::memory {
enum class MemoryFault { entropy_unavailable };

class MemoryError : public std::runtime_error {
    MemoryFault fault_;

  public:
    explicit MemoryError(MemoryFault fault)
        : std::runtime_error("Memory service unavailable"), fault_(fault) {}

    MemoryFault fault() const noexcept {
        return fault_;
    }
};

class ProcessToken : public base::TypedNumber<ProcessToken, std::uint64_t> {
    friend struct base::NumberAccess;

    explicit constexpr ProcessToken(std::uint64_t value) noexcept : TypedNumber(value) {}

    static constexpr ProcessToken from_representation(std::uint64_t value) noexcept {
        return ProcessToken(value);
    }
};

struct ProcessTokenCodec {
    static constexpr ProcessToken from_external(std::uint64_t value) noexcept {
        return base::NumberAccess::make<ProcessToken>(value);
    }

    static constexpr std::uint64_t to_external(ProcessToken value) noexcept {
        return base::NumberAccess::raw(value);
    }
};
} // namespace gyldan::memory
