#include <gyldan/memory/memory.h>

gyldan::memory::ProcessToken other_process();

int main() {
    gyldan::memory::SystemUuidSource source;
    const auto id = source.next();
    gyldan::memory::SystemProcessProbe process;
    if (id.is_nil() || process.current() != other_process()) {
        return 1;
    }
    gyldan::memory::HeapUnitFactory factory;
    auto unit = factory.make(id);
    if (!unit.latest().empty()) {
        return 2;
    }
    auto database = gyldan::memory::Database::create();
    auto session = database.open();
    auto root = session->get_handle("consumer");
    if (root.version().layers().front().change != gyldan::core::ChangeNumber::first()) {
        return 3;
    }
    const auto payload = gyldan::core::Value::integer(gyldan::core::NumericCodec::integer(7));
    root.start_transaction();
    root.set_store("payload", gyldan::core::Key::none(), payload);
    root.commit();
    session.reset();
    auto reopened = database.open();
    auto again = reopened->get_handle("consumer");
    return again.try_get_store("payload") == payload ? 0 : 4;
}
