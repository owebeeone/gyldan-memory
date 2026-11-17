# gyldan-memory: requirements

Status: 17 November 2026. Requirements and implemented public assembly interface. The accepted
[Engine/Memory decisions](../../gyldan-engine/dev-docs/ENGINE_MEMORY_DECISIONS.md)
include the superseding recorded-bootstrap numbering below.

## Purpose

gyldan-memory is a gyldan database with nothing on disk. It is the engine on
heap segments: the same engine and the same store as the shared database,
with ordinary memory where the files would be.

It has two uses. It is a real database for a program that wants one in
process memory. And it is how everything written against gyldan-core is
tested quickly, with no folder, no lock file and no other process.

## Where it sits

- **Uses:** [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md),
  [gyldan-core](../../gyldan-core/dev-docs/REQUIREMENTS.md),
  [gyldan-generations](../../gyldan-generations/dev-docs/REQUIREMENTS.md) and
  [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md).
- **Used by:** [gyldan-python](../../gyldan-python/dev-docs/REQUIREMENTS.md).
  See [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

- **MEM-1.** It implements the abstract interface of gyldan-core and passes
  its conformance suite.
- **MEM-2.** Nothing it uses reaches a file. Making a database opens no file,
  takes no lock of the operating system and starts no thread.
- **MEM-3.** It is the engine of gyldan-engine, unchanged, on the heap
  segments of gyldan-generations. No part of the model is implemented again
  here.
- **MEM-4.** Making an empty database is cheap enough to do once per test.
- **MEM-5.** A database is gone when its last holder lets go of it: the last
  storage over it and the last value that names it (MEM-11). Nothing
  outlives the process.
- **MEM-6.** By default it writes no journal. It can be given journals to
  write its records to, one for each handle that is written (ENG-42),
  through the engine's journal concept, so that the records and commit
  bodies a sequence of calls produces can be captured and replayed. What is
  captured begins with the making of the root handle and the creation of the
  built-in concepts (ENG-80). Root creation is an unnumbered lifecycle unit;
  the ordinary builtin bootstrap is root change 1. The root is returned only
  after bootstrap completes. Its first changing caller commit is 2, and a
  no-op commit returns the current number without consuming another.
- **MEM-7.** It can be made from what such journals were given: the records
  and the commit body of each committed change, applied in the order the
  changes were committed. The result is the same database that made them:
  the same handles under the same UUIDs, and the same reading at every
  version. Its built-in concepts come from the records and from nothing
  else: replay does not add another manifest bootstrap. Children inherit the
  built-ins through their captured ancestry without their own bootstrap;
  each begins locally at 0 and first changes at 1. No additional baseline
  compatibility/version marker is introduced.
- **MEM-8.** Its source of UUIDs is a parameter. With the counting source of
  gyldan-base a test gets the same UUIDs on every run. A storage can be made
  with a chosen source alone, with no journals. What a source must provide
  and the counting source have names in this repository's namespace, so a
  caller that gives a source names nothing of gyldan-base or gyldan-engine.
  Each handle's UUID is drawn from the source by this repository and given
  to the engine with the call that makes the handle (ENG-87).
- **MEM-9.** One writer at a time on a handle is enforced within the process,
  by the writer's lock that gyldan-generations supplies for a database in
  process memory (GEN-83, `HeapLock`). There is one such lock for each handle
  of a database, and every storage over that database takes the same one. A
  second transaction started on a handle that has one open in the same
  storage is refused with a state error. A transaction on a handle whose
  lock another storage over the same database holds is refused at once with
  the same named error the shared database gives (`WriterBusy`). A
  transaction on another handle is not refused: several handles of one
  database can each have one open at once. Creating a child through a parent
  with an open transaction is refused with `StateError(transaction_open)`
  before drawing a UUID, opening a journal attempt, invoking a unit factory
  or changing storage (ENG-85). Successful adoption, the ordered child list
  and the next-child ordinal publish atomically in the parent's root as an
  unnumbered lifecycle operation; a physical factory registry is not an
  independent child-existence authority.
- **MEM-10.** Reads through a handle fixed at a change may be made from other
  threads while one thread writes, and each sees one state.
- **MEM-11.** A storage can be closed while its database is still held, and a
  storage made again over the same database reads everything that was
  committed: the same handles, children, closed marks, values and history.
  A transaction left open is lost with the storage that held it, and its
  handle's lock is free again. This is how the conformance suite is given a
  database opened again (CORE-72).
- **MEM-12.** More than one storage can be open over one database at once,
  and each reads what the others commit.
- **MEM-13.** Making a database with a segment size that no segment may have
  is refused with a value error that names the sizes allowed. Leaving the
  size out gives the default. The sizes allowed and the default are those of
  gyldan-generations, which says whether a size is allowed
  (`generations::SegmentSize`; GEN-102, GEN-103); this repository adds no
  limit of its own.
  Individual allocations follow GEN-37's one advertised payload maximum for
  the configured capacity and layout, accounting for headers, allocation
  metadata and the worst supported alignment. It is the same maximum for
  every supported alignment. An allocation above it raises `AllocationRefused`
  with reason `too_large` without changing its allocation mark or creating
  another segment. Automatic
  creation of a larger segment is deferred; no additional numeric cap is set
  by this repository.
- **MEM-14.** A storage made before a `fork` is unusable in the child
  process. Every call there on the storage, on a handle of it or on a
  transaction of it is refused with gyldan-core's state error, whose named
  reason says the storage was made before a fork (CORE-139 there). Letting go of it there
  changes nothing outside the child: it rolls back no transaction, gives no
  journal anything, a rollback included, and frees no lock for the parent.
  The parent's storage, and a transaction open on it at the fork, go on
  working. The storage tells a child from its parent by a value that is the
  same within one process and different in every child of `fork`, which it
  records when it is made and compares before each call. gyldan-files
  supplies that value for the operating system (FILES-53); how this
  repository comes by it is open decision 1.
- **MEM-15.** Any number of databases in memory can exist in one process at
  once, also beside databases on files. Each is independent of the others:
  its handles, its locks and its segments are its own.
- **MEM-16.** A database in memory has a UUID of its own, given when it is
  made and kept for as long as the database exists. Every handle of it,
  through every storage over it, reports that UUID as its database
  (CORE-28), and two databases never report the same one.

## Interface

Namespace `gyldan::memory`.

```cpp
struct Options {
    std::optional<base::ByteCount> segment_size;   // of each heap segment; the default when empty (MEM-13)
};

// MEM-8: named here, so that a caller that gives a UUID source names nothing
// beneath this namespace.
template<class Source>
concept UuidSource = base::UuidSource<Source>;
using CountingUuidSource = base::CountingUuidSource;

// Journal collaborators route begin(handle_uuid, attempt_uuid) to each unit.
using CaptureJournal = engine::CaptureJournal;
struct CapturedDatabase {
    core::Uuid database_uuid;
    std::vector<engine::ChangeRecords> changes;
};

// A database in process memory. A value: copies name the same database, which
// lives until the last copy and the last storage over it are gone (MEM-5).
class Database {
public:
    static Database create(Options = {});                  // new and empty; throws core::ValueError (MEM-13)
    explicit Database(core::Uuid logical_uuid, Options = {}); // deterministic fixture/recorded identity
    core::Uuid uuid() const;                               // the database's own (MEM-16)

    // A storage over it. It can be closed and another made (MEM-11), and
    // several can be open at once (MEM-12).
    std::unique_ptr<core::Storage> open() const;

    // The same, with a chosen UUID source and no journals (MEM-8).
    template<UuidSource Uuids>
    std::unique_ptr<core::Storage> open(Uuids) const;

    // The same, with a chosen UUID source and journals to write records to.
    template<UuidSource Uuids, class Journal>
    std::unique_ptr<core::Storage> open(Uuids, Journal) const;

    CapturedDatabase capture(const CaptureJournal&) const;
    static Database replay(const CapturedDatabase&, Options = {});
};

// A new, empty database and one storage over it, for a caller that needs no
// second storage. The database is gone with the storage.
std::unique_ptr<core::Storage> create(Options = {});

// The same, with a chosen UUID source and no journals (MEM-8).
template<UuidSource Uuids>
std::unique_ptr<core::Storage> create(Uuids, Options = {});

// The same, with a chosen UUID source and journals to write records to.
template<UuidSource Uuids, class Journal>
std::unique_ptr<core::Storage> create(Uuids, Journal, Options = {});

// A database made by applying committed changes in order (MEM-7).
std::unique_ptr<core::Storage> replay(const CapturedDatabase&, Options = {});

// A call on a storage in a child of fork raises core::StateError, with the
// reason that says the storage was made before the fork (MEM-14).
```

The writer's lock is `generations::HeapLock` (GEN-83), named for one handle
of one database: every storage over a database keeps a copy of one
`HeapLock::Name` for each handle. `core::WriterBusy` is raised as gyldan-core
defines it.

All sessions install a process guard. The default UUID source uses system
entropy; deterministic/custom sources remain injectable. CMake selects small
Windows or POSIX entropy/process adapters without a Files dependency. See
resolved decision 1 below. Capture carries the database UUID explicitly rather
than inferring it from the root handle UUID.

## Tests required

- The current registered conformance suite of gyldan-core, including
  `BootstrapNumberingAndIndependentChildChanges`, with a database opened
  again as MEM-11 gives it. Verify root ready at 1, first changing caller
  commit 2, no-op number stability, and child local 0/first changing commit 1.
- MEM-6 and MEM-7 together: the records and commit bodies captured from a
  random run over several handles, with transactions open on two handles at
  once and with merges, replayed into a new database, give a database equal
  to the first at every version. The built-in concepts of the second come
  from the captured records.
- MEM-9: a second transaction on the same handle refused with a state error;
  transactions open on two handles at once; a transaction refused with
  `WriterBusy` while another storage over the same database has one open on
  that handle, and accepted once that one has ended.
  Refuse child creation while the parent has a transaction open, with source,
  journal and factory spies showing no call. Failed adoption must expose no
  child and preserve the committed list/next ordinal together.
- MEM-10: readers on other threads during a long run of commits.
- MEM-11 and MEM-12: a storage closed and made again reads the same handles,
  children, closed marks, values and history, and each handle goes on from
  its own next change number; two storages open at once each read what the
  other commits; a database is gone when its last holder lets go (MEM-5).
- MEM-13: a segment size that is not allowed refused by name, and the
  default when none is given.
- MEM-14: in a child of `fork`, every call on a storage made before the fork
  is refused by name, and letting go of it calls no journal it was given;
  the parent then commits the transaction it had open at the fork. Where the
  system has no `fork`, the same with a stand-in for the value.
- MEM-15 and MEM-16: two databases in one process, each written and read
  with no effect on the other, each with its own UUID, the same through two
  storages over it.
- A database made with a small segment size is grown past several heap
  segments using multiple individually valid values, including a large value
  whose engine allocations fit the configured capacity, and everything is
  read back. An allocation above the GEN-37 maximum is refused by name with
  its mark, used extents, roots and segment state unchanged and no extra
  segment or file. A transaction may still span several configured segments.
- A build of this repository's tests links nothing of gyldan-files,
  gyldan-catalog, gyldan-journal or gyldan-mapped.

## Out of scope

- Keeping a database after the process ends, and sharing one between
  processes: [gyldan-shared](../../gyldan-shared/dev-docs/REQUIREMENTS.md).

## Deferred

Not in the first build. Each is an addition that can be made later without
undoing what is built first.

- **Running on the plain store of gyldan-store.** It follows from named
  roots, which are deferred there.
- **Automatically larger segments for oversized allocations.** The first
  build uses generations' configured-capacity fit rule. Multi-segment
  transactions remain supported when each individual allocation fits.
- **Saving a database in memory to a journal file, and loading one.** It would
  need gyldan-journal and gyldan-files, and belongs in gyldan-shared if
  wanted.

Decisions that go with them, to be made then:

- **Whether it also runs on the plain store of gyldan-store,** with no
  segments at all, for the highest speed in one process.

## Open decisions

1. **Resolved: platform-selected services without Files.** Memory supplies
   small CMake-selected adapters for system entropy and process identity:
   BCryptGenRandom/GetCurrentProcessId on Windows and getentropy/getpid on
   POSIX. No file, operating-system lock or thread is created. These satisfy
   the default UUID and fork-guard needs without importing gyldan-files or
   moving OS code into Base. UUID/entropy/process collaborators remain
   replaceable in tests. Every default/source-only public factory installs
   the process guard; a counting UUID source is never the production default.
