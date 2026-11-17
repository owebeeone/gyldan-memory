# gyldan-memory design

Status: 17 November 2026. Design and implemented assembly interfaces for
[REQUIREMENTS.md](REQUIREMENTS.md). Runtime validation is recorded separately;
planned checks below are not claims of passed checks. The
shared [dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md) record
cross-repository semantics and proposed public seams.
The accepted [Engine/Memory decisions](../../gyldan-engine/dev-docs/ENGINE_MEMORY_DECISIONS.md)
include the superseding recorded bootstrap at root change 1; the earlier
direct, unjournalled change-0 alternative is historical only.

## Responsibility and boundary

This repository assembles a real database in process memory from the unchanged
engine and the heap segment provider. It owns construction, lifetime,
in-process writer exclusion, assembly of collaborators, in-memory record
capture/replay and factories returning the abstract core interface. It does
not implement a second model, query evaluator, history format, schema checker,
object table, allocator or generation publication algorithm.

Direct production dependencies are gyldan-engine, gyldan-core,
gyldan-generations and gyldan-base, as MEM's dependency list specifies.
Base supplies quantities and source concepts; memory adds no production
dependency on gyldan-files, gyldan-catalog, gyldan-journal or gyldan-mapped.
The engine supplies its store-assembly alias and root layout, so memory need
not import internal object-table/radix headers to reconstruct that assembly.

Tests use GoogleTest, gyldan-testing's generic test helpers and core's exported
conformance suite. Native Python parity tests belong to gyldan-python and do
not become a memory library dependency. Provider and Python-consumer changes
are coordinated with their owners.

File persistence, cross-process readers/writers, recovery of on-disk state,
catalog discovery, process-fork hooks and Python
binding policy are outside this repository. An ordinary memory database has
no folder, file descriptor, OS lock, background worker or boot identity.

## Public factories and consumed contracts

| Boundary | Implemented form and required meaning |
| --- | --- |
| Core client | A factory returns `std::unique_ptr<core::Storage>`; returned handles and cursors use core's abstract API. No segment type escapes through model operations. |
| Retained owner | `memory::Database` is a copyable value retaining one Engine owner. `Database::create(Options)` obtains a system UUID; an explicit logical UUID constructor supports deterministic fixtures. `open()` creates a fresh Core session; destroying one session does not close model units. |
| Convenience creation | `memory::create(options)`, `create(uuids, options)` and `create(uuids, journal, options)` return a Core session. Source-only creation selects `NoJournal`; the journal's `begin(handle, attempt)` routes each unit. Memory re-exports `UuidSource` and `CountingUuidSource`. The production default is system entropy. |
| Replay | `CapturedDatabase` carries the database UUID separately from its owned committed changes. `Database::capture(CaptureJournal)` creates it; `Database::replay(capture, options)` reconstructs the owner through Engine. The free `replay(capture, options)` returns its Core session. Historical apply draws no fresh UUID; `open(uuids, journal)` supplies collaborators for future changes. |
| Engine | Public assembly traits bind heap allocation storage to the engine's copying store; engine supplies its fixed root-slot count, layout version, builtin initialization and core-interface facade templates. |
| Listing and query results | Engine supplies CORE-122/146 and ENG-69 results: instance and actual-concept UUIDs, captured matching view, explicit class-schema view/stamps and owned finite descriptors. Memory preserves their ownership and passes them through without evaluating or filtering queries itself. |
| Generations | `HeapSegments`, `SegmentSize`, publication and snapshot bindings provide the heap backend. One shared `HeapLock::Name` per handle names the GEN-83 writer lock for every session. |
| Record sink | The engine's journal interface accepts records as successful mutations produce them, supplies the prior durable mark, and ends the transaction with its commit body or rollback. Published state carries that prior mark plus its own transaction UUID (ENG-33/36), never a predicted endpoint for its own commit. |

### UUID source boundary

`SystemUuidSource` uses a small platform-selected entropy adapter: Windows
BCryptGenRandom or POSIX getentropy. It neither opens files nor imports Files.
`BasicUuidSource<Entropy>` sets the UUID version/variant and permits deterministic
or failing collaborators in tests. Explicit `UuidSource` injection remains
available. Memory does not call `random_device`, seed a private PRNG or install
a global source registry. These adapters resolve MEM open decision 1 without
changing the production repository dependency graph.

For the native Python factory, the binding owner supplies an adapter over
Python's standard-library `uuid.uuid4`, as coordinated with gyldan-python.
That adapter owns its interpreter/GIL behavior; it invokes no memory backend
worker because this backend starts none. The engine calls a source while
building logical records, never during replay or inside the allocation-free
publication step. Source failure is a pre-publication failure. Fixed builtin
UUIDs come from core's manifest rather than consuming the source. Memory draws
each new handle UUID itself and passes it to engine's creation operation
(ENG-87); it does not let the engine silently draw that identity instead.

The source is not assumed thread-safe. A database may have writers in separate
units, so the assembly must either receive a source that supports concurrent
calls or serialize only source access through a small process-local service.
Its critical section must not encompass model operations, publication, user
callbacks or a wait for the interpreter. A binding-owned Python callback
handles its own GIL serialization; do not hold a native blocking mutex while
calling it. A source's exact invocation order under concurrent independent
writers need not be deterministic; replay uses the UUIDs already recorded.
Deterministic fixtures use one prescribed command/source sequence.

### Process identity and fork refusal

MEM-14 requires a guard even for direct C++ use; Python's lifecycle callback
alone cannot satisfy it. The proposed source collaborator supplies a token
stable in one process and different in a fork child, with a captured token
stored by each session. Validate it before every public storage, handle,
transaction or cursor operation and refuse a mismatch using core's inherited
session reason. Inherited destruction follows a child-discard path: it calls
no journal, rollback or parent lock release. The parent's open transaction
continues normally. Core/engine own logical state invalidation; memory owns
wiring the guard into all its facades.

`SystemProcessProbe` obtains getpid or GetCurrentProcessId through the same
platform selection. Every public factory installs a `ProcessViewGuard`; there
is no unguarded production fallback. `CapturedProcess<Probe>` accepts a test
stand-in. Memory starts no fork hook and imports no Files dependency. Real fork
tests run on POSIX; Windows uses a controlled token change.

### Session versus database lifetime

`MemoryDatabase` is a runtime owner, not a stored object or a second database
API. It holds the heap tier registry, unit publication/exclusion state, source
and sink services and engine configuration. A storage session, handle,
snapshot or cursor retains this owner as needed. The last owner releases all
heap segments and registrations. No global strong-reference cache can retain
an otherwise unused database.

The optional owner token makes Python's PY-9 behavior implementable without
persisting anything: the wrapper retains an owner while a session is closed,
then `connect()` produces a fresh session over the same state. Old wrapper
handles remain invalid through the wrapper's closed-session epoch. Reopening
does not silently reactivate them. If no owner remains, the database is gone;
there is no process-global name that reopens it later.

The owner has one database UUID throughout its lifetime (MEM-16); all its
sessions report the same membership identity. Independent owners must have
distinct membership identities, locks, registries and segments, even if model
UUIDs coincide in deterministic traces or replay. Core's runtime identity must
therefore distinguish owner instances rather than compare only recorded model
UUIDs. Exact identity representation, source allocation and collision handling
for independently reset counting sources are a core/memory handshake; this
design does not claim that two fresh counting sources produce unique UUIDs.
Replay preserves handle/model UUIDs and does not equate a fresh owner with the
owner whose records it consumed.

Core's model-level close is different: closing a unit is an engine-recorded
event that refuses further writes to that unit while preserving readable
history. Closing or destroying a client session does not issue that event.
The opaque owner cannot bypass a unit's closed state or a write-poisoned
backend to manufacture an apparently healthy session.

## Internal structure

All assembly components are header templates/inline facades, consistent with
the stated [C++ standards](../../dev-docs/CPP_CODING_STANDARDS.md).

| Header | Responsibility |
| --- | --- |
| `memory/memory.h` | Database owner, Core sessions, convenience factories, capture/replay envelope and process-guard wiring. |
| `memory/services.h` | Options, segment validation, UUID/process concepts and heap unit binding. |
| `memory/service_types.h` | Owned service diagnostics and semantic process token. |
| `platforms/<platform>/gyldan/memory/platform.h` | Small entropy/process adapters selected by CMake; no C++ preprocessor platform branches. |

Engine's `UnitStorage` owns the canonical Base anchor and model-root layout,
using one roots-holder slot in Generations. Memory does not assign meanings
to additional root slots or mirror engine root fields in its own struct.

The unit registry is process-private assembly metadata keyed by stable unit
identity. It holds one heap space, publication word and exclusion token per
independently written unit. Capacity needed to add a child is prepared before
the parent publishes the engine's child-creation record. Readers acquire a
stable immutable registry view or stable owner objects, never a reference into
a vector that a concurrent writer can relocate. The registry does not decide
which children exist; the engine's published state is authoritative.

## Creation and bootstrap

1. Validate segment size through generations::SegmentSize and use its default
   when omitted. Refuse a disallowed size with core's value error naming the
   allowed sizes before exposing a storage or mutating a sink. Memory imposes
   no additional size rule; engine layout/resource feasibility is distinct
   from invalid segment-size input.
2. Allocate the independent owner/database identity and collaborator services.
   A new owner has no named root yet. Storage sessions share that one owner
   and its root-initialization guard.
3. On the first root request, CORE-24 and ENG-81 make and name the root. Under
   the short initialization guard, draw its handle UUID, create heap space
   and the shared HeapLock name, and use engine's root-creation/bootstrap
   path. Core's fixed manifest supplies built-in concepts and definitions;
   root creation is an unnumbered lifecycle event, followed by their ordinary
   model records in the root's bootstrap transaction at change 1 (ENG-80).
4. Complete recording and publication before returning that root. Prepare all
   registry capacity first; failure leaves no partially exposed root or
   built-ins. Concurrent first requests cannot produce two roots. Once the
   root exists, the same name resolves to it and another name is a key error,
   including from a fresh session over the same owner.

The first ready root reports local change 1. Its first changing caller commit
is 2; a no-op returns the current number without consuming another. A child
inherits the built-ins through its captured ancestry and performs no separate
bootstrap: its local number begins at 0 and its first changing commit is 1.
Lifecycle operations remain unnumbered. These are Core's settled numbering
rules, not a choice for each assembly to make.

A factory convenience that explicitly requests a chosen root name may be
added as an adapter; it does not change the first-request naming contract.

Making an empty owner allocates only its metadata and services; the first root
request adds the fixed bootstrap state and necessary heap segments. Neither
step performs a filesystem check or starts a worker. Default and allowed
segment sizes come exclusively from GEN-102/103. Allocation counts and repeated
fixture timing measure MEM-4 without promising an unmeasured latency bound.
Exact layout-byte comparisons with another backend use identical explicit
options and identities; MEM-7's required equality is handles and reads at
every version, not a new requirement that incidental runtime state match.

## Writer ownership, reading and publication

MEM-9 follows the per-handle scope of CORE-10/14 and ENG-42. The registry
owns one `generations::HeapLock::Name` per handle; every storage over the
owner uses a copy of that same name. The generation writer takes HeapLock
through its named-exclusion contract. Memory maps its contention refusal to
core's `WriterBusy` and does not substitute a private atomic lock algorithm.
The provider's guard releases ownership after commit or abandonment. Creation
uses no OS lock and starts no worker.

A second transaction on the same handle in one storage is a state error.
Another storage contending for that handle receives `WriterBusy` immediately.
Transactions on different handles can coexist, including within one storage;
a database-wide or session-wide nested-transaction ban would violate MEM-9
and CORE-14. Full/selected merges take participating lock names in stable
handle-UUID order, releasing a partial acquisition on refusal. Engine receives
the resulting writer permission without calling a lock primitive itself.

Once ownership is held, begin captures the latest target generation and the
complete ancestor `ReadVersion`. An overlay parent may commit while the child
transaction is open; the transaction continues to use its captured ancestry.
The engine owns that policy and all read-your-writes behavior.

Creating a child on a parent with an open transaction refuses
`StateError(transaction_open)` before UUID/source, journal, unit-factory or
storage effects. Child resources are prepared privately. The parent's
unnumbered lifecycle publication installs adoption, its ordered child list and
next-child ordinal atomically. Engine reads that committed parent state to
enumerate or resolve children; Memory's resource registry and any later native
Catalog inventory cannot independently expose unadopted orphan units.

Live reads ask the engine to capture one view per operation. A fixed handle
retains the complete validated ancestry view; history uses the core-defined
unit-local change coordinate or unit-qualified history position. Memory
supplies immutable descriptor lifetime and acquire publication loads, not a
second implementation of the double-collect algorithm. Readers take no unit
writer token, update no publication metadata and never block a writer.

### Listing and query adaptation

Listing and condition-tree queries are required model operations. Memory
instantiates the engine's provider implementation unchanged. A cursor retains
the captured matching view, including pending values and creations when a run
starts within a transaction. Each result carries its instance UUID and actual
concept UUID plus an owning reference to the finite, identity-keyed descriptor
graph needed to construct that actual concept, including derived concepts and
inherited definitions. Engine may deduplicate descriptors within the run;
metadata must be complete before a result escapes. Recursive schema references
are identity edges, never a traversal of arbitrary referenced instance data.

The class-schema view/stamp is explicit and separate from the matching view.
Within a transaction, classes use its starting committed schema while query
matching sees the captured pending values. A matching instance whose concept
is absent from that permitted schema carries an unavailable-metadata result
for PY-86; it is not dropped or materialized using staged schema. Memory must
retain both views and the engine-owned metadata for their permitted lifetime,
without eager collection of all instance properties or a second schema store.

The native binding exposes the carried identities and metadata through bound
ConceptInstance results. The Python object layer uses the original
ObjectHandle's canonical registry and classes. Cursor membership/metadata stay
captured, but a query does not create a sibling handle or permanently rebind
existing objects to a read-only snapshot. Subsequent attributes follow the
owning handle's normal live, fixed or transaction rules. Exact result/graph
accessor spellings are core-owned proposals; the semantics above are required.

### Commit ordering

The engine's ordinary operation/commit sequence remains unchanged:

1. Assign the transaction UUID before its first record and capture the sink's
   prior durable mark. Successful mutations give their records to the sink
   immediately; delivery does not wait for commit durability.
2. At commit, determine effective/no-op changes and the complete commit body.
   Apply through the same generation-store path used by replay, including the
   recorded decisions about intermediate or dropped writes.
3. Reserve and freeze every candidate root/descriptor/publication resource,
   including the prior durable mark and this change's own UUID. Ask the sink
   to end the transaction with its commit body and report durability. NoJournal
   completes its no-op contract with an absent prior mark.
4. On confirmed success, publish with the generation provider's nonthrowing release store; invalidate
   write leases, finish the engine transaction and release unit ownership.

No-op commits end the sink transaction as rollback, publish nothing and return
the starting local change. Building
or applying a record may fail; abandon the entire unpublished generation on
application failure rather than committing private allocation holes later.
Rollback restores the published allocation mark and exposes no created object,
new registry entry, captured effective record or changed publication.

### Rollover and heap sealing

GEN-90 through GEN-96 seal completed segments at publication. Allocation
rollover closes a frontier to further allocation while transaction-owned bytes
remain mutable and rewindable. Heap sealing provides the same logical state
and checked write refusal as mapped segments; it is not OS page protection or
durable storage. Every individual allocation uses GEN-37's advertised payload
maximum for the configured capacity and layout, accounting for provider headers,
allocation metadata and the worst supported alignment. This maximum applies
at every supported alignment; memory neither lowers it for stricter alignment
nor accepts larger requests at weaker alignment. A request above it raises
`AllocationRefused` with reason `too_large` before changing its mark, used
extents, roots or segment state, and creates no additional segment.
Memory adds no numeric or fractional size cap and does
not automatically obtain a larger segment. A large model value is supported
when its engine allocations meet that rule; many valid values can still make
one transaction span several segments. Tests force copy, rollover, revisit,
abort, reuse, too-large refusal and publication failure through the unchanged
engine and heap provider.

## Recording and replay

The default `NoJournal` performs no I/O, retains no record history and yields
the engine-defined absent journal mark. Absence of a durable sink does not
change the engine's build/apply/publish order. “Durable” for this collaborator
means its no-op contract has completed; no crash persistence is promised.

The optional `CaptureJournal` retains owned canonical Core records and each
committed change's complete commit body in memory. Its `begin(handle, attempt)`
routes by handle UUID; a custom journal can use the same routing boundary.
Capture starts with root creation and built-in
creation through the same engine path, not only subsequent user writes. The
root lifecycle unit is unnumbered; the ordinary bootstrap unit is root change
1, with the root receipt withheld until completion. The default NoJournal
still runs that numbered bootstrap while discarding its record stream.
Each successful mutation immediately adds its owned record to the attempt's
buffer. Preallocate the committed-sequence installation before the sink
reports completion; complete it without a later fallible step. A successful
commit retains that full record stream and commit body, including the body's
decisions about dropped writes. Rollback/no-op attempts do not enter replay
input. Lifecycle transactions retain their observed dependency order. Separate
attempt/failure traces support diagnostics without becoming committed records.

The capture sequence is auxiliary process memory, not a hidden store root.
NoJournal supplies the absent prior mark. A recording sink can use an opaque
logical capture position and the preceding committed transaction UUID for its
mark; it does not invent a file offset. Replay preserves the same prior-mark
semantics when byte comparison is requested. The state's own transaction UUID
identifies its change after that mark; capture cannot predict and substitute
the final endpoint before the state is built.

Replay validates/decodes canonical core records with their commit bodies,
creates fresh heap unit spaces
with the same layout configuration, and applies through the engine's single
application path. The input must include root/bootstrap and child lifecycle
records before records that use them. Preserve record order within each unit
and the captured dependency order across units. Independent-unit interleaving
must not change either unit's canonical bytes. No new UUID, clock read or
random input is consulted for replayed operations.

Do not feed captured root creation into an already bootstrapped new root.
The replay factory starts an unexposed assembly and lets replay establish the
recorded model roots and built-in concepts solely from captured records; no
second manifest bootstrap is installed. Only successfully reconstructed valid
state is returned. Model handle ancestry is an immutable direct-parent list:
empty for the root, singleton for a first-build child, same-database and
acyclic. Engine validates it; multiple-parent inheritance remains deferred.
There is no common file header or directory catalogue in this assembly.
A truncated/malformed sequence, invalid unit dependency or impossible change
transition is refused by the core/engine named reason. A resource failure
destroys the partial replay result. It is not reported as data corruption.
Replay preserves bootstrap change 1, first changing root caller change 2 and
each child's independent local 0/first change 1. There is no extra baseline
compatibility/version marker and no current-manifest repair of missing recorded
builtin operations.

### Failed and unknown sink outcomes

The supplied no-op and strong recording sinks have definite results. They do
not manufacture durable uncertainty. A custom sink can fail with I/O or an
unknown outcome through the engine contract. CORE-143 then permanently stales
the affected session and its handles: retain engine's complete base-plus-pending
read view, including pending creations/removals and previously unread values,
collections, references and schema. Other captured views retain their own
state. These reads neither assert commit success nor refresh to later state.
Every mutation, transaction operation, new handle/fixed-view open or in-place
reopen refuses with the named stale-state error. Failure cleanup releases
writer permission but never discards retained logical reads; ordinary non-I/O
validation/rollback and explicit close/fork keep their separate contracts.

The retained engine view owns safe backing independently of writable candidate
reuse. Hold the required heap generations or an engine-owned immutable retained
representation, not aliases into a rewound allocation area. The exact
representation is engine-owned and tested by reading new properties after
other sessions allocate. There is no cache-only exception for C++ or Python.

A fresh owner/session does not revive an old object. An external sink's
unknown outcome requires its owner to establish authoritative committed
records before resuming the affected unit. Other healthy sessions and
independent units retain the concurrency allowed by core; the failed session
itself remains permanently stale. `ChangeJournal` alone does
not provide a readable log, so automatic reconnect is not recovery. A caller
may replay that authoritative sequence into a new memory owner with healthy
collaborators. Its complete state and final handle-local changes must be
established before any new current view or transaction escapes (CORE-145).
Already captured and stale views remain readable. Replay construction is
private, so memory needs no filesystem rebuild protocol or directory scan.
The default NoJournal session close/reopen path simply reconnects to its
retained owner and requires no external recovery.

Per-attempt lookup follows CORE-140–142. The default/recording assembly can
retain completed and rolled-back attempt metadata in owner memory, qualified
by handle UUID and transaction UUID; numbered commits return the local change,
no-change attempts are rolled back, and lifecycle commits may be unnumbered.
A custom sink's partial/unavailable evidence stays unknown and preserves I/O
diagnostics; a retry after confirmed non-commit uses a new transaction UUID.
Recovery and outcome lookup cannot be inferred merely from identical logical
UUIDs in another owner.

## Errors, costs and platform behavior

Core retains model/state errors, `WriterBusy` and `CommitOutcomeUnknown`.
Generations retains allocation/pointer failures. Memory owns only assembly
refusals such as invalid options, exhausted resources, unusable owner and
incomplete replay construction, with stable named reasons and owned diagnostic
context. Existing lower-layer errors are preserved rather than collapsed
into `std::runtime_error`; the Python owner maps them to its contract classes.

The successful writer-guard path is constant work and allocates nothing.
Reader costs and stored-byte costs are those of the shared engine/generation
implementations. Memory adds lifetime pins and dispatch, not a query scan,
history reconstruction or eager database copy per call. Capturing records
intentionally adds memory proportional to captured payloads; disable capture
for ordinary benchmarks and report its cost separately.

Generation bytes are deterministic for the same layout, initial identities,
records and sink-mark semantics. Runtime addresses, registry container order,
session IDs, allocator capacity and lifetime counters are not serialized.
All heap allocations and all process-private indexes are destroyed when the
last database holder is released. Reclamation of individual old generations
while an owner lives remains outside the first build.

The two small entropy/process adapters are selected by CMake. The model uses
portable C++ and the providers' checked platform assumptions; its tests run on
macOS, Linux and Windows. A syntax-aware source audit checks every new header
and test for braced control flow and prohibited preprocessor conditionals,
including future inactive platform files. A passing host test is not a claim
that the other target binaries ran.

## Tests and requirement coverage

Memory owns its assembly tests and instantiates core's reusable semantic suite
with fresh construction, fresh-session, fixed-view and fault hooks. The suite
must use engine model behavior unchanged. GoogleTest covers local ownership,
record and error paths; gyldan-python separately runs core-py's conformance
and object-layer tests over this factory.

| Requirement | Design coverage | Acceptance check |
| --- | --- | --- |
| MEM-1 | Core facade; owner/session assembly; query adaptation | Run the current registered Core conformance suite, including BootstrapNumberingAndIndependentChildChanges, required listing/query results with complete metadata, distinct matching/schema views, values/history, both child modes, merges, closed units and named errors. |
| MEM-2 | Responsibility; initialization; no-op sink | Audit public include/target graph and linked symbols for files/catalog/journal/mapped; instrument creation for no file opens, OS-lock acquisition or thread starts. |
| MEM-3 | Traits and root contract | Instantiate the same engine source and public root layout used by shared; reject duplicate model-operation implementations in memory. |
| MEM-4 | Creation/bootstrap | Count allocations and initialized bytes for an empty fixture; repeat create/destroy in the test harness and record fixture cost independently of model workload. |
| MEM-5 | Owner and session lifetimes | Retain owner while closing sessions, then release all owner/session/view references and verify segment/registry/source/sink destruction; no global cache retains the database. Explicit close invalidation remains separate from ownership pins. |
| MEM-6 | NoJournal and per-unit recording | Default creates no capture but still performs root bootstrap change 1. Capture starts with unnumbered root creation and ordinary builtin bootstrap records at 1, preserves complete commit bodies and resolves each unit's sink once. Expose the ready root only after bootstrap completion; fail candidate allocation without exposing a partial root. |
| MEM-7 | Replay through engine | Capture random multi-handle runs with concurrent handle transactions and merges; replay ordered records plus commit bodies and compare the same handle UUIDs and reads at every Version. Verify built-ins derive only from the captured bootstrap at root change 1, with no second manifest initialization; preserve root caller change 2 and child local 0/first 1. Optional byte checks use identical layout/mark inputs. |
| MEM-8 | Source boundary and local aliases | A client names only memory's UuidSource/counting aliases; source-only creation works; counting traces repeat, each handle draw occurs in memory and is passed to engine, and replay draws no replacement model UUIDs. |
| MEM-9 | HeapLock name per handle | Same-storage duplicate transaction is a state error; another storage gets WriterBusy on that handle. Two handles can transact simultaneously in one or several storages; merge/failure cleanup releases acquired names. |
| MEM-10 | Pinned complete views | Concurrent writer/readers retain old fixed views and observe whole newer views; parent/child concurrent publication cannot produce a mixed ancestry cut; no reader acquires writer token or writes shared read metadata. |
| MEM-11 | Retained owner/fresh sessions | Close with an active transaction, reopen through retained owner, verify rollback/lock release and identical committed handles, children, closed marks, values, history and next local changes. |
| MEM-12 | Shared owner across storages | Open multiple sessions concurrently and observe each other's committed state while fixed views stay pinned. |
| MEM-13 | Generations SegmentSize and GEN-37 allocation fit | Omitted size equals provider default; disallowed size yields ValueError naming allowed sizes, no memory-specific cap. Force rollover with individually valid values and a large supported value; a too-large allocation leaves mark/extents/roots/segments unchanged and creates no extra segment. |
| MEM-14 | Process guard and child discard | Real fork where supported and stand-in elsewhere: every inherited operation refuses; child destruction emits no journal record/rollback and affects no parent lock; parent commits its pre-fork transaction. |
| MEM-15 | Independent owners | Several memory owners and integration with shared databases have isolated handles/locks/segments; memory's own target still links no file components. |
| MEM-16 | Lifetime-stable database membership | All sessions/handles over one owner report its UUID; simultaneous independent owners report distinct identities, including deterministic sources and replay fixtures. Resolve the source/collision handshake before claiming this case. |

Additional boundary tests are required rather than merely successful model
round trips:

- Inject failures at every owner/space/child creation, source call, record
  preparation, apply allocation and pre-publication hook. Verify publication,
  captured record count and owner registry remain mutually consistent.
- Use the smallest provider-supported segments, repeated writes after
  rollover, rollback across several segments, large supported values and reuse.
  Reject an allocation beyond the configured GEN-37 maximum with `too_large`;
  instrument the provider to verify its mark, extents, roots and segment
  inventory are unchanged. No file capability is introduced by this test.
  Verify ordinary publication and callback ordering in checked and unchecked
  heap configurations. Native seal/protection and crash-durability validation
  remain Shared/provider work and are not Memory completion gates.
- Use a fault journal that has known-failed, known-completed and unknown
  outcomes. Commit I/O/unknown outcomes retain all base-plus-pending reads,
  including unread properties/schema after later allocation. The old session
  refuses every mutation/new view/transaction/reopen; fresh authoritative
  replay exposes only complete state and never rebinds old objects. Lookup
  distinguishes committed, confirmed rolled-back and unknown attempts.
- Test source/capture services with concurrent independent units. Their
  synchronization must not introduce a database-wide transaction lock or
  block readers. Captured lifecycle order must be replayable.
- Check record delivery at each successful mutation, no-op/explicit rollback
  exclusion from replay, and state metadata containing the prior durable mark
  plus its own UUID. A sink's final endpoint must not replace that prior mark.
- Run cold-cache listing/query fixtures with base and derived actual concepts,
  recursive descriptors and repeated concept identities. Count provider calls:
  materialization uses no follow-up identification/schema reads. Stage values
  and schema separately to verify pending matching but starting-committed
  classes; retain an uncommitted-concept match with unavailable class metadata.
  After a cursor starts, mutate/commit/rollback: membership and metadata remain
  stable while existing canonical objects retain their owning handle's read
  behavior. No eager all-property gather or facade-side filtering is allowed.
- Supply the same abstract C++ client trace to memory and shared in the
  integration layer. Supply the same Python trace to pure Python reference,
  native memory and native shared factories in gyldan-python. Memory tests
  remain runnable with no native Python package or file backend installed.

## Implementation sequence and completion

1. Agree engine assembly traits, prior-mark/result-metadata APIs, memory-local source aliases,
   per-handle journals, owner identity and process-source wiring. Resolve MEM
   open decision 1 for production/source-only overloads while implementing
   deterministic collaborator fixtures without file dependencies.
2. Add the isolated target and forbidden-dependency check; implement retained
   owner/fresh sessions, one provider HeapLock name per handle and process
   guards. Verify contention, abandoned transaction cleanup and fork discard.
3. Instantiate engine's core facades and first-request root/bootstrap path,
   with generations-owned segment-size validation and owned query metadata
   carrying separate matching/class-schema views. Verify the numbered root
   bootstrap at 1 before returning the ready root, first changing caller 2,
   and child local 0/first change 1. Run the current registered Core conformance suite
   immediately; fix adaptation errors here and report provider defects to
   their owners instead of copying model code into memory.
4. Add in-memory capture and replay, including lifecycle ordering, deterministic
   bytes, immediate record delivery, no-op rollback and failure/unknown-outcome fixtures.
5. Run normal heap publication/callback ordering, configured allocation-boundary
   and concurrent pinned-view tests, retained stale reads, outcome lookup,
   independent-owner identity, allocation/resource checks and the GCI platform
   matrix. Native seal/protection, power-loss recovery and multiprocess durable
   publication qualification remain later Shared/provider gates.
6. Demonstrate the public factory and owner token with the Python binding's
   production UUID/process adapters, close/reopen behavior and cold query-result
   materialization through the canonical ObjectHandle. Keep this test in the
   consumer so memory remains independently buildable.

Completion requires all MEM acceptance checks, core conformance and agreed
provider handshakes to pass without a forbidden dependency or a second engine.
The coverage maps all MEM requirements; runtime correctness and unresolved
source/default-identity handshakes are not claimed complete by this design task.

## Design rationale and deferred scope

MEM-3 requires the same engine and structures as the shared database, using
heap segments as the provider. Immutable generations and one release
publication operation keep this repository a small assembly. Its tests must
exercise the production algorithms, including allocation-free pointer success
paths and deferred diagnostic construction, to make it a useful native test
backend.

Deterministic replay requires recorded identities and creation order; a retained
complete read view makes multiple calls agree on one state. The record-replay
and concurrent-view tests above check those properties. Related cross-component
reasoning is in the workspace
[design rationale](../../dev-docs/DESIGN_RATIONALE.md).

Running directly on gyldan-store's plain store remains deferred until that
contract owns named roots. Saving/loading a journal file remains deferred and
belongs to the shared assembly if added. Neither is a prerequisite for record
capture/replay entirely in process memory. Memory adds no reclamation,
migration system or cross-process snapshot service. Automatic larger segments
for oversized allocations remain deferred; first-build heap segments retain
their configured capacity through sealing. This does not defer transactions
spanning several segments or large values whose allocations fit GEN-37.
Engine scan queries suffice
for alpha; query indexing and a per-concept instance index remain optional for
alpha. Indexing is a near-term post-alpha priority expected for product release,
not a newly approved hard release gate. Any future index remains engine-owned
and preserves these query/result semantics in the unchanged memory assembly.

The native Python source/session adapter remains consumer-owned. The C++
owner/factory, absent-mark and platform-service interfaces are implemented as
described above. Distinguish these from validation evidence:

| Finding | Evidence, impact and disposition |
| --- | --- |
| Source and fork guard installation | Resolved by the small CMake-selected OS adapters, without Files, OS locks, file opens or background threads. Explicit UUID injection and fake process/entropy collaborators remain available; all factories install a process guard. |
| Runtime UUID versus repeatable sources | Default creation uses system entropy. Explicit deterministic sources and replay preserve chosen logical UUIDs; a caller supplying repeatable identities is responsible for their scope. Core runtime DatabaseIdentity distinguishes independent owners even when their logical UUIDs coincide; handles from those owners cannot be mixed. No process-global collision registry is introduced. |

These findings do not authorize dependency, infrastructure or requirement
changes. Plain-store support and filesystem persistence remain deferred.
