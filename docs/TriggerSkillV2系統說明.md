# TriggerSkillV2 系統說明

> 本文以符號／函式名定位程式碼，不記行號。多實例模型的權威規格見「Instance ID 機制」與「多實例行為規格」；SkillContext 欄位見「核心資料結構」。

## 概述

TriggerSkillV2 是重構後的觸發技能系統，設計目標：
1. 向後相容現有 TriggerSkill
2. 支持同名技能的多實例（透過 instanceId 區分）
3. 標準化觸發流程：record → triggerable → cost → effect
4. 細粒度時機鉤子：willInvoke → targetConfirming → invoking → effect → effectFinished

## 類層次結構

```
Skill (QObject)
└── TriggerSkill
    └── TriggerSkillV2
        └── LuaTriggerSkillV2 (Lua 绑定)
```

## 核心資料結構

### TriggerList

```cpp
typedef QMap<ServerPlayer*, QStringList> TriggerList;
```

| Key | Value | 說明 |
|-----|-------|------|
| `ServerPlayer*` | `QStringList` | 技能持有者 → 可觸發的技能名列表 |

技能名格式：`source'name*multiplier#instanceId`
- `source`：來源武將前綴（如 `sgs1'baGua`）
- `multiplier`：同名牌疊加數量
- `instanceId`：實例唯一 ID

### SkillContext 結構

**位置**: [`src/core/skill.h`](../src/core/skill.h) 的 `struct SkillContext`

```cpp
struct SkillContext {
    QString skill_name;            // 發動的技能名稱
    SkillInstanceRef sourceRef;    // 技能來源實例引用（owner + skillName + instanceID）
    SkillInstanceRef activationRef;// 啟用實例引用（主動技能/卡牌啟用時）
    ServerPlayer *initiator;       // 發起者（Player* 語意，見下方說明）
    ServerPlayer *invoker;         // 實際發動者（動作執行人）
    ServerPlayer *owner;           // 技能擁有者（技能來源）
    QList<ServerPlayer *> targets; // 技能目標
    QList<ServerPlayer *> updated_targets; // 目標替換（targetConfirming 用）
    const Card *use_card;          // 關聯卡牌（可為 nullptr）
    const Card *updated_card;      // 卡牌替換
    QVariant *original_data;       // 原始觸發數據載體（指針，可訪問原始事件數據）
    int instanceID;                // 實例 ID（該玩家同名技能內唯一）
    qint64 executionID;            // 本次結算執行 ID

    ServerPlayer *preferredTarget; // 優先目標
    int preferredTargetSeat;       // 優先目標座位號

    bool is_forced;                // 是否強制發動
    bool is_canceled;              // 是否被取消（willInvoke 用）
    bool bypass_cost;              // 是否免除代價（willInvoke 用）
    bool manual_effect;            // 是否手動調用 skillEffect（框架不自動遍歷）
    TriggerEvent current_event;    // 當前觸發時機

    int amount;                    // 技能基礎數值（由 Room 依實例 current amount 填入）
    int modified_amount;           // 修改後數值（willInvoke 攔截器改）
    bool modified_amount_set;      // 是否顯式設定過 modified_amount（0 也算設定）
    int trigger_count;             // 已觸發次數
    int multiplier;                // 觸發倍率（天花板，可被 EventSkillWillInvoke 動態調高）

    QString choice;                // askForChoice 結果
    QVariant extra_data;           // 任意額外資料
    QMap<QString, QVariantMap> interceptor_data; // 攔截器間共享資料
};
```

**重要**：`original_data` 是指向原始事件數據的指針，在 `on_cost`、`on_effect` 等回調中可通過它訪問原始事件數據。

### Instance ID 機制（現行模型）

**已停用**：`Skill::m_instanceId`／`m_globalInstanceCount`（舊 Skill 物件級 ID）自 2026-07-16 重構後已廢止，現僅為 `src/core/skill.h` 中該二成員的未使用宣告（死碼）；`Skill::getInstanceId()` 已刪除。

現行模型（權威規格見本節與下方「多實例行為規格」）：

| 項目 | 說明 |
|------|------|
| `Skill` 物件 | Engine 全域共享定義，**不持有** instanceID，不 clone；禁止恢復 `Skill::m_instanceId`、全域計數器或按 instance clone Skill QObject |
| 權威容器 | `Player::m_skillInstances` = `QMap<QString, QMap<int, SkillInstance>>`（src/core/player.h，Single Source of Truth） |
| ID 分配 | `Player::m_nextSkillInstanceIds` 每技能名單調遞增，**永不重用**；初始順序：主將 → 副將 → 按後天獲得時間 |
| ID 範圍 | 同一 `(player, skillName)` 內唯一，一律為正整數；`0` = wildcard／未指定，不代表原生技能 |
| `#N` 字串 | 僅為相容派生格式（`acquired_skills` 等舊容器同步用），非權威資料；舊 getter 字串清單由 `m_skillInstances` 派生 |

```cpp
// 兼容字串格式（SkillInstanceUtils::formatName / parseName 集中處理）
"baGua"           // instanceId = 0（無指定）
"baGua#1"         // instanceId = 1
"baGua#2"         // instanceId = 2
// 隱藏技能以 # 開頭：#hiddenSkill#2 → baseName = "#hiddenSkill"、instanceId = 2
```

所有 `#` 解析一律使用集中 helper（`SkillInstanceUtils::parseName`／`formatName`，src/core/skill-instance-utils.cpp），禁止散落 `indexOf('#')`。

禁止長期保存 `QMap` 元素指標；需要時按 key 重新查詢。

```cpp
struct SkillInstanceKey {
    QString skillName;
    int instanceID;
};

struct SkillInstance {
    QString skillName;
    int instanceID;
    SkillInstanceSource source;
    SkillInstanceKey parent;   // 只供 related helper 使用；一般實例為空
    bool visible;
    QVariantMap state;
};
```

**狀態生命週期**：

- 每個實例持有獨立 `QVariantMap state`，只允許可序列化值（整數、布林、字串、ID、`QVariantList`、`QVariantMap` 等）。
- 禁止保存 `ServerPlayer *`、`Card *`、`QObject *` 等裸指標；改存 objectName 或 card ID。
- 實例移除後立即銷毀 state，不保留 tombstone；只保留同名技能的 next-ID 計數器。
- 延遲事件引用不存在的實例時驗證失敗並跳過，不得復活舊 state 或改用其他同名實例。

### 多實例行為規格

#### 獲得技能

- 每次呼叫 `Room::acquireSkill()` 都建立新實例；不新增 `ensureSkill()`。
- 需要冪等的舊呼叫點由人工加入 `hasSkill()`／`ownsSkill()` 防重，禁止批量加掛。
- `Player::acquireSkill()` 與 `Room::acquireSkill()` 回傳新 instanceID。
- 一般後天獲得技能立即公開；可保留顯式綁定主將／副將來源的能力，國戰完整可見性非阻塞項。

#### 原生技能

- 原生同名技能也必須是不同實例。
- 隱藏、暗置、重新明置不重建實例，也不更換 instanceID。
- 真正更換或移除武將時才銷毀該來源實例。

#### 移除技能

- 移除 API 回傳實際移除的 instanceID；不存在候選時回傳 0，選擇不可取消。
- 持有者失去多個同名技能之一時由持有者選擇。
- A 主動棄置 B 技能實例由 Room API 提供：A 選擇 B 的可見實例；A 看不到的實例不得出現在候選；若 A 無可見候選但 B 有隱藏實例，引擎移除 instanceID 最小者。
- 暫時失效或被封禁的實例仍可被移除；持有與有效性分離。

#### related helper

- 每個父技能實例建立自己的 related helper 實例；helper 用自己的同名技能 next-ID 計數器，ID 單調遞增不重用。
- 父子關係必須顯式保存，不得靠父子 ID 相同推算。
- helper 不進入玩家移除／棄置候選，只能隨父實例級聯移除；移除父實例時只刪除父鍵匹配的 helper。

#### 持有與有效查詢

```text
hasSkill(name)       → 至少存在一個有效實例
hasSkill(name, true) → 至少持有一個實例，不考慮失效
ownsSkill(name)      → 明確的持有查詢
```

- 技能效果判定使用 `hasSkill()`；移除、來源與實例管理使用 `ownsSkill()`。
- `SkillInvalidityRecords` 中 ID 0 封禁全部同名實例；正 ID 只封禁精確實例。

#### 舊 TriggerSkill 與數值被動

- 舊 `TriggerSkill` 即使持有多個實例仍只執行一次；只有 `TriggerSkillV2` 逐實例建立 `SkillContext` 獨立執行。
- 需要實例狀態的舊 TriggerSkill 逐步遷移至 V2。
- Legacy Distance／MaxCards／TargetMod／AttackRange 每個技能定義只計算一次；四個 CorrectSkillV2 類才依 selector 逐有效實例計算，詳見 `engine-correct-skills.md`。

#### TriggerSkillV2 展開

```text
can_trigger return "skill"   → 展開持有者全部有效實例
can_trigger return "skill#N" → 只建立指定實例的 SkillContext
```

- 展開後再次驗證 owner、持有、有效性與 instance state；不存在或無效的精確 ID 直接忽略。
- `on_record` 按每個現存實例逐一呼叫，context 帶 owner、skill_name、instanceID、original_data、current_event。
- `triggerCounts`、`maxMultipliers`、`triggeredSkills`、`selected_ctx` 與選項驗證一律使用 `(owner, skillName, instanceID)`；禁止只用 `skillName#instanceID` 的 Room 全域 key，避免不同玩家碰撞。
- **分派與排序**：`RoomThread::addTriggerSkill()` 會同步建立每事件的 V2 分表，dispatch 不再以 `inherits("TriggerSkillV2")` 掃描整張主表。主表與 V2 分表用同一組當次、每房優先序值做 `stable_sort`；排序不改寫全域共享的 `TriggerSkill::dynamic_priority`。`record()` 仍對每個 V2 技能分別取得 `getAllPlayers(true)`，保留前一個 callback 改變 roster 後、下一個技能可觀察到新狀態的語意。

#### 裝備觸發技能 V2

`WeaponSkillV2`、`ArmorSkillV2`、`TreasureSkillV2` 經共用 `EquipSkillV2` 繼承 `TriggerSkillV2`，
取代原國戰的 `OriginalHegemonyWeaponSkill`、`OriginalHegemonyArmorSkill`、`OriginalHegemonyTreasureSkill` 相容類別。
同效果裝備的 V2 實作放回原生技能；尚未遷移的 legacy 派生類別仍可並存。
建構式使用 `(skillName, equipmentName)`；例如 `WeaponSkillV2("double_sword", "double_sword")`，
技能註冊名稱與實體裝備名稱分開，不再裁切 `heg_` 或猜測 helper 的卡牌名稱。

| 契約 | 裝備 V2 |
|------|---------|
| 候選 | 四參數 `triggerable()` 回傳以決策者／裝備效果持有者為 key 的 `TriggerList`；由 selector 驗證裝備、失效及事件條件 |
| 來源 | 使用裝備／事件資料作權威；`instanceID = 0`，不建立 Player 技能實例，實體裝備的 `sourceRef`／`activationRef` 保持無效；`ViewAsEquipSkill` 授予的虛擬裝備保留授予技能的精確來源，沿用預亮、揭將及失效檢查 |
| 卸裝 | 移牌 selector 驗證事件中的卡牌；透過 `usesEventSource(ctx)` 明確宣告事件來源。方天畫戟已選定／標記之殺的後續事件亦明確宣告事件來源。一般效果找不到實體／虛擬來源時拒絕，不再隱含當作卸裝效果 |
| 回調 | `cost/pay/effect` 的 `player` 為候選 owner；原事件角色為 `ctx.invoker`，可寫事件資料為 `*ctx.original_data` |
| 記錄 | 每個裝備技能定義、每個事件呼叫一次 `record`；不依持有者實例重複，卸裝後亦能清理已建立的狀態 |
| 排序 | 在主事件表的原優先級位置進入 V2 管線，保留龍鳳復活等低於 GameRule 的結算位置 |
| 多目標 | 裝備 selector 可回傳 `skill->a+b`，由 V2 名稱解析器建立逐目標 context；依目標身分追蹤已處理／略過者，`cost` 前還原基礎技能名並填入 `ctx.targets`／`preferredTarget` |

`prepareSource` 與 `isSourceAvailable` 由技能層管理來源；派送器只呼叫共用接口及揭將，不掃描裝備或解析虛擬來源。

上述零實例候選僅適用於 `isEquipSkill()` 的 V2 定義，普通武將 V2 仍必須持有有效的精確實例。
已進入結算的裝備效果可以支付自身裝備；支付後不因卸裝而取消該次效果。
本批只遷移觸發技能；裝備的 ViewAs／Distance／AttackRange／TargetMod 等能力沿用原介面。
同效果卡不再建立 H 子類別。裝備技能沿用 `isEquipSkill()` 分類，不按來源牌包封鎖模式，
國戰實體牌仍由國戰套件提供，牌堆花色、點數、數量及 transferable 不由技能定義決定。

#### 事件資料

不新增 `EventAcquireSkillInstance`／`EventLoseSkillInstance`；每次建立／移除實例觸發既有 `EventAcquireSkill`／`EventLoseSkill`，data 為 `SkillChangeStruct`：

```cpp
struct SkillChangeStruct {
    QString skillName;
    int instanceID;
    SkillInstanceSource source;
    QString parentSkillName;
    int parentInstanceID;
    bool visible;
};
```

- C++ `data.toString()` 與 Lua `data:toString()` 永遠回傳基礎技能名；C++ 新碼用 `data.value<SkillChangeStruct>()`，Lua 新碼用 `data:toSkillChange()`。
- 帶事件的移除（`event_and_log = true`）先觸發 `EventLosingSkill`，data 同為 `SkillChangeStruct`；回傳 `true` 保留該實例，不移除也不觸發 `EventLoseSkill`。
- 舊監聽者會在每次實例獲得／失去時執行，語意不正確者列入人工審核（原盤點文件 `skill-instance-callsite-audit.md` 已刪除，見 git 歷史）。

#### 客戶端 UI

- 每個實例顯示獨立技能按鈕，按鈕內部 canonical key 使用 `skill#N`。
- 定義查詢前必須解析 baseName，不得向 Engine 查 `skill#N`；`#helper#2` 解析為 baseName=`#helper`、ID=2。
- 同名只有一個實例時按鈕顯示翻譯技能名、不顯示 ID；多於一個時顯示「翻譯技能名 #N」；1→2 或 2→1 時刷新全部同名按鈕標籤；按 instanceID 升序排列。
- 右方公開 log 永遠只顯示基礎技能名，不顯示 ID。

#### Card／CardUseStruct

- ViewAs／主動技能產生的卡牌有獨立 `skillInstanceID`；`skillName` 保持基礎名稱，不得改成 `skill#N`。
- instanceID 必須穿過 Card、CardUseStruct、客戶端回覆、伺服器驗證、事件及重播；新 UI 按鈕傳送精確 ID。
- 舊 Lua／AI 傳 0 時，伺服器解析為使用者最小的有效同名實例，沒有有效實例才拒絕；fallback 解析後立即寫回精確 ID，後續流程不得重新 fallback。
- 卡牌合法開始使用後，即使技能實例中途消失 CardUse 仍繼續完成；後續依賴已移除 instance state 的技能回調驗證失敗後跳過，不保留 state 副本或改用另一實例。

#### 同步與資訊邊界

- 初始化與重連由伺服器發送完整、依接收者權限裁切的 SkillInstance metadata snapshot；遊戲中用 acquire／detach 增量通知；客戶端不得自行分配 instanceID。
- 同步公開 metadata（含 `correct_state`／amount）。
- **`QVariantMap state` 為 owner-only 同步**：僅發送給持有者本人（snapshot／upsert metadata.`state` 及增量 set/remove/clear/replace）；其他座位不得收到他人私有 state。寫入走 `ServerPlayer` 對 `setSkillInstanceState*` 的覆寫自動 `notifySkillInstanceState`。
- 需要給所有人看的狀態仍用 mark、property 或專用通知（例如頭像 `&` display mark）。

#### 明確延後範圍

- EquipSkill 納入 Player SkillInstance；裝備繼續使用 card ID。
- 舊 TriggerSkill 逐實例遷移。
- 國戰所有技能類型與 related helper 的完整暗置有效性。
- 任意 instance state 的客戶端同步。

已確認的國戰最小規則：隱藏／暗置不重建實例；TriggerV2 cost/pay 成功後、`EventSkillInvoking` 前可明置來源。

## TriggerSkillV2 類定義

### 位置
- Header: `src/core/skill.h` 的 `class TriggerSkillV2`
- Implementation: [`src/core/skill.cpp`](../src/core/skill.cpp) 的 `TriggerSkillV2` 建構式與各虛方法

### 虛方法

#### 核心流程方法

| 方法 | 返回值 | 說明 |
|------|--------|------|
| `triggerable(event, room, player, data)` | `TriggerList` | 收集可觸發的技能 |
| `record(event, room, player, ctx)` | `void` | 記錄階段（每個現存玩家實例各一次，context 完整） |
| `cost(event, room, player, ctx)` | `bool` | 消耗階段（是否執行） |
| `pay(event, room, player, ctx)` | `bool` | 支付代價（`ctx.bypass_cost` 時跳過） |
| `effect(event, room, player, ctx)` | `bool` | 效果階段（是否中斷） |
| `effectTarget(event, room, player, ctx, target)` | `bool` | 逐目標效果（框架遍歷或 `manual_effect` 手動派發） |
| `trigger(event, room, player, data, owner)` | `bool` | 引擎入口；框架組裝 `SkillContext` 後走 record → cost → pay → effect |

#### 派送與記錄鉤子

下列鉤子決定 V2 技能在事件內的執行時序與記錄方式，舊 `TriggerSkill` 沒有對應介面；
從 legacy 遷移依賴相對順序或特殊記錄時機的技能前，必須先盤點（見 migration-guide §7.3）：

| 方法 | 返回值 | 說明 |
|------|--------|------|
| `recordEvent(event, room, target, data)` | `bool` | 自管記錄：每個 V2 定義、每個事件只呼叫一次（不逐 owner 實例）；回傳 true 即由技能自行完成記錄，框架跳過逐實例 `record()` |
| `recordsAtOwnerSeat()` | `bool` | 原生技能僅在 `record()` 對 `ctx.owner != target` 一律直接返回時，才可在建構函式設定 `m_recordAtOwnerSeat = true`。逐實例計步維持原規則，`recordEvent()` 及觸發候選仍照常執行。 |
| `usesEventPriority()` | `bool` | true 時本技能改在 legacy 迴圈按 `getPriority()` 分組、插回原 legacy 位置執行；`isEquipSkill()` 自動視同 true |
| `getPriority(event)` | `int` | 觸發優先序（`TriggerSkill` 預設 2）；V2 全體先於 legacy 執行、內部按此排序，遷移一個技能即改變事件內相對順序 |
| `acceptsRemovalEvent(event, data)` | `bool` | opt-in：接受（已驗證的）實例移除事件，不用於 revive 已退役實例 |
| `collectTriggerContexts(event, room, player, data, contexts)` | `bool` | opt-in：自訂觸發來源收集（供應精確來源／決策者）；false 走一般 owner 索引 |
| `triggerOrderPlayer(room, ctx)` | `ServerPlayer *` | 唯讀查詢 `askForTriggerOrder` 的決策者（預設 `ctx.owner`）。同一次選人按候選各查一次，回答後再核對。 |

### 觸發流程

```
triggerV2Skills(event, room, target, data)
    │
    ├─ 1. record()      ← 所有 V2 技能（不管是否 triggerable）
    │
    ├─ 2. triggerable() ← 收集可觸發技能
    │
    ├─ 3. mergeSkillNames() ← 合併同名技能（name*multiplier）
    │
    ├─ 4. askForTriggerOrder ← 玩家選擇
    │
    └─ 5. 對每個被選中的技能：
            │
            ├─ cost() → bool
            │     └─ 詢問是否發動 + 選目標
            │     └─ 返回 false 則跳過
            │
            ├─ trigger(EventSkillWillInvoke, ctx)    ← 公共事件
            │     └─ 註冊該事件的技能執行，可修改 ctx.is_canceled、ctx.bypass_cost
            │
            ├─ trigger(EventSkillPay, ctx)           ← 公共事件（若 bypass_cost = true 則跳過）
            │     └─ 可修改代價相關數值
            │
            ├─ pay() → bool（若 bypass_cost = true 則跳過）
            │     └─ 支付代價
            │     └─ 返回 false 則跳過
            │
            ├─ trigger(EventSkillTargetConfirming, ctx)  ← 公共事件
            │     └─ 註冊該事件的技能執行，可修改 ctx.updated_targets
            │
            ├─ trigger(EventSkillInvoking, ctx)     ← 公共事件
            │     └─ 註冊該事件的技能執行
            │
            ├─ trigger(EventSkillEffect, ctx)       ← 公共事件
            │     └─ 返回 true 則跳過全部效果
            │
            ├─ effect() → bool（若 EventSkillEffect 返回 true 則跳過）
            │     └─ 一次性效果
            │     └─ 可手動調用 skill:skillEffect(target) 處理目標
            │     └─ 若 ctx.manual_effect = true，框架不自動遍歷
            │     └─ 返回 true 表示 broken
            │
            ├─ if ctx.manual_effect == false and ctx.targets 不為空:
            │     │
            │     └─ for each target:
            │           │
            │           └─ skillEffect(target) → 內部觸發 EventSkillEffectTarget
            │                 └─ 若 EventSkillEffectTarget 未跳過，調用 effectTarget()
            │
            └─ trigger(EventSkillEffectFinished, ctx) ← 公共事件
```

### DrawNCards 改寫契約（DrawCardsSkill 遷移）

舊 `DrawCardsSkill::getDrawNum(player, n)` 可在回傳前做互動查詢、可回傳負數；V2 改寫規則：

- `events << DrawNCards`；`triggerable()` 篩 `DrawStruct.reason`（`"draw_phase"`／初始手牌 `"InitialHandCards"`）。
- 詢問進 `cost()`，結果存 `ctx.extra_data`。
- `effect()`（常配 `ctx.manual_effect = true` 的 `effectTarget`）從 `*ctx.original_data` 取出
  `DrawStruct`，改寫 `draw.num` 後**必須寫回** `*ctx.original_data`，後續摸牌流程才讀得到新值。
- 舊 `getPriority()` 或事件內相對順序依賴，以 `usesEventPriority()` + `getPriority()` 保留。

參考實作：`src/package/standard-generals.cpp` 的 `Tuxi`、`src/package/maotu.cpp` 的 `MTWeiqie`。

### skillEffect 方法

用於手動調用目標效果，觸發 `EventSkillEffectTarget`：

**簽名**：
```cpp
bool skillEffect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, 
                 SkillContext &ctx, ServerPlayer *target) const;
```

**Lua 調用**：
```lua
skill:skillEffect(event, room, player, ctx, target)
```

**完整範例**：
```lua
on_effect = function(skill, event, room, player, ctx)
    -- ctx 是 SkillContext 引用
    
    -- 一次性效果
    player:drawCards(1)
    
    -- 手動調用目標效果
    for _, target in sgs.qlist(ctx.targets) do
        skill:skillEffect(event, room, player, ctx, target)  -- 觸發 EventSkillEffectTarget + effectTarget
    end
    ctx.manual_effect = true  -- 標記已手動處理，框架不自動遍歷
    
    -- 清理資料
    -- ...
    
    return false
end
```

### ctx 傳遞方式

```cpp
SkillContext ctx;
ctx.skill_name = skillName;
ctx.invoker = p;
ctx.owner = target;
ctx.instanceID = instanceId;
ctx.current_event = EventSkillWillInvoke;

QVariant ctx_data = QVariant::fromValue(ctx);
trigger(EventSkillWillInvoke, room, p, ctx_data);
ctx = ctx_data.value<SkillContext>();  // 取回修改後的 ctx
```

## TriggerEvent 時機枚舉

**位置**: [`src/core/structs.h`](../src/core/structs.h) 的 `enum TriggerEvent`：`EventSkillWillInvoke`／`EventSkillPay`／`EventSkillTargetConfirming`／`EventSkillInvoking`／`EventSkillEffect`／`EventSkillEffectTarget`／`EventSkillEffectFinished`

| 枚舉值 | 觸發時機 | 典型應用 | data 類型 |
|--------|----------|----------|-----------|
| `EventSkillWillInvoke` | 代價支付前 | 封印技能 (`is_canceled=true`)、免費施放 (`bypass_cost=true`)、**強制多次觸發 (`multiplier`)** | `SkillContext` |
| `EventSkillPay` | 代價支付時 | 修改代價數值、代價類型 | `SkillContext` |
| `EventSkillTargetConfirming` | 目標確認 | 目標轉移（修改 `updated_targets`） | `SkillContext` |
| `EventSkillInvoking` | 正式宣告 | 觸發「技能發動後」的聯動技能 | `SkillContext` |
| `EventSkillEffect` | 效果執行前 | 替換效果（返回 `true` 跳過原效果） | `SkillContext` |
| `EventSkillEffectTarget` | 單目標效果前 | 對特定目標無效化（返回 `true` 跳過該目標） | `SkillContext` |
| `EventSkillEffectFinished` | 效果執行後 | 清理臨時數據、後續事件 | `SkillContext` |

## Lua 綁定

### LuaTriggerSkillV2

**位置**: [`src/core/lua-wrapper.h`](../src/core/lua-wrapper.h) 的 `class LuaTriggerSkillV2`

### 回调函数

#### 核心流程回調

| 欄位 | 類型 | 對應 C++ 方法 | 職責 |
|------|------|---------------|------|
| `can_trigger` | `LuaFunction` | `triggerable()` | 條件檢查 |
| `on_record` | `LuaFunction` | `record()` | 記錄階段 |
| `on_cost` | `LuaFunction` | `cost()` | 詢問是否發動 + 選目標 |
| `on_pay` | `LuaFunction` | `pay()` | 支付代價 |
| `on_effect` | `LuaFunction` | `effect()` | 一次性效果（無論有無目標都執行） |
| `on_effect_target` | `LuaFunction` | `effectTarget()` | 對單一目標執行效果 |
| `on_turn_broken` | `LuaFunction` | 回合被打斷 | - |
| `check_custom_usage` | `LuaFunction` | `checkCustomUsage()` | 自定義次數限制 |

### 候選的原生前置條件

`CreateTriggerSkillV2` 與 `CreateEquipSkillV2` 可宣告 `triggerable_filter`。只有在條件不符時，原本的 `can_trigger` 會直接返回空候選且沒有副作用，才可宣告該條件。引擎每次掃描都按當下的房間、持有與事件資料檢查。

- `triggerable_filter.events` 指定可產生候選的事件清單。`{}` 適用於只負責記錄的技能。外層 `events` 註冊的事件仍會派發 `on_record`。
- `mark_names` 僅在 `MarkChange`、`MarkChanged` 以當下的 `MarkStruct.name` 精確比對清單。若事件資料型別不符，交由 Lua 判斷。其他事件不受影響。
- `package` 指定必須啟用的套件。`any_owned` 指定房內必須至少有一席持有的技能。有效性、展示及精確實例由既有流程驗證。
- `target_owned = true` 適用於先要求通知席持有技能本身的回呼。按當下名稱查詢實例。隱藏、失效、可觸發與否仍由原回呼判斷。允許其他持有者代為觸發的技能不可使用。
- `before_except_skill` 只在 `BeforeCardsMove` 比對當前移牌原因的 `m_skillName`。完全相符時略過候選查詢。較早的攔截器改變原因後會重新判斷。
- `before_move_from` 只在 `BeforeCardsMove` 要求至少一張牌原本位於指定區域。查詢時讀目前的移牌資料，先前技能改動的來源區域仍有效。
- `move_active_target = true` 僅在 `CardsMoveOneTime` 檢查，通知席處於 `NotActive` 時略過候選查詢。
- `move_target_marks` 僅在 `CardsMoveOneTime` 要求通知席至少一個指定標記大於零。每次檢查均讀當前數值，未指定通知席時交回原回呼。
- `move_source = true` 在 `CardsMoveOneTime` 要求存在來源角色。從牌堆直接摸牌通常沒有來源角色。
- `move_endpoint_or_discard = true` 保留所有進入棄牌堆的通知。其他移牌沿用 `move_endpoint` 的來源或接收者比對。
- `partial_flag_after = {flag = "_InTempMoving", room_tag = "syext_globals_ensured"}` 只在指定房間標籤為真後，才用 `findPlayerWithFlag(flag, true)` 檢查有沒有含該片段的旗標。初始化尚未完成或標籤被移除時仍進入回呼。
- `any_flag` 指定 `room:getAllPlayers()` 至少有一席持有的完整旗標名稱。每次掃描均讀取當下旗標。
- `move_from`、`move_to`、`move_from_pile` 只用於 `CardsMoveOneTime`。同時填寫時，符合任一移牌條件即可繼續。資料型別無法原生讀取時，交由 Lua 判斷。
- `move_endpoint = true` 要求移牌通知席的 objectName 與來源或接收者相符。僅檢查 CardsMoveOneTime，沒有通知席或資料型別不符時保留回呼。可與位置條件併用。
- `move_card_property` 只用於 `CardsMoveOneTime`，可與上述位置條件併用。另須至少一張移動中的牌經 `sgs.Sanguosha:getCard(id):property(屬性名):toBool()` 判定為真。引擎逐次讀取當前牌號與屬性，遇到未知牌號交由 Lua 判斷。

一般 Lua V2 觸發技與裝備技可用 `record_filter` 宣告 `on_record` 執行的必要條件。條件須同時成立。只有原回呼在條件不符時沒有副作用，才可略過該回呼。引擎仍按原座次計入持有實例的派發步數。

- `package` 在記錄階段檢查當前套件是否啟用。
- `move_room_tag` 指定 `CardsMoveOneTime` 記錄必須先存在的房間標籤。只有取不到有效值才排除，空清單與布林假值仍由原回呼處理。其他事件照常執行。
- `before_recipient = true` 僅在 `BeforeCardsMove` 要求通知席與收牌者同名。`move_skill` 僅在 `CardsMoveOneTime` 比對當下的 `m_skillName`。兩者僅在移牌資料型別正確時篩選。
- `after_room_tag` 填寫初始化標籤。只有標籤為真時才套用事件、套件和移牌條件，保留首次及標籤清除後的初始化。限原記錄在其他條件不符且初始化完成時能直接返回的情況。
- `unless_skill_tag_prefix` 適用於只負責初始化的 `record_once` 記錄。將前綴與技能目前的名稱拼成房間布林標籤，標籤為真時略過該記錄。
- `unless_room_tag` 適用於只負責補掛實例的 `record_once` 記錄。房間初始化完成標籤為真時可略過。標籤移除後恢復執行。
- `owner_target_after` 填寫房間完成初始化的布林標籤名稱。標籤為真時，只保留持有者與通知席同名的實例記錄。沒有通知席時保留所有記錄。適用於先補掛全場技能、再核對通知席的 `on_record`。
- `events` 限定記錄的事件，例如 `record_filter = {events = {sgs.GameStart}}`，其他事件仍可進入 `can_trigger`。
- `move_source = true` 要求移牌有來源玩家。`move_from` 要求至少一張牌來自指定區域，`move_to` 要求目的區域相符。這三項只檢查 `CardsMoveOneTime`，同時指定時須全部符合。一般 V2 記錄與 `CreateRuleSkillV2` 的全域記錄均可使用。資料型別不符時保留回呼。
- `move_endpoint = true` 僅在 `CardsMoveOneTime` 比對當前通知對象與來源或接收者的 `objectName()`。沒有通知對象或事件資料型別不符時，保留原回呼。

`CreateRuleSkillV2` 的 `record_filter.move_any_mark` 只限制 `CardsMoveOneTime` 的規則記錄。當 `getAlivePlayers()` 無人持有該正值標記時略過記錄。有標記時保留逐席記錄次數。適用於確認無人持有該標記就不會產生任何效果的規則。

即使這些條件成立，技能仍需經過原本的 `can_trigger`、裝備來源與候選驗證。會在回呼內補掛技能、寫入狀態或轉交其他技能候選的分支，須保留其回呼入口。


### Lua 工廠函數

**位置**: [`lua/sgs_ex.lua`](../lua/sgs_ex.lua) 的 `sgs.CreateTriggerSkillV2` 工廠函數

```lua
sgs.CreateTriggerSkillV2 {
    name = "baGua",
    frequency = sgs.Skill_Compulsory,
    events = {sgs.DamageCaused, sgs.DamageInflicted},
    limit_scope = sgs.Skill_Limit_Round,
    max_usage_limit = 2,
    can_trigger = function(skill, event, room, player, data)
        -- data 是原始事件數據（QVariant*），可用 data:toDamage() 等方法轉換
        -- 返回格式: "skillName" 或 "player, skillName"
        return "baGua"
    end,
    on_cost = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用，直接修改即可
        -- 返回 true 表示執行效果
        return true
    end,
    on_effect = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用
        -- 可通過 ctx.original_data 訪問原始事件數據
        -- 返回 true 表示中斷事件
        return false
    end,
    priority = 1
}

-- 監聽技能發動時機的技能
sgs.CreateTriggerSkillV2 {
    name = "fengyin",
    frequency = sgs.Skill_Compulsory,
    events = {sgs.EventSkillWillInvoke},  -- 註冊監聽 EventSkillWillInvoke
    can_trigger = function(skill, event, room, player, data)
        -- 時機鉤子事件的 data 是 SkillContext
        local ctx = data:toSkillContext()
        if ctx.skill_name == "baGua" then
            return "fengyin"  -- 響應 baGua 的 willInvoke 時機
        end
        return false
    end,
    on_effect = function(skill, event, room, player, ctx)
        -- 時機鉤子事件的 ctx 也是 SkillContext
        ctx.is_canceled = true  -- 封印 baGua 技能
        -- 注意：ctx 是引用傳遞，直接修改即可，不需要 setValue
        return false
    end
}
```

### 參數傳遞規則

**重要**：不同回調函數的第 5 個參數類型不同！

| 回調函數 | 第 5 個參數 | 類型 | 說明 |
|----------|------------|------|------|
| `can_trigger` | `data` | `QVariant*` | 原始事件數據，可用 `data:toDamage()` 等方法轉換 |
| `on_record` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `on_cost` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `on_pay` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `on_effect` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `on_effect_target` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `on_turn_broken` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |
| `check_custom_usage` | `ctx` | `SkillContext*` | 技能上下文，引用傳遞 |

### SkillContext 引用傳遞

`ctx` 是 `SkillContext` 的引用（指針），**直接修改即可，不需要 `data:setValue(ctx)`**：

```lua
on_cost = function(skill, event, room, player, ctx)
    local target = room:askForPlayerChosen(player, room:getOtherPlayers(player), 
        "skill", "skill-invoke", true, true)
    if target then
        ctx.targets:append(target)  -- 直接修改，自動生效
        return true
    end
    return false
end
```

### ctx.targets 索引注意事項

**重要**：`ctx.targets` 是 `QList<ServerPlayer*>`，SWIG 綁定為 `SPlayerList`。

| 方法 | 索引方式 | 說明 |
|------|----------|------|
| `ctx.targets:first()` | 推薦 | 返回第一個元素 |
| `ctx.targets:last()` | 推薦 | 返回最後一個元素 |
| `ctx.targets:at(0)` | 0-based | 返回第一個元素 |
| `ctx.targets[1]` | ❌ 不推薦 | Lua 1-based 索引會調用 `QList::at(1)`，返回第二個元素或 nil |

**錯誤範例**：
```lua
-- ❌ 錯誤：ctx.targets[1] 在 Lua 中會調用 QList::at(1)，返回 nil（若只有一個元素）
local target = ctx.targets[1]

-- ✅ 正確：使用 first() 或 at(0)
local target = ctx.targets:first()
-- 或
local target = ctx.targets:at(0)
```

### ctx.extra_data 設置注意事項

`ctx.extra_data` 是 `QVariant` 類型。直接賦值整數可能不會正確工作。

**錯誤範例**：
```lua
-- ❌ 錯誤：直接賦值 int 可能不會正確轉換為 QVariant
ctx.extra_data = card_id
```

**正確範例**：
```lua
-- ✅ 正確：使用 setValue() 方法
ctx.extra_data:setValue(card_id)
```

### 訪問原始事件數據

在 `on_cost`、`on_effect` 等回調中，可通過 `ctx.original_data` 訪問原始事件數據：

```lua
on_effect = function(skill, event, room, player, ctx)
    -- ctx.original_data 是 QVariant*，指向原始事件數據
    local move = ctx.original_data:toMoveOneTime()
    -- 或其他類型轉換
    local damage = ctx.original_data:toDamage()
    return false
end
```

### 時機鉤子事件

對於 `EventSkillWillInvoke` 等時機鉤子事件：
- `can_trigger` 的 `data` 是 `SkillContext`（已包裝為 QVariant）
- 需用 `data:toSkillContext()` 轉換

```lua
can_trigger = function(skill, event, room, player, data)
    if event == sgs.EventSkillWillInvoke then
        local ctx = data:toSkillContext()  -- 時機鉤子事件需要轉換
        if ctx.skill_name == "targetSkill" then
            return "mySkill"
        end
    elseif event == sgs.DamageCaused then
        local damage = data:toDamage()  -- 基礎事件直接轉換
        -- ...
    end
    return false
end
```

## Lua triggerable 返回值格式

Lua 支援單一擁有者、多個擁有者和有序目標三種寫法。有序目標可與前兩種擁有者寫法搭配。

### 格式一：單一技能擁有者觸發

```lua
-- 單一技能
return "baGua"

-- 同一玩家的兩個同名觸發候選，以 + 分隔
return "baGua+baGua"

-- 指定玩家（返回兩個值）
return "baGua", ownerPlayer

-- 攜帶 instanceId（精確指定實例；N 須為該玩家有效實例 ID，
-- 可用 player:getSkillInstanceIds(skill:objectName()) 查得；
-- Skill 物件無 getInstanceId()，框架也會依 base name 自動展開有效實例）
return "baGua#" .. instance_id

-- 攜帶 multiplier（觸發多次）
return "baGua*3"
```

`"skillA+skillB"` 與 `"baGua+baGua"` 都合法，分別提供兩個不同名或同名的候選。對同一擁有者的同一實例，派發器共用觸發次數計數。要讓同一實例在同一事件中有兩次結算機會，使用 `"baGua*2"`。

### 格式二：多個技能擁有者可觸發

適用於「技能觸發者 ≠ 技能擁有者」的情況，如國戰的輸糧、骁果、襲射等。

#### 返回格式

```lua
-- 返回兩個字符串，用 | 分隔
-- 返回值 1：技能名列表（如 "shuliang|shuliang"）
-- 返回值 2：玩家 objectName 列表（如 "player1|player2")

return table.concat(trigger_list_skill, "|"), table.concat(trigger_list_who, "|")
```

#### ctx.owner vs ctx.invoker

| 欄位 | 格式一 | 格式二 |
|------|--------|--------|
| `ctx.owner` | 指定的玩家，預設為 `target` | 技能擁有者（返回值 2 中的玩家） |
| `ctx.invoker` | `target`（事件觸發者） | `target`（事件觸發者） |
| `on_cost(player)` | 技能擁有者 | **技能擁有者** |
| `on_cost(ctx.invoker)` | 事件觸發者 | **事件觸發者** |

#### 完整範例：襲射（s4_xishe）

```lua
s4_xishe = sgs.CreateTriggerSkillV2{
    name = "s4_xishe",
    events = {sgs.EventPhaseProceeding},
    can_trigger = function(skill, event, room, player, data)
        if player:getPhase() ~= sgs.Player_Start then return false end
        -- 格式二：收集所有可觸發的技能擁有者
        local skills, owners = {}, {}
        for _, owner in sgs.qlist(room:findPlayersBySkillName("s4_xishe")) do
            if owner:objectName() ~= player:objectName() and owner:isAlive()
               and player:getEquips():length() > 0 and owner:canDiscard(player, "e") then
                local ctx = sgs.SkillContext()
                ctx.invoker = owner; ctx.owner = owner
                local ids = owner:getSkillInstanceIds("s4_xishe")  -- Skill 無 getInstanceId
                ctx.instanceID = ids:length() > 0 and ids:at(0) or 0
                if skill:isUsable(ctx) then
                    table.insert(skills, "s4_xishe")
                    table.insert(owners, owner:objectName())
                end
            end
        end
        if #skills > 0 then return table.concat(skills, "|"), table.concat(owners, "|") end
        return false
    end,
    on_cost = function(skill, event, room, player, ctx)
        -- 格式二：player 是技能擁有者，ctx.invoker 是事件觸發者（開始階段的角色）
        local target = room:getCurrent()
        if room:askForSkillInvoke(player, "s4_xishe", ToData(target)) then
            ctx.targets:append(target)
            return true
        end
        return false
    end,
    on_effect_target = function(skill, event, room, player, ctx, target)
        local slash = sgs.Sanguosha:cloneCard("slash", sgs.Card_NoSuit, 0)
        slash:setSkillName("s4_xishe")
        slash:deleteLater()
        if player:canSlash(target, slash, false) then
            local use = sgs.CardUseStruct()
            use.card = slash; use.from = player; use.to:append(target)
            room:useCard(use)
        end
    end
}
```

#### 常見錯誤

```lua
-- ❌ 錯誤：循環內直接 return，只返回第一個擁有者
for _, owner in sgs.qlist(room:findPlayersBySkillName("s4_xishe")) do
    if condition then
        return "s4_xishe", owner  -- 只觸發第一個！
    end
end

-- ✅ 正確：收集所有擁有者後用格式二返回
local trigger_list_skill, trigger_list_who = {}, {}
for _, owner in sgs.qlist(room:findPlayersBySkillName("s4_xishe")) do
    if condition then
        table.insert(trigger_list_skill, "s4_xishe")
        table.insert(trigger_list_who, owner:objectName())
    end
end
if #trigger_list_skill > 0 then
    return table.concat(trigger_list_skill, "|"), 
           table.concat(trigger_list_who, "|")
end
return false
```

#### 返回值處理流程

| 步驟 | Lua 返回值 | SWIG 解析 | roomthread 處理 |
|------|------------|-----------|-----------------|
| 1 | `"skill1|skill2", "owner1|owner2"` | `TriggerList {[owner1]: ["skill1"], [owner2]: ["skill2"]}` | 遍歷 `TriggerList` 構建 `skillContexts` |
| 2 | - | - | `ctx.owner = owner1`, `ctx.invoker = target` |
| 3 | - | - | `askForTriggerOrder` 返回 `"skillName:ownerObjectName"` |
| 4 | - | - | 解析 `ownerObjectName`，找到對應 `selected_ctx` |
| 5 | - | - | `cost(skill_owner)` 使用 `ctx.owner` 作為 `player` |

#### askForTriggerOrder 返回格式

| 格式 | 返回值 | 解析結果 |
|------|--------|----------|
| 格式一 | `"skillName"` | `skillName`, `ownerObjectName = ""` |
| 格式二 | `"skillName:ownerObjectName"` | `skillName`, `ownerObjectName` |

#### 格式一 vs 格式二 TriggerList 對比

| 格式 | 返回值 1 | 返回值 2 | TriggerList 結果 |
|------|----------|----------|------------------|
| 格式一（單技能） | `"skillName"` | `nil` | `{[target]: ["skillName"]}` |
| 格式一（指定玩家） | `"skillName"` | `ServerPlayer*` | `{[ask_who]: ["skillName"]}` |
| 格式二（多擁有者） | `"skill1\|skill2"` | `"owner1\|owner2"` | `{[owner1]: ["skill1"], [owner2]: ["skill2"]}` |

#### 重要說明

1. 每個 `|` 分隔項對應一個擁有者，項內沿用格式一的 `+` 規則。
2. `ctx.owner` 由第二個返回值決定，`ctx.invoker` 仍是事件觸發者。
3. **格式二與格式一互斥**：第二返回值為字符串時按格式二解析；為 `ServerPlayer*` 或 `nil` 時按格式一解析

### 格式三：有序目標

`return "skillName->a+b", ownerPlayer` 為該擁有者指定目標 `a`、`b`。省略第二個返回值時，擁有者仍是事件觸發者。也可回傳 `"skillName->a+b|skillName->c", "owner1|owner2"`，讓兩個擁有者各自取得目標。

SWIG 先按 `|` 配對擁有者。每組在 `->` 之前的 `+` 分隔觸發候選，從 `->` 起保留整段交給 C++。例如 `"skillA+skillName->a+b"` 產生兩個候選，其中 `skillName` 的目標為 `a`、`b`。

每組最多一個 `->`，有序目標候選必須放在組尾。若同組有第二個 `->`（例如 `"a->x+b->y"`），SWIG 會記錄警告並忽略整組，其餘 `|` 分隔組照常解析。見[逐目標觸發](#逐目標觸發有序目標語法)。

## Instance ID 相關 API（現行）

### Skill 類（已無實例 ID API）

```cpp
// src/core/skill.h — Skill 為共享定義，不持有 instanceID
// getInstanceId() / getGlobalInstanceCount() 已刪除（m_instanceId 為死碼）
```

### Engine 類

```cpp
// src/core/engine.h
const TriggerSkill *getTriggerSkill(const QString &skill_name) const;
const TriggerSkill *getTriggerSkill(const QString &skill_name, int instanceId) const;
// 註：instanceId 參數僅為相容保留，實作直接回傳 getTriggerSkill(skill_name)
// （engine.cpp:2446-2449）；無 m_triggerSkillsByInstance 容器
```

### Player 類（玩家層實例 API）

```cpp
// src/core/player.h
int acquireSkill(const QString &skill_name, bool head = true, int instanceId = -1); // -1 = 自動分配
bool hasSkill(const QString &skill_name, bool include_lose = false) const;
bool hasSkill(const Skill *skill, bool include_lose = false) const;
void detachSkill(const QString &skill_name);          // 支援 "name#id" 精確移除
int createSkillInstance(const QString &skillName, SkillInstanceSource source, bool visible = true);
bool removeSkillInstance(const QString &skillName, int instanceID);
bool hasSkillInstance(const QString &skillName, int instanceID) const;
const SkillInstance *findSkillInstance(const QString &skillName, int instanceID) const;
QList<int> getSkillInstanceIds(const QString &skill_name) const;          // 含 innate 全部
QList<int> getValidSkillInstanceIds(const QString &skill_name) const;     // 過濾 isSkillInvalid
```

### Room::acquireSkill 行為

| 呼叫方式 | 行為 |
|---------|------|
| `acquireSkill(player, "baGua")` | `Player::acquireSkill` 自動分配新 instanceId（max+1） |
| `acquireSkill(player, "baGua#3")` | **無效**：`Sanguosha->getSkill("baGua#3")` 查找失敗直接回 0（守衛在 `src/server/skill-runtime-coordinator.cpp` 的 `SkillRuntimeCoordinator::acquireSkill`；`Room::acquireSkill` 於 `src/server/room.cpp` 委派） |
| `acquireSkill(player, skillPtr)` | 委派到 `acquireSkill(player, skill->objectName(), ...)`，同樣自動分配 |
| `Player::acquireSkill("baGua", head, 3)` | **精確指定 instanceId=3**（僅 Player 層第 3 參數支援；已存在同名同 ID 則自動重分配） |

## parseSkillName 格式解析

**位置**: `TriggerSkillV2::parseSkillName`（`src/core/skill.cpp`）；`#` 段實際解析委託 `SkillInstanceUtils::parseName`（`src/core/skill-instance-utils.cpp`，處理隱藏技能 `#` 開頭）

```
格式: source'name*multiplier#instanceId
```

| 範例 | skillName | source | multiplier | instanceId |
|------|-----------|--------|------------|------------|
| `baGua` | baGua | - | 1 | 0 |
| `baGua*2` | baGua | - | 2 | 0 |
| `sgs1'baGua*3` | baGua | sgs1 | 3 | 0 |
| `baGua#5` | baGua | - | 1 | 5 |
| `sgs1'baGua*2#3` | baGua | sgs1 | 2 | 3 |

## 重名技能處理

### 收集階段（Collection Phase）

```
skill_table[event] → [skillA_ptr, skillB_ptr]  (同名技能的不同實例)
```

### 合併階段（Merge Phase）

> 2026-05-19 起已移除 `mergeSkillNames()` 依賴；現行於 while 迴圈直接解析 `multiplier`（`skillName*N`），並以 `"skillName#instanceId"` 為 key 獨立計算 trigger_count。

### 選擇階段（Selection Phase）

- 玩家通過 `askForTriggerOrder` 選擇
- `askForTriggerOrder` 用於同一時機的武將技能排序（例如受到傷害後的 `yiji`、`jieming`）。global 規則／記錄／清理回呼在一般與裝備事件分組中均自動進入原有 cost／effect 流程，不因未宣告 `Compulsory` 而加入排序選單；暗將來源仍保留亮將同意。非 global 的 C++ 技能可呼叫 `setRuleResolution(true)` 取得同樣的規則結算（仍只隨持有者註冊；隱藏或無來源的 context 也略過技能觀察事件），例如裸衣已生效後的 `#luoyi` receipt。
- 名稱格式：`skillName*multiplier#instanceId`
- 實例定位透過玩家層 `Player::findSkillInstance(skillName, instanceID)`（非 Engine 技能查找）；`Engine::getTriggerSkill(name, instanceId)` 的 instanceId 參數僅為相容保留（見上節）

## 向後相容

| 場景 | 處理方式 |
|------|----------|
| 舊 TriggerSkill | `triggerable()` 返回 `bool`，不受影響 |
| `getTriggerSkill(name)` | 等同於 `getTriggerSkill(name, 0)` |
| Lua 返回不帶 `#` | instanceId 為 0，降級處理 |

## 與舊系統差異

| 項目 | 舊 TriggerSkill | TriggerSkillV2 |
|------|---------------|----------------|
| 觸發返回 | `bool triggerable()` | `TriggerList triggerable()` |
| 多目標 | 需自行遍歷 | 直接返回 `QMap<Player*, QStringList>` |
| 同名處理 | 字串合併 | instanceId 精確定位 |
| 流程分割 | `trigger()` 單一 | `cost()` + `effect()` 分離 |
| record 階段 | 無獨立鉤子 | `record()` 單獨方法 |
| 時機鉤子 | 無 | 5 個細粒度時機（willInvoke、targetConfirming、invoking、effect、effectFinished） |

## 技能數值系統 (Amount)

### 概述

`amount` 系統允許技能的數值被其他技能動態修改，支援 Roguelike 玩法和技能互動。

SkillContext 欄位：`amount`（基礎數值，預設 1，由 Room 依實例 current amount 填入）、`modified_amount`、`modified_amount_set`（顯式設定，含 0；用 `setModifiedAmount()`／`clearModifiedAmount()` 操作）。

### TriggerSkillV2 新增方法

| 方法 | 說明 |
|------|------|
| `getBaseAmount()` | 返回技能基礎數值，預設 1 |
| `getEffectiveAmount(ctx)` | 返回有效數值（`ctx.hasModifiedAmount()` 時用 `modified_amount`，否則用已填入的 `ctx.amount`；實作見 `src/core/skill.cpp` 的 `TriggerSkillV2::getEffectiveAmount`） |

### Lua 技能定義

```lua
s4_cangzhuo = sgs.CreateTriggerSkillV2{
    name = "s4_cangzhuo",
    base_amount = 1,  -- 可選，預設 1
    -- ...
    on_effect = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用
        local amount = skill:getEffectiveAmount(ctx)
        
        for _, p in sgs.qlist(ctx.targets) do
            for i = 1, amount do
                getYing(p)
            end
        end
        return false
    end
}
```

### 修改技能數值

其他技能可在 `EventSkillWillInvoke` 時機修改 `ctx.modified_amount`：

```lua
modifier = sgs.CreateTriggerSkillV2{
    name = "modifier",
    events = {sgs.EventSkillWillInvoke},
    can_trigger = function(skill, event, room, player, data)
        -- 時機鉤子事件的 data 是 SkillContext
        local ctx = data:toSkillContext()
        if ctx.skill_name == "s4_cangzhuo" then
            return "modifier"
        end
        return false
    end,
    on_effect = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用，直接修改
        ctx.modified_amount = (ctx.amount or 1) * 2  -- 雙倍效果
        return false
    end
}
```

### 數值優先級

```
getEffectiveAmount(ctx) 返回值：
1. ctx.modified_amount > 0 → 使用 modified_amount
2. ctx.amount > 0 → 使用 amount
3. 否則 → 使用 skill:getBaseAmount()
```

---

## 技能使用次數限制系統

**使用次數歸屬**: 以 `SkillInstanceRef`（`sourceRef`／`activationRef`，含 owner objectName + skillName + instanceID）為唯一鍵；`getUsageHolder()`（`src/core/skill.cpp` 的 `Skill::getUsageHolder`）依 ref 的 owner 解析實際持有者，無法解析時依 `owner` → `invoker` → `initiator` 順序找 Room 並記 `qWarning`。適用於放權等跨角色發動情境。

### SkillLimitScope 枚舉

**位置**: `src/core/skill.h`

```cpp
enum LimitScope {
    Limit_None,    // 無限制
    Limit_Round,   // 每輪限 X 次（Lua: sgs.Skill_Limit_Round）
    Limit_Turn,    // 每回合限 X 次（Lua: sgs.Skill_Limit_Turn）
    Limit_Phase,   // 每階段限 X 次（Lua: sgs.Skill_Limit_Phase）
    Limit_Game,    // 每場遊戲限 X 次（Lua: sgs.Skill_Limit_Game）
    Limit_Custom   // 自定義 Lua 邏輯限制（Lua: sgs.Skill_Limit_Custom）
};
```

### Mark 命名格式

實作：`SkillInstanceUtils::formatUsageMarkKey`（`src/core/skill-instance-utils.cpp`）＝ `Usage_技能名_實例ID{後綴}`；後綴由 `Skill::getUsageTagKey`（`src/core/skill.cpp`）依 scope 決定。

| Scope | Tag Key | 自動清除時機 |
|-------|---------|-------------|
| `Skill_Limit_Turn` | `Usage_技能名_實例ID-Clear` | 回合結束 |
| `Skill_Limit_Round` | `Usage_技能名_實例ID_lun` | 輪次結束 |
| `Skill_Limit_Phase` | `Usage_技能名_實例ID-{Phase}Clear`（Phase 來自 `setPhaseName`，未設時為 `-PhaseClear`） | 指定階段結束 |
| `Skill_Limit_Game` | `Usage_技能名_實例ID_game` | 整場不清除 |

**phase_name 可選值**：`"Start"`、`"Judge"`、`"Draw"`、`"Play"`、`"Discard"`、`"Finish"`（首字母大寫）

### 核心方法

**位置**: `src/core/skill.cpp`

| 方法 | 說明 |
|------|------|
| `getLimitScope()` | 返回限制類型，預設 `Limit_None` |
| `getMaxUsageLimit(ctx)` | 返回最大使用次數，預設 1 |
| `isUsable(ctx)` | 核心校驗：是否還有剩餘次數 |
| `addUsage(ctx)` | 增加使用次數（在技能發動成功後調用） |
| `resetUsage(ctx)` | 按 `ctx.owner/invoker + instanceID` 精確清除使用紀錄 |
| `resetUsage(owner, target)` | 舊版相容入口；清除該 owner 的預設（instanceID=0）紀錄 |
| `checkCustomUsage(ctx)` | 自定義 Lua 校驗，`Limit_Custom` 時調用 |
| `getUsageHolder(ctx)` | 返回次數歸屬者，預設 `owner` |
| `getUsageTagKey(ctx)` | 取得 Tag 鍵值 |

### `Limit_Custom` 規則

- C++ 技能可覆寫 `isUsable(ctx)`、`addUsage(ctx)` 或 `resetUsage(ctx)`，自行定義完整配額規則。
- Lua TriggerSkillV2 使用 `check_custom_usage(skill, ctx)` 決定能否發動；成功結算後由 `on_add_usage(skill, ctx)` 更新自訂狀態。
- `check_custom_usage` 發生 Lua 錯誤時會拒絕發動；`on_add_usage` 的錯誤只會中止該 callback，不能回滾已結算的技能。
- Custom 不使用引擎的 Mark key 或通用 reservation；若技能有重入需求，Lua/C++ 自訂規則必須自行處理 reservation。

### 使用流程

```
技能發動前
    │
    ├─ 1. isUsable(ctx)  ← 檢查是否還有剩餘次數
    │
    ├─ 2. cost()         ← 消耗階段
    │
    └─ 3. effect()        ← 效果階段
            │
            └─ addUsage(ctx)  ← 結算成功後增加使用次數
```

### C++ 範例

```cpp
class BaGuaSkill : public TriggerSkillV2 {
    Q_OBJECT
public:
    BaGuaSkill() : TriggerSkillV2("baGua") {
        events << DamageCaused << DamageInflicted;
    }

    LimitScope getLimitScope() const override {
        return Limit_Round;
    }

    int getMaxUsageLimit(const SkillContext &) const override {
        return 2;
    }

    TriggerList triggerable(TriggerEvent event, Room *room,
                           ServerPlayer *player, QVariant &data) const override {
        TriggerList result;
        if (player->hasSkill("baGua")) {
            SkillContext ctx;
            ctx.invoker = player;
            // 回傳 base name 即由框架展開有效實例；
            // 需精確指定時用 player->findSkillInstance / getSkillInstanceIds 取 ID
            if (isUsable(ctx)) {
                result[player] << "baGua";
            }
        }
        return result;
    }

    bool cost(TriggerEvent event, Room *room, ServerPlayer *player,
             SkillContext &ctx) const override {
        // ... 消耗階段邏輯
        return true;
    }

    bool effect(TriggerEvent event, Room *room, ServerPlayer *player,
               SkillContext &ctx) const override {
        addUsage(ctx);  // 結算成功後增加次數（usage ref 由框架自 ctx 解析）
        // ... 效果邏輯
        return false;
    }
};
```

### Lua 範例

```lua
local baGua = sgs.CreateTriggerSkillV2 {
    name = "baGua",
    frequency = sgs.Skill_Compulsory,
    events = {sgs.DamageCaused},
    limit_scope = sgs.Skill_Limit_Round,
    max_usage_limit = 2,
    check_custom_usage = function(skill, ctx)
        -- 自定義邏輯（可選）
        return true
    end,

    can_trigger = function(skill, event, room, player, data)
        if not player:hasSkill(skill:objectName()) then return false end
        local ctx = sgs.SkillContext()
        ctx.invoker = player
        local ids = player:getSkillInstanceIds(skill:objectName())
        ctx.instanceID = ids:length() > 0 and ids:at(0) or 0
        if not skill:isUsable(ctx) then return false end
        return "baGua"
    end,

    on_cost = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用
        return room:askForCard(player, ".|black", "@baGua", ctx.original_data)
    end,

    on_effect = function(skill, event, room, player, ctx)
        -- ctx 是 SkillContext 引用，直接修改
        local usageCtx = sgs.SkillContext()
        usageCtx.invoker = player
        usageCtx.owner = player
        usageCtx.instanceID = ctx.instanceID
        skill:addUsage(usageCtx)
        return false
    end
}
```

## 技能無效化系統 (SkillInvalidity)

### 概述

技能無效化系統用於臨時禁用 TriggerSkillV2，支援：
- 指定技能失效（可區分 instanceId）
- 全域失效（`"all"` 失效所有武將技能，裝備技除外）
- 來源追蹤（死亡/離場時自動清理）

### 與現有系統並行

本系統與 `InvaliditySkill`（透過 `Engine::correctSkillValidity()`）並行運作：
- `isSkillInvalid()` 同時檢查兩者
- `IgnoreInvalidity` 屬性可跳過本系統檢查
- 持有帶 `HolderIgnoresInvaliditySkills` 屬性的技能時，持有者的非裝備技能不受 `InvaliditySkill` 影響；記錄型無效化仍由 `EventSkillInvalidated` 決定

### 資料結構

#### Record 格式

```
"skillName#instanceId|sourceName|reason"
```

| 欄位 | 說明 |
|------|------|
| `skillName` | 技能名稱（可為 `"all"` 表示所有技能） |
| `instanceId` | 實例 ID（0 = 第一個實例，省略 `#0` 亦可） |
| `sourceName` | 造成失效的來源武將 objectName |
| `reason` | 失效原因描述 |

#### 匹配邏輯

| 輸入 | Record | 結果 |
|------|--------|------|
| `skillName="fire slash", instanceId=5` | `"fire slash#5\|src\|r"` | 匹配 ✓ |
| `skillName="fire slash", instanceId=5` | `"fire slash#0\|src\|r"` | 匹配 ✓（0 = 第一實例） |
| `skillName="fire slash", instanceId=5` | `"fire slash#3\|src\|r"` | 不匹配 ✗ |
| `skillName="all", instanceId=任意` | `"all\|src\|r"` | 匹配 ✓（不區分 instanceId） |

### 核心 API

#### Player 類

**位置**: `src/core/player.h` 的 `Player::isSkillInvalid` 兩個 overload

```cpp
bool isSkillInvalid(const Skill *skill) const;
bool isSkillInvalid(const QString &skill_name, int instanceId = 0) const;
```

#### Room 類

**位置**: `src/server/room.h` 的 `Room` 宣告：`addSkillInvalidity`／`removeSkillInvalidity`／`clearSkillInvalidityBySource`

```cpp
void addSkillInvalidity(ServerPlayer *target, const QString &skillName,
                        const QString &sourceName, const QString &reason,
                        int instanceId = 0);
void removeSkillInvalidity(ServerPlayer *target, const QString &skillName,
                           const QString &sourceName, const QString &reason,
                           int instanceId = 0);
void clearSkillInvalidityBySource(ServerPlayer *source);
```

### isEquipSkill 虛方法

**位置**: `src/core/skill.h` 的 `Skill::isEquipSkill` 虛方法

用於判斷是否為裝備技（裝備技不受 `"all"` 失效影響）：

| 子類 | 回傳值 |
|------|--------|
| `Skill` | `false`（預設） |
| `WeaponSkill` | `true` |
| `ArmorSkill` | `true` |
| `TreasureSkill` | `true` |

### 觸發過濾

**位置**: `src/server/roomthread.cpp` 的 `RoomThread::triggerV2Skills()`（`#` 解析走集中 helper）

在 `triggerV2Skills()` 中，`triggerable()` 返回的技能會經過 `isSkillInvalid()` 檢查（實作節錄）：

```cpp
QString baseName;
int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
skillName = baseName;
QList<int> instanceIds;
if (instanceId > 0) {
    if (p->hasSkillInstance(skillName, instanceId)
        && !p->isSkillInvalid(skillName, instanceId))
        instanceIds << instanceId;
} else {
    instanceIds = p->getValidSkillInstanceIds(skillName);
}
```

### 自動清理

**位置**: `src/server/gamerule.cpp` 的 `GameRule::trigger()` 內 `case BuryVictim`的 `clearSkillInvalidityBySource(player)`

當武將死亡時（`BuryVictim`），自動清理該武將造成的所有失效狀態：

```cpp
case BuryVictim: {
    // ...
    room->clearSkillInvalidityBySource(player);  // 新增
    // ...
}
```

### TriggerEvent 觸發

**位置**: `src/core/structs.h` 的 `enum TriggerEvent`：`EventSkillInvalidated`／`EventSkillValidityRestored`

新增兩個 TriggerEvent 用於監聽技能失效狀態變更：

| Event | 觸發時機 | Data 格式 |
|-------|----------|-----------|
| `EventSkillInvalidated` | 技能被無效化時 | `"skillName#instanceId"` |
| `EventSkillValidityRestored` | 技能恢復有效時 | `"skillName#instanceId"` |

#### 觸發時機

| 方法 | Event | 目標玩家 | 返回值作用 |
|------|-------|----------|-----------|
| `addSkillInvalidity()` | `EventSkillInvalidated` | `target` | 返回 `true` 可中止無效化 |
| `removeSkillInvalidity()` | `EventSkillValidityRestored` | `target` | - |
| `clearSkillInvalidityBySource()` | `EventSkillValidityRestored` | 受影響的存活玩家 | - |

#### Lua V2Skill 範例

```lua
-- 傾城技能：失效所有敵方武將技能，來源死亡時自動恢復
local Qingcheng = sgs.CreateTriggerSkillV2 {
    name = "qingcheng",
    events = {sgs.EventPhaseChanging, sgs.EventSkillInvalidated, sgs.EventSkillValidityRestored},

    can_trigger = function(skill, event, room, player, data)
        if event == sgs.EventPhaseChanging then
            if player:getPhase() == sgs.Player_Start and player:hasSkill("qingcheng") then
                return "qingcheng"
            end
        elseif event == sgs.EventSkillInvalidated then
            local invalidSkill = data:toString()
            if invalidSkill == "qingcheng" then
                -- 傾城啟動：失效所有敵方武將技能
                local source = room:findPlayerBySkillName("qingcheng")
                if source then
                    for _, p in sgs.qlist(room:getAlivePlayers()) do
                        if p:getRole() ~= source:getRole() then
                            room:addSkillInvalidity(p, "all", source:objectName(), "qingcheng_active")
                        end
                    end
                end
                return true  -- 確認無效化，不中止
            end
            -- 返回 true 可中止其他技能的無效化
            return true
        elseif event == sgs.EventSkillValidityRestored then
            local restoredSkill = data:toString()
            if restoredSkill == "qingcheng" then
                local source = room:findPlayerBySkillName("qingcheng")
                if source and source:isAlive() then
                    for _, p in sgs.qlist(room:getAlivePlayers()) do
                        if p:getRole() ~= source:getRole() then
                            room:removeSkillInvalidity(p, "all", source:objectName(), "qingcheng_active")
                        end
                    end
                end
            end
        end
        return false
    end,
}
```

### 客戶端同步

使用現有的 `S_COMMAND_UPDATE_SKILL` 命令通知客戶端技能狀態變更：

- 格式：`"skillName#instanceId"`
- 客戶端解析 `#` 取得 instanceId 來更新對應技能按鈕

### 使用範例

```cpp
// 使 target 的 "qingcheng" 技能失效（第一個實例）
room->addSkillInvalidity(target, "qingcheng", source->objectName(), "reason");

// 使 target 的 "qingcheng" 技能失效（指定實例 instanceId=5）
room->addSkillInvalidity(target, "qingcheng", source->objectName(), "reason", 5);

// 使 target 的所有武將技能失效（裝備技除外）
room->addSkillInvalidity(target, "all", source->objectName(), "qingcheng_active");

// 解除失效
room->removeSkillInvalidity(target, "qingcheng", source->objectName(), "reason");

// 武將死亡時自動調用 clearSkillInvalidityBySource() 清理
```

## 歷史

實例機制與使用次數／技能無效化系統（2026-05-08）；時機鉤子、數值系統、`cost`／`pay` 分離、`on_effect`／`on_effect_target` 與 `skillEffect`／`manual_effect`（2026-05-09～18）；動態重檢與 multiplier（2026-05-19）；回調參數文檔修正（2026-05-21）；格式二完整支援（2026-05-29）；跨角色強制多次觸發（2026-06-23）；實例模型重構——Skill 不再持有 instanceID，`Player::m_skillInstances` 為 SSOT（2026-07-16）。細節見 git 歷史。

---

## 動態重檢機制

### 概述

動態重檢機制允許技能在每次結算後重新評估 `can_trigger`，支援：
- 技能結算後狀態變化導致其他技能不再適合發動
- 根據傷害值等動態觸發多次

### 流程

```
while 循環：
    重新調用所有 v2 技能的 triggerable()
    解析 multiplier，加入對應數量的 SkillContext，並注入 trigger_count
    若 skillContexts 為空，break
    選擇技能 → 結算 → triggerCounts[key]++（不移除，下次循環重新決定）
```

`SkillContext.trigger_count` 是該技能實例在本次事件中已觸發的次數。`triggerCounts` 的 key 為 `(owner, skillName, instanceID)`，不同實例互不影響。

### multiplier 支援

`can_trigger` 可返回 `"skillName*multiplier"` 格式，系統會自動加入對應數量的 SkillContext：

```lua
-- 返回 "xxx*3" 表示觸發 3 次
can_trigger = function(skill, event, room, player, data)
    local damage = data:toDamage()
    if damage and damage.damage > 0 then
        return skill:objectName() .. "*" .. damage.damage
    end
    return false
end
```

### 跨角色強制多次觸發（maxMultipliers 機制）

`EventSkillWillInvoke` 攔截器可以直接修改目標技能的 `ctx.multiplier`，透過 `maxMultipliers` 天花板機制讓技能在本次事件中多觸發數次。

**運作原理**：

```
triggerV2Skills while 迴圈：
    → 解析 multiplier（來自 skillName*N 語法）
    → effectiveMultiplier = max(multiplier, maxMultipliers[key])
    → 若 trigger_count < effectiveMultiplier，建立 SkillContext
    → 選中技能 → EventSkillWillInvoke
    → 攔截者修改 ctx.multiplier（如 ctx.multiplier = 5）
    → maxMultipliers[key] = max(maxMultipliers[key], ctx.multiplier)
    → 下一輪迴圈自動讀取更高的天花板
    → 事件結束後 maxMultipliers 自動清除
```

**Lua 攔截範例**：

```lua
-- 技能 A：強制技能 B 多觸發 2 次
force_extra_skill = sgs.CreateTriggerSkill{
    name = "force_extra",
    events = {sgs.EventSkillWillInvoke},
    on_trigger = function(self, event, player, data)
        local ctx = data:toSkillContext()
        if ctx.skill_name == "skill_b" then
            -- 直接修改既有 multiplier，系統自動取天花板
            ctx.multiplier = ctx.multiplier + 2
            data:setValue(ctx:toVariant())
        end
    end
}
```

**關鍵語義**：
- 攔截者修改的是 `ctx.multiplier`（現有欄位），無需新增欄位
- 引擎使用 `qMax(原始multiplier, maxMultipliers[key])` 取天花板，支援多次疊加
- 生命週期為單次事件（while 迴圈內的 `maxMultipliers` 區域變數），事件結束自動清除
- 同一技能被多個攔截者修改時，取所有設定的最大值

multiplier 用法見上；`trigger_count` 由框架在重檢時注入，可用來限制手動觸發的次數。

**拒絕即結束**：任一次 `cost`／`on_cost` 返回 false，框架即消耗該技能實例本次事件剩餘的倍數次數。因此 `*N` 只用於每次相同的重複發動（如每 1 點傷害）；逐目標發動改用下方的有序目標語法。

### 逐目標觸發（有序目標語法）

`can_trigger`／`triggerable()` 可返回 `"skillName->a+b+c"`（以 `+` 串接角色 objectName；實例寫作 `skillName->a+b#instanceId`），裝備技與一般 V2 技能皆適用。C++ 解析器先取尾端的 `*N`、`#instanceId`，再取 `->` 的目標串。派發器把目標串按 `+` 拆開，每個目標各建一個 context，設定 `ctx.targets = {target}` 和 `ctx.preferredTarget = target`。有序分支逐目標派發，`*N` 不會重複同一目標。

一般技能的各目標互相獨立，可依任意順序處理，結算或拒絕一個只消耗該目標。裝備技沿用「選較後的目標視為放棄較前的目標」。已亮出的鎖定技每輪只提供第一個未處理的目標。`cost` 直接讀取 `ctx.preferredTarget`。

### 注意事項

1. **避免無限循環**：`can_trigger` 必須在適當條件下返回 `false`，否則會無限循環
2. **性能考量**：每次循環都會重新調用所有 v2 技能的 `triggerable()`
3. **實例獨立**：不同 instanceId 的技能實例，`trigger_count` 獨立計算

---

## SkillContext 擴展：choice 與 extra_data

### 概述

`SkillContext` 新增 `choice` 和 `extra_data` 欄位，支援跨階段傳遞選擇結果和額外資料。

`ctx.choice`（askForChoice 結果，string）、`ctx.extra_data`（QVariant 任意資料，設值用 `:setValue()`），可跨 cost／pay／effect 傳遞。

新增 `EventAskForChoice`：詢問選擇前觸發，其他技能可修改選項。

### 使用方式

#### on_cost：詢問選擇

```lua
on_cost = function(skill, event, room, player, ctx)
    local choices = {"option1", "option2", "beishui"}
    local choice = room:askForChoice(player, "skill", table.concat(choices, "+"))
    ctx.choice = choice  -- 存入 ctx
    return true
end
```

`on_pay` 依 `ctx.choice` 決定代價、`on_effect` 依 `ctx.choice` 分支執行（見下方規範與模式 B）；其他技能可在 `EventSkillPay` 等時機鉤子用 `data:toSkillContext().choice` 讀取。

---

## TriggerSkillV2 規範要求

### 1. 基本結構規範

#### 必填欄位

| 欄位 | 類型 | 說明 |
|------|------|------|
| `name` | `string` | 技能名稱（必須唯一） |
| `events` | `table` | 觸發事件列表 |

#### 可選欄位

| 欄位 | 類型 | 預設值 | 說明 |
|------|------|--------|------|
| `frequency` | `enum` | `Skill_NotFrequent` | 技能頻率 |
| `base_amount` | `int` | `1` | 技能基礎數值 |
| `limit_scope` | `enum` | `Limit_None` | 使用次數限制範圍 |
| `max_usage_limit` | `int` | `1` | 最大使用次數 |
| `priority` | `int` | `2` | 觸發優先級 |
| `global` | `bool` | `false` | 是否全局技能 |
| `waked_skills` | `string` | `""` | 覺醒後獲得的技能 |

### 2. 回調函數規範

| 回調 | 職責 | 返回值 |
|------|------|--------|
| `can_trigger` | 檢查可否觸發（先 `player:hasSkill(skill:objectName())`，再檢查事件條件） | `false`／`"skillName"`／`"skillName*multiplier"`／`"skillName", ownerPlayer` |
| `on_cost` | 詢問是否發動、選項、選目標（寫入 `ctx.choice`、`ctx.targets`） | `true` 繼續／`false` 取消 |
| `on_pay` | 支付代價（可依 `ctx.choice` 而異）；支付後須檢查玩家是否存活 | `true` 繼續／`false` 取消 |
| `on_effect` | 一次性效果，有無目標都執行；發送日誌 `sendCompulsoryTriggerLog`／`broadcastSkillInvoke`，數值用 `getEffectiveAmount(ctx)` | `true` 中斷事件／`false` 繼續 |
| `on_effect_target` | 對單一目標執行效果；先檢查目標存活 | 同上 |

```lua
can_trigger = function(skill, event, room, player, data)
    if not player:hasSkill(skill:objectName()) then return false end
    if event == sgs.Damaged then
        local damage = data:toDamage()
        if not damage or damage.damage < 1 then return false end
        return skill:objectName() .. "*" .. damage.damage
    end
    return false  -- 每條路徑都要有明確返回
end
```

### 3. 數值系統規範

效果數值一律用 `skill:getEffectiveAmount(ctx)`；需要覆蓋時在 `on_cost` 或其他階段設 `ctx.modified_amount`。

### 4. 目標處理規範

- **自動遍歷**：不設 `ctx.manual_effect`，框架遍歷 `ctx.targets` 並逐一調用 `on_effect_target`。
- **手動遍歷**：`ctx.manual_effect = true`，自行排序後對每個目標呼叫 `skill:skillEffect(event, room, player, ctx, p)`（見模式 A）。

### 5. 常見模式範例

#### 模式 A：單目標＋手動遍歷（包含自己一起結算）

```lua
s4_cangzhuo = sgs.CreateTriggerSkillV2{
    name = "s4_cangzhuo",
    events = {sgs.CardsMoveOneTime},
    frequency = sgs.Skill_Frequent,
    base_amount = 1,
    can_trigger = function(skill, event, room, player, data)
        if not player:hasSkill("s4_cangzhuo") then return false end
        -- 條件檢查...
        return "s4_cangzhuo"
    end,
    on_cost = function(skill, event, room, player, ctx)
        local target = room:askForPlayerChosen(player, room:getOtherPlayers(player),
            "s4_cangzhuo", "s4_cangzhuo-invoke", true, true)
        if not target then return false end
        ctx.targets:append(target)
        return true
    end,
    on_effect = function(skill, event, room, player, ctx)
        room:broadcastSkillInvoke("s4_cangzhuo")
        ctx.manual_effect = true
        local targets = sgs.SPlayerList()
        targets:append(player)
        for _, t in sgs.qlist(ctx.targets) do targets:append(t) end
        room:sortByActionOrder(targets)
        for _, p in sgs.qlist(targets) do skill:skillEffect(event, room, player, ctx, p) end
        return false
    end,
    on_effect_target = function(skill, event, room, player, ctx, target)
        for i = 1, skill:getEffectiveAmount(ctx) do getYing(target, skill:objectName()) end
        return false
    end,
}
```

多目標＋動態數值（如 `s4_lizhan`）：`can_trigger` 返回 `"s4_lizhan*" .. damage.damage`；`on_cost` 選完目標後設 `ctx.modified_amount = ctx.targets:length()`；`on_effect` 以 `getEffectiveAmount(ctx)` 取值。

#### 模式 B：選擇分支（cost 選擇 → pay 代價 → effect 分支）

```lua
s4_zhiji = sgs.CreateTriggerSkillV2{
    name = "s4_zhiji",
    events = {sgs.EventPhaseProceeding},
    frequency = sgs.Skill_Compulsory,
    waked_skills = "guanxing+kanpo",
    base_amount = 1,
    can_trigger = function(skill, event, room, player, data)
        if not player:hasSkill("s4_zhiji") or player:getPhase() ~= sgs.Player_Start then return false end
        return "s4_zhiji"
    end,
    on_cost = function(skill, event, room, player, ctx)
        ctx.choice = room:askForChoice(player, "s4_zhiji",
            "s4_zhiji_guanxing+s4_zhiji_kanpo+beishui", ctx.original_data)
        return true
    end,
    on_pay = function(skill, event, room, player, ctx)
        if ctx.choice == "beishui" then
            local damage = sgs.DamageStruct()
            damage.from = player; damage.to = player
            damage.damage = skill:getEffectiveAmount(ctx)
            room:damage(damage)
            if not player:isAlive() then return false end  -- 死亡則不執行 effect
        end
        return true
    end,
    on_effect = function(skill, event, room, player, ctx)
        room:sendCompulsoryTriggerLog(player, "s4_zhiji")
        room:broadcastSkillInvoke("s4_zhiji")
        if ctx.choice ~= "s4_zhiji_kanpo" then room:acquireNextTurnSkills(player, "s4_zhiji", "guanxing") end
        if ctx.choice ~= "s4_zhiji_guanxing" then room:acquireNextTurnSkills(player, "s4_zhiji", "kanpo") end
        return false
    end,
}
```

#### 模式 C：多事件（改寫事件資料後須 `setValue` 寫回）

```lua
s4_banjiang = sgs.CreateTriggerSkillV2{
    name = "s4_banjiang",
    events = {sgs.Damaged, sgs.DrawNCards},
    frequency = sgs.Skill_Compulsory,
    base_amount = 1,
    can_trigger = function(skill, event, room, player, data)
        if not player:hasSkill("s4_banjiang") then return false end
        if event == sgs.Damaged then
            local damage = data:toDamage()
            if damage and damage.damage > 0 then return "s4_banjiang*" .. damage.damage end
        elseif event == sgs.DrawNCards then
            if data:toDraw().reason == "draw_phase" and player:getMark("s4_banjiang_draw-SelfdrawClear") > 0 then
                return "s4_banjiang"
            end
        end
        return false
    end,
    on_effect = function(skill, event, room, player, ctx)
        room:sendCompulsoryTriggerLog(player, "s4_banjiang")
        if event == sgs.Damaged then
            room:addPlayerMark(player, "s4_banjiang_draw-SelfdrawClear", skill:getEffectiveAmount(ctx))
        elseif event == sgs.DrawNCards then
            local draw = ctx.original_data:toDraw()
            draw.num = draw.num + player:getMark("s4_banjiang_draw-SelfdrawClear")
            ctx.original_data:setValue(draw)  -- 必須寫回，後續摸牌流程才讀得到
        end
        return false
    end,
}
```

### 6. 常見錯誤

- `can_trigger` 沒先檢查 `player:hasSkill(skill:objectName())`，或某條路徑漏寫 `return false`。
- `on_pay` 造成傷害／流失體力後沒檢查 `player:isAlive()`，玩家死亡仍進入 `on_effect`。
- 改寫 `ctx.original_data:toXxx()` 取出的結構後忘記 `ctx.original_data:setValue(...)` 寫回。
- 其餘參數與寫法錯誤見「Lua 回調函數參數詳解」。

### 7. 效能優化建議

`can_trigger` 先檢查最便宜的條件並盡早返回；計算結果存入 `ctx.extra_data` 避免重複；多次觸發用 multiplier 而非手動循環；目標在 `on_cost` 就篩選好，減少 `on_effect_target` 內的檢查。

