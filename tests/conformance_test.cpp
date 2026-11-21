#include <optional>
#include <gyldan/core/conformance/graph_suite.h>
#include <gyldan/core/conformance/suite.h>
#include <gyldan/memory/memory.h>

namespace {
struct HeapWorld {
    static constexpr std::string_view name = "Memory/heap";
    std::optional<gyldan::memory::Database> database;

    std::unique_ptr<gyldan::core::Storage> create() {
        database.emplace(gyldan::memory::Database::create());
        return database->open();
    }

    std::unique_ptr<gyldan::core::Storage> reopen() {
        return database->open();
    }
};
} // namespace

namespace gyldan::core::conformance {
using Worlds = ::testing::Types<::HeapWorld>;
INSTANTIATE_TYPED_TEST_SUITE_P(Memory, CoreConformance, Worlds);
INSTANTIATE_TYPED_TEST_SUITE_P(Memory, GraphConformance, Worlds);
} // namespace gyldan::core::conformance
