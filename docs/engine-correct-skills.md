# CorrectSkillV2 數值修正系統（引擎側快參）

> **定位**：本文為引擎側快參（holder／context／amount／correctState／同步／legacy 保證／開放門檻）；**完整開發者指南、Lua 範例與遷移流程以 [`CorrectSkillV2功能與開發指南.md`](CorrectSkillV2功能與開發指南.md) 為準**。兩文件內容互補，不重複為冗餘；如有衝突以後者為準。

## 開放狀態

| 類別 | Legacy | V2 |
|---|---|---|
| Distance | 每個技能定義計算一次 | 每個有效實例分別計算 |
| MaxCards | 每個技能定義計算一次 | 每個有效實例分別計算 |
| TargetMod | 每個技能定義計算一次 | 每個有效實例分別計算 |
| AttackRange | 每個技能定義計算一次 | 每個有效實例分別計算 |

正式技能在完成 selector、amount、同步與 legacy 回歸矩陣前不得遷移。首批只使用 `~test`／Lua smoke fixture。

## 類別與 factory

| C++ | Lua factory |
|---|---|
| `DistanceSkillV2` | `sgs.CreateDistanceSkillV2` |
| `MaxCardsSkillV2` | `sgs.CreateMaxCardsSkillV2` |
| `TargetModSkillV2` | `sgs.CreateTargetModSkillV2` |
| `AttackRangeSkillV2` | `sgs.CreateAttackRangeSkillV2` |

所有 V2 類別共享 `base amount`。玩家持有的每個 `SkillInstance` 可保存獨立 current override；沒有 override 時讀取共享 base。

## 持有者選擇器 (Holder selector)

| Selector | 行為 |
|---|---|
| `CorrectSkill_Primary` | Distance／TargetMod 為 `from`；MaxCards／AttackRange 為 `target` |
| `CorrectSkill_Secondary` | Distance／TargetMod 的 `to`；沒有 secondary 時不貢獻 |
| `CorrectSkill_Participants` | primary、secondary 去重後逐一檢查 |
| `CorrectSkill_AllHolders` | 全場所有存活玩家的有效實例 |
| `CorrectSkill_System` | 無持有者與 instance ref，只計算一次共享 base；宣告 `gate` 時先檢查門檻，見 [CorrectSkillV2 指南 §4.1](CorrectSkillV2功能與開發指南.md#41-system-門檻gate) |

非 System 模式只遍歷存活玩家，並由 `Player::isSkillInstanceEffectAvailable()` 排除精確失效及國戰暗置來源；不同玩家即使技能名與 instanceID 相同，仍以 owner objectName 隔離。

禁制、距離、手牌上限、攻擊範圍與目標修正共用 `roomRuleSkills`。清單依原始定義順序保留重複項，記下技能類型與持有候選。每次查詢仍即時執行適用的技能。開啟規則診斷時保留完整清單及未持有技能的逐席紀錄。

`CorrectSkill_AllHolders` 依 `getAliveSiblings(true)` 的順序查持有者索引，逐實例即時判斷有效性及修正值。若回呼改變技能集合或技能名，從原名單下一席續查。詔縛的攻擊範圍判定也納入可借用主公技的座位，並由 `hasLordSkill` 確認。虛擬裝備只略過第一個持有技能之前的空項，後續獲得的技能仍能參與當次查詢。

`TargetModMemoScope` 分開儲存座位與牌的查詢結果。只有距離、攻擊範圍可在同一狀態版本下透過 `Carry` 延用。目標修正同時比對牌物件與 `toString()`，限當次作用域使用。版本變動會清空兩表，`TargetModSkillQueryScope` 收集技能明細時仍逐項執行。

伺服器在上述作用域內查禁制、目標修正和不限次數時，`SourceRuleScan` 按原位置保留候選。出牌者未持有的 `Primary` 技能，以及只依賴出牌者固定名稱標記、旗標或技能且門檻未成立的 `System` 技能，可略過該項。目標修正只對原生 Lua V2 類別的 `.`、`Slash`、`Card`、`^SkillCard` 套用此篩選。

伺服器計算距離、手牌上限和攻擊範圍時，也會依玩家重用候選位置。手牌上限和攻擊範圍沒有第二位參與者，因此 `Secondary` 沒有候選，`Participants` 只查本人。距離仍逐對檢查涉及目標的條件。五類 V2 技能更改持有者選擇器時都會更新定義版本。重用候選位置時，實例有效性、固定值和加減值仍按當下狀態查詢。

每次跳過規則之前都會核對標記、旗標、技能集合和定義版本。若前面的回呼改變其中一項，從下一條規則起按原清單逐項檢查。診斷、客戶端與假設查詢保留完整流程。

失效判定可共用存活玩家中帶有 `CurrentPlayer` 旗標的位置，順序沿用 `getAliveSiblings`。宣告 `InvalidityCurrentSiblingSkill` 的門檻只看第一位帶旗標的其他玩家，封凍則逐位查到第一位技能有效的持有者。若回呼更動旗標或技能，剩餘座位改查即時狀態。

`hasSkills` 只重用 `|` 和 `+` 的分組，仍照原次序逐個查詢並短路求值。單一實例可直接使用已查到的編號，多實例會在回呼前按編號保存清單。失效規則每次讀取當前標記，有前綴的標記先查同一前綴下是否有非零值，再按完整名稱及各規則原有的正值或非零條件判定。

失效回呼之後讀取 `SkillInvalidityRecords`。相同底層字串清單可共用解析後的技能名和實例編號索引。清單變更後重建索引。通用的 `all` 不會停用裝備技，特定實例仍依完整編號比對。索引不保存有效性結論。

### 國戰被動效果閘門

CorrectSkillV2 的持續效果、fixed 修正與 UI 貢獻查詢在 callback 前套用下列閘門；`TargetModSkillV2` 選目標有下述暗置預覽例外。技能只需回傳修正值，不必逐個呼叫 `hasShownSkill()`。

| 精確來源 | 效果可用條件 |
|---|---|
| 原生主／副將 | 該實例的 `bindHead` 對應將牌已明置；同名另一實例的明置或後天獲得不代為放行 |
| helper／attached | 以共用 `SkillInstanceUtils::resolveRootRef` 追溯 local parent／跨玩家 parentRef；根來源已明置或為獨立後天來源，且鏈上的實例有效 |
| 獨立後天來源 | 不依賴將牌明置；仍檢查技能失效 |
| 缺失來源、依賴循環、未綁定原生來源 | 不提供效果 |
| System selector | 無武將來源，維持系統修正；不可拿來宣告武將技能以繞過明置 |

暗置不寫入 SkillInvalidity、不刪除 instance，也不修改 `hasSkill()`／TriggerSkillV2 的候選判斷。重新暗置後，下次查詢即停止該來源的持續修正；獨立建立、有自身期限的後天效果不因暗置而撤銷。普通身份局保留既有有效性語意。

### DistanceSkillV2：出牌階段主動明置

`DistanceSkillV2` 基底自動持有同名的 `ShowDistanceSkill` 共用入口，C++／Lua V2 距離技能均沿用；舊版 `DistanceSkill` 不變。`mashu` 只保留距離修正設定，沒有專用明置類別。國戰出牌階段可點選可見、尚未明置的距離技能實例，零耗牌、無目標地明置其來源將牌。已明置、死亡、失效、禁止明置、獨立後天來源及非國戰皆不可使用此入口；主／副將同名實例分別判斷，重新暗置後可再次使用。

參考 [Mogara 的 ShowDistanceCard／ShowMashu](https://github.com/Mogara/QSanguosha-For-Hegemony/blob/dev/src/core/card.cpp)，這是明置命令而非距離技能效果發動：核心註冊 `ShowDistanceCard`，以 `userString` 傳遞技能名，解析時恢復該名稱並拒絕非 V2 距離技能；`ShowMashu` 專用類別與註冊已移除，所有技能均使用共用卡名。`ShowDistanceCard::validate()` 重驗伺服器解析的精確 activation ref，再呼叫 `Room::showGeneralForSkill()` 並返回空卡，不建立技能 execution、不記用牌 history、不觸發 CardUsed，也不播放技能配音。`canActivate()`／`createCard()` 維持純查詢；此命令保留 donor 的 validate 終止語意，不適用一般技能把效果搬入 V2 `effect()` 的遷移方式。距離修正仍完全沿用上述被動效果閘門。

Isolated AI 以 `ShowDistanceCard` 牌族接入共用 activate 分派，不按技能名註冊策略。共用卡設定 `show_distance` objectName，確保 V2 投影產生 conversion ticket；零耗牌、無目標方案先驗票，再沿用 isolated 國戰的攻擊／防禦亮將時機判斷。逐實例詢問比對 activation／source 的 owner、skill、instance 六欄，一般出牌詢問則先處理明置，讓下一次詢問重新建立距離候選；多個距離技能不重複抽樣亮將意願。拒絕明置會繼續其他出牌策略，缺必要資料仍為未覆蓋，不呼叫 SmartAI。這是共用亮將策略，不推演各距離技能明置後的具體收益。

### TargetMod V2：先選目標，用到才亮將

| 階段 | 契約 |
|---|---|
| 選目標預覽 | `correctCardTarget()` 的 Residue／DistanceLimit／ExtraTarget 可計入使用者自己可明置的暗根來源；不需要預亮 toggle。跨玩家 attached 必須追到使用者自己的根，不能預覽他人的暗將。 |
| 凍結候選 | `Room::prepareTargetModSkillReveal()` 在付款前保存 exact leaf/root；付款移除來源後不以新取得的同名實例替代。 |
| 必要性 | 付款及目標確認完成、history 記次前，`planTargetModSkillReveal()` 以原選取順序評估 public／head／deputy／both，保存合法方案及實際參與的暗置實例。callback 必須是無副作用的查詢，最多重放四組。 |
| 公開 | 共用 `Card::onUse` 的 `showRequiredTargetModSkills` 在 extraCost 後套用 V2 方案。公開來源已足夠便不亮；任一將牌足夠便只選一邊；確需兩邊才各亮。每次公開前後重查 exact leaf/root 與失效／禁止明置。 |
| 出牌次數 | `hasResidueUnlimited()` 仍只計公開來源。暗置不限次數不能免費免記 history；第一張不需要修正便不亮，之後真正需要才亮。 |
| 目標轉換 | 已接受的選擇與執行對象分開：借刀原本的兩人 draft 不以後來的單一持刀者重驗。殺後續額外選目標會重新規劃，查詢時只扣回本次 history，不改真實 history。 |
| 擴展卡契約 | 新的選目標交易需在原 draft／旗標仍有效時呼叫 `planTargetModSkillReveal()`；自行覆寫且不呼叫共用 `Card::onUse` 的卡，須在付款後、效果前呼叫 `showRequiredTargetModSkillsV2()`。不能把舊方案當新增目標的合法性證明。 |
| 範圍 | 只規劃 `m_validateTargets=true` 的 client／AI 選擇；保留 server 強制出牌的權威契約。Distance／MaxCards／AttackRange 維持原明置門檻。 |

本批國戰相容範圍僅包含 V2；Legacy callback 不自動改寫。`concealedCorrectionEffects` 與 `targetModSelectionAndRevealContract` 已補原始碼案例，尚未建置或執行。

## `CorrectSkillContext`

callback 取得只讀語意欄位：

| 欄位 | 說明 |
|---|---|
| `instanceRef` | owner＋skillName＋instanceID；System 為無效 ref |
| `holder` | 本次實例持有者；System 為空 |
| `primary`／`secondary` | 本次修正的參與者 |
| `card`／`modType` | TargetMod 查詢資料 |
| `includeWeapon` | AttackRange 是否包含武器 |
| `currentAmount` | 實例 override 或共享 base |
| `getStateValue(key, default)` | 讀取該實例公開 `correctState` |

Lua callback 回傳契約：

| 回傳 | 語意 |
|---|---|
| `nil`／`false` | 本實例不適用 |
| `true` | 使用 `currentAmount` |
| 數字 | 使用明確數值，包含零與負數 |

Lua callback 出錯或回傳其他型別時記錄 warning，本實例本次貢獻為零。

fixed callback 沒有設定時代表無固定值。所有適用實例的 fixed 值取最大值。`TargetModSkill::Residue` 的無限不再用裸 `-1` 表示，而是用 `CorrectSkillResult::unlimitedResidue()` / `unlimited` 旗標；裸 `-1` 仍是有限有號修正，等同少用一次。其他修正的 `-1` 也保留為有號整數。

## amount API 與事件

```cpp
room->setSkillInstanceAmount(source, ref, amount, reason);
room->addSkillInstanceAmount(source, ref, delta, reason);
room->resetSkillInstanceAmount(source, ref, reason);
```

`EventSkillAmountChanging` 可修改 `newAmount` 或設定 `canceled`；`EventSkillAmountChanged` 僅通知。相同 ref 在 Changing 至 Changed 完成前再次改值會被拒絕。reset 只有在事件後的值仍等於 base 時才移除 override；若 Changing 改成其他數值，改為保存新 override。

execution-local `modified_amount` 與持久 current amount 分離。使用 `setModifiedAmount()`／`clearModifiedAmount()`／`hasModifiedAmount()`，零與負數均為有效值。

`ViewAsSkillV2::getAmountRef(ctx)` 預設回傳 activation ref，可獨立覆寫為 source ref；不得以 `getUsageRef()` 代替。

## correctState 與同步

`SkillInstance::state` 仍為伺服器私有狀態；CorrectSkillV2 只透過獨立 `correctState` 讀取公開狀態。

```cpp
room->setSkillInstanceCorrectState(source, ref, key, value);
room->removeSkillInstanceCorrectState(source, ref, key);
room->clearSkillInstanceCorrectState(source, ref);
```

snapshot 保持舊 8／9 欄相容，在第 10 欄選擇性附加 metadata map。amount 與 correctState 使用獨立 delta，不發出 `skill_acquired`。同步沿用該實例原有可見權限，隱藏 helper 或不可見技能不向其他客戶端洩漏 metadata。

附加技能同步時，`Player::attachedSkillLinks` 按技能名和實例編號保留子實例鍵與父來源的快照。
指定子技能名只讀該名稱下的附加實例。解除附加引發的回呼即使修改持有人清單，也沿用本次快照順序。
登記表以父來源、持有人和子技能名定位最小的有效實例編號。

`Room::syncAttachedChildren` 每次重新確認父來源與主公資格。完整巡查期間沒有變更，
且下一次的父實例、座次、存活狀態、姓名、技能與登記表版本都一致，才略過巡查。
`syncSharedLordSkills` 也列入只剩舊附加實例的座位，逐席重查當下資格與可用的主公技。

## Legacy 保證

Legacy 四類修正技能不遍歷 runtime instance，仍每個技能定義計算一次。Engine 先辨識 V2 類別，因此 V2 不會再落入 legacy callback 重複計算。

舊的全域／技能名 amount 覆寫與以 QObject property 控制多實例乘法的機制已停用；新技能不得依賴這些語意。

## 開放門檻

- 五種 selector、owner 隔離、精確失效、正負與零值。
- fixed 最大值；Residue 無限藉由 `unlimitedResidue()` / `unlimited` 旗標表達，不再用裸 `-1`。
- set/add/reset、Changing 修改／取消、Changed 通知與同 ref 防遞迴。
- correctState set/remove/clear、snapshot 重連及隱藏 metadata 權限。
- 同一玩家兩實例、另一玩家同名技能、client/server 一致。
- Legacy Mashu、MaxCards、TargetMod、AttackRange 回歸。
- Release x64、console、Lua smoke 與實際 Room lifecycle。
