#pragma once

#include <sys/random.h>
#include <unistd.h>
#include <gyldan/base/uuid.h>
#include <gyldan/memory/service_types.h>

namespace gyldan::memory {
struct SystemEntropy {
    void fill(base::Uuid::Bytes &bytes) const {
        if (::getentropy(bytes.data(), bytes.size()) != 0) {
            throw MemoryError(MemoryFault::entropy_unavailable);
        }
    }
};

struct SystemProcessProbe {
    ProcessToken current() const noexcept {
        return ProcessTokenCodec::from_external(static_cast<std::uint64_t>(::getpid()));
    }
};
} // namespace gyldan::memory
