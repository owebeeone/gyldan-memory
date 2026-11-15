# gyldan-memory design

Status: 16 November 2026. Design for [REQUIREMENTS.md](REQUIREMENTS.md), not a
claim of implemented behavior. Public factory spellings below are proposals;
the required behavior and repository boundaries remain authoritative. The
shared [dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md) record
cross-repository interpretations, including the unresolved S-01 sealing gate.

## Responsibility and boundary

This repository assembles a real database in process memory from the unchanged
engine and the heap segment provider. It owns construction, lifetime,
in-process writer exclusion, assembly of collaborators, in-memory record
capture/replay and factories returning the abstract core interface. It does
not implement a second model, query evaluator, history format, schema checker,
object table, allocator or generation publication algorithm.

Direct production dependencies are gyldan-engine, gyldan-core and
gyldan-generations. Base quantities and source concepts are visible through
their public contracts; memory does not introduce a separate production
dependency on gyldan-files, gyldan-catalog, gyldan-journal or gyldan-mapped.
The engine supplies its store-assembly alias and root layout, so memory need
not import internal object-table/radix headers to reconstruct that assembly.

Tests use GoogleTest, gyldan-testing's generic test helpers and core's exported
conformance suite. Native Python parity tests belong to gyldan-python and do
not become a memory library dependency. Providers and the Python consumer are
reference-only for the implementing agent: changes to them need coordination
with their owners. When implementation is authorized, this member's headers,
tests, local build metadata and documentation are the permitted edit boundary.
This pass changes documentation only.

File persistence, cross-process readers/writers, recovery of on-disk state,
catalog discovery, process-fork hooks, OS entropy implementation and Python
binding policy are outside this repository. An ordinary memory database has
no folder, file descriptor, OS lock, background worker or boot identity.

## Public factories and consumed contracts

| Boundary | Proposed form and required meaning |
| --- | --- |
| Core client | A factory returns `std::unique_ptr<core::Storage>`; returned handles and cursors use core's abstract API. No segment type escapes through model operations. |
| Retained owner | An opaque `MemoryDatabase` owner can create fresh core storage sessions for the same heap state. Its factory accepts UUID source, journal collaborator and options. `connect()` creates a session; destroying one session does not close the model's units. |
| Convenience creation | `create(Uuids, Options)` selects engine's `NoJournal`; `create(Uuids, Journal, Options)` injects both. A named test factory may select `CountingUuidSource`. There is no counting production default. |
| Replay | `replay(records, Options)` reconstructs recorded identities without asking a source for them. A writable replay result additionally receives an explicit source for future new identities. The exact read-only/writable overload spelling is a provider handshake. |
| Engine | Public assembly traits bind heap allocation storage to the engine's copying store; engine supplies its fixed root-slot count, layout version, builtin initialization and core-interface facade templates. |
| Generations | `HeapSegments`, allocation/generation bindings, publication word, snapshot pins and a replaceable `WriterExclusion` implement the same contracts used by the shared assembly. |
| Record sink | The engine's prepared journal interface yields a candidate mark before descriptor freeze and completes the sink operation in the before-visible hook. The mark is opaque to memory. |

### UUID source boundary

The requirements' no-argument `create(Options)` is illustrative, but cannot
silently select the counting test source or import files to obtain production
entropy. BASE-24 places the OS implementation in files, while MEM-2 keeps the
memory target independent of that layer. The design therefore requires an
injected source at the production factory boundary. A caller can supply an
appropriate production source without changing this member's include/link
dependencies. Memory does not call `random_device`, seed a private PRNG or
install a global source registry.

For the native Python factory, the binding owner supplies an adapter over
Python's standard-library `uuid.uuid4`, as coordinated with gyldan-python.
That adapter owns its interpreter/GIL behavior; it invokes no memory backend
worker because this backend starts none. The engine calls a source while
building logical records, never during replay or inside the allocation-free
publication step. Source failure is a pre-publication failure. Fixed builtin
UUIDs come from core's manifest rather than consuming the source.

The source is not assumed thread-safe. A database may have writers in separate
units, so the assembly must either receive a source that supports concurrent
calls or serialize only source access through a small process-local service.
Its critical section must not encompass model operations, publication, user
callbacks or a wait for the interpreter. A binding-owned Python callback
handles its own GIL serialization; do not hold a native blocking mutex while
calling it. A source's exact invocation order under concurrent independent
writers need not be deterministic; replay uses the UUIDs already recorded.
Deterministic fixtures use one prescribed command/source sequence.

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

Core's model-level close is different: closing a unit is an engine-recorded
event that refuses further writes to that unit while preserving readable
history. Closing or destroying a client session does not issue that event.
The opaque owner cannot bypass a unit's closed state or a write-poisoned
backend to manufacture an apparently healthy session.

## Internal structure

All assembly components are header templates/inline facades, consistent with
the stated [C++ standards](../../dev-docs/CPP_CODING_STANDARDS.md).

| Proposed header | Responsibility |
| --- | --- |
| `memory/options.h` | Typed heap segment configuration and validation against the selected generation/engine layout. |
| `memory/exclusion.h` | Per-unit nonblocking writer ownership token and deterministic merge acquisition. |
| `memory/database.h` | Opaque owner, unit registry, engine facade construction, session lifetime and creation entry points. |
| `memory/traits.h` | One binding of engine assembly traits to heap space, source and record sink; no reimplementation of structures. |
| `memory/records.h` | Optional in-memory recording sink, owning captured sequence and replay orchestration. |
| `memory/conformance.h` | Test factory/fault hooks over this assembly, with production methods kept free of test-only APIs. |

An engine-owned public `LayoutConfig` identifies the canonical root schema and
required root-slot count; the first design uses one engine roots-holder slot.
Memory passes this configuration to generations. It does not assign meanings
to additional root slots or mirror engine root fields in its own struct.

The unit registry is process-private assembly metadata keyed by stable unit
identity. It holds one heap space, publication word and exclusion token per
independently written unit. Capacity needed to add a child is prepared before
the parent publishes the engine's child-creation record. Readers acquire a
stable immutable registry view or stable owner objects, never a reference into
a vector that a concurrent writer can relocate. The registry does not decide
which children exist; the engine's published state is authoritative.

## Creation and bootstrap

1. Validate typed options, including alignment, body capacity, representable
   segment range and sufficient room for the selected header/root layout.
   Reject invalid configuration before exposing a storage or mutating a sink.
2. Allocate the owner and initial root unit's heap space. Generations creates
   its initial valid descriptor and publication state; memory does not invent
   a special null-publication interval.
3. Use engine's bootstrap path and core's fixed manifest to create the named
   root and builtin model state. Root/instance/transaction identities are
   recorded as defined by core. Bootstrap is an engine operation, not memory's
   private inserts into model tables.
4. Complete any configured recording hook and publish through the normal
   generation path. Only then return a usable owner/session. If any previous
   step fails, local ownership destroys the partial state and nothing escapes.

The first root's name and bootstrap manifest come from core/engine's shared
factory contract. `Storage::get_handle(name)` remains lookup-only; memory does
not make unknown roots as a side effect of a read. Required root creation uses
the explicit engine operation.

An empty database allocates only its owner, fixed bootstrap metadata and the
small number of whole heap segments needed for that metadata. It performs no
history scan, filesystem check, worker startup or deferred initialization on
the first ordinary read. The default segment-size profile is a named local
choice validated by creation-allocation counts and repeated test-fixture
timing; no unmeasured latency promise is inserted here. Exact layout-byte
comparison with another backend uses identical explicit options and layout.

## Writer ownership, reading and publication

MEM-9's “one writer” follows the coordinated unit scope of CORE-10, ENG-42 and
SHR-60..64. Each unit has an atomic ownership state outside sealed segments.
A begin attempts one nonblocking acquire transition; failure immediately
raises core's `WriterBusy`. A successful RAII token supplies generations'
writer-exclusion concept and is released only after commit/abandon completes.
Creating a database initializes this state but acquires no writer lock from
another component. No OS locking or hidden wait is used.

A client session may reject nested transactions as core specifies, but two
sessions writing different units can progress independently. The shared
engine is told when writer ownership is held; it never acquires this guard
itself. Full/selected merges acquire the participating unit tokens in the
same stable UUID order as the shared backend. If any acquire refuses, release
all tokens already taken and expose no staged merge effect.

Once ownership is held, begin captures the latest target generation and the
complete ancestor `ReadVersion`. An overlay parent may commit while the child
transaction is open; the transaction continues to use its captured ancestry.
The engine owns that policy and all read-your-writes behavior.

Live reads ask the engine to capture one view per operation. A fixed handle
retains the complete validated ancestry view; history uses the core-defined
unit-local change coordinate or unit-qualified history position. Memory
supplies immutable descriptor lifetime and acquire publication loads, not a
second implementation of the double-collect algorithm. Readers take no unit
writer token, update no publication metadata and never block a writer.

The engine's ordinary commit sequence remains unchanged:

1. Build the complete logical record and determine effective/no-op changes.
2. Prepare sink output/mark and apply the record through the generation store.
   The engine reserves every descriptor/root/publication resource before the
   before-visible hook. It embeds the prepared mark without a later mutation.
3. Complete the sink hook, or establish the absent mark for `NoJournal`.
4. Publish with the generation provider's nonthrowing release store; invalidate
   write leases, finish the engine transaction and release unit ownership.

No-op commits publish nothing and return the starting local change. Building
or applying a record may fail; abandon the entire unpublished generation on
application failure rather than committing private allocation holes later.
Rollback restores the published allocation mark and exposes no created object,
new registry entry, captured effective record or changed publication.

### Rollover and heap sealing

Use generations' conditional S-01 baseline: allocation rollover closes a
frontier to further allocation, transaction-owned bytes remain writable until
finalization, and completed segments become immutable when the new generation
publishes. Heap sealing records the equivalent logical state and checked
write refusal; it is not OS page protection or durable storage.

The literal GEN-90/91 immediate-seal rule conflicts with revisiting an object's
same writable copy later in a multi-segment transaction and with abort reuse.
This repository cannot solve that by replacing the engine, suppressing checks,
arbitrarily limiting transaction size or silently giving memory different
semantics. Its standalone assembly can be implemented against the coordinated
proposal, but complete provider compliance remains gated on that requirement
resolution. Tests must force copy, rollover, revisit, abort and retry.

## Recording and replay

The default `NoJournal` performs no I/O, retains no record history and yields
the engine-defined absent journal mark. Absence of a durable sink does not
change the engine's build/apply/publish order. “Durable” for this collaborator
means its no-op contract has completed; no crash persistence is promised.

The optional `RecordingJournal` retains owned canonical core record bytes in
memory. It preallocates a candidate append before the before-visible hook;
installation after successful preparation is nonthrowing. It records only
completed effective changes, including lifecycle operations in their observed
order, and makes the sequence available as an owning value. A failed or
abandoned attempt contributes no committed record. Test observers may keep
separate attempt/failure traces, which are not replay input.

The capture sequence is auxiliary process memory, not a hidden store root.
For the no-durable-journal capture mode the canonical engine mark remains
absent, as in `NoJournal`, so adding a recording observer does not change
segment bytes. A custom journal with meaningful marks must provide the same
mark semantics during replay if byte comparison is requested. The engine owns
that mark contract; memory does not reinterpret a file offset as a counter.

Replay validates/decodes canonical core records, creates fresh heap unit spaces
with the same layout configuration, and applies through the engine's single
application path. The input must include root/bootstrap and child lifecycle
records before records that use them. Preserve record order within each unit
and the captured dependency order across units. Independent-unit interleaving
must not change either unit's canonical bytes. No new UUID, clock read or
random input is consulted for replayed operations.

Do not feed captured root creation into an already bootstrapped new root.
The replay factory starts an unexposed assembly and lets replay establish the
recorded model roots; only successfully reconstructed valid state is returned.
A truncated/malformed sequence, invalid unit dependency or impossible change
transition is refused by the core/engine named reason. A resource failure
destroys the partial replay result. It is not reported as data corruption.

### Failed and unknown sink outcomes

The provided no-op and strong in-memory recording sinks have definite results.
They do not manufacture an unknown durable outcome. A user-supplied journal
can report one through the engine contract: no new generation is published,
and the affected storage session/backend is write-poisoned exactly as core
requires. A normal rollback does not clear that state.

Opening another session over the same owner is not recovery. To resume after
an unknown external sink outcome, its owner must establish the authoritative
completed-record sequence, replay it into a fresh memory owner, and provide a
healthy sink/source for new work. If a custom sink offers a recovery capability,
the assembly may wrap that capability explicitly; `ChangeJournal` alone does
not imply a readable log. The default Python memory factory uses `NoJournal`,
so ordinary session close/reopen does not require this external recovery path.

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

The library needs no platform-selected OS source. It uses portable C++ atomics
and the providers' checked platform assumptions, and its tests still run on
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
| MEM-1 | Core facade; owner/session assembly | Run the complete core conformance suite, including values, history, both child modes, queries, merges, closed units and named errors. |
| MEM-2 | Responsibility; initialization; no-op sink | Audit public include/target graph and linked symbols for files/catalog/journal/mapped; instrument creation for no file opens, OS-lock acquisition or thread starts. |
| MEM-3 | Traits and root contract | Instantiate the same engine source and public root layout used by shared; reject duplicate model-operation implementations in memory. |
| MEM-4 | Creation/bootstrap | Count allocations and initialized bytes for an empty fixture; repeat create/destroy in the test harness and record fixture cost independently of model workload. |
| MEM-5 | Owner and session lifetimes | Drop storage while a fixed handle/cursor remains, confirm valid reads, then release final holder and verify every segment/registry/source/sink owner is destroyed; repeated cycles leak nothing. |
| MEM-6 | NoJournal and RecordingJournal | Default creates no capture; captured records are owned, ordered and unchanged by later commits; fail each candidate allocation and prove no committed record or generation appears. |
| MEM-7 | Replay through engine | Replay long seeded cross-unit commands, compare every observable state/change/error and canonical unit segment bytes; repeat with relocated heap addresses, absent hints and different container capacity. |
| MEM-8 | Required source injection | Counting sources reproduce prescribed sequential runs; a source failure leaves no publication; replay never calls the source; production factory cannot accidentally select counting fallback. |
| MEM-9 | Per-unit exclusion | Second session writing the same unit immediately gets WriterBusy; independent-unit writers succeed; two-unit merge refusal releases already acquired tokens; exception paths release ownership. |
| MEM-10 | Pinned complete views | Concurrent writer/readers retain old fixed views and observe whole newer views; parent/child concurrent publication cannot produce a mixed ancestry cut; no reader acquires writer token or writes shared read metadata. |

Additional boundary tests are required rather than merely successful model
round trips:

- Inject failures at every owner/space/child creation, source call, record
  preparation, apply allocation and pre-publication hook. Verify publication,
  captured record count and owner registry remain mutually consistent.
- Force tiny segments, same-transaction repeated writes after rollover,
  rollback across several segments and reuse. Mark the S-01 case as an
  integration acceptance gate, not an expected-failure waiver.
- Use a fault journal that has known-failed, known-completed and unknown
  outcomes. Unknown refuses all later writes and reconnect cannot clear it;
  authoritative replay into a fresh owner restores exactly known records.
- Test source/capture services with concurrent independent units. Their
  synchronization must not introduce a database-wide transaction lock or
  block readers. Captured lifecycle order must be replayable.
- Supply the same abstract C++ client trace to memory and shared in the
  integration layer. Supply the same Python trace to pure Python reference,
  native memory and native shared factories in gyldan-python. Memory tests
  remain runnable with no native Python package or file backend installed.

## Implementation sequence and completion

1. Agree the engine assembly traits, layout configuration, prepared mark and
   source-injection signatures; add the isolated header-only target and the
   forbidden-dependency build check.
2. Implement owner/session lifetime and per-unit exclusion over the provider's
   heap spaces. Validate failure cleanup, fixed-view lifetime and independent
   unit contention before exposing model operations.
3. Instantiate engine's core facades and bootstrap path. Run core conformance
   immediately; fix adaptation errors here and report provider defects to
   their owners instead of copying model code into memory.
4. Add in-memory capture and replay, including lifecycle ordering, deterministic
   bytes, no-op records and failure/unknown-outcome fixtures.
5. Resolve and pass the rollover/sealing integration gate, then run concurrent
   pinned-view tests, allocation/resource checks and the three-platform suite.
6. Demonstrate the public factory and owner token with the Python binding's
   production UUID adapter and close/reopen behavior. Keep this test in the
   consumer so memory remains independently buildable.

Completion requires all MEM acceptance checks, core conformance and agreed
provider handshakes to pass without a forbidden dependency or a second engine.
Documentation coverage is complete here; runtime correctness and S-01 provider
compliance are not claimed by this design task.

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
capture/replay entirely in process memory. Memory adds no reclamation, query
index, migration system or cross-process snapshot service.

Remaining bounded handshakes are the exact public owner/factory spelling,
the engine's root/layout and absent-mark APIs, and the Python source/session
adapter. The substantive unresolved requirement question is S-01. Those
questions do not authorize changes to external dependencies or requirements
by this member's implementation agent.
