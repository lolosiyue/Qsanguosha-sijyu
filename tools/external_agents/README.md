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

## 讓 JEV 使用策略 Markdown

只勾選五十人 JEV 選項時，JEV 依原有規則、可見局面和合法動作決策。即使環境已設定偏好檔路徑，原版模式也能獨立使用。

要讓偏好參與判斷，請在房間設定另外勾選 **Use Markdown play styles with JEV**，或在 JEV 命令列加上 `--jev-style`。預設使用隨附的三份偏好。需要指定其他文件時，可在啟動前設定 `QSAN_JEV_STRATEGY_MD`，例如從專案根目錄選取範例目錄：

```sh
export QSAN_JEV_STRATEGY_MD="$PWD/docs/jev-souls"
```

目錄裡的 `1.md` 配給第一個接入 JEV 的 AI，`2.md` 配給第二個，依此類推。登記時綁定玩家識別，出牌先後、位置變化或其他人死亡都不會使它換檔。參考目錄配好三個 AI，其餘 AI 使用原有 JEV 指示。可以依[撰寫指南](../../docs/llm-strategy-authoring.md)為更多 AI 放入對應編號的檔。目錄內至少要有一個有效編號的 Markdown，內容相同的兩份編號檔會在啟動時報錯。不同文字是否真的導致不同取捨，可用指南的同盤對照題驗收。

也能把環境變數直接指向一個 UTF-8 的 `.md`，讓所有 JEV 座位試同一份偏好。檔案在介面啟動時讀取。若要讓編輯生效，在新啟動的房間或命令列程序使用。每次一般或分階段選擇只附上本席配對的全文，JEV 仍從本次合法選項中判斷。引擎未能完整列出選項的技能照常交給 SmartAI。

偏好模式下，指定檔案無法讀取、空白、格式錯誤或單檔超過 16,384 bytes 時，該模式無法啟用。文件可讀但整個請求太大時，房間沿用既有的分階段或原生 AI 分派。要使用原版 JEV，在下一局取消勾選偏好，或執行命令列時省略 `--jev-style`。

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

## 在雙人局試跑自己寫的策略（Linux）

每份策略提供一個純函式 `choose(observation, options)`，回傳其中一個選項的字串 `id`；回傳 Python 的 `None` 會把本題交回 SmartAI。範例見 [example_duel.py](example_duel.py)。同一份程式可放入任何一席，開局前就能完成編寫，對局期間不需模型服務。

- `observation.schema` 目前為 1。`kind` 是 `play`、`responseUse`、`response`、`player`、`invoke`、`discard` 或 `cardChosen`。`reason` 是引擎提供的原因，可能為空。`self` 和 `players` 提供座號、武將、體力、手牌數、攻距、裝備、判定區與可見的有效技能。`role` 在本席不知道身份時為 `null`。`aliveOrder` 是存活座次。`recentEvents` 保留引擎可見記錄裡最近 32 筆公開用牌、傷害、回復與死亡事件。同一張牌可能經過多個 `triggerEvent`。`hand` 只含本席手牌的 ID、名稱、花色與點數。
- `options` 是本題可選動作。`useCard` 提供 `card`、`cardId` 和有序 `targets`；選人時讀 `targets`，發動技能時讀 `value`（`yes` 或 `no`）。`pass` 在出牌階段代表結束出牌，在可拒絕的選人題代表不選。ID 僅限當題有效。
- 首版使用普通 `02p` 房主。強制回應、專屬技能提示及列舉不完整的用牌仍交給原生 AI。唯一合法選項由驅動直接提交。每個有選擇的支援題都在新的 Bubblewrap 行程內執行策略，使用系統 Python、無網路、清空環境，只掛載系統工具和該席策略檔。請勿依賴全域變數跨題保存資料。
- 準備 Python 3、Linux 的 `bwrap` 及已開啟 `QSAN_BUILD_EXTERNAL_AGENT_HOST=ON` 的房主。在專案根目錄執行下例，`--out` 指向尚不存在的目錄。將任一席的檔名換成 `native` 就能量測原生基準。

```sh
python3 tools/external_agents/author_pilot.py \
  --host build/linux-gui-gcc/qsanguosha_external_agent_host --assets . \
  --seats tools/external_agents/example_duel.py tools/external_agents/example_duel.py \
  --seed 20261125 --out .maint/author-pilot/example-01
```

每局保留兩席策略的個別副本、`host.log`、`decisions.jsonl` 和成功完局後的 `summary.json`。決策檔供賽後檢查，含兩席各自當時看見的資料。`author`、`forced`、`native` 各計一次，遇到代答會附原因。`queued` 表示房主已收件；驅動按座位、決策 ID 與局面版本核對原生日誌，將通過引擎驗證的外部答案逐席記為 `verified_external`。兩席收到相同勝方且房主正常退出才產生摘要。策略例外或非法 ID 會使試跑失敗並保留決策位置。

## 回應用牌與技能轉化

`responseUse` 是引擎要求使用一張牌，選項保留合法目標。`response` 支援一般交牌與瀕死求桃，`respondCard` 交出一張牌，`pass` 拒絕回應。策略可讀 `question`、`pattern`、`prompt` 和引擎的 `method`。求桃另有 `dying` 指出瀕死角色。改判時可讀 `judgment.who` 和當前的 `judgment.good`；引擎算出替換後的結果時，候選牌會帶有 `judgmentGood`。

實體牌選項有 `cardId`。固定材料的技能轉化選項以 `skill` 指出發動技能、`cardIds` 列出材料、`card` 指出產物；出牌階段也沿用這個格式。只使用引擎在本題發出的轉化憑證。候選不完整、材料需要另選、或引擎單獨詢問某項技能時，驅動記錄原生代答的原因。只有完整選項剩一項時才記為 `forced`；策略在多個選項間選擇 `pass` 記為 `author`。

從專案根目錄執行下例，可分別驗證【鬼道】保留與更換判定牌、同一張【桃】留給隊友，以及【龍膽】在回應與出牌階段的兩種轉化。

```sh
for case in retrial rescue longdan; do
  python3 tools/external_agents/author_pilot.py \
    --host relwithdebinfo/qsanguosha_skill_scenario --assets . \
    --case "tools/external_agents/cases/response-${case}.json" \
    --seats tools/external_agents/example_duel.py \
    --out ".maint/author-pilot/response-${case}"
done
```

## 用固定三人盤面測【過河拆橋】

兩個案例採用公開身份，牌包固定為 `standard` 和 `standard_cards`。忠臣持有一張【過河拆橋】，下家主公一血且判定區有【樂不思蜀】，反賊裝備【諸葛連弩】並持有兩張暗牌。主公分別摸五張或零張牌。案例只設定盤面並要求引擎執行一次出牌決策，用牌、目標和拆除哪張由策略決定。

出牌題的 `useCard.targets` 已指定目標。拆橋生效後，引擎另發 `cardChosen`，原因為 `dismantlement`。`chooseCard` 提供目標、`zone`（`equip`、`judge` 或 `hand`）及可見牌。`blindHand` 表示從該目標可合法選取且未揭露的手牌中隨機抽一張。寫策略時先分辨題型，可直接回傳當題選項的 ID。

下例使用 RelWithDebInfo 建置的 Linux 情境房主。其他建置配置使用連結器輸出的實際路徑。

```sh
cmake --build build/linux-gui-gcc --target qsanguosha_skill_scenario --parallel 2
for n in 5 0; do
  python3 tools/external_agents/author_pilot.py \
    --host relwithdebinfo/qsanguosha_skill_scenario --assets . \
    --case "tools/external_agents/cases/dismantlement-${n}.json" \
    --seats tools/external_agents/example_dismantlement.py \
    --out ".maint/author-pilot/dismantlement-${n}"
done
```

比較兩份策略時，各用新的輸出目錄跑同一對案例。核對 `decisions.jsonl` 中出牌及選牌的 `route`、`choice` 和候選，再對照 `board.json` 的最終判定區、裝備區及牌移動記錄。`summary.json` 中的勝方 `.` 表示情境依設計在這一手後結束。

## 用陌生牌驗證移牌與手牌代價

在出牌題中，使用原生移牌規則的手牌會帶有 `option.move`。`destination` 是 `actorHand` 或 `discard`，`targetZones` 用引擎的 h/e/j 表示手牌、裝備、判定區。若有 `discardOneHandPerTarget`，這張牌每對一個目標生效時，要先從自己的手牌中棄一張。該陣列列出出牌當下可支付的其他手牌 ID；回應、移牌觸發及後續合法性照常由引擎結算。只有走這個原生機制的牌提供這項預覽。完整的實體牌候選即使缺少預覽，也可交給本機作者策略選擇。

選牌時，`observation.destination` 對應當次引擎的取得或棄置請求。棄牌題的 `option.cardIds` 是引擎允許一併選擇的牌號。若只能支付唯一一張手牌，引擎直接扣牌。

雙人局範例用 `observation.mode` 辨認普通雙人對局。出牌時，實體手牌的 `option.cardKinds` 與已穿戴裝備的 `self.equippedKinds` 都沿用引擎的牌類名稱，策略據此辨認各種【殺】及空裝備欄。遇到移牌錦囊，策略用同一套估值選目標、再選牌。強制棄牌時會比較整組代價，優先保留【桃】及最後一張【閃】。可用 [discard-retention.json](cases/discard-retention.json) 重播五選三的棄牌題，情境會檢查引擎結算後的兩張手牌。可拒絕的棄牌目前只處理【刺殺】被【閃】抵消後的代價，其餘交回原生 AI。

兩個固定案例只在情境房主載入額外牌包。兩局都以忠臣出牌，下家主公有五張手牌且中了【樂不思蜀】。忠臣本回合已用過【殺】，手上的測試牌可在棄一張手牌後拆掉主公的【樂】。以下指令各留一份最終盤面與決策紀錄。

```sh
for payment in spare last-jink; do
  python3 tools/external_agents/author_pilot.py \
    --host relwithdebinfo/qsanguosha_skill_scenario --assets . \
    --case "tools/external_agents/cases/card-move-${payment}.json" \
    --seats tools/external_agents/example_card_move.py \
    --out ".maint/author-pilot/card-move-${payment}"
done
```
