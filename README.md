# gyldan-memory

A C++23 database in heap memory, exposing the Gyldan Core API. Model behavior
comes from gyldan-engine; this repository supplies the heap, UUID/process
services and session assembly. No file backend or background worker is needed.

```cpp
#include <gyldan/memory/memory.h>

auto database = gyldan::memory::Database::create();
auto session = database.open();
auto root = session->get_handle("main"); // ready at local change 1
root.start_transaction();
root.set_store("label", gyldan::core::Key::none(),
               gyldan::core::Value::string("example"));
auto change = root.commit();             // first caller change is 2
auto snapshot = root.at(change);
```

`Database` copies retain the same database. Destroy a session and call `open()`
again to reconnect; fixed views retain their captured state. The default UUID
source uses system entropy. `open(uuids)` accepts deterministic/custom sources.

For in-memory record capture, pass a `CaptureJournal` to `open(uuids, journal)`.
`database.capture(journal)` returns a `CapturedDatabase` containing the logical
database UUID and committed records. `Database::replay(capture)` reconstructs
another owner through Engine's resolved apply path. Rolled-back attempts are
not replayed. This is logical capture/replay, with no claim of disk durability.

With sibling dependency repositories available:

```sh
cmake --preset debug
cmake --build --preset debug --parallel 2
ctest --preset debug
```

The `release-unchecked` preset runs the same tests with the test-only
`GYLDAN_TEST_UNCHECKED` option, which selects unchecked default storage
policies for faster routine runs; see the gyldan-store README.

Presets run the Engine suites, Core provider conformance, Memory tests, source
rules, independent header compilation and package-consumer checks. `release`
and non-Windows `sanitize` presets are also provided. GCI runs the same source
and checks across the configured machines; login/compiler details stay in
`~/.gci/config.yml`.

Installed consumers use `find_package(gyldan-memory CONFIG REQUIRED)` and link
`gyldan::memory`. The reusable testing framework is not a production dependency.
See [design](dev-docs/DESIGN.md), [requirements](dev-docs/REQUIREMENTS.md) and
[shared Engine decisions](../gyldan-engine/dev-docs/ENGINE_MEMORY_DECISIONS.md).
