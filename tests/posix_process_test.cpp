#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <sys/wait.h>
#include <unistd.h>
#include <gyldan/core/builtins.h>
#include <gyldan/memory/memory.h>

namespace {
using namespace gyldan;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Operation> bool fork_refuses(Operation &&operation) {
    try {
        operation();
    } catch (const core::StateError &error) {
        return error.reason() == core::StateFault::forked_session;
    } catch (...) {
        return false;
    }
    return false;
}

bool wait_success(pid_t child) {
    int status{};
    pid_t result;
    do {
        result = ::waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    return result == child && WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS;
}

struct Trace {
    unsigned begins = 0, adds = 0, batches = 0, commits = 0, rollbacks = 0, destructors = 0;
    bool operator==(const Trace &) const = default;
};

struct TracedJournal {
    memory::CaptureJournal capture;
    std::shared_ptr<Trace> trace = std::make_shared<Trace>();

    struct Attempt {
        memory::CaptureJournal::Attempt actual;
        std::shared_ptr<Trace> trace;

        Attempt(memory::CaptureJournal::Attempt value, std::shared_ptr<Trace> observed)
            : actual(std::move(value)), trace(std::move(observed)) {}

        Attempt(Attempt &&) noexcept = default;
        Attempt(const Attempt &) = delete;

        ~Attempt() {
            if (trace) {
                ++trace->destructors;
            }
        }

        engine::JournalMark before() const {
            return actual.before();
        }

        base::Bytes publication_bytes() const {
            return actual.publication_bytes();
        }

        void add(const core::Record &record) {
            ++trace->adds;
            actual.add(record);
        }

        void add_batch(std::span<const core::Record> records) {
            ++trace->batches;
            actual.add_batch(records);
        }

        engine::JournalResult make_durable(const core::CommitBody &body) {
            ++trace->commits;
            return actual.make_durable(body);
        }

        void rollback() noexcept {
            ++trace->rollbacks;
            actual.rollback();
        }
    };

    Attempt begin(core::Uuid unit, core::Uuid attempt) const {
        ++trace->begins;
        return Attempt(capture.begin(unit, attempt), trace);
    }
};

struct Source {
    memory::CountingUuidSource counting;
    std::shared_ptr<unsigned> calls = std::make_shared<unsigned>(0);

    core::Uuid next() {
        ++*calls;
        return counting.next();
    }
};

void real_sessions_handles_snapshots_and_pending_authority_are_fork_guarded() {
    const auto database_uuid = core::Uuid::parse("cccccccc-cccc-4ccc-8ccc-cccccccccccc");
    std::optional<memory::Database> database(
        std::in_place, database_uuid,
        memory::Options{generations::SegmentSize::smallest().bytes()});
    Source source;
    TracedJournal journal;
    auto storage = database->open(source, journal);
    std::optional<core::Handle> root(storage->get_handle("main"));
    root->start_transaction();
    const auto definition =
        root->create_instance(core::builtins::property_id, "payload",
                              {{"property_type", core::Key::none(), core::Value::string("unknown")},
                               {"required", core::Key::none(), core::Value::boolean(false)}});
    const auto concept_id = root->create_instance(core::builtins::concept_id, "ForkFixture");
    root->set(concept_id, "properties", core::Key::text("payload"),
              core::Value::reference(definition));
    const auto instance = root->create_instance(
        concept_id, "", {{"payload", core::Key::none(), core::Value::string("committed")}});
    root->commit();
    std::optional<core::Handle> fixed(root->fixed());
    std::optional<core::InstanceCursor> cursor(root->instances_of(concept_id));
    std::optional<core::QueryResult> row(cursor->next());
    std::optional<core::HistoryCursor> history(root->instance_history(instance));
    std::optional<core::HistoryEntry> snapshot(history->current());
    root->start_transaction();
    root->set(instance, "payload", core::Key::none(), core::Value::string("pending across fork"));
    const auto recorded = journal.capture.snapshot().size();
    const auto trace_before = *journal.trace;
    const auto source_before = *source.calls;
    const auto parent_change = root->version().layers().front().change;

    // Child-local counters are checked before _exit. Copy-on-write means the
    // parent's counters alone could not reveal accidental child cleanup calls.
    const auto probe = [&] {
        return fork_refuses([&] { static_cast<void>(storage->get_handle("main")); }) &&
               fork_refuses([&] {
                   static_cast<void>(storage->transaction_outcome(database_uuid, database_uuid));
               }) &&
               fork_refuses([&] { static_cast<void>(root->version()); }) &&
               fork_refuses([&] { static_cast<void>(root->get(instance, "payload")); }) &&
               fork_refuses([&] {
                   root->set(instance, "payload", core::Key::none(),
                             core::Value::string("forbidden"));
               }) &&
               fork_refuses([&] { static_cast<void>(root->commit()); }) &&
               fork_refuses([&] { root->rollback(); }) && fork_refuses([&] {
                   static_cast<void>(root->create_handle(core::HandleMode::overlay));
               }) &&
               fork_refuses([&] { static_cast<void>(fixed->get(instance, "payload")); }) &&
               fork_refuses([&] { static_cast<void>(cursor->next()); }) &&
               fork_refuses([&] { static_cast<void>(row->instance_uuid()); }) &&
               fork_refuses([&] { static_cast<void>(history->current()); }) &&
               fork_refuses([&] { static_cast<void>(snapshot->state.get("payload")); }) &&
               *journal.trace == trace_before && *source.calls == source_before;
    };
    const auto discard = [&] {
        // This runs real StorageProvider/session destruction while the parent
        // transaction was inherited. It must not call journal rollback or
        // destroy its inherited active attempt/writer capabilities.
        storage.reset();
        cursor.reset();
        row.reset();
        history.reset();
        snapshot.reset();
        fixed.reset();
        root.reset();
        database.reset();
        return *journal.trace == trace_before && *source.calls == source_before;
    };
    const auto child = ::fork();
    require(child >= 0, "fork failed");
    if (child == 0) {
        if (!probe()) {
            ::_exit(EXIT_FAILURE);
        }
        const auto grandchild = ::fork();
        if (grandchild < 0) {
            ::_exit(EXIT_FAILURE);
        }
        if (grandchild == 0) {
            const bool okay = probe() && discard();
            ::_exit(okay ? EXIT_SUCCESS : EXIT_FAILURE);
        }
        const bool okay = wait_success(grandchild) && probe() && discard();
        ::_exit(okay ? EXIT_SUCCESS : EXIT_FAILURE);
    }
    require(wait_success(child),
            "inherited child/grandchild session use or destruction violated fork isolation");
    require(*journal.trace == trace_before && *source.calls == source_before &&
                root->in_transaction() == core::InTransaction::open &&
                root->get(instance, "payload") == core::Value::string("pending across fork"),
            "child changed the parent's pending transaction or service state");
    auto peer = database->open(memory::CountingUuidSource{});
    auto peer_root = peer->get_handle("main");
    bool writer_held = false;
    try {
        peer_root.start_transaction();
    } catch (const core::WriterBusy &) {
        writer_held = true;
    }
    require(writer_held, "child destruction released the parent's writer authority");
    require(root->commit() == parent_change.next() &&
                journal.capture.snapshot().size() == recorded + 1 &&
                peer_root.get(instance, "payload") == core::Value::string("pending across fork") &&
                fixed->get(instance, "payload") == core::Value::string("committed"),
            "parent did not publish normally after child/grandchild discard");
}
} // namespace

int main() {
    try {
        real_sessions_handles_snapshots_and_pending_authority_are_fork_guarded();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
