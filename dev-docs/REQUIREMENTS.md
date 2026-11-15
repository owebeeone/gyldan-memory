# gyldan-memory: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point for review, not a decision.

## Purpose

gyldan-memory is a gyldan database with nothing on disk. It is the engine on
heap segments: the same engine and the same store as the shared database,
with ordinary memory where the files would be.

It has two uses. It is a real database for a program that wants one in
process memory. And it is how everything written against gyldan-core is
tested quickly, with no folder, no lock and no other process.

## Where it sits

- **Uses:** [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md),
  [gyldan-core](../../gyldan-core/dev-docs/REQUIREMENTS.md) and
  [gyldan-generations](../../gyldan-generations/dev-docs/REQUIREMENTS.md).
- **Used by:** [gyldan-python](../../gyldan-python/dev-docs/REQUIREMENTS.md).
  See [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

- **MEM-1.** It implements the abstract interface of gyldan-core and passes
  its conformance suite.
- **MEM-2.** Nothing it uses reaches a file. Making a database opens no file,
  takes no lock and starts no thread.
- **MEM-3.** It is the engine of gyldan-engine, unchanged, on the heap
  segments of gyldan-generations. No part of the model is implemented again
  here.
- **MEM-4.** Making an empty database is cheap enough to do once per test.
- **MEM-5.** A database is gone when its last holder lets go of it. Nothing
  outlives the process.
- **MEM-6.** By default it writes no journal. It can be given a journal to
  write its records to, through the engine's journal concept, so that the
  records a sequence of calls produces can be captured and replayed.
- **MEM-7.** It can be made from a sequence of records, by applying them. The
  result is the same database that made those records.
- **MEM-8.** Its source of UUIDs is a parameter. With the counting source of
  gyldan-base a test gets the same UUIDs on every run.
- **MEM-9.** One writer at a time is enforced within the process: a second
  transaction started while one is open is refused by the same named error
  the shared database gives.
- **MEM-10.** Reads through a handle fixed at a change may be made from other
  threads while one thread writes, and each sees one state.

## Interface (proposed)

Namespace `gyldan::memory`.

```cpp
struct Options {
    base::ByteCount segment_size;        // of each heap segment
};

// A new, empty database.
std::unique_ptr<core::Storage> create(Options = {});

// The same, with a chosen UUID source and a journal to write records to.
template<base::UuidSource Uuids, engine::ChangeJournal Journal>
std::unique_ptr<core::Storage> create(Uuids, Journal, Options = {});

// A database made by applying records in order (MEM-7).
std::unique_ptr<core::Storage> replay(std::span<const core::RecordBytes> records, Options = {});
```

## Tests required

- The conformance suite of gyldan-core.
- MEM-6 and MEM-7 together: the records captured from a random run, replayed
  into a new database, give a database equal to the first at every change.
- MEM-9: a second transaction refused.
- MEM-10: readers on other threads during a long run of commits.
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
- **Saving a database in memory to a journal file, and loading one.** It would
  need gyldan-journal and gyldan-files, and belongs in gyldan-shared if
  wanted.

Decisions that go with them, to be made then:

- **Whether it also runs on the plain store of gyldan-store,** with no
  segments at all, for the highest speed in one process.

## Open decisions

None.
