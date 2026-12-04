#include <exception>
#include <fstream>
#include <sstream>
#include <map>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <gyldan/core/builtins.h>
#include <gyldan/memory/memory.h>

namespace {
using namespace gyldan;
using core::Uuid;
using core::Value;
using core::Key;
using core::LayerChange;
const auto facade_database_uuid = Uuid::parse("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa");

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Error, class Reason, class Operation>
void refuses(Reason reason, Operation &&operation) {
    try {
        operation();
    } catch (const Error &error) {
        require(error.reason() == reason, "wrong Memory facade refusal");
        return;
    }
    throw std::runtime_error("expected Memory facade refusal");
}

memory::Options options() {
    return {generations::SegmentSize::smallest().bytes()};
}

struct SourceState {
    memory::CountingUuidSource sequence;
    std::vector<Uuid> draws;
    bool forbid_draws = false;
};

struct CountedSource {
    std::shared_ptr<SourceState> state = std::make_shared<SourceState>();

    Uuid next() {
        if (state->forbid_draws) {
            throw std::runtime_error("historical read requested a fresh model UUID");
        }
        const auto value = state->sequence.next();
        state->draws.push_back(value);
        return value;
    }

    static CountedSource continuing_after(Uuid last) {
        CountedSource result;
        result.state->sequence = memory::CountingUuidSource::continuing_after(last);
        return result;
    }
};

struct Model {
    Uuid concept_id, title, author, instance;
    core::ChangeNumber created;
};

Model populate(core::Handle &root) {
    root.start_transaction();
    const auto title =
        root.create_instance(core::builtins::property_id, "title",
                             {{"property_type", Key::none(), Value::string("string")},
                              {"required", Key::none(), Value::boolean(false)}});
    const auto author =
        root.create_instance(core::builtins::property_id, "author",
                             {{"property_type", Key::none(), Value::string("string")},
                              {"required", Key::none(), Value::boolean(false)}});
    const auto concept_id = root.create_instance(core::builtins::concept_id, "Document");
    root.set(concept_id, "properties", Key::text("title"), Value::reference(title));
    root.set(concept_id, "properties", Key::text("author"), Value::reference(author));
    const auto instance = root.create_instance(concept_id, "",
                                               {{"title", Key::none(), Value::string("A2")},
                                                {"author", Key::none(), Value::string("Alice")}});
    const auto change = root.commit();
    require(change == core::ChangeNumber::first().next(),
            "first caller change did not follow recorded bootstrap one");
    return {concept_id, title, author, instance, change};
}

std::vector<LayerChange> history_sources(core::HistoryCursor &cursor) {
    std::vector<LayerChange> result;
    if (auto current = cursor.current()) {
        result.push_back(current->source);
        while (cursor.previous()) {
            result.push_back(cursor.current()->source);
        }
    }
    return result;
}

void check_bootstrap(const memory::CapturedDatabase &capture, const core::Handle &root) {
    require(capture.database_uuid == root.database_uuid() && capture.changes.size() >= 2,
            "capture omitted logical database identity or root units");
    const auto &lifecycle = capture.changes[0];
    const auto &bootstrap = capture.changes[1];
    require(lifecycle.handle == root.uuid() && lifecycle.records.size() == 1 &&
                lifecycle.records.front().wire().kind == core::RecordKind::Root &&
                !lifecycle.commit.wire().change,
            "root lifecycle was numbered or mixed with builtin records");
    require(bootstrap.handle == root.uuid() &&
                bootstrap.records.front().wire().kind == core::RecordKind::Begin &&
                core::RecordFields::change(*bootstrap.commit.wire().change) ==
                    core::ChangeNumber::first() &&
                core::RecordFields::change(bootstrap.commit.wire().after_change) ==
                    core::ChangeNumber::before_first(),
            "builtin bootstrap was not the recorded ordinary root change one");
    std::set<Uuid> expected, created;
    for (const auto &builtin : core::builtins::instances()) {
        expected.insert(builtin.identity);
    }
    for (const auto &record : bootstrap.records) {
        if (record.wire().kind == core::RecordKind::Create) {
            created.insert(core::RecordFields::uuid(record.wire().create->instance));
        }
    }
    require(created == expected,
            "bootstrap records replaced or invented Core's fixed builtin UUIDs");
    const auto begin = core::RecordFields::version(bootstrap.records.front().wire().begin->version);
    require(begin.layers() ==
                std::vector<LayerChange>{{root.uuid(), core::ChangeNumber::before_first()}},
            "bootstrap began from an invented version");
}

void public_capture_replay_preserves_layered_views_and_allows_explicit_writable_continuation() {
    memory::Database database(facade_database_uuid, options());
    memory::CaptureJournal journal;
    CountedSource source;
    auto storage = database.open(source, journal);
    auto root = storage->get_handle("main");
    require(root.version().layers().front().change == core::ChangeNumber::first() &&
                root.database_uuid() == database.uuid(),
            "root bootstrap numbering or logical database identity was lost");
    check_bootstrap(database.capture(journal), root);
    const auto model = populate(root);
    const auto initial = root.fixed();
    auto overlay = root.create_handle(core::HandleMode::overlay);
    auto cow = root.create_handle(core::HandleMode::cow);
    require(overlay.version().layers().front().change == core::ChangeNumber::before_first() &&
                cow.version().layers().front().change == core::ChangeNumber::before_first(),
            "child acquired its own manifest bootstrap");
    overlay.start_transaction();
    overlay.set(model.instance, "title", Key::none(), Value::string("B1"));
    const auto first_child = overlay.commit();
    root.start_transaction();
    root.set(model.instance, "author", Key::none(), Value::string("Bob"));
    const auto parent_author = root.commit();
    overlay.start_transaction();
    overlay.set(model.instance, "title", Key::none(), Value::string("B2"));
    const auto last_child = overlay.commit();
    const auto captured_overlay = overlay.version();
    auto history = overlay.instance_history(model.instance);
    require(history.current()->source == LayerChange{overlay.uuid(), last_child},
            "public history did not start at its captured newest item");
    require(history.previous(), "mixed parent history entry missing");
    const auto mixed = *history.current();
    require(mixed.source == LayerChange{root.uuid(), parent_author} &&
                mixed.state.get("title") == Value::string("B1") &&
                mixed.state.get("author") == Value::string("Bob"),
            "Memory history did not reconstruct the captured mixed item view");
    auto query = overlay.find(
        model.concept_id,
        core::Conditions::leaf("author", core::Conditions::equals(Value::string("Bob"))));
    root.start_transaction();
    root.set(model.instance, "author", Key::none(), Value::string("Carol"));
    const auto final_parent = root.commit();
    require(mixed.state.get("author") == Value::string("Bob") &&
                initial.get(model.instance, "author") == Value::string("Alice"),
            "later publication changed retained Memory snapshots");
    const auto row = query.next();
    require(row && row->instance_uuid() == model.instance &&
                row->metadata().matching_view().version == captured_overlay && !query.next(),
            "query membership/view identity retargeted after parent publication");
    require(cow.get(model.instance, "author") == Value::string("Alice"),
            "Memory COW child followed its later parent");
    const auto old_size = journal.snapshot().size();
    root.start_transaction();
    root.set(model.instance, "title", Key::none(), Value::string("A2"));
    require(root.commit() == final_parent && journal.snapshot().size() == old_size,
            "no-op commit added a source unit or change number");
    root.start_transaction();
    root.set(model.instance, "title", Key::none(), Value::string("discarded"));
    root.rollback();
    require(journal.snapshot().size() == old_size,
            "rolled-back attempt escaped into captured replay input");
    const auto capture = database.capture(journal);
    check_bootstrap(capture, root);
    unsigned child_records = 0;
    for (const auto &unit : capture.changes) {
        if (unit.records.front().wire().kind == core::RecordKind::Child) {
            require(unit.handle == root.uuid(),
                    "child lifecycle was captured under the child's journal instead of its parent");
            ++child_records;
        }
    }
    require(child_records == 2, "captured lifecycle omitted or duplicated a child");
    const auto original_draws = source.state->draws.size();
    auto continuation = CountedSource::continuing_after(source.state->draws.back());
    continuation.state->forbid_draws = true;
    auto replayed = memory::Database::replay(capture, options());
    auto replay_storage = replayed.open(continuation, journal);
    auto after = replay_storage->get_handle("main");
    const auto children = after.children();
    require(replayed.uuid() == facade_database_uuid &&
                after.database_uuid() == facade_database_uuid && after.uuid() == root.uuid() &&
                after.database() != root.database(),
            "replay inferred logical identity from root UUID or reused the runtime database owner");
    require(after.version() == root.version() &&
                after.at(initial.version()).get(model.instance, "author") == Value::string("Alice"),
            "replay changed current or held historical versions");
    require(children.size() == 2 && children[0].uuid() == overlay.uuid() &&
                children[1].uuid() == cow.uuid() &&
                children[0].get(model.instance, "title") == Value::string("B2") &&
                children[1].get(model.instance, "author") == Value::string("Alice"),
            "replay changed child order, identities, modes or values");
    auto replay_history = children[0].instance_history(model.instance);
    require(history_sources(replay_history) ==
                std::vector<LayerChange>{{root.uuid(), final_parent},
                                         {overlay.uuid(), last_child},
                                         {root.uuid(), parent_author},
                                         {overlay.uuid(), first_child},
                                         {root.uuid(), model.created}},
            "replayed overlay history lost provenance or chronology");
    require(children[0].previous_transaction(last_child) ==
                    LayerChange{overlay.uuid(), first_child} &&
                !children[0].previous_transaction(first_child),
            "transaction navigation crossed into a parent layer");
    for (const auto &unit : capture.changes) {
        const auto expected =
            unit.commit.wire().change
                ? std::optional(core::RecordFields::change(*unit.commit.wire().change))
                : std::nullopt;
        require(replay_storage->transaction_outcome(unit.handle, unit.transaction) ==
                    core::TransactionOutcome::committed(expected),
                "replay replaced an authoritative attempt UUID/outcome");
    }
    require(continuation.state->draws.empty() && source.state->draws.size() == original_draws,
            "opening/reading historical Memory state drew model UUIDs from supplied services");
    storage.reset();
    continuation.state->forbid_draws = false;
    after.start_transaction();
    after.set(model.instance, "title", Key::none(), Value::string("continued"));
    const auto new_instance =
        after.create_instance(model.concept_id, "", {{"title", Key::none(), Value::string("new")}});
    const auto continued_change = after.commit();
    require(continued_change == final_parent.next() && new_instance != model.instance &&
                !continuation.state->draws.empty(),
            "writable continuation reused a change/identity or ignored its explicit source");
    const auto extended = replayed.capture(journal);
    require(extended.changes.size() == capture.changes.size() + 1,
            "continuation did not append exactly its changing source unit");
    for (std::size_t i = 0; i != capture.changes.size(); ++i) {
        require(extended.changes[i].commit.encoded() == capture.changes[i].commit.encoded(),
                "continuation rewrote an earlier owning commit body");
    }
    auto second_replay = memory::Database::replay(extended, options());
    auto read_source = CountedSource::continuing_after(continuation.state->draws.back());
    read_source.state->forbid_draws = true;
    auto final_storage = second_replay.open(read_source);
    const auto final = final_storage->get_handle("main");
    require(final.get(model.instance, "title") == Value::string("continued") &&
                final.get(new_instance, "title") == Value::string("new") &&
                final.version() == after.version() && read_source.state->draws.empty(),
            "extended capture could not replay its writable continuation");
}

std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> fields;
    std::istringstream input(text);
    for (std::string field; std::getline(input, field, separator);) {
        fields.push_back(std::move(field));
    }
    return fields;
}

void repeated_diamonds_bound_native_capture_reads_and_history() {
    using namespace engine::capture;
    using View = engine::ModelView<memory::HeapUnitFactory::Storage>;
    for (const auto pairs : {1U, 8U, 30U}) {
        memory::CountingUuidSource names;
        std::map<Uuid, std::vector<core::ParentLink>> definitions;
        std::vector<Uuid> parents;
        const auto add = [&] {
            const auto id = names.next();
            auto &links = definitions[id];
            for (const auto parent : parents) {
                links.push_back({parent, core::HandleMode::overlay,
                                 core::Version::compose({parent, core::ChangeNumber::first()})});
            }
            return id;
        };
        parents = {add()};
        for (unsigned i = 0; i < pairs; ++i) {
            parents = {add(), add()};
        }
        const auto receiver = add();
        TraversalWork work;
        std::set<Uuid> seen;
        const auto graph = live_graph(
            receiver,
            [&](Uuid id) -> LivePublication {
                return {core::ChangeNumber::first(), definitions.at(id)};
            },
            seen, &work);
        const auto nodes = 2 * pairs + 2;
        require(graph.graph().nodes.size() == nodes && work.nodes == nodes &&
                    work.links == 4 * pairs,
                "diamond capture expanded a repeated subview or edge");
        std::vector<View::Layer> layers;
        memory::HeapUnitFactory factory(options());
        for (const auto index : precedence(graph)) {
            const auto point = graph.layer(index);
            layers.push_back({point.handle,
                              point.change,
                              factory.make(point.handle).latest(),
                              {},
                              Subview(graph, index)});
        }
        View view(std::move(layers), core::DatabaseIdentity::create());
        require(!view.resolve_slot(names.next(), "absent", Key::none(), false, &work).value &&
                    work.local_slots == nodes,
                "diamond lookup rescanned an eligible local publication");
        std::set<Uuid> admitted;
        const auto steps = temporal_steps(
            graph,
            [&](const LayerChange &event) {
                require(admitted.insert(event.handle).second, "repeated source admission");
                return Frontier{};
            },
            [&](const LayerChange &event) {
                const auto index = std::ranges::find_if(graph.graph().nodes, [&](const auto &item) {
                    return core::RecordFields::uuid(item.handle) == event.handle;
                }) - graph.graph().nodes.begin();
                return at_change(graph.subview(static_cast<std::size_t>(index)), event.change);
            },
            &work);
        require(steps.size() == nodes && work.admissions == nodes,
                "diamond history expanded duplicate paths");
    }
}

void secondary_and_transitive_schema_receivers_refuse_conflicting_publications() {
    for (const bool transitive : {false, true}) {
        memory::Database database(facade_database_uuid, options());
        memory::CaptureJournal journal;
        auto storage = database.open(CountedSource{}, journal);
        auto root = storage->get_handle("main");
        root.start_transaction();
        const auto subject = root.create_instance(core::builtins::concept_id, "Meter");
        root.commit();
        auto owner = root.create_handle(core::HandleMode::overlay);
        auto publisher = root.create_handle(core::HandleMode::overlay);
        auto middle = owner.create_handle(
            {{owner, core::HandleMode::overlay}, {publisher, core::HandleMode::overlay}});
        auto receiver = transitive ? middle.create_handle(core::HandleMode::overlay) : middle;
        const auto define = [&](core::Handle &unit, std::string type) {
            return unit.create_property_definition(
                subject, "sample",
                {{"property_type", Key::none(), Value::string(std::move(type))},
                 {"required", Key::none(), Value::boolean(false)}});
        };
        receiver.start_transaction();
        const auto winning = define(receiver, "string");
        receiver.commit();
        const auto old_receiver = receiver.version();
        const auto old_publisher = publisher.version();
        const auto old_journal = database.capture(journal).changes.size();
        publisher.start_transaction();
        const auto proposed = define(publisher, "number");
        try {
            publisher.commit();
            throw std::runtime_error(
                "secondary live receiver accepted a conflicting ordinary edit");
        } catch (const core::ValueError &error) {
            const std::string message = error.what();
            require(error.reason() == core::ValueFault::migration_conflict &&
                        message.find(receiver.uuid().text()) != std::string::npos &&
                        message.find(publisher.uuid().text()) != std::string::npos &&
                        message.find(winning.text()) != std::string::npos &&
                        message.find(proposed.text()) != std::string::npos,
                    "structural refusal omitted affected receiver or binding identities");
        }
        require(old_receiver == receiver.version() &&
                    old_publisher == publisher.fixed().version() &&
                    old_journal == database.capture(journal).changes.size(),
                "refused secondary schema publication advanced committed state");
    }
}

void mixed_parent_corpus() {
    std::ifstream input(GYLDAN_MIXED_FIXTURE);
    require(input.good(), "missing Core mixed-parent fixture");
    std::optional<memory::Database> database;
    std::unique_ptr<core::Storage> storage;
    std::map<std::string, core::Handle> handles;
    std::map<std::string, LayerChange> events;
    memory::CaptureJournal journal;
    Uuid instance;
    std::string test_case;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto row = split(line, '\t');
        try {
            if (row[0] == "case") {
                test_case = row[1];
                handles.clear();
                events.clear();
                storage.reset();
                database.emplace(facade_database_uuid, options());
                journal = memory::CaptureJournal();
                storage = database->open(CountedSource{}, journal);
                auto root = storage->get_handle("main");
                root.start_transaction();
                const auto kind = root.create_instance(core::builtins::concept_id, "Item");
                const auto entries =
                    root.create_instance(core::builtins::property_id, "entries",
                                         {{"property_type", Key::none(), Value::string("number")},
                                          {"required", Key::none(), Value::boolean(false)}});
                root.set(kind, "properties", Key::text("entries"), Value::reference(entries));
                instance = root.create_instance(kind, "");
                root.commit();
                handles.emplace("R", root);
            } else if (row[0] == "birth") {
                std::vector<std::pair<core::Handle, core::HandleMode>> links;
                for (const auto &link : split(row[2], ',')) {
                    const auto fields = split(link, ':');
                    links.emplace_back(handles.at(fields.at(0)), fields.at(1) == "cow"
                                                                     ? core::HandleMode::cow
                                                                     : core::HandleMode::overlay);
                }
                auto born = links.front().first.create_handle(links);
                handles.emplace(row[1], born);
            } else if (row[0] == "write") {
                auto &unit = handles.at(row[2]);
                unit.start_transaction();
                for (const auto &assign : split(row[3], ',')) {
                    const auto fields = split(assign, '=');
                    const auto key = Key::text(fields.at(0));
                    if (fields.at(1) == "~") {
                        unit.remove(instance, "entries", key);
                    } else {
                        unit.set(
                            instance, "entries", key,
                            Value::integer(core::NumericCodec::integer(std::stoll(fields[1]))));
                    }
                }
                events.emplace(row[1], LayerChange{unit.uuid(), unit.commit()});
            } else if (row[0] == "merge") {
                auto &source = handles.at(row[2]);
                auto &destination = handles.at(row[3]);
                const auto change =
                    source.merge_to_parent({{instance, "entries", Key::text(row[4])}}, destination);
                events.emplace(row[1], LayerChange{destination.uuid(), change});
            } else if (row[0] == "pin") {
                handles.emplace(row[1], handles.at(row[2]).fixed());
            } else {
                const auto &handle = handles.at(row[1]);
                const auto key = Key::text(row[2]);
                const auto check = [&](const core::Handle &unit) {
                    if (row[0] == "read") {
                        const auto expected =
                            row[3] == "~" ? std::nullopt
                                          : std::optional(Value::integer(
                                                core::NumericCodec::integer(std::stoll(row[3]))));
                        require(unit.try_get(instance, "entries", key) == expected, "point read");
                        const auto keys = unit.keys(instance, "entries");
                        require((std::ranges::find(keys, key) != keys.end()) ==
                                    expected.has_value(),
                                "key enumeration");
                    } else {
                        require(row[0] == "history", "unknown fixture instruction");
                        auto history = unit.property_history({instance, "entries", key});
                        auto actual = history_sources(history);
                        std::ranges::reverse(actual);
                        std::vector<LayerChange> expected;
                        for (const auto &label : split(row[3], ',')) {
                            expected.push_back(events.at(label));
                        }
                        require(actual == expected, "effective property history");
                    }
                };
                check(handle);
                const auto rebuilt =
                    memory::Database::replay(database->capture(journal), options());
                auto read = rebuilt.open();
                std::vector<core::Handle> units{read->get_handle("main")};
                for (std::size_t i = 0; i < units.size(); ++i) {
                    auto children = units[i].children();
                    units.insert(units.end(), children.begin(), children.end());
                }
                const auto found = std::ranges::find(units, handle.uuid(), &core::Handle::uuid);
                require(found != units.end(), "replayed owner registry");
                check(found->at(handle.version()));
            }
        } catch (const std::exception &error) {
            throw std::runtime_error(test_case + " " + line + ": " + error.what());
        }
    }
}

void retained_results_are_guarded_after_session_close_and_do_not_keep_a_writer_open() {
    memory::Database database(facade_database_uuid, options());
    CountedSource source;
    auto storage = database.open(source);
    auto root = storage->get_handle("main");
    const auto model = populate(root);
    const auto fixed = root.fixed();
    auto query = root.instances_of(model.concept_id);
    const auto result = *query.next();
    auto history = root.instance_history(model.instance);
    const auto snapshot = *history.current();
    root.start_transaction();
    root.set(model.instance, "author", Key::none(), Value::string("unpublished"));
    auto pending = root.find(
        model.concept_id,
        core::Conditions::leaf("author", core::Conditions::equals(Value::string("unpublished"))));
    storage.reset();
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(root.version()); });
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(fixed.try_get(model.instance, "title")); });
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(result.instance_uuid()); });
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(snapshot.state.get("title")); });
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(history.current()); });
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(pending.next()); });
    auto reopened = database.open(CountedSource::continuing_after(source.state->draws.back()));
    auto current = reopened->get_handle("main");
    require(current.get(model.instance, "author") == Value::string("Alice"),
            "closed session published its abandoned pending view");
    current.start_transaction();
    current.set(model.instance, "author", Key::none(), Value::string("reopened"));
    current.commit();
    require(current.get(model.instance, "author") == Value::string("reopened"),
            "retained snapshots kept the closed writer's authority");
    refuses<core::StateError>(core::StateFault::closed_handle,
                              [&] { static_cast<void>(snapshot.state.get("author")); });
}

struct RefusingJournal {
    struct State {
        bool refuse_next = false;
        Uuid last_attempt;
        std::exception_ptr cause =
            std::make_exception_ptr(std::runtime_error("ordinary durable refusal"));
    };

    memory::CaptureJournal capture;
    std::shared_ptr<State> state = std::make_shared<State>();

    struct Attempt {
        memory::CaptureJournal::Attempt actual;
        std::shared_ptr<State> state;

        engine::JournalMark before() const {
            return actual.before();
        }

        base::Bytes publication_bytes() const {
            return actual.publication_bytes();
        }

        void add(const core::Record &record) {
            actual.add(record);
        }

        void add_batch(std::span<const core::Record> records) {
            actual.add_batch(records);
        }

        engine::JournalResult make_durable(const core::CommitBody &commit) {
            if (std::exchange(state->refuse_next, false)) {
                return {engine::Durability::refused,
                        engine::JournalFailure::ordinary,
                        state->cause,
                        {}};
            }
            return actual.make_durable(commit);
        }

        void rollback() noexcept {
            actual.rollback();
        }
    };

    Attempt begin(Uuid unit, Uuid attempt) const {
        state->last_attempt = attempt;
        return {capture.begin(unit, attempt), state};
    }
};

void journal_refusal_is_noncommitted_and_retry_uses_a_fresh_attempt_without_a_number_hole() {
    memory::Database database(facade_database_uuid, options());
    RefusingJournal journal;
    CountedSource source;
    auto storage = database.open(source, journal);
    auto root = storage->get_handle("main");
    const auto model = populate(root);
    const auto before = root.version();
    const auto recorded = journal.capture.snapshot().size();
    root.start_transaction();
    root.set(model.instance, "title", Key::none(), Value::string("refused"));
    const auto failed_attempt = journal.state->last_attempt;
    journal.state->refuse_next = true;
    bool failed = false;
    try {
        static_cast<void>(root.commit());
    } catch (const engine::JournalError &error) {
        failed = error.phase() == engine::JournalPhase::commit &&
                 error.result().durability == engine::Durability::refused &&
                 error.result().failure == engine::JournalFailure::ordinary &&
                 error.result().cause == journal.state->cause;
    }
    require(failed && root.version() == before &&
                root.in_transaction() == core::InTransaction::none &&
                root.get(model.instance, "title") == Value::string("A2") &&
                journal.capture.snapshot().size() == recorded,
            "Memory facade exposed a refused private candidate or lost the journal cause");
    require(storage->transaction_outcome(root.uuid(), failed_attempt).status() ==
                core::TransactionStatus::not_committed,
            "ordinary durable refusal lost its authoritative noncommit outcome");
    root.start_transaction();
    const auto retry_attempt = journal.state->last_attempt;
    root.set(model.instance, "title", Key::none(), Value::string("retry"));
    const auto committed = root.commit();
    require(retry_attempt != failed_attempt && committed == before.layers().front().change.next() &&
                journal.capture.snapshot().size() == recorded + 1,
            "retry reused its attempt UUID, skipped a local number, or duplicated capture");
    const auto recovered = memory::Database::replay(database.capture(journal.capture), options());
    auto recovered_storage =
        recovered.open(CountedSource::continuing_after(source.state->draws.back()));
    require(recovered_storage->get_handle("main").get(model.instance, "title") ==
                Value::string("retry"),
            "captured successful retry was not independently replayable");
}

void free_factories_preserve_the_selected_logical_uuid_and_capture_source() {
    CountedSource source;
    memory::CaptureJournal journal;
    auto storage = memory::create(source, journal, options());
    const auto root = storage->get_handle("main");
    require(root.database_uuid() == source.state->draws.front(),
            "free Memory factory dropped its supplied logical UUID source");
    const memory::CapturedDatabase captured{root.database_uuid(), journal.snapshot()};
    check_bootstrap(captured, root);
    auto restored = memory::replay(captured, options());
    const auto after = restored->get_handle("main");
    require(after.uuid() == root.uuid() && after.database_uuid() == root.database_uuid() &&
                after.find_concept("concept") == core::builtins::concept_id,
            "free replay factory lost its owner or actual bootstrap records");
}

void detached_migration_assessment_preserves_model_and_capture_journal() {
    memory::Database database(facade_database_uuid, options());
    memory::CaptureJournal journal;
    auto storage = database.open(CountedSource{}, journal);
    auto root = storage->get_handle("main");
    const auto model = populate(root);
    auto cow = root.create_handle(core::HandleMode::cow);
    const auto root_version = root.version();
    const auto cow_version = cow.version();
    const auto journal_size = journal.snapshot().size();

    core::ConceptDescriptor target{
        model.concept_id, "Document", {}, root.all_property_definitions(model.concept_id)};
    target.properties.push_back({Uuid::parse("cccccccc-cccc-4ccc-8ccc-cccccccccccc"), "mode",
                                 core::PropertyType::string, core::Required::required,
                                 Value::string("batch"), std::nullopt});
    const core::MigrationProposal proposal{model.concept_id,
                                           "default_document_mode",
                                           {target},
                                           std::nullopt,
                                           {},
                                           {},
                                           {},
                                           core::ValidatorRetention::retain_existing};
    const auto prepared = root.prepare_schema_change(proposal);
    bool saw_record = false;
    const auto result = root.check_migrations(prepared, [&](const auto &row) {
        require(root.in_transaction() == core::InTransaction::none,
                "detached assessment started a Memory writer");
        if (row.record == model.instance) {
            saw_record = true;
        }
        return true;
    });
    require(result.complete() && result.eligible() && result.blocking_count() == 0 && saw_record,
            "Memory default-only assessment did not pass");
    require(root.version() == root_version && cow.version() == cow_version &&
                journal.snapshot().size() == journal_size &&
                !root.try_get(model.instance, "mode") && !cow.try_get(model.instance, "mode"),
            "Memory preflight changed committed values, ancestry or journal");
}
} // namespace

int main() {
    try {
        repeated_diamonds_bound_native_capture_reads_and_history();
        secondary_and_transitive_schema_receivers_refuse_conflicting_publications();
        mixed_parent_corpus();
        public_capture_replay_preserves_layered_views_and_allows_explicit_writable_continuation();
        retained_results_are_guarded_after_session_close_and_do_not_keep_a_writer_open();
        journal_refusal_is_noncommitted_and_retry_uses_a_fresh_attempt_without_a_number_hole();
        free_factories_preserve_the_selected_logical_uuid_and_capture_source();
        detached_migration_assessment_preserves_model_and_capture_journal();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
