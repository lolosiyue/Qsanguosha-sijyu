# External agents: game participation

This directory contains only runtime modules and their usage instructions.

- `providers.py`: provider requests, response validation, durable budget ledger
- `game_client.py`: native transport and seat-visible game decisions
- `hybrid50.py`: legal-option construction and local/JEV routing for 50 seats
- `room_hybrid_worker.py`: room-owned JEV process used by the game UI
- `staged50.py`: bounded hierarchy over complete native tickets
- `playbook50.py` and `playbooks/`: data-driven character preferences and their shared material valuation
- `persona.md`: the shared playing style for all AI seats in personality mode
- `persona.py`: converts native decisions into JEV choices and reconstructs the selected native answer

## Use one personality for all AI seats

In native or QML server setup, enable AI and select **JEV personality for AI seats
(max $0.10 per game)**. Start a new room with robot seats. This option also works
outside 50-player mode and takes precedence when both JEV options are selected.
Set `TYPESAFE_API_KEY` in the server environment and run from a checkout with
Python 3. HTTPS uses the system's normal proxy configuration.

Edit **`tools/external_agents/persona.md`** to change how every AI seat plays.
An LLM or a human can author the file in plain UTF-8 Markdown. Describe how to
weigh competing goals, decide whom to support, retain resources and take risks.
For example, ask the AI to keep its last usable rescue card when an ally is
vulnerable, and say when securing a win takes priority. Every room reads the
document once at startup. Starting a new room picks up edits. Adding a general
whose decisions use existing native contracts requires no personality entry.

For instance, the example personality asks how much the last rescue material
is worth. Huatuo's visible skill can give a red card that value, whereas Guan
Yu's visible conversion gives the same card an attack use. Both receive the
same document. For Xunyou, the native Qice skill supplies the whole hand as the
cost of every legal declared trick. The engine and JEV adapter use that same
cost declaration. Which trick to choose is left to the shared personality.

For each decision, JEV receives the complete document, that seat's view, relevant
translated descriptions and legal options. The native server validates the chosen
answer against the current request before applying it. Play and response,
invocation, ordinary choices, suit, faction, general, discard, Amazing Grace,
card selection, Yiji, single/multiple targets, Guanxing and trigger order share
this path. Complex choices can require several JEV calls. A single legal outcome
is resolved locally. A blind hand-card choice sends one blind option to JEV,
and the native server draws the hidden card. See the [TypeSafe Choice contract](https://docs.typesafe.ai/primitives/choice).

Standard general selection, Hegemony head/deputy selection and the native
1v1, 3v3 and XMode draft or lineup decisions expose only the acting seat's
eligible pool. A concealed 1v1 general is presented as an unrevealed option.

The personality file can contain up to 192 KiB of UTF-8 text. The serialized
request, including the seat view and legal choices, must fit within 240 KiB.
Large requests use the provider's long-context header and reserve the corresponding
maximum token cost before sending. All robot seats share the existing room budget
of US$0.10. Incomplete native options are marked unsupported for that decision.
An invalid document, missing key, provider failure or exhausted budget is reported
and the room continues using its native AI. See the [TypeSafe model limits](https://docs.typesafe.ai/models).

## Select JEV for 50-player AI seats

In server setup, select **50p**, keep **Enable AI** enabled, then select
**50-player AI playbooks (optional JEV, max $0.10 per game)**. The option is off by default. Human seats
continue to use normal input.

The adapter expects the repository source layout and Python 3. Start the
application from the repository root. The app enables paid choices only when
`TYPESAFE_API_KEY` and the existing HTTPS proxy are configured. Otherwise the
worker applies local playbooks and sends the remaining choices to SmartAI,
without opening a budget ledger. Keep credentials out of source files and
game settings. Packaged desktop deployment remains unverified.

All AI seats in one room share a durable game ID. The JEV ceiling is US$0.10
per game, with an internal US$0.098 guard and conservative reservations before
requests. Failed or unknown calls retain their reservations. Do not reset the
existing budget ledger when reconnecting.

Unsupported decisions use SmartAI. Provider failure, invalid response, timeout,
or exhausted budget stops further paid work for the room. A decisive character
playbook can still act locally on a subsequent complete ticket. An unavailable
worker returns play to SmartAI. Resumed/takeover rooms use SmartAI because snapshots
do not persist the paid game ID. Fallback notices do not expose private seat
information or credentials.

Only explicitly projected seat-visible information and legal options are sent
to the provider. Native validation rejects late, stale, duplicate, or illegal
answers.

The room worker keeps all seat endpoints connected and explicitly uses native
SmartAI for the opening preamble, including general selection and start/turn
prompts, until the room's first native Activate ticket. That ticket begins normal
hybrid routing; subsequent supported flat and staged decisions can use JEV.
This opening policy avoids paid setup choices changing the validated opening.

The bounded staged planner supports complete native zero/one-card conversion
tickets during Activate/UseCard, without per-skill stage declarations or a skill
name whitelist. It groups the exact activation and root-source references, then
material cards, produced cards and complete native target groups. Equal materials
can expose multiple ticketed outputs; no extra legal combinations are inferred.
Printed cards can use card-then-target stages when their combined flat list exceeds
255 options or the input limit. Every reachable stage is checked against the
255-option/16KB limits before any call; no legal branch is truncated. Native
`stagedActionsComplete` additionally excludes declarations, parameterized costs,
unprojected skill-card proxies, mismatched produced subcards and incomplete conversion targets.
Unknown effects, incomplete conversions or targets, and materials outside the
projected hand/equipment remain SmartAI. Unprojected skill actions and
physical/virtual equipment conversion sources retain their existing coverage gates.

## Character playbooks

The 50p worker loads `playbooks/<generalName>.json` for the current seat. To add a
character with the same action contracts, add one JSON file using
`nos_huatuo.json` or `nos_guanyu.json` as a template. Write the situational guidance
and set the card and color values to express what the character should preserve.
Higher material values make a legal choice more expensive. Optional healing and
attack output lists tell the shared policy which native outcomes those priorities
apply to. The provider sees the same guidance and material values in flat and
staged choices. Other seats keep their existing routing.
The room discovers readable playbook files when it starts.
Each file needs non-empty guidance, card and color value maps, a list of healing
outputs (which can be empty), and the default, healing, urgent healing, rescue,
and decisiveness scores shown in the templates. Scores are non-negative integers.
A list of attack outputs also needs an urgent attack score when it contains an
output. Color values and the optional rescue reserve use `red` or `black`.
An unreadable or invalid file uses the normal hybrid routing for that character.

A playbook can act on complete Play choices, phase discard and single-Peach
rescue. Play includes ordinary card candidates, concrete conversions and
explicit active-skill candidates with their native public descriptions. Phase
discard and Play use the same retention cost. In Huatuo's case, spending the
last potential rescue material costs extra. The future estimate uses a
currently unrestricted printed Peach and surviving materials from earlier native
rescue tickets. Before those exist, visible active skill and own card properties
give a provisional retention estimate. During an actual rescue, the issued response cards and conversion tickets
determine availability. A one-HP healing opportunity can outweigh keeping the
last material. JEV can resolve ambiguous complete Play and rescue decisions
under the same limits. The final choice keeps the original decision and revision
and is validated by native code.

A native Windows 50p room used the normal room worker with preset legal hands
and HP. Huatuo's Qingnang discarded black Nullification `#98`, healed from
1 to 2 HP and kept red Jink `#44`. In the discard phase, Huatuo discarded black
cards `#279` and `#120` and kept red card `#224`. Both `local_playbook` decisions
passed `verification_report.py --require-controller local_playbook` and resolved
in the native room. The run made no paid API calls. Another seat played a printed
Peach first in the rescue scenario, so Jijiu was not observed in that room.
Guanyu was checked offline. The trace recorded two other native decision
rejections. The preset scenario checked those decisions and their effects.

On Windows, the worker reads its private bootstrap through a pipe. The budget
ledger uses a cross-process lock and write-through replacement. An existing
legacy ledger on the system or installation drive is reused when it is the sole
ledger. A first-time Windows run uses the per-user `LOCALAPPDATA/QSanguosha`
directory. Multiple discovered ledgers fail closed.

Planning submits only one final action against the original decision and revision.
Stages consume no cards or skill quota. The family, material, output and targets
stages are shared across supported conversions. Singleton continuations are
automatic; a fixed output needs no provider call. Back is limited to two, and all visits/calls to eight;
the existing native 30-second decision deadline still applies to the entire plan.
Cancel passes the optional original decision. Bound exhaustion requests SmartAI.
Disconnect/reconnect invalidates an outstanding bounded plan. All stages use the
same room game ID, adapter and durable ledger; provider failure or budget exhaustion
disables further paid work without resetting reservations.

A capped Linux native 50-seat run confirmed paid physical-card staging and its
native card execution. All 50 seats used the shared hybrid routing policy; six
seats made paid choices. Standard Wusheng's issued conversion and complete stage
traversal passed offline validation; a paid Wusheng conversion was not observed
in that run. GUI rendering and packaged deployment remain unverified. The run
stopped at its time cap and does not establish a full-game duration improvement.

## Stable prefixes and usage

Provider serialization explicitly places rules and reusable observation schema
before the changing seat snapshot and legal choices. A versioned SHA-256
fingerprint covers only that static contract. No decisions are cached or reused
across seats. See [prefix caching and usage](../../docs/llm-prefix-cache.md) for
provider capabilities, counter semantics and local verification commands.

## Opt-in decision provenance

Set `QSAN_DECISION_TRACE=1`, `QSAN_TRACE_RUN_ID=<run-id>`, and
`QSAN_VERIFICATION_DIR` to an existing absolute directory before starting the
native process and its room worker. Each process appends bounded JSONL records
to its own `provider-<pid>.jsonl`; collect these alongside the native
`[AI_DECISION_TRACE]` stream. Each line is a raw JSON object (there is no text
prefix). Provider records include decision/revision/player, provider, stage,
safe reason code, whether the native result was submitted, whether a provider
request was sent, and the call count. The request DTO has no room ID, so
`room_id` is empty; join on run ID, decision ID, revision, and player only when
that key uniquely identifies one native decision. Token usage appears only
when returned as valid numeric usage.
They never include prompts, cards, state, credentials, or raw response/error
bodies. Diagnostic write failures are ignored. The room worker's stderr is not
collected, so a configured verification directory is required for its trace.

`provider_answer` and `queued` describe the adapter/provider path only. They do
not establish native acceptance or gameplay; correlate with the native trace
using run ID, decision ID, revision, and player, and treat non-unique joins as
unknown.
Use `verification_report.py --require-controller local_playbook` to require
a queued local playbook reply with no provider calls and a unique native
acceptance.
