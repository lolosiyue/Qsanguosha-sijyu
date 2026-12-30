# RoomThread cascade break

RoomThread bounds synchronous V1 and V2 event dispatch. A limit cancels the
runaway cascade with `TriggerCascadeBreak`, rather than ending the room or
requesting a turn change. Completed effects remain committed. Unexecuted
effects in that cascade are discarded after native cleanup, and the owning
operation returns so the remaining turn can continue.

For example, `draw A -> judge B -> draw C -> judge D -> ...` unwinds to the
initial draw A operation. Nested draws and judgements do not independently
consume cancellation. `judge()` never returns a fabricated successful result
from an interrupted judgement. Native TurnStart and phase drivers have separate
recovery ownership, since TurnStart encloses the whole turn.

## Opening hand and turn notifications

20P, 50P, 100P and 1000P share registration metadata and ordered seat
bonuses on bounded native broadcasts during GameReady and TurnStart.
The same table, roster, state and skill version checks apply to all four.
20P, 50P and 100P retain their full event, priority, record and candidate
charges. The shared charges described below apply only to 1000P.

In 50P, 100P and 1000P, RoomThread divides presentation delays by 1,000
and rounds down to whole milliseconds. Stop, surrender and termination
checks still run. Request deadlines and AI settings are unchanged. Headless
games already omit these sleeps.

For repeated CardsMoveOneTime deliveries with a stable registration table,
these three modes fold the hand-limit display update into the existing
full UI refresh before a client request or at the outer event boundary.
The first seat and split-move path keep their immediate refresh. All rules
queries still compute the current hand limit. An inherited empty record
needs no instance context, but full-charge walks still count its holders.

In a 1000P room the first `InitialHandCards` batch can deliver 1,000 moves
to 1,000 seats before the transfer and again after it. For this bounded
batch under the root `GameReady`, each move's first seat pays for the event
and normal skill scans. Further seats pay one delivery step apiece. This
accounting applies once per room for each of `BeforeCardsMove` and
`CardsMoveOneTime`, to at most 1,000 draw-to-hand moves in each pass.

Other native moves under the same 1000P startup root (including draws
by skills) pay one event per seat. Their first seat pays for the scan.
Each further seat on that unsplit move pays one delivery step. The scan
sharing ends on a split, on a change of cascade, on entry to settlement
or on return from that broadcast. Each broadcast is limited to 1,000
seats for this accounting.

The room owns one registration row per trigger definition. Both the main
table and its ordered V2 subsequence point to that row. Registrations are
append-only and the addresses survive a nested insertion. The first
successful delivery in a fixed seat walk records the table revision and
size. A stopped delivery, insertion or reorder ends reuse of that scan.
A change of cascade or entry to settlement returns the walk to ordinary
dispatch.

Each selection takes a value snapshot of the ordered V2 pointers, then
checks current flags and priorities. The record pass, candidate pass and
retries keep that selection. A later priority group takes a new snapshot
and sees any registrations made by earlier callbacks. Each dispatch tracks
visited definitions by room-local registration number. Reordering preserves
membership and nested dispatches start with independent sets.
The move and its observer stages keep separate, versioned seat bonuses.
Each active dispatch has its own reusable selection and visit storage.
It retains its slot through deferred work, even after the event has been
popped. Normal return, cancellation and exception unwinding clear both
collections before the next dispatch can use the slot.

The native opening DrawNCards, AfterDrawNCards and GameStart loops and
each move batch use these same registration rows. Each retains an event
entry per seat. Direct V2 EventSkillInvoking and EventSkillEffectFinished
observers have separate snapshots per definition and stage within the
walk. They can reuse the initial scan once per seat. Additional invocations
at that seat, nested descendants and direct trigger calls pay normal costs.
All these walks are bounded by the original roster and at most 1,000
deliveries. A cache hit pays a delivery step. Retry, expansion, effect,
depth, context and settlement limits are unchanged.

On a child event without a shared scan under this root the priority pass charges every authored
definition before reading its priority. When that pass visited the full
table and its revision is unchanged, the charge also covers the ordinary
V2 snapshot's first record and candidate scans and its duplicate entries
in the legacy loop. A changed table restores normal legacy accounting.
The first visit to each priority group and each legacy callback still
pays a step. Group members already charged during sorting can reuse it
for the first V2 scan while the table stays unchanged. Repeated seats can skip holder lookups for rejected
records. Every seat still enters the depth guard and runs live callbacks in
order. Retries, context expansion and effects retain their own steps.
Settlement retains the original counters.

In a 1000P TurnStart, including an extra turn, the same bounded registration
scan applies to BeforeCardsMoveBatch, PreCardsMoveBatch, CardsMoveBatch,
BeforeCardsMove and CardsMoveOneTime. Each batch or typed move starts a
separate walk. Every seat pays an event, even on a cache hit. A split or
equipment provenance that requires per-part processing ends the typed walk.
For MarkChange and MarkChanged raised directly by a CardsMoveOneTime
delivery and their direct EventSkillInvoking and EventSkillEffectFinished
observers, the priority pass also covers duplicate visits in the same event
while its table revision matches. Each mark and each observer runs a fresh
priority pass. Mark values, nested effects and observer replies remain live.

During GameReady and TurnStart in 1000P, the native CardUsed loop can
notify up to 1,000 seats through TargetConfirmed. The first seat and actual
targets pay normal scan costs. Subsequent observers share the scan only
while the table revision and cascade remain stable. Every seat pays an
event and retains depth checks. Target membership is reread from the
current use after each callback. Direct triggers do not enter this path.

Zhijue checks the current draw-pile top before resetting its tip mark.
Repeated notifications with the same top no longer dispatch a reset and
restore pair. A changed top still runs the reset callbacks and reads the
pile again afterwards. The step limit and seat delivery order are unchanged.

During repeated seat delivery the dispatcher skips inherited empty native
record methods once the base implementation has been observed. An independent
collector still runs before an empty trigger list can be skipped. No result
of a custom callback is memoized. Detailed tracing retains the original walks.

In 50P, 100P and 1000P, set `QSAN_OPENING_MOVE_PROFILE=1` to sample one
rotating notification seat per opening move. `OPENING_MOVE_PROFILE` reports elapsed milliseconds, cumulative
guard counts and the eight largest cumulative sampled times per pass in
microseconds. These are inclusive timings. The sample can include nested
work and cannot be summed to measure elapsed time.

The optional OPENING_MOVE_PHASES line splits the sampled seats by dispatch
stage. Selection counts cover the whole root batch before cost, including
declines. OPENING_EVENT_STEPS counts charged steps by event under GameReady.
OPENING_AFTER_DRAW counts returns from the outer draw loop. A nested move
can report its own CardsMoveBatch before the initial batch completes, so
verify the actual AfterDrawNCards receipts as well as the outer loop.

For the stock bootstrap, OPENING_COMMIT reports distinct recipient,
submission, physical ID, ownership and exact hand counts immediately
after committing the root draw. This check precedes all post-move skills.
OPENING_GAME_START counts returned seat notifications. OPENING_READY_RETURNED,
OPENING_TURN_BEGIN, OPENING_PLAY_BEGIN, OPENING_ACTIVATE, OPENING_USE_RETURNED,
OPENING_PLAY_END and OPENING_TURN_RETURNED track the ordinary game driver.
These counters contain no hand IDs or AI decisions. Check for a cascade
break before interpreting any later progress marker.

For headless comparisons, `QSAN_OPENING_MOVE_PROFILE=2` also streams the
resolution journal through SHA-256 after the opening transfer, on return
from GameReady and on the first return from TurnStart. `OPENING_HISTORY`
includes the stage, snapshot completeness, byte count, digest and elapsed
verification time. An active event can make a snapshot incomplete. Compare
the same stage and coverage on both builds, including any active event IDs.
Use level 1 for timing alone. Hashing large journals can take appreciable time.

Lua's `toMoveOneTime()` returns a separately owned copy of the current move.
Only `setValue()` publishes the edited move to later callbacks. The generated
binding constructs the copy directly in its final allocation.
A Lua interceptor can call `moveMayLeaveOrEnter(fromPlace, toPlace)`
on the current QVariant before copying it. A false result rules out both
a departure from that place and arrival at the destination. Other payload
types return true. The check never returns a pointer or persists a result
across seats. The interceptor still runs with its original timing.

A V2 trigger may declare `triggerable_filter.room_tag` when an invalid
room tag always excludes the trigger. Its live value is checked before
flag lookups. Lua still interprets an empty list or a false value. Player
tag existence queries use the requested roster and an invalidation bucket
for the exact key. A hit says nothing about the stored value.

A single typed move can pass directly
to the next seat. A split is expanded before the next seat runs, an empty
move stops delivery, and equipment receipts are rebuilt from native sources.

## Skill ownership during dispatch

Sorting, V1 activation and V2 recording share an index of seats and ordered
instance IDs for the current roster and skill generation. The index includes
dead seats for these operations. V1 pins attached sources at callback entry
after reading the live lifecycle flag. V2 takes each holder's IDs in turn.
If a callback changes ownership or renames the skill, the remaining seats of
that dispatch are checked directly in the original order. Nested dispatches
take their own snapshots. These lookups do not consume or waive dispatch
steps, and no callback result is reused.

Native skills whose per-instance record immediately returns when
`ctx.owner != target` can set `m_recordAtOwnerSeat`. The dispatcher still
visits and charges holders according to the current walk. It can omit
source resolution and context construction on a nonmatching seat.
The event-wide record, selectors, costs and effects keep their normal scope.

Within a repeated seat notification, V1 remembers which skill names had
no attached instance in the ordered roster. Any change of roster or skill
generation clears that set. When an attached instance exists the dispatcher
reads its live opt-in flag on each visit. A private skill scope that never
published a frame has no resolution ID to remove. Its history entry and
callback still complete independently.

With an unchanged seat buffer, consecutive ownership changes attributed to
one player on this thread can update just that player's ordered instance IDs.
A gap in that history, a different holder, a bulk restore or a roster change
requires a fresh index. Suspended dispatches keep their original snapshot.
A reverse index maps each holder to the seats and names it last owned.
An incremental update checks only these names and the current instances.
Tags that persist after skill loss use a separate lookup. For example,
Jinglve indexes valid `Sishi` keys in room order, including dead seats,
and rereads their card lists. Key membership changes, bulk tag replacement
and roster changes invalidate the lookup.

Passive card limits that require a named local skill can query the living
owner index in sibling order. They must preserve the original self exclusion
and recheck validity, flags, zones, marks and history at the point of use.
A tag or mark that survives skill loss cannot use this ownership shortcut.
Hand and equipment membership compare physical IDs in the same visible
collections as the list APIs, including when a virtual card is queried.

A global Lua record that initializes its package before comparing the holder
and event target can declare record_filter.owner_target_after with the name
of the room tag that confirms initialization. Until it is set, all holders
run. Afterwards only a mismatched object name can exclude a record. The
engine rechecks the tag and names for each instance and still charges the
normal steps. Targetless calls continue through the original record path.

Only a repeated delivery that already shares its owner scan can seek
directly to a uniquely named target in a large holder list. It uses the
original ordered instance IDs. If a callback changes names, ownership
or the initialization condition, the walk resumes at the next seat.
The ordinary charged walks in 50P and 100P keep their full accounting.
A native event-wide record may restrict the missing-owner check to one
timing via `m_ownerRecordTiming`. Other timings retain their instance pass.

Every sort reads the live priority of each skill. The seat bonus uses the
same room revision and skill generation as the ownership lookup, plus the
ordered roster. Detailed profiling and loss handling still walk the owners.
Repeated deliveries can read those same seat bonuses by position while the
definition version, skill order, roster, ownership and board revision match.
The dispatcher rechecks the versions after each live priority callback.
If a nested callback changes the table, both lists are checked again.
Only a bonus from an empty owner list can survive a board revision change
while the other keys match. Any holder, including one whose skill is
currently invalid, requires the usual live check on the new revision.

First-mark queries store hits and misses separately for positive and
nonzero values in the exact seat order. The living-seat query tracks its
own roster. Crossing either membership boundary advances a version for
the mark's hash bucket before callbacks. A collision triggers another
scan. Replacing the marks map invalidates all buckets.

For large identity events, the isolated AI projects public seat names
once per public board in action order, room order and living-seat order.
Each recipient gets fresh Lua tables. Policy queries still start with the
viewer and visit the remaining seats in order. Ambiguous names use the
original viewer-first projection. Living lords follow the same viewer-first
order for distance queries. Intention validation checks the full set of
names, including dead seats, after verifying the entire result array's
shape. Private data, relations, objectives and event decisions stay
specific to the viewer.

During V2 order selection, each candidate supplies its decision maker once
per selection pass. The earliest seat in action order chooses from its own
candidates in their original order. The selector must be read-only. The
dispatcher checks the decision maker again when resolving the choice.

## Settlement exhaustion policy

The first recovery continuation receives one fixed settlement allowance under
its original cancelled cascade owner. All retained dying/death frames, new
continuation contexts and native rescue retries share those counters. Resetting
a local dispatch budget or changing callback identities cannot reset that
allowance. Ordinary original rescue and conversion remain available until it
is exhausted.

The user selected forced death for an unfinished dying decision at exhaustion.
After the offending callback unwinds and any canonical physical commit finishes,
the current original victim is killed through the existing native mode/death
flow only if alive, still at HP zero or below, still dying, and unresolved.
Remaining optional rescue/death callbacks in that cascade are cut. Native seat,
role, victory and burial work completes; the owning operation then returns so
the room continues, unless ordinary victory ends the game. Already dead,
recovered and completed death-prevention victims are not killed again, and
unrelated players are not selected by a room-wide HP-zero scan. An already
started original death cursor completes its remaining native work once.

This fallback deliberately ends remaining rescue eligibility only at the total
settlement ceiling. It is a gameplay policy for runaway exhaustion, not a claim
that interrupted arbitrary skill mutations can be rolled back.

## Configuration

Settings are read once when each RoomThread is constructed.

| Setting | Default | Meaning |
| --- | ---: | --- |
| `RoomThreadTriggerGuardEnabled` | `true` | Enable dispatch ceilings. |
| `RoomThreadTriggerMaxDepth` | `64` | Active guarded dispatch/scope depth; clamped to 512. |
| `RoomThreadTriggerMaxEvents` | `1000000` | Event entries within one cascade. |
| `RoomThreadTriggerMaxSteps` | `10000000` | Dispatch scan, retry and expansion steps. |
| `RoomThreadTriggerMaxContexts` | `65536` | V2 contexts materialized in one dispatch scan. |
| `RoomThreadTriggerMaxSettlementEvents` | `1000000` | Total recovery event entries under the original cancelled owner. |
| `RoomThreadTriggerMaxSettlementSteps` | `10000000` | Total recovery dispatch, native stage and rescue-retry work under that owner. |

Zero, negative and invalid numeric limits use the defaults. Disabling the
guard removes its ceilings; it does not revoke cancellation already in
progress. Raising the depth above the platform's native/Lua stack capacity
can exhaust that stack before the configured ceiling. Default depth 64 is
verified by the focused Linux Lua recursion fixture; other platforms need
their own validation.

There is no wall-clock watchdog. Human prompts, pauses and network waits do
not consume a time allowance. The high defaults accommodate large rooms and
long legitimate chains. They bound dispatch work, not elapsed seconds or
arbitrary allocations performed inside a callback. Repeated identical event
names are not treated as proof of a loop: legitimate state changes can produce
the same event repeatedly.

## Recovery contracts

`RoomThread::CascadeScope` establishes a recoverable logical operation or
joins an existing one. Nested judge and deck-reservation scopes join their
owner. Root draws, card use, damage and movement APIs catch only their own
cancellation receipt after child scopes unwind. A completed child operation
promotes outstanding resource/deferred receipts to its enclosing cascade.
Author callbacks also retain an ambient cumulative budget, so a shallow loop
that repeatedly starts and finishes draws cannot reset every allowance.

Native cleanup preserves already committed card moves, costs and HP changes.
Uncommitted draw reservations return to their original end/order. Abandoned
cascade-owned judgement/table cards are discarded, including held
`throw_card=false` judgement cards awaiting an unexecuted award. Cards already
awarded or moved into a stable zone remain there. Cleanup tracks physical
receipts rather than trusting a mutable JudgeStruct pointer.

`NativeCommitScope` and `invokeStructuralCallback()` unwind an offending
equipment/filter callback, then finish the canonical physical move without
more optional dispatch. Cancellation remains latched until the caller's
checkpoint after commit. Interrupted equipment slot choices re-read physical
owner/place/slot state and finish only remaining overflow in stable native
order, preserving any award committed during the choice. `MandatoryCleanupScope` suppresses optional skills,
deferred work and author-backed presentation while structural cleanup runs.
Only registered native GameRule handling for GameOverJudge and BuryVictim is
routed through this suppression boundary.

Committed HP at or below zero continues through the existing `enterDying`,
GameRule AskForPeaches/AskForPeachesDone, `askForSinglePeach` and `useCard` flow.
Normal validation, virtual/view-as conversion and rescue skills remain available.
There is no separate emergency rescue algorithm or physical-card restriction.
The cancelled ancestor stays latched while original native stages continue; an
interrupted stage advances its existing observer/rescuer cursor instead of replaying
completed stages. If a physical move must finish first, that original cursor is
retained until its canonical checkpoint. Genuine victory reached by original
death settlement follows normal game completion; the guard does not manufacture
a room-abort result.

Only interrupted authoritative HP commits are candidates for unfinished native
dying settlement. An unrelated cancellation does not re-enter a previously
completed HP-zero death-prevention result. Original cursors retain observer/saver
position, cause-card lifetime and history attribution across physical commits.

Quarantine records actual causal callback identities under the original cancelled
owner. V1 and V2 query/dispatch identities include the definition, callback site,
event and target. A V2 callback captures the source, activation, equipment,
owner name and instance at entry. Cancellation encodes these frozen values
with the original length prefixes even if the callback has since changed the
context. Collecting a choice consults the same two quarantine sites without
pushing a callback frame. Equipment callback identity includes its card
lifetime generation. Exact failed activations are discarded; healthy sibling
sources and ordinary conversion/rescue callbacks remain eligible. The quarantine
is retired with its original owner and never inferred from repeated event names
or the diagnostic ring.

Cancelled cascade-owned summon, anytime and pending reveal work is removed.
Unrelated prior/network requests and committed visibility changes are
preserved. Consumed or cancelled anytime requests receive their native completion
acknowledgement, allowing later requests in the continuing room. Interrupted TurnBroken cleanup retries share one bounded iterative
budget. If that cleanup itself runs away, mandatory cleanup finishes the
already requested turn boundary before the existing mode driver resumes;
ordinary cancellation does not introduce TurnBroken.

## Lua transport and diagnostics

The vendored Lua VM uses C setjmp protection. A foreign C++ exception must not
escape a protected callback before Lua restores its error/call bookkeeping.
The optional per-VM host bridge catches it inside `luaD_rawrunprotected`, lets
normal Lua error cleanup restore the VM, and transports the exception back to
`LuaRuntime::protectedCall`. Protected-call completion and coroutine recovery
also propagate pending cancellation, so author `pcall`/`xpcall` retry loops
cannot consume it. The caller stack is restored before C++ propagation, and
the same game VM remains usable afterward.

On the first limit in a cascade, `ROOMTHREAD_CASCADE_BREAK` emits a server-only
JSON diagnostic with room/cascade ID, numeric event and phase, bounded player
and skill names, configured ceilings, counters, and the latest 32 entries.
The separate `callers` array lists up to 32 active registered trigger sites
in call order. Its entries omit instance sources and mark values. The final
scan entry alone cannot identify the origin of a nested event.
`ROOMTHREAD_SETTLEMENT_LIMIT` reports the original owner and cumulative recovery
counters once at exhaustion; `ROOMTHREAD_SETTLEMENT_FORCED_DEATH` records only
the affected room, victim and phase when the fallback actually kills. These
diagnostics contain no event payload, private hand/card identities, roles or hidden
general names, and are not sent to other players. Successful dispatch adds
bounded counter/ring bookkeeping and callback scope overhead; no wall-time
performance improvement or numerical overhead claim is implied.

The guard is cooperative. It cannot preempt a Lua/native function's own
infinite loop if that function never re-enters a guarded operation. It cannot
automatically identify or roll back arbitrary author-owned temporary tags,
marks, external side effects or heap allocations whose cleanup was written
after the interrupted call. Such skills still need their own cancellation-safe
cleanup. This is a bounded event-cascade mechanism, not general hang protection.

Focused temporary fixtures cover native direct/mutual recursion, shallow
redispatch and repeated-root resets, V2 retries/context expansion, ordinary
exception cleanup, TurnBroken retry cleanup, disabled/invalid settings, a
50-seat 50,000-event chain, another live room, and reusable Lua after recursive
and protected-call cancellation. Native lifecycle fixtures exercise Draw/Judge,
reservation conservation, preserved awards and committed draws, physical move
commit, deferred work, original virtual/skill rescue, and rescue/death. Settlement
ceiling cases check current-victim death, same-room continuation, recovered and
completed HP-zero prevention, and completion of already-started death without
a second kill. These are short synthetic fixtures,
not a concurrent-network stress test or a complete 50-player match.
