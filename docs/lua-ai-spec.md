# Lua AI 規範 (AI Specification)

本文件記錄 `lua/ai/` 下 AI 腳本的撰寫慣例、全域註冊表 API 與最佳實踐。

Isolated AI 的純值 API、共用策略、身份／模式 hook 與未覆蓋邊界，另見
[Isolated AI 共用層對照](isolated-ai-common-layer.md)。下文的 legacy userdata API 不可直接搬進 isolated VM。

---

## 外部 Lua 來源

`lua/ai/` 是部署目錄，由外部 [lolosiyue/extensions](https://github.com/lolosiyue/extensions) 倉庫的 `ai/` 提供，未納入主倉庫版本控制。本文及相關文件中的 `lua/ai/<file>` 表示本機部署相對路徑；函式與註冊表名稱指向該檔案內的符號。

取得程式見 [fetch-extensions.ps1](../tools/ci/fetch-extensions.ps1) 與 [fetch-extensions.sh](../tools/ci/fetch-extensions.sh)。既有工作目錄更新前須保留本地修改；乾淨環境的配置與版本選擇依上述腳本參數。

核對外部來源版本時，在外部倉庫執行：

```powershell
git remote get-url origin
git rev-parse HEAD
git status --short
```

再比較外部 `ai/<file>` 與部署 `lua/ai/<file>` 的內容。報告中的日期、提交與雜湊識別當次來源；未提交修改記錄為本地狀態。只有確認檔案已發布且內容相符時，才以對應提交的檔案網址引用，避免把可變的 `main` 當作歷史版本。

## 1. 檔案結構

### 1.1 層級關係

```
smart-ai.lua          # 核心基底：SmartAI 類別、全域表宣告、工具函數（第一個載入）
PROTECTION_PATTERNS.lua  # 除錯/防崩潰模式範本
{package}-ai.lua      # 套件級 AI 檔案，為各武將技能填入全域註冊表
```

### 1.2 套件級 AI 檔案慣例

檔案命名：`{包前綴}-ai.lua`，例如 `standard-ai.lua`、`mobile-ai.lua`、`sijyu-ai.lua`、`yjcm-ai.lua`

檔案結構順序：

```
1. 技能註冊（sgs.ai_skills 或 addAiSkills）
2. 技能卡片使用邏輯（sgs.ai_skill_use_func）
3. 優先級與價值設定（sgs.ai_use_priority / sgs.ai_use_value）
4. 仇恨值設定（sgs.ai_card_intention）
5. 觸發決策（sgs.ai_skill_invoke）
6. 選擇決策（sgs.ai_skill_choice / sgs.ai_skill_playerchosen）
7. 棄牌決策（sgs.ai_skill_discard / sgs.ai_skill_cardchosen）
8. 其他修飾函數（sgs.ai_slash_prohibit / sgs.ai_need_damaged / sgs.ai_cardneed 等）
```

每個技能以 `--{技能名}` 註解標記區塊開頭。

---

## 2. 技能註冊（Skill Registration）

AI 技能註冊有兩種方式，效果相同：

### 2.1 傳統方式（舊檔案使用）

```lua
local my_skill = {}
my_skill.name = "my_skill"
table.insert(sgs.ai_skills, my_skill)
my_skill.getTurnUseCard = function(self)
    if self:needBear() then return end
    return sgs.Card_Parse("@MySkillCard=.")
end
```

### 2.2 `addAiSkills` 方式（新檔案推薦）

定義於 `smart-ai.lua:8803`，流暢 API：

```lua
addAiSkills("my_skill").getTurnUseCard = function(self)
    if self:needBear() then return end
    return sgs.Card_Parse("@MySkillCard=.")
end
```

### 2.3 `getTurnUseCard` 回傳慣例

| 情況 | 回傳值 |
|------|--------|
| 可以使用技能 | `sgs.Card_Parse("@CardName=subcard_ids")` |
| 不可使用（條件不符） | `return`（nil） |

```lua
-- 無子卡的技能卡
sgs.Card_Parse("@MyCard=.")
-- 有子卡的技能卡
sgs.Card_Parse("@MyCard=id1+id2+id3")
```

---

## 3. 技能卡片使用邏輯（sgs.ai_skill_use_func）

當 AI 決定使用一張技能卡時，引擎查詢此表：

```lua
sgs.ai_skill_use_func.MySkillCard = function(card, use, self)
    -- card: 技能卡物件
    -- use: sgs.CardUseStruct 引用，設定 use.card 與 use.to
    -- self: SmartAI 實例

    -- 填充 use.card（可沿用傳入的 card 或重新解析）
    use.card = card
    -- 或
    use.card = sgs.Card_Parse("@MySkillCard=id")

    -- 填充 use.to（目標列表）
    use.to:append(target)
end
```

### 常用輔助方法（定義於 SmartAI）

| 方法 | 用途 |
|------|------|
| `self:isFriend(player)` | 判斷是否為友軍 |
| `self:isEnemy(player)` | 判斷是否為敵軍 |
| `self:isWeak(player)` | 判斷是否體力低下 |
| `self:isKongcheng(player)` | 判斷是否空城 |
| `self:needBear()` | 是否需保留手牌 |
| `self:needKongcheng(player)` | 是否需維持空城 |
| `self:getOverflow()` | 手牌溢出量 |
| `self:getCardsNum(cardName)` | 取得指定牌數量 |
| `self:sortByUseValue(cards, desc)` | 按使用價值排序 |
| `self:sortByKeepValue(cards)` | 按保留價值排序 |
| `self:getCardNeedPlayer(cards, ...)` | 最需要這些牌的隊友 |
| `self:findPlayerToDraw(...)` | 適合補牌的目標 |
| `self:doDisCard(player, flags)` | 是否該拆棄目標牌 |
| `self:getDangerousCard(player)` | 危險牌（如八卦陣） |
| `self:getValuableCard(player)` | 有價值牌 |
| `self:AssistTarget()` | 輔助目標（配合技） |
| `self:canAttack(player)` | 能否攻擊目標 |
| `self:canDraw(player)` | 目標能否摸牌 |
| `self:canDiscard(from, flags)` | 能否棄置目標牌 |
| `self:needToThrowArmor()` | 是否需要棄掉防具 |
| `self:willSkipPlayPhase(player)` | 是否會跳過出牌階段 |
| `self:hasSkills(skillList, player)` | 是否有列表中任一技能 |
| `self:ajustDamage(from, to, dmg, card)` | 計算修正後傷害 |
| `hasManjuanEffect(player)` | 是否有滿寵技能影響（定義於 `lua/ai/bgm-ai.lua`） |
| `hasJueqingEffect(from, to, nature)` | 是否有絕情效果 |

---

## 4. 全域註冊表（Global Registration Tables）

以下為 `smart-ai.lua:62-152` 定義的核心回呼表。

### 4.1 技能觸發決策

```lua
-- 觸發/不觸發（回傳 true/false）
sgs.ai_skill_invoke.skill_name = function(self, data)
    local damage = data:toDamage()
    return self:isFriend(damage.to)
end

-- 簡寫：總是觸發
sgs.ai_skill_invoke.skill_name = true
```

### 4.2 選項選擇

```lua
sgs.ai_skill_choice.skill_name = function(self, choices, data)
    -- choices: 以 "+" 分隔的選項字串
    -- data: QVariant
    local target = data:toPlayer()
    if self:isFriend(target) then return "recover" end
    return "draw"
end
```

### 4.3 玩家選擇

```lua
sgs.ai_skill_playerchosen.skill_name = function(self, targets)
    -- targets: sgs.SPlayerList（引擎過濾後的候選）
    targets = sgs.QList2Table(targets)  -- 轉為 Lua Table 方便操作
    self:sort(targets, "defense")
    for _, enemy in ipairs(self.enemies) do
        if self:doDisCard(enemy, "he") then return enemy end
    end
    return nil  -- 回傳 nil 表示取消
end

-- 同時設定選擇造成的仇恨變化
sgs.ai_playerchosen_intention.skill_name = function(self, from, to)
    if self:isEnemy(to) then sgs.updateIntention(from, to, 80) end
end
```

### 4.4 棄牌決策

```lua
sgs.ai_skill_discard.skill_name = function(self, discard_num, min_num, optional, include_equip)
    local cards = sgs.QList2Table(self.player:getCards("he"))
    self:sortByUseValue(cards, true)
    local give = {}
    for _, c in ipairs(cards) do
        table.insert(give, c:getEffectiveId())
        if #give >= discard_num then break end
    end
    return give  -- 回傳卡牌 ID 列表
end
```

### 4.5 卡牌選擇（從目標區域選牌）

```lua
sgs.ai_skill_cardchosen.skill_name = function(self, who, flags, method)
    -- who: 目標玩家
    -- flags: "h"（手牌）/ "e"（裝備）/ "j"（判定區）
    local cards = sgs.QList2Table(who:getCards(flags))
    return cards[1]:getId()  -- 回傳卡牌 ID
end
```

### 4.6 卡牌回應（cardask）

```lua
sgs.ai_skill_cardask["@pattern"] = function(self, data)
    -- data: 取決於上下文
    local damage = data:toDamage()
    -- 回傳卡牌 ID 表示打出該牌，回傳 "." 表示取消/無法打出
    for _, card in sgs.qlist(self.player:getHandcards()) do
        if card:isRed() then return card:getEffectiveId() end
    end
    return "."
end

-- 簡寫：總是回應「可」
sgs.ai_skill_cardask["@pattern"] = true
```

### 4.7 複合技能使用（@@）

```lua
sgs.ai_skill_use["@@complex_skill"] = function(self, prompt)
    -- 回傳 Card_Parse 字串或 "."
    return "@@MyCard=id1+id2"
end
```

### 4.8 殺閃禁止

```lua
-- 阻止對目標使用殺（回傳 true 即禁止）
sgs.ai_slash_prohibit.skill_name = function(self, from, to, card)
    if self:isFriend(from, to) then return false end
    return from:getHp() < 2
end
```

### 4.9 手推車選牌

```lua
sgs.ai_skill_askforag.skill_name = function(self, card_ids, data)
    for _, id in ipairs(card_ids) do
        local card = sgs.Sanguosha:getCard(id)
        if card:isKindOf("Peach") then return id end
    end
    return -1  -- 放棄
end
```

### 4.10 給予牌決策

```lua
sgs.ai_skill_askforyiji.skill_name = function(self, card_ids)
    return card_ids  -- 回傳要給出的 ID 列表
end
```

### 4.11 拼點決策

```lua
sgs.ai_skill_pindian.skill_name = function(minusecard, self, requestor, maxcard, mincard)
    -- callback 必須回傳 Card 物件；數字 ID 不會通過 SWIG Card* 轉換。
    if self:isEnemy(requestor) then return maxcard end
    return mincard or minusecard
end
```

AI 自己發起拼點時，`SmartAI:askForPindian` 會優先讀取
`self.<reason>_card`；主動技能決策應在提交使用時保存 Card 物件。

### 4.12 ViewAsSkillV2 主動技決策

ViewAsSkillV2 不另設平行 callback 表；出牌階段沿用 `ai_fill_skill`／
`ai_skill_use_func`，特定詢問沿用 `ai_skill_use[pattern]`。新簽名只增加選用的
`request` 參數，Lua 5.4 會忽略多餘參數，因此舊 AI 不需修改。

Play phase 空閒時機：

```lua
sgs.ai_fill_skill.skill_name = function(self, inclusive, request)
    local card = sgs.ActiveSkillCard()
    card:setSkillName("skill_name")
    -- card:addSubcard(id)       -- n > 0 時加入選牌
    -- card:setUserString(value) -- 技能需要 opaque choice 時使用
    return card
end

sgs.ai_skill_use_func.skill_name = function(card, use, self, request)
    local target = self.enemies[1]
    if not target then return end
    use.card = card
    use.to:append(target)
end

sgs.ai_use_value.skill_name = 6
sgs.ai_use_priority.skill_name = 3
sgs.ai_card_intention.skill_name = 80
```

特定 `askForUseCard`／`@@skill` 詢問：

```lua
sgs.ai_skill_use["@@skill_name"] = function(self, prompt, method, pattern, request)
    -- 沒有 request 時是舊版一般詢問路徑。
    if not request then return "." end

    local card = self:getMaxCard()
    local target = self.enemies[1]
    if not card or not target then return end

    return {
        cards = { card:getEffectiveId() },
        targets = { target:objectName() },
        user_string = ""
    }
end
```

| `request` getter | 用途 |
|------------------|------|
| `isValid()` | 是否為可用的 V2 activation request |
| `getReason()` / `getPattern()` | 使用或回應情境 |
| `getPrompt()` / `getHandlingMethod()` | `askForUseCard` 的提示與處理方法 |
| `getInitiator()` | 發起技能的 `ServerPlayer` |
| `getActivationSkillName()` / `getActivationInstanceId()` | 玩家實際使用的技能入口 |
| `getSourceSkillName()` / `getSourceInstanceID()` | root source 技能實例 |
| `isActivationQuotaAvailable()` / `isSourceQuotaAvailable()` | 入口與來源配額狀態 |

| 入口 | 舊版回傳 | V2 升級回傳 |
|---|---|---|
| `ai_fill_skill` | Card 或 Card 陣列 | 相同；第三參數可讀取 request |
| `ai_skill_use_func` | 修改 `use` | 相同；第四參數可讀取 request |
| `ai_skill_use[pattern]` | 卡牌使用字串或 `"."` | `{cards, targets, user_string}`；第五參數可讀取 request |

回應轉化的 `ai_cardsview`／`ai_cardsview_valuable` 同樣沿用原 registry 與回傳格式，
新式 callback 可讀取第 4 個選用 `request`：

```lua
sgs.ai_cardsview.skill_name = function(self, class_name, player, request)
    if class_name ~= "Jink" then return end
    if request and request:getReason() ~= sgs.CardUseStruct_CARD_USE_REASON_RESPONSE then
        return
    end
    return "jink:skill_name[no_suit:0]=."
end
```

舊三參數 callback 無需修改。V2 會先按當前 response／response-use 情境建立 request，
再依序查 activation skill callback、source skill callback；回傳牌會補上 request 的
activation/source instance 身分。legacy ViewAsSkill 仍使用 `isEnabledAtResponse()`，不建立 request。
舊字串本身不承載 instance ID；`SmartAI:askForCard()` 會在第二回傳值附上該候選牌的
request，LuaAI bridge 複製 request 並補回精確身分後才交給 Room 權威驗證。舊 AI 只回傳
單一字串時，第二值自然為 nil；bridge 會依 activation skill 名稱及同一 reason／pattern
重建 request，因此保持相容。

`ai_skill_use` 的舊字串仍只解析一次；若字串中的技能名符合當前 activation 或 source，
Room 會補上權威 instance 身分再驗證。結構化表的 `cards` 必須是整數 ID 陣列，
`targets` 必須是玩家 objectName 陣列；欄位型別錯誤會 fail-closed。

`ActiveSkillCard` 的 `ai_skill_use_func`、`ai_use_value`、`ai_use_priority` 與
`ai_card_intention` 均以 `card:getSkillName()` 索引。`ai_card_intention` 可使用固定數值或
既有的函數簽名；attached activation 未設定專屬項目時會先回退 source skill，最後才回退
共用的 `ActiveSkillCard` 類別項目。

| 時機 | AI 入口 | 回傳／提交格式 |
|---|---|---|
| Play phase 空閒 `activate` | `ai_fill_skill` → `ai_skill_use_func` | `ActiveSkillCard`／普通轉化 Card + `CardUseStruct` |
| 特定 `askForUseCard`／回應詢問 | `ai_skill_use[pattern]` | 舊字串或 `{cards, targets, user_string}` |
| 回應牌列舉／估值 | `ai_cardsview_valuable` → `ai_cardsview` | 舊卡牌字串／字串陣列；第 4 參數可讀取 request |

`ActiveSkillCard` 只承載 AI 選出的 subcards、targets 與 user string；Room 仍會按 skill name
解析 activation instance，重跑 `resolveActiveSkillRequest()` 並建立權威最終 Card。同名多實例
時，`fillSkillCards()` 會先取得第一個通過 `canActivate`／配額檢查的 request，把 activation
與 source instance 寫入虛擬牌，並將同一 request 傳給後續 `ai_skill_use_func`；沒有可用
instance 時不加入候選牌。attached 入口沒有專屬 fill／use_func 時會回退 source skill callback。

### 4.13 卡牌需要判斷

```lua
sgs.ai_cardneed.skill_name = function(to, card, self)
    return to:getHandcardNum() < 3 and card:isRed()
end
```

### 4.14 需要受傷判斷

```lua
sgs.ai_need_damaged.skill_name = function(self, attacker, player)
    if attacker and self:isEnemy(attacker, player) and self:isWeak(attacker)
    then return not self:isWeak(player) end
    return false
end
```

### 4.15 蠱惑相關

```lua
sgs.ai_guhuo_card.skill_name = function(self, toname, class_name)
    if class_name == "Slash" then
        local cards = self:addHandPile("he")
        for _, h in sgs.list(cards) do
            if h:isRed() then
                local c = dummyCard(toname)
                c:setSkillName("skill_name")
                c:addSubcard(h)
                return c:toString()
            end
        end
    end
end
```

### 4.16 使用修正

```lua
-- 使用前修正（影響出牌決策）
sgs.ai_use_revises.skill_name = function(self, card, use)
    if card:isKindOf("Slash") and not card:isVirtualCard() then
        sgs.ai_use_priority[card:getClassName()] =
            sgs.ai_use_priority[card:getClassName()] + 3
    end
end
```

### 4.17 動態價值

```lua
sgs.dynamic_value.damage_card.MySkillCard = true
sgs.dynamic_value.control_usecard.MySkillCard = true
sgs.dynamic_value.benefit.MySkillCard = true
sgs.dynamic_value.lucky_chance.MySkillCard = true
```

---

## 5. 卡牌優先級與價值系統

### 5.1 數值設定

```lua
-- 出牌價值（越高越優先使用）
sgs.ai_use_value.MyCard = 6.7
sgs.ai_use_value.MyCard = 0  -- 不使用

-- 出牌優先級（越小越優先）
sgs.ai_use_priority.MyCard = 3.0
sgs.ai_use_priority.MyCard = 2.635  -- 插在武器中間

-- 卡牌保留價值（越高越不想丟）
sgs.ai_keep_value.MyCard = 4.5

-- 武器射程
sgs.weapon_range.MyWeapon = 4

-- 防具價值
sgs.ai_armor_value.MyArmor = function(player, self, card)
    return 6
end

-- 花色優先級
sgs.ai_suit_priority.skill_name = "club|spade|heart|diamond"
```

### 5.2 浮點數間隔約定

| 範圍 | 用途 | 範例值 |
|------|------|--------|
| 0–1 | 棄牌/不重要的操作 | 0, 0.5 |
| 1–2 | 戰術性錦囊 | 1.2, 1.6 |
| 2–3 | 武器裝備 | 2.3, 2.635 |
| 3–5 | 延時錦囊、普通技能 | 3.0, 4.0 |
| 5–8 | 關鍵技能、過河拆橋等 | 5.5, 6.7 |
| 8–9 | 強力技能 | 8.0, 8.2 |
| 9+ | 桃、無中等核心牌 | 9.5, 9.9 |

---

## 6. 仇恨值系統（Intention）

```lua
-- 固定值（負數降低仇恨＝友好，正數增加仇恨＝敵意）
sgs.ai_card_intention.MyCard = -80    -- 非常友好
sgs.ai_card_intention.MyCard = 80     -- 非常敵意
sgs.ai_card_intention.MyCard = 0      -- 中性

-- 函數形式（動態計算）
sgs.ai_card_intention.MyCard = function(self, card, from, tos)
    local intention = -20
    for _, to in sgs.list(tos) do
        sgs.updateIntention(from, to, intention)
    end
end
```

### 常見仇恨值參考

| 情境 | 建議值 |
|------|--------|
| 給隊友補牌/補血 | -80 ~ -100 |
| 對敵人造成傷害 | 80 ~ 100 |
| 棄對手關鍵牌 | 50 ~ 80 |
| 給對手廢牌 | 0 |
| 無差別效果 | 0 ~ 20 |
| 對主公不敬 | +30 額外 |

---

## 7. SmartAI 方法擴展

### 7.1 新增工具方法

```lua
-- 在套件級檔案中直接定義
function SmartAI:myHelper(player, card)
    return self:isFriend(player) and card:isRed()
end
```

### 7.2 覆寫預設方法

```lua
function SmartAI:useCardMyCardType(card, use)
    -- 覆寫 useCardMyCardType 方法
    if not self:canAttack(enemy) then return end
    use.card = card
    use.to:append(enemy)
end
```

### 7.3 套件連接（aiConnect）

```lua
-- 註冊套件連接，讓 useCardByClassName 能查詢套件策略
function aiConnect(player)
    local connects = {}
    -- 預設連接
    -- ...
    return connects
end

-- 在 SmartAI:useCardByClassName 中查詢
sgs.ai_skill_carduse["my_connect"] = function(self, card, use)
    if card:isKindOf("Slash") then
        -- 自訂殺的使用邏輯
        return true  -- 回傳 true 表示接管決策
    end
end
```

---

## 8. 工具函數與全域輔助

### 8.1 定義於 [`lua/utilities.lua`](../lua/utilities.lua)

由 [`lua/sanguosha.lua`](../lua/sanguosha.lua) 以 `dofile` 載入（sanguosha.lua:16）。

| 函數 | 說明 |
|------|------|
| `sgs.QList2Table(ql)` | QList 轉 Lua Table |
| `sgs.qlist(obj)` | 迭代 QList |
| `sgs.list(obj)` | 通用迭代（支援 QList 與 Table） |
| `RandomList(tbl)` | 隨機順序列表（定義於 `extensions/addFunction.lua`） |

### 8.2 定義於 `smart-ai.lua`

| 函數 | 說明 |
|------|------|
| `addAiSkills(name)` | 註冊 AI 技能（回傳空白表） |
| `isCard(name, card, player)` | 判斷卡牌是否為指定類型（含轉化） |
| `isRolePredictable()` | 身份是否可預測 |
| `getKnownCard(player, ...)` | 獲取已知的特定牌數量 |
| `getCardsNum(name, player, from)` | 計算指定牌總數 |
| `getKnownCards(player, from)` | 獲取所有已知牌 |
| `hasManjuanEffect(player)` | 是否有滿寵技能影響（定義於 `lua/ai/bgm-ai.lua`） |
| `hasJueqingEffect(from, to, nature)` | 是否有絕情效果 |
| `dummyCard(name)` | 建立虛擬卡用於判斷（SWIG 導出的 C++ 全域函數，[`src/core/util.h`](../src/core/util.h)） |
| `dumpGameState(room, card)` | 除錯用狀態傾印 |

---

## 9. 卡牌解析（Card_Parse）

技能卡解析格式：

```lua
-- 無子卡（技能卡本身不消耗牌）
sgs.Card_Parse("@CardName=.")

-- 有子卡
sgs.Card_Parse("@CardName=id1+id2+id3")

-- 動態拼接
sgs.Card_Parse("@CardName="..table.concat(id_list, "+"))
```

---

## 10. SmartAI 排序方法

| 方法 | 說明 |
|------|------|
| `self:sort(list, key)` | 按指定 key 排序（hp / defense / handcard） |
| `self:sortByUseValue(cards, desc)` | 按使用價值排序（高→低） |
| `self:sortByKeepValue(cards)` | 按保留價值排序（低→高＝先丟） |
| `self:sortByCardNeed(list)` | 按卡牌需求排序 |

---

## 11. 自訂事件回呼

```lua
sgs.ai_event_callback[event_type].skill_name = function(self, event, player, data, room)
    -- 自訂事件處理
    -- 回傳 true 表示中斷事件鏈
    return false
end
```

---

## 12. 選擇反饋（ai_choicemade_filter）

```lua
sgs.ai_choicemade_filter.cardUsed.skill_name = function(self, player, promptlist)
    -- 卡牌使用後的仇恨調整
end

sgs.ai_choicemade_filter.skillInvoke.skill_name = function(self, player, promptlist)
    -- 技能觸發後的仇恨調整
end

sgs.ai_choicemade_filter.cardChosen.skill_name = function(self, player, promptlist)
    -- 選牌後的仇恨調整
end
```

---

## 13. 命名慣例

| 類別 | 模式 | 範例 |
|------|------|------|
| AI 技能表變數 | `{技能名}_skill` | `nosjujian_skill`、`kuangxi_skill` |
| 技能卡名稱 | `{技能名}Card`（PascalCase） | `NosJujianCard`、`MobileZhiQiaiCard` |
| 解析標記 | `@{技能名}Card` | `@NosJujianCard`、`@MobileZhiQiaiCard` |
| 註冊表鍵（技能） | 全小寫底線 | `nosjujian`、`mobilezhiqiai` |
| 註冊表鍵（卡牌） | PascalCase | `NosJujianCard`、`MobileZhiQiaiCard` |
| 註冊表鍵（cardask） | `"@標記"` | `"@nosenyuan-heart"`、`"@xiaoguo"` |
| 註冊表鍵（複合） | `"@@標記"` | `"@@guowu2"`、`"@@yuqi1"` |
| SmartAI 方法 | camelCase | `useCardByClassName`、`targetRevises` |
| 全域輔助函數 | camelCase | `addAiSkills`、`isCard`、`getKnownCard` |

---

## 14. 檔案載入順序

1. [`lua/config.lua`](../lua/config.lua) — 設定載入（`src/server/room-runtime.cpp:469`）
2. `lua/sanguosha.lua` — 主載入入口：內部依序 `dofile` `lua/utilities.lua`（工具函數，sgs.QList2Table 等）與 [`lua/sgs_ex.lua`](../lua/sgs_ex.lua)（基礎 API，CreateTriggerSkill 等）（sanguosha.lua:16-17）
3. `lua/ai/smart-ai.lua` — SmartAI 類別與全域表（`src/server/room-runtime.cpp:474`）
4. `lua/ai/{套件}-ai.lua` — 各套件 AI（依賴關係自行處理）

套件級檔案內無明確載入依賴 — 所有 AI 檔案均在伺服器啟動時載入，並填入全域表。

---

## 15. AI 執行環境與錯誤處理

### 15.1 通用 AIRequest／AIResult

AI callback 不再以技能專用 request/result 互相轉接。`activate` 與 `askForUseCard`
都接收唯讀 `AIRequest`，並回傳可序列化的 `AIResult`；結果至少包含 `decisionId`、
`stateRevision`、標記式 `ActionKind` 與 `CardActionSpec`。ActiveSkillV2 的
activation/source identity 與 quota 只放在 `AIRequest.SkillActionContext`。

`AIResult` 返回後立即複製為 value；不得把 Card 指標、Lua userdata 或 callback 暫存交給
Gameplay。RoomThread 會驗證 result 是否回送同一 request 的 revision、牌 ID、目標 ID
與 quota，失敗即 fail-closed。Room 的權威 gameplay revision ledger 會在牌移動、HP／玩家
屬性、死亡狀態、mark、技能集合／instance state、phase／current、card limitation 等會影響
決策的 mutation 完成後推進；純 request/query、log、animation 與 notification 不推進。
提交時若 Room 已不在 request 的 revision，結果視為 stale 並拒絕。

`Player::flags` 暫不直接推進 revision：既有 `smart-ai.lua` 會在一次 decision 內把同一個
namespace 當推演暫存使用，若視為權威 mutation，所有合法 legacy result 都會被誤判 stale。
需要影響 isolated AI 的新 gameplay 狀態必須使用 typed property、mark、skill instance state
或其他已分類的權威 API；不得新增依賴 generic AI scratch flag 的 isolated decision contract。

`activate` 的 legacy callback 仍可在 callback 期間填寫 `use.card`／`use.to`；bridge 只在
同一 gate 內讀取其牌 ID 與目標 ID，複製成 `AIResult.CardActionSpec` 後才提交，禁止把
`use_card` 指標保存到下一次 callback 或交給 Gameplay。`askForUseCard` 則直接回傳同一
`CardActionSpec` 的結構化欄位。

### 15.2 AI VM 分離與遷移模式

- Isolated 是獨立的新架構。SmartAI 的函式與 hook 契約只作行為參考，不是 isolated 決策的依賴；
  C++ 既有 legacy fallback 只屬一般模式的相容保底，觸發不計入 isolated 驗收；國戰 strict
  路由不提供這條保底。
- 每個 Room 的 `AiLuaRuntime` 與 Gameplay Lua VM 分離；Isolated handler 只取得
  value-only request、viewer-scoped `AIWorldView`、decision-scoped `AiRng` 與 `AiData`。
- `LegacyDirect` 僅供過渡；`LegacyAdapted` 將既有 `activate`／`askForUseCard` 結果複製成
  `AIResult`，再走通用 Room 驗證 gate。
- 一般模式的決策預設走 `Isolated`：handler 必須透過純值 request 自主作答；未覆蓋、無法作答、過期或出錯均為待補缺口。
  一般模式仍可按 callback 選擇 `LegacyAdapted`／`LegacyDirect`，其結果不計入 isolated 驗收。
  國戰的二十個公開 AI callback 則強制走 `Isolated`；`AiLegacyDirectCallbacks`／
  `AiLegacyAdaptedCallbacks` 對這些 callback 不得改路由，`runAnswer`、`decideResponse`、
  `decide` 的 strict 分支遇到未覆蓋、拒答、過期或錯誤時直接拒絕，不回 SmartAI。
- `AiData` 持久化由 C++ `AiDataStore` 管理固定路徑、JSON/大小驗證、process lock 與
  原子寫入；Isolated VM 不取得 raw `io`、`os`、`coroutine` 或 native `sgs` binding，
  只可呼叫 `ai_data.read()`／`ai_data.write(json)`。C++ 會重建只含 primitive enum 的安全
  `sgs` table；`Player::Phase`、`Card::Suit` 與 `Card::HandlingMethod` 常數由各自 `staticMetaObject` 的 `QMetaEnum`
  反射注入，不另維護手寫 key/value 清單。
- `AiLegacyDirectCallbacks`、`AiLegacyAdaptedCallbacks`、`AiIsolatedCallbacks`
  可用 `activate`、`askForUseCard` 或 `askForUseCard:skill_name` 設定 callback 級路由；
  Room 初始化後路由表凍結。未設定的 callback 預設 `Isolated`，但國戰二十個公開 callback
  的路由固定為 `Isolated`，不接受前兩份 legacy override。
- `isolated-bootstrap.lua` 只管理 generic handler registry、dispatch 與統一的結果轉換（§15.2.3）；C++ 在 sandbox 安裝後、
  configured scripts 之前 mandatory 載入 `isolated-facades.lua`。後者是整個 Isolated Runtime
  共用的 value facade 層，不屬於 `AiIsolatedScripts` allowlist，也不依賴任何 decision-specific
  dispatcher。
- generic decision handler 以 `ai_register_handler(kind, function(self, request) ... end)` 註冊。
  `activate` 與 `use_card` 都由 bootstrap 先建立純值 `SmartAIView`；`self.player` 是
  `PlayerView`。world view 缺失或 viewer／self 不匹配時不會呼叫 handler，直接回傳
  unhandled。bootstrap、mandatory facade 與 configured scripts 都受 initialization
  instruction budget 保護，超限時只停用該 Room 的 Isolated VM，不阻塞 Room 建立。
- `AiIsolatedScripts` 只接受 `lua/ai/isolated/` 下的單一 `.lua` 檔名；腳本在 mandatory
  runtime 層就緒後由 C++ loader 載入。
- `ask-for-use-card.lua` 只提供 use-card pattern／skill registry 與
  decision-specific dispatch；pattern handler 使用
  `ai_skill_use[pattern] = function(self, prompt, request)` 註冊，legacy 形狀的
  callback 另由 `ai_skill_use_legacy` 註冊（§15.2.3）。`PlayerView`
  依 snapshot 現有的 string／number／boolean 欄位與 legacy 命名規則動態建立 scalar getter；
  集合由明確的 value facade adapter 提供。C++ 內部的 `AISkillView` 只是 DTO，Lua 端只取得
  `SkillView`，不暴露其 native 位址。Room 衍生行為、native-returning 與 mutation 方法不會
  自動生成，查詢時回 `nil`。skill exact handler 優先於 pattern handler，之後才是 prompt 前綴（§15.2.3）。
  尚未註冊或 facade 無法建立的 request 回傳 unhandled，audit 分類為 `NotCovered`，不得
  計入 `Mismatch`。
- 第一個正式 handler 是 `standard-ai.lua` 的 `@@lianying`。目前只覆蓋官方可由
  `AIWorldView` 完整重現的確定分支：自身 phase 不晚於 `Play` 且 `lianying` mark 為 1；
  handler 透過 `self.player` 與 C++ 注入的 `sgs.Player_Play` 判斷，不含 phase magic number；
  需要 move/effect userdata 或友方排序的其餘分支維持 `NotCovered`。
- 覆蓋狀態以 `ai_coverage` 申報與決策結果共同觀察；登記 registry 不等於實際作答。
- `AIResult` boundary 限制單字串 64 KiB、選牌 2048 張、目標 64 名，避免 payload 從 Lua
  allocator 放大到 C++ heap。
- 一般模式的 AI VM 錯誤、無 handler 或 instruction budget 超限時走該玩家現有 legacy AI
  fallback；memory/instruction 錯誤在 callback 返回後才重建 VM。國戰 strict 路由不走這個
  fallback，錯誤與無 handler 都是拒絕／未完成缺口。
- 存活超過 16 人時，帶錯誤碼的失敗不走 legacy fallback（大局的 SmartAI 一次要數分鐘）：
  `AI_INSTRUCTION_LIMIT` 先以兩倍預算重跑一次；一般模式仍依既有相容路徑處理，國戰 strict
  路由重試後仍失敗就放棄作答，出牌階段為 Pass，其他題用呼叫端的預設值，並記錄
  `Isolated AI fault contained`。國戰的 unhandled 與 unsupported 不交給 SmartAI，維持
  `NotCovered`／strict rejection。

超限診斷會在 instruction hook 首次耗盡預算、Lua stack 尚未展開時輸出
`[AI_LIMIT]` 與最多 32 層 `[AI_LIMIT_STACK]`（檔案、行號、函式，不輸出參數或 locals）。
決策附帶 decision ID、viewer、kind、reason、budget scale；event／初始化超限另標示
`callback=event_or_initialization`。同一次預算的巢狀 `pcall` 不重複輸出堆疊。

設定程序環境 `QSAN_AI_DIAGNOSTICS=1` 可取得 `[AI_PHASE_BEGIN]`／`[AI_PHASE_END]`
及 `elapsed_ms`：`make_request`、`choice_projection`、`decision_context`、`answer_route`、
`isolated_with_retry`、`isolated_attempt`、`push_request`、`lua_callback`、`parse_result_gc`、
`instruction_retry`、`vm_rebuild`、`vm_shutdown`、`vm_initialize`。未啟用時只輸出至少
1000 ms 的階段結束；超限堆疊始終輸出。階段有包含關係，不能將所有 elapsed 相加；
`make_request` 尚未填入 choice reason，以 decision ID 對照後續記錄。這些僅為觀測，
不更改預算、重試、fallback 或遊戲結果，也不提供 wall-clock timeout。

同一診斷開關亦啟用決策 callback 的指令抽樣：每 10,000 Lua VM 指令取最多
32 層堆疊，以來源檔案／函式定義行聚合，最多 512 個符號，不讀參數或 locals。
`[AI_PROFILE]` 列出本題實際預算、扣除指令數與抽樣數；超限或使用至少半數預算時，
`[AI_PROFILE_HOT]` 分別輸出 self／inclusive 前 15 個符號。inclusive 每份 stack
對同一符號只計一次，避免遞迴重複累加。這是抽樣熱點，非精確呼叫數或時間排名；
不涵蓋 native query 內部成本，符號／深度上限亦可能省略資料。未啟用時不抽樣。

#### 15.2.1 AIWorldView

模式／身份 hook 與 Room 身份明示服務的介面與相容界線見
[隔離 AI 分層](isolated-ai-layer.md)，模式政策的 Lua 入口見
[模式 AI 政策](lua-ext-spec.md#77-模式-ai-政策sgsregistermodeai)。模式規則與觀察者推測
狀態保留在每個 Room 的 Lua VM，`mode_policy` 僅傳遞已驗證的純值判定至隔離 AI。

`request.world_view` 是 request 建立當下的 immutable value snapshot，不含 `Room *`、
`ServerPlayer *`、`Card *`、`QVariant` userdata 或 Lua userdata。

一般模式內建 AI 的逐席事件回呼在讀取手牌、牌區或己方棄牌規則時才投影該欄位，
並在本次回呼重用結果。查詢受同一 viewer、Room revision 和技能版本約束，
`pairs` 仍會列舉這次事件可見的欄位。回呼結束後，保留的 table 無法補查欄位。

百人、千人標準身分局的模式評估會遍歷每席的可見標記，建立快照時就填入這些標記。
每席都存活、回合計數都是零且觀察者從未確認清除時，三種清除次數都維持零。
其餘情況按原順序核對出牌階段、回合與旗標的清除紀錄。
隔離 AI 的事件回呼先取得其他席位的名稱，按存活順序索引關係。
需要基本屬性或建立隱式存取方法時，從本次已過濾的快照補齊該席的純值。
防具效果名稱只在已知時提供。`pairs` 會載入可列舉的欄位，`next` 與 `rawget` 只看已載入的值。
決策請求、事件觀察者本人的資料及自訂身分和國戰沿用各自的投影流程。

同一份快照內，各玩家的延遲讀取表共用同類型的查詢函式。弱鍵表（weak-key table）
把 Lua 表對應到該次快照的席位或名稱。每次讀取會檢查 Lua 狀態和快照識別碼，
並沿用該欄位的可見性與版本檢查。單欄位查詢只回傳所需數值、牌列或規則。

標準身分模式的 `evaluateModeAI` 在同一次目標評分中重用該觀察者的存活座次、
推測身分計數、角色分數表和防禦排序。排序從原座次開始，同分沿用既有順序處理，
每個目標仍取得該次排序所用的估算依據。各目標的標記扣減、`unknown_rebel` 與
局勢暫存分開處理。下一位觀察者或下一次評估會重新建立這些資料。

`distances` 的權威計算可在同一 Room 的相同 stateRevision、技能 generation、
存活名單及距離技能登錄下重用；各 viewer 仍分別投影手牌、技能私有狀態、身份與
mode_policy。回傳值的修改不回寫共用距離表。玩家屬性、標記、旗標、tag、牌區、
固定距離與 Room tag 的變更須立即推進 revision；工作執行緒的通知不等主執行緒
處理 Qt 事件後才失效。`distanceTo_*` 是派生顯示屬性，不反過來使計算結果失效。
一般模式的大局效能基線仍可開啟 SmartAI；國戰以 strict isolated 路由為準，SmartAI 不再是
其 fallback 或驗收基線。

Legacy SmartAI 的模式策略啟用判斷只查已註冊策略與自訂身份，與
`evaluateModeAI` 的 `managed` 條件一致；自訂身份判斷依 Room revision 快取，
包含死亡玩家。沒有策略的一般身份場直接執行原有 SmartAI，不為這個布林判斷
建立距離、牌區或技能快照；新策略註冊立即生效。有策略時仍建立 viewer 專屬快照。

| 欄位 | 內容與可見性 |
|---|---|
| `revision` | 字串形式的 Room revision，必須等於 `request.state_revision` |
| `self` | viewer 的 HP、phase、identity、marks、可見 skill instances 等值資料 |
| `players` | 其他玩家的 public/viewer-visible 摘要與 skill `correctState`；不含手牌 identity 或私有 skill `state` |
| `hand_cards` | 僅 viewer 自己的手牌 `CardView` 值欄位與 `isKindOf` 型別名稱集合 |
| `current_player`／`current_phase` | 當前回合權威狀態 |
| `player_order`／`alive_player_order` | Room 的玩家名單與存活名單順序，元素只有 object_name；不以 self／players 的排列猜測座次 |

20P、50P、100P 和 1000P 的原生查詢共用同一盤面建立的存活名稱集合。查詢禁制、次數修正和距離時用它確認成員資格，Lua 列舉及外部輸出仍沿用 `alive_player_order`。牌堆可見性按當次 viewer 判斷。

這些模式在相同盤面與技能版本下可共用一般身分局的公開技能資料。本人技能狀態與
國戰來源仍逐席判斷。有私人事件或私有牌號的接收者會取得各自過濾的事件紀錄。
標記的授權名單有獨立版本，即使數值未變，名單變動也會重查權限。還原房間狀態
會使既有的公開事件紀錄和標記授權版本失效。

國戰未公開的武將、勢力與原生技能不進入其他 viewer 的 snapshot；透過
`only_viewers` 設定的 mark 只會出現在授權 viewer 的 `public_marks`。Lua 端只以 primitive、
array 與 string-key table 讀取 snapshot。

| Value facade | 純查詢 API |
|---|---|
| `PlayerView` | scalar getters、`getMark(name)`、`hasSkill(name)`、`getEquips()`、`getJudgingArea()`、`getSkills()` |
| `CardView` | `getId()`、`getEffectiveId()`、`objectName()`、`getClassName()`、`getSuit()`、`getNumber()`、`getSkillName()`、`isKindOf(name)`、`isRed()`、`isBlack()` |
| `SkillView` | metadata getters、`getState()`、`getStateValue(key, default)`、`getCorrectState()`、`getCorrectStateValue(key, default)` |
| `RoomView`（`self.room`） | `getMode()`、`getCurrent()`、`getPlayers()`、`getAlivePlayers()`、`getAllPlayers(include_dead)`、`getOtherPlayers(except, include_dead)`、`findPlayerByObjectName(name, include_dead)` |

#### 15.2.2 共用轉接層：request 內物件映射

後續共用入口的全域／原生依賴、快照缺口與覆蓋範圍見
[隔離 AI 分層](isolated-ai-layer.md)與[共用策略入口](isolated-ai-common-layer.md)。

`isolated-facades.lua` 在每次 `SmartAIView.new(request)` 建立獨立 `RoomView` 與玩家映射。
同一 request 的 `self.player`、房間查詢、friends／enemies 共用同一個 `PlayerView`，可用
`==` 比較；不同 request 即使玩家名稱相同也不共用代理或快取。轉接層只使用快照純值，
不引入 `global_room`／`current_self`，不把舊 gameplay 的 `sgs` 或 userdata 搬入隔離 VM。

| 介面／邊界 | 語意 |
|---|---|
| 玩家／卡牌／技能／牌 ID 清單 | 回傳新的 `AIList`（帶 metatable 的連續 Lua array），可排序／移除而不改快照順序；支援 `ipairs`、`#` 與下列值集合介面，並非 SWIG QList |
| `getAllPlayers`／`getOtherPlayers` | 與 RoomRoster 一樣從當前玩家開始旋轉，預設排除死亡；無當前玩家時保留原生直接返回全名單的行為 |
| `getCurrent()` | 以 current_player 解析同一份玩家映射；沒有當前玩家回 nil |
| `PlayerView:getHandcards()`／`handCards()` | 僅 viewer 可取得 CardView 陣列／牌 ID 陣列；其他玩家或缺少手牌投影回 nil，已知空手牌回空陣列 |
| `PlayerView:getCards(flags)` | 支援 h／e／j 組合，按手牌、裝備、判定區順序；要求未知手牌時整體回 nil，不返回部分牌區假裝完整 |
| 舊快照缺少名單順序 | 相應清單查詢回 nil，不自行按座號或 self 優先重排 |
| 未支援原生能力 | `getRoom()`、`getTag()`、`getPile()`、距離／合法性推演與 mutation API 仍不提供；不得把缺失能力當作安全的預設決策 |

代理型別與集合契約：

| 介面 | 契約 |
|---|---|
| `AIValue.kind(value)` | 建構器建立的代理分為 `player/card/skill/room/ai/request`（`request` 是 §15.2.3 的 legacy request view）；其他值回 nil。不改寫 Lua `type()`，也不以同名方法猜型別 |
| `AIValue.isPlayer/isCard/isSkill` | 明確區分代理種類；原生 userdata 不屬於隔離代理 |
| `AIValue.isList(value)` | 接受 `AIList` 或連續普通 array（含空 array）；拒絕代理、字典、稀疏表及未知 metatable |
| `AIValue.requireKnown(value, key, reason?)` | 必要值守衛：原樣回傳已知值（含 false、0、空字串與空集合）；原樣拋出 `AIUnsupported`，nil 則以 key 記錄 unsupported。reason 可覆寫未知值診斷訊息；isolated 套件以 `local known = AIValue.requireKnown` 共用，禁止另寫副本 |
| `AIValue.requireKnownFor(key, reason_prefix)` | 綁定固定 coverage key 與診斷前綴，回傳 `(value, field)` 守衛；僅 nil 時組合 `reason_prefix .. field`，其餘值與 unsupported 沿用 `requireKnown`。專屬診斷用此函式設定別名，不另寫守衛 |
| `AIValue.bindQuery(contract)` | 綁定一次的標量查詢：集中方法解析、讀值、unsupported 傳播與精確 provider 的 nil 契約；核心呼叫差異透過契約欄位宣告，詳見[共用查詢契約](isolated-ai-common-layer.md#共用查詢契約與-call-包裝)。不可代替保留多回傳值的 `callOptional`／`callKnown` |
| `AIList.new(array)` | 建立淺層集合副本；nil 原樣回 nil；非集合輸入報錯。`AIList.new({})` 表示已知空集合 |
| `length/isEmpty/first/last/at` | `at(0)` 對應 `[1]`；越界／非法索引回 nil；空集合 first/last 回 nil |
| `contains/append/removeOne` | 操作呼叫端集合，元素用 Lua `==` 比較；append 禁止 nil，removeOne 回成功與否。玩家同 request 共用身份；CardView／SkillView 每次查詢為新代理，跨查詢比較應使用公開 ID／instance，而非假定 native pointer 身份 |
| sandbox `sgs.qlist/list/QList2Table` | qlist 回零基索引，list 回一基索引；QList2Table 回普通 array 淺副本並保留 nil。迭代 nil／非集合會報錯，不吞成空集合；只補缺少的 helpers，不覆寫 gameplay VM 既有 SWIG 實作 |
| `PlayerView:hasSkills(names)` | `|` 表示任一組、`+` 表示組內全部；沿用 hasSkill 的可見／有效／instance 語意。技能投影缺失回 nil；不新增 include_lose 等原生能力 |
| `SmartAIView:hasSkills(names, playerOrList)` | 省略第二參數時查自身；單一 PlayerView 回 boolean（資料未知回 nil）；玩家集合回第一個匹配的 PlayerView 或 nil。拒絕非玩家／混合集合 |
| 副本／未知 | 名單修改不改 snapshot 順序；卡牌／技能集合元素也複製 DTO，避免透過 `_view` 改原輸入。缺少 equips／judging_area／skills 投影回 nil；這不是所有代理的深度防寫保證 |

目前僅 `SmartAIView:hasSkills` 是共用 helper；舊 SmartAI 的 getDisplayCards／getKnownCards／isCard／aiUseCard 等
userdata guard 與 native 查詢尚不能接受 PlayerView（回呼 ABI 與結果轉換見 §15.2.3）。未暴露 `sgs.SPlayerList/CardList` 原生建構器。

`PlayerView:getSkills()` 一個可見 instance 對應一個 `SkillView`，保留同名多實例與
`instance_id`；`hasSkill("name#instance")` 可精確查詢，invalid instance 不算持有。
`SkillView.state` 是 owner-only：只出現在 `world.self.skills`；其他玩家即使技能可見也不會
取得 private state。`correctState` 則跟隨 skill instance 的既有可見性進入 snapshot。
兩者都會先轉成 JSON-safe 純值，僅接受 null、boolean、有限數字、字串、array 與
string-key object；最大深度 8、最多 1024 個值、單字串最大 64 KiB，不能安全轉換的
`QObject *`／userdata／其他 `QVariant` 型別會被移除。getter 每次回傳 table 副本，Lua
修改副本不會回寫 snapshot；所有 setter 與 `getRoom()` 均為 `nil`。

#### 15.2.3 共用轉接層：回呼 ABI、分派與結果轉換

`ask-for-use-card.lua` 每個 key 只屬於一種 ABI。同一 key 同時註冊到新舊兩張表沒有可驗證
的分派規則，因此在註冊當下報錯，不在分派時擇一；同一張表內覆寫仍允許，維持套件後載入
可覆蓋的既有行為。

| Registry | Callback 形狀 |
|---|---|
| `ai_skill_use[pattern]`、`ai_register_use_card_handler` | `function(self, prompt, request)`；第三參數是本次的純值 request table |
| `ai_register_use_card_skill_handler(skill_name, handler)` | 同上形狀，依 `request.skill_action.activation_skill` 命中 |
| `ai_skill_use_legacy[pattern]`、`ai_register_use_card_legacy_handler` | `function(self, prompt, method, pattern, request)`，與 `SmartAI:askForUseCard` 的呼叫完全相同 |
| `ai_register_use_card_legacy_skill_handler(skill_name, handler)` | legacy 形狀，依 activation_skill 命中 |

分派順序固定為 skill exact → pattern exact → prompt 前綴（`prompt` 第一個 `:` 之前）。
pattern 以 request 的原始字串查表，`!` 保留在 key 內（`ai_skill_use["@@f_yifa!"]` 沿用舊寫
法）；legacy callback 收到的第四參數則是去掉 `!` 的 pattern，與舊實作一致。legacy 在
pattern 與 prompt 之間還有一段 `sgs.cardEffect` 自動拒絕，它需要事件上下文，快照沒有來源，
維持未覆蓋而不以近似條件重現；legacy 尾端的自動找牌需要 B2 候選模型，同樣不在此層重建
（舊實作在帶 request 時本來也直接返回）。

| Handler 回傳 | status | 轉換結果 |
|---|---|---|
| `nil` | `unhandled` | 續查下一層；全部未命中則整個 request 回 unhandled，audit 記 `NotCovered` |
| `"."`、`""` | `declined` | `{kind="pass"}`；pattern 以 `!` 結尾時不接受並續查，與舊規則相同 |
| 其他字串 | `use_card` | `{kind="use_card", card=<原字串>}`；`->targets` 仍由 C++ `CardUseStruct::parse` 處理 |
| `{kind="pass"}` | `pass` | 明示放棄，compulsory 也接受 |
| `{kind="use_card", card/cards/targets/user_string}` | `use_card` | 複製為值型結果 |
| `{accepted=true, cards=…, targets=…}` | `use_card` | 舊結構化答案轉為 `kind="use_card"` |
| `{cards=…, targets=…, user_string=…}` | `use_card` | §4.12 記載的 V2 回傳形狀，無 `accepted` 也視為動作 |
| `{accepted=false}` | `pass` | 明示放棄 |
| 其他型別、`kind`／`accepted`／動作欄位皆無、欄位型別錯誤、稀疏 `cards`／`targets` | 例外 | `AIResultValue.normalize` 直接 error，runtime 記 `AI_RUNTIME_ERROR`；一般模式回退舊 AI，國戰 strict 路由拒絕，不得當成合法 pass |

`ai_decide` 在回傳前對所有 decision kind 套用同一個 `AIResultValue.normalize`，use-card 分派層
在每一層另外用它區分 unhandled／declined；轉換冪等，兩層都呼叫不改變結果。

明示的 table 結果在此一律接受，不再像 legacy 只在有 request 時才承認 table；`!` 只用來
拒絕 `"."` 這種未表態的放棄，不否決 handler 明講的 pass。`AIResultValue.normalize` 回傳副本，
handler 之後改自己的 table 不影響已提交結果。稀疏集合在 Lua 端就報錯而不交給 C++：
`lua_rawlen` 會把 `{[2]=id}` 讀成空集合，靜默少牌比明確錯誤更難查。

legacy callback 的第五參數是 `AILegacyRequest`，只在 request 帶 `skill_action` 時建立，
與原生 `AiLegacyRequestView` 只在 V2 技能動作存在的條件一致，其餘情況傳 `nil`。

| 介面 | 語意 |
|---|---|
| `isValid()` | viewer 與 activation／source 的 owner、skill、instance（> 0）齊備，對應原生 `SkillInstanceRef::isValid()` |
| `getDecisionId()`／`getStateRevision()` | 與原生一致回字串 |
| `getPattern()`／`getPrompt()`／`getHandlingMethod()` | request 原值；`getPattern()` 保留 `!` |
| `getActivationOwner/SkillName/InstanceId`、`getSourceOwner/SkillName/InstanceID` | 單次 request 的 skill action identity |
| `isActivationQuotaAvailable()`／`isSourceQuotaAvailable()` | 本次 request 的 quota 判定 |
| `getInitiator()` | 回同一 request 的 `PlayerView` 身份投影，不是 `ServerPlayer *`；查不到回 nil |
| `getReason()`／`getDecisionKind()` | 不提供。`CardUseStruct::CardUseReason` 沒有 `QMetaEnum` 可反射，沙箱沒有對應常數；給了 getter 只會讓與 nil 的比較靜默走錯分支，缺方法的呼叫錯誤才是誠實訊號 |

沙箱 `sgs` 另反射 `Card::HandlingMethod`（`sgs.Card_MethodUse` 等），讓 legacy callback 的第三
參數可以比對；其餘 enum 與 `string:split/contains/startsWith` 等工具仍未提供。

#### 15.2.4 共用入口的型別邊界（legacy 側）

`smart-ai.lua` 的共用入口原本以 `type(x)=="userdata"` 當唯一判斷：不是 userdata 就回空集合、
回 false 或直接把值丟給 `sgs.Sanguosha:getCard()`。值代理是 table，會同時踩到這兩種錯誤——
被當成「沒有」，或被當成卡牌 ID 回查 Engine。本批把判斷換成明確辨識，並定義缺失語意。
邊界函式放在 `lua/ai/value-boundary.lua`，由 `smart-ai.lua` 以既有的 `dofile` 方式載入，
本身只用純 Lua，不碰 Engine、Room 或 gameplay 全域，契約測試才能載同一份定義。

| 入口 | 型別邊界 |
|---|---|
| `aiValueKind(value)` | 只有在 `AIValue` 存在（隔離 VM 載入 facade）時回代理種類；gameplay VM 一律 nil，原生分支不受影響 |
| `aiRejectValueView(entry, value)` | 收到代理就以入口名稱報錯，非代理回 false。未支援要當場說明，不回空集合或預設決策 |
| `aiCardId(card)` | userdata、CardView 與純 ID 統一換成 effective id；不是牌回 nil，不把不明型別交給 Engine |
| `aiSkillKey(skill, instance_id)` | 技能身份是「名稱 + 實例」；原生 Skill 沒有 instance getter，由呼叫端提供，SkillView 自帶 |

| 已更新的共用入口 | 對代理的處理 |
|---|---|
| `isCard` | CardView 直接用投影的 `isKindOf` 作答並回傳同一個代理；其餘代理報錯。非 userdata 先經 `aiCardId`，取不到牌就回 nil，不再把 table 交給 `Engine:getCard` |
| `getKnownCards` | 可見性 flag、hand pile 與 `pileOpen` 未投影，代理報錯；不再用空清單表示「沒有已知牌」 |
| `getDisplayCards`／`hasDisplaySkills` | `display_cards` property 未投影，代理報錯 |
| `aiUseCard` | 值型 use builder 待候選契約，代理報錯；不再當成「沒有出牌」 |
| `CardFilter` | 會暫改 Room card mapping（C 類），牌與擁有者代理都報錯；ID 改走 `aiCardId` |
| `sgs.getPlayerSkillList` | 技能清單與主公技判定是原生查詢，代理報錯；快取對拍改用 `aiSkillKey` 比較，同名多實例不再被判為相同 |
| `aiCardKey` | ActiveSkillCard 的技能部分改用 `aiSkillKey`，與其他入口同一種拼法 |

原生輸入的行為不變：新分支只在 `AIValue` 存在時成立，而 gameplay VM 不載入
`isolated-facades.lua`。`isCard` 是唯一例外——取不到牌時由「在 nil 上呼叫方法」改成回 nil。

仍以舊 guard 判斷的 `evaluateWeapon`（`type(card)~="userdata"` 回 -1）與 `needToThrowArmor`
（回 false）屬傷害／防禦族，依盤點要整族一起做值型投影，不在本批。

`lua/ai/smart-ai.lua` 與 `lua/ai/value-boundary.lua` 都不在主倉庫版本控制內。

#### 15.2.5 值型詢問：請求種類、候選與答案

`DecisionKind` 增加 `SkillInvoke`、`Choice`、`Suit`、`Kingdom`、`General`。這些詢問不產生
出牌，request 也不帶 pattern／method，而是帶一份純值 `options`：

| `request.options` | 內容 |
|---|---|
| `reason` | 技能名或詢問原因，同時是 registry 的鍵與路由的 skill 欄位 |
| `choices` | 字串候選陣列（invoke 是 `yes`／`no`，suit 是四個花色名） |
| `default_choice` | 權威端的預設值；沒有預設就不出現這個欄位，不用空字串代表「沒有」 |
| `optional` | 是否可拒答 |
| `min_count`／`max_count` | 數量上下限，本批都是 1 |

答案是 `AIResult::Answer` 加一個字串 `answer`；`Pass` 表示拒答。C++ 轉回各呼叫點原本的
型別：invoke 只認 `yes`，suit 只認四個花色名（認不得就當拒答，不猜），choice／kingdom／
general 直接回字串，候選合法性仍由原呼叫點既有的驗證與隨機退路處理。

handler 以 `(self, options, request)` 註冊，每個 kind 一張表，鍵是 `reason`：

```lua
ai_skill_invoke["skill_name"] = function(self, options, request) return true end
ai_skill_choice["skill_name"] = function(self, options) return options.choices[1] end
```

`ai_skill_suit`、`ai_skill_kingdom`、`ai_general_choice` 同形。沒有註冊就回 unhandled；一般
模式交回舊 AI，國戰則記為 `NotCovered` 並拒絕，不在這層編預設答案。舊
`sgs.ai_skill_invoke`／`ai_skill_choice` 的第二參數是
QVariant `data`，在事件上下文投影（見盤點 B3）之前無法跨界，因此這批沒有 legacy 形狀的
adapter，兩張表也不互為 alias。

| Handler 回傳 | 轉換 |
|---|---|
| `nil` | unhandled，audit 記 `NotCovered` |
| `true`／`false` | 只有 `skill_invoke` 可用；true 是 `yes`，false 是拒答 |
| 字串 | 該字串就是答案；空字串是拒答 |
| `{kind="answer", answer="..."}` | 明示答案，空字串視為錯誤 |
| `{kind="pass"}` | 明示拒答 |
| 其他（含 `kind="use_card"`） | 例外；出牌動作不是值型答案 |

路由沿用同一張表：未設定的 kind／callback 由 `routeFor` 回 `Isolated`；一般模式的
isolated 拒答仍可回退 legacy。國戰二十個公開 callback 強制為 `Isolated`，拒答或 strict
路由拒絕時不回 SmartAI。`AiIsolatedCallbacks` 等三份設定的 callback 名稱由一份白名單
決定，含 `askForSkillInvoke`、`askForChoice`、`askForSuit`、`askForKingdom`、
`askForGeneral`。隔離結果過期（decision id 或 revision 不符）直接不採用；legacy 答案
與 `LegacyAdapted` 出牌一樣，按 callback 執行後的 revision 蓋章，這是既有相容路徑。

隔離 handler 出錯或拒答時，一般模式回退舊 AI 的答案，呼叫點原本的預設值與驗證都不動；
國戰 strict 路由則拒絕並保留未完成缺口——錯誤不會變成一個非法選項。

選牌與選人族用同一個 request／result 模型：`Discard`、`AmazingGrace`、`CardChosen`、
`Yiji`、`PlayerChosen`、`PlayersChosen`。`options` 多兩個純值候選欄位：

| 欄位 | 內容 |
|---|---|
| `card_ids` | 該次詢問提供的牌 ID；discard 是呼叫點已濾掉禁棄與限制後的合法集合 |
| `players` | 候選玩家的 object name；選人族與 yiji 的收牌對象都在這裡 |

`discard` 的 pattern 沿用 `request.pattern`（與出牌詢問同一個欄位），數量上下限在
`min_count`／`max_count`，`optional` 表示可以不選。`card_chosen` 提供 `players`（被選牌的人）、
`choices`（牌區字母）及可見且合法的 `card_ids`／牌面；有隱藏手牌時，該 ID 集合標為不完整。
`context.random_card_choices` 另提供各合法牌區組合的不透明憑證、完整候選數量及已公開的牌位置。
共用策略隨機選取他人手牌時直接回 `{kind="answer", random_card_choice={token=…, index=…}}`，
不先讀取 owner-only 手牌介面，也不把未知手牌當成空集合。一般策略僅使用 `complete=true`、
`original_full_domain=false` 的合法集合；原生端解析索引後重驗持有者、禁選清單及處理方法。

| Handler 回傳 | 轉換 |
|---|---|
| 數字 | 只有選牌族可用，等同 `cards = {id}` |
| 數字陣列 | 選牌族的多選 |
| 字串 | 只有選人族可用，等同 `targets = {name}`；空字串是拒答 |
| 字串陣列 | 選人族的多選 |
| `{kind="answer", cards=…, targets=…}` | 明示形式；`yiji` 必須用這種，因為它同時要牌與人 |
| `{kind="pass"}`／`nil` | 拒答／未覆蓋 |
| 型別混用、稀疏陣列、空的 answer 表 | 例外 |

C++ 端再做一次授權檢查：答案裡的牌必須在 `card_ids` 內、玩家必須在 `players` 內，
重複或未提供的目標直接拒絕整個答案，不截斷也不補齊；被拒絕時一般模式回退舊 AI，
國戰 strict 路由則拒絕；呼叫點原本的驗證與預設值不動。`players_chosen` 另外檢查數量在
`min_count`／`max_count` 之間。

隔離側 registry 與其他值型詢問同形：`ai_skill_discard`、`ai_skill_askforag`、
`ai_skill_cardchosen`、`ai_skill_askforyiji`、`ai_skill_playerchosen`、
`ai_skill_playerschosen`，鍵一樣是 reason。

回應牌族（`askForCard`、`askForNullification`、`askForCardShow`、`askForPindian`、
`askForSinglePeach`）共用 `RespondCard` 一種 kind，結果可為 offered 實體牌，或本題已授權的 V2 轉化規格。
`options.question` 記錄實際是哪個詢問，`options.reason` 是該詢問的 reason／pattern，
`request.pattern` 與 `request.handling_method` 沿用出牌詢問的欄位，`options.card_ids`
是權威端依 pattern／method 篩選的實體候選 ID，`options.players` 放該詢問的關係人（無懈的來源與目標、拼點對手、瀕死者）。

這族的舊答案是 `const Card *`，可能是轉化出來的虛擬牌。虛擬牌轉成字串再 parse 回來會換一
個物件，影響回應的驗證與生命週期，因此 **legacy 路由的指標原樣回傳**，不繞經值模型。
隔離路由接受 `{cards = {id}}`，且該 ID 必須屬於本題授權的實體候選；也接受
`{kind="answer", card_spec=...}`，由 native 核對本題 conversion ticket、activation/source
instance、成本、pattern／method 與 revision 後重建。show／pindian 仍限定 offered 實體牌，
不能用 card_spec；V1 view-as 只有具備 native typed projection 時才由 isolated 回答，未投影
成本並未因此全部完成。非法結果在一般模式仍可能回退舊 AI；國戰 strict 路由直接拒絕，不回
SmartAI，且 fallback 不算 isolated 驗收通過。

隔離側 registry 依 `options.question` 再分表：`ai_skill_cardask`、`ai_nullification`、
`ai_cardshow`、`ai_skill_pindian`、`ai_skill_singlepeach`，每張表的鍵一樣是 reason。

`Guanxing` 的答案是兩堆有序的牌：`cards` 是上面那堆、`bottom_cards` 是下面那堆，兩堆合起來
必須剛好是題目給的整組牌（順序可換、不可增刪），所以一定要用明示的 answer 表。
`TriggerOrder` 的候選是 `skill[#instance][:owner]` 字串，答案照字串回傳，由呼叫點沿用原本的
正規化與隨機退路；它的 `skills` 映射與 `data` 仍留在 legacy 呼叫裡，沒有跨界。

至此二十個 AI 公開入口都走同一條通路：`activate`／`askForUseCard` 用出牌結果，其餘用值型
答案；國戰對這二十個入口一律強制 `Isolated`。部分 V2 轉化與型別化事件上下文已有純值
投影；有 native typed projection 的 V1 view-as 可由 isolated 作答，未投影的成本／合法性與
任意 `QVariant data` 操作仍是國戰 `NotCovered` 缺口，不回 SmartAI。非國戰仍保留既有
相容路徑。事件另核對 `event-intention.lua` 的實際 consumer 與 ABI。

#### 15.2.6 牌區投影：可見牌、牌堆與位置索引

快照多出四個牌區欄位，全部只放這名 viewer 能看到的內容：

| 欄位 | 內容與可見性 |
|---|---|
| `world.discard_pile` | 棄牌堆的 `CardView` 陣列；公開區，任何人都看得到 |
| `player.known_cards` | 該玩家手上、這名 viewer 可見的牌（整手公開、單張 `visible` flag、或 `visible_<viewer>_<owner>` flag）。viewer 自己的手牌仍在 `world.hand_cards` |
| `player.hand_visible` | 整手是否公開。配合 `handcard_count` 與 `known_cards` 可分辨「已知為空」與「還有未知牌」 |
| `player.piles` | 每個具名牌堆的 `{name, count, open, hand_pile}`；`card_ids` 只在 `open` 時出現 |
| `player.display_cards` | 明置牌 ID；明置是桌面公開資訊 |

| 查詢 | 語意 |
|---|---|
| `PlayerView:getKnownCards()` | viewer 自己回完整手牌，其他人回可見的那些；缺投影回 nil，可見但沒有牌回空集合 |
| `PlayerView:isHandVisible()` | 整手是否公開；沒有這個欄位（例如舊快照）回 nil |
| `PlayerView:getPileNames()`／`getPileCount(name)` | 牌堆存在與大小是公開的；沒有牌堆投影回 nil |
| `PlayerView:getPile(name)` | 只有開放的牌堆回 ID 集合；關閉的牌堆回 nil——那是看不到，不是沒有牌 |
| `PlayerView:getHandPile()` | `wooden_ox` 與 `&` 開頭的牌堆合起來；其中任一堆關閉就整體回 nil |
| `PlayerView:getPileName(id)`／`getDisplayCards()` | 只在可見範圍內回答 |
| `RoomView:getDiscardPile()`／`getDiscardCards()` | 棄牌堆 ID 或 `CardView` |
| `RoomView:getCardOwner(id)`／`getCardPlace(id)`／`isCardKnown(id)` | 位置索引在建立 `RoomView` 時由快照組成（本人手牌、可見牌、裝備、判定區、開放牌堆、棄牌堆）。未進索引的 ID 一律回 nil，不會改用 Engine 補讀 |

`Player::Place` 也由 `QMetaEnum` 反射進沙箱 `sgs`，所以 `getCardPlace` 回的是與 gameplay
同一組常數（`sgs.Player_PlaceHand` 等），不是自訂字串。

索引只在 request 建立時組一次，和其他代理一樣不跨 request 重用；牌移動後舊 request 的
索引就過期，提交時仍由 revision 檢查擋下。

#### 15.2.7 共用衍生資料：玩家、卡牌、技能與純值工具

大型標準身份局的事件快照按觀察者先過濾可見資料。其他座位的 `equip_areas`、`equip_slots`、
`effective_equips`、`change_skill_states`、`public_marks`、`display_cards` 在 Lua 首次讀取時
從該次快照轉換。`skills` 在模式評估、意圖更新與隔離事件也按需轉換。其他座位的
`PlayerView` 首次查詢技能索引時才按名稱和實例編號建立索引，限當次觀察者使用。
事件意圖檢查直接使用同一個 `RoomView` 的成員表，包含已死亡的座位。
使用一般欄位讀取或 `pairs` 枚舉，`next` 和 `rawget` 只能看到已填入的欄位。

20P、50P、100P 和 1000P 共用同一版公開名冊的 UTF-8 名稱與排序索引。查詢仍從觀察者本人開始，
遇到同名座位則按各自的查詢順序穩定排序。每位觀察者各自執行模式評估，關係、評分和記憶分開保存。
原生端讀取模式附加資料時，沿用每次合計 4096 個值的上限。大型事件的純數字角色分數表
可先按同一順序計數，確認超限時省去建立整批無法匯出的 JSON。其他結構仍逐欄解析。

模式同步在同一份可見快照建立名字索引，一次計算回合及出牌階段的清理次數。
旗標與回合標記沿用相同的回合次數，但分別核對及提交。逐一預覽目標時，
同一評估內可重用只讀的完整局勢值和公開防禦值，每次仍回報原有估算依據。
不完整的局勢資料與預覽用的標記扣減各自複製。大型事件的其他座位先提供
objectName，其餘純量方法按需建立。每個代理仍讀取自己的快照列，延後載入的
手牌上限、攻擊範圍不因查詢順序變成新的純量方法。

20P、50P、100P 和 1000P 的本機 AI 選花色、勢力、多名角色或從明置候選牌選牌時，卡牌原型規則沿用單選角色的
按需讀取流程。模式策略與隔離決策都依該次盤面版本、觀察者與查詢的角色求值，
列舉時可取得完整規則。這四種模式的本機觸發順序選單沿用事件快照的欄位查詢，
首次決策及重試都綁定該次觀察者與盤面版本。外接代理的資料格式維持原樣。

20P、50P、100P 和 1000P 原生事件的模式評估先提供身份、存活和可見標記，其餘座位欄位
仍由該次快照按需展開。只有內建身份模式、忠反兩方都在場、局勢值完整時，
同一席的一次唯讀預覽才可重用隱藏中立者的分數與估算依據。排除自己、主公、
控制者、死亡及有個別報復標記的目標。實際查詢、標記扣減及擴充回呼逐次執行。

上述四種模式的隔離 AI 統計可見牌時，查詢殺、閃、桃和無懈可擊可略過無關的花色及顏色字串。
轉化牌仍逐張判斷。20P 沿用自己的擬人化設定，身份推斷及技能目標條件不由效能開關控制。

SmartAI 的已知手牌依原手牌順序，逐次以觀察者的整手權限、公開旗標及指定觀察者
旗標篩選。公開的 `getKnownCards` 每次回傳獨立清單，`he` 先列可見手牌，再列實體裝備。
`isGoodTarget` 仍會按候選順序查詢救援牌，保留完殺和每次技能及亂數判定。
`getAllPeachNum` 在一次走訪內可一併讀取連續幾席的手牌數，限觀察者看不到任何手牌且
該席沒有裝備的情況。遇到可見牌即停止，先按順序處理牌面、過濾和轉化回呼，才讀後續座位。
可見清單為空時，手牌超過兩張且觀察者沒有 `Global_Dying` 仍估一張。受救者的桃與酒
分別計算。有可見牌時，先判斷桃，查酒前重讀可見牌和旗標。
特殊手牌堆仍按開放對象查詢。預測跳過階段的全桌正標記查詢沿用
同一份行動順序及存活名冊，名冊或標記正負狀態改變即失效。

同一席的標準評估可在該次查詢內重用角色關係和判斷依據。角色排序保留自己的
座次副本。重新整理好友及敵人時按原順序消耗標記，逐個預覽分數時各自保留
扣減量。公開身分計數、第三方模式回呼及未知身分的處理方式維持原有契約。

延時錦囊的無懈估算保留兩套查詢順序。基礎策略按存活名冊先查友方，未命中才查敵方。
`inovation-ai.lua` 按行動順序分開查友方、敵方，即使同一人符合兩項也各自計算。
只有內建關係、沒有控制連結且不經模式接管時，才可在連續的純讀取中共用名稱索引。
遇到可見牌或覆寫的估算，下一個關係判斷就要重查。

原生 `containsTrick` 逐字比對物件名稱，空判定區可略過字串轉換。標準牌名為
`indulgence`，基礎策略查 `indulgence`，`inovation-ai.lua` 則查 `Indulgence`。
isolated 的 `PlayerView` 同時比對物件名稱及牌種。統一這些查詢會改變既有判斷。

移牌時每席仍收到事件、清理快取並依序執行登記的回呼。無來源角色的抽牌
若沒有從手牌區移出的牌且技能不是 fenji，只有同名收牌席需要逐張處理手牌。
50P、100P 和 1000P 開啟 `QSAN_OPENING_MOVE_PROFILE=1` 後，`OPENING_AI_MOVES`
分列收牌席和其他席的原生回呼總耗時，`OPENING_KEEP` 顯示手牌估值各階段的累計秒數。
`OPENING_AI_QUERIES` 的 `friend_checks` 計算留牌時實際走訪的友方人次。
其餘欄位累計同一 SmartAI 虛擬機至取樣點的 `he` 估值，包含旁觀席呼叫。
`he_reads` 是估值次數，`he_empty` 是無可見牌的次數，`he_cards` 是逐次可見牌張數總和，
`null_reads` 是其中查詢無懈可擊的次數。`OPENING_AI_LOOKUPS` 另計救援走訪 `rescue_walks`、
無懈走訪 `null_walks`、無懈走訪人次 `null_seats` 和其中使用關係索引的人次 `null_indexed`。
`grouped` 是透過上一段讀取取得手牌數的後續席次，`paired` 是桃與酒共用一次空清單判定的次數。
`OPENING_AI_SEATS` 依序記錄各種座次查詢的次數及其中使用索引的次數。
`friend_seats` 和 `friend_indexed` 對應友方，`enemy_seats` 和 `enemy_indexed` 對應敵方，
`plain_seats` 和 `plain_indexed` 對應不問陣營的座次計數。每次呼叫只計一次。
`OPENING_AI_MARKS` 的 `weak_calls` 計算逐人弱勢判斷，`weak_lists` 計算走到標記讀取的次數，
`weak_filtered` 計算使用原生名稱篩選的次數，`weak_names` 累計 Lua 實際走訪的名稱數。
這些統計不寫入牌號、玩家身分和分數。

SmartAI 在一次內建的好友或敵人列舉中，按當下陣列建立名稱索引。名單列舉結束即丟棄，
後續查詢會看到排序、替換與增減。控制者連結、自訂模式及覆寫判定方法的擴充保留原查詢路徑。
選擇摸牌對象時依原生玩家身分查重，仍由原本的遍歷和排序決定次序。

`getFriendNumBySeat` 比較兩席各自對觀察者的友方判定，兩席都為假時仍相等。
`getEnemyNumBySeat` 保留兩個參數的方向與中立選項。兩者在至少 16 席且符合上述條件時，
每次查詢各建一次所需的名稱索引。區間以存活人數取餘數，含起點、不含終點，保留同餘座號的重數。
`getNumBySeat` 只計人數，使用前綴和（prefix sum）。原生端在存活名冊或座號改變時重建，
isolated 只在同一次請求、座號完整且使用內建讀取方法時共用。

`isWeak` 在原本的技能判斷之後才找名稱中含有 `ai_hp` 的標記，區分大小寫，
依原順序逐項讀取數值。原生端每位玩家只保留最近一個查詢的名稱清單，標記版本或玩家生命週期
變動後即重建。isolated 限於同一份公開標記快照，回傳獨立清單，數值仍逐次套用策略修正，
缺少投影時沿用原本的未知值處理。兩者都不保存弱勢判斷的結果。

isolated 在固定的引擎牌目錄上建立裝備名稱及防具清單，並重用已查過的牌種總張數。
棄牌、已知牌及擬人化亂數仍逐次計算。座次、存活名單、主公和技能持有者索引限同一名
觀察者的單次請求。行動順序按當前玩家重新起算，未指定當前玩家時沿用完整座次。首位持有者查詢
遇到第一個符合者就停止。完整名單回傳獨立副本。涉及未公開技能的估計仍逐次執行。
`getKnownCardById` 依原可見順序逐步索引 `effective_id` 和 `id`，兩者都以首次命中為準。
不展開他人未開放的牌堆。每次取用都從原資料列重新建立牌面，最後才查本題選項。

共用入口常問的衍生值改由快照提供，缺投影就沒有那個 getter，不會回一個看起來合理的預設值。

標準身份模式缺少公開 `role_counts` 時，模式結果標記 `public_role_counts_unknown`，
isolated facade 以 `ai_unsupported` 拒絕依賴該策略的決策。需要身份配額的意圖交易在消耗
mark 或亂數前整筆拒絕，原生日誌分類為 `AI_EVENT_UNSUPPORTED_PUBLIC_ROLE_COUNTS`；
不使用舊的關係／局勢快取，也不讀取隱藏身份補齊總數。原生公開事件觀察與既有 observer
mind 保留，不依賴配額的獨立 flag／mark 交易仍可提交。
代理物件建立階段同樣保留 `AIUnsupported` 類型；決策入口回報未支援，事件入口依
該訊號分類。原生端只讀取訊號的 metatable 與原始欄位，指令／記憶體超限及一般 Lua
例外仍沿用各自的錯誤分類。

| 來源 | 欄位 | 對應查詢 |
|---|---|---|
| `AIPlayerView` | `max_cards`、`hujia`、`attack_range`、`gender`、`lord` | `getMaxCards()`、`getHujia()`、`getAttackRange()`、`getGender()`、`isLord()` |
| `AIPlayerView` | `equip_slots`（槽號→牌 ID，空槽不出現） | `getEquip(slot)`、`hasEquip([slot])`；缺投影回 nil，有投影但空槽回 nil／false |
| `AICardView` | `type_id`、`handling_method`、`virtual_card`、`target_fixed`、`damage_card`、`subcards` | 同名 getter 與 `getSubcards()`／`subcardsLength()` |
| `AISkillView` | `skill_classes`（原生類別鏈）、`frequency`、`lord_skill`、`attached_lord_skill`、`lord_skill_effective` | `getSkillClass()`、`inherits(name)`、`getFrequency()`、`isLordSkill()`、`isLordSkillEffective()` |
| `AIWorldView` | `turn_count`（公開輪數 `TurnLengthCount`）、`enable_hegemony`、`ai_humanized`、`ai_chat_enabled` | `RoomView:getTurnCount()`；其餘讀 `world` 同名欄位 |
| `AIWorldView` | `hegemony_facts`：native 依 viewer 產生的國戰 facts；`shown`／`known` 身份與技能分開，並帶 `public_friends`、來源／`slots`、viewer 可見的 `card_counts`（手牌與 Wooden Ox）、公開牌 `general_definitions`／`general_piles` catalog／pile、owner history／recovery 與 `duanchang` | `AIHegemony.facts(world)` 只消費這份純值 facts，不擴張可見性 |
| `AIWorldView` | `role_counts`：模式身份組成扣掉 viewer 看得到身份的死者；自訂身份、動態增員令實際名冊與模式配置不同，或有身份未公開的死者時不出現 | `getRoleCounts()` |
| `AIPlayerView` | `state`（`robot`／`online`／`trust`…）、`skills_complete`（國戰隱藏了部分技能時為 false）、`marks_complete`（viewer 本人為 true，未列出的 mark 即 0） | `getState()`、`areSkillsComplete()`、`getMark(name)` |
| `AICardView` | `legacy_string_key`／`legacy_sort_key`（只有實體牌）、`name_length`、`can_recast`、`will_throw`、`single_target`；`source_skill` 只在自己的牌或發動技能即其來源時出現 | `getLegacyStringKey()`、`nameLength()`、`canRecast()`、`willThrow()`、`isSingleTargetCard()`、`getSourceSkillName()` |
| `AICardView`（viewer 自己的手牌、裝備、開放牌堆） | `skill_names`（`skill_names_complete` 為 true）、`engine_class_name`、`locked`、`jilei`、`using` | `PlayerView:isLocked(card)`、`isJilei(card)`、`hasFlag("using")` |
| `AICardView`（viewer 自己的牌，只在決策請求投影，事件不帶） | `limits`／`limits_hand`（各 HandlingMethod 的 `isCardLimited`）、`prohibited`（每名存活者的 `isProhibited`）、`target_residue`（傷害牌與自用基本牌的 Residue 修正）、`available`（`isAvailable`）、`target_mod_residue`／`target_mod_distance`／`target_mod_extra`（不指定目標的 TargetMod 修正） | `PlayerView:isCardLimited(card, method, is_handcard)`、`isProhibited(other, card)`、`CardView:getTargetResidue(target)`、`CardView:isAvailable(player)`、`getTargetModResidue/Distance/Extra(player)` |
| `AICardView` | `flags`（`setCardFlag` 會廣播） | `CardView:hasFlag(name)` |
| `AIWorldView` | `draw_pile_count`、`current_dying`（無人瀕死為空字串） | `world.draw_pile_count`、`RoomView:getCurrentDyingPlayer()` |
| `AIWorldView`（只在決策請求投影） | `use_history`：進行中的用牌，Room tag `UseHistory`＋牌字串，以牌字串為鍵；值是 `{from, to, card, nullified_list}`，指標已失效的用牌不列 | `SmartAIView:getUseHistory(key)`（沒有該用牌時回 nil） |
| `AIPlayerView` | `flags`（`setPlayerFlag` 會廣播，所有玩家都有）、`in_yinni_state`、`has_judge_area`、`equip_areas`、`change_skill_states` | `hasFlag(name)`、`inYinniState()`、`hasJudgeArea()`、`hasEquipArea([i])`、`getChangeSkillState(skill)` |
| `AIPlayerView`（只有 viewer） | `used_history`（每個 history key 的 `usedTimes`）、`tags`／`properties`（自己的 tag 與動態 property，轉成純值；gameplay struct 變成帶玩家名稱與公開牌面的表）、`can_slash_without_crossbow`、`can_discard`（對每名玩家 `h/e/j/he/hj/ej/hej` 的 `canDiscard`） | `hasUsed(key)`、`usedTimes(key)`、`getTag(name)`、`getPropertyValue(name)`、`canSlashWithoutCrossbow()`、`canDiscard(who, zones)` |
| `AISkillView` | `description`、`limit_mark`、`trigger_events`；viewer 自己的 view-as 技能在決策請求另有 `view_as_v2`、`enabled_at_play`；ViewAsEquipSkill 有 `view_as_equip_names`（`viewAsEquip(持有者)`） | `getDescription()`、`getLimitMark()`、`hasTriggerEvent(event)`、`SmartAIView:getFillSkillContext(name)`、`getViewAsEquipNames()` |
| `AISkillView` | `state`：viewer 本人取得完整實例 state；他人只取得 setter 寫入為 `SkillStatePublic` 的欄位。`zhaxiang`、`luoyi`、`nosluoyi` 的 `receipt_amount` 為公開資訊；國戰暗置實例仍不投影 | `PlayerView:getSkillInstanceStateValue(skill, instance, key, default)` |
| `AIPlayerView` | `armor_effect_names`：有視為裝備來源時，實體或被視為的防具中 `hasArmorEffect` 成立的名稱（沒有此來源時改用 `active_armor_name`） | `hasArmorEffect([name])` |
| `CandidateView`／`ConversionView` | `extra_target_count`、`extra_target_by_player`（ExtraTarget 修正）、`target_filter_empty`（空前綴的 `targetFilter`，每名存活者） | `getExtraTargetCount([target])`、`canTargetWithEmptyPrefix(target)` |
| `AIPlayerView` | `attack_range_without_weapon`、`skipped_phases`、`prototype_rules`（只在決策請求投影，事件與 TriggerOrder 不帶）：Slash／Jink／Peach／Analeptic／Nullification 原型的 `use_limited`、`response_limited`、`available`、`target_mod_residue`／`target_mod_distance`／`target_mod_extra`、`residue_unlimited`（`Engine::hasResidueUnlimited`，國戰只計明置來源；連弩的大額 Residue 不算），viewer 自己的 Slash 另有 `target_filter_empty`、`extra_target` | `getAttackRange(false)`、`isSkipped(phase)`、`sgs.Slash_IsAvailable`、`isResidueUnlimited(class_name)`；Lua 端組出的轉化牌評估沿用其原型規則 |
| `AISkillView`（viewer 自己的 view-as 技能，只在決策請求投影，事件不帶） | `enabled_at_response`：對 `slash`、`jink`、`peach`、`analeptic`、`nullification`、`peach+analeptic` 的 `isEnabledAtResponse` | `getConversionPolicy(class)` 的 V1 列 |
| `AIChoiceOptions`（AmazingGrace） | `context.acquired_card_evaluations[id]`：每張可拿的牌以 viewer 為持有者的 `card`（owner 欄位，`limits_hand` 照手牌算）、同一組規則的 `card_rules`、出牌 `candidate`（目標組合同手牌 candidate，`candidate_id` 為 -1，不是票）；`context.printed_card_evaluations[name]`：每個展示牌名的印刷牌（無花色、無子卡）同樣三欄 | `SmartAIView:getAcquiredCardEvaluation(card)`、`evaluateAcquiredCard(card)`；這些牌的 `isAvailable`／`isCardLimited` 也讀 `card_rules`。`getEvaluationCard(name)` 帶上印刷列的規則與 candidate；`evaluateOwnerViewAsCard` 則由共用原生唯讀評估器取得當次實際規則與 candidate，保持原生 coverage 狀態 |

實體牌和轉化牌共用按存活座次排列的旗標快照。座次、房間版本、技能集合或旗標變動後重新取樣。規則執行期間若旗標曾改動，仍逐席核對內容。目標組合沿用原查詢次序、票數及預算。

`Slash::IsAvailable` 共用由近至遠的探測順序，距離相同按原名單排列。換座、陣亡或復活後重新核對順序。每張牌仍執行自己的 `targetFilter`。

`target_sequence` 以從 1 起算的 `candidate_id` 定位候選，核對 `card_id`。若名單經過篩選或重排，按兩個編號搜尋。查詢仍須核對決策、狀態版本、可用性、持有者與指定的目標序列。

移牌事件、個人狀態與決策資料共用牌號可見性規則。裝備區、延時錦囊區、棄牌堆及桌面公開牌號。移入手牌或私人牌堆時，事件紀錄只向接收者提供牌號。

`inherits` 只比對快照裡的類別鏈，所以 `LuaTriggerSkill` 也答得出 `TriggerSkill`；沒有類別
投影回 nil，不會退回「不是」。主公技是否生效由權威端算好（`hasLordSkill`），不是由 AI 自己
用身份字串推。

沙箱 `sgs` 反射的枚舉增加 `Card::CardType`、`Skill::Frequency`、`General::Gender`
（加上前面批次的 `Player::Phase`／`Place`、`Card::Suit`／`HandlingMethod`），仍是
`QMetaEnum` 反射，不手抄清單。沒有 `Q_ENUM` 的常數逐項匯出原生值：`DamageStruct_*`、
`CardUseStruct_CARD_USE_REASON_*`、`Room_Guanxing*`、`CardMoveReason_S_REASON_*`，以及
`world.events[].trigger_event` 會出現的 TriggerEvent（`GameStart`、`PreCardUsed`、`CardFinished`、
`CardsMoveOneTime` 等）。

`string.split`／`contains`／`startsWith`／`endsWith` 以純 Lua 補進沙箱，與 gameplay VM 同名
同語意，只做字串處理；若環境已有實作則不覆寫。

靜態卡牌目錄在 VM 初始化時以全域 `ai_card_catalog` 推入一次：依引擎順序每個牌名一列，含
`name`、`class_name`、`kind_of`、`type_id`、`subtype`、`package`、`banned`、`count`（引擎內同名張數）、
`target_fixed`、`damage_card`、`nd_trick`、`can_recast`、`single_target`、`equip_slot`、
`occupy_locations`、`weapon_range`。`AICardCatalog.get(name)`、`patternNames()`（SmartAI 的
`patterns()`）、`patternClassNames()` 與 `SmartAIView:getEvaluationCard(name)`（無合法性的印刷原型）
都讀這份目錄。

CardEffect 的決策上下文與 `card_effect` 事件另帶 `offset_num`、`no_respond`、`no_offset`；
`askForCard` 的上下文另帶 `effect_present`：該題 data 是否為 CardEffect（SmartAI 的 `data:toCardEffect()`）。
QStringList 的 data 投影為 `context.string_list`（`data:toStringList()`）。決策上下文裡的牌列與世界視圖的
牌一樣帶 `flags`。
`SmartAIView:getLastCardEffect()` 從事件紀錄取最近一次 CardEffect（SmartAI 的 `sgs.cardEffect`）。
`askForGeneral` 的上下文帶 `general_catalog`（候選武將的勢力、體力上限、技能描述）與
`lord_general_kingdom`。

由公開資料推得、不另投影的值：旗標與 `-Clear`／`-PlayClear` mark 的清除週期由
`AIWorldLifecycle.epochs(world, kind)` 依 `Global_TurnCount`、當前回合與存活狀態算出；國戰的公開
亮將、勢力、友方與牌面由 native `makeAIHegemonyFacts(room, viewer)` 產生
`world.hegemony_facts`，`AIHegemony.facts(world)` 只消費 viewer-scoped facts，不把 `shown`、
`known` 或 `public_friends` 互相推廣；SmartAI 存在自身物件上的跨決策欄位改存
`ai_memory`（目標欄位只存玩家名稱）。本題揭示的牌（AG、觀星等 `options.cards`）在
`getKnownCardById` 與 `RoomView:isCardKnown` 裡也算已知。

技能卡由 `bindSkillCard` 產生收據：V2 技能以本題 `skill_actions` 中的實例回答
`{skill_action, cards, user_string}`。權威端重建牌並重驗 canActivate、次數與目標，收據本身不宣稱
目標合法性。規劃期間的技能卡與轉化牌（`evaluateTurnSkillCard`、`evaluateOwnerViewAsCard`）
仍是評估牌，選中後才換成收據。`evaluateOwnerViewAsCard` 在一般模式與國戰共用原生唯讀
評估器，按當次持有者、技能及材料取得實際牌面與規則，包含 `subtype` 與
`target_residue`；牌目錄不能代替這些依材料而變的規則。

V1 技能只有在 native 提供 typed projection 時才由 isolated 回答，isolated 不送 legacy 牌字串。
V1 技能卡、出牌階段的 V1 轉化
（`bindTurnConversion`）與回應政策裡 V1 技能的 `ai_view_as`／`ai_cardsview` 產物
（`name:skill[suit:number]=ids`）只登記為評估收據（`legacy_v1`），可參與估值；`toCardSpec`
送出這種收據時回報 unsupported。國戰整題拒絕並保留 `NotCovered`，非國戰才可退回
SmartAI。出牌階段（`activate`）只要 viewer 有 `enabled_at_play` 的 V1 view-as 技能且有
`ai_fill_skill`，`fillSkillCards` 在規劃前就回報 unsupported；國戰不因此改走 SmartAI。
回應政策結果裡的牌 ID 仍指自己的牌。

`getSkillViewCard`、`cardsView`、`getGuhuoCard` 的 V1 列在 legacy 先問
`isEnabledAtResponse(player, patterns(class))`。`enabled_at_response` 只投影基本牌名；其他類別照樣
執行 callback，沒提出該類別的產物時結果與是否啟用無關而直接略過，提出了才回報未知。

#### 15.2.8 合法候選契約：可用牌、可選目標與距離

出牌類請求（`Activate`／`UseCard`／`RespondCard`）多帶一份 `request.card_candidates`，
手牌、裝備與看得到的 hand pile 牌每張一筆，由權威端在建立 request 時算好：

| 欄位 | 內容 |
|---|---|
| `card_id` | 該牌的 effective id |
| `available` | `Card::isAvailable(player)`，這次情境下能不能用 |
| `limited`／`jilei` | `isCardLimited(card, method)`／`isJilei`，分別是限制與己方禁棄 |
| `target_fixed` | 目標是否固定，固定時不需要也不接受選目標 |
| `max_targets` | `targetFilter` 回報的票數上限；沒有合法目標時是 0 |
| `legal_targets` | 尚未選任何目標時，通過 `targetFilter` 與禁止技能的目標名單 |

`legal_targets` 是「還沒選任何目標」的狀態；選了第一個目標後合法集合可能縮小，所以
`max_targets` 與 `target_fixed` 一起給，讓 handler 知道還能不能再選。需要「選了 A 之後
B 是否仍合法」這種逐步收斂的查詢，屬於值型推演批次，本批不提供，也不開同步查詢繞過隔離。

`world.distances` 是存活玩家之間的距離表（來源在外層，目標在內層）。距離會受來源自己的
技能與裝備影響，所以由權威端算；`RoomView:distanceTo(from, to)`、`PlayerView:distanceTo`
與 `inMyAttackRange` 只查表，查不到回 nil。自己到自己是 0。

`CandidateView` 是新的代理種類（`AIValue.kind` 回 `candidate`），查詢
`SmartAIView:getCardCandidates()`／`getCardCandidate(id)`；沒有候選投影的請求回 nil，
表示「這次沒問到」，不是「沒有可用的牌」。

`RespondCard` 另帶 `request.conversion_policy`。`physical_class_order` 是 SmartAI `askForCard` 的
實體牌類別發現順序：pattern 第四欄只有 `hand` 或 `equipped` 時掃 h 或 e，否則掃 he，之後接 hand
pile；每張牌以 `Slash`（殺的子類）或 `getClassName()` 去重，牌名出現在 pattern 內或 `matchPattern`
成立就收錄，不先過濾限制與可用性。掃描中有牌無法解析時 `physical_class_order_complete` 為 false。
本題發了轉化票時另帶 `class_order`（`class_order_complete` 為 true）：SmartAI 第二輪 `patterns(true)` 的
結果，即引擎每個牌類別取最後登記的牌名，牌名在 pattern 內或其印刷原型 `matchPattern` 成立者，依引擎順序列為
`{class_name, card_name, matches_response_pattern}`。沒有轉化票時這一輪不會多出答案，故不投影。
`complete` 等於 `conversions_enumerated`；逐類的技能政策由 Lua 端自行推得。

`UseCard` 也帶 `request.conversion_policy`，對應 SmartAI `askForUseCard` 在掛鉤都沒作答後的後備掃描：
只在處理方式為使用、pattern 不以 `@` 開頭時計算，固定掃 he 接 hand pile，兩輪的比對都改用
`matchExpPattern`。其他使用題的 `physical_class_order` 為空，`physical_class_order_complete` 為 false。

V2 轉化票的材料與 Room 驗證人類操作時相同：自己的 he，`isResponseOrUse` 的技能另加 hand pile，再加
`getExpandPileCardIds`（含 `#牌堆` 的 `<牌堆>ForAI` 已告知牌）。viewer 看不到的材料（他人未公開的牌堆或
手牌）不發票。可變成本（`hasIndependentAIConversion`）只對手牌發票。hand pile 中看得到的牌也是實體候選，
回應題（亮牌、拼點除外）可直接以它作答，與 Room 接受人類回應的規則一致。

`conversions_enumerated` 為 false 的來源：看不到的 hand pile 牌或轉化材料、可變成本技能另有 hand pile
或 expand pile 材料、`View_As_Equips_List`、不是以技能實例持有的裝備 view-as 技能、ViewAsEquipSkill、
無法詢問、成本超出契約或造牌失敗的 V2 技能動作、探測預算或 64 張票的上限用盡，以及這題引擎會提供的
V1 view-as 技能。「會提供」對 V2 是本題 `skill_actions` 有它的實例；對 V1 是出牌時 `isEnabledAtPlay`、
回應與無懈時 `isEnabledAtResponse(pattern)`。

轉化票的 `available`：出牌看 `isAvailable`，回應看 `matchPattern(pattern)`；`@@技能` 詢問要的是該技能的產物，
`canActivate` 與 `createCard` 接受後不再比對 pattern，只看 `isCardLimited`。回應與使用詢問的轉化票另帶
`matches_response_pattern`，即同一個 pattern 判定。每張票也帶權威端造出那張牌的 `legacy_string_key`
（`Card::toString`）與 `locked`（`Player::isLocked`）。回應政策（`ai_view_as`、`ai_cardsview`、`ai_guhuo_card`）
提出的產物，若與本題某張固定成本票的技能、牌名與材料都相同，就以該票作答；其餘產物只作評估（§15.2.7）。

轉牌與過濾後的候選（view-as／`CardFilter` 結果）仍不在這裡：它們要先有值型造牌介面，
屬於下一批。

#### 15.2.9 值型出牌與推演暫存

隔離 handler 不造牌，只描述要哪張牌。`use_card` 結果除了舊的 `card` 字串外，可改帶
`card_spec`：

| 欄位 | 內容 |
|---|---|
| `name` | 引擎卡牌名（`slash`、`jink`…），必填 |
| `suit`／`number` | 要用哪個花色點數複製；省略表示交給權威端決定 |
| `skill` | 轉化出這張牌的技能名 |
| `subcards` | 支付的牌 ID |

`card` 與 `card_spec` 只能擇一，兩者都給是錯誤。權威端收到 spec 後才
`Engine::cloneCard` 造牌，並先驗：花色點數在範圍內、技能確實屬於這名玩家（或確實是一個
view-as 技能）、每張 subcard 都是他當下手上或裝備區的牌。任何一項不符就整份結果作廢，
不會造出半張牌。造好的牌以 `setOwnedCard` 交給 `CardUseStruct`，生命週期仍由權威端管，
technique 與既有 ActiveSkillCard proxy 相同；帶 skill action 的請求也會補上 activation／
source 來源。

`dummyCard`／`Card_Parse`／`cloneCard` 這些原生造牌入口仍然不開放給隔離 VM——它們是
C 類。需要虛擬牌就用 spec。

推演暫存：`ai_decide` 每次決策會確保 `request.scratch` 是一張空表。要暫時記「假設先打這張
牌」之類的推演狀態就寫在這裡，它只活在這次 request，不進 Room、不跨 request、也不會被
別的觀察者看到。舊實作用玩家 flag／property／history 當暫存的做法不再需要，也不允許——
那些是權威狀態。

#### 15.2.10 技能實例候選與來源關係

出牌類請求除了原本那個「這次是為哪個實例建的」`skill_action` 之外，另帶
`request.skill_actions`：這名玩家在這次請求下所有可啟動的實例，每筆都由權威端用
`canActivate` 與次數檢查算過。

| 欄位 | 內容 |
|---|---|
| `activation_owner`／`activation_skill`／`activation_instance` | 實際入口的擁有者、技能名與實例 ID |
| `source_owner`／`source_skill`／`source_instance` | 根來源；與 activation 不同就是借用或轉化而來 |
| `activation_quota_available`／`source_quota_available` | 這次是否還有次數 |
| `equipment_activation`／`physical_equipment` | ViewAsEquipSkill 的 typed action；`equipment_activation=true` 時 `activation_instance=0`，`physical_equipment` 是 native `prepareEquipSource` 產生的 `{holder,equipment,skill,card_id}` 純值收據 |

`SkillActionView`（`AIValue.kind` 回 `skill_action`）提供同名 getter、`isValid()`、
`isBorrowed()` 與 `toAnswer()`；查詢用 `SmartAIView:getSkillActions()` 或
`getSkillAction(skill, instance)`。同名多實例是不同筆，`getSkillAction("alpha")` 只在沒指定
instance 時回第一筆，不會把兩個實例併成一個。

結果要指名用了哪個實例時，帶 `skill_action = {skill=…, instance=…, owner=…}`（owner 省略
就是自己）。設備 typed action 例外使用已提供的
`{skill=…, instance=0, owner=…, equipment=true}`；`instance=0` 只代表 native
`prepareEquipSource` 背書的 physical equipment receipt，不是可虛構的 SkillInstance。
權威端一律重新檢查：owner 必須是提問的玩家，非 `Activate` 的請求還必須命中
`skill_actions` 裡真的提供過的那一筆，再以同一 source／physical card ID 重驗 quota、成本、
目標與 `canActivate`，才會造 proxy。AI 指名只是選擇，不是授權，也不能捏造設備 metadata。

#### 15.2.11 值型事件上下文

`RoomThread` 每次 trigger 在通知舊 AI 的同一個位置，另外呼叫
`Room::recordAiEvent`，把事件當下就轉成純值存進每個 Room 的有界紀錄（上限 64 筆，
先進先出）。轉換只讀一次還活著的結構，不保留任何指標；`QVariant`、`Card *`、
`ServerPlayer *` 都不會進入快照。

| `kind` | 來源 | 帶的值 |
|---|---|---|
| `damage` | `DamageStruct` | from／to／amount／nature／reason／牌名與非虛擬牌 ID |
| `card_move` | `CardsMoveOneTimeStruct` | from／to／to_place／張數與牌 ID |
| `card_effect` | `CardEffectStruct` | from／to／牌名 |
| `judge` | `JudgeStruct *` | who／reason／good／判定牌 |
| `dying` | `DyingStruct` | 瀕死者 |
| `card_use` | `CardUseStruct` | from／targets／牌名 |
| `other` | 其他 trigger | 只有 trigger 編號與 target |

每筆都有 `sequence`（Room 內遞增）與 `revision`（當下的權威版本），所以 handler 能分辨
順序，也能看出哪些事件屬於更早的狀態。可見性在錄製當下決定：移入手牌或私有牌堆的
ID 只留給新的持有者，其餘是公開的；建立快照時非該 viewer 的私有 ID 會被移除。

隔離側用 `SmartAIView:getEvents([kind])` 與 `getLastEvent([kind])` 讀，元素是 `EventView`
（`AIValue.kind` 回 `event`），每次查詢是複本，改了不會回寫快照。沒有事件投影的舊快照回
nil（未知），有投影但沒有該類事件回空集合。

這取代了舊 `filterEvent` 直接吃 `QVariant` 的做法：一般模式的舊路徑仍在（legacy AI 照常收到
`filterEvent`），但國戰不把 `filterEvent`、`GameReady` 或 legacy 初始化交給 SmartAI；隔離側
只看這份值型紀錄。`Gongxin` 在國戰也走結構化 isolated request，不能以 legacy hook 補答。
「目前正在結算哪張牌」這種即時查詢不提供——
current player 不等於傷害來源或正在結算的 use，要什麼就從事件序列自己判斷。

#### 15.2.12 AI 狀態分層：規則、推測、暫存與持久化

隔離側的狀態明確分成四層，各有自己的生命週期：

| 層 | 放什麼 | 生命週期與邊界 |
|---|---|---|
| 規則註冊 | handler registry（`ai_skill_use`、`ai_skill_choice`…） | 載入腳本時建立，整個 Room VM 共用；不放對局資料 |
| 觀察者推測 | `ai_memory`（意圖、身份猜測、回合統計…） | 跨 request，但按 viewer 分區；只收純值，VM 重建即消失 |
| 決策暫存 | `request.scratch` | 只活在這次決策，推演寫這裡 |
| 持久化 | `ai_data.read()`／`write()` | 由 C++ `AiDataStore` 管路徑、大小與原子寫入 |

`ai_memory` 的規則：`remember(viewer, key, value)` 只接受 number／string／boolean 與由它們
組成的表（深度 8、值 1024、每位觀察者 256 筆），拒收代理、函式、userdata 與帶 metatable 的
物件——所以不可能把 facade、原生指標或別的觀察者的秘密留到下一次決策。存取都是深複製，
改回傳值不會影響記憶。

handler 用 `SmartAIView:remember(key, value)` 與 `recall(key)`，自動綁在這次請求的觀察者上，
讀不到也寫不了別人的記憶。推測會過期，所以另有 `rememberAt`／`recallAt`：連同當時的
`state_revision` 一起存，之後由 handler 自己決定還算不算數——記憶是「相信什麼」，權威資料
一律看當次快照。

VM 因指令上限或記憶體上限重建時，registry 由載入腳本重建，`ai_memory` 歸零。handler 必須
容忍 `recall` 回 nil，不能假設記憶一定在。`current_self`／`global_room` 這類隱式上下文在隔離
VM 不存在，狀態只能從 request、記憶或 `ai_data` 來。

#### 15.2.13 模式、身份與控制鏈

規則關係與推測關係是兩套查詢，互相不頂替：

| 查詢 | 來源 |
|---|---|
| `relationTo`／`isFriend`／`isEnemy`／`getFriends`／`getEnemies`／`objectiveLevel` | 模式規則算出來的 `mode_policy`；模式未覆蓋時一律回 nil |
| `believeRelation(other, relation)`／`believedRelationTo(other)` | 這名觀察者自己的推測，存在 `ai_memory` 並附上當時的 `state_revision` |

`isModeManaged()` 與 `requireModePolicy()` 讓 handler 明確判斷模式有沒有被覆蓋。未覆蓋就是
不知道：不能當成中立，也不能當成沒有敵人——這正是舊實作最容易出錯的地方。

身份與陣營的其他接點：`RoomView:getLord()`（依快照的 `lord` 旗標，沒有主公回 nil）、
`RoomView:getLieges([kingdom])`（存活、非主公，可依勢力過濾）、
`PlayerView:isSameKingdom(other)`（任一方勢力未公開就回 nil，不會判成不同勢力）。

控制鏈（一人多控）由 `controller` 欄位投影：`PlayerView:getController()`、
`isControlledBy(other)` 與 `SmartAIView:sharesController(a, b)`；缺欄位回 nil。

模式規則本身仍在各 Room 的 gameplay VM（`mode-ai.lua`）評估，只把已驗證的純值判定送進隔離
VM，這一層不變。

#### 15.2.14 提交與過期結果

每種結果都要通過同一組檢查才會提交，檢查一律在權威端做：

| 檢查 | 出牌結果（`applyResult`） | 值型答案（`runAnswer` 與各 adapter） | 回應牌（`decideResponse`） |
|---|---|---|---|
| decision ID 與 revision | result 的 ID／revision 必須等於 request，且 request 的 revision 必須仍是當前 revision | 同左；不符就丟掉隔離答案 | 同左 |
| 過期時的處置 | 回 false，維持呼叫點原本的結果 | 一般模式改用舊 AI 的答案；國戰 strict 路由拒絕 | 一般模式改用舊 AI 的 `const Card *`；國戰 strict 路由拒絕 |
| 候選授權 | 目標必須存在且不重複；技能實例必須是提供過的候選並重驗 `canActivate` 與次數 | 選牌必須在 `card_ids` 內、選人必須在 `players` 內、數量在上下限內 | 牌必須是這名玩家當下持有的實體牌 |
| 來源 | `card_spec` 的技能歸屬與每張 subcard 的持有都要驗；造牌在權威端 | — | — |
| 最終合法性 | 仍由既有 gameplay 流程（`Room::useCard` 等）做最後驗證 | 呼叫點原本的驗證與預設值不變 | `validateInResponse` 等原路徑不變 |

隔離答案過期時**不會**事後改 stamp 去接受它——這是明文禁止的。一般模式的舊 AI 答案則沿用既有
`LegacyAdapted` 相容做法：它是在當前 Room 上即時跑出來的，所以按 callback 執行後的 revision
蓋章。

候選與數量檢查只套用在隔離答案上。舊 AI 的答案維持它在這條路由存在之前的行為：指標原樣
回傳、清單原樣採用，避免新增的檢查改變既有對局結果。這個分界由 `runAnswer` 的
`fromIsolated` 回報。

#### 15.2.15 通用決策流程（隔離版）

`lua/ai/isolated/decision-core.lua` 是共用演算法的隔離版本，只靠快照與 request 候選運作，
沒有 gameplay 全域，也不查 Engine。個別武將策略仍然用註冊表擴充，不寫進這裡。

| 區塊 | 內容 |
|---|---|
| 估值 | `ai_keep_value`／`ai_use_value`／`ai_use_priority` 值型註冊表（數字或 `function(self, card)`），查不到時用內建基本牌預設；`getKeepValue`／`getUseValue`／`getUsePriority` |
| 排序 | `sortByKeepValue`／`sortByUseValue`／`sortByUsePriority`：在副本上排序，快照順序不動；同分用牌 ID 打破平手，保證決定性 |
| 威脅／防禦 | `getCardsNum(class, player)`（只算看得見的牌）、`getDefense`（HP＋護甲＋可見閃桃＋未知手牌折算）、`isWeak`、`getThreat`（攻擊牌數加上雙向攻擊範圍） |
| 回合候選 | `getTurnUse()`：把 `request.card_candidates` 轉成值型出牌方案（牌、合法目標、上限、優先序、價值），依優先序排好 |
| 選目標 | `pickTargets(use, count)`：模式有覆蓋時先敵後弱再看威脅，沒有敵人就不選；模式未覆蓋時保持候選原順序，不亂猜關係 |
| 出牌流程 | `planTurnUse()` 依序找第一個打得動的方案，回值型結果 `{kind="use_card", card_id=…, targets=…}` |

出牌結果多了一種值型寫法：`card_id` 指自己手上（或裝備區）那張實體牌。`card`、`card_spec`
與 `card_id` 三者只能擇一，權威端收到 `card_id` 時先驗持有，再從 Engine 取那張牌，AI 不經手
任何 Card 物件。

`decision-core.lua` 另註冊了通用 `activate` handler，並提供逐技能 registry
`ai_skill_activate[skill_name] = function(self, request)`：一般 activate 依
`request.skill_actions` 順序逐一問有註冊的技能，先回非 nil 者勝；帶 `skill_action` 的
逐實例探測只派給 `ai_skill_activate[probe.activation_skill]`，沒註冊或拒答就記為新版
尚未覆蓋。一般詢問都沒人接才走 `planTurnUse()`：可提交完整權威候選上的合法方案；
沒有答案且還有未知選項時維持 unhandled，只有選項已完整處理才能回 pass。`activate` 預設路由為
`Isolated`，此 handler 直接參與決策。

#### 15.2.16 載入分層與覆蓋率

隔離 VM 的載入順序是固定的四段，每段各有邊界：

| 段 | 內容 | 邊界 |
|---|---|---|
| bootstrap | `ai_register_handler`／`ai_decide`／`ai_memory`／`ai_coverage` | 只有 registry 與分派，不含任何對局知識 |
| sandbox | 受控 `math.random`、`debug.traceback`、`ai_data`、反射出來的安全 `sgs` 枚舉 | `io`／`os`／`package`／`require`／`load` 等一律移除 |
| mandatory facade | `isolated-facades.lua` | 值 facade 與結果轉換，整個 runtime 共用 |
| configured scripts | `AiIsolatedScripts` 允許清單內的 `lua/ai/isolated/*.lua` | 預設是 use-card 分派、值型詢問分派、通用決策核心與 `standard-ai` |

新 VM 因此能獨立啟動：它不載入 `smart-ai.lua`，也不需要 gameplay VM 的任何全域。舊擴展
要進來只能經由上面第四段的允許清單，不能整包 `dofile` 原生依賴。

覆蓋率不用猜：每個 registry 自己向 `ai_coverage.declare(kind, list_keys)` 申報鍵，
`ai_coverage.covers(kind[, key])`、`describe()` 與 `summary()` 回報目前這個 VM 接得住什麼。
申報清單只描述接線；實際作答、缺口紀錄與權威端驗證也必須通過才能算覆蓋。

#### 15.2.17 切換與驗收程序

Shadow 雙跑比對已移除；完成標準採獨立新版。一般模式未設定的 kind／callback 預設
`Isolated`，並保留既有 legacy 相容路徑；`EnableHegemony` 的二十個公開 callback 固定
`Isolated`，忽略 `LegacyDirect`／`LegacyAdapted` override，strict 分支不回 SmartAI。
`AiLegacyDirectCallbacks`／`AiLegacyAdaptedCallbacks` 只屬一般模式相容選項，其執行結果不屬於
新版驗收。

驗收門檻（需另獲建置與執行授權）：

1. 驗收範圍內的決策由 isolated 產生且通過權威端驗證；具備 native typed projection 的 V1
技能才列入可作答範圍，未投影的國戰 V1 是 `NotCovered`／未完成，不得退 SmartAI。一般模式
的 legacy fallback 只是相容路徑。submission validation（manifest、ABI、靜態契約）與最終
gameplay 驗收分開記錄，不能以其中一者宣稱另一者成功。
2. 隔離性（VM 分離、沙箱封鎖、可見性、代理契約、值型詢問、候選授權、決策核心與覆蓋率報告）與 VM 重建（指令／記憶體上限觸發後 `ai_memory` 歸零而決策繼續）目前沒有自動化覆蓋（測試套件已於 2026-09-25 移除）。
3. 效能：`QSAN_AI_PROBE=1` 在 request 建立後才計時且可含 SmartAI fallback，量測須另有來源與階段證據，O(n) 掃描與 O(n log n) 排序分別列明。

執行移植按[遵循文件](isolated-ai-migration-playbook.md)逐分支記錄；目前來源與缺口見
[2026-10-03 驗收](isolated-ai-acceptance-20261003.md)。

### 15.3 RoomThread 邊界

`RoomThread` 同步執行 AI callback 與 Gameplay callback。`activate`／`askForUseCard`
在同一 gate 取得 request、執行 callback、驗證 result，再交給既有 `Room::useCard` 或
response resolver；一般模式 isolated 結果未通過驗證時可回退 legacy，國戰 strict 路由則拒絕
並保留缺口，不得回寫 Room 或等待另一條執行緒。

### 15.4 pcall 保護模式

所有 Lua callback 仍須由 runtime 的受控 `pcall` 邊界包覆；錯誤、nil 或無效型別回傳
均轉為 `AIResult` 失敗並由 C++ runtime 統一記錄，不在 Lua 腳本引入獨立除錯模組。

---

## 16. 最佳實踐摘要

1. **優先使用 `addAiSkills`** 而非手動 `table.insert(sgs.ai_skills, ...)`
2. **每個技能一個區塊**，以 `--{技能名}` 註解標記開頭
3. **排序目標**時使用 `self:sort()` 系列方法，而非自行實作
4. **避免硬編碼**卡牌 ID，總是透過 API 動態獲取
5. **設定仇恨值**時考慮身份局特性和主公額外懲罰
6. **回傳 nil / "."** 表示放棄操作，避免傳回無效卡牌 ID
7. **QList → Table 轉換**：使用 `sgs.QList2Table(list)` 或 `sgs.list(list)` 迭代
8. **方法優先**：能用 `sgs.ai_skill_*` 回呼解決的，不新增 SmartAI 方法
9. **尾綴一致性**：套件前綴務必統一（如 `mobile*`、`tenyear*`、`ol*`）
10. **檢查目標有效性**：使用 `target:isAlive()`、`self.player:isProhibited(target, card)` 等


### Isolated PR 07：有序目標、規劃分支與多牌成本

本節描述 PR 07 的契約。

| API／欄位 | 契約 |
|---|---|
| `target_combinations` | 權威端以原生 `targetFilter` 票數與 `targetsFeasible` 產生的完整有序序列，實體牌／轉化共用。`complete_coverage=false` 時清空，不可把部分清單當全部。 |
| `candidate:getTargetCombinations(offset, limit)` | offset 從 0 起，limit 1–32；回 `(page, next_offset)`，每頁及每列是副本。未完整描述回 nil，完整且無組合回空頁。這是本次投影的本地分頁，沒有同步 host callback。 |
| `candidate:getTargetSelection(prefix)` | 回 `(next_names, can_finish)`；只從完整權威序列查詢，不重算距離／禁止規則。 |
| `ai_card_use`／`rankTargets` | 共用策略／排序入口不變。Slash 可選整組敵方目標；Duel、拆牌族遇多目標仍 unsupported，尚無多目標效果估值。Collateral 的候選可完整投影，但未新增其正式策略。 |
| `tryUseCard(card, use)` | 每次複製父分支的純值 scratch；預留成本、使用計數、選擇目標只存在該分支。回傳 `use.scratch`；正常、unsupported、error 都恢復父 scratch。子分支不自動合併。 |
| `use.context`／策略第 4 參數 | 原始 request 的 `kind / reason / pattern / handling_method`。巢狀呼叫沿用，不能因呼叫 aiUseCard 就套用 Play。現有五張正式策略只支援 Activate/Play；Response／ResponseUse 保守 unsupported，專用 registry handler 可明確支援。 |
| `ViewAsSkillV2::hasIndependentAIConversion()` | 預設 false。只有經契約測試的固定 n（2–8）張手牌、各成本獨立可選、成本順序不影響、產物名稱／花色／點數／分類／目標規則均不隨選牌改變，才可 opt in。禁止裝備成本、任意子集枚舉、花色繼承或假設改變距離。 |
| `cost_count / eligible_subcards` | 同一 instance/source 的參數化票；不是具體子集列表。prototype 只用於投影不變的產物。`withSubcards(ids)` 回新的已綁定 proposal，`newCard` 可用 subcards 指名。共用回合規劃按 keep value 選 n 張，送原票及選擇。 |
| 權威重驗 | 提交時查票、distinct/數量/範圍/持有、逐前綴 canSelectCard、cardSelectionFeasible、instance/source/quota、重建產物；既有完整目標 gate 繼續生效。 |

| 預算 | 超限結果 |
|---|---|
| 每牌最多 2048 次投影探測（`AiTargetProjectionBudget` 可向下調整至 1）、128 組、8 層目標；整個 request 共用 16384 次目標／成本探測 | `complete_coverage=false` 或 `conversions_enumerated=false`，部分組合不發票為完整能力。每層先掃完整層再往下，第一層 `legal_targets` 不因子樹耗盡預算而截斷；子樹下界（每個下一目標 1 次 visit 加每座位 1 次 filter）超過剩餘預算時當場判定，不先耗盡預算。沒有跨 request 分頁續取；需更大投影的情境 unsupported。 |
| 每 request 128 次候選規劃、8 層巢狀；scratch 複製 4096 值／16 層 | 帶 `planning` 原因的 unsupported，最外層記錄未覆蓋；不改成 declined/pass。 |
| Lua instructions | 存活人數 ≤8 時用 host 的 `AiLuaInstructionBudget`；>8 時用 `base × alive / 2`（整數除法），超限回 `AI_INSTRUCTION_LIMIT`；涵蓋巢狀策略，預算不在子分支重置。事件處理用同一個縮放後的預算。 |

scratch 不是模擬器；預留牌／使用次數不等於正式 history、quota、距離或裝備狀態已改變。
重複投票目標、任意多牌轉化、跨 request 意圖、Shadow、覆蓋率與效能量測均不由本節宣稱完成。
目前多牌參數契約由測試專用技能驗證，尚未開啟任何正式武將的 opt-in。

候選預算只在 `ai_decide`
開始新決策時重置，更換 public scratch 或 facade 不重置；完整投影中的 `{}` 表示
沒有可行序列，`{{}}` 才表示可不選目標完成。未知組合／合法目標／所需敵友關係
維持 unsupported；策略拒絕前也先確認候選完整性。`newCard` 的第一張參數化票
無法綁定指定成本時，繼續查後續符合條件的 instance/source，不改寫票的來源。
