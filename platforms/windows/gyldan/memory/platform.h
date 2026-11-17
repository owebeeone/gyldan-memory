#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <gyldan/base/uuid.h>
#include <gyldan/memory/service_types.h>

namespace gyldan::memory {
struct SystemEntropy {
    void fill(base::Uuid::Bytes &bytes) const {
        const auto status = BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                                            BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (status < 0) {
            throw MemoryError(MemoryFault::entropy_unavailable);
        }
    }
};

struct SystemProcessProbe {
    ProcessToken current() const noexcept {
        return ProcessTokenCodec::from_external(static_cast<std::uint64_t>(GetCurrentProcessId()));
    }
};
} // namespace gyldan::memory
