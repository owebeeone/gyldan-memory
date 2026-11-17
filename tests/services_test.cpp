#include <array>
#include <cstddef>
#include <iostream>
#include <memory>
#include <span>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <gyldan/memory/services.h>

namespace memory = gyldan::memory;
namespace base = gyldan::base;

static void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct FixedEntropy {
    void fill(base::Uuid::Bytes &value) const {
        value.fill(255);
    }
};

struct RefusedEntropy {
    void fill(base::Uuid::Bytes &) const {
        throw memory::MemoryError(memory::MemoryFault::entropy_unavailable);
    }
};

struct FakeProcess {
    std::shared_ptr<memory::ProcessToken> token;

    memory::ProcessToken current() const {
        return *token;
    }
};

static void uuid_services() {
    memory::BasicUuidSource<FixedEntropy> source;
    const auto id = source.next();
    require(id.bytes()[6] == 0x4f && id.bytes()[8] == 0xbf,
            "UUID source did not set version/variant bits");
    require(id.bytes()[0] == 255 && id.bytes()[15] == 255, "UUID source lost entropy payload bits");
    bool refused = false;
    try {
        static_cast<void>(memory::BasicUuidSource<RefusedEntropy>{}.next());
    } catch (const memory::MemoryError &error) {
        refused = error.fault() == memory::MemoryFault::entropy_unavailable;
    }
    require(refused, "UUID entropy failure lost its named reason");
    memory::SystemUuidSource system;
    const auto first = system.next();
    const auto second = system.next();
    require(first != second && !first.is_nil(), "system entropy returned equal/nil test UUIDs");
    require((first.bytes()[6] & 0xf0) == 0x40 && (first.bytes()[8] & 0xc0) == 0x80,
            "system UUID has wrong version/variant");
    memory::CountingUuidSource counting;
    const auto counted_first = counting.next();
    const auto counted_second = counting.next();
    require(counted_first < counted_second, "counting source alias lost its deterministic order");
}

static void process_services() {
    memory::SystemProcessProbe system;
    require(system.current() == system.current(), "process token changed within one process");
    auto token =
        std::make_shared<memory::ProcessToken>(memory::ProcessTokenCodec::from_external(1));
    memory::CapturedProcess<FakeProcess> guard(FakeProcess{token});
    guard.check();
    *token = memory::ProcessTokenCodec::from_external(2);
    bool refused = false;
    try {
        guard.check();
    } catch (const gyldan::core::StateError &error) {
        refused = error.reason() == gyldan::core::StateFault::forked_session;
    }
    require(refused, "changed process identity did not refuse inherited use");
    *token = memory::ProcessTokenCodec::from_external(1);
    guard.check();
}

static void independent_heap_units() {
    require(memory::segment_capacity({}) == gyldan::generations::SegmentSize::standard(),
            "default capacity disagrees with Generations");
    bool refused = false;
    try {
        static_cast<void>(memory::segment_capacity(memory::Options{base::ByteCount::bytes(1)}));
    } catch (const memory::InvalidSegmentSize &error) {
        refused = error.reason() == gyldan::core::ValueFault::invalid_segment_size &&
                  error.allowed_unit() == gyldan::generations::SegmentSize::unit();
    }
    require(refused, "invalid capacity lost its named reason/allowed sizes");
    memory::HeapUnitFactory factory(gyldan::generations::SegmentSize::smallest());
    const base::Uuid identity;
    auto first = factory.make(identity);
    auto second = factory.make(identity);
    const std::string_view key("key"), value("value");
    const auto bytes = [](std::string_view text) {
        return std::as_bytes(std::span(text.data(), text.size()));
    };
    auto writer = first.begin();
    writer->put(bytes(key), bytes(value));
    const auto first_view = writer->commit();
    require(first_view.get(bytes(key)).has_value(), "heap unit failed to publish");
    require(!second.latest().get(bytes(key)), "heap unit factory shared independent storage");
    auto left_writer = first.begin();
    auto right_writer = second.begin();
    left_writer->abort();
    right_writer->abort();
}

int main() {
    try {
        uuid_services();
        process_services();
        independent_heap_units();
        std::cout << "Memory services: passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "Memory services: " << error.what() << '\n';
        return 1;
    }
}
