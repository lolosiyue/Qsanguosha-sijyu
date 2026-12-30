# Lua 擴展規範 (Extension Specification)

本文件記錄 `extensions/` 下 Lua 腳本的撰寫慣例、API 用法與最佳實踐。

技能實例 state 可在 setter 最後指定 `sgs.SkillStatePublic`／`sgs.SkillStatePrivate`，省略時為私有；
用法與生命週期見[Skill state 可見性介面](skill-description-instances.md#skill-state-可見性介面)。

> 本文行號為 2026-09-06 實測，僅供輔助對照；Lua／C++ 檔案重構後行號會漂移，請一律以符號／工廠函式名搜尋定位。

---

## 1. 檔案結構

```
1. 模組宣告（module() 或無）
2. Package 建立
3. 自訂輔助函數
4. 武將定義（sgs.General）
5. 技能定義（sgs.CreateTriggerSkill 等）
6. 卡牌定義（sgs.CreateSkillCard 等）
7. 技能綁定（addSkill / addRelateSkill / insertRelatedSkills）
8. 全域技能註冊（sgs.SkillList + addSkills）
9. 翻譯表（sgs.LoadTranslationTable）
```

---

## 2. 模組宣告

### 風格 A：舊式 `module()`（部分檔案使用）

```lua
module("extensions.meizl", package.seeall)
```

此寫法依賴 `CreateLuaState` 安裝的相容層（[`src/core/util.cpp`](../src/core/util.cpp) 提供 legacy `module()` 與 `package.seeall`），於 Lua 5.4 執行期仍可運作。

### 風格 B：無 `module()`（新檔案皆此風格）

直接以 `sgs.Package` 開頭，無需模組宣告。

**建議新檔案使用風格 B。**

---

## 3. Package 建立

```lua
-- 武將包
extension = sgs.Package("my_pack", sgs.Package_GeneralPack)

-- 卡牌包
extension_card = sgs.Package("my_card", sgs.Package_CardPack)

-- 省略類型參數（預設 GeneralPack）
extension = sgs.Package("my_pack")
```

### Package 類型常數

| 常數 | 說明 |
|------|------|
| `sgs.Package_GeneralPack` | 武將包 |
| `sgs.Package_CardPack` | 卡牌包 |

### 多 Package 慣例

```lua
extension = sgs.Package("main_pack", sgs.Package_GeneralPack)
extension_sub = sgs.Package("main_pack_sub", sgs.Package_GeneralPack)
extension_card = sgs.Package("main_pack_card", sgs.Package_CardPack)
```

Package 變數賦值後即向引擎註冊，無需手動呼叫 `addPackage`。

---

## 4. 武將定義 (General)

### 建構子

```lua
sgs.General(package, name, kingdom, max_hp, is_female, hidden)
```

| 參數 | 類型 | 說明 |
|------|------|------|
| `package` | `sgs.Package` | 所屬 Package 物件 |
| `name` | `string` | 內部名稱（同時為翻譯表鍵值） |
| `kingdom` | `string` | 勢力：`"wei"` `"shu"` `"wu"` `"qun"` `"god"` `"magic"` 等 |
| `max_hp` | `number` / `string` | 體力上限 |
| `is_female` | `boolean` | `true` 女性，省略/`false` 男性 |
| `hidden` | `boolean` | 是否隱藏（預設 `false`） |

### 範例

```lua
my_guanyu = sgs.General(extension, "my_guanyu", "shu", 4, true)
my_caocao = sgs.General(extension, "my_caocao$", "wei", 4)       -- 主公（尾綴 $）
my_god = sgs.General(extension, "my_god", "god", 3, false, true) -- 隱藏
```

### 命名慣例

`{包前綴}_{武將名}`，例如 `meizldaqiao`、`blood_zhaozilong`、`sk_zhangning`。

主公標記在內部名稱尾綴 `$`。

---

## 5. 技能定義

### 5.1 TriggerSkill（最常用）

```lua
skill_name = sgs.CreateTriggerSkill {
    name = "skill_name",
    frequency = sgs.Skill_NotFrequent,   -- 頻率常數
    events = { sgs.Damaged },            -- 事件表（單一事件可用 number）
    priority = 3,                        -- 優先級（可選）
    global = true,                       -- 全域觸發器（可選）
    view_as_skill = some_vs,             -- 關聯轉化技（可選）
    limit_mark = "@mark_name",           -- 限定技標記（可選）
    waked_skills = "skill1,skill2",      -- 覺醒後獲得技能（可選）
    change_skill = true,                 -- 變換技能（可選）
    limited_skill = true,                -- 限定技（可選）
    hide_skill = true,                   -- 隱藏技能（可選）
    shiming_skill = true,                -- 使命技（可選）
    guhuo_type = "H",                    -- 蠱惑對話框類型（可選）
    juguan_type = "@@pattern",           -- 距關對話框（可選）
    dynamic_frequency = function(self, player) ... end,  -- 動態頻率（可選）
    on_trigger = function(self, event, player, data)
        -- 4 參數風格：self, event, player, data
        local room = player:getRoom()
        -- ...
        return false  -- 返回 false 不中斷事件鏈；true 中斷
    end,
    can_trigger = function(self, target)
        return target and target:isAlive()
    end,
    can_wake = function(self, player)
        return player:getMark("skill_name") == 0
    end,
}
```

**也可以使用 5 參數風格（room 直接傳入）：**

```lua
on_trigger = function(self, event, player, data, room)
    -- room 已從 player:getRoom() 取得，可直接使用
end
```

### 頻率常數

| 常數 | 說明 |
|------|------|
| `sgs.Skill_NotFrequent` | 一般主動技（預設） |
| `sgs.Skill_Frequent` | 可選發動 |
| `sgs.Skill_Compulsory` | 鎖定技 |
| `sgs.Skill_Limited` | 限定技（須搭配 `limit_mark`） |
| `sgs.Skill_Wake` | 覺醒技（須搭配 `waked_skills`） |

### 5.2 TriggerSkillV2（V2 技能系統）

```lua
skill_name = sgs.CreateTriggerSkillV2 {
    name = "skill_name",
    frequency = sgs.Skill_NotFrequent,
    events = { sgs.Damaged },
    global = true,
    view_as_skill = some_vs,
    limit_mark = "@mark",
    priority = 3,
    waked_skills = "skill1",            -- 覺醒後獲得技能
    change_skill = true,                -- 變換技能
    hide_skill = true,                  -- 隱藏技能
    shiming_skill = true,               -- 使命技
    base_amount = 1,                    -- 基礎數值
    limit_scope = 1,                    -- 限制範圍
    max_usage_limit = 1,                -- 最大使用次數
    phase_name = "Play",                -- 限制標記清理階段（首字母大寫）
    get_usage_ref = function(self, ctx) -- 選用；預設按 activation instance 計數
        return ctx:getSourceRef()        -- attached 入口共用 root 配額時才覆寫
    end,
    -- V2 特有回調
    on_record = function(self, event, player, data) end,           -- 記錄階段
    on_cost = function(self, event, player, data, ask_who) ... end,      -- 消耗階段
    on_pay = function(self, event, player, data, ask_who) ... end,      -- 支付階段
    on_effect = function(self, event, player, data, ask_who) ... end,   -- 效果階段
    on_effect_target = function(self, event, player, data, ask_who) ... end,  -- 目標效果
    on_turn_broken = function(self, event, player, data, ask_who) ... end,   -- 中斷回調
    can_trigger = function(self, target) ... end,
    check_custom_usage = function(self, ctx) ... end, -- Limit_Custom 的可用性
    on_add_usage = function(self, ctx) ... end,       -- Limit_Custom 成功後提交
    on_shiming_success = function(self, room, player, ref) ... end,
    on_shiming_fail = function(self, room, player, ref) ... end,
    dynamic_frequency = function(self, player) ... end,
}
```

參考 `docs/TriggerSkillV2系統說明.md` 獲取完整 V2 流程說明。

使命狀態 API 現在只接受精確 `SkillInstanceRef`（通常為 `ctx:getActivationRef()`）。
事件資料用 `data:toSkillInstanceRef()`；完成回調的第四參數為同一 ref。
詳見 [使命技實例 API 與遷移清單](shiming-skill-instances.md)。

配額引用規則：

| 設定 | 行為 |
|------|------|
| 不提供 `get_usage_ref` | 使用 `ctx:getActivationRef()`；每個實際技能入口獨立計數 |
| callback 回傳 `ctx:getSourceRef()` | 同一 root 派生的 attached 入口共用次數 |
| callback error、nil 或非 `SkillInstanceRef` | fail-closed，技能不可用 |

`get_usage_ref` 必須是無副作用的純查詢；不得自行修改 mark、player、Room 或 `ctx`。舊
`usage_identity` 已移除，factory 會回報遷移提示。

### 5.2.1 ViewAsSkillV2（主動技 V2）

```lua
skill_name = sgs.CreateViewAsSkillV2 {
    name = "skill_name",
    n = 0,                              -- 選用；預設 0，提交時須恰好選 n 張
    response_or_use = false,            -- 選用；沿用 ViewAsSkill 的 response-or-use 語意
    expand_pile = "pile,#temporary",    -- 選用；以逗號分隔多個展開來源
    guhuo_type = "lrd",                 -- 選用；GuhuoDialog 類型
    juguan_type = "slash,duel",         -- 選用；JuguanDialog 卡牌名稱
    tiansuan_type = "hp,hand",          -- 選用；TiansuanDialog 選項
    base_amount = 2,                    -- 選用；預設 1
    on_effect = function(self, ctx)
        local amount = self:getEffectiveAmount(ctx)
        -- 使用 amount 執行效果
        return nil -- nil 等同 ContinueEffects
    end,
}
```

`guhuo_type`、`juguan_type`、`tiansuan_type` 與 legacy `CreateViewAsSkill` 使用相同格式及優先順序；
同一技能只應設定其中一種。直接建立 `CreateViewAsSkillV2` 時，客戶端會透過該技能的
`getDialog()` 進入既有 Guhuo modal、Juguan Dashboard presenter 或 Tiansuan dialog 流程。

`expand_pile` 沿用 legacy `ViewAsSkill` 的 UI 與伺服器權威語意：

| 格式 | 展開來源 |
|---|---|
| `pile` | 發動者自己的同名特殊牌堆 |
| `#reason` | `Room::notifyMoveToPile(..., reason, ..., true)` 建立的暫時偽牌堆 |
| `%pile` | 其他存活角色的同名特殊牌堆 |
| `/CardClass/label` | 其他存活角色中符合 `CardClass` 的裝備；`label` 只作 UI 標題 |

多個來源以逗號分隔，例如 `"stars,#temporary,%rice,/Horse/other_horses"`。V2 伺服器會以同一前綴規則
重建合法 ID 集合，再逐張重跑 `can_select_card`；不能藉客戶端提交未展開的牌。自訂
`can_select_card` 若要判斷候選牌是否來自展開來源，可使用
`skill:getExpandPileCardIds(request:getInitiator()):contains(card:getEffectiveId())`，此查詢在 client／server
皆使用相同語意。設定 `response_or_use = true` 時，既有 `wooden_ox`／`&` 手牌牌堆亦納入權威驗證。

通用 `ActiveSkillCard` 在 `will_throw_selected_cards = true`（預設）時，會再次確認全部副牌仍位於
發動者的 `he`、response-or-use 手牌牌堆或上述展開來源，然後按實際來源一次原子移入棄牌堆；任一張
失效即整次支付失敗且不移動任何牌。若牌應交換、置頂、交給他人或不消耗，必須設定
`will_throw_selected_cards = false` 並自行實作 `pay`。

`n` 是 `ViewAsSkillV2` 的原生固定選牌張數。省略 `can_select_card` 與
`card_selection_feasible` 時，框架允許選至 `n` 張，並只在恰好選滿 `n` 張時允許提交：

```lua
multi_card_skill = sgs.CreateViewAsSkillV2 {
    name = "multi_card_skill",
    n = 3,

    can_activate = function(skill, request)
        return request:getReason() == sgs.CardUseStruct_S_CARD_USE_REASON_PLAY
            and request:getInitiator():getCardCount(true) >= 3
    end,

    -- 省略 create_card 時，由框架建立並綁定通用 ActiveSkillCard。
}
```

若允許選擇 1 至 3 張，則 `can_select_card` 使用 `< 3`，
`card_selection_feasible` 使用 `length() >= 1 and length() <= 3`。不要在
`can_activate` 要求「目前已選滿 n 張」；技能按鈕首次檢查時 request 尚未包含選牌。

Lua AI 統一升級既有入口：出牌階段空閒發動使用 request-aware `ai_fill_skill`／
`ai_skill_use_func`；特定 `askForUseCard`／回應詢問使用可回傳舊字串或結構化結果的
`ai_skill_use[pattern]`；回應牌列舉沿用 `ai_cardsview`／`ai_cardsview_valuable`，並以第 4 個
選用參數接收 request。舊 callback 簽名與回傳格式維持相容。完整範例見
[Lua AI 撰寫規範 §4.12](lua-ai-spec.md#412-viewasskillv2-主動技決策)。

Lua 效果 callback 統一使用 `on_effect`、`on_effect_target`、
`on_effect_target_group`；舊的 `effect`、`effect_on_target`、
`effect_on_target_group` 不再接受。需要由 `on_effect` 自行控制逐目標處理時，可使用：

```lua
on_effect = function(skill, ctx)
    ctx.manual_effect = true
    for _, target in sgs.qlist(ctx.targets) do
        local flow = skill:skillEffect(ctx, target)
        if flow == sgs.ViewAsSkillV2_FinishSkill then
            return flow
        end
    end
end,

on_effect_target = function(skill, ctx, target)
    target:drawCards(1, skill:objectName())
end,
```

`skill:skillEffect(ctx, target)` 會先觸發 `EventSkillEffectTarget`，未被跳過時再執行
`on_effect_target`。設定 `ctx.manual_effect = true` 後，框架不再自動遍歷目標；
`on_effect_target_group` 只用於 `target_effect_mode = WholeTargetGroup` 的自動群組效果。

框架在 Play、純回應及配額檢查 context 建立時把 `base_amount` 寫入 `ctx.amount`。
`getEffectiveAmount(ctx)` 依序採用正數 `ctx.modified_amount`、正數 `ctx.amount`，最後回退
`base_amount`；其他技能可在 `EventSkillWillInvoke` 修改 `ctx.modified_amount`。

通用 `ActiveSkillCard` 的 UI 目標選擇會委派給 `can_select_target`／`targets_feasible`；
legacy `ViewAsSkill`／`SkillCard` 仍沿用 `viewFilter`／`viewAs`／Card target API。若
`create_card` 返回 Slash 等普通卡，客戶端目標預覽仍使用該普通卡本身的目標規則。

### 5.3 ViewAsSkill（轉化技）

```lua
skill_name = sgs.CreateViewAsSkill {
    name = "skill_name",
    n = 2,                                    -- 所需卡牌張數
    response_pattern = "@@pattern",            -- 回應模式（可選）
    response_or_use = true,                    -- 回應或使用（可選）
    expand_pile = "pile_name",                 -- 擴展牌堆名（可選）
    frequency = sgs.Skill_NotFrequent,         -- 頻率（可選）
    limit_mark = "@mark",                      -- 限定標記（可選）
    guhuo_type = "H",                          -- 蠱惑類型（可選）
    view_filter = function(self, selected, to_select)
        return not to_select:isEquipped()
    end,
    view_as = function(self, cards)
        if #cards ~= 2 then return nil end
        local card = sgs.SkillCard():clone()
        card:addSubcard(cards[1])
        card:addSubcard(cards[2])
        card:setSkillName(self:objectName())
        return card
    end,
    enabled_at_play = function(self, player)
        return not player:hasUsed("#card_name")
    end,
    enabled_at_response = function(self, player, pattern)
        return pattern == "@@some_pattern"
    end,
    enabled_at_nullification = function(self, player)
        return true
    end,
    should_be_visible = function(self, player)
        return true
    end,
}
```

### 5.4 OneCardViewAsSkill（單卡轉化）

```lua
skill_name = sgs.CreateOneCardViewAsSkill {
    name = "skill_name",
    filter_pattern = ".|black",                -- 過濾模式
    view_filter = function(self, to_select)    -- 或自訂過濾
        return to_select:isRed()
    end,
    view_as = function(self, card)
        local slash = sgs.Sanguosha:cloneCard("slash", card:getSuit(), card:getNumber())
        slash:setSkillName(self:objectName())
        slash:addSubcard(card:getId())
        return slash
    end,
    enabled_at_play = function(self, player)
        return not player:hasUsed("#slash")
    end,
}
```

### 5.5 ZeroCardViewAsSkill（零卡轉化）

```lua
skill_name = sgs.CreateZeroCardViewAsSkill {
    name = "skill_name",
    view_as = function(self)
        return skill_card:clone()
    end,
    enabled_at_play = function(self, player)
        return not player:hasUsed("#skill_name") and not player:isKongcheng()
    end,
    enabled_at_response = function(self, player, pattern)
        return pattern == "@@pattern"
    end,
}
```

### 5.6 CreateSkillCard

```lua
skill_card = sgs.CreateSkillCard {
    name = "skill_card_name",
    skill_name = "skill_name",                 -- 關聯技能名（可選）
    target_fixed = false,                      -- 無需目標
    will_throw = true,                         -- 使用後棄置
    handling_method = sgs.Card_MethodNone,     -- 處理方式（可選）
    can_recast = true,                         -- 可重鑄（可選）
    mute = true,                               -- 靜音（可選）
    filter = function(self, targets, to_select, player)
        if #targets > 0 then return false end
        return to_select:objectName() ~= player:objectName()
    end,
    feasible = function(self, targets)
        return #targets == 1
    end,
    about_to_use = function(self, room, card_use)  -- 即將使用（可選）
        card_use.from:getRoom():broadcastSkillInvoke("skill_name")
    end,
    on_use = function(self, room, source, targets)  -- 使用時
    end,
    on_effect = function(self, effect)              -- 對目標生效
        local room = effect.from:getRoom()
        room:damage(sgs.DamageStruct(...))
    end,
    on_validate = function(self, card_use)          -- 驗證（可選）
    end,
    on_validate_in_response = function(self, card_use)  -- 回應驗證（可選）
    end,
}
```

### 5.7 DistanceSkill（距離修正）

```lua
skill_name = sgs.CreateDistanceSkill {
    name = "#skill_name",
    correct_func = function(self, from, to)
        if to:hasSkill("#skill_name") and not to:faceUp() then
            return 1
        end
        return 0
    end,
    fixed_func = function(self, from, to)           -- 固定距離（可選）
        return 2
    end,
}
```

### 5.8 MaxCardsSkill（手牌上限修正）

```lua
skill_name = sgs.CreateMaxCardsSkill {
    name = "#skill_name",
    extra_func = function(self, target)
        if target:hasSkill(self:objectName()) then
            return 2
        end
        return 0
    end,
    fixed_func = function(self, target)             -- 固定上限（可選）
        return 4
    end,
}
```

### 5.9 TargetModSkill（目標修正）

```lua
skill_name = sgs.CreateTargetModSkill {
    name = "skill_name",
    pattern = "Slash",                               -- 卡牌模式
    frequency = sgs.Skill_Compulsory,
    residue_func = function(self, from, card)        -- 額外使用次數
        if from:hasSkill(self:objectName()) then return 1 end
        return 0
    end,
    distance_limit_func = function(self, from, card) -- 距離限制
        return 99
    end,
    extra_target_func = function(self, from, card)   -- 額外目標
        if from:hasSkill(self:objectName()) then return 1 end
        return 0
    end,
}
```

### 5.10 ProhibitSkill（禁止指定目標）

新增禁止技優先使用 `sgs.CreateProhibitSkillV2`：由引擎按持有者與有效實例呼叫，預設只檢查目標，不再對無持有者執行 Lua callback。持有者選擇、逐實例 context、無來源查詢與舊版遷移契約見 [ProhibitSkillV2 功能與開發指南](ProhibitSkillV2.md)。以下為保留的舊版介面。

```lua
skill_name = sgs.CreateProhibitSkill {
    name = "skill_name",
    frequency = sgs.Skill_Compulsory,
    is_prohibited = function(self, from, to, card)
        return to:hasSkill("skill_name") and card:isKindOf("Lightning")
    end,
}
```

### 5.11 FilterSkill（卡牌過濾）

```lua
skill_name = sgs.CreateFilterSkill {
    name = "skill_name",
    view_filter = function(self, card)
        return card:isRed()
    end,
    view_as = function(self, card)
        local new = sgs.Sanguosha:cloneCard("fire_slash", card:getSuit(), card:getNumber())
        new:addSubcard(card:getId())
        new:setSkillName(self:objectName())
        return new
    end,
}
```

### 5.12 InvaliditySkill（技能無效化）

`skill_valid` 必須是純查詢。可選的必要條件閘門會在每次查詢讀取即時狀態；任一條件不成立時，C++ 略過此規則的 Lua 回呼，繼續檢查其他無效化規則：

| 欄位 | 允許呼叫 `skill_valid` 的必要條件 |
|------|------|
| `validity_mark` | 被查詢玩家的固定標記值大於 0，與技能名稱無關 |
| `validity_mark_prefix` | 被查詢玩家的 `prefix .. skillName` 標記值大於 0 |
| `validity_current_sibling_skill` | 第一位帶有 `CurrentPlayer` 旗標的存活其他玩家持有指定技能（忽略有效性） |

未設定或空字串不啟用該閘門。閘門成立仍由原回呼決定有效性；技能名稱篩選、鎖定技／覺醒技豁免等條件應保留在回呼內。只有「回呼拒絕時一定成立」的條件才可宣告為閘門。

```lua
skill_name = sgs.CreateInvaliditySkill {
    name = "skill_name",
    skill_valid = function(self, player, skill)
        if skill:objectName() == "wusheng" then return false end
        return true
    end,
}
```

### 5.13 AttackRangeSkill（攻擊範圍修正）

```lua
skill_name = sgs.CreateAttackRangeSkill {
    name = "skill_name",
    extra_func = function(self, player)
        if player:hasSkill(self:objectName()) then return 1 end
        return 0
    end,
    fixed_func = function(self, player)          -- 固定範圍（可選）
        return 3
    end,
}
```

### 5.14 CardLimitSkill（卡牌使用限制）

```lua
skill_name = sgs.CreateCardLimitSkill {
    name = "skill_name",
    limit_list = function(self, player)           -- 傳回禁用的卡牌列表
        return { "Slash", "SavageAssault" }
    end,
    limit_pattern = function(self, player, to)    -- 過濾模式
        return ".|spade"
    end,
    limit_reason = function(self, player, card)   -- 禁用原因
        return "skill_name_limit"
    end,
}
```

### 5.15 ViewAsEquipSkill（裝備轉化）

```lua
skill_name = sgs.CreateViewAsEquipSkill {
    name = "skill_name",
    view_as_equip = function(self, player)
        local card = sgs.Sanguosha:cloneCard("QinggangSword", sgs.Card_NoSuit, 0)
        card:setSkillName(self:objectName())
        return card
    end,
}
```

### 5.16 簡化版技能（sgs_ex.lua 封裝）

#### MasochismSkill（受傷觸發）

```lua
skill_name = sgs.CreateMasochismSkill {
    name = "skill_name",
    on_damaged = function(self, player, damage, room)
        -- 相當於 TriggerSkill + events = { sgs.Damaged }
    end,
}
```

#### PhaseChangeSkill（階段變更）

```lua
skill_name = sgs.CreatePhaseChangeSkill {
    name = "skill_name",
    on_phasechange = function(self, player, room)
        -- 相當於 TriggerSkill + events = { sgs.EventPhaseStart }
    end,
}
```

#### DrawCardsSkill（摸牌階段）

```lua
skill_name = sgs.CreateDrawCardsSkill {
    name = "skill_name",
    is_initial = true,                                   -- 初始手牌階段（可選）
    draw_num_func = function(self, player, num, room)    -- 返回調整後的摸牌數
        return num + 1
    end,
}
```

#### GameStartSkill（遊戲開始）

```lua
skill_name = sgs.CreateGameStartSkill {
    name = "skill_name",
    on_gamestart = function(self, player, room)
        -- 相當於 TriggerSkill + events = { sgs.GameStart }
    end,
}
```

#### RetrialSkill（判定修改）

```lua
skill_name = sgs.CreateRetrialSkill {
    name = "skill_name",
    exchange = true,                                     -- 是否交換判定牌
    on_retrial = function(self, player, judge, room)
        local card = room:getCard(room:drawCard())
        return card                                      -- 傳回替代的 Card
    end,
}
```

### 5.17 AnytimeSkill（任意時機技能）

```lua
skill_name = sgs.CreateAnytimeSkill {
    name = "skill_name",
    frequency = sgs.Skill_NotFrequent,
    can_trigger = function(self, player)
        return player:isAlive()
    end,
    on_trigger = function(self, room, player)
        -- 技能實際執行邏輯
        return false
    end,
}
```

AnytimeSkill 不由事件觸發，由玩家主動按下技能按鈕觸發。  
參考 `docs/anytime-skill.md`。

### 5.18 BattleArraySkill（陣法技）

```lua
skill_name = sgs.CreateBattleArraySkill {
    name = "skill_name",
    array_type = "formation",                           -- "formation" 或 "siege"
    frequency = sgs.Skill_NotFrequent,
    on_summon = function(self, room, player, players)
        -- 陣法形成/解除時觸發
    end,
}
```

### 5.19 PreSelectionMetaSkill（選將階段）

```lua
skill_name = sgs.CreatePreSelectionMetaSkill {
    name = "skill_name",
    active_skills = "skill1,skill2",
    on_general_choosing = function(self, player) end,
    on_general_not_chosen = function(self, player) end,
}
```

---

## 6. 卡牌定義

### 6.1 BasicCard（基本牌）

```lua
card = sgs.CreateBasicCard {
    name = "my_card",
    class_name = "my_card",          -- 類別名（可選，預設同 name）
    suit = sgs.Card_Spade,           -- 花色（可選）
    number = 1,                      -- 點數（可選）
    target_fixed = true,
    can_recast = true,               -- 可重鑄（可選）
    damage_card = true,              -- 是否為傷害牌（可選）
    is_gift = true,                  -- 贈禮牌（可選）
    is_transferable = true,          -- 可轉移（可選）
    single_target = true,            -- 單目標牌（可選）
    filter = function(self, targets, to_select)
        return #targets == 0
    end,
    feasible = function(self, targets)
        return #targets == 1
    end,
    available = function(self, player)  -- 可用性檢查（可選）
        return true
    end,
    about_to_use = function(self, room, card_use) end,
    on_use = function(self, room, source, targets) end,
    on_effect = function(self, effect) end,
    on_validate = function(self, card_use) end,
    on_validate_in_response = function(self, card_use) end,
}
```

### 6.2 TrickCard（錦囊牌）

```lua
card = sgs.CreateTrickCard {
    name = "my_trick",
    suit = sgs.Card_Heart,
    number = 1,
    subclass = sgs.LuaTrickCard_TypeNormal,          -- 錦囊子類別
    target_fixed = false,
    can_recast = true,
    damage_card = true,
    is_gift = false,
    is_transferable = true,
    single_target = true,
    movable = true,                                   -- 延時錦囊可移動
    is_cancelable = function(self, effect) return true end,
    filter = function(self, targets, to_select)
        return #targets == 0 and sgs.Self:canPindian(to_select)
    end,
    feasible = function(self, targets)
        return #targets == 1
    end,
    available = function(self, player) end,
    on_effect = function(self, effect) end,
    on_use = function(self, room, source, targets) end,
    on_nullified = function(self, target) end,
}
```

### 錦囊子類別常數

| 常數 | 說明 |
|------|------|
| `sgs.LuaTrickCard_TypeNormal` | 普通錦囊（預設） |
| `sgs.LuaTrickCard_TypeDelayedTrick` | 延時錦囊（須設 `movable`） |
| `sgs.LuaTrickCard_TypeAOE` | 群體錦囊（自動設定 `target_fixed=true`） |
| `sgs.LuaTrickCard_TypeGlobalEffect` | 全場錦囊（自動設定 `target_fixed=true`） |

### 6.3 EquipCard（裝備牌）

將一張牌當裝備牌使用（一張子卡的虛擬裝備）時，該實體牌在裝備區內即為所當的裝備，在裝備區之間移動時保持不變；移到裝備區以外時恢復原牌。冥刃（`thmingren`）即如此將手牌當【青釭剑】或【空观剑】使用。

#### Weapon（武器）

```lua
weapon = sgs.CreateWeapon {
    name = "my_weapon",
    suit = sgs.Card_Spade,
    number = 5,
    range = 3,                                        -- 攻擊範圍
    equip_skill = some_skill_object,                  -- 裝備技能（可選）
    on_install = function(self, player) end,           -- 裝備時（可選）
    on_uninstall = function(self, player) end,         -- 卸裝時（可選）
}
```

#### Armor（防具）

```lua
armor = sgs.CreateArmor {
    name = "my_armor",
    suit = sgs.Card_Club,
    number = 2,
    equip_skill = some_skill_object,
    on_install = function(self, player) end,
    on_uninstall = function(self, player) end,
}
```

#### OffensiveHorse（進攻馬）

```lua
horse = sgs.CreateOffensiveHorse {
    name = "my_horse",
    suit = sgs.Card_Heart,
    number = 5,
    correct = -1,                                     -- 距離修正值（預設 -1）
}
```

#### DefensiveHorse（防禦馬）

```lua
horse = sgs.CreateDefensiveHorse {
    name = "my_horse",
    suit = sgs.Card_Diamond,
    number = 5,
    correct = 1,                                      -- 距離修正值（預設 1）
}
```

#### Treasure（寶物）

```lua
treasure = sgs.CreateTreasure {
    name = "my_treasure",
    suit = sgs.Card_Heart,
    number = 5,
    equip_skill = some_skill_object,
}
```

### 花色常數

| 常數 | 說明 |
|------|------|
| `sgs.Card_Spade` | 黑桃♠ |
| `sgs.Card_Club` | 梅花♣ |
| `sgs.Card_Heart` | 紅心♥ |
| `sgs.Card_Diamond` | 方塊♦ |
| `sgs.Card_NoSuit` | 無花色 |
| `sgs.Card_SuitToBeDecided` | 待定（建立時決定） |

---

## 7. 技能綁定與註冊

### 7.1 綁定技能到武將

```lua
-- 直接綁定技能物件
my_general:addSkill(skill_object)
my_general:addSkill(another_skill)

-- 綁定內建技能（字串）
my_general:addSkill("wusheng")
my_general:addSkill("longdan")

-- 關聯技能（不直接持有）
my_general:addRelateSkill("longhun")

-- 綁定卡牌
my_general:addCard(my_card)
```

### 7.2 關聯子技能

```lua
-- DistanceSkill / MaxCardsSkill 等修正技能須以 # 前綴關聯
extension:insertRelatedSkills("parent_skill", "#child_skill1")
extension:insertRelatedSkills("parent_skill", "#child_skill2")
```

### 7.3 動態獲得/移除技能

```lua
room:handleAcquireDetachSkills(player, "skill_name")      -- 獲得
room:handleAcquireDetachSkills(player, "-skill_name")     -- 移除
room:handleAcquireDetachSkills(player, "skill1,skill2")   -- 批量
```

### 7.4 全域技能註冊

```lua
local skills = sgs.SkillList()
if not sgs.Sanguosha:getSkill("skill_name") then
    skills:append(skill_object)
end
if not sgs.Sanguosha:getSkill("another_skill") then
    skills:append(another_skill)
end
sgs.Sanguosha:addSkills(skills)
```

### 7.5 Scenario 註冊

```lua
scenario = sgs.CreateScenario {
    name = "scenario_name",
    expose = true,                                      -- 是否暴露身份（可選）
    roles = {                                           -- 角色配置
        lord = "caocao",
        loyalist = "xiahoudun",
        rebel = "guanyu",
        renegade = "zhaoyun",
    },
    rule = scenario_rule,                               -- 場景規則（可選）
}

scenario_rule = sgs.CreateScenarioRule {
    scenario = "scenario_name",
    events = { sgs.GameStart },
    priority = 1,
    can_trigger = function(self, player) end,
    on_trigger = function(self, event, player, data) end,
}
```

### 7.6 模式註冊（`createMode`）

`createMode{}` 定義於 `extensions/addFunction.lua`。擴展載入流程會先載入該檔，因此擴展內可直接使用全域 `createMode`。

```lua
-- 單一模式：模式 ID 由 roles 的人數與 class 合成，例：6_ctg
createMode{
    name = "陳塘關模式",
    class = "ctg",
    roles = "ZCCCCC",
    skipChooseGeneral = true,
    showRole = true,
}

-- 模式組：roles 為陣列，每個元素註冊一個模式，並歸入同名分組
createMode{
    name = "世家模式",
    class = "shijia",
    roles = {"ZNNNNN", "ZNNNNNN", "ZNNNNNNN", "ZNNNNNNNN", "ZNNNNNNNNN"},
    skipChooseGeneral = true,
    showRole = true,
}
-- 生成 ID 06_shijia ～ 10_shijia，分組名稱為「世家模式」

-- 自訂各模式的顯示名稱
createMode{
    name = "競技模式",
    class = "competitive",
    roles = {"ZCFF", "ZCCCFF", "ZCCCCFFF"},
    names = {"4人競技賽", "6人競技賽", "8人競技賽"},
    showRole = true,
}
```

| 欄位 | 說明 |
|------|------|
| `name` | 模式顯示名稱；多模式時同時作為分組名稱 |
| `class` | 模式 ID 的字尾，ID 形式為 `<人數>_<class>` |
| `roles` | 身份配置字串，或配置字串陣列（每個元素一個模式） |
| `names` | 多模式時的逐項顯示名稱（可選）；缺項以「<人數>人」為名 |
| `shuffleSeats` | 是否打亂座次，預設 `true`（不再接受 `shuffleRoles`） |
| `lordWelfare`／`lord_welfare` | 主公福利，預設 `true` |
| `skipChooseGeneral` | 略過引擎選將，玩家先設為 `anjiang`，由 Lua 在 `GameReady` 完成選將，預設 `false` |
| `showRole` | `true` 公開所有身份；`false` 只公開主公，其餘僅通知本人，預設 `false` |
| `rewardPolicy`／`winPolicy` | 獎懲與勝負政策字串（亦接受 `reward_policy`／`win_policy`） |
| `reward`／`getWinner` | 覆寫獎懲與勝負的函數（`getWinner` 亦接受 `get_winner`） |
| `ai`／`teams` | 模式 AI 政策，轉交 `sgs.registerModeAI`（見下節） |

- 回傳成功註冊的模式 ID 陣列；多模式定義只要有一個成功，就以成功項目呼叫 `addModeGroup()`。
- 重複的模式 ID 會被引擎拒絕，該項不列入回傳值。
- `reward`／`getWinner` 會寫入當前 VM 的 `sgs.GameModeCallbacks[mode_id]`，`addModes` 因重複 ID 失敗時仍寫入（Room 會再載入 `sanguosha.lua`）。
- `reward(killer, victim)` 回傳 `true` 表示已處理，`false`／`nil` 繼續跑 C++ 政策；`getWinner(victim)` 回傳勝負字串即立刻結束，`""` 表示尚未分出勝負，`nil` 交給 `win_policy`。
- 未知的政策字串會 `qWarning` 後回退 `identity`。
- `GameModeStruct` 不暴露給 Lua；模式特性一律由 `createMode{}` 與 `sgs.Sanguosha` 的 setter 決定。
- 自訂身份須先用 `sgs.Sanguosha:addRoleMapping(roleName, "V")` 註冊（縮寫為唯一 ASCII 大寫字母），再建立使用該縮寫的模式；含未註冊縮寫的模式會被拒絕。自訂身份的 `getRoleEnum()` 回傳 `UnknownRole`，需要自行提供 `getWinner`。

### 7.7 模式 AI 政策（`sgs.registerModeAI`）

`createMode` 的 `ai` 與 `teams` 欄位會轉交 `sgs.registerModeAI(mode_id, spec)`；也可直接呼叫。實作與預設值以 `lua/ai/mode-ai.lua` 為準。

```lua
createMode{
    name = "自訂陣營模式",
    class = "custom",
    roles = "ZFF",
    ai = {
        -- relation(world, from_id, to_id) 回傳 "friend"／"enemy"／"neutral"／"unknown"
        relation = function(world, from_id, to_id) return "unknown" end,
        -- objective(world, target_id, state, process) 回傳數值分數
        objective = function(world, target_id) return 0 end,
    },
    -- teams 的鍵為隊伍名，值為身份名清單
    teams = { first = {"lord"}, second = {"rebel"} },
}
```

- hook 名稱限 `relation`、`objective`、`rolePredictable`、`gameProcess`、`onIntention`；填錯或型別不符會在載入時 `assert` 失敗。
- `spec.roles` 以身份名為鍵，可逐身份覆寫上層 hook。
- `intentions` 是 `onIntention` 的高階寫法，`objectiveByRole` 是 `objective` 的高階寫法；兩者不可與對應的底層 hook 同時使用。
- `roles`／`teams` 中的身份必須已註冊，否則 `assert` 失敗。
- 作者提供的政策會覆寫引擎內建的同名模式政策。

`06pv`、`08pv`、`09pv`、`10pv` 的正式政策在 `lua/ai/mode-policies/villager.lua`，
由 `lua/config.lua` 的 system 擴展 `ai` 宣告交給每個 Room 的 `package_ai` 載入，
不在客戶端的規則載入階段執行。主忠同隊、反賊同隊；這三種身份對村民預設中立。
內奸按可見局勢調整合作對象，並在包括村民的其他角色清場前保護主公。村民以自身
生存為優先：已知或推測的其他村民固定友善；無敵對紀錄的主忠反預設中立，不因
陣營強弱或目標較弱而挑釁。村民自己的 `intentions` hook 記錄針對自身的敵意與援助，
包含主公的行為；低血、防禦手牌不足或對手明顯較強時降低反擊分數，未挑釁的內奸
也只在自身較安全時保留低度敵意。防禦手牌只從完整的本人手牌投影估算，省略投影
不當成沒有防牌。其他身份沿用原有身份推測，所有觀察者的記憶仍各自隔離；未明示
且沒有行為證據的身份維持未知。身份分支只放在該模式政策，
共用 AI 與 SmartAI 不新增村民判斷。

### 7.8 模式檢測

```lua
-- 單模式
if room:getMode() == "6_ctg" then ... end

-- 模式組
if sgs.Sanguosha:getModeGroup(room:getMode()) == "世家模式" then ... end
```

---

## 8. 事件系統

### 8.1 常用事件常數

| 事件 | 資料類型 | 說明 |
|------|----------|------|
| `sgs.GameStart` | — | 遊戲開始 |
| `sgs.EventPhaseStart` | — | 階段開始 |
| `sgs.EventPhaseEnd` | — | 階段結束 |
| `sgs.EventPhaseChanging` | `sgs.QVariant` → `sgs.PhaseChangeStruct` | 階段切換 |
| `sgs.DrawNCards` | `sgs.QVariant` → `sgs.DrawNCards` | 摸牌階段 |
| `sgs.CardUsed` | `sgs.QVariant` → `sgs.CardUseStruct` | 卡牌使用 |
| `sgs.CardFinished` | `sgs.QVariant` → `sgs.CardUseStruct` | 卡牌結算結束 |
| `sgs.CardEffected` | `sgs.QVariant` → `sgs.CardEffectStruct` | 卡牌生效 |
| `sgs.Damage` | `sgs.QVariant` → `sgs.DamageStruct` | 傷害造成 |
| `sgs.DamageInflicted` | `sgs.QVariant` → `sgs.DamageStruct` | 傷害將受 |
| `sgs.DamageCaused` | `sgs.QVariant` → `sgs.DamageStruct` | 傷害將致 |
| `sgs.Damaged` | `sgs.QVariant` → `sgs.DamageStruct` | 受傷後 |
| `sgs.Dying` | `sgs.QVariant` → `sgs.DyingStruct` | 瀕死 |
| `sgs.AskForPeaches` | `sgs.QVariant` → `sgs.DyingStruct` | 求桃 |
| `sgs.Death` | `sgs.QVariant` → `sgs.DeathStruct` | 死亡 |
| `sgs.CardsMoveOneTime` | `sgs.QVariant` → `sgs.CardsMoveOneTimeStruct` | 卡牌移動 |
| `sgs.BeforeCardsMove` | `sgs.QVariant` → `sgs.CardsMoveOneTimeStruct` | 卡牌移動前 |
| `sgs.TurnStart` | — | 回合開始 |
| `sgs.EventLoseSkill` | `sgs.QVariant` → `string` | 失去技能 |
| `sgs.EventLosingSkill` | `sgs.QVariant` → `sgs.SkillChangeStruct` | 即將失去技能；回傳 `true` 保留該實例 |
| `sgs.EventAcquireSkill` | `sgs.QVariant` → `string` | 獲得技能 |
| `sgs.TargetConfirming` | `sgs.QVariant` → `sgs.CardUseStruct` | 目標確認中 |
| `sgs.TargetConfirmed` | `sgs.QVariant` → `sgs.CardUseStruct` | 目標已確認 |
| `sgs.PreCardUsed` | `sgs.QVariant` → `sgs.CardUseStruct` | 卡牌使用前 |
| `sgs.Pindian` | `sgs.QVariant` → `sgs.PindianStruct` | 拼點 |
| `sgs.AskForRetrial` | `sgs.QVariant` → `sgs.JudgeStruct` | 判定修改前 |
| `sgs.ChoiceMade` | `sgs.QVariant` → `string` | 玩家做出選擇 |
| `sgs.Run` | `sgs.QVariant` → `sgs.RunStruct` | 鏖戰模式 |
| `sgs.EventStart` | — | 遊戲流程開始 |

### 8.2 資料轉換

```lua
local damage = data:toDamage()
local effect = data:toCardEffect()
local move = data:toMoveOneTime()
local use = data:toCardUse()
local judge = data:toJudge()
local dying = data:toDying()
local death = data:toDeath()
local draw = data:toDraw()
local recover = data:toRecover()
local pindian = data:toPindian()
local phase = data:toPhaseChange()
```

---

## 9. 常用 Room 方法

```lua
-- 廣播與日誌
room:broadcastSkillInvoke("skill_name")              -- 播放技能音效
room:broadcastSkillInvoke("skill_name", n)            -- 指定語音編號
room:notifySkillInvoked(player, "skill_name")         -- 通知技能發動
room:sendCompulsoryTriggerLog(player, "skill_name")   -- 鎖定技日誌
room:sendLog(log_message)                             -- 發送日誌
room:doLightbox("$animation_key", duration)           -- 播放動畫文字

-- 詢問玩家
room:askForSkillInvoke(player, "skill_name")                  -- 是否發動
room:askForChoice(player, "skill_name", "opt1+opt2")          -- 選擇選項
room:askForPlayerChosen(player, players, "skill_name")        -- 選擇玩家
room:askForUseCard(player, pattern, prompt)                   -- 要求使用卡牌
room:askForDiscard(player, "skill_name", min, max)            -- 要求棄牌
room:askForAG(player, card_ids, refusable, prompt)            -- 選牌（手推車）
room:askForGuanxing(player, cards, type)                      -- 觀星
-- 榻謀在牌堆不足以標示所有可選座位時使用。點選順序排在前面，餘下的依原座次接續。
-- 排除主公及死亡座位。選擇僅用於排列，不產生選人目標事件，也不取牌或改動牌堆。
room:askForNonLordSeatOrder(player, "mobile_tamo", "@mobile_tamo-seat")
room:askForPindian(player, "skill_name", target)              -- 拼點

-- 屬性修改
room:setPlayerProperty(player, "hp", sgs.QVariant(n))
room:setPlayerProperty(player, "maxhp", sgs.QVariant(n))

-- 體力與標記
room:loseHp(player, n, true, source, "skill_name")            -- 流失體力
room:damage(damage_struct)                                    -- 造成傷害
room:recover(player, recover_struct)                          -- 回復體力
room:addPlayerMark(player, "mark_name")                       -- 增加標記
room:removePlayerMark(player, "mark_name")                    -- 移除標記
room:setPlayerMark(player, "mark_name", n)                    -- 設定標記
room:getMark("mark_name")                                     -- 獲取標記值

-- 覺醒
room:changeMaxHpForAwakenSkill(player, delta, "skill_name")
room:handleAcquireDetachSkills(player, "new_skill")

-- 卡牌操作
room:moveCardTo(card, target, place, reason)                  -- 移動卡牌
room:moveCardsAtomic(move, false)                             -- 原子移動
room:obtainCard(player, card)                                 -- 獲得卡牌
room:throwCard(card, reason, nil)                             -- 棄牌
room:drawCard()                                               -- 抽一張牌
room:setCardFlag(card, "flag_name")                           -- 設定卡牌標記

-- 手推車選牌
room:fillAG(card_ids, player)
room:clearAG(player)
room:takeAG(player, card_id)

-- 標籤
room:setTag("tag_name", sgs.QVariant(value))
room:getTag("tag_name")

-- 其他
room:useCard(card_use_struct)                                 -- 使用卡牌
room:retrial(card, player, judge, "skill_name", exchange)     -- 改判
room:setPlayerCardLimitation(player, "use,response", pattern) -- 設定卡牌限制
room:removePlayerCardLimitation(player, "use,response", pattern)
room:showCard(player, card_ids)                               -- 明置卡牌
room:setCardTip(id, "tip_text")                               -- 設定卡牌提示
room:clearCardTip(id)                                          -- 清除卡牌提示
player:addToPile("pile_name", cards, false)                   -- 加入牌堆
```

### 玩家階段常數

```lua
sgs.Player_Start        -- 開始階段
sgs.Player_Judge        -- 判定階段
sgs.Player_Draw         -- 摸牌階段
sgs.Player_Play         -- 出牌階段
sgs.Player_Discard      -- 棄牌階段
sgs.Player_Finish       -- 結束階段
sgs.Player_NotActive    -- 非活躍階段（回合外）
```

### 卡牌位置常數

```lua
sgs.Player_PlaceHand          -- 手牌區
sgs.Player_PlaceEquip         -- 裝備區
sgs.Player_PlaceDelayedTrick  -- 判定區
sgs.Player_PlaceSpecial       -- 特殊牌堆
sgs.Player_PlaceTable         -- 桌上（處理中）
sgs.Player_DiscardPile        -- 棄牌堆
sgs.Player_DrawPile           -- 牌堆
sgs.Player_PlaceJudge         -- 判定牌位置
```

---

## 10. 翻譯表 (Translation Table)

### 格式

```lua
sgs.LoadTranslationTable {
    -- Package 名稱
    ["package_name"] = "顯示名稱",

    -- 武將
    ["internal_name"] = "顯示名",
    ["&internal_name"] = "簡稱（選將框顯示）",
    ["#internal_name"] = "稱號",
    ["~internal_name"] = "死亡台詞",
    ["designer:internal_name"] = "設計者",
    ["cv:internal_name"] = "配音",
    ["illustrator:internal_name"] = "插畫",

    -- 技能
    ["skill_name"] = "技能名",
    [":skill_name"] = "技能描述",
    ["$skill_name"] = "技能台詞",
    ["$skill_name1"] = "台詞1",
    ["$skill_name2"] = "台詞2",
    ["skill_name_Card"] = "技能卡牌名",
    ["#skill_name"] = "提示文字",
    ["~skill_name"] = "操作提示",
    ["@skill_name"] = "標記提示",
    ["@@skill_name"] = "雙標記提示",
    ["#skill_name_msg"] = "日誌訊息",
    ["#skill_name_log"] = "日誌格式",
}
```

### 描述格式慣例

```lua
-- HTML 顏色標籤
[":SomeSkill"] = '<font color="blue"><b>锁定技，</b></font>...'
[":OtherSkill"] = '<font color="green"><b>出牌阶段限一次，</b></font>...'
[":LordSkill"] = '<font color="orange"><b>主公技，</b></font>...'
[":WakeSkill"] = '<font color="purple"><b>觉醒技，</b></font>...'

-- 多行描述（使用 \ 折行）
[":SomeSkill"] = "每当你受到1点伤害后，你可以观看牌堆顶的两张牌，\
将其中一张放置在合理的位置。"
```

### 佈局慣例

- 小型檔案：單一 `LoadTranslationTable` 統一管理
- 大型檔案：多個 `LoadTranslationTable` 分組（Package 名稱、各武將）
- 亦可在各武將定義後緊接其翻譯表

---

## 11. 日誌系統 (LogMessage)

```lua
local log = sgs.LogMessage()
log.type = "#skill_name_trigger"        -- 日誌類型（對應翻譯表鍵值）
log.from = player                       -- 來源玩家
log.to:append(target)                   -- 目標玩家列表
log.card_str = card:toString()          -- 卡牌字串
log.arg = "skill_name"                  -- 參數1
log.arg2 = "value"                      -- 參數2
room:sendLog(log)
```

### 日誌類型慣例

| 類型格式 | 說明 |
|----------|------|
| `#skill_name_trigger` | 技能觸發 |
| `#skill_name_effect` | 技能效果 |
| `#skill_name_log` | 技能日誌 |
| `#skill_name_msg` | 技能訊息 |
| `#SkillAvoid` | 技能迴避 |
| `#SkillAvoidFrom` | 來源技能迴避 |
| `#ChoiceWithTarget` | 含目標的選擇 |
| `#choice` | 一般選擇 |
| `#CardNullified` | 卡牌無效化 |
| `#NoJudgeAreaAvoid` | 無判定區迴避 |
| `#UseCard` | 使用卡牌 |

---

## 12. 輔助函數（定義於 extra.lua）

| 函數 | 簽章 | 說明 |
|------|------|------|
| `HeavenMove` | `(player, id, movein, private_pile_name?)` | 卡牌偽移動至私人牌堆 |
| `Table2IntList` | `(theTable)` → `sgs.IntList` | Lua Table 轉 IntList |
| `SendComLog` | `(self, player, n, invoke?)` | 發送鎖定技提示 |
| `ChoiceLog` | `(player, choice, to?, skillName?)` | 發送選擇日誌 |
| `Set` | `(list)` → `table` | 列表轉集合 |
| `getPos` | `(table, value)` → `int` | 陣列索引查找 |
| `generateAllCardObjectNameTablePatterns` | `()` → `string[]` | 所有卡牌名稱列表 |
| `UniversalCardDisplayMove` | `(ids, movein, player, pile_name?)` | 通用明置牌機制 |
| `setYingBianExtension` | `(player, name, enabled)` | 設定原生應變條件擴展開關 |
| `getYingBianExtension` | `(player, name)` → `boolean` | 查詢應變擴展開關 |
| `setYingBianEffectsForCard` | `(player, room, card, materialIds, directly?)` → `boolean` | 舊介面相容轉呼叫；材料效果收集與結算均在 C++ |

### 應變效果的原生擴展契約

既有富甲、空巢、殘軀、助戰及九個 `yb_*` 效果項目共用 `GameRule` 的原生結算。
擴展可設定使用者的以下標記，或呼叫 `setYingBianExtension`：

| 開關名稱 | 對應玩家標記 | 行為 |
|---|---|---|
| `zhuzhan_self` | `YingBian_Ext_zhuzhan_self` | 使用者也能助戰自己的牌，包括自己是該牌目標的情況 |
| `zhuzhan_no_type` | `YingBian_Ext_zhuzhan_no_type` | 助戰可棄置任意類別的手牌 |
| `all_as_zhuzhan` | `YingBian_Ext_all_as_zhuzhan` | 將各既有效果的條件改為助戰，保留原效果；複合牌只要求一次助戰 |

轉化技在 `on_validate`／`on_validate_in_response` 建立實際牌後，直接呼叫原生 Room API：

```lua
room:setYingBianEffectsForCard(player, card, card:getSubcards())
room:setYingBianEffectsForCard(player, card, card:getSubcards(), false) -- 明確要求遵守條件
```

第三個參數為 `sgs.IntList`，可省略；C++ 會過濾負 ID、去重材料，空列表回退至子卡，
再回退至實體牌 ID。材料效果讀取、效果組合／去重及 Tag 設定均由 C++ 統一處理。
轉化牌預設直接生效，實體牌預設遵守條件；四參數重載可明確覆寫。
舊的全域 Lua helper 只保留 table → IntList 轉接與 Room 轉呼叫，不持有應變規則。
既有通用 `YingBianDirectlyEffective` 及牌名後綴標記仍由原生於結算時讀取。

原生入口寫入使用者的 `YingBian_Effects_<card:toString()>`（逗號分隔效果）及
`YingBian_Direct_<card:toString()>`（boolean）Tag；Lua 不再另跑應變模擬技能。
非助戰效果在 `CardUsed`、助戰在 `TargetSpecifying` 結算；response-use 沿用原生支援的
空巢摸牌／取得被響應牌效果。使用結束及 `PostCardResponded` 會清理本次資料。
此契約擴展既有效果的條件與繼承方式，不提供新增任意效果處理器的註冊表。

助戰的 `ChoiceMade` 仍為 `cardDiscard:yb_zhuzhan1|yb_zhuzhan2:<card-string>`。
詢問棄牌期間，實際助戰者同時持有 `yb_zhuzhan_data` 與相容的 `yb_zhuzhan2_data`
CardUseStruct Tag；巢狀詢問結束後恢復原值。技能可在此事件記錄棄牌與強化牌的配對。

---

## 13. 命名慣例

| 類別 | 模式 | 範例 |
|------|------|------|
| 武將變數 | `{前綴}_{名稱}` | `blood_zhaozilong`、`meizldaqiao` |
| 技能變數 | `{前綴}_{技能}` | `blood_gudan`、`sk_leiji` |
| 卡牌物件 | `{名稱}Card` | `blood_hjcard`、`JiuziCard` |
| ViewAs 技能 | `{名稱}VS` / `{名稱}_vs` | `fatewangzheVS`、`Jiuzivs` |
| 修正技能 | `#{技能名}D` | `#LuaTiebiD` |
| 全域技能 | `#{描述}` | `#shikistart`、`#yinyangDetach`、`#universal_card_display_global` |
| 舊式命名 | `Lua{英譯}` | `LuaSP_guanyu`、`Lua_caoren` |
| 神將 | `God{技能}` | `GodXiaoshi`、`GodMeizi` |

---

## 14. 常用 Room 相關資料結構

### DamageStruct

```lua
local dmg = sgs.DamageStruct()
dmg.from = source                     -- 傷害來源
dmg.to = target                       -- 受害者
dmg.damage = 1                        -- 傷害量
dmg.nature = sgs.DamageStruct_Normal  -- 屬性（Normal / Fire / Thunder）
dmg.card = card                       -- 關聯卡牌
dmg.reason = "skill_name"             -- 原因
room:damage(dmg)
```

### RecoverStruct

```lua
local rec = sgs.RecoverStruct()
rec.recover = 1                       -- 回復量
rec.who = source                      -- 回復來源
room:recover(player, rec)
```

### CardEffectStruct

```lua
-- data:toCardEffect()
local effect = data:toCardEffect()
-- effect.from, effect.to, effect.card, effect.multiple
```

### CardUseStruct

```lua
local use = sgs.CardUseStruct(card, source, target)
room:useCard(use)
-- data:toCardUse() → use.from, use.to, use.card, use.nullified_list
```

### CardsMoveOneTimeStruct

```lua
local move = data:toMoveOneTime()
-- move.from, move.to, move.card_ids, move.from_places, move.to_place, move.reason
```

### DyingStruct

```lua
local dying = data:toDying()
-- dying.who, dying.damage
```

### JudgeStruct

```lua
local judge = data:toJudge()
-- judge.who, judge.card, judge.pattern, judge.good, judge.reason
```

### PindianStruct

```lua
local pindian = data:toPindian()
-- pindian.from, pindian.to, pindian.from_card, pindian.to_card, pindian.from_number, pindian.to_number
```

### DeathStruct

```lua
local death = data:toDeath()
-- death.who, death.damage
```

### CardMoveReason

```lua
local reason = sgs.CardMoveReason(
    sgs.CardMoveReason_S_REASON_USE,     -- 原因類型
    player:objectName(),                  -- 來源
    "skill_name",                         -- 技能名
    ""                                    -- 事件名
)
```

### 移動原因常數

| 常數 | 說明 |
|------|------|
| `sgs.CardMoveReason_S_REASON_USE` | 使用卡牌 |
| `sgs.CardMoveReason_S_REASON_PUT` | 放置 |
| `sgs.CardMoveReason_S_REASON_GOTCARD` | 獲得卡牌 |
| `sgs.CardMoveReason_S_REASON_DISCARD` | 棄置 |
| `sgs.CardMoveReason_S_REASON_TRANSFER` | 轉移 |
| `sgs.CardMoveReason_S_REASON_NATURAL_ENTER` | 自然進入 |
| `sgs.CardMoveReason_S_MASK_BASIC_REASON` | 基礎原因遮罩 |

---

## 15. 技能類型速查表

> 以「建構子」欄的工廠函式名為主定位；行號欄為 2026-09-06 實測輔助值，重構後會漂移。

| 建構子 | 用途 | `sgs_ex.lua` 行號（輔助） |
|--------|------|----------|
| `sgs.CreateTriggerSkill` | 事件觸發技 | `lua/sgs_ex.lua:22` |
| `sgs.CreateTriggerSkillV2` | V2 觸發技 | `lua/sgs_ex.lua:80` |
| `sgs.CreateViewAsSkill` | 轉化技（n 張牌） | `lua/sgs_ex.lua:930` |
| `sgs.CreateViewAsSkillV2` | V2 轉化技 | `lua/sgs_ex.lua:136` |
| `sgs.CreateOneCardViewAsSkill` | 單牌轉化 | `lua/sgs_ex.lua:958` |
| `sgs.CreateZeroCardViewAsSkill` | 零牌轉化 | `lua/sgs_ex.lua:979` |
| `sgs.CreateSkillCard` | 技能卡牌 | `lua/sgs_ex.lua:526` |
| `sgs.CreateBasicCard` | 基本牌 | `lua/sgs_ex.lua:571` |
| `sgs.CreateTrickCard` | 錦囊牌 | `lua/sgs_ex.lua:869` |
| `sgs.CreateEquipCard` | 裝備牌（通用） | `lua/sgs_ex.lua:991` |
| `sgs.CreateWeapon` | 武器 | `lua/sgs_ex.lua:1035` |
| `sgs.CreateArmor` | 防具 | `lua/sgs_ex.lua:1040` |
| `sgs.CreateOffensiveHorse` | 進攻馬 | `lua/sgs_ex.lua:1045` |
| `sgs.CreateDefensiveHorse` | 防禦馬 | `lua/sgs_ex.lua:1050` |
| `sgs.CreateTreasure` | 寶物 | `lua/sgs_ex.lua:1055` |
| `sgs.CreateDistanceSkill` | 距離修正 | `lua/sgs_ex.lua:285` |
| `sgs.CreateDistanceSkillV2` | 距離修正（V2） | `lua/sgs_ex.lua:309` |
| `sgs.CreateMaxCardsSkill` | 手牌上限修正 | `lua/sgs_ex.lua:319` |
| `sgs.CreateMaxCardsSkillV2` | 手牌上限修正（V2） | `lua/sgs_ex.lua:334` |
| `sgs.CreateTargetModSkill` | 目標修正 | `lua/sgs_ex.lua:344` |
| `sgs.CreateTargetModSkillV2` | 目標修正（V2） | `lua/sgs_ex.lua:360` |
| `sgs.CreateProhibitSkill` | 禁止指定目標 | `lua/sgs_ex.lua:255` |
| `sgs.CreateProhibitSkillV2` | 禁止指定目標（逐持有者／有效實例） | [ProhibitSkillV2](ProhibitSkillV2.md) |
| `sgs.CreateProhibitPindianSkill` | 禁止拼點 | `lua/sgs_ex.lua:264` |
| `sgs.CreateFilterSkill` | 卡牌過濾/轉化 | `lua/sgs_ex.lua:273` |
| `sgs.CreateInvaliditySkill` | 技能無效化 | `lua/sgs_ex.lua:368` |
| `sgs.CreateAttackRangeSkill` | 攻擊範圍修正 | `lua/sgs_ex.lua:377` |
| `sgs.CreateAttackRangeSkillV2` | 攻擊範圍修正（V2） | `lua/sgs_ex.lua:392` |
| `sgs.CreateCardLimitSkill` | 卡牌使用限制 | `lua/sgs_ex.lua:411` |
| `sgs.CreateViewAsEquipSkill` | 裝備轉化 | `lua/sgs_ex.lua:402` |
| `sgs.CreateMasochismSkill` | 受傷觸發（簡化） | `lua/sgs_ex.lua:426` |
| `sgs.CreatePhaseChangeSkill` | 階段變更（簡化） | `lua/sgs_ex.lua:437` |
| `sgs.CreateDrawCardsSkill` | 摸牌階段（簡化） | `lua/sgs_ex.lua:446` |
| `sgs.CreateGameStartSkill` | 遊戲開始（簡化） | `lua/sgs_ex.lua:461` |
| `sgs.CreateRetrialSkill` | 判定修改（簡化） | `lua/sgs_ex.lua:471` |
| `sgs.CreatePreSelectionMetaSkill` | 選將階段技能 | `lua/sgs_ex.lua:485` |
| `sgs.CreateAnytimeSkill` | 任意時機技能 | `lua/sgs_ex.lua:498` |
| `sgs.CreateBattleArraySkill` | 陣法技 | `lua/sgs_ex.lua:511` |
| `sgs.CreateScenario` | 場景模式 | `lua/sgs_ex.lua:226` |
| `sgs.CreateScenarioRule` | 場景規則 | `lua/sgs_ex.lua:194` |
| `sgs.CreateCardActionButton` | 卡牌動作按鈕 | `lua/sgs_ex.lua:1076` |
| `sgs.SetCardActionButtons` | 設定卡牌按鈕 | `lua/sgs_ex.lua:1108` |
| `sgs.LoadTranslationTable` | 翻譯表載入 | `lua/sgs_ex.lua:1060` |
| `sgs.LoadSkinTransltionTable` | 皮膚翻譯載入 | `lua/sgs_ex.lua:1066` |

---

## 16. 通用模式與最佳實踐

### 16.1 技能觸發流程

```lua
skill = sgs.CreateTriggerSkill {
    name = "my_skill",
    events = { sgs.Damaged },
    on_trigger = function(self, event, player, data)
        local room = player:getRoom()
        local damage = data:toDamage()

        -- 1. 條件檢查
        if not player:isAlive() then return false end

        -- 2. 可觸發性提示（鎖定技用）
        room:sendCompulsoryTriggerLog(player, self:objectName())
        room:broadcastSkillInvoke(self:objectName())

        -- 3. 詢問玩家是否發動（非鎖定技）
        if not player:askForSkillInvoke(self:objectName(), data) then
            return false
        end

        -- 4. 效果執行
        room:drawCards(player, 1)

        return false
    end,
}
```

### 16.2 限定技模式

```lua
skill = sgs.CreateTriggerSkill {
    name = "my_limited",
    frequency = sgs.Skill_Limited,
    limit_mark = "@my_mark",
    events = { sgs.Damaged },
    on_trigger = function(self, event, player, data)
        if player:getMark("@my_mark") == 0 then return false end
        -- ...
        room:removePlayerMark(player, "@my_mark")
        return true
    end,
}
```

### 16.3 覺醒技模式

```lua
skill = sgs.CreateTriggerSkill {
    name = "my_wake",
    frequency = sgs.Skill_Wake,
    events = { sgs.EventPhaseStart },
    waked_skills = "new_skill1,new_skill2",
    can_wake = function(self, player)
        return player:getMark("my_wake") == 0
    end,
    on_trigger = function(self, event, player, data)
        if player:getPhase() ~= sgs.Player_Start then return false end
        if not self:can_wake(player) then return false end
        local room = player:getRoom()
        room:broadcastSkillInvoke(self:objectName())
        room:doLightbox("$my_wakeAnimate", 3000)
        room:changeMaxHpForAwakenSkill(player, -1, self:objectName())
        room:handleAcquireDetachSkills(player, "new_skill1")
        room:addPlayerMark(player, "my_wake")
        return false
    end,
}
```

### 16.4 主公技模式

武將名稱尾綴 `$`：

```lua
my_lord = sgs.General(extension, "my_lord$", "wei", 4)
```

技能內使用：

```lua
on_trigger = function(self, event, player, data)
    if player:hasLordSkill(self:objectName()) then
        -- 觸發主公技
    end
end
```

### 16.5 技能標記 (Mark) 使用

```lua
-- 使用 @ 前綴的標記（會在 UI 顯示）
room:addPlayerMark(player, "@my_mark", n)
room:removePlayerMark(player, "@my_mark", n)
player:getMark("@my_mark")

-- 無 UI 顯示的內部標記
room:setPlayerMark(player, "internal_flag", 1)
player:getMark("internal_flag")
```

### 16.6 引擎識別的旗標與屬性

改寫規則的技能透過下列名稱掛入引擎，不需要修改 C++ 核心。玩家旗標以 `room:setPlayerFlag` 設定，由設定者負責移除。

| 名稱 | 種類 | 效果 |
|------|------|------|
| `slashNoDistanceLimit` | 玩家旗標 | 其【杀】無距離限制 |
| `cardIgnoreLegality` | 玩家旗標 | 其非技能牌的第一個目標無視合法性，可為任意角色（含自己）；目標固定的牌只指定這一名角色，其他牌的其餘目標仍依牌面規則；其牌不受 ProhibitSkill 限制 |
| `cardIgnoreLegality:adjacent` | 玩家旗標 | 同上，但第一個目標限其上家或下家，ProhibitSkill 也只對二者失效 |
| `HandPile:<pile>` | 玩家旗標 | `<pile>` 中的牌視為其手牌，語法同 `expand_pile`；`HandPile:%pile` 指其他角色的同名牌堆 |
| `IgnoreInvalidity` | 技能屬性 | 本技能不會無效 |
| `HolderIgnoresInvaliditySkills` | 技能屬性 | 持有者的非裝備技能不受 InvaliditySkill 影響 |
| `HolderSharesLordSkills` | 技能屬性 | 持有者不是主公時，視為擁有主公的主公技（帷帝、圣尊） |

`cardIgnoreLegality` 不改變 `isAvailable()`。要讓平時因目標條件不能用的牌（如滿體力時的【桃】）可用，以 `askForUseCard` 的 `MethodUse` 詢問，並在 pattern 中排除次數已用完的【杀】、【酒】；筹策（`thchouce`）與张弛（`rhzhangchiv`）即如此實作。

記錄型無效化與失去技能分別在 `EventSkillInvalidated`、`EventLosingSkill` 回傳 `true` 拒絕；衍夢（`thyanmeng`）即以上述屬性加這兩個事件實作。

---

## 17. 召喚物/臨時卡牌模式

```lua
-- 建立召喚物
local summon = sgs.Sanguosha:cloneCard("fire_slash", sgs.Card_NoSuit, 0)
summon:setSkillName("my_skill")
summon:addSubcard(real_card:getId())
summon:deleteLater()

-- 卡牌複製
local new_card = existing_card:clone()
new_card:addSubcard(existing_card:getId())
```

---

## 18. 引擎工具與外部模組

```lua
require "lua.config"              -- 載入配置
-- 注意：require 使用不帶副檔名的模組名稱

-- 額外回合由 Room 的 C++ 排程系統統一處理
room:scheduleExtraTurn(target, self:objectName())
```

額外回合完整介面及多實例用法見 [額外回合排程系統](extra-turn-scheduling.md)。

---

## 19. 版本號與元資訊慣例

檔案開頭可包含版本資訊註解：

```lua
--遊戲包名稱：魅包
--版本號：V2.35.1
--最後更新時間：2/3/2014
```

---

## 20. 相容性注意事項

- **避免 C++20 語法**：編譯器可能不支援
- **Lua 5.4 執行期**：引擎內嵌 Lua 5.4.8（[`src/lua/lua.h`](../src/lua/lua.h)）；`CreateLuaState` 已安裝相容層（`src/core/util.cpp`），提供 `bit32.band` 與 legacy `module()`／`package.seeall`，5.2 慣例代碼仍可執行
- **module() 已棄用**：新檔案不應使用 `module()`，直接以 `sgs.Package` 開頭
- **SWIG 綁定**：修改 `src/core/` `src/server/` 的公開 API 後須更新 `swig/*.i`
- **Q_SKILL 巨集**：Lua 技能無需此巨集，僅供 C++ 技能使用
- **card_use 結構**：對 AOE/GlobalEffect 錦囊，框架自動填充目標列表
- **延時錦囊**：須設定 `subclass = sgs.LuaTrickCard_TypeDelayedTrick` 與 `movable`

## Card lifetime and headless verification contract

Lua bindings expose Card aliases, not independent native ownership. A stale
alias is rejected with the exact error `Lua error: attempt to use deleted Card`.
Lua may request retirement only when the manager can prove Lua owns the
transient; otherwise the exact error is
`Lua error: attempt to delete Card with unknown ownership`.

`PendingDelete` has a same-stack grace period: a Card that receives
`deleteLater()` remains usable by the current Lua call stack until that stack
unwinds and the next managed safe point drains the request. A later call must
observe the retired state and receive the deleted-Card error. This grace does
not make a retained alias valid across a safe point.

An alias is a non-owning Lua view identified by the manager's live generation.
Adoption transfers a proven transient into a canonical native owner and
cancels its pending deletion; aliases remain views and do not become owners.
A definition Card is an Engine or Package-owned Card whose lifetime is not
controlled by Lua; `deleteLater()` on it is ignored for compatibility and the
definition remains owned by its native definition owner.

`ObserveOnly` and `ManagedReclaim` are lifetime-policy modes, not game modes.
They describe whether eligible transient Cards are observed only or reclaimed
at managed safe points; callers must not rely on either policy being the
current default. The product headless runner queries the registered real game
modes, with a built-in fallback list when the server is unavailable. The
`50p` mode is now registered as an experimental identity game with one lord,
23 loyalists, 25 rebels and one renegade; its desktop UI and full-game acceptance
remain separate gates. The experimental identity modes `100p` and `1000p` use
one lord and one renegade, with 48/498 loyalists and 50/500 rebels respectively.
Each additional group of 20 seats contributes one complete extra copy of the
standard and maneuvering physical sets (5 or 50 copies). Existing pack and card
bans apply. Copies have their own IDs and retain their original suit and rank.
The draft offers one eligible general ID per seat before distributing additional
choices. Different versions of a character may sit together. Each general ID
can be selected only once during the draft. The unregistered `30p` value remains a synthetic
actor-count stress row, not a product mode.

Headless verification requires an explicit `--exe` and an explicit unsigned
32-bit `--seed`; there is no hardcoded executable default and no implicit
executable discovery. The runner forwards the exact executable and seed to the
child and writes one deterministic CSV row per attempted run. A missing or
duplicate shutdown marker, or a nonzero child exit, makes that row failed.
