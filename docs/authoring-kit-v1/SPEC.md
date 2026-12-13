# 自創武將定義與個人成長契約 v1

## 公開定義

作者可只提供角色概念。沒有指定打法或技能偏好時，以中性起始效果及可並行的多條路線起草。實際風格由合格對局證據重算，觀察不足時保留未知。遊戲原生流程目前使用內建「無名旅人」的共同定義，自訂角色檔仍供離線創作和檢查，尚未接到原生通用載入。

公開 `character.json` 提供角色資料、版本、起始技能、專屬技能與成長打法。所有技能 ID 以角色 ID 加底線為前綴，角色 ID 以 package ID 加底線為前綴。每條打法包含識別碼、判定條件、不同對局門檻及 2–5 個互異的專屬解鎖技能。每項技能只能是起始技或某一條打法的單一獎勵。每份技能有唯一 effect ID，最多一個 `active` 或 `viewas` 效果。禁止 global、scenario/rule、系統持有者與巢狀 view-as。

| 欄位 | 契約 |
| --- | --- |
| `implementation` | `data` 全資料，`lua` 全 Lua，`hybrid` 兩者共存。單一技能的各效果共用一種實作。 |
| `startSkills` | 建立自創武將時應有的專屬技能。 |
| `routes[].criterion` | 選擇種類、結算時機、結果類別、最低實際量、結果的接受者，以及選擇當刻自身是否受傷。 |
| `routes[].choices[]` | 授予的完整技能 ID 和效果 ID。效果 ID 供定位及展示，授技單位為整份技能。 |
| `skills[].effects[]` | 作者定義中的穩定 effect ID 與種類。資料效果列出 operation；Lua 效果在模組內有同 ID、種類與基礎量。 |

公開檔與 Lua metadata 中只保存角色和作者內容。公開 JSON 欄位不接受玩家暱稱綁定、profileID 或帳戶欄位。作者仍應避免把個人識別資料塞進名稱或描述。

資料效果的宣告語義如下。未來執行器須用實際提交結果與當前技能實例處理觸發。

| operation | 效果 |
| --- | --- |
| `draw_after_self_recover`、`draw_after_other_recover` | 每次此角色確實令相應對象回復體力後，摸 amount 張。 |
| `draw_after_damage`、`draw_after_damaged` | 每次此角色造成／受到已提交傷害後，摸 amount 張。 |
| `draw_after_response` | 此角色完成一次打出牌的響應後摸 amount 張。 |
| `increase_hand_limit` | 目前有效的個別技能實例讓持有者手牌上限增加 amount。 |
| `draw_once_at_play` | 持有者的出牌階段限用一次，合法啟動後摸 amount 張。 |

## 包內 Lua

包按現有 package manifest v1，將 `lua/character.lua` 聲明為 extension 主檔，將 `lua/skills.lua` 聲明為其相對位置 `libs` 模組。以 `sgs.RequirePackage(packageID, "skills")` 解析模組。manifest 封存每個規則檔的 byte size 與 SHA-256。套件 v1 的離線許可面只接受這兩個檔、固定 metadata 入口和對應的明列清單。Git checkout 保留範例 Lua 的 LF bytes。

`skills.lua` 按範例載入 `lua.skill_assembly`，回傳按公開檔順序排列的 Lua 技能 Assembly 陣列。每份 Assembly 字面宣告含 `name`、`effects`，且 effects 依公開定義順序。作者可組合多個 trigger 或 maxcards 效果。主檔把起始 Lua 技能綁到 General，成長 Lua 技只登記定義。混合角色還需未來 runtime 讀取純資料部分。

trigger 的 ownership guard 應驗證事件參與者存活及擁有技能；若使用 trigger helper，得先確認根／helper 的取得方式與 native callback 命中情況。原生事件 `Damage` 對應造成者，`Damaged` 對應受傷者，`PostCardResponded` 對應響應者。native on_effect 收到 `ctx`，`ctx.original_data` 是觸發事件原 payload。只有相關傷害事件可按傷害 payload 審核。按實例取得量應用 `self:getEffectiveAmount(ctx)`；maxcards 的 `correct_func` 回傳是否符合該 instance 之修正條件。

回呼可用固定參數、`local name = expression`、`if/elseif/else`、回傳、比較及布林／數字運算，並使用隨包 API 表的具名方法。字串使用雙引號，註解使用單行 `--`。靜態檢查會拒絕未知名稱、未知方法或欄位、全域設定、動態 API 存取與額外載入；Lua VM 語義、原生 receiver 型別、事件對象及牌局結果仍需按具體回呼審查。此最小 Lua 子集合暫收錄 trigger 與 maxcards。資料層另有 active 操作，未收錄的原生效果要先擴展並引用契約。禁止在遊戲中用共享 definition 的變更模擬個別實例成長。

穩定作者引用由 `skillID`、`effectID` 組成。將來牌局應先取得本人當前角色上目標技能的根 instance ID，再以 live owner 和該根 ID 呼叫 `assembly:effectRef(owner, rootInstanceID, id)`。helper 有獨立 instance ID，根建立到 helper 可查之間亦有時序差。缺失、模糊、來源不符或已拆除時停止，不用技能名稱、顯示名或猜出的 helper ID 補選。

## 選擇、結算與對局證據

v1 的單次決策格式可辨識本人出【閃】，也可用決策當刻的受傷狀態辨識本人受傷時用【殺】。跨兩次決策追蹤同一敵人、判定反擊或判定玩家是否特意誘敵，均屬尚未實作的 runtime 功能。向玩家介紹以反擊或誘敵為主題的角色時，應說明實際累積的是哪些單次行動，例如「受傷時，你本人選擇使用【殺】並造成實際傷害」，避免把主題寫成已支援的進度條件。

私人資料的持久鍵為 `(profileID, characterID)`。profileID 是不透明持久 UUID，綁定只接受經 runtime 識別的本人，角色定義同時記錄版本，例如 `1.0.0`。未來跨裝置帳戶要經可信流程驗證完整的 `(issuer, accountID)`，並記錄驗證參照。純本機填 `verifiedAccount: null`。角色顯示名、座位、可改的暱稱及自填遠端帳戶文字都不能作身分依據。角色版本變更需重審進度相容性，離線 checker 只接收相同版本。

| 資料 | 採集點與判定 |
| --- | --- |
| `decision` | 在接納指令時凍結合法選項、選中項、當下受傷狀態、本人 profile、實際操作者席位、受控席位、操作者來源及歷史 watermark。保留其 `decisionID`。不同 option ID 指向同一 action 及 target 只算同一選項。 |
| `settlement` | 合法操作完成時保存事件種類、固定查詢 watermark、精確 cause event ID 和同一 decision ID。只在 attributed history 完整時可能計入。若追溯需要多頁，應以同一 watermark 讀完。 |
| `fact` | 實際結果由事件歷史落盤，包含 kind、可排序的 sequence、精確 cause event ID、來源席位及實際量。一般結果另含接受者，響應另含實際響應者。成功需符合 `decision.watermark < fact.sequence <= settlement.watermark`。 |
| `matchID`、`matchFinalized`、`eligibleMatch` | 以可信對局 ID、完成狀態與來源資格為準。每個 `(matchID, decisionID)` 只接受一次；同局同打法最多累積一格，避免重刷。 |

`controlledPlayerID` 是實際執行命令的角色席位，`controllerPlayerID` 是當下操作者的本人席位，`actorProfileID` 是跨局持久身分。需三者與綁定對上，並由本人以自己的綁定武將開始及作決定。隊友代操、控制別人、AI、逾時、隨機、強制或來源未知全不累積。合法替代選項須於決策當刻真正可執行，並表示不同的行動或目標。若角色當下受傷與否無法判定，限定受傷或健康的 route 不累積。證據不完整、對局資格未知、因果不精確或未確認因果也不累積。傷害為完整已提交量（含實扣護甲與體力）；耗盡或取消不得沿用請求量當成結果。

| 結算時間 | 可查事實種類與對應 |
| --- | --- |
| `CardFinished` | 查 `use_card` 及同次用牌所造成的精確 `actual_damage`、`actual_recover` 或 `move`。求桃正常入口接納桃後走用牌處理，因此軍醫救人用此時機。 |
| `PostCardResponded` | 查已完成的 `respond_card`，或該次回應的精確 `move`。游騎迴騎查該次【閃】回應。 |
| `DamageComplete` | 查精確傷害事件的 `actual_damage`。用提交 component 的 projection 表示實際量、避免加總 raw marker。 |
| `CardsMoveOneTime` | 查精確複合 move 的已提交 `move`。 |

`respond_card` 的 `fromPlayerID` 保存原始發起者（原生 `from`），`responderPlayerID` 保存實際出牌的人（原生 `player`）。本人回應的判定以 `responderPlayerID == controlledPlayerID` 為準，回應的 `self` 也指實際響應者。游騎的合成私人檔含兩次由其他人發起但由本人響應的事實，以及一次本人發起但由別人代出的事實。只有前兩次累積。

同一因果鏈中的巢狀操作仍各有 event ID。要先從選擇 ID 取得明確 effect 所施行之結果 event ID，然後逐 ID 查證，尤其避免把後續巢狀回復算到原本的用桃上。成功回復的 `actual_recover` 是事實種類。零增量、取消或滿血時無成功回復 fact。四個大寫名稱是結算時機。

## 候選、自選與授技

1. 對局完成且證據有效後，從同一版本的 route 定義自動重算達標候選。以 `(profileID, characterID, routeID, matchID)` 冪等累積。原始證據可持久保存以便核查，無需先填候選或選流派。
2. 達標只打開選擇。當本人選招時再次核對角色、版本、資格與目前候選，凍結當刻實際展示的多項專屬技能，保存 `selections[]`。每 route 只保存一個本人選擇。範例記錄一次已選及一條未選候選，沒有授予事件。
3. 授技前重新驗證本人身分、可信對局進度、凍結候選、被選技能與當前角色、版本及現有技能，並檢查是否已授予。同一綁定與 route 的授技須原子提交及去重；解析不到合法持有者、定義或來源則停在候選或已選狀態，等待查核。可攜私人 v1 檔保存到已選為止。遊戲內建「無名旅人」走原生存檔流程，終局同步進度，本人選招後於下局生效。

離線 checker 的合成私人檔用來核對資料形狀、正規化規則、候選重算及已選項目。遊戲端採用可信流程擷取的證據作授技依據，作者工具接收的可攜證據只用於離線檢查與演練。

## 原始碼對照

以下行號對應 API 快照的原始碼 commit `cb7f04ec4437c4c8dd65d2afc871388a8b110669`。

| 契約 | 原始碼及待整合邊界 |
| --- | --- |
| 本人與角色綁定 | `src/server/server.cpp:2787` 把房間玩家顯示名映射到 objectName。兩者只供房間上下文使用。持久 profile、角色綁定與已驗證帳戶配對由新的 runtime 按私人格式供應。 |
| 軍醫兩種用桃 | `src/server/gamerule.cpp:1182` 將救援桃交給 useCard，`src/server/card-use-service.cpp:1273` 發出 CardFinished，`src/server/damage-resolution-service.cpp:613` 將實際回復寫入精確 recover event。跨局配對該用牌、本人選擇和回復須另接採集。 |
| 游騎突騎 | `src/server/damage-resolution-service.cpp:723` 發出 DamageComplete，同檔 :28 以元件投影實際傷害。合格選擇及精確傷害因果須另接採集。 |
| 游騎迴騎 | `src/server/player-decision-service.cpp:2084` 保存 respond_card 的 from，同檔 :2085 保存 player，:2138 發出 PostCardResponded。兩者的身分分拆可在合成檔重算，本人操作者及凍結合法選項仍須由新的 runtime 提供。 |
| 移牌 | `src/server/room.cpp:6576` 發出 CardsMoveOneTime。常用 cause 與移牌 facts 見 `docs/resolution-history.md:236`，查詢 watermark 與完整性見同檔 :87、:149。 |
| 工作台 | `src/dialog/general-authoring.cpp:250` 載入 `src/dialog/authoring/context.json`，同檔 :359 限制工作台產出 local TriggerSkillV2。作者套件的 Assembly metadata、混合角色與私人資料各走本規格。 |
