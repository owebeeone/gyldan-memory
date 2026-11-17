// Heap assembly only. The database model and transaction algorithms are Engine.
#pragma once
#include <memory>
#include <span>
#include <utility>
#include <vector>
#include <gyldan/core/cursor.h>
#include <gyldan/engine/database.h>
#include <gyldan/engine/journal.h>
#include <gyldan/engine/replay.h>
#include <gyldan/memory/services.h>

namespace gyldan::memory {
using CaptureJournal = engine::CaptureJournal;

struct CapturedDatabase {
    core::Uuid database_uuid;
    std::vector<engine::ChangeRecords> changes;
};

template <ProcessProbe Probe = SystemProcessProbe>
class ProcessViewGuard final : public core::ViewGuard {
    CapturedProcess<Probe> process_;

  public:
    explicit ProcessViewGuard(Probe probe = {}) : process_(std::move(probe)) {}

    void check() const override {
        process_.check();
    }
};

class Database {
    using Engine = engine::BasicDatabase<HeapUnitFactory>;
    Engine engine_;

    explicit Database(Engine engine) : engine_(std::move(engine)) {}

  public:
    explicit Database(core::Uuid logical_uuid, Options options = {})
        : engine_(logical_uuid, HeapUnitFactory(options)) {}

    static Database create(Options options = {}) {
        SystemUuidSource uuids;
        return Database(uuids.next(), std::move(options));
    }

    static Database replay(const CapturedDatabase &capture, Options options = {}) {
        auto receiver = typename Engine::ReplayReceiver(
            Engine(capture.database_uuid, HeapUnitFactory(options)));
        return Database(engine::replay_changes(
            std::move(receiver), std::span<const engine::ChangeRecords>(capture.changes)));
    }

    CapturedDatabase capture(const CaptureJournal &journal) const {
        return {uuid(), journal.snapshot()};
    }

    core::Uuid uuid() const {
        return engine_.uuid();
    }

    std::unique_ptr<core::Storage> open() const {
        return open(SystemUuidSource{});
    }

    template <UuidSource Uuids> std::unique_ptr<core::Storage> open(Uuids uuids) const {
        return open(std::move(uuids), engine::NoJournal{});
    }

    template <UuidSource Uuids, class Journal>
    std::unique_ptr<core::Storage> open(Uuids uuids, Journal journal) const {
        return engine_.open(std::move(uuids), std::move(journal),
                            std::make_shared<ProcessViewGuard<>>());
    }
};

inline std::unique_ptr<core::Storage> replay(const CapturedDatabase &capture,
                                             Options options = {}) {
    return Database::replay(capture, std::move(options)).open();
}

inline std::unique_ptr<core::Storage> create(Options options = {}) {
    return Database::create(std::move(options)).open();
}

template <UuidSource Uuids>
std::unique_ptr<core::Storage> create(Uuids uuids, Options options = {}) {
    const auto logical = uuids.next();
    return Database(logical, std::move(options)).open(std::move(uuids));
}

template <UuidSource Uuids, class Journal>
std::unique_ptr<core::Storage> create(Uuids uuids, Journal journal, Options options = {}) {
    const auto logical = uuids.next();
    return Database(logical, std::move(options)).open(std::move(uuids), std::move(journal));
}

} // namespace gyldan::memory
