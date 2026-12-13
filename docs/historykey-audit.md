# historyKey 使用紀錄稽核

## 統計

統計對象是目前工作樹 `src/package` 中有函式本體的 C++ 覆寫。類別外定義計一次，標頭內定義也計一次。鍵名大小寫有別。

| 計數口徑 | 數量 |
|---|---:|
| 覆寫本體 | 707 |
| 本體只回傳一個字面常數的覆寫 | 647 |
| 上列常數去重後的鍵名 | 576 |
| 其餘本體（條件、委派、變數或計算） | 60 |
| 擴及條件分支及固定建構參數後，能列名的鍵 | 631 |
| 其中找到具名或已解析動態讀者的鍵 | 122 |
| 其餘只有通用投影、未找到專用讀者的鍵 | 509 |

### Lua AI 查詢與覆寫的交集

直接掃描磁碟上 `lua/ai/` 的 367 個 `*.lua`，含隔離版及舊國戰版。同一呼叫在兩份檔案出現就列兩處；這是原始碼位置數，一局不會因此呼叫兩次。下表按大小寫精確比對，不去掉 `#`。

| 查詢範圍 | 不同名稱 | 位置數 | 與 631 個 C++ 明示鍵同名 |
|---|---:|---:|---:|
| `hasUsed`、`usedTimes` 左括號後的首段引號文字 | 778 | 1,159 | 111 |
| 排除註解及執行時拼接，只保留完整字面參數 | 759 | 1,132 | 110 |

23 處位於 Lua 註解，4 處只提供拼字前綴（兩處 `#`、兩處 `#tianlai`）。只有註解命中的交集鍵是 `PaiyiCard`。105 個交集的數字未能按上述範圍重現。用 583 個基準鍵與 778 個文字名稱比對，交集為 109；把條件式明示的 `RendeCard` 和 `ZhanyiCard` 算進去，就得到 111。可執行的 110 個都已在原本的 122 個專用讀者鍵中。逐鍵表現在共 1,298 列，先列 631 個 C++ 明示鍵，再列其餘 667 個 AI 名稱或前綴。表內保留文字命中，註解與前綴均逐處註明。

## 與基準對讀

只看 `src/package/*.cpp` 行內類別的覆寫，可重現 **705**。每個本體只取第一個符合 `return "鍵名"` 的結果，653 個本體命中，共 **583** 個不同鍵。下表「基準」欄逐鍵保留這組數字。這個口徑漏掉 [標頭內 Slash 覆寫](../src/package/standard-generals.h#L297) 和 [Longhun 類別外定義](../src/package/mountain.cpp#L2521)，也漏掉三元式、QStringLiteral 及第二個 return。只算基準的原生具名字串讀者，Analeptic 8、BiweiCard 1、JiaozhaoCard 1、XcxShemaoCard 1 均吻合；Slash 33、ThunderSlash 2、FireSlash 1 合計 36。這些是寫方本體數，不能換算成 47 個有行為差異的技能。

下表「明示」納入全部 707 個本體中可從回傳分支、固定 helper 參數及 HRuleReward 建構參數辨認的鍵，每個本體對同鍵只計一次。動態取牌名的可能結果另列，沒有假設每個鍵都能從每個動態來源寫入。

## 哪一局、哪個技能會多認到一筆

以下是依程式可重現的盤面條件；本次為靜態稽核，沒有新增對局樣本。

| 盤面與技能 | 讀到什麼，哪裡會有差別 |
|---|---|
| 同一出牌階段再次發動 biwei，第一發已成功令目標棄牌 | 產物是 ActiveSkillCard，寫入 BiweiCard，第二次的 hasUsed 會擋住。若目標沒有棄牌，效果會扣回一次，所以不能把每次嘗試都算作成功。[發動](../src/package/mobile.cpp#L3065) · [產物與鍵](../src/package/mobile.cpp#L3098) · [扣回](../src/package/mobile.cpp#L3112) |
| jinsanchen 已成功發動三次，進入持有 jinzhaotao 者的準備階段 | 具名查詢可以按 JinSanchenCard 別名收進代理技能牌的紀錄，三次會通過覺醒的次數判斷。[覆寫](../src/package/olwenwu.cpp#L3379) · [覺醒](../src/package/olwenwu.cpp#L3478) |
| mobilemoutiaoxin 分次選到不同角色，mobilemouzhiji 在準備階段查歷史目標 | 它直接比對事件欄位 history_key 再把目標去重，累計四名不同目標可過覺醒門檻。若把鍵改成技能名，原查詢會漏掉那些目標。[寫方](../src/package/mobilemougong.cpp#L3220) · [讀方](../src/package/mobilemougong.cpp#L3294) |
| quzhou 在空選牌分支用過一次，再次嘗試 | 它讀取 QuzhouCard，只有空選分支明示該鍵，其他分支依選牌類別。只抓裸字串 return 會漏掉這個限制。[次數](../src/package/tenyear.cpp#L6885) · [分支](../src/package/tenyear.cpp#L6921) |
| xcx_shemao 用兩張牌出【殺】，或 jiuchi 轉出【酒】 | 前者確有 XcxShemaoCard 讀者，但產物是普通 Slash；後者產物是普通 Analeptic。這兩手依牌類記入殺／酒次數。在這條路徑移除覆寫不會讓玩家多計一次。[蛇矛](../src/package/standard-generals.cpp#L1814) · [酒池](../src/package/thicket.cpp#L1049) |
| jiaozhao 的宣告分支與轉化分支 | 宣告用代理技能牌記 JiaozhaoCard，轉化則以宣告的普通牌記次。tenyearjiaozhao 的發動條件也查同名字串；兩個技能若不在同一玩家身上，不會因此互讀對方的玩家計數。[分支](../src/package/yczh2016.cpp#L188) · [讀者](../src/package/tenyear-strengthen.cpp#L7900) |

另一個可具體指出的差異是 AI 發動選擇。載入 touhou-hana AI 的對局裡，同一玩家本階段已使用 ThJiewuCard 時，再收集候選會讀到這筆紀錄並跳過該候選。伺服器的每階段限次與 AI 的這道篩選可同時存在。[技能覆寫](../src/package/touhou-hana.cpp#L144) · [AI 讀者](../lua/ai/touhou-hana-ai.lua#L50)

目前可確認的是上述既有計數或查詢；沒有可由這次稽核推出、必須改用家族查詢才能多認出的實局。

## 讀寫路徑與預設值

- 出牌先取實際牌類，只有 V2 技能牌才改問 historyKey；是否增加玩家計數另受 m_addHistory 控制。回應事件也先按實際牌類，再按技能牌條件改鍵。[出牌](../src/server/card-use-service.cpp#L1116) · [回應](../src/server/player-decision-service.cpp#L2089)
- hasUsed 轉用 usedTimes 查同一玩家的計數。getSlashCount 從引擎已載入的 Slash 物件取不重複類名再加總，因此以實際類名寫入的火殺、雷殺也會佔用次數；註解裡的舊固定名單不參與運算。[玩家計數](../src/core/player.cpp#L2245) · [出殺額度](../src/core/player.cpp#L3431)
- 預設 historyKey 對普通技能回傳 objectName()。有 guhuo 宣告時，成功複製宣告牌才回傳牌類，失敗退回技能名。判斷宣告還會查所屬技能的對話框。對一張真的普通轉化牌，最終鍵與牌類相同也可能只是引擎根本沒呼叫覆寫。[預設函式](../src/core/skill.cpp#L799) · [對話框來源](../src/core/skill.cpp#L888)
- 下表「未見專用讀者」指在列出的具名消費路徑中沒有找到該鍵的專用讀者。它仍可能出現在整份歷史投影。外部 AI 會遍歷本席所有已記錄的鍵並逐鍵讀 usedTimes，快照也會匯出歷史；故不能把任何已寫入鍵稱為全程無人讀。[AI 投影](../src/server/ai-decision-coordinator.cpp#L2535) · [快照](../src/util/game-snapshot.cpp#L902)
- 尚有依當下實體類名讀取的擴充：godlongnu 在修正餘量時查當前牌類；sk_choujue 收集實際用過的技能牌類，符合技能說明及名字條件才查該類。兩者均需實體類名吻合，不能把所有代理牌的別名直接列作命中。[godlongnu](../extensions/NyarzFirst.lua#L6539) · [sk_choujue](../extensions/sk.lua#L13561)
- 「預設同值」必須能證明回傳內容相同。技能牌別名與預設的技能 objectName() 各有用途；在 guhuo 的特定宣告剛好同名，也不能據此刪掉整個覆寫。XiaoxinDingpan 明確回傳 objectName()，但它繼承會回傳 DingpanCard 的 DingpanVS，直接刪除會改鍵。[父類](../src/package/ol.cpp#L10637) · [子類](../src/package/ol.cpp#L10689)

通配與父類查詢仍可觀察普通牌。例如 [BasicCard 查詢](../src/package/yjcm2015.cpp#L1955) 可以選到實際基本牌；[TrickCard 查詢](../src/package/ol-strengthen.cpp#L2069) 可以選到實際錦囊。這些情況匹配的是快照的類別鏈。若一張代理 SkillCard 只有一個普通牌別名，查詢其父類時不會把該別名再展成一條類別鏈。

「此鍵是否靠覆寫產生」以同一條出牌／回應路徑只移除該覆寫為準。「需覆寫（技能牌分支）」指該分支建立技能牌，透過 V2 寫入表中的別名；預設通常取技能名，在宣告技能中取宣告牌類。這一欄判斷能走到且允許記錄的分支，不推算對局次數，也不排除別的寫方產生同名鍵。「按實際普通牌記錄」指用牌邏輯跳過覆寫，即使覆寫文字恰好回傳相同鍵也不影響該手；實體是火殺時仍按火殺類別記。沒有明示 C++ 寫方的列，另附可找到的外掛 `history_key` 字面設定；掃到 330 個 AI 名稱同時有外掛字面設定。設定只證明有此寫法；普通牌仍繞過它。沒有列出設定不能證明沒有動態寫方。[預設產物](../src/core/skill.cpp#L720) · [V2 預設鍵](../src/core/skill.cpp#L799) · [出牌選鍵](../src/server/card-use-service.cpp#L1116) · [Lua 設定入口](../lua/sgs_ex.lua#L246) · [Lua 空設定的退回路徑](../src/core/lua-wrapper.h#L391)

- **有 AI 讀者，覆寫仍可不參與這次記錄。** 亂擊直接產生 ArcheryAttack；五個明示寫方都走普通錦囊路徑。保留實際牌類計數就能保留這些 AI 讀值。酒池轉酒同理。[亂擊](../src/package/fire.cpp#L357) · [酒池](../src/package/thicket.cpp#L1049)
- **有技能額度，仍須保留 AI 使用的別名。** HFlameMapVS 用每階段額度，另建一張代理牌，鍵是 HFlameMapCard。載入舊國戰 AI 時，房間已記第一次用牌後，AI 會按該鍵篩選下次候選；只刪覆寫會讓預設值改為 heg_flamemap。HHuibian 的同類情況與各自讀者見逐鍵表。[額度與產物](../src/package/h-transformation.cpp#L2397) · [AI 讀者](../lua/ai/original-hegemony/heg-transformation-ai.lua#L1903) · [HHuibian 寫方](../src/package/h-power.cpp#L3051)
- **帶 # 也可能依賴顯式鍵。** nymiaojian 建立 V2 技能，克隆 Lua 技能牌並明設 #nymiaojian。若只移除這個設定，選鍵會進 V2 預設並回傳 nymiaojian；AI 仍查帶 # 的原鍵。舊式 LuaSkillCard 在沒有 V2 改鍵時才會直接保留 # 加物件名。[技能設定與產物](../extensions/nybeauty.lua#L385) · [AI 查詢](../lua/ai/nybeauty-ai.lua#L66)

舊國戰多施提供了不同結果。AI 同一行兩次查 DuoshiAE，HDuoshi 實際建立 HAwaitExhausted，引擎對這張普通錦囊回傳 AwaitExhausted。該次出牌即使保留覆寫也不會填入 DuoshiAE。這是既有讀寫名稱不符的例子。[AI](../lua/ai/hegemony-ai.lua#L193) · [出牌產物](../src/package/h-standard-wu-generals.cpp#L264) · [普通牌類名](../src/core/card.cpp#L162)

遷移先處理已由相同玩家、階段及成功條件的 LimitScope 完整覆蓋的自我限次。若還有 AI、跨技能計數、覺醒或歷史事件讀者，先保留其消費的鍵，再分別核對代理牌與普通轉化牌。只憑名稱交集或 Card 字尾，無法決定要保留哪個覆寫函式。

## 逐鍵索引

「基準」和「明示」都按覆寫本體計數。寫方連結標出類別，讀方連結標出每個命中的檔案與行號。直接 AI 查詢逐處列在專欄；同一行出現多次會標 × 次數。其他讀方包含工作樹的擴充、AI 包裝及事件查詢。AI 包裝的轉接位置見 [PlayerView](../lua/ai/isolated-facades.lua#L9564)。

| 鍵 | 基準 | 明示 | C++ 寫方 | 其他讀方或判定 | Lua AI 直接查詢位置 | 此鍵是否靠覆寫產生 |
|---|---:|---:|---|---|---|---|
| `Analeptic` | 8 | 8 | [Jiuxian](../src/package/doudizhu.cpp#L1002)、[MobileJiuchiVS](../src/package/mobile-strengthen.cpp#L1313)、[MobileJiushiVS](../src/package/mobile-strengthen.cpp#L2681)、[Qishe](../src/package/mobile.cpp#L7843)、[OLJiushiVs](../src/package/ol-strengthen.cpp#L5880)、[Jiuchi](../src/package/thicket.cpp#L1054)、[ThSibaoViewAs](../src/package/touhou-kaze.cpp#L1533)、[ThZuishangCards](../src/package/touhou-yuki.cpp#L376) | 計數 [src/package/maneuvering.cpp:62](../src/package/maneuvering.cpp#L62)、[src/package/ol.cpp:27662](../src/package/ol.cpp#L27662)、[src/server/gamerule.cpp:850](../src/server/gamerule.cpp#L850)；事件 [src/package/doudizhu.cpp:3158](../src/package/doudizhu.cpp#L3158)、[src/package/maotu.cpp:1154](../src/package/maotu.cpp#L1154)；Lua [extensions/biaofeng.lua:5216](../extensions/biaofeng.lua#L5216)、[extensions/biaofengold.lua:1504](../extensions/biaofengold.lua#L1504)、[extensions/biaofengold.lua:1526](../extensions/biaofengold.lua#L1526)、[extensions/du.lua:621](../extensions/du.lua#L621)、[extensions/fcDIY.lua:917](../extensions/fcDIY.lua#L917)、[extensions/fcDIY.lua:5510](../extensions/fcDIY.lua#L5510)、[extensions/fcDIY.lua:10183](../extensions/fcDIY.lua#L10183)、[extensions/kearnews.lua:3342](../extensions/kearnews.lua#L3342)、[extensions/leo.lua:3046](../extensions/leo.lua#L3046)、[extensions/meizl.lua:3852](../extensions/meizl.lua#L3852)、[extensions/qhstandard.lua:3028](../extensions/qhstandard.lua#L3028)、[extensions/qhstandard.lua:3088](../extensions/qhstandard.lua#L3088)、[extensions/scarletayuhuo.lua:3147](../extensions/scarletayuhuo.lua#L3147)、[extensions/shadow.lua:1929](../extensions/shadow.lua#L1929)、[extensions/srkill.lua:2161](../extensions/srkill.lua#L2161)、[extensions/touhouproject.lua:7066](../extensions/touhouproject.lua#L7066)；基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715)；AI 包裝 [lua/ai/isolated/meizl-ai.lua:2265](../lua/ai/isolated/meizl-ai.lua#L2265)、[lua/ai/isolated/meizl-ai.lua:4397](../lua/ai/isolated/meizl-ai.lua#L4397) | [lua/ai/chat-ai.lua:279](../lua/ai/chat-ai.lua#L279)、[lua/ai/gaoda-ai.lua:6683](../lua/ai/gaoda-ai.lua#L6683)、[lua/ai/htms-ai.lua:8523](../lua/ai/htms-ai.lua#L8523)、[lua/ai/hunlie-ai.lua:1138](../lua/ai/hunlie-ai.lua#L1138)、[lua/ai/hunlie-ai.lua:1195](../lua/ai/hunlie-ai.lua#L1195)、[lua/ai/hunlie-ai.lua:1310](../lua/ai/hunlie-ai.lua#L1310)、[lua/ai/hunlie-ai.lua:1361](../lua/ai/hunlie-ai.lua#L1361)、[lua/ai/hunlie-ai.lua:1512](../lua/ai/hunlie-ai.lua#L1512)、[lua/ai/hunlie-ai.lua:1575](../lua/ai/hunlie-ai.lua#L1575)、[lua/ai/hunlie-ai.lua:1614](../lua/ai/hunlie-ai.lua#L1614)、[lua/ai/hunlie-ai.lua:1659](../lua/ai/hunlie-ai.lua#L1659)、[lua/ai/hunlie-ai.lua:1805](../lua/ai/hunlie-ai.lua#L1805)、[lua/ai/hunlie-ai.lua:1848](../lua/ai/hunlie-ai.lua#L1848)、[lua/ai/hunlie-ai.lua:1921](../lua/ai/hunlie-ai.lua#L1921)、[lua/ai/hunlie-ai.lua:1958](../lua/ai/hunlie-ai.lua#L1958)、[lua/ai/hunlie-ai.lua:2051](../lua/ai/hunlie-ai.lua#L2051)、[lua/ai/hunlie-ai.lua:2094](../lua/ai/hunlie-ai.lua#L2094)、[lua/ai/hunlie-ai.lua:2143](../lua/ai/hunlie-ai.lua#L2143)、[lua/ai/hunlie-ai.lua:2168](../lua/ai/hunlie-ai.lua#L2168)、[lua/ai/hunlie-ai.lua:2199](../lua/ai/hunlie-ai.lua#L2199)、[lua/ai/hunlie-ai.lua:5079](../lua/ai/hunlie-ai.lua#L5079)、[lua/ai/hunlie-ai.lua:5132](../lua/ai/hunlie-ai.lua#L5132)、[lua/ai/hunlie-ai.lua:5239](../lua/ai/hunlie-ai.lua#L5239)、[lua/ai/hunlie-ai.lua:5286](../lua/ai/hunlie-ai.lua#L5286)、[lua/ai/hunlie-ai.lua:5426](../lua/ai/hunlie-ai.lua#L5426)、[lua/ai/hunlie-ai.lua:5484](../lua/ai/hunlie-ai.lua#L5484)、[lua/ai/hunlie-ai.lua:5521](../lua/ai/hunlie-ai.lua#L5521)、[lua/ai/hunlie-ai.lua:5563](../lua/ai/hunlie-ai.lua#L5563)、[lua/ai/hunlie-ai.lua:5701](../lua/ai/hunlie-ai.lua#L5701)、[lua/ai/hunlie-ai.lua:5741](../lua/ai/hunlie-ai.lua#L5741)、[lua/ai/hunlie-ai.lua:5809](../lua/ai/hunlie-ai.lua#L5809)、[lua/ai/hunlie-ai.lua:5843](../lua/ai/hunlie-ai.lua#L5843)、[lua/ai/hunlie-ai.lua:5929](../lua/ai/hunlie-ai.lua#L5929)、[lua/ai/hunlie-ai.lua:5969](../lua/ai/hunlie-ai.lua#L5969)、[lua/ai/hunlie-ai.lua:6014](../lua/ai/hunlie-ai.lua#L6014)、[lua/ai/hunlie-ai.lua:6038](../lua/ai/hunlie-ai.lua#L6038)、[lua/ai/hunlie-ai.lua:6067](../lua/ai/hunlie-ai.lua#L6067)、[lua/ai/isolated/htms-ai.lua:8470](../lua/ai/isolated/htms-ai.lua#L8470)、[lua/ai/isolated/mojiangprevious-ai.lua:512](../lua/ai/isolated/mojiangprevious-ai.lua#L512)、[lua/ai/isolated/speech.lua:997](../lua/ai/isolated/speech.lua#L997)、[lua/ai/meizl-ai.lua:1999](../lua/ai/meizl-ai.lua#L1999)、[lua/ai/meizl-ai.lua:4158](../lua/ai/meizl-ai.lua#L4158)、[lua/ai/mojiangprevious-ai.lua:472](../lua/ai/mojiangprevious-ai.lua#L472)、[lua/ai/touhouproject-ai.lua:2390](../lua/ai/touhouproject-ai.lua#L2390) | 不需（按實際普通牌記錄） |
| `AnguoCard` | 1 | 1 | [Anguo](../src/package/yjcm2015.cpp#L2152) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `AnliaoCard` | 1 | 1 | [Anliao](../src/package/tenyear2.cpp#L3305) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `AnxuCard` | 0 | 1 | [Anxu](../src/package/yjcm2012.cpp#L1204) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `AocaiCard` | 1 | 1 | [AocaiViewAsSkill](../src/package/sp.cpp#L5465) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ArcheryAttack` | 5 | 5 | [Luanji](../src/package/fire.cpp#L357)、[HLuanjiViewAsSkill](../src/package/h-standard-qun-generals.cpp#L85)、[IkXinghuang](../src/package/ikai-moku.cpp#L833)、[MobileLuanjiVS](../src/package/mobile-strengthen.cpp#L794)、[OLLuanjiVS](../src/package/ol-strengthen.cpp#L1805) | AOE 聊天 [lua/ai/chat-ai.lua:252](../lua/ai/chat-ai.lua#L252) | [lua/ai/fate-ai.lua:1492](../lua/ai/fate-ai.lua#L1492)、[lua/ai/isolated/fate-ai.lua:1553](../lua/ai/isolated/fate-ai.lua#L1553) | 不需（按實際普通牌記錄） |
| `BaiyiCard` | 1 | 1 | [Baiyi](../src/package/mobile.cpp#L511) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BaoshuCard` | 1 | 1 | [BaoshuVS](../src/package/tenyear2.cpp#L27866) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BawangCard` | 1 | 1 | [BawangViewAsSkill](../src/package/wisdom.cpp#L440) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BeiyuCard` | 1 | 1 | [Beiyu](../src/package/yjcm2023.cpp#L608) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BifaCard` | 1 | 1 | [BifaViewAsSkill](../src/package/sp.cpp#L4922) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BingyiCard` | 1 | 1 | [BingyiViewAsSkill](../src/package/yjcm2014.cpp#L1108) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BiweiCard` | 1 | 1 | [Biwei](../src/package/mobile.cpp#L3103) | 計數 [src/package/mobile.cpp:3065](../src/package/mobile.cpp#L3065) | — | 需覆寫（技能牌分支） |
| `BojueCard` | 1 | 1 | [Bojue](../src/package/ol.cpp#L27162) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BoyanCard` | 1 | 1 | [Boyan](../src/package/tenyear2.cpp#L4899) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `BushiCard` | 1 | 1 | [BushiVS](../src/package/ol.cpp#L17046) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CaizhuangCard` | 1 | 1 | [Caizhuang](../src/package/tenyear2.cpp#L25195) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CangjiCard` | 1 | 1 | [CangjiViewAsSkill](../src/package/special1v1.cpp#L309) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CaozhaoCard` | 1 | 1 | [Caozhao](../src/package/olwenwu.cpp#L1173) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CeeCard` | 1 | 1 | [Cee](../src/package/zombine.cpp#L389) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChenglveCard` | 1 | 1 | [Chenglve](../src/package/yin.cpp#L1102) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChexuanCard` | 1 | 1 | [ChexuanVS](../src/package/olwenwu.cpp#L1045) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChongchaCard` | 1 | 1 | [Chongcha](../src/package/mobile.cpp#L4035) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChuliCard` | 1 | 1 | [Chuli](../src/package/standard-generals.cpp#L4387) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChunlaoCard` | 0 | 1 | [ChunlaoViewAsSkill](../src/package/yjcm2012.cpp#L1508) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ChunlaoWineCard` | 0 | 1 | [ChunlaoViewAsSkill](../src/package/yjcm2012.cpp#L1508) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Chuqibuyi` | 1 | 1 | [JinPozhuVS](../src/package/olwenwu.cpp#L3556) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `CsKuijiCard` | 0 | 1 | [CsKuiji](../src/package/mobile.cpp#L1662) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CsKuijiDisCard` | 0 | 1 | [CsKuiji](../src/package/mobile.cpp#L1662) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CsPicaiCard` | 1 | 1 | [CsPicai](../src/package/mobile.cpp#L1379) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CsXiaolu2Card` | 0 | 1 | [CsXiaolu](../src/package/mobile.cpp#L1577) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CsXiaoluCard` | 0 | 1 | [CsXiaolu](../src/package/mobile.cpp#L1577) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CsYaozhuoCard` | 1 | 1 | [CsYaozhuoVS](../src/package/mobile.cpp#L1460) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `CuijueCard` | 1 | 1 | [Cuijue](../src/package/ol.cpp#L39631) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DIYYicongCard` | 1 | 1 | [DIYYicongViewAsSkill](../src/package/bgm.cpp#L3025) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DaheCard` | 1 | 1 | [DaheViewAsSkill](../src/package/bgm.cpp#L601) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DaojiCard` | 1 | 1 | [Daoji](../src/package/mobile.cpp#L13325) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DawuCard` | 1 | 1 | [DawuViewAsSkill](../src/package/fire.cpp#L1687) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DiangongCard` | 1 | 1 | [Diangong](../src/package/inovation.cpp#L1229) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DieyinCard` | 1 | 1 | [Dieyin](../src/package/mobile.cpp#L4148) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DimengCard` | 1 | 1 | [Dimeng](../src/package/thicket.cpp#L848) | AI 包裝 [lua/ai/isolated/yjcm2015-ai.lua:278](../lua/ai/isolated/yjcm2015-ai.lua#L278) | [lua/ai/original-hegemony/heg-standard-wu-ai.lua:1867](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L1867)、[lua/ai/yjcm2015-ai.lua:172](../lua/ai/yjcm2015-ai.lua#L172) | 需覆寫（技能牌分支） |
| `DingpanCard` | 1 | 1 | [DingpanVS](../src/package/ol.cpp#L10637) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DingpinCard` | 1 | 1 | [Dingpin](../src/package/yjcm2014.cpp#L51) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Dismantlement` | 0 | 1 | [Shujian](../src/package/yjcm2022.cpp#L1199) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `DuanfaCard` | 1 | 1 | [Duanfa](../src/package/ol.cpp#L19641) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Duel` | 5 | 6 | [ShuangxiongViewAsSkill](../src/package/fire.cpp#L445)、[IkQiyuViewAs](../src/package/ikai-moku.cpp#L993)、[Xiedou](../src/package/inovation.cpp#L2886)、[MobileShuangxiongVS](../src/package/mobile-strengthen.cpp#L672)、[ThKuangqiViewAs](../src/package/touhou-tsuki.cpp#L423)、[Baoxivs](../src/package/mobile.cpp#L8095) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄）（ShuangxiongViewAsSkill、IkQiyuViewAs、MobileShuangxiongVS、ThKuangqiViewAs、Baoxivs）；需覆寫（技能牌分支）（Xiedou） |
| `DuliangCard` | 1 | 1 | [DuliangViewAsSkill](../src/package/yczh2016.cpp#L623) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DummyCard` | 8 | 8 | [HZhengbiGive](../src/package/h-power.cpp#L852)、[HKeshouViewAsSkill](../src/package/h-power.cpp#L2227)、[HJushouSelect](../src/package/h-standard-wei-generals.cpp#L320)、[MTWeiqieVS](../src/package/maotu.cpp#L881)、[MTGuquVS](../src/package/maotu.cpp#L2255)、[MTLunhuanVS](../src/package/maotu.cpp#L2412)、[MTJiyeVS](../src/package/maotu.cpp#L2555)、[ThShushuViewAs](../src/package/touhou-sp.cpp#L1251) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DuoshiAE` | 1 | 1 | [HDuoshi](../src/package/h-standard-wu-generals.cpp#L272) | — | [lua/ai/hegemony-ai.lua:193](../lua/ai/hegemony-ai.lua#L193) ×2、[lua/ai/isolated/hegemony-ai.lua:584](../lua/ai/isolated/hegemony-ai.lua#L584) ×2 | 此路徑不寫此鍵（實際為 AwaitExhausted） |
| `DuwuCard` | 1 | 1 | [DuwuViewAsSkill](../src/package/sp.cpp#L5655) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `DuyiCard` | 1 | 1 | [DuyiViewAs](../src/package/assassins.cpp#L868) | — | [lua/ai/standard_cards-ai.lua:439](../lua/ai/standard_cards-ai.lua#L439) | 需覆寫（技能牌分支） |
| `ExtraCollateralCard` | 0 | 1 | [MobileQiaoshuiViewAsSkill](../src/package/mobile-strengthen.cpp#L3777) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FangquanCard` | 1 | 1 | [FangquanViewAsSkill](../src/package/mountain.cpp#L1446) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FangtongCard` | 1 | 1 | [FangtongVS](../src/package/mobile.cpp#L11032) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FanjianCard` | 1 | 1 | [Fanjian](../src/package/standard-generals.cpp#L3096) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FazhuCard` | 1 | 1 | [Fazhuvs](../src/package/yjcm2023.cpp#L1031) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FeijunCard` | 1 | 1 | [Feijun](../src/package/yin.cpp#L247) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FeiyangCard` | 1 | 1 | [FeiyangVS](../src/package/doudizhu.cpp#L243) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FenweiCard` | 1 | 1 | [FenweiViewAsSkill](../src/package/standard-generals.cpp#L3293) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FenxunCard` | 1 | 1 | [Fenxun](../src/package/sp.cpp#L3468) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FireAttack` | 3 | 3 | [Huoji](../src/package/fire.cpp#L713)、[JianjieHuoji](../src/package/ol.cpp#L18568)、[ThYanlunViewAs](../src/package/touhou-kaze.cpp#L2303) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `FireSlash` | 1 | 2 | [FanVSSkill](../src/package/maneuvering.cpp#L140)、[Longhun](../src/package/mountain.cpp#L2521) | 殺次數 [src/core/player.cpp:2260](../src/core/player.cpp#L2260)；基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715) | — | 不需（按實際普通牌記錄） |
| `FujueCard` | 1 | 1 | [Fujue](../src/package/yjcm2023.cpp#L176) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FuluanCard` | 1 | 1 | [Fuluan](../src/package/bgm.cpp#L2657) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FumanCard` | 1 | 1 | [FumanVS](../src/package/mobile.cpp#L9352) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `FuzuoCard` | 1 | 1 | [FuzuoViewAsSkill](../src/package/wisdom.cpp#L710) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GanluCard` | 1 | 1 | [Ganlu](../src/package/yjcm.cpp#L1042) | — | [lua/ai/standard_cards-ai.lua:1023](../lua/ai/standard_cards-ai.lua#L1023) | 需覆寫（技能牌分支） |
| `GodSalvation` | 1 | 1 | [YaojingVS](../src/package/hayate.cpp#L581) | 事件 [src/package/hayate.cpp:538](../src/package/hayate.cpp#L538) | — | 不需（按實際普通牌記錄） |
| `GongqiCard` | 1 | 1 | [Gongqi](../src/package/yjcm2012.cpp#L905) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GongqiaoCard` | 1 | 1 | [GongqiaoVs](../src/package/yjcm2023.cpp#L336) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GongxinCard` | 1 | 1 | [Gongxin](../src/package/wind.cpp#L2526) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GreatYeyanCard` | 0 | 1 | [Yeyan](../src/package/fire.cpp#L1083) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GuihanCard` | 1 | 1 | [Guihan](../src/package/yitian.cpp#L1176) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GuolunCard` | 1 | 1 | [Guolun](../src/package/ol.cpp#L5401) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `GuoseCard` | 1 | 1 | [GuoseViewAsSkill](../src/package/standard-generals.cpp#L3591) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HBiaozhaoCard` | 1 | 1 | [HBiaozhao](../src/package/h-mol.cpp#L3128) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HBoyanCard` | 1 | 1 | [HBoyanViewAsSkill](../src/package/h-newsgs.cpp#L1060) | — | [lua/ai/isolated/hegemony-ai.lua:7890](../lua/ai/isolated/hegemony-ai.lua#L7890)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:390](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L390) | 需覆寫（技能牌分支） |
| `HBoyanZonghengCard` | 1 | 1 | [HBoyanZongheng](../src/package/h-newsgs.cpp#L1142) | — | [lua/ai/isolated/hegemony-ai.lua:7948](../lua/ai/isolated/hegemony-ai.lua#L7948)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:444](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L444) | 需覆寫（技能牌分支） |
| `HCareermanCard` | 0 | 1 | [HRuleReward](../src/package/h-rule-cards.cpp#L91) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HCompanionCard` | 0 | 1 | [HRuleReward](../src/package/h-rule-cards.cpp#L91) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HCunsiCard` | 1 | 1 | [HCunsi](../src/package/h-momentum.cpp#L268) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HDaoshuCard` | 1 | 1 | [HDaoshu](../src/package/h-newsgs.cpp#L1500) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:14357](../lua/ai/isolated/hegemony-ai.lua#L14357) | [lua/ai/original-hegemony/heg-newsgs-ai.lua:32](../lua/ai/original-hegemony/heg-newsgs-ai.lua#L32) | 需覆寫（技能牌分支） |
| `HDuanxieCard` | 1 | 1 | [HDuanxie](../src/package/h-momentum.cpp#L601) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:6604](../lua/ai/isolated/hegemony-ai.lua#L6604) | [lua/ai/isolated/hegemony-ai.lua:23800](../lua/ai/isolated/hegemony-ai.lua#L23800)、[lua/ai/original-hegemony/heg-maneuvering-ai.lua:519](../lua/ai/original-hegemony/heg-maneuvering-ai.lua#L519)、[lua/ai/original-hegemony/heg-momentum-ai.lua:203](../lua/ai/original-hegemony/heg-momentum-ai.lua#L203) | 需覆寫（技能牌分支） |
| `HDuwuCard` | 1 | 1 | [HDuwuViewAsSkill](../src/package/h-lord-ex.cpp#L3357) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HFenglveCard` | 1 | 1 | [HFenglveViewAsSkill](../src/package/h-newsgs.cpp#L2437) | — | [lua/ai/isolated/hegemony-ai.lua:8135](../lua/ai/isolated/hegemony-ai.lua#L8135)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:626](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L626) | 需覆寫（技能牌分支） |
| `HFenglveZonghengCard` | 1 | 1 | [HFenglveZongheng](../src/package/h-newsgs.cpp#L2537) | — | [lua/ai/isolated/hegemony-ai.lua:8290](../lua/ai/isolated/hegemony-ai.lua#L8290)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:779](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L779) | 需覆寫（技能牌分支） |
| `HFirstShowCard` | 0 | 1 | [HRuleReward](../src/package/h-rule-cards.cpp#L91) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HFlameMapCard` | 1 | 1 | [HFlameMapVS](../src/package/h-transformation.cpp#L2388) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:10572](../lua/ai/isolated/hegemony-ai.lua#L10572) | [lua/ai/original-hegemony/heg-transformation-ai.lua:1903](../lua/ai/original-hegemony/heg-transformation-ai.lua#L1903) | 需覆寫（技能牌分支） |
| `HGanluCard` | 1 | 1 | [HGanlu](../src/package/h-power.cpp#L2092) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:12206](../lua/ai/isolated/hegemony-ai.lua#L12206) | [lua/ai/original-hegemony/heg-power-ai.lua:1060](../lua/ai/original-hegemony/heg-power-ai.lua#L1060) | 需覆寫（技能牌分支） |
| `HHalfMaxHpCard` | 0 | 1 | [HRuleReward](../src/package/h-rule-cards.cpp#L91) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HHaoshiFlamemapCard` | 1 | 1 | [HHaoshiFlamemapGiveVS](../src/package/h-transformation.cpp#L2767) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HHongyuanCard` | 1 | 1 | [HHongyuanViewAsSkill](../src/package/h-mol.cpp#L746) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:15461](../lua/ai/isolated/hegemony-ai.lua#L15461) | [lua/ai/original-hegemony/heg-overseas-ai.lua:373](../lua/ai/original-hegemony/heg-overseas-ai.lua#L373) | 需覆寫（技能牌分支） |
| `HHuaiyiCard` | 1 | 1 | [HHuaiyi](../src/package/h-lord-ex.cpp#L4097) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:18394](../lua/ai/isolated/hegemony-ai.lua#L18394) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:1669](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L1669) | 需覆寫（技能牌分支） |
| `HHuibianCard` | 1 | 1 | [HHuibian](../src/package/h-power.cpp#L3051) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:12756](../lua/ai/isolated/hegemony-ai.lua#L12756) | [lua/ai/original-hegemony/heg-power-ai.lua:1588](../lua/ai/original-hegemony/heg-power-ai.lua#L1588) | 需覆寫（技能牌分支） |
| `HHuoqiCard` | 1 | 1 | [HHuoqi](../src/package/h-newsgs.cpp#L2095) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:14797](../lua/ai/isolated/hegemony-ai.lua#L14797) | [lua/ai/original-hegemony/heg-newsgs-ai.lua:469](../lua/ai/original-hegemony/heg-newsgs-ai.lua#L469) | 需覆寫（技能牌分支） |
| `HHuoshuiCard` | 1 | 1 | [HHuoshuiVS](../src/package/h-standard-qun-generals.cpp#L574) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HImperialEdictAttachCard` | 1 | 1 | [HImperialEdictAttach](../src/package/h-lord-ex.cpp#L2442) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:19093](../lua/ai/isolated/hegemony-ai.lua#L19093) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:2489](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L2489) | 需覆寫（技能牌分支） |
| `HImperialEdictTrickCard` | 1 | 1 | [HImperialEdictTrick](../src/package/h-lord-ex.cpp#L2375) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:19063](../lua/ai/isolated/hegemony-ai.lua#L19063) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:2461](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L2461) | 需覆寫（技能牌分支） |
| `HJianglveCard` | 1 | 1 | [HJianglve](../src/package/h-power.cpp#L1212) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HJianguoCard` | 1 | 1 | [HJianguo](../src/package/h-newsgs.cpp#L3493) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HJiansuCard` | 1 | 1 | [HJiansuViewAsSkill](../src/package/h-mol.cpp#L1697) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HJianyanCard` | 1 | 1 | [HJianyan](../src/package/h-lord-ex.cpp#L5020) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HJieyueCard` | 1 | 1 | [HJieyueViewAsSkill](../src/package/h-power.cpp#L1047) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HJinfaCard` | 1 | 1 | [HJinfa](../src/package/h-lord-ex.cpp#L3943) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:18618](../lua/ai/isolated/hegemony-ai.lua#L18618) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:1887](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L1887) | 需覆寫（技能牌分支） |
| `HJingheCard` | 1 | 1 | [HJingheViewAsSkill](../src/package/h-newsgs.cpp#L1876) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:14588](../lua/ai/isolated/hegemony-ai.lua#L14588) | [lua/ai/original-hegemony/heg-newsgs-ai.lua:263](../lua/ai/original-hegemony/heg-newsgs-ai.lua#L263) | 需覆寫（技能牌分支） |
| `HJujianCard` | 1 | 1 | [HJujianViewAsSkill](../src/package/h-lord-ex.cpp#L5093) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HKanjiCard` | 1 | 1 | [HKanji](../src/package/h-mol.cpp#L3489) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HKurouCard` | 1 | 1 | [HKurou](../src/package/h-standard-wu-generals.cpp#L283) | — | [lua/ai/isolated/hegemony-ai.lua:25633](../lua/ai/isolated/hegemony-ai.lua#L25633)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:436](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L436) | 需覆寫（技能牌分支） |
| `HLianziCard` | 1 | 1 | [HLianzi](../src/package/h-transformation.cpp#L2177) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:10525](../lua/ai/isolated/hegemony-ai.lua#L10525) | [lua/ai/original-hegemony/heg-transformation-ai.lua:1854](../lua/ai/original-hegemony/heg-transformation-ai.lua#L1854) | 需覆寫（技能牌分支） |
| `HLureTiger` | 1 | 1 | [HDiaoguiViewAsSkill](../src/package/h-lord-ex.cpp#L1940) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 此路徑不寫此鍵（實際為 LureTiger） |
| `HMingfaCard` | 1 | 1 | [HMingfaViewAsSkill](../src/package/h-newsgs.cpp#L3090) | — | [lua/ai/isolated/hegemony-ai.lua:8508](../lua/ai/isolated/hegemony-ai.lua#L8508)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:997](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L997) | 需覆寫（技能牌分支） |
| `HMingfaZonghengCard` | 1 | 1 | [HMingfaZongheng](../src/package/h-newsgs.cpp#L3230) | — | [lua/ai/isolated/hegemony-ai.lua:8582](../lua/ai/isolated/hegemony-ai.lua#L8582)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:1067](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L1067) | 需覆寫（技能牌分支） |
| `HPaiyiCard` | 1 | 1 | [HPaiyi](../src/package/h-lord-ex.cpp#L1628) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:17745](../lua/ai/isolated/hegemony-ai.lua#L17745) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:1035](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L1035) | 需覆寫（技能牌分支） |
| `HQiangxiCard` | 1 | 1 | [HQiangxi](../src/package/h-standard-wei-generals.cpp#L386) | — | [lua/ai/isolated/hegemony-ai.lua:3719](../lua/ai/isolated/hegemony-ai.lua#L3719)、[lua/ai/original-hegemony/heg-common-ai.lua:3950](../lua/ai/original-hegemony/heg-common-ai.lua#L3950)、[lua/ai/original-hegemony/heg-standard-wei-ai.lua:1295](../lua/ai/original-hegemony/heg-standard-wei-ai.lua#L1295) | 需覆寫（技能牌分支） |
| `HQiceCard` | 1 | 1 | [HQice](../src/package/h-transformation.cpp#L189) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:9130](../lua/ai/isolated/hegemony-ai.lua#L9130) | [lua/ai/original-hegemony/heg-transformation-ai.lua:29](../lua/ai/original-hegemony/heg-transformation-ai.lua#L29) | 需覆寫（宣告代理，預設取宣告牌類） |
| `HQingchengCard` | 1 | 1 | [HQingcheng](../src/package/h-standard-qun-generals.cpp#L637) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HQingyinCard` | 1 | 1 | [HQingyin](../src/package/h-lord-ex.cpp#L4439) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HQuanjianCard` | 1 | 1 | [HQuanjian](../src/package/h-newsgs.cpp#L3616) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HQuanjinCard` | 1 | 1 | [HQuanjin](../src/package/h-lord-ex.cpp#L1741) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:17254](../lua/ai/isolated/hegemony-ai.lua#L17254) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:501](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L501) | 需覆寫（技能牌分支） |
| `HSanyaoCard` | 1 | 1 | [HSanyao](../src/package/h-transformation.cpp#L1616) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:10105](../lua/ai/isolated/hegemony-ai.lua#L10105) | [lua/ai/original-hegemony/heg-transformation-ai.lua:1320](../lua/ai/original-hegemony/heg-transformation-ai.lua#L1320) | 需覆寫（技能牌分支） |
| `HShangyiCard` | 1 | 1 | [HShangyi](../src/package/h-formation.cpp#L659) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HThreatenEmperor` | 1 | 1 | [HFengying](../src/package/h-power.cpp#L941) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 此路徑不寫此鍵（實際為 ThreatenEmperor） |
| `HTribladeSkillCard` | 1 | 1 | [HTribladeSkillVS](../src/package/h-standard-equips.cpp#L92) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HWeidiCard` | 1 | 1 | [HWeidi](../src/package/h-power.cpp#L2655) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:12605](../lua/ai/isolated/hegemony-ai.lua#L12605) | [lua/ai/original-hegemony/heg-power-ai.lua:1440](../lua/ai/original-hegemony/heg-power-ai.lua#L1440) | 需覆寫（技能牌分支） |
| `HWeimengCard` | 1 | 1 | [HWeimengViewAsSkill](../src/package/h-newsgs.cpp#L1267) | — | [lua/ai/isolated/hegemony-ai.lua:7981](../lua/ai/isolated/hegemony-ai.lua#L7981)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:479](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L479) | 需覆寫（技能牌分支） |
| `HWeimengZonghengCard` | 1 | 1 | [HWeimengZongheng](../src/package/h-newsgs.cpp#L1365) | — | [lua/ai/isolated/hegemony-ai.lua:8093](../lua/ai/isolated/hegemony-ai.lua#L8093)、[lua/ai/original-hegemony/heg-manoeuvre-ai.lua:582](../lua/ai/original-hegemony/heg-manoeuvre-ai.lua#L582) | 需覆寫（技能牌分支） |
| `HWendaoCard` | 1 | 1 | [HWendao](../src/package/h-momentum.cpp#L1068) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:6684](../lua/ai/isolated/hegemony-ai.lua#L6684) | [lua/ai/original-hegemony/heg-momentum-ai.lua:353](../lua/ai/original-hegemony/heg-momentum-ai.lua#L353) | 需覆寫（技能牌分支） |
| `HXianshouCard` | 1 | 1 | [HXianshou](../src/package/h-newsgs.cpp#L2188) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:14844](../lua/ai/isolated/hegemony-ai.lua#L14844) | [lua/ai/original-hegemony/heg-newsgs-ai.lua:516](../lua/ai/original-hegemony/heg-newsgs-ai.lua#L516) | 需覆寫（技能牌分支） |
| `HXiongsuanCard` | 1 | 1 | [HXiongsuan](../src/package/h-transformation.cpp#L598) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HXuanhuoAttachCard` | 1 | 1 | [HXuanhuoAttachVS](../src/package/h-power.cpp#L1554) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:11472](../lua/ai/isolated/hegemony-ai.lua#L11472)、[lua/ai/isolated/hegemony-ai.lua:11701](../lua/ai/isolated/hegemony-ai.lua#L11701) | [lua/ai/original-hegemony/heg-power-ai.lua:317](../lua/ai/original-hegemony/heg-power-ai.lua#L317)、[lua/ai/original-hegemony/heg-power-ai.lua:556](../lua/ai/original-hegemony/heg-power-ai.lua#L556) | 需覆寫（技能牌分支） |
| `HYiguiCard` | 1 | 1 | [HYiguiViewAsSkill](../src/package/h-transformation.cpp#L1269) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HYongjinCard` | 1 | 1 | [HYongjin](../src/package/h-transformation.cpp#L1888) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HZaoyunCard` | 1 | 1 | [HZaoyunViewAsSkill](../src/package/h-lord-ex.cpp#L1828) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:17433](../lua/ai/isolated/hegemony-ai.lua#L17433) | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:673](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L673) | 需覆寫（技能牌分支） |
| `HZhengbiCard` | 1 | 1 | [HZhengbiViewAsSkill](../src/package/h-power.cpp#L719) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HZhihengCard` | 1 | 1 | [HZhiheng](../src/package/h-standard-wu-generals.cpp#L147) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:7303](../lua/ai/isolated/hegemony-ai.lua#L7303) | [lua/ai/isolated/hegemony-ai.lua:3731](../lua/ai/isolated/hegemony-ai.lua#L3731)、[lua/ai/original-hegemony/heg-common-ai.lua:3963](../lua/ai/original-hegemony/heg-common-ai.lua#L3963) | 需覆寫（技能牌分支） |
| `HZhihengLPCard` | 1 | 1 | [HLuminousPearlSkill](../src/package/h-transformation.cpp#L3174) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:10970](../lua/ai/isolated/hegemony-ai.lua#L10970) | [lua/ai/original-hegemony/heg-transformation-ai.lua:2320](../lua/ai/original-hegemony/heg-transformation-ai.lua#L2320) | 需覆寫（技能牌分支） |
| `HZhuangrongCard` | 1 | 1 | [HZhuangrongViewAsSkill](../src/package/h-newsgs.cpp#L2913) | AI 包裝 [lua/ai/isolated/hegemony-ai.lua:15025](../lua/ai/isolated/hegemony-ai.lua#L15025) | [lua/ai/original-hegemony/heg-newsgs-ai.lua:721](../lua/ai/original-hegemony/heg-newsgs-ai.lua#L721) | 需覆寫（技能牌分支） |
| `HantongCard` | 1 | 1 | [HantongViewAsSkill](../src/package/bgm.cpp#L2828) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HaoshiCard` | 1 | 1 | [HaoshiViewAsSkill](../src/package/thicket.cpp#L576) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HongyuanCard` | 1 | 1 | [HongyuanViewAsSkill](../src/package/special3v3.cpp#L48) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HouyuanCard` | 1 | 1 | [Houyuan](../src/package/wisdom.cpp#L307) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuairouCard` | 1 | 1 | [Huairou](../src/package/lei.cpp#L662) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuaiyiCard` | 0 | 1 | [Huaiyi](../src/package/yjcm2015.cpp#L424) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuaiyiSnatchCard` | 0 | 1 | [Huaiyi](../src/package/yjcm2015.cpp#L424) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuangenCard` | 1 | 1 | [HuangenViewAsSkill](../src/package/bgm.cpp#L2721) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuangtianCard` | 1 | 1 | [HuangtianViewAsSkill](../src/package/wind.cpp#L538) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuiminCard` | 1 | 1 | [HuiminVS](../src/package/yczh2017.cpp#L1625) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `HuishengCard` | 1 | 1 | [HuishengVS](../src/package/yczh2016.cpp#L976) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IfBaqiCard` | 0 | 1 | [IfBaqiViewAs](../src/package/dream.cpp#L2935) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IfJilveCard` | 1 | 1 | [IfJilveViewAs](../src/package/dream.cpp#L3673) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IfPiyongCard` | 1 | 1 | [IfPiyong](../src/package/dream.cpp#L518) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IfShijiCard` | 1 | 1 | [IfShiji](../src/package/dream.cpp#L1210) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkAoxueCard` | 1 | 1 | [IkAoxue](../src/package/ikai-sui.cpp#L1580) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkBinglingCard` | 1 | 1 | [IkBingling](../src/package/ikai-sui.cpp#L2526) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkCaiyinCard` | 1 | 1 | [IkCaiyin](../src/package/ikai-sui.cpp#L2892) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkCangliuCard` | 1 | 1 | [IkCangliu](../src/package/ikai-sui.cpp#L4179) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkDaoleiCard` | 1 | 1 | [IkDaolei](../src/package/ikai-ka.cpp#L5146) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkDengpoCard` | 1 | 1 | [IkDengpo](../src/package/ikai-ka.cpp#L1491) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkDongzhaoCard` | 1 | 1 | [IkDongzhao](../src/package/ikai-ka.cpp#L871) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkDuanmengCard` | 1 | 1 | [IkDuanmeng](../src/package/ikai-sui.cpp#L557) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkDuanniCard` | 1 | 1 | [IkDuanni](../src/package/ikai-ka.cpp#L2076) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkFenxunCard` | 1 | 1 | [IkFenxun](../src/package/ikai-sui.cpp#L2097) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuanghunCard` | 1 | 1 | [IkHuanghun](../src/package/ikai-moku.cpp#L134) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuangpoCard` | 1 | 1 | [IkHuangpo](../src/package/ikai-sui.cpp#L2602) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuangshiCard` | 1 | 1 | [IkHuangshiViewAs](../src/package/ikai-ka.cpp#L706) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuisuoCard` | 1 | 1 | [IkHuisuo](../src/package/ikai-sui.cpp#L4117) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHunkaoCard` | 1 | 1 | [IkHunkao](../src/package/ikai-ka.cpp#L489) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuyinCard` | 1 | 1 | [IkHuyin](../src/package/ikai-sui.cpp#L1128) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkHuzhanCard` | 1 | 1 | [IkHuzhan](../src/package/ikai-sui.cpp#L3011) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkJilunCard` | 1 | 1 | [IkJilun](../src/package/ikai-ka.cpp#L221) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkJimuCard` | 1 | 1 | [IkJimu](../src/package/ikai-ka.cpp#L1327) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkJuechongCard` | 1 | 1 | [IkJuechongViewAs](../src/package/ikai-sui.cpp#L182) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkJunanCard` | 1 | 1 | [IkJunan](../src/package/ikai-kin.cpp#L645) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkLihunCard` | 1 | 1 | [IkLihun](../src/package/ikai-ka.cpp#L3479) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkLingchaCard` | 1 | 1 | [IkLingcha](../src/package/ikai-ka.cpp#L1936) | 未見專用讀者 | — | 此路徑不寫此鍵（產生宣告普通牌） |
| `IkLinghuiCard` | 1 | 1 | [IkLinghui](../src/package/ikai-ka.cpp#L2721) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkManwuCard` | 1 | 1 | [IkManwu](../src/package/ikai-ka.cpp#L3920) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkMingwangCard` | 1 | 1 | [IkMingwang](../src/package/ikai-ka.cpp#L2609) | 未見專用讀者 | — | 此路徑不寫此鍵（實際為 LureTiger） |
| `IkMoqiCard` | 1 | 1 | [IkMoqiViewAs](../src/package/ikai-sui.cpp#L353) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkQiansheCard` | 1 | 1 | [IkQianshe](../src/package/ikai-ka.cpp#L5065) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkQixinCard` | 1 | 1 | [IkQixin](../src/package/ikai-sui.cpp#L925) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkSizhuoCard` | 1 | 1 | [IkSizhuo](../src/package/ikai-kin.cpp#L607) | 未見專用讀者 | — | 此路徑不寫此鍵（實際為 Collateral） |
| `IkSuyiCard` | 1 | 1 | [IkSuyi](../src/package/ikai-ka.cpp#L4972) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkTianbeiCard` | 1 | 1 | [IkTianbei](../src/package/ikai-sui.cpp#L439) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkTiaoxinCard` | 1 | 1 | [IkTiaoxin](../src/package/ikai-moku.cpp#L187) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkWudiCard` | 1 | 1 | [IkWudi](../src/package/ikai-do.cpp#L1152) | 未見專用讀者 | — | 此路徑不寫此鍵（實際為 Duel） |
| `IkXiaowuCard` | 1 | 1 | [IkXiaowu](../src/package/ikai-ka.cpp#L3079) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkXinbanCard` | 1 | 1 | [IkXinban](../src/package/ikai-sui.cpp#L1043) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkXingyuCard` | 1 | 1 | [IkXingyu](../src/package/ikai-do.cpp#L408) | — | [lua/ai/ikai-do-ai.lua:543](../lua/ai/ikai-do-ai.lua#L543) | 需覆寫（技能牌分支） |
| `IkXuzhaoCard` | 1 | 1 | [IkXuzhao](../src/package/ikai-moku.cpp#L869) | 未見專用讀者 | — | 此路徑不寫此鍵（實際為 LureTiger） |
| `IkYaoyinCard` | 1 | 1 | [IkYaoyin](../src/package/ikai-sui.cpp#L2390) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkYihuoCard` | 1 | 1 | [IkYihuoViewAs](../src/package/ikai-moku.cpp#L439) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkYuanheCard` | 1 | 1 | [IkYuanhe](../src/package/ikai-do.cpp#L1022) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkYuanjieCard` | 1 | 1 | [IkYuanjie](../src/package/ikai-moku.cpp#L691) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkYujiCard` | 1 | 1 | [IkYujiGive](../src/package/ikai-moku.cpp#L1155) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkZhangeCard` | 1 | 1 | [IkZhange](../src/package/ikai-sui.cpp#L3208) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `IkZhijuCard` | 1 | 1 | [IkZhiju](../src/package/ikai-ka.cpp#L51) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Indulgence` | 2 | 5 | [NosGuose](../src/package/standard-generals.cpp#L5567)、[ThXueyi](../src/package/touhou-tsuki.cpp#L347)、[HZhenxiTrick](../src/package/h-mol.cpp#L1497)、[FiveLinesVS](../src/package/joy.cpp#L578)、[Limu](../src/package/mobile.cpp#L10673) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄）（NosGuose、ThXueyi、HZhenxiTrick、FiveLinesVS）；代理分支需覆寫；另有技能效果使用實體錦囊（Limu） |
| `InovationZhurenCard` | 1 | 1 | [InovationZhuren](../src/package/inovation.cpp#L1051) | — | [lua/ai/inovation-ai.lua:165](../lua/ai/inovation-ai.lua#L165)、[lua/ai/isolated/inovation-ai.lua:775](../lua/ai/isolated/inovation-ai.lua#L775) | 需覆寫（技能牌分支） |
| `IronChain` | 2 | 2 | [Lianhuan](../src/package/fire.cpp#L607)、[JianjieLianhuan](../src/package/ol.cpp#L18606) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `JGHanjunCard` | 1 | 1 | [JGHanjun](../src/package/jiange-defense.cpp#L868) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JGJiaoxieCard` | 1 | 1 | [JGJiaoxie](../src/package/jiange-defense.cpp#L434) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JianjiCard` | 0 | 1 | [Jianji](../src/package/ol.cpp#L21230) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JianliCard` | 1 | 1 | [Jianli](../src/package/tenyear2.cpp#L33750) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JianshuCard` | 1 | 1 | [Jianshu](../src/package/ol.cpp#L6301) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JianyanCard` | 1 | 1 | [Jianyan](../src/package/standard-generals.cpp#L2776) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiaohaoCard` | 1 | 1 | [Jiaohao](../src/package/tenyear.cpp#L6405) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiaozhaoCard` | 1 | 1 | [JiaozhaoVS](../src/package/yczh2016.cpp#L198) | 計數 [src/package/tenyear-strengthen.cpp:7900](../src/package/tenyear-strengthen.cpp#L7900)、[src/package/tenyear-strengthen.cpp:7903](../src/package/tenyear-strengthen.cpp#L7903) | — | 需覆寫（技能牌分支） |
| `JiefanCard` | 1 | 1 | [Jiefan](../src/package/yjcm2012.cpp#L1111) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JieyinCard` | 1 | 2 | [Jieyin](../src/package/standard-generals.cpp#L3993)、[FiveLinesVS](../src/package/joy.cpp#L578) | — | [lua/ai/isolated/hegemony-ai.lua:24113](../lua/ai/isolated/hegemony-ai.lua#L24113)、[lua/ai/isolated/hegemony-ai.lua:25651](../lua/ai/isolated/hegemony-ai.lua#L25651)、[lua/ai/original-hegemony/heg-common-ai.lua:4049](../lua/ai/original-hegemony/heg-common-ai.lua#L4049)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:454](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L454)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:1033](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L1033)、[lua/ai/original-hegemony/heg-standard_cards-ai.lua:1047](../lua/ai/original-hegemony/heg-standard_cards-ai.lua#L1047) | 需覆寫（技能牌分支） |
| `JieyueCard` | 0 | 1 | [JieyueVS](../src/package/yjcm.cpp#L2083) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiguanCard` | 1 | 1 | [JiguanVS](../src/package/inovation.cpp#L4247) | — | [lua/ai/inovation-ai.lua:1002](../lua/ai/inovation-ai.lua#L1002)、[lua/ai/isolated/inovation-ai.lua:783](../lua/ai/isolated/inovation-ai.lua#L783) | 需覆寫（技能牌分支） |
| `JijieCard` | 1 | 1 | [Jijie](../src/package/tenyear2.cpp#L17432) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JijingCard` | 1 | 1 | [JijingVS](../src/package/tenyear2.cpp#L1766) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JilveCard` | 1 | 1 | [JilveViewAsSkill](../src/package/mountain.cpp#L2131) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinBolanSkillCard` | 1 | 1 | [JinBolanSkill](../src/package/olwenwu.cpp#L4275) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinChongxinCard` | 1 | 1 | [JinChongxin](../src/package/ol.cpp#L13756) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinChoufaCard` | 1 | 1 | [JinChoufaVS](../src/package/olwenwu.cpp#L3010) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinJianheCard` | 1 | 1 | [JinJianhe](../src/package/ol.cpp#L14256) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinRuilveGiveCard` | 1 | 1 | [JinRuilveGive](../src/package/olwenwu.cpp#L2180) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinSanchenCard` | 1 | 1 | [JinSanchenVS](../src/package/olwenwu.cpp#L3379) | 事件 [src/package/olwenwu.cpp:3478](../src/package/olwenwu.cpp#L3478)、[src/package/olwenwu.cpp:3485](../src/package/olwenwu.cpp#L3485) | — | 需覆寫（技能牌分支） |
| `JinShiduCard` | 1 | 1 | [JinShidu](../src/package/olwenwu.cpp#L1768) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinXiongzhiCard` | 0 | 1 | [JinXiongzhi](../src/package/olwenwu.cpp#L176) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinXuanbeiCard` | 1 | 1 | [JinXuanbeiVS](../src/package/olwenwu.cpp#L5005) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinYanxiCard` | 1 | 1 | [JinYanxiVS](../src/package/olwenwu.cpp#L3336) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinYingshiCard` | 1 | 1 | [JinYingshi](../src/package/olwenwu.cpp#L122) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinchuCard` | 1 | 1 | [Jinchuvs](../src/package/mobile.cpp#L4222) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JinglveCard` | 1 | 1 | [JinglveVS](../src/package/mobile.cpp#L556) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JingubangCard` | 1 | 1 | [JingubangVs](../src/package/doudizhu.cpp#L559) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Jink` | 2 | 14 | [KOFQingguo](../src/package/special1v1.cpp#L177)、[Qingguo](../src/package/standard-generals.cpp#L1365)、[HLongdanXH](../src/package/h-power.cpp#L1838)、[MeleePeach](../src/package/meleemode.cpp#L171)、[JibingVS](../src/package/mobile.cpp#L14017)、[Zhujin](../src/package/mobile.cpp#L19119)、[Longhun](../src/package/mountain.cpp#L2521)、[Chixin](../src/package/ol.cpp#L5026)、[Weijing](../src/package/ol.cpp#L19242)、[JinCaiwangVS](../src/package/olwenwu.cpp#L887)、[JinXianwan](../src/package/olwenwu.cpp#L5163)、[FanghunViewAsSkill](../src/package/sp.cpp#L1873)、[Longdan](../src/package/standard-generals.cpp#L2164)、[JieyueVS](../src/package/yjcm.cpp#L2083) | 基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715)；事件 [src/package/doudizhu.cpp:3158](../src/package/doudizhu.cpp#L3158) | — | 不需（按實際普通牌記錄） |
| `JinlanCard` | 1 | 1 | [Jinlan](../src/package/ol.cpp#L23275) | — | [lua/ai/huodong-ai.lua:298](../lua/ai/huodong-ai.lua#L298) | 需覆寫（技能牌分支） |
| `JiqiaoCard` | 1 | 1 | [JiqiaoVS](../src/package/ol.cpp#L4458) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JisheCard` | 0 | 1 | [JisheVS](../src/package/yczh2016.cpp#L1221) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JisheDrawCard` | 0 | 1 | [JisheVS](../src/package/yczh2016.cpp#L1221) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiuzhuCard` | 1 | 1 | [Jiuzhu](../src/package/special3v3.cpp#L492) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiwuCard` | 1 | 1 | [Jiwu](../src/package/boss.cpp#L844) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JiyuCard` | 1 | 1 | [Jiyu](../src/package/yczh2016.cpp#L509) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JizhanCard` | 1 | 1 | [Jizhanshiz](../src/package/inovation.cpp#L2666) | — | [lua/ai/inovation-ai.lua:571](../lua/ai/inovation-ai.lua#L571)、[lua/ai/isolated/inovation-ai.lua:98](../lua/ai/isolated/inovation-ai.lua#L98) | 需覆寫（技能牌分支） |
| `JuaoCard` | 1 | 1 | [JuaoViewAsSkill](../src/package/wisdom.cpp#L54) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JuejiCard` | 1 | 1 | [JuejiViewAsSkill](../src/package/yitian.cpp#L474) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JuesiCard` | 1 | 1 | [Juesi](../src/package/ol.cpp#L6123) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JueyanCard` | 1 | 1 | [Jueyan](../src/package/lei.cpp#L518) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JujianCard` | 1 | 1 | [JujianViewAsSkill](../src/package/yjcm.cpp#L302) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JunweiCard` | 1 | 1 | [JunweiVS](../src/package/bgm.cpp#L1743) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `JunxingCard` | 1 | 1 | [Junxing](../src/package/yjcm2013.cpp#L222) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KaijiCard` | 1 | 1 | [Kaiji](../src/package/tenyear2.cpp#L29138) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KeyTrick` | 2 | 2 | [GuangyuViewAsSkill](../src/package/inovation.cpp#L550)、[YoujiaoViewAsSkill](../src/package/inovation.cpp#L2175) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `KuangbiCard` | 1 | 1 | [KuangbiVS](../src/package/yczh2016.cpp#L1082) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KuangfengCard` | 1 | 1 | [KuangfengViewAsSkill](../src/package/fire.cpp#L1507) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KuangxiCard` | 1 | 1 | [KuangxiViewAsSkill](../src/package/godlailailai.cpp#L1259) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KuijiCard` | 1 | 1 | [KuijiVS](../src/package/happy2v2.cpp#L134) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KuizhuCard` | 0 | 1 | [KuizhuViewAsSkill](../src/package/yin.cpp#L538) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `KurouCard` | 1 | 1 | [Kurou](../src/package/standard-generals.cpp#L3430) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LexueCard` | 1 | 1 | [Lexue](../src/package/yitian.cpp#L1798) | — | [lua/ai/isolated/yitian-ai.lua:811](../lua/ai/isolated/yitian-ai.lua#L811)、[lua/ai/yitian-ai.lua:837](../lua/ai/yitian-ai.lua#L837) | 需覆寫（技能牌分支） |
| `LianyingCard` | 1 | 1 | [LianyingViewAsSkill](../src/package/standard-generals.cpp#L3903) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LianzhuCard` | 0 | 1 | [Lianzhu](../src/package/ol.cpp#L16763) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LiehouCard` | 1 | 1 | [Liehou](../src/package/ol.cpp#L19766) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LihunCard` | 1 | 1 | [LihunSelect](../src/package/bgm.cpp#L2113) | AI 包裝 [lua/ai/isolated/yjcm2015-ai.lua:260](../lua/ai/isolated/yjcm2015-ai.lua#L260) | [lua/ai/bgm-ai.lua:116](../lua/ai/bgm-ai.lua#L116)、[lua/ai/isolated/smart-ai-functions.lua:5244](../lua/ai/isolated/smart-ai-functions.lua#L5244)、[lua/ai/thicket-ai.lua:32](../lua/ai/thicket-ai.lua#L32)、[lua/ai/yjcm2015-ai.lua:154](../lua/ai/yjcm2015-ai.lua#L154) | 需覆寫（技能牌分支） |
| `LijianCard` | 1 | 1 | [Lijian](../src/package/standard-generals.cpp#L4298) | 參數轉傳 [lua/ai/standard-ai.lua:5353](../lua/ai/standard-ai.lua#L5353) | [lua/ai/original-hegemony/heg-standard-qun-ai.lua:289](../lua/ai/original-hegemony/heg-standard-qun-ai.lua#L289) | 需覆寫（技能牌分支） |
| `LimuCard` | 0 | 1 | [Limu](../src/package/mobile.cpp#L10673) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LisaoCard` | 1 | 1 | [LisaoVs](../src/package/doudizhu.cpp#L1661) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LiuliCard` | 1 | 1 | [LiuliViewAsSkill](../src/package/standard-generals.cpp#L3724) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LizhanCard` | 1 | 1 | [LizhanVS](../src/package/ol.cpp#L6445) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LuanwuCard` | 1 | 1 | [Luanwu](../src/package/thicket.cpp#L921) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `LuoyiCard` | 1 | 1 | [NeoLuoyi](../src/package/ling.cpp#L55) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTGuzhaoCard` | 1 | 1 | [MTGuzhaoVS](../src/package/maotu.cpp#L1967) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTJieliCard` | 1 | 1 | [MTJieliVS](../src/package/maotu.cpp#L488) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTJishiCard` | 1 | 1 | [MTJishiVS](../src/package/maotu.cpp#L2946) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTRenyiCard` | 1 | 1 | [MTRenyiVS](../src/package/maotu.cpp#L1319) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTYinglveCard` | 1 | 1 | [MTYinglveVS](../src/package/maotu.cpp#L4136) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTYitaoCard` | 1 | 1 | [MTYitaoVS](../src/package/maotu.cpp#L3117) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTZanzhangCard` | 1 | 1 | [MTZanzhangVS](../src/package/maotu.cpp#L3909) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTZhilieCard` | 1 | 1 | [MTZhilie](../src/package/maotu.cpp#L1055) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTZhuizunCard` | 1 | 1 | [MTZhuizunVS](../src/package/maotu.cpp#L5287) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MTZongqingCard` | 1 | 1 | [MTZongqingVS](../src/package/maotu.cpp#L3745) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MidaoCard` | 1 | 1 | [MidaoVS](../src/package/ol.cpp#L17168) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MiejiCard` | 1 | 1 | [Mieji](../src/package/yjcm2013.cpp#L1327) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MingceCard` | 1 | 1 | [Mingce](../src/package/yjcm.cpp#L829) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MingjianCard` | 1 | 1 | [MingjianVS](../src/package/yjcm2015.cpp#L2249) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MixinCard` | 1 | 1 | [Mixin](../src/package/assassins.cpp#L713) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MizhaoCard` | 1 | 1 | [Mizhao](../src/package/assassins.cpp#L429) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileAnxuCard` | 1 | 1 | [MobileAnxu](../src/package/mobile-strengthen.cpp#L2419) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileCanyunCard` | 1 | 1 | [MobileCanyun](../src/package/yczh2017.cpp#L2123) | 未見專用讀者 | — | 需覆寫（刪後繼承 MobileQingxianCard） |
| `MobileDingpinCard` | 1 | 1 | [MobileDingpinVS](../src/package/mobile-strengthen.cpp#L4448) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileFuhaiCard` | 1 | 1 | [MobileFuhai](../src/package/mobile.cpp#L9586) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileFurongCard` | 1 | 1 | [MobileFurongVS](../src/package/mobile-strengthen.cpp#L6029) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileGanluCard` | 1 | 1 | [MobileGanlu](../src/package/mobile-strengthen.cpp#L2143) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileGongqiCard` | 1 | 1 | [MobileGongqi](../src/package/mobile-strengthen.cpp#L2902) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileJunxingCard` | 1 | 1 | [MobileJunxing](../src/package/mobile-strengthen.cpp#L3281) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileLiezhiCard` | 1 | 1 | [MobileLiezhiVS](../src/package/mobile.cpp#L10883) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMiejiCard` | 1 | 1 | [MobileMieji](../src/package/mobile-strengthen.cpp#L3475) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouDuanliangCard` | 1 | 1 | [MobileMouDuanliang](../src/package/mobilemougong.cpp#L1043) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouFangzhuCard` | 1 | 1 | [MobileMouFangzhuvs](../src/package/mobilemougong.cpp#L1462) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouGangLieCard` | 1 | 1 | [MobileMouGangLieVS](../src/package/mobilemougong.cpp#L3930) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouJiefanCard` | 1 | 1 | [MobileMouJiefanvs](../src/package/mobilemougong.cpp#L1941) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouJingceCard` | 1 | 1 | [MobileMouJingcevs](../src/package/mobilemougong.cpp#L2938) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouKejiCard` | 1 | 1 | [MobileMouKejiVS](../src/package/mobilemougong.cpp#L2223) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouLeijiCard` | 1 | 1 | [MobileMouLeiji](../src/package/mobilemougong.cpp#L267) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouLuanwuCard` | 1 | 1 | [MobileMouLuanwu](../src/package/mobilemougong.cpp#L650) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouQuhuCard` | 1 | 1 | [MobileMouQuhu](../src/package/mobilemougong.cpp#L819) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouShensuCard` | 1 | 1 | [MobileMouShensuVs](../src/package/mobilemougong.cpp#L4109) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouSongweiCard` | 1 | 1 | [MobileMouSongweivs](../src/package/mobilemougong.cpp#L1557) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouTiaoxinCard` | 1 | 1 | [MobileMouTiaoxinvs](../src/package/mobilemougong.cpp#L3220) | 事件 [src/package/mobilemougong.cpp:3294](../src/package/mobilemougong.cpp#L3294) | — | 需覆寫（技能牌分支） |
| `MobileMouXianzhenCard` | 1 | 1 | [MobileMouXianzhenvs](../src/package/mobilemougong.cpp#L2529) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouXingshangCard` | 1 | 1 | [MobileMouXingshangvs](../src/package/mobilemougong.cpp#L1345) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouYangweiCard` | 1 | 1 | [MobileMouYangweiVS](../src/package/mobilemougong.cpp#L3114) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileMouZhihengCard` | 1 | 1 | [MobileMouZhiheng](../src/package/mobilemougong.cpp#L68) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileNiepanCard` | 1 | 1 | [MobileNiepanVS](../src/package/mobile-strengthen.cpp#L606) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileQiangxiCard` | 1 | 1 | [MobileQiangxi](../src/package/mobile-strengthen.cpp#L405) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileQiaoshuiCard` | 0 | 1 | [MobileQiaoshuiViewAsSkill](../src/package/mobile-strengthen.cpp#L3777) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileQingjianCard` | 1 | 1 | [MobileQingjianVS](../src/package/mobile-strengthen.cpp#L220) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileQingxianCard` | 1 | 1 | [MobileQingxian](../src/package/yczh2017.cpp#L1957) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileRenBomingCard` | 1 | 1 | [MobileRenBomingVS](../src/package/mobileshiji.cpp#L4195) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileRenMuzhenCard` | 1 | 1 | [MobileRenMuzhen](../src/package/mobileshiji.cpp#L4604) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileRenRenshiCard` | 1 | 1 | [MobileRenRenshi](../src/package/mobileshiji.cpp#L3845) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileShanxiCard` | 1 | 1 | [MobileShanxiVS](../src/package/mobile.cpp#L8877) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileShenxingCard` | 1 | 1 | [MobileShenxing](../src/package/mobile-strengthen.cpp#L4718) | — | [lua/ai/isolated/mobile_st_standard-ai.lua:1777](../lua/ai/isolated/mobile_st_standard-ai.lua#L1777)、[lua/ai/mobile_st_standard-ai.lua:1649](../lua/ai/mobile_st_standard-ai.lua#L1649) | 需覆寫（技能牌分支） |
| `MobileSidiCard` | 1 | 1 | [MobileSidiVS](../src/package/mobile-strengthen.cpp#L5415) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileTiaoxinCard` | 1 | 1 | [MobileTiaoxin](../src/package/mobile-strengthen.cpp#L1521) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileTongjiCard` | 1 | 1 | [MobileTongjiVS](../src/package/standard-generals.cpp#L5949) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXianzhenCard` | 1 | 1 | [MobileXianzhenVS](../src/package/mobile-strengthen.cpp#L3566) | AI 包裝 [lua/ai/isolated/ol_st_standard-ai.lua:432](../lua/ai/isolated/ol_st_standard-ai.lua#L432)、[lua/ai/isolated/wind-ai.lua:600](../lua/ai/isolated/wind-ai.lua#L600)、[lua/ai/isolated/wind-ai.lua:620](../lua/ai/isolated/wind-ai.lua#L620) | [lua/ai/ol_st_standard-ai.lua:275](../lua/ai/ol_st_standard-ai.lua#L275)、[lua/ai/wind-ai.lua:364](../lua/ai/wind-ai.lua#L364)、[lua/ai/wind-ai.lua:387](../lua/ai/wind-ai.lua#L387) | 需覆寫（技能牌分支） |
| `MobileXinChuhaiCard` | 1 | 1 | [MobileXinChuhaiVS](../src/package/mobileshiji.cpp#L2661) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXinCunsiCard` | 1 | 1 | [MobileXinCunsiVS](../src/package/mobileshiji.cpp#L1699) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXinLirangCard` | 1 | 1 | [MobileXinLirang](../src/package/mobileshiji.cpp#L2886) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXinMouliCard` | 1 | 1 | [MobileXinMouliVS](../src/package/mobileshiji.cpp#L2243) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXinRongbeiCard` | 1 | 1 | [MobileXinRongbei](../src/package/mobileshiji.cpp#L3185) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXinYinjuCard` | 1 | 1 | [MobileXinYinjuVS](../src/package/mobileshiji.cpp#L1508) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileXushenCard` | 1 | 1 | [MobileXushenVS](../src/package/mobile.cpp#L11177) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYanJincuiCard` | 1 | 1 | [MobileYanJincui](../src/package/mobileshiji.cpp#L6516) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYanShangyiCard` | 1 | 1 | [MobileYanShangyi](../src/package/mobileshiji.cpp#L6652) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYanYanjiaoCard` | 1 | 1 | [MobileYanYanjiaoVS](../src/package/mobileshiji.cpp#L6287) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYanZundiCard` | 1 | 1 | [MobileYanZundi](../src/package/mobileshiji.cpp#L6172) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYanzhuCard` | 1 | 1 | [MobileYanzhu](../src/package/mobile-strengthen.cpp#L5222) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYaomingCard` | 1 | 1 | [MobileYaomingVS](../src/package/mobile-strengthen.cpp#L5577) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileYongJungongCard` | 1 | 1 | [MobileYongJungongVS](../src/package/mobileshiji.cpp#L5416) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiDuojiCard` | 1 | 1 | [MobileZhiDuoji](../src/package/mobileshiji.cpp#L321) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiJianyuCard` | 1 | 1 | [MobileZhiJianyuVS](../src/package/mobileshiji.cpp#L838) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiJianzhanCard` | 1 | 1 | [MobileZhiJianzhan](../src/package/mobileshiji.cpp#L406) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiQiaiCard` | 1 | 1 | [MobileZhiQiai](../src/package/mobileshiji.cpp#L102) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiShamengCard` | 1 | 1 | [MobileZhiShameng](../src/package/mobileshiji.cpp#L256) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhiWanweiCard` | 1 | 1 | [MobileZhiWanweiVS](../src/package/mobileshiji.cpp#L655) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZhijianCard` | 1 | 1 | [MobileZhijianVS](../src/package/mobile-strengthen.cpp#L1783) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MobileZongxuanCard` | 1 | 1 | [MobileZongxuanVS](../src/package/mobile-strengthen.cpp#L3158) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `MouzhuCard` | 1 | 1 | [Mouzhu](../src/package/special1v1.cpp#L700) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NeoFanjianCard` | 1 | 1 | [NeoFanjian](../src/package/ling.cpp#L202) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NewAnguoCard` | 1 | 1 | [NewAnguo](../src/package/yjcm2015.cpp#L2413) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NewShuliangCard` | 1 | 1 | [NewShuliangVS](../src/package/mobile.cpp#L14570) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NewxuehenCard` | 1 | 1 | [Newxuehen](../src/package/sp.cpp#L3272) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NingjuCard` | 1 | 1 | [Ningju](../src/package/inovation.cpp#L3241) | — | [lua/ai/inovation-ai.lua:779](../lua/ai/inovation-ai.lua#L779)、[lua/ai/isolated/inovation-ai.lua:791](../lua/ai/isolated/inovation-ai.lua#L791) | 需覆寫（技能牌分支） |
| `NosFanjianCard` | 1 | 1 | [NosFanjian](../src/package/standard-generals.cpp#L5506) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosJiefanCard` | 1 | 1 | [NosJiefanViewAsSkill](../src/package/yjcm2012.cpp#L1882) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosJujianCard` | 1 | 1 | [NosJujian](../src/package/yjcm.cpp#L1977) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosKurouCard` | 1 | 2 | [NosKurou](../src/package/standard-generals.cpp#L5414)、[FiveLinesVS](../src/package/joy.cpp#L578) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosLijianCard` | 1 | 1 | [NosLijian](../src/package/standard-generals.cpp#L5756) | 參數轉傳 [lua/ai/standard-ai.lua:5353](../lua/ai/standard-ai.lua#L5353) | — | 需覆寫（技能牌分支） |
| `NosPaiyiCard` | 1 | 1 | [NosPaiyiViewAsSkill](../src/package/yjcm.cpp#L2738) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosRendeCard` | 0 | 2 | [FiveLinesVS](../src/package/joy.cpp#L578)、[RendeViewAsSkill](../src/package/standard-generals.cpp#L1455) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosXuanhuoCard` | 1 | 1 | [NosXuanhuo](../src/package/yjcm.cpp#L1758) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `NosYexinCard` | 1 | 1 | [NosYexinViewAsSkill](../src/package/yjcm.cpp#L2579) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Nullification` | 5 | 9 | [Yanzheng](../src/package/bgm.cpp#L191)、[Kanpo](../src/package/fire.cpp#L808)、[TenyearJieweiVS](../src/package/tenyear-strengthen.cpp#L2202)、[ThShijieViewAs](../src/package/touhou-hana.cpp#L1900)、[ThShennao](../src/package/touhou-tsuki.cpp#L1137)、[Zhujin](../src/package/mobile.cpp#L19119)、[Longhun](../src/package/mountain.cpp#L2521)、[JinCaiwangVS](../src/package/olwenwu.cpp#L887)、[JieyueVS](../src/package/yjcm.cpp#L2083) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `OLChunlaoCard` | 1 | 1 | [OLChunlaoViewAsSkill](../src/package/ol-strengthen.cpp#L5232) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLGanluCard` | 1 | 1 | [OLGanlu](../src/package/ol-strengthen.cpp#L5508) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLHuangtianCard` | 1 | 1 | [OLHuangtianViewAsSkill](../src/package/ol-strengthen.cpp#L1035) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLJianmieCard` | 1 | 1 | [OLJianmie](../src/package/ol-strengthen.cpp#L4970) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLJieYanyuCard` | 0 | 1 | [YjYanyuVS](../src/package/yjcm2015.cpp#L1602) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLKuizhuCard` | 0 | 1 | [KuizhuViewAsSkill](../src/package/yin.cpp#L538) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLMiejiCard` | 1 | 1 | [OLMieji](../src/package/ol-strengthen.cpp#L5020) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLQiangxiCard` | 1 | 1 | [OLQiangxi](../src/package/ol-strengthen.cpp#L4767) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLQiaobianCard` | 1 | 1 | [OLQiaobianVS](../src/package/ol-strengthen.cpp#L4421) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLQimouCard` | 1 | 1 | [OLQimou](../src/package/ol-strengthen.cpp#L1522) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLQingceCard` | 1 | 1 | [OLQingce](../src/package/lei.cpp#L1504) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLSanyaoCard` | 1 | 1 | [OLSanyaoVS](../src/package/yjcm.cpp#L1546) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLTiaoxinCard` | 1 | 1 | [OLTiaoxin](../src/package/ol-strengthen.cpp#L4037) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLZhenliangCard` | 0 | 1 | [ZhenliangVS](../src/package/yin.cpp#L1334) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLZhibaCard` | 0 | 1 | [OLZhibaAction](../src/package/ol-strengthen.cpp#L2841) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLZhibaPindianCard` | 0 | 1 | [OLZhibaAction](../src/package/ol-strengthen.cpp#L2841) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLZhijianCard` | 1 | 1 | [OLZhijian](../src/package/ol-strengthen.cpp#L5732) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OLZhongjianCard` | 0 | 1 | [ZhongjianVS](../src/package/yczh2017.cpp#L535) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `OlAnxuCard` | 0 | 1 | [Anxu](../src/package/yjcm2012.cpp#L1204) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PaiyiCard` | 1 | 1 | [Paiyi](../src/package/yjcm.cpp#L1396) | 未見專用讀者 | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:1038](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L1038)（註） | 需覆寫（技能牌分支） |
| `Peach` | 3 | 4 | [ZhenyiVS](../src/package/ol.cpp#L3350)、[Jijiu](../src/package/standard-generals.cpp#L4491)、[ThTianchanViewAs](../src/package/touhou-hana.cpp#L2336)、[Longhun](../src/package/mountain.cpp#L2521) | 基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715)；事件 [src/package/doudizhu.cpp:3158](../src/package/doudizhu.cpp#L3158) | — | 不需（按實際普通牌記錄） |
| `PindiCard` | 1 | 1 | [PindiVS](../src/package/yjcm2014.cpp#L1907) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PingcaiCard` | 1 | 1 | [Pingcai](../src/package/mobile.cpp#L321) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PingduanCard` | 1 | 1 | [Pingduan](../src/package/ol.cpp#L26283) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PingkouCard` | 1 | 1 | [PingkouVS](../src/package/yjcm2014.cpp#L2215) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PoxiCard` | 1 | 1 | [Poxi](../src/package/lei.cpp#L1965) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `PujiCard` | 1 | 1 | [Puji](../src/package/special1v1.cpp#L1000) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QiangwuCard` | 1 | 1 | [QiangwuViewAsSkill](../src/package/sp.cpp#L4117) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QiangxiCard` | 1 | 1 | [Qiangxi](../src/package/fire.cpp#L275) | — | [lua/ai/smart-ai.lua:10605](../lua/ai/smart-ai.lua#L10605) | 需覆寫（技能牌分支） |
| `QiangzhiZHCard` | 1 | 1 | [QiangzhiZH](../src/package/tenyear2.cpp#L5553) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QiaobianCard` | 1 | 1 | [QiaobianViewAsSkill](../src/package/mountain.cpp#L132) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QiceCard` | 1 | 1 | [Qice](../src/package/yjcm2012.cpp#L288) | 未見專用讀者 | — | 此路徑不寫此鍵（產生宣告普通牌） |
| `QingceCard` | 1 | 1 | [Qingce](../src/package/lei.cpp#L992) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QingnangCard` | 1 | 1 | [Qingnang](../src/package/standard-generals.cpp#L5688) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QinqingCard` | 1 | 1 | [QinqingVS](../src/package/yczh2016.cpp#L886) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QixinCard` | 1 | 1 | [Qixin](../src/package/doudizhu.cpp#L1944) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QixingCard` | 1 | 1 | [QixingVS](../src/package/fire.cpp#L1287) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QuhuCard` | 1 | 1 | [Quhu](../src/package/fire.cpp#L124) | — | [lua/ai/original-hegemony/heg-standard-wei-ai.lua:1387](../lua/ai/original-hegemony/heg-standard-wei-ai.lua#L1387) | 需覆寫（技能牌分支） |
| `QujiCard` | 1 | 1 | [Quji](../src/package/sp.cpp#L4714) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `QuzhouCard` | 0 | 1 | [Quzhou](../src/package/tenyear.cpp#L6919) | 計數 [src/package/tenyear.cpp:6885](../src/package/tenyear.cpp#L6885) | — | 需覆寫（技能牌分支） |
| `RendeCard` | 0 | 1 | [RendeViewAsSkill](../src/package/standard-generals.cpp#L1455) | AI 包裝 [lua/ai/isolated/dongmanbao-ai.lua:3389](../lua/ai/isolated/dongmanbao-ai.lua#L3389)、[lua/ai/isolated/fate-ai.lua:553](../lua/ai/isolated/fate-ai.lua#L553)、[lua/ai/isolated/fate-ai.lua:657](../lua/ai/isolated/fate-ai.lua#L657)、[lua/ai/isolated/goddess-ai.lua:394](../lua/ai/isolated/goddess-ai.lua#L394)、[lua/ai/isolated/meizl-ai.lua:414](../lua/ai/isolated/meizl-ai.lua#L414)、[lua/ai/isolated/meizl-ai.lua:4780](../lua/ai/isolated/meizl-ai.lua#L4780)、[lua/ai/isolated/mountainrumour-ai.lua:162](../lua/ai/isolated/mountainrumour-ai.lua#L162)、[lua/ai/isolated/mountainrumour-ai.lua:317](../lua/ai/isolated/mountainrumour-ai.lua#L317)、[lua/ai/isolated/mountainrumour-ai.lua:335](../lua/ai/isolated/mountainrumour-ai.lua#L335)、[lua/ai/isolated/standard-ai.lua:1667](../lua/ai/isolated/standard-ai.lua#L1667)、[lua/ai/isolated/wind-ai.lua:361](../lua/ai/isolated/wind-ai.lua#L361)、[lua/ai/isolated/wind-ai.lua:397](../lua/ai/isolated/wind-ai.lua#L397) | [lua/ai/dongmanbao-ai.lua:3605](../lua/ai/dongmanbao-ai.lua#L3605)、[lua/ai/fate-ai.lua:453](../lua/ai/fate-ai.lua#L453)、[lua/ai/fate-ai.lua:557](../lua/ai/fate-ai.lua#L557)、[lua/ai/goddess-ai.lua:320](../lua/ai/goddess-ai.lua#L320)、[lua/ai/isolated/ask-for-choice.lua:2310](../lua/ai/isolated/ask-for-choice.lua#L2310)、[lua/ai/isolated/meow-ai.lua:1064](../lua/ai/isolated/meow-ai.lua#L1064)、[lua/ai/isolated/meow-ai.lua:1482](../lua/ai/isolated/meow-ai.lua#L1482)、[lua/ai/isolated/mountainrumour-ai.lua:328](../lua/ai/isolated/mountainrumour-ai.lua#L328)、[lua/ai/isolated/qhstandard-ai.lua:2247](../lua/ai/isolated/qhstandard-ai.lua#L2247)、[lua/ai/isolated/scarletayuhuo-ai.lua:6207](../lua/ai/isolated/scarletayuhuo-ai.lua#L6207)、[lua/ai/isolated/tenyear_st_standard-ai.lua:1547](../lua/ai/isolated/tenyear_st_standard-ai.lua#L1547)、[lua/ai/isolated/yuri-ai.lua:4877](../lua/ai/isolated/yuri-ai.lua#L4877)、[lua/ai/kearjsrgqi-ai.lua:512](../lua/ai/kearjsrgqi-ai.lua#L512)、[lua/ai/meizl-ai.lua:84](../lua/ai/meizl-ai.lua#L84)、[lua/ai/meizl-ai.lua:4568](../lua/ai/meizl-ai.lua#L4568)、[lua/ai/meow-ai.lua:956](../lua/ai/meow-ai.lua#L956)、[lua/ai/meow-ai.lua:1000](../lua/ai/meow-ai.lua#L1000)、[lua/ai/mountainrumour-ai.lua:102](../lua/ai/mountainrumour-ai.lua#L102)、[lua/ai/mountainrumour-ai.lua:262](../lua/ai/mountainrumour-ai.lua#L262)、[lua/ai/mountainrumour-ai.lua:273](../lua/ai/mountainrumour-ai.lua#L273)、[lua/ai/mountainrumour-ai.lua:280](../lua/ai/mountainrumour-ai.lua#L280)、[lua/ai/qhstandard-ai.lua:2077](../lua/ai/qhstandard-ai.lua#L2077)、[lua/ai/scarletayuhuo-ai.lua:5912](../lua/ai/scarletayuhuo-ai.lua#L5912)、[lua/ai/smart-ai.lua:4410](../lua/ai/smart-ai.lua#L4410)、[lua/ai/smart-ai.lua:4585](../lua/ai/smart-ai.lua#L4585)、[lua/ai/smart-ai.lua:9448](../lua/ai/smart-ai.lua#L9448)、[lua/ai/standard-ai.lua:3155](../lua/ai/standard-ai.lua#L3155)、[lua/ai/standard_cards-ai.lua:860](../lua/ai/standard_cards-ai.lua#L860)、[lua/ai/tenyear_st_standard-ai.lua:1307](../lua/ai/tenyear_st_standard-ai.lua#L1307)、[lua/ai/touhouproject-ai.lua:3936](../lua/ai/touhouproject-ai.lua#L3936)、[lua/ai/wind-ai.lua:470](../lua/ai/wind-ai.lua#L470)、[lua/ai/wind-ai.lua:508](../lua/ai/wind-ai.lua#L508)、[lua/ai/yuri-ai.lua:5211](../lua/ai/yuri-ai.lua#L5211) | 需覆寫（技能牌分支） |
| `RenshanCard` | 1 | 1 | [Renshanvs](../src/package/tenyear.cpp#L12137) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SanyaoCard` | 1 | 1 | [Sanyao](../src/package/yjcm.cpp#L2240) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SavageAssault` | 1 | 1 | [SecondMansiVS](../src/package/ol.cpp#L16401) | AOE 聊天 [lua/ai/chat-ai.lua:252](../lua/ai/chat-ai.lua#L252) | — | 不需（按實際普通牌記錄） |
| `SecondMobileXinMouliCard` | 1 | 1 | [SecondMobileXinMouli](../src/package/mobileshiji.cpp#L3441) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SecondMobileZhiDuojiCard` | 1 | 1 | [SecondMobileZhiDuojiVS](../src/package/mobileshiji.cpp#L482) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SecondYujueCard` | 1 | 1 | [SecondYujue](../src/package/tenyear2.cpp#L2763) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShanxiCard` | 1 | 1 | [Shanxi](../src/package/tenyear.cpp#L2796) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShenfenCard` | 1 | 1 | [Shenfen](../src/package/thicket.cpp#L1396) | — | [lua/ai/thicket-ai.lua:23](../lua/ai/thicket-ai.lua#L23)、[lua/ai/thicket-ai.lua:24](../lua/ai/thicket-ai.lua#L24) | 需覆寫（技能牌分支） |
| `ShenshiCard` | 1 | 1 | [ShenshiVS](../src/package/yin.cpp#L954) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShensuCard` | 1 | 1 | [ShensuViewAsSkill](../src/package/wind.cpp#L638) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShenxingCard` | 1 | 1 | [Shenxing](../src/package/yjcm2014.cpp#L1027) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShichouCard` | 1 | 1 | [ShichouViewAsSkill](../src/package/bgm.cpp#L1185) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShiheCard` | 1 | 1 | [Shihevs](../src/package/mobile.cpp#L17132) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShilieCard` | 1 | 1 | [ShilieVS](../src/package/tenyear2.cpp#L18474) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShouyeCard` | 1 | 1 | [Shouye](../src/package/wisdom.cpp#L1031) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShujianCard` | 0 | 1 | [Shujian](../src/package/yjcm2022.cpp#L1199) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShuliangCard` | 1 | 1 | [ShuliangVS](../src/package/sp.cpp#L2903) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ShurenCard` | 1 | 1 | [Shuren](../src/package/tenyear.cpp#L10074) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SidiCard` | 1 | 1 | [SidiVS](../src/package/yjcm2014.cpp#L248) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SitianCard` | 1 | 1 | [SitianVs](../src/package/doudizhu.cpp#L767) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Slash` | 33 | 50 | [ZhaoxinViewAsSkill](../src/package/bgm.cpp#L2427)、[HKenshang](../src/package/h-mol.cpp#L2529)、[HXiaoqiViewAsSkill](../src/package/h-mol.cpp#L3295)、[HWushengXH](../src/package/h-power.cpp#L1682)、[IkXinqiViewAs](../src/package/ikai-do.cpp#L65)、[IkNicuViewAs](../src/package/ikai-sui.cpp#L3828)、[TouzhiVS](../src/package/inovation.cpp#L2020)、[YingjianVS](../src/package/mobile.cpp#L82)、[ShanjiaViewAsSkill](../src/package/mobile.cpp#L235)、[MobileAnxianVS](../src/package/mobile.cpp#L4402)、[Gulivs](../src/package/mobile.cpp#L7535)、[QinguoVS](../src/package/mobile.cpp#L10315)、[MobileXiaoxi](../src/package/mobile.cpp#L16147)、[OLJijiangVS](../src/package/ol-strengthen.cpp#L246)、[OLChangbiaoVS](../src/package/ol-strengthen.cpp#L3873)、[OLFuhunVS](../src/package/ol-strengthen.cpp#L7697)、[CihuaiVS](../src/package/ol.cpp#L4753)、[TousuiVs](../src/package/olwenwu.cpp#L2609)、[QingyiViewAsSkill](../src/package/sp.cpp#L2976)、[NiluanViewAsSkill](../src/package/special1v1.cpp#L1129)、[SpearViewAsSkill](../src/package/standard-cards.cpp#L668)、[JijiangViewAsSkill](../src/package/standard-generals.h#L297)、[SpNiluanVS](../src/package/tenyear2.cpp#L3096)、[TenyearJueVS](../src/package/tenyear2.cpp#L29665)、[ThBianViewAs](../src/package/touhou-hana.cpp#L357)、[ThLianhuaViewAs](../src/package/touhou-tsuki.cpp#L940)、[ThHunqieViewAs](../src/package/touhou-yuki.cpp#L558)、[YHXinghanVS](../src/package/yinhu.cpp#L538)、[YHShanhaiVS](../src/package/yinhu.cpp#L4748)、[LianliSlashViewAsSkill](../src/package/yitian.cpp#L733)、[FuhunViewAsSkill](../src/package/yjcm2012.cpp#L778)、[LihuoViewAsSkill](../src/package/yjcm2012.cpp#L1337)、[NosGongqi](../src/package/yjcm2012.cpp#L1820)、[QinwangVS](../src/package/yjcm2015.cpp#L1006)、[IfBaqiViewAs](../src/package/dream.cpp#L2935)、[HLongdanXH](../src/package/h-power.cpp#L1838)、[MTXianzhengVS](../src/package/maotu.cpp#L262)、[MTFeirenVS](../src/package/maotu.cpp#L1477)、[MeleePeach](../src/package/meleemode.cpp#L171)、[XingZhilve](../src/package/mobile.cpp#L7071)、[Baoxivs](../src/package/mobile.cpp#L8095)、[JibingVS](../src/package/mobile.cpp#L14017)、[Zhujin](../src/package/mobile.cpp#L19119)、[Tunan](../src/package/ol.cpp#L117)、[Chixin](../src/package/ol.cpp#L5026)、[Weijing](../src/package/ol.cpp#L19242)、[JinCaiwangVS](../src/package/olwenwu.cpp#L887)、[JinXianwan](../src/package/olwenwu.cpp#L5163)、[FanghunViewAsSkill](../src/package/sp.cpp#L1873)、[Longdan](../src/package/standard-generals.cpp#L2164) | 事件 [src/package/doudizhu.cpp:3158](../src/package/doudizhu.cpp#L3158)、[src/package/godlailailai.cpp:785](../src/package/godlailailai.cpp#L785)、[src/package/h-power.cpp:1710](../src/package/h-power.cpp#L1710)、[src/package/h-standard-shu-generals.cpp:102](../src/package/h-standard-shu-generals.cpp#L102)、[src/package/inovation.cpp:1465](../src/package/inovation.cpp#L1465)、[src/package/jiange-defense.cpp:2091](../src/package/jiange-defense.cpp#L2091)、[src/package/mobile.cpp:26140](../src/package/mobile.cpp#L26140)、[src/package/mobile.cpp:26141](../src/package/mobile.cpp#L26141)、[src/package/standard-generals.cpp:3147](../src/package/standard-generals.cpp#L3147)、[src/package/standard-generals.cpp:3148](../src/package/standard-generals.cpp#L3148)、[src/package/tenyear-strengthen.cpp:685](../src/package/tenyear-strengthen.cpp#L685)；Lua [extensions/htms.lua:11605](../extensions/htms.lua#L11605)、[extensions/htms.lua:11617](../extensions/htms.lua#L11617)、[extensions/legends.lua:4463](../extensions/legends.lua#L4463)、[extensions/legends.lua:4467](../extensions/legends.lua#L4467)、[extensions/newgenerals.lua:31239](../extensions/newgenerals.lua#L31239)、[extensions/sk.lua:6503](../extensions/sk.lua#L6503)、[extensions/sk.lua:6525](../extensions/sk.lua#L6525)；殺次數 [src/core/player.cpp:2260](../src/core/player.cpp#L2260)；基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715)；AI 包裝 [lua/ai/isolated/newgenerals-ai.lua:6674](../lua/ai/isolated/newgenerals-ai.lua#L6674)、[lua/ai/isolated/sy-ai.lua:1193](../lua/ai/isolated/sy-ai.lua#L1193) | [lua/ai/gaoda-ai.lua:5791](../lua/ai/gaoda-ai.lua#L5791)（註）、[lua/ai/gaoda-ai.lua:5792](../lua/ai/gaoda-ai.lua#L5792)、[lua/ai/newgenerals-ai.lua:5874](../lua/ai/newgenerals-ai.lua#L5874)、[lua/ai/sy-ai.lua:1222](../lua/ai/sy-ai.lua#L1222) | 不需（按實際普通牌記錄）（ZhaoxinViewAsSkill、HKenshang、HXiaoqiViewAsSkill、HWushengXH、IkXinqiViewAs、IkNicuViewAs、TouzhiVS、YingjianVS、ShanjiaViewAsSkill、MobileAnxianVS、Gulivs、QinguoVS、MobileXiaoxi、OLJijiangVS、OLChangbiaoVS、OLFuhunVS、CihuaiVS、TousuiVs、QingyiViewAsSkill、NiluanViewAsSkill、SpearViewAsSkill、JijiangViewAsSkill、SpNiluanVS、TenyearJueVS、ThBianViewAs、ThLianhuaViewAs、ThHunqieViewAs、YHXinghanVS、YHShanhaiVS、LianliSlashViewAsSkill、FuhunViewAsSkill、NosGongqi、QinwangVS、IfBaqiViewAs、HLongdanXH、MTXianzhengVS、MTFeirenVS、MeleePeach、XingZhilve、Baoxivs、JibingVS、Zhujin、Tunan、Chixin、Weijing、JinCaiwangVS、JinXianwan、FanghunViewAsSkill、Longdan）；此路徑不寫此鍵（實際為 FireSlash）（LihuoViewAsSkill） |
| `SmallYeyanCard` | 0 | 1 | [Yeyan](../src/package/fire.cpp#L1083) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `Snatch` | 2 | 2 | [Jixi](../src/package/mountain.cpp#L647)、[Weiwu](../src/package/tenyear2.cpp#L3159) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `SongciCard` | 1 | 1 | [SongciViewAsSkill](../src/package/sp.cpp#L5080) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SongshuCard` | 1 | 1 | [Songshu](../src/package/tenyear2.cpp#L17805) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SpMouzhuCard` | 1 | 1 | [SpMouzhu](../src/package/tenyear2.cpp#L16822) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `SupplyShortage` | 3 | 4 | [HDuanliangEGF](../src/package/h-power.cpp#L3378)、[HDuanliangVS](../src/package/h-standard-wei-generals.cpp#L261)、[Duanliang](../src/package/thicket.cpp#L179)、[HZhenxiTrick](../src/package/h-mol.cpp#L1497) | 無專用讀者；產物為此錦囊時按實際牌類寫同值，不經覆寫 | — | 不需（按實際普通牌記錄） |
| `SuyiCard` | 1 | 1 | [Suyi](../src/package/ol.cpp#L31870) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TaichenCard` | 1 | 1 | [Taichen](../src/package/yitian.cpp#L2834) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TanhuCard` | 1 | 1 | [TanhuViewAsSkill](../src/package/bgm.cpp#L781) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TaxianCard` | 1 | 1 | [TaxianVs](../src/package/inovation.cpp#L2943) | — | [lua/ai/inovation-ai.lua:674](../lua/ai/inovation-ai.lua#L674)、[lua/ai/isolated/inovation-ai.lua:804](../lua/ai/isolated/inovation-ai.lua#L804) | 需覆寫（技能牌分支） |
| `TenyearAnxuCard` | 1 | 1 | [TenyearAnxu](../src/package/tenyear-strengthen.cpp#L8647) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearBingyiCard` | 1 | 1 | [TenyearBingyiViewAsSkill](../src/package/tenyear-strengthen.cpp#L7171) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearFenchengCard` | 1 | 1 | [TenyearFencheng](../src/package/tenyear-strengthen.cpp#L9312) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearGanluCard` | 1 | 1 | [TenyearGanlu](../src/package/tenyear-strengthen.cpp#L8097) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearGongqiCard` | 1 | 1 | [TenyearGongqi](../src/package/tenyear-strengthen.cpp#L6173) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearHuaiyiCard` | 1 | 1 | [TenyearHuaiyi](../src/package/tenyear-strengthen.cpp#L5963) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearHuoshuiCard` | 1 | 1 | [TenyearHuoshuiVS](../src/package/tenyear2.cpp#L745) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearJianyanCard` | 1 | 1 | [TenyearJianyan](../src/package/tenyear-strengthen.cpp#L8472) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearJiefanCard` | 1 | 1 | [TenyearJiefanVS](../src/package/tenyear-strengthen.cpp#L6326) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearJieyinCard` | 1 | 1 | [TenyearJieyin](../src/package/tenyear-strengthen.cpp#L232) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearLianzhuCard` | 0 | 1 | [Lianzhu](../src/package/ol.cpp#L16763) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearMingceCard` | 1 | 1 | [TenyearMingceVS](../src/package/tenyear-strengthen.cpp#L9696) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearQimouCard` | 1 | 1 | [TenyearQimou](../src/package/tenyear-strengthen.cpp#L2005) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearQingchengCard` | 1 | 1 | [TenyearQingcheng](../src/package/tenyear2.cpp#L871) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearQingnangCard` | 1 | 1 | [TenyearQingnangVS](../src/package/tenyear-strengthen.cpp#L1546) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearRendeCard` | 1 | 1 | [TenyearRendeVS](../src/package/tenyear-strengthen.cpp#L387) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearSanyaoCard` | 1 | 1 | [TenyearSanyao](../src/package/tenyear-strengthen.cpp#L2411) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearShenxingCard` | 1 | 1 | [TenyearShenxing](../src/package/tenyear-strengthen.cpp#L7032) | — | [lua/ai/isolated/tenyear_st_standard-ai.lua:3914](../lua/ai/isolated/tenyear_st_standard-ai.lua#L3914)、[lua/ai/tenyear_st_standard-ai.lua:3622](../lua/ai/tenyear_st_standard-ai.lua#L3622) | 需覆寫（技能牌分支） |
| `TenyearTianxiangCard` | 1 | 1 | [TenyearTianxiangViewAsSkill](../src/package/tenyear-strengthen.cpp#L2348) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearWurongCard` | 1 | 1 | [TenyearWurong](../src/package/tenyear-strengthen.cpp#L3341) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearWuyuanCard` | 0 | 1 | [Wuyuan](../src/package/mobile.cpp#L14336) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearYjYanyuCard` | 1 | 1 | [TenyearYjYanyuVS](../src/package/tenyear-strengthen.cpp#L7516) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearZhihengCard` | 1 | 1 | [TenyearZhiheng](../src/package/tenyear-strengthen.cpp#L61) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TenyearyongjinCard` | 1 | 1 | [Tenyearyongjin](../src/package/tenyear-strengthen.cpp#L5322) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThAiminCard` | 1 | 1 | [ThAimin](../src/package/touhou-shin.cpp#L2638) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThBaihunCard` | 1 | 1 | [ThBaihun](../src/package/touhou-kami.cpp#L1663) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThBingpuCard` | 1 | 1 | [ThBingpu](../src/package/touhou-yuki.cpp#L1480) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThBiyiCard` | 1 | 1 | [ThBiyi](../src/package/touhou-shin.cpp#L2383) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThCanfeiCard` | 1 | 1 | [ThCanfeiPicker](../src/package/touhou-shin.cpp#L3655) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThCannveCard` | 1 | 1 | [ThCannve](../src/package/touhou-kaze.cpp#L1432) | — | [lua/ai/touhou-kaze-ai.lua:805](../lua/ai/touhou-kaze-ai.lua#L805) | 需覆寫（技能牌分支） |
| `ThChuanshangCard` | 1 | 1 | [ThChuanshangViewAs](../src/package/touhou-yuki.cpp#L2249) | — | [lua/ai/touhou-yuki-ai.lua:1308](../lua/ai/touhou-yuki-ai.lua#L1308) | 需覆寫（技能牌分支） |
| `ThDasuiCard` | 1 | 1 | [ThDasuiViewAs](../src/package/touhou-kaze.cpp#L1847) | — | [lua/ai/touhou-kaze-ai.lua:1182](../lua/ai/touhou-kaze-ai.lua#L1182) | 需覆寫（技能牌分支） |
| `ThDieyingCard` | 1 | 1 | [ThDieyingViewAs](../src/package/touhou-shin.cpp#L2304) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThDongmoCard` | 1 | 1 | [ThDongmoViewAs](../src/package/touhou-yuki.cpp#L1544) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThDuanzuiCard` | 1 | 1 | [ThDuanzui](../src/package/touhou-hana.cpp#L1007) | — | [lua/ai/touhou-hana-ai.lua:562](../lua/ai/touhou-hana-ai.lua#L562) | 需覆寫（技能牌分支） |
| `ThDujiaCard` | 1 | 1 | [ThDujia](../src/package/touhou-hana.cpp#L1548) | — | [lua/ai/touhou-hana-ai.lua:887](../lua/ai/touhou-hana-ai.lua#L887) | 需覆寫（技能牌分支） |
| `ThEnanCard` | 1 | 1 | [ThEnan](../src/package/touhou-kaze.cpp#L546) | — | [lua/ai/touhou-kaze-ai.lua:268](../lua/ai/touhou-kaze-ai.lua#L268) | 需覆寫（技能牌分支） |
| `ThExiCard` | 1 | 1 | [ThExiViewAs](../src/package/touhou-tsuki.cpp#L1701) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThFeihuCard` | 1 | 1 | [ThFeihu](../src/package/touhou-sp.cpp#L1977) | — | [lua/ai/touhou-sp-ai.lua:991](../lua/ai/touhou-sp-ai.lua#L991) | 需覆寫（技能牌分支） |
| `ThFenglingCard` | 1 | 1 | [ThFenglingViewAs](../src/package/touhou-sp.cpp#L1384) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThFuhuaCard` | 1 | 1 | [ThFuhuaViewAs](../src/package/touhou-sp.cpp#L2334) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThFuyueCard` | 1 | 1 | [ThFuyueViewAs](../src/package/touhou-yuki.cpp#L2480) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThGelongCard` | 1 | 1 | [ThGelong](../src/package/touhou-kaze.cpp#L1702) | — | [lua/ai/touhou-kaze-ai.lua:1078](../lua/ai/touhou-kaze-ai.lua#L1078) | 需覆寫（技能牌分支） |
| `ThGuaitanCard` | 1 | 1 | [ThGuaitanViewAs](../src/package/touhou-hana.cpp#L1348) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThGuanzhiCard` | 1 | 1 | [ThGuanzhiViewAs](../src/package/touhou-sp.cpp#L2238) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThGugaoCard` | 1 | 1 | [ThGugao](../src/package/touhou-kami.cpp#L457) | — | [lua/ai/touhou-kami-ai.lua:186](../lua/ai/touhou-kami-ai.lua#L186) | 需覆寫（技能牌分支） |
| `ThGuijuanCard` | 1 | 1 | [ThGuijuan](../src/package/touhou-bangai.cpp#L1214) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThGuixuCard` | 1 | 1 | [ThGuixuViewAs](../src/package/touhou-tsuki.cpp#L2169) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThGuiyuniuCard` | 1 | 1 | [ThGuiyuniu](../src/package/touhou-shin.cpp#L4090) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThHaixingCard` | 1 | 1 | [ThHaixingViewAs](../src/package/touhou-shin.cpp#L4197) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThHeiguanCard` | 1 | 1 | [ThHeiguanViewAs](../src/package/touhou-tsuki.cpp#L1229) | — | [lua/ai/touhou-tsuki-ai.lua:533](../lua/ai/touhou-tsuki-ai.lua#L533) | 需覆寫（技能牌分支） |
| `ThHuanfaCard` | 1 | 1 | [ThHuanfa](../src/package/touhou-yuki.cpp#L248) | — | [lua/ai/touhou-yuki-ai.lua:50](../lua/ai/touhou-yuki-ai.lua#L50) | 需覆寫（技能牌分支） |
| `ThHuanjianCard` | 1 | 1 | [ThHuanjianViewAs](../src/package/touhou-shin.cpp#L1498) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThHuanyaoCard` | 1 | 1 | [ThHuanyaoViewAs](../src/package/touhou-sp.cpp#L2614) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThJiefuCard` | 1 | 1 | [ThJiefuViewAs](../src/package/touhou-kami.cpp#L2629) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThJieshaCard` | 1 | 1 | [ThJiesha](../src/package/touhou-kami.cpp#L3232) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThJiewuCard` | 1 | 1 | [ThJiewu](../src/package/touhou-hana.cpp#L144) | — | [lua/ai/touhou-hana-ai.lua:50](../lua/ai/touhou-hana-ai.lua#L50) | 需覆寫（技能牌分支） |
| `ThJinguoCard` | 1 | 1 | [ThJinguoViewAs](../src/package/touhou-tsuki.cpp#L214) | — | [lua/ai/touhou-tsuki-ai.lua:124](../lua/ai/touhou-tsuki-ai.lua#L124) | 需覆寫（技能牌分支） |
| `ThJingwuCard` | 1 | 1 | [ThJingwu](../src/package/touhou-kami.cpp#L942) | — | [lua/ai/touhou-kami-ai.lua:448](../lua/ai/touhou-kami-ai.lua#L448) | 需覆寫（技能牌分支） |
| `ThJingyuanspCard` | 1 | 1 | [ThJingyuansp](../src/package/touhou-sp.cpp#L1916) | — | [lua/ai/touhou-sp-ai.lua:856](../lua/ai/touhou-sp-ai.lua#L856) | 需覆寫（技能牌分支） |
| `ThJinluCard` | 1 | 1 | [ThJinluViewAs](../src/package/touhou-kami.cpp#L1292) | — | [lua/ai/ikai-do-ai.lua:1172](../lua/ai/ikai-do-ai.lua#L1172)、[lua/ai/touhou-kami-ai.lua:659](../lua/ai/touhou-kami-ai.lua#L659)、[lua/ai/touhou-kami-ai.lua:705](../lua/ai/touhou-kami-ai.lua#L705)、[lua/ai/touhou-kami-ai.lua:768](../lua/ai/touhou-kami-ai.lua#L768) | 需覆寫（技能牌分支） |
| `ThJiyiCard` | 1 | 1 | [ThJiyi](../src/package/touhou-kaze.cpp#L104) | — | [lua/ai/touhou-kaze-ai.lua:56](../lua/ai/touhou-kaze-ai.lua#L56) | 需覆寫（技能牌分支） |
| `ThKanyaoCard` | 1 | 1 | [ThKanyao](../src/package/touhou-tsuki.cpp#L1393) | — | [lua/ai/touhou-tsuki-ai.lua:606](../lua/ai/touhou-tsuki-ai.lua#L606) | 需覆寫（技能牌分支） |
| `ThKegouCard` | 1 | 1 | [ThKegouVs](../src/package/tenyear.cpp#L3948) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThKongxiangCard` | 1 | 1 | [ThKongxiang](../src/package/touhou-bangai.cpp#L1451) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThKuangwuCard` | 1 | 1 | [ThKuangwuViewAs](../src/package/touhou-shin.cpp#L2192) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThKujieCard` | 1 | 1 | [ThKujieViewAs](../src/package/touhou-yuki.cpp#L2075) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThKunyiCard` | 1 | 1 | [ThKunyi](../src/package/touhou-kaze.cpp#L1371) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThLeishiCard` | 1 | 1 | [ThLeishiViewAs](../src/package/touhou-hana.cpp#L1764) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThLeshiCard` | 1 | 1 | [ThLeshi](../src/package/touhou-kami.cpp#L681) | — | [lua/ai/touhou-kami-ai.lua:331](../lua/ai/touhou-kami-ai.lua#L331) | 需覆寫（技能牌分支） |
| `ThLianyingCard` | 1 | 1 | [ThLianyingViewAs](../src/package/touhou-shin.cpp#L903) | — | [lua/ai/touhou-shin-ai.lua:490](../lua/ai/touhou-shin-ai.lua#L490) | 需覆寫（技能牌分支） |
| `ThLingdieCard` | 1 | 1 | [ThLingdieViewAs](../src/package/touhou-yuki.cpp#L2356) | — | [lua/ai/touhou-yuki-ai.lua:1360](../lua/ai/touhou-yuki-ai.lua#L1360)、[lua/ai/touhou-yuki-ai.lua:1366](../lua/ai/touhou-yuki-ai.lua#L1366) | 需覆寫（技能牌分支） |
| `ThLiuzhenCard` | 1 | 1 | [ThLiuzhenViewAs](../src/package/touhou-hana.cpp#L2155) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThLuanshenCard` | 1 | 1 | [ThLuanshen](../src/package/touhou-shin.cpp#L145) | — | [lua/ai/touhou-shin-ai.lua:6](../lua/ai/touhou-shin-ai.lua#L6) | 需覆寫（技能牌分支） |
| `ThLunminCard` | 1 | 1 | [ThLunmin](../src/package/touhou-sp.cpp#L1108) | — | [lua/ai/touhou-sp-ai.lua:566](../lua/ai/touhou-sp-ai.lua#L566) | 需覆寫（技能牌分支） |
| `ThMicaiCard` | 1 | 1 | [ThMicaiViewAs](../src/package/touhou-kaze.cpp#L759) | — | [lua/ai/touhou-kaze-ai.lua:346](../lua/ai/touhou-kaze-ai.lua#L346) | 需覆寫（技能牌分支） |
| `ThMumiCard` | 1 | 1 | [ThMumiPicker](../src/package/touhou-shin.cpp#L1097) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThMuyuCard` | 1 | 1 | [ThMuyuViewAs](../src/package/touhou-shin.cpp#L1796) | — | [lua/ai/touhou-shin-ai.lua:822](../lua/ai/touhou-shin-ai.lua#L822) | 需覆寫（技能牌分支） |
| `ThNiankeCard` | 1 | 1 | [ThNianke](../src/package/touhou-kaze.cpp#L320) | — | [lua/ai/touhou-kaze-ai.lua:145](../lua/ai/touhou-kaze-ai.lua#L145) | 需覆寫（技能牌分支） |
| `ThNihuiCard` | 1 | 1 | [ThNihui](../src/package/touhou-shin.cpp#L1896) | — | [lua/ai/touhou-shin-ai.lua:878](../lua/ai/touhou-shin-ai.lua#L878)、[lua/ai/touhou-shin-ai.lua:892](../lua/ai/touhou-shin-ai.lua#L892) | 需覆寫（技能牌分支） |
| `ThNingguCard` | 1 | 1 | [ThNinggu](../src/package/touhou-shin.cpp#L2492) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThQianyiCard` | 1 | 1 | [ThQianyi](../src/package/touhou-kaze.cpp#L1211) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThQiaogongCard` | 1 | 1 | [ThQiaogong](../src/package/touhou-kaze.cpp#L859) | — | [lua/ai/touhou-kaze-ai.lua:448](../lua/ai/touhou-kaze-ai.lua#L448) | 需覆寫（技能牌分支） |
| `ThQimeiCard` | 1 | 1 | [ThQimei](../src/package/yjcm2023.cpp#L792) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThQuanshanCard` | 1 | 1 | [ThQuanshan](../src/package/touhou-hana.cpp#L934) | — | [lua/ai/touhou-hana-ai.lua:490](../lua/ai/touhou-hana-ai.lua#L490) | 需覆寫（技能牌分支） |
| `ThRansangCard` | 1 | 1 | [ThRansangViewAs](../src/package/touhou-kaze.cpp#L2219) | — | [lua/ai/touhou-kaze-ai.lua:1337](../lua/ai/touhou-kaze-ai.lua#L1337) | 需覆寫（技能牌分支） |
| `ThRenmoCard` | 1 | 1 | [ThRenmo](../src/package/touhou-shin.cpp#L2830) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThRuizhiCard` | 1 | 1 | [ThRuizhiViewAs](../src/package/touhou-shin.cpp#L3152) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThSangzhiCard` | 1 | 1 | [ThSangzhiViewAs](../src/package/touhou-kaze.cpp#L2698) | — | [lua/ai/touhou-kaze-ai.lua:1728](../lua/ai/touhou-kaze-ai.lua#L1728) | 需覆寫（技能牌分支） |
| `ThShenbaoCard` | 1 | 1 | [ThShenbaoViewAs](../src/package/touhou-tsuki.cpp#L2432) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThShenfengCard` | 1 | 1 | [ThShenfeng](../src/package/touhou-kami.cpp#L212) | — | [lua/ai/touhou-kami-ai.lua:20](../lua/ai/touhou-kami-ai.lua#L20) | 需覆寫（技能牌分支） |
| `ThShuangfengCard` | 1 | 1 | [ThShuangfeng](../src/package/touhou-kami.cpp#L2782) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThSiqiangCard` | 1 | 1 | [ThSiqiangViewAs](../src/package/touhou-kami.cpp#L2549) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThSuilunCard` | 1 | 1 | [ThSuilunViewAs](../src/package/touhou-kaze.cpp#L2150) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThTunaCard` | 1 | 1 | [ThTunaPicker](../src/package/touhou-shin.cpp#L2400) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThWangdaoCard` | 1 | 1 | [ThWangdao](../src/package/touhou-bangai.cpp#L1342) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThXianfaCard` | 1 | 1 | [ThXianfaViewAs](../src/package/touhou-hana.cpp#L1589) | — | [lua/ai/touhou-hana-ai.lua:910](../lua/ai/touhou-hana-ai.lua#L910) | 需覆寫（技能牌分支） |
| `ThXihuaCard` | 1 | 1 | [ThXihua](../src/package/touhou-hana.cpp#L693) | — | [lua/ai/touhou-hana-ai.lua:305](../lua/ai/touhou-hana-ai.lua#L305) | 需覆寫（技能牌分支） |
| `ThXingxieCard` | 1 | 1 | [ThXingxieViewAs](../src/package/touhou-bangai.cpp#L948) | — | [lua/ai/touhou-bangai-ai.lua:329](../lua/ai/touhou-bangai-ai.lua#L329) | 需覆寫（技能牌分支） |
| `ThXinhuaCard` | 1 | 1 | [ThXinhuaViewAs](../src/package/touhou-kaze.cpp#L2802) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThXumeiCard` | 1 | 1 | [ThXumeiViewAs](../src/package/touhou-bangai.cpp#L440) | — | [lua/ai/touhou-bangai-ai.lua:162](../lua/ai/touhou-bangai-ai.lua#L162) | 需覆寫（技能牌分支） |
| `ThXuyouCard` | 1 | 1 | [ThXuyou](../src/package/touhou-sp.cpp#L1607) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThYachuiCard` | 1 | 1 | [ThYachuiViewAs](../src/package/touhou-hana.cpp#L1220) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThYanxingCard` | 1 | 1 | [ThYanxingViewAs](../src/package/touhou-kaze.cpp#L2412) | — | [lua/ai/touhou-kaze-ai.lua:1552](../lua/ai/touhou-kaze-ai.lua#L1552) | 需覆寫（技能牌分支） |
| `ThYejunCard` | 1 | 1 | [ThYejunViewAs](../src/package/touhou-tsuki.cpp#L136) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThYingshiCard` | 1 | 1 | [ThYingshi](../src/package/touhou-sp.cpp#L1459) | — | [lua/ai/touhou-sp-ai.lua:724](../lua/ai/touhou-sp-ai.lua#L724) | 需覆寫（技能牌分支） |
| `ThYouyaCard` | 1 | 1 | [ThYouyaViewAs](../src/package/touhou-kami.cpp#L1163) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThYuanqiCard` | 1 | 1 | [ThYuanqi](../src/package/touhou-yuki.cpp#L789) | — | [lua/ai/touhou-yuki-ai.lua:548](../lua/ai/touhou-yuki-ai.lua#L548) | 需覆寫（技能牌分支） |
| `ThYuboCard` | 1 | 1 | [ThYubo](../src/package/touhou-bangai.cpp#L1056) | — | [lua/ai/touhou-bangai-ai.lua:393](../lua/ai/touhou-bangai-ai.lua#L393) | 需覆寫（技能牌分支） |
| `ThYuguangCard` | 1 | 1 | [ThYuguang](../src/package/touhou-shin.cpp#L3531) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ThZhaoguoCard` | 1 | 1 | [ThZhaoguo](../src/package/touhou-sp.cpp#L1024) | — | [lua/ai/touhou-sp-ai.lua:498](../lua/ai/touhou-sp-ai.lua#L498) | 需覆寫（技能牌分支） |
| `ThunderSlash` | 2 | 2 | [Paojivs](../src/package/inovation.cpp#L4340)、[FuluVS](../src/package/sp.cpp#L1189) | 殺次數 [src/core/player.cpp:2260](../src/core/player.cpp#L2260)；基本牌動態 [src/package/mobile.cpp:12715](../src/package/mobile.cpp#L12715) | — | 不需（按實際普通牌記錄） |
| `TianjiangCard` | 1 | 1 | [TianjiangVS](../src/package/tenyear2.cpp#L22133) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TianxiangCard` | 1 | 1 | [TianxiangViewAsSkill](../src/package/wind.cpp#L1162) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TianyiCard` | 1 | 1 | [Tianyi](../src/package/fire.cpp#L867) | AI 包裝 [lua/ai/isolated/Dragon-ai.lua:304](../lua/ai/isolated/Dragon-ai.lua#L304)、[lua/ai/isolated/Dragon-ai.lua:330](../lua/ai/isolated/Dragon-ai.lua#L330)、[lua/ai/isolated/biaofeng-ai.lua:4341](../lua/ai/isolated/biaofeng-ai.lua#L4341)、[lua/ai/isolated/biaofeng-ai.lua:4367](../lua/ai/isolated/biaofeng-ai.lua#L4367)、[lua/ai/isolated/biaofengold-ai.lua:284](../lua/ai/isolated/biaofengold-ai.lua#L284)、[lua/ai/isolated/biaofengold-ai.lua:310](../lua/ai/isolated/biaofengold-ai.lua#L310)、[lua/ai/isolated/biaofengold-ai.lua:1456](../lua/ai/isolated/biaofengold-ai.lua#L1456)、[lua/ai/isolated/biaofengold-ai.lua:1481](../lua/ai/isolated/biaofengold-ai.lua#L1481)、[lua/ai/isolated/fcDIY-ai.lua:4966](../lua/ai/isolated/fcDIY-ai.lua#L4966)、[lua/ai/isolated/ol_st_standard-ai.lua:426](../lua/ai/isolated/ol_st_standard-ai.lua#L426)、[lua/ai/isolated/wind-ai.lua:597](../lua/ai/isolated/wind-ai.lua#L597)、[lua/ai/isolated/wind-ai.lua:617](../lua/ai/isolated/wind-ai.lua#L617) | [lua/ai/Dragon-ai.lua:267](../lua/ai/Dragon-ai.lua#L267)、[lua/ai/Dragon-ai.lua:293](../lua/ai/Dragon-ai.lua#L293)、[lua/ai/biaofeng-ai.lua:4213](../lua/ai/biaofeng-ai.lua#L4213)、[lua/ai/biaofeng-ai.lua:4239](../lua/ai/biaofeng-ai.lua#L4239)、[lua/ai/biaofengold-ai.lua:211](../lua/ai/biaofengold-ai.lua#L211)、[lua/ai/biaofengold-ai.lua:237](../lua/ai/biaofengold-ai.lua#L237)、[lua/ai/biaofengold-ai.lua:1415](../lua/ai/biaofengold-ai.lua#L1415)、[lua/ai/biaofengold-ai.lua:1441](../lua/ai/biaofengold-ai.lua#L1441)、[lua/ai/fcDIY-ai.lua:4587](../lua/ai/fcDIY-ai.lua#L4587)、[lua/ai/ol_st_standard-ai.lua:269](../lua/ai/ol_st_standard-ai.lua#L269)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:1504](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L1504)、[lua/ai/wind-ai.lua:358](../lua/ai/wind-ai.lua#L358)、[lua/ai/wind-ai.lua:386](../lua/ai/wind-ai.lua#L386) | 需覆寫（技能牌分支） |
| `TiaojiaoCard` | 1 | 1 | [Tiaojiao](../src/package/hayate.cpp#L463) | AI 包裝 [lua/ai/isolated/hayate-ai.lua:155](../lua/ai/isolated/hayate-ai.lua#L155) | [lua/ai/hayate-ai.lua:89](../lua/ai/hayate-ai.lua#L89) | 需覆寫（技能牌分支） |
| `TiaoxinCard` | 1 | 1 | [Tiaoxin](../src/package/mountain.cpp#L908) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TongboCard` | 1 | 1 | [TongboVS](../src/package/yczh2017.cpp#L1852) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TouduCard` | 1 | 1 | [TouduViewAsSkill](../src/package/yitian.cpp#L2331) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TunanCard` | 1 | 1 | [Tunan](../src/package/ol.cpp#L117) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `TuxiCard` | 1 | 1 | [TuxiViewAsSkill](../src/package/standard-generals.cpp#L669) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ViewAsSkill_duoshi_flamemapCard` | 1 | 1 | [HDuoshiFlamemap](../src/package/h-transformation.cpp#L3019) | — | [lua/ai/isolated/hegemony-ai.lua:10887](../lua/ai/isolated/hegemony-ai.lua#L10887)、[lua/ai/isolated/hegemony-ai.lua:10888](../lua/ai/isolated/hegemony-ai.lua#L10888)、[lua/ai/original-hegemony/heg-transformation-ai.lua:2234](../lua/ai/original-hegemony/heg-transformation-ai.lua#L2234)、[lua/ai/original-hegemony/heg-transformation-ai.lua:2235](../lua/ai/original-hegemony/heg-transformation-ai.lua#L2235) | 此路徑不寫此鍵（實際為 AwaitExhausted） |
| `WaishiCard` | 1 | 1 | [Waishi](../src/package/mobile.cpp#L16660) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WeikuiCard` | 1 | 1 | [Weikui](../src/package/ol.cpp#L6512) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WenguaCard` | 0 | 1 | [WenguaVS](../src/package/yczh2017.cpp#L1118) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WenguagiveCard` | 0 | 1 | [WenguaVS](../src/package/yczh2017.cpp#L1118) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WenrenCard` | 1 | 1 | [Wenren](../src/package/ol.cpp#L29574) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WoodenOxCard` | 1 | 1 | [WoodenOxViewAsSkill](../src/package/standard-cards.cpp#L1836) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WuqianCard` | 1 | 1 | [WuqianViewAsSkill](../src/package/thicket.cpp#L1505) | — | [lua/ai/smart-ai.lua:10281](../lua/ai/smart-ai.lua#L10281) | 需覆寫（技能牌分支） |
| `WurongCard` | 1 | 1 | [Wurong](../src/package/yjcm2015.cpp#L1702) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `WuyuanCard` | 0 | 1 | [Wuyuan](../src/package/mobile.cpp#L14336) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XcxJiaohaoCard` | 1 | 1 | [XcxJiaohao](../src/package/sp.cpp#L6620) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XcxShemaoCard` | 1 | 1 | [XcxShemao](../src/package/standard-generals.cpp#L1823) | 計數 [src/package/standard-generals.cpp:1801](../src/package/standard-generals.cpp#L1801)、[src/package/standard-generals.cpp:1807](../src/package/standard-generals.cpp#L1807) | [lua/ai/standard-ai.lua:6022](../lua/ai/standard-ai.lua#L6022) | 此路徑不寫此鍵（實際為 Slash） |
| `XcxZhiLuchouCard` | 1 | 1 | [XcxZhiLuchouActive](../src/package/sp.cpp#L6156) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XcxZhiXunjingCard` | 1 | 1 | [XcxZhiXunjing](../src/package/sp.cpp#L6343) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XianjuCard` | 1 | 1 | [XianjuVs](../src/package/tenyear.cpp#L7157) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XianzhenCard` | 1 | 1 | [XianzhenViewAsSkill](../src/package/yjcm.cpp#L626) | AI 包裝 [lua/ai/isolated/Dragon-ai.lua:306](../lua/ai/isolated/Dragon-ai.lua#L306)、[lua/ai/isolated/Dragon-ai.lua:331](../lua/ai/isolated/Dragon-ai.lua#L331)、[lua/ai/isolated/biaofeng-ai.lua:4343](../lua/ai/isolated/biaofeng-ai.lua#L4343)、[lua/ai/isolated/biaofeng-ai.lua:4368](../lua/ai/isolated/biaofeng-ai.lua#L4368)、[lua/ai/isolated/biaofengold-ai.lua:286](../lua/ai/isolated/biaofengold-ai.lua#L286)、[lua/ai/isolated/biaofengold-ai.lua:311](../lua/ai/isolated/biaofengold-ai.lua#L311)、[lua/ai/isolated/biaofengold-ai.lua:1458](../lua/ai/isolated/biaofengold-ai.lua#L1458)、[lua/ai/isolated/biaofengold-ai.lua:1482](../lua/ai/isolated/biaofengold-ai.lua#L1482)、[lua/ai/isolated/fcDIY-ai.lua:4967](../lua/ai/isolated/fcDIY-ai.lua#L4967)、[lua/ai/isolated/ol_st_standard-ai.lua:428](../lua/ai/isolated/ol_st_standard-ai.lua#L428)、[lua/ai/isolated/wind-ai.lua:598](../lua/ai/isolated/wind-ai.lua#L598)、[lua/ai/isolated/wind-ai.lua:618](../lua/ai/isolated/wind-ai.lua#L618) | [lua/ai/Dragon-ai.lua:269](../lua/ai/Dragon-ai.lua#L269)、[lua/ai/Dragon-ai.lua:294](../lua/ai/Dragon-ai.lua#L294)、[lua/ai/biaofeng-ai.lua:4215](../lua/ai/biaofeng-ai.lua#L4215)、[lua/ai/biaofeng-ai.lua:4240](../lua/ai/biaofeng-ai.lua#L4240)、[lua/ai/biaofengold-ai.lua:213](../lua/ai/biaofengold-ai.lua#L213)、[lua/ai/biaofengold-ai.lua:238](../lua/ai/biaofengold-ai.lua#L238)、[lua/ai/biaofengold-ai.lua:1417](../lua/ai/biaofengold-ai.lua#L1417)、[lua/ai/biaofengold-ai.lua:1442](../lua/ai/biaofengold-ai.lua#L1442)、[lua/ai/fcDIY-ai.lua:4588](../lua/ai/fcDIY-ai.lua#L4588)、[lua/ai/ol_st_standard-ai.lua:271](../lua/ai/ol_st_standard-ai.lua#L271)、[lua/ai/wind-ai.lua:360](../lua/ai/wind-ai.lua#L360)、[lua/ai/wind-ai.lua:386](../lua/ai/wind-ai.lua#L386) | 需覆寫（技能牌分支） |
| `XianzhouCard` | 1 | 1 | [Xianzhou](../src/package/yjcm2014.cpp#L1529) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XiaowuCard` | 1 | 1 | [Xiaowu](../src/package/tenyear2.cpp#L28003) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XiechanCard` | 1 | 1 | [Xiechan](../src/package/special1v1.cpp#L120) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XiemuCard` | 1 | 1 | [XiemuViewAsSkill](../src/package/sp.cpp#L1040) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XingJinfanCard` | 1 | 1 | [XingJinfanVS](../src/package/mobile.cpp#L7316) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XingZhilveCard` | 0 | 1 | [XingZhilve](../src/package/mobile.cpp#L7071) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XingZhiyanCard` | 1 | 1 | [XingZhiyan](../src/package/mobile.cpp#L7215) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XingxueCard` | 1 | 1 | [XingxueVS](../src/package/yjcm2015.cpp#L1435) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XintanCard` | 1 | 1 | [Xintan](../src/package/sp.cpp#L1690) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XinzhanCard` | 1 | 1 | [Xinzhan](../src/package/yjcm.cpp#L1194) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XiongluanCard` | 1 | 1 | [Xiongluan](../src/package/lei.cpp#L1205) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XiongyiCard` | 1 | 1 | [Xiongyi](../src/package/sp.cpp#L235) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XuejiCard` | 1 | 1 | [Xueji](../src/package/sp.cpp#L3117) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `XunzhiCard` | 1 | 1 | [XunzhiViewAsSkill](../src/package/yitian.cpp#L1913) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHBianzhanCard` | 1 | 1 | [YHBianzhan](../src/package/yinhu.cpp#L911) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHBuqueCard` | 1 | 1 | [YHBuqueVS](../src/package/yinhu.cpp#L1847) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHBuquePutCard` | 1 | 1 | [YHBuquePutVS](../src/package/yinhu.cpp#L1642) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHHuntianCard` | 1 | 1 | [YHHuntian](../src/package/yinhu.cpp#L1162) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHJuxianCard` | 1 | 1 | [YHJuxian](../src/package/yinhu.cpp#L1525) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHKunmoCard` | 1 | 1 | [YHKunmoVS](../src/package/yinhu.cpp#L4253) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHMeiyingCard` | 1 | 1 | [YHMeiying](../src/package/yinhu.cpp#L3998) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHPodiCard` | 1 | 1 | [YHPodiVS](../src/package/yinhu.cpp#L3091) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHQuanwangCard` | 1 | 1 | [YHQuanwangVS](../src/package/yinhu.cpp#L2750) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHShecuoCard` | 1 | 1 | [YHShecuoVS](../src/package/yinhu.cpp#L55) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHXijianGiveCard` | 1 | 1 | [YHXijianGive](../src/package/yinhu.cpp#L2229) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHYijieCard` | 1 | 1 | [YHYijieVS](../src/package/yinhu.cpp#L467) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YHZhushiCard` | 1 | 1 | [YHZhushiVS](../src/package/yinhu.cpp#L696) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YTChengxiangCard` | 1 | 1 | [YTChengxiangViewAsSkill](../src/package/yitian.cpp#L219) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YanxiaoCard` | 1 | 1 | [YanxiaoViewAsSkill](../src/package/bgm.cpp#L1433) | 未見專用讀者 | — | 不需（按實際普通牌記錄） |
| `YanzhuCard` | 1 | 1 | [Yanzhu](../src/package/yjcm2015.cpp#L1338) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YijiCard` | 1 | 1 | [YijiViewAsSkill](../src/package/standard-generals.cpp#L814) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YijueCard` | 1 | 1 | [YijueViewAsSkill](../src/package/standard-generals.cpp#L1853) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YinbingCard` | 1 | 1 | [YinbingViewAsSkill](../src/package/sp.cpp#L5159) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YingruiCard` | 1 | 1 | [Yingrui](../src/package/tenyear2.cpp#L8192) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YinlingCard` | 1 | 1 | [Yinling](../src/package/bgm.cpp#L1602) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YizhengCard` | 1 | 1 | [YizhengVS](../src/package/mobile.cpp#L15964) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YizhiCard` | 1 | 1 | [Yizhi](../src/package/tenyear.cpp#L12267) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YjYanyuCard` | 0 | 1 | [YjYanyuVS](../src/package/yjcm2015.cpp#L1602) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YouerCard` | 1 | 1 | [Youervs](../src/package/inovation.cpp#L2503) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YtYisheAskCard` | 1 | 1 | [YtYisheAsk](../src/package/yitian.cpp#L2532) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YtYisheCard` | 1 | 1 | [YtYisheViewAsSkill](../src/package/yitian.cpp#L2450) | — | [lua/ai/isolated/yitian-ai.lua:927](../lua/ai/isolated/yitian-ai.lua#L927)、[lua/ai/isolated/yitian-ai.lua:955](../lua/ai/isolated/yitian-ai.lua#L955)、[lua/ai/isolated/yitian-ai.lua:960](../lua/ai/isolated/yitian-ai.lua#L960)、[lua/ai/yitian-ai.lua:970](../lua/ai/yitian-ai.lua#L970)、[lua/ai/yitian-ai.lua:998](../lua/ai/yitian-ai.lua#L998)、[lua/ai/yitian-ai.lua:1003](../lua/ai/yitian-ai.lua#L1003) | 需覆寫（技能牌分支） |
| `YuanhuCard` | 1 | 1 | [YuanhuViewAsSkill](../src/package/sp.cpp#L5806) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YueyuanCard` | 1 | 1 | [Yueyuan](../src/package/mobile.cpp#L8295) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `YujueCard` | 1 | 1 | [Yujue](../src/package/ol.cpp#L9615) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhanhuoCard` | 1 | 1 | [Zhanhuo](../src/package/yin.cpp#L1725) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhanshiCard` | 1 | 1 | [Zhanshivs](../src/package/mobile.cpp#L8478) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhanyiCard` | 0 | 1 | [Zhanyi](../src/package/sp.cpp#L2671) | — | [lua/ai/sp-ai.lua:2072](../lua/ai/sp-ai.lua#L2072) | 需覆寫（技能牌分支） |
| `ZhenliangCard` | 0 | 1 | [ZhenliangVS](../src/package/yin.cpp#L1334) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhenweiCard` | 1 | 1 | [ZhenweiViewAsSkill](../src/package/special3v3.cpp#L654) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhibaCard` | 1 | 1 | [ZhibaPindian](../src/package/mountain.cpp#L780) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhigeCard` | 1 | 1 | [Zhige](../src/package/yczh2016.cpp#L1354) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhihengCard` | 1 | 1 | [Zhiheng](../src/package/standard-generals.cpp#L2878) | — | [lua/ai/smart-ai.lua:10642](../lua/ai/smart-ai.lua#L10642)、[lua/ai/smart-ai.lua:10651](../lua/ai/smart-ai.lua#L10651) | 需覆寫（技能牌分支） |
| `ZhijianCard` | 1 | 1 | [Zhijian](../src/package/mountain.cpp#L1160) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhijueCard` | 1 | 1 | [ZhijueVs](../src/package/ol.cpp#L34070) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhilingCard` | 1 | 1 | [Zhiling](../src/package/inovation.cpp#L1736) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhitianCard` | 1 | 1 | [ZhitianVs](../src/package/ol.cpp#L33826) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhongjianCard` | 0 | 1 | [ZhongjianVS](../src/package/yczh2017.cpp#L535) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhongyiCard` | 1 | 1 | [Zhongyi](../src/package/special3v3.cpp#L365) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhoufuCard` | 1 | 1 | [ZhoufuViewAsSkill](../src/package/sp.cpp#L3807) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhufuCard` | 1 | 1 | [ZhufuVS](../src/package/hayate.cpp#L3031) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZhurenCard` | 1 | 1 | [Zhuren](../src/package/tenyear2.cpp#L22250) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZixiCard` | 1 | 1 | [Zixivs](../src/package/tenyear2.cpp#L36173) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `ZiyuanCard` | 1 | 1 | [Ziyuan](../src/package/ol.cpp#L21328) | 未見專用讀者 | — | 需覆寫（技能牌分支） |
| `#` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2443](../lua/ai/huanle-ai.lua#L2443)（前綴）、[lua/ai/huanle-ai.lua:4005](../lua/ai/huanle-ai.lua#L4005)（前綴） | 動態前綴，沒有固定全名 |
| `#DiyXX_Card` | 0 | 0 | — | — | [lua/ai/biaofengold-ai.lua:1488](../lua/ai/biaofengold-ai.lua#L1488) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#Dragon_jiedaoCard` | 0 | 0 | — | — | [lua/ai/Dragon-ai.lua:431](../lua/ai/Dragon-ai.lua#L431) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#FiveFanjian_Card` | 0 | 0 | — | — | [lua/ai/biaofengold-ai.lua:14](../lua/ai/biaofengold-ai.lua#L14) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#FourFanjian_Card` | 0 | 0 | — | — | [lua/ai/biaofengold-ai.lua:853](../lua/ai/biaofengold-ai.lua#L853) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#FourHuoji_Card` | 0 | 0 | — | — | [lua/ai/biaofengold-ai.lua:752](../lua/ai/biaofengold-ai.lua#L752) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#FourTianxiang_Card` | 0 | 0 | — | — | [lua/ai/biaofengold-ai.lua:1184](../lua/ai/biaofengold-ai.lua#L1184) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#Godpoxi` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:55](../lua/ai/NyarzFirst-ai.lua#L55) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:746](../extensions/NyarzFirst.lua#L746) |
| `#JiuziCard` | 0 | 0 | — | — | [lua/ai/isolated/typemoon-ai.lua:158](../lua/ai/isolated/typemoon-ai.lua#L158)、[lua/ai/touhouproject-ai.lua:6316](../lua/ai/touhouproject-ai.lua#L6316)、[lua/ai/typemoon-ai.lua:29](../lua/ai/typemoon-ai.lua#L29) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#LuaFangxianCard` | 0 | 0 | — | — | [lua/ai/isolated/olddiy-ai.lua:539](../lua/ai/isolated/olddiy-ai.lua#L539)、[lua/ai/olddiy-ai.lua:466](../lua/ai/olddiy-ai.lua#L466) | Lua 明設；是否採用取決於產物類型 [extensions/olddiy.lua:1176](../extensions/olddiy.lua#L1176) |
| `#LuaFanjianCard` | 0 | 0 | — | — | [lua/ai/newstar-ai.lua:474](../lua/ai/newstar-ai.lua#L474) | Lua 明設；是否採用取決於產物類型 [extensions/newstar.lua:786](../extensions/newstar.lua#L786) |
| `#LuaFengxiCard` | 0 | 0 | — | — | [lua/ai/LuaOldEnemyGirls-ai.lua:5](../lua/ai/LuaOldEnemyGirls-ai.lua#L5) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#LuaLinluCard` | 0 | 0 | — | — | [lua/ai/LuaOldEnemyGirls-ai.lua:99](../lua/ai/LuaOldEnemyGirls-ai.lua#L99) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#MR_xuanhuo` | 0 | 0 | — | — | [lua/ai/MRmou-ai.lua:164](../lua/ai/MRmou-ai.lua#L164)、[lua/ai/isolated/MRmou-ai.lua:321](../lua/ai/isolated/MRmou-ai.lua#L321) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#PlusChenggui` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:2297](../lua/ai/biaofeng-ai.lua#L2297) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:6642](../extensions/biaofeng.lua#L6642) |
| `#PlusDuocheng_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:2688](../lua/ai/biaofeng-ai.lua#L2688) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:7222](../extensions/biaofeng.lua#L7222) |
| `#PlusFanjian_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:2604](../lua/ai/biaofeng-ai.lua#L2604) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:6891](../extensions/biaofeng.lua#L6891) |
| `#PlusJieyin_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:3167](../lua/ai/biaofeng-ai.lua#L3167) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:8218](../extensions/biaofeng.lua#L8218) |
| `#PlusKurou_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:2901](../lua/ai/biaofeng-ai.lua#L2901) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:7756](../extensions/biaofeng.lua#L7756) |
| `#PlusMizhao_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:4277](../lua/ai/biaofeng-ai.lua#L4277) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:11080](../extensions/biaofeng.lua#L11080) |
| `#PlusPaoxiao_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:1802](../lua/ai/biaofeng-ai.lua#L1802) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:5028](../extensions/biaofeng.lua#L5028) |
| `#PlusXuanhu_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:3851](../lua/ai/biaofeng-ai.lua#L3851) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:10035](../extensions/biaofeng.lua#L10035) |
| `#PlusZenhui_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:3566](../lua/ai/biaofeng-ai.lua#L3566) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:9489](../extensions/biaofeng.lua#L9489) |
| `#PlusZhiguo_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:1410](../lua/ai/biaofeng-ai.lua#L1410) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:4147](../extensions/biaofeng.lua#L4147) |
| `#PlusZhiheng_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:2398](../lua/ai/biaofeng-ai.lua#L2398)、[lua/ai/biaofeng-ai.lua:2595](../lua/ai/biaofeng-ai.lua#L2595) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:6759](../extensions/biaofeng.lua#L6759) |
| `#PlusZhiren_Card` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:4486](../lua/ai/biaofeng-ai.lua#L4486) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:11731](../extensions/biaofeng.lua#L11731) |
| `#RLiwaCard` | 0 | 0 | — | — | [lua/ai/christmas-ai.lua:10](../lua/ai/christmas-ai.lua#L10) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#Sdorica_MiLingCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:7269](../lua/ai/htms-ai.lua#L7269)、[lua/ai/isolated/htms-ai.lua:7361](../lua/ai/isolated/htms-ai.lua#L7361) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:24953](../extensions/htms.lua#L24953) |
| `#SevenChuanJiao` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:7600](../lua/ai/biaofeng-ai.lua#L7600) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:17566](../extensions/biaofeng.lua#L17566) |
| `#SevenFenLiang` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:7112](../lua/ai/biaofeng-ai.lua#L7112) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#SevenFengPing` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:7648](../lua/ai/biaofeng-ai.lua#L7648) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:17713](../extensions/biaofeng.lua#L17713) |
| `#SevenLuanZheng` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:7551](../lua/ai/biaofeng-ai.lua#L7551) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:17390](../extensions/biaofeng.lua#L17390) |
| `#SevenZhaoXiang` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:6813](../lua/ai/biaofeng-ai.lua#L6813) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:16123](../extensions/biaofeng.lua#L16123) |
| `#SevenZhengBian` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:7280](../lua/ai/biaofeng-ai.lua#L7280) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:17076](../extensions/biaofeng.lua#L17076) |
| `#SixChouzuanCard` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:5231](../lua/ai/biaofeng-ai.lua#L5231) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:13211](../extensions/biaofeng.lua#L13211) |
| `#SixChunlaoCard` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:6158](../lua/ai/biaofeng-ai.lua#L6158) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:15343](../extensions/biaofeng.lua#L15343) |
| `#SixMiBian` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:6505](../lua/ai/biaofeng-ai.lua#L6505) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:15696](../extensions/biaofeng.lua#L15696) |
| `#SixSanceCard` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:5702](../lua/ai/biaofeng-ai.lua#L5702) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:14192](../extensions/biaofeng.lua#L14192) |
| `#SixTaichenCard` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:5359](../lua/ai/biaofeng-ai.lua#L5359) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:13434](../extensions/biaofeng.lua#L13434) |
| `#SixWuzhiCard` | 0 | 0 | — | — | [lua/ai/biaofeng-ai.lua:5912](../lua/ai/biaofeng-ai.lua#L5912) | Lua 明設；是否採用取決於產物類型 [extensions/biaofeng.lua:14554](../extensions/biaofeng.lua#L14554) |
| `#TH_AllMUserCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4528](../lua/ai/touhouproject-ai.lua#L4528) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#TH_BadFortuneCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3126](../lua/ai/touhouproject-ai.lua#L3126) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:3872](../extensions/touhouproject.lua#L3872) |
| `#TH_CosmicMarionnetteCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4363](../lua/ai/touhouproject-ai.lua#L4363) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6079](../extensions/touhouproject.lua#L6079) |
| `#TH_ForbiddenFruitsCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:481](../lua/ai/touhouproject-ai.lua#L481) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:486](../extensions/touhouproject.lua#L486) |
| `#TH_GalacticIllusionCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4298](../lua/ai/touhouproject-ai.lua#L4298) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6047](../extensions/touhouproject.lua#L6047) |
| `#TH_GreatestCautionCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4264](../lua/ai/touhouproject-ai.lua#L4264) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6006](../extensions/touhouproject.lua#L6006) |
| `#TH_HeartBreakCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:869](../lua/ai/touhouproject-ai.lua#L869) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1023](../extensions/touhouproject.lua#L1023) |
| `#TH_HypnosisCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3716](../lua/ai/touhouproject-ai.lua#L3716) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:5103](../extensions/touhouproject.lua#L5103) |
| `#TH_LifeGameCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2227](../lua/ai/touhouproject-ai.lua#L2227) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:2823](../extensions/touhouproject.lua#L2823) |
| `#TH_MasterSparkCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2792](../lua/ai/touhouproject-ai.lua#L2792) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:3753](../extensions/touhouproject.lua#L3753) |
| `#TH_Miracle_GodsWindCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:1747](../lua/ai/touhouproject-ai.lua#L1747) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1851](../extensions/touhouproject.lua#L1851) |
| `#TH_MiracleofOtensuiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3234](../lua/ai/touhouproject-ai.lua#L3234) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4109](../extensions/touhouproject.lua#L4109) |
| `#TH_MoreUnscientificCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5571](../lua/ai/touhouproject-ai.lua#L5571) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7896](../extensions/touhouproject.lua#L7896) |
| `#TH_NazrinPendulumCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5004](../lua/ai/touhouproject-ai.lua#L5004) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6941](../extensions/touhouproject.lua#L6941) |
| `#TH_PhilosophersStoneCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4451](../lua/ai/touhouproject-ai.lua#L4451) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6178](../extensions/touhouproject.lua#L6178) |
| `#TH_ScarletShootCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:899](../lua/ai/touhouproject-ai.lua#L899) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1117](../extensions/touhouproject.lua#L1117) |
| `#TH_ScienceCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5456](../lua/ai/touhouproject-ai.lua#L5456) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7777](../extensions/touhouproject.lua#L7777) |
| `#TH_SositeCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:607](../lua/ai/touhouproject-ai.lua#L607) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:645](../extensions/touhouproject.lua#L645) |
| `#TH_SpearTheGungnirCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:947](../lua/ai/touhouproject-ai.lua#L947) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1298](../extensions/touhouproject.lua#L1298) |
| `#TH_TerribleSouvenirCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3688](../lua/ai/touhouproject-ai.lua#L3688) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4967](../extensions/touhouproject.lua#L4967) |
| `#TH_UmbrellaCycloneCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5357](../lua/ai/touhouproject-ai.lua#L5357) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7494](../extensions/touhouproject.lua#L7494) |
| `#TH_UnilateralContractCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3412](../lua/ai/touhouproject-ai.lua#L3412)、[lua/ai/touhouproject-ai.lua:3418](../lua/ai/touhouproject-ai.lua#L3418)、[lua/ai/touhouproject-ai.lua:3430](../lua/ai/touhouproject-ai.lua#L3430)、[lua/ai/touhouproject-ai.lua:3599](../lua/ai/touhouproject-ai.lua#L3599) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4742](../extensions/touhouproject.lua#L4742) |
| `#TH_UnscientificCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5513](../lua/ai/touhouproject-ai.lua#L5513) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7830](../extensions/touhouproject.lua#L7830) |
| `#TH_Wonder_NwOBNSCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:1690](../lua/ai/touhouproject-ai.lua#L1690) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1752](../extensions/touhouproject.lua#L1752) |
| `#TH_chao9CARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3623](../lua/ai/touhouproject-ai.lua#L3623) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4860](../extensions/touhouproject.lua#L4860) |
| `#TH_chaorenCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5409](../lua/ai/touhouproject-ai.lua#L5409) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7601](../extensions/touhouproject.lua#L7601) |
| `#TH_erdaoliuCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:1957](../lua/ai/touhouproject-ai.lua#L1957) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:2250](../extensions/touhouproject.lua#L2250) |
| `#TH_huaidiaoCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:690](../lua/ai/touhouproject-ai.lua#L690) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:762](../extensions/touhouproject.lua#L762) |
| `#TH_huanghuoCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5796](../lua/ai/touhouproject-ai.lua#L5796) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:8376](../extensions/touhouproject.lua#L8376) |
| `#TH_liandemaihuoCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3876](../lua/ai/touhouproject-ai.lua#L3876) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:5385](../extensions/touhouproject.lua#L5385) |
| `#TH_lordskillCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5994](../lua/ai/touhouproject-ai.lua#L5994) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#TH_lordskill_subCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5905](../lua/ai/touhouproject-ai.lua#L5905) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:8550](../extensions/touhouproject.lua#L8550) |
| `#TH_menghuanpaoyingCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3502](../lua/ai/touhouproject-ai.lua#L3502) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4619](../extensions/touhouproject.lua#L4619) |
| `#TH_mifengCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5654](../lua/ai/touhouproject-ai.lua#L5654) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:8046](../extensions/touhouproject.lua#L8046) |
| `#TH_mshiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:4590](../lua/ai/touhouproject-ai.lua#L4590) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:6335](../extensions/touhouproject.lua#L6335) |
| `#TH_nantiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2009](../lua/ai/touhouproject-ai.lua#L2009) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:2493](../extensions/touhouproject.lua#L2493) |
| `#TH_paratrooperCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5273](../lua/ai/touhouproject-ai.lua#L5273) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7421](../extensions/touhouproject.lua#L7421) |
| `#TH_renguiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:1921](../lua/ai/touhouproject-ai.lua#L1921) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:2161](../extensions/touhouproject.lua#L2161) |
| `#TH_shengyusiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3444](../lua/ai/touhouproject-ai.lua#L3444) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:4472](../extensions/touhouproject.lua#L4472) |
| `#TH_shenjiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5749](../lua/ai/touhouproject-ai.lua#L5749) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:8302](../extensions/touhouproject.lua#L8302) |
| `#TH_shenlingdayuzhouCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5695](../lua/ai/touhouproject-ai.lua#L5695) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:8238](../extensions/touhouproject.lua#L8238) |
| `#TH_shishenCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:3432](../lua/ai/touhouproject-ai.lua#L3432) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#TH_thethiefmarisaCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2880](../lua/ai/touhouproject-ai.lua#L2880) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:3784](../extensions/touhouproject.lua#L3784) |
| `#TH_wenwenxinwenCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2598](../lua/ai/touhouproject-ai.lua#L2598) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:3326](../extensions/touhouproject.lua#L3326) |
| `#TH_wugufengdengCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:1162](../lua/ai/touhouproject-ai.lua#L1162) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1702](../extensions/touhouproject.lua#L1702) |
| `#TH_xingtaiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:923](../lua/ai/touhouproject-ai.lua#L923) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:1405](../extensions/touhouproject.lua#L1405) |
| `#TH_yinhexiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:5425](../lua/ai/touhouproject-ai.lua#L5425) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:7682](../extensions/touhouproject.lua#L7682) |
| `#TH_yuetubingqiCARD` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:2360](../lua/ai/touhouproject-ai.lua#L2360) | Lua 明設；是否採用取決於產物類型 [extensions/touhouproject.lua:2902](../extensions/touhouproject.lua#L2902) |
| `#XiansiZHCMTCard` | 0 | 0 | — | — | [lua/ai/zhenghuoCMT-ai.lua:92](../lua/ai/zhenghuoCMT-ai.lua#L92) | Lua 明設；是否採用取決於產物類型 [extensions/zhenghuoCMT.lua:700](../extensions/zhenghuoCMT.lua#L700) |
| `#XiansiZHCMTSlashCard` | 0 | 0 | — | — | [lua/ai/zhenghuoCMT-ai.lua:132](../lua/ai/zhenghuoCMT-ai.lua#L132) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ZhongliCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:827](../lua/ai/legends-ai.lua#L827) | Lua 明設；是否採用取決於產物類型 [extensions/legends.lua:3851](../extensions/legends.lua#L3851) |
| `#aoyi` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2560](../lua/ai/gaoda-ai.lua#L2560) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#barakurosaku` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3691](../lua/ai/isolated/yuri-ai.lua#L3691)、[lua/ai/yuri-ai.lua:3959](../lua/ai/yuri-ai.lua#L3959) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:14651](../extensions/yuri.lua#L14651) |
| `#bf_nos_tiaodu` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:1981](../lua/ai/extra-ai.lua#L1981) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#bf_qice` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:1702](../lua/ai/extra-ai.lua#L1702)、[lua/ai/extra-ai.lua:1750](../lua/ai/extra-ai.lua#L1750) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#bianxing` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:714](../lua/ai/gaoda-ai.lua#L714)、[lua/ai/gaoda-ai.lua:803](../lua/ai/gaoda-ai.lua#L803) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:3185](../extensions/gaoda.lua#L3185) |
| `#blood_hj` | 0 | 0 | — | — | [lua/ai/blood-ai.lua:26](../lua/ai/blood-ai.lua#L26) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#boss_miehou` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:7020](../lua/ai/gaoda-ai.lua#L7020) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#caoduoCard` | 0 | 0 | — | — | [lua/ai/mcompetition-ai.lua:321](../lua/ai/mcompetition-ai.lua#L321) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#changgui` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:2856](../lua/ai/htms-ai.lua#L2856)、[lua/ai/isolated/htms-ai.lua:2997](../lua/ai/isolated/htms-ai.lua#L2997) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:11704](../extensions/htms.lua#L11704) |
| `#diancp` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:774](../lua/ai/htms-ai.lua#L774)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#diy_k_meihun` | 0 | 0 | — | — | [lua/ai/GeniusPackageGod-ai.lua:1359](../lua/ai/GeniusPackageGod-ai.lua#L1359)、[lua/ai/GeniusPackageGod-ai.lua:1408](../lua/ai/GeniusPackageGod-ai.lua#L1408)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1492](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1492)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1541](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1541) | Lua 明設；是否採用取決於產物類型 [extensions/genius.lua:4989](../extensions/genius.lua#L4989) |
| `#dyizheng` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:2004](../lua/ai/NyarzFirst-ai.lua#L2004) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:5322](../extensions/NyarzFirst.lua#L5322) |
| `#efusha` | 0 | 0 | — | — | [lua/ai/emjr-ai.lua:6](../lua/ai/emjr-ai.lua#L6) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#eryu` | 0 | 0 | — | — | [lua/ai/dmpkancolle-ai.lua:659](../lua/ai/dmpkancolle-ai.lua#L659) | Lua 明設；是否採用取決於產物類型 [extensions/dmpkancolle.lua:1029](../extensions/dmpkancolle.lua#L1029) |
| `#etiaoboCard` | 0 | 0 | — | — | [lua/ai/emjr-ai.lua:342](../lua/ai/emjr-ai.lua#L342) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#exqiangwu` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:940](../lua/ai/NyarzFirst-ai.lua#L940) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:3146](../extensions/NyarzFirst.lua#L3146) |
| `#eyanshouCard` | 0 | 0 | — | — | [lua/ai/emjr-ai.lua:204](../lua/ai/emjr-ai.lua#L204) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#f_bawangCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:905](../lua/ai/fcDIY-ai.lua#L905)、[lua/ai/fcDIY-ai.lua:924](../lua/ai/fcDIY-ai.lua#L924) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:4086](../extensions/fcDIY.lua#L4086) |
| `#f_beifaCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:456](../lua/ai/fcDIY-ai.lua#L456)、[lua/ai/fcDIY-ai.lua:505](../lua/ai/fcDIY-ai.lua#L505) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:1623](../extensions/fcDIY.lua#L1623) |
| `#f_dingjunCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:793](../lua/ai/fcDIY-ai.lua#L793)、[lua/ai/fcDIY-ai.lua:798](../lua/ai/fcDIY-ai.lua#L798) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#f_diyuxiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:1001](../lua/ai/fcDIY-ai.lua#L1001) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#f_doufaCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:969](../lua/ai/fcDIY-ai.lua#L969) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:4467](../extensions/fcDIY.lua#L4467) |
| `#f_gengzhongCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:1507](../lua/ai/fcDIY-ai.lua#L1507)、[lua/ai/fcDIY-ai.lua:1526](../lua/ai/fcDIY-ai.lua#L1526) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:6585](../extensions/fcDIY.lua#L6585) |
| `#f_huoxinCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:33](../lua/ai/fcDIY-ai.lua#L33) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:149](../extensions/fcDIY.lua#L149) |
| `#f_renyiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:691](../lua/ai/fcDIY-ai.lua#L691)、[lua/ai/fcDIY-ai.lua:696](../lua/ai/fcDIY-ai.lua#L696) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:2810](../extensions/fcDIY.lua#L2810) |
| `#f_shenlinCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:333](../lua/ai/fcDIY-ai.lua#L333)、[lua/ai/fcDIY-ai.lua:380](../lua/ai/fcDIY-ai.lua#L380) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:1209](../extensions/fcDIY.lua#L1209) |
| `#f_shennuCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:402](../lua/ai/fcDIY-ai.lua#L402) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:1339](../extensions/fcDIY.lua#L1339) |
| `#fanshe` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2106](../lua/ai/gaoda-ai.lua#L2106) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:6841](../extensions/gaoda.lua#L6841) |
| `#fatechongshu_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:2364](../lua/ai/fate-ai.lua#L2364) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatechuyi_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:1199](../lua/ai/fate-ai.lua#L1199) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatefanshi_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:987](../lua/ai/fate-ai.lua#L987) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fateheijian_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:900](../lua/ai/fate-ai.lua#L900) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatejuntuan_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:1980](../lua/ai/fate-ai.lua#L1980) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fateloli_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:649](../lua/ai/fate-ai.lua#L649) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatemoshu_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:1938](../lua/ai/fate-ai.lua#L1938) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fateqiuzhan_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:214](../lua/ai/fate-ai.lua#L214) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatesiji_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:2198](../lua/ai/fate-ai.lua#L2198)（註）、[lua/ai/fate-ai.lua:2221](../lua/ai/fate-ai.lua#L2221)（註）、[lua/ai/fate-ai.lua:2264](../lua/ai/fate-ai.lua#L2264) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatetiangong_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:347](../lua/ai/fate-ai.lua#L347) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fatexinyin_card` | 0 | 0 | — | — | [lua/ai/fate-ai.lua:1013](../lua/ai/fate-ai.lua#L1013) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fcgongxinCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:1108](../lua/ai/fcDIY-ai.lua#L1108) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:5318](../extensions/fcDIY.lua#L5318) |
| `#fcj_jianjieCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:3729](../lua/ai/fcDIY-ai.lua#L3729)、[lua/ai/fcDIY-ai.lua:3734](../lua/ai/fcDIY-ai.lua#L3734)、[lua/ai/isolated/fcDIY-ai.lua:4120](../lua/ai/isolated/fcDIY-ai.lua#L4120)、[lua/ai/isolated/fcDIY-ai.lua:4125](../lua/ai/isolated/fcDIY-ai.lua#L4125) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:14630](../extensions/fcDIY.lua#L14630) |
| `#fcj_pingcaiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:3266](../lua/ai/fcDIY-ai.lua#L3266) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:13256](../extensions/fcDIY.lua#L13256) |
| `#fcj_sanchenCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:4324](../lua/ai/fcDIY-ai.lua#L4324)、[lua/ai/fcDIY-ai.lua:4329](../lua/ai/fcDIY-ai.lua#L4329)、[lua/ai/isolated/fcDIY-ai.lua:4702](../lua/ai/isolated/fcDIY-ai.lua#L4702)、[lua/ai/isolated/fcDIY-ai.lua:4707](../lua/ai/isolated/fcDIY-ai.lua#L4707) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:16983](../extensions/fcDIY.lua#L16983) |
| `#fcj_shanxiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:4264](../lua/ai/fcDIY-ai.lua#L4264)、[lua/ai/fcDIY-ai.lua:4285](../lua/ai/fcDIY-ai.lua#L4285) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:16630](../extensions/fcDIY.lua#L16630) |
| `#fcmk_jlsg_meihuoCard` | 0 | 0 | — | — | [lua/ai/mojiang-ai.lua:442](../lua/ai/mojiang-ai.lua#L442)、[lua/ai/mojiang-ai.lua:476](../lua/ai/mojiang-ai.lua#L476) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fcmoumingceCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:5701](../lua/ai/fcDIY-ai.lua#L5701) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#fcmouyijueCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:5114](../lua/ai/fcDIY-ai.lua#L5114)、[lua/ai/fcDIY-ai.lua:5154](../lua/ai/fcDIY-ai.lua#L5154) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:20894](../extensions/fcDIY.lua#L20894) |
| `#feihujueCard` | 0 | 0 | — | — | [lua/ai/feiDIY-ai.lua:304](../lua/ai/feiDIY-ai.lua#L304) | Lua 明設；是否採用取決於產物類型 [extensions/feiDIY.lua:514](../extensions/feiDIY.lua#L514) |
| `#feilangduoCard` | 0 | 0 | — | — | [lua/ai/feiDIY-ai.lua:338](../lua/ai/feiDIY-ai.lua#L338) | Lua 明設；是否採用取決於產物類型 [extensions/feiDIY.lua:604](../extensions/feiDIY.lua#L604) |
| `#feils2` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:2675](../lua/ai/htms-ai.lua#L2675)、[lua/ai/isolated/htms-ai.lua:2813](../lua/ai/isolated/htms-ai.lua#L2813) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:11065](../extensions/htms.lua#L11065) |
| `#feiyanjunCard` | 0 | 0 | — | — | [lua/ai/feiDIY-ai.lua:705](../lua/ai/feiDIY-ai.lua#L705) | Lua 明設；是否採用取決於產物類型 [extensions/feiDIY.lua:1267](../extensions/feiDIY.lua#L1267) |
| `#feizuijiaoCard` | 0 | 0 | — | — | [lua/ai/feiDIY-ai.lua:602](../lua/ai/feiDIY-ai.lua#L602) | Lua 明設；是否採用取決於產物類型 [extensions/feiDIY.lua:1086](../extensions/feiDIY.lua#L1086) |
| `#fengong` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5204](../lua/ai/gaoda-ai.lua#L5204)、[lua/ai/gaoda-ai.lua:5231](../lua/ai/gaoda-ai.lua#L5231) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:16469](../extensions/gaoda.lua#L16469) |
| `#fengwang` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:178](../lua/ai/htms-ai.lua#L178)、[lua/ai/isolated/htms-ai.lua:373](../lua/ai/isolated/htms-ai.lua#L373) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:3318](../extensions/htms.lua#L3318) |
| `#franklyCard` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:5432](../lua/ai/isolated/yuri-ai.lua#L5432)、[lua/ai/yuri-ai.lua:5805](../lua/ai/yuri-ai.lua#L5805) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:6302](../extensions/yuri.lua#L6302) |
| `#gaoda_zhufu` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:6519](../lua/ai/gaoda-ai.lua#L6519) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:19776](../extensions/gaoda.lua#L19776) |
| `#gd_zezhu` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:65](../lua/ai/extra-ai.lua#L65) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#geasstarget` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:1951](../lua/ai/htms-ai.lua#L1951)、[lua/ai/isolated/htms-ai.lua:2089](../lua/ai/isolated/htms-ai.lua#L2089) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:8824](../extensions/htms.lua#L8824) |
| `#godgongxin` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:846](../lua/ai/NyarzFirst-ai.lua#L846) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:1324](../extensions/NyarzFirst.lua#L1324) |
| `#gomaoku` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:5290](../lua/ai/isolated/yuri-ai.lua#L5290)、[lua/ai/yuri-ai.lua:5655](../lua/ai/yuri-ai.lua#L5655) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:17624](../extensions/yuri.lua#L17624) |
| `#guancha` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:1621](../lua/ai/htms-ai.lua#L1621)、[lua/ai/isolated/htms-ai.lua:1763](../lua/ai/isolated/htms-ai.lua#L1763) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:6944](../extensions/htms.lua#L6944) |
| `#guangzijupaoCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:3344](../lua/ai/htms-ai.lua#L3344)、[lua/ai/isolated/htms-ai.lua:3493](../lua/ai/isolated/htms-ai.lua#L3493) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:12997](../extensions/htms.lua#L12997) |
| `#guyan` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:5551](../lua/ai/meizl-ai.lua#L5551) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:14148](../extensions/meizl.lua#L14148) |
| `#handsonicCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:479](../lua/ai/htms-ai.lua#L479)、[lua/ai/isolated/htms-ai.lua:669](../lua/ai/isolated/htms-ai.lua#L669) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:3885](../extensions/htms.lua#L3885) |
| `#hd_beijinCard` | 0 | 0 | — | — | [lua/ai/huodong-ai.lua:125](../lua/ai/huodong-ai.lua#L125) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hd_cuirenCard` | 0 | 0 | — | — | [lua/ai/huodong-ai.lua:23](../lua/ai/huodong-ai.lua#L23) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#heg_jinghe` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:1653](../lua/ai/extra-ai.lua#L1653) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#heihua` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:2871](../lua/ai/htms-ai.lua#L2871)、[lua/ai/isolated/htms-ai.lua:3010](../lua/ai/isolated/htms-ai.lua#L3010) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:11784](../extensions/htms.lua#L11784) |
| `#hl_qingzhanCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:802](../lua/ai/huanle-ai.lua#L802) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hljx_lijianCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:6001](../lua/ai/huanle-ai.lua#L6001) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hljx_qingnangCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1694](../lua/ai/huanle-ai.lua#L1694) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hljx_sanyaoCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:7179](../lua/ai/huanle-ai.lua#L7179) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_anguoCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:3947](../lua/ai/huanle-ai.lua#L3947) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_duliangCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:3970](../lua/ai/huanle-ai.lua#L3970) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_feijunCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:4410](../lua/ai/huanle-ai.lua#L4410) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_guolunCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2959](../lua/ai/huanle-ai.lua#L2959) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_heqiaCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2865](../lua/ai/huanle-ai.lua#L2865) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_huoxinCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:6020](../lua/ai/huanle-ai.lua#L6020) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_jieyin_sunshangxiang3Card` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2499](../lua/ai/huanle-ai.lua#L2499) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_jizhongCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:3202](../lua/ai/huanle-ai.lua#L3202) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_kuangfuCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:4321](../lua/ai/huanle-ai.lua#L4321) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_lianjiCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:4371](../lua/ai/huanle-ai.lua#L4371) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_lihunCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:6012](../lua/ai/huanle-ai.lua#L6012) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_manwangCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2734](../lua/ai/huanle-ai.lua#L2734) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_mizhaoCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1286](../lua/ai/huanle-ai.lua#L1286) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_mubingCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:3334](../lua/ai/huanle-ai.lua#L3334) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_qujiCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1943](../lua/ai/huanle-ai.lua#L1943) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_shanxiCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:6054](../lua/ai/huanle-ai.lua#L6054) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_weikuiCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:3631](../lua/ai/huanle-ai.lua#L3631) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_wuyuanCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:5001](../lua/ai/huanle-ai.lua#L5001) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#hlxg_xuehenCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1140](../lua/ai/huanle-ai.lua#L1140) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#htms_zangsongCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:70](../lua/ai/htms-ai.lua#L70)、[lua/ai/isolated/htms-ai.lua:264](../lua/ai/isolated/htms-ai.lua#L264) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:2796](../extensions/htms.lua#L2796) |
| `#hubi` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:4208](../lua/ai/gaoda-ai.lua#L4208) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:13164](../extensions/gaoda.lua#L13164) |
| `#hujuzhihengCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:101](../lua/ai/hunlie-ai.lua#L101) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#imbaCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:4759](../lua/ai/fcDIY-ai.lua#L4759) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:18833](../extensions/fcDIY.lua#L18833) |
| `#jfTakeCard` | 0 | 0 | — | — | [lua/ai/du-ai.lua:20](../lua/ai/du-ai.lua#L20)、[lua/ai/du-ai.lua:35](../lua/ai/du-ai.lua#L35) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#jfxl` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:1381](../lua/ai/htms-ai.lua#L1381)、[lua/ai/isolated/htms-ai.lua:1524](../lua/ai/isolated/htms-ai.lua#L1524) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:6413](../extensions/htms.lua#L6413) |
| `#jibanhyCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:5080](../lua/ai/htms-ai.lua#L5080)、[lua/ai/isolated/htms-ai.lua:5197](../lua/ai/isolated/htms-ai.lua#L5197) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#jidong` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5199](../lua/ai/gaoda-ai.lua#L5199)、[lua/ai/gaoda-ai.lua:5201](../lua/ai/gaoda-ai.lua#L5201) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:16391](../extensions/gaoda.lua#L16391) |
| `#jishaCard` | 0 | 0 | — | — | [lua/ai/typemoon-ai.lua:123](../lua/ai/typemoon-ai.lua#L123) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#jiujideqiyuan` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:996](../lua/ai/htms-ai.lua#L996)、[lua/ai/isolated/htms-ai.lua:1156](../lua/ai/isolated/htms-ai.lua#L1156) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:5632](../extensions/htms.lua#L5632) |
| `#jlsgguiyuanCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:6266](../lua/ai/hunlie-ai.lua#L6266)、[lua/ai/hunlie-ai.lua:6271](../lua/ai/hunlie-ai.lua#L6271) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kanchi` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3584](../lua/ai/isolated/yuri-ai.lua#L3584)、[lua/ai/yuri-ai.lua:3847](../lua/ai/yuri-ai.lua#L3847) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:14454](../extensions/yuri.lua#L14454) |
| `#kechengjinmieCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1679](../lua/ai/kearjsrgqi-ai.lua#L1679) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kefanmaoCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:94](../lua/ai/kearcane-ai.lua#L94) | Lua 明設；是否採用取決於產物類型 [extensions/kearcane.lua:765](../extensions/kearcane.lua#L765) |
| `#keguangfuCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:538](../lua/ai/kearcane-ai.lua#L538) | Lua 明設；是否採用取決於產物類型 [extensions/kearcane.lua:3031](../extensions/kearcane.lua#L3031) |
| `#keguishouyeCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:478](../lua/ai/isolated/keguibao-ai.lua#L478)、[lua/ai/keguibao-ai.lua:333](../lua/ai/keguibao-ai.lua#L333) | Lua 明設；是否採用取決於產物類型 [extensions/keguibao.lua:720](../extensions/keguibao.lua#L720) |
| `#kehechiyingCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:4177](../lua/ai/kearjsrgqi-ai.lua#L4177)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kehechushiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3566](../lua/ai/kearjsrgqi-ai.lua#L3566) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kehejinfaCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3683](../lua/ai/kearjsrgqi-ai.lua#L3683) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kehuisuanCard` | 0 | 0 | — | — | [lua/ai/sihaigaizao-ai.lua:5](../lua/ai/sihaigaizao-ai.lua#L5) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keishoukaki` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:4953](../lua/ai/isolated/yuri-ai.lua#L4953)、[lua/ai/yuri-ai.lua:5297](../lua/ai/yuri-ai.lua#L5297) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kejieguishouyeCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:1055](../lua/ai/isolated/keguibao-ai.lua#L1055)、[lua/ai/keguibao-ai.lua:895](../lua/ai/keguibao-ai.lua#L895) | Lua 明設；是否採用取決於產物類型 [extensions/keguibao.lua:2556](../extensions/keguibao.lua#L2556) |
| `#kejieguizhashiCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:767](../lua/ai/isolated/keguibao-ai.lua#L767)、[lua/ai/keguibao-ai.lua:617](../lua/ai/keguibao-ai.lua#L617) | Lua 明設；是否採用取決於產物類型 [extensions/keguibao.lua:1447](../extensions/keguibao.lua#L1447) |
| `#kejieshengzhuihunCard` | 0 | 0 | — | — | [lua/ai/keshengbao-ai.lua:378](../lua/ai/keshengbao-ai.lua#L378)、[lua/ai/keshengbao-ai.lua:397](../lua/ai/keshengbao-ai.lua#L397)、[lua/ai/keshengbao-ai.lua:450](../lua/ai/keshengbao-ai.lua#L450) | Lua 明設；是否採用取決於產物類型 [extensions/keshengbao.lua:1233](../extensions/keshengbao.lua#L1233) |
| `#kejiexianfenshenCard` | 0 | 0 | — | — | [lua/ai/isolated/kexianbao-ai.lua:582](../lua/ai/isolated/kexianbao-ai.lua#L582)、[lua/ai/isolated/kexianbao-ai.lua:604](../lua/ai/isolated/kexianbao-ai.lua#L604)、[lua/ai/isolated/kexianbao-ai.lua:611](../lua/ai/isolated/kexianbao-ai.lua#L611)、[lua/ai/kexianbao-ai.lua:651](../lua/ai/kexianbao-ai.lua#L651)、[lua/ai/kexianbao-ai.lua:673](../lua/ai/kexianbao-ai.lua#L673)、[lua/ai/kexianbao-ai.lua:680](../lua/ai/kexianbao-ai.lua#L680) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kejieyaoquwuCard` | 0 | 0 | — | — | [lua/ai/keyaobao-ai.lua:638](../lua/ai/keyaobao-ai.lua#L638)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keliezhenCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:165](../lua/ai/kearnews-ai.lua#L165) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:3083](../extensions/kearnews.lua#L3083) |
| `#kenewchengxiangCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:934](../lua/ai/kearnews-ai.lua#L934) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:5392](../extensions/kearnews.lua#L5392) |
| `#kenewgirlbuguanCard` | 0 | 0 | — | — | [lua/ai/kearwangushengxiang-ai.lua:509](../lua/ai/kearwangushengxiang-ai.lua#L509) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kenewgirlchenjiCard` | 0 | 0 | — | — | [lua/ai/kearwangushengxiang-ai.lua:710](../lua/ai/kearwangushengxiang-ai.lua#L710) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kenewgirljuzhongCard` | 0 | 0 | — | — | [lua/ai/kearwangushengxiang-ai.lua:626](../lua/ai/kearwangushengxiang-ai.lua#L626) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kenewqieshuiCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1631](../lua/ai/kearnews-ai.lua#L1631) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:6957](../extensions/kearnews.lua#L6957) |
| `#kenewsangzhiCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1332](../lua/ai/kearnews-ai.lua#L1332)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kenewwangmiuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1823](../lua/ai/kearnews-ai.lua#L1823) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:6762](../extensions/kearnews.lua#L6762) |
| `#kenewzahuoCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1399](../lua/ai/kearnews-ai.lua#L1399) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keolqingyiCard` | 0 | 0 | — | — | [lua/ai/newgenerals-ai.lua:1547](../lua/ai/newgenerals-ai.lua#L1547) | Lua 明設；是否採用取決於產物類型 [extensions/newgenerals.lua:3185](../extensions/newgenerals.lua#L3185) |
| `#keqiangwuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1073](../lua/ai/kearnews-ai.lua#L1073) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:6241](../extensions/kearnews.lua#L6241) |
| `#keqiguanhuoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:429](../lua/ai/kearjsrgqi-ai.lua#L429)（註）、[lua/ai/kearjsrgqi-ai.lua:443](../lua/ai/kearjsrgqi-ai.lua#L443) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keqilianzhuCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:245](../lua/ai/kearjsrgqi-ai.lua#L245) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keqishelunCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:967](../lua/ai/kearjsrgqi-ai.lua#L967) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kequshangCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:377](../lua/ai/kearnews-ai.lua#L377) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:3790](../extensions/kearnews.lua#L3790) |
| `#keshenghuixueCard` | 0 | 0 | — | — | [lua/ai/keshengbao-ai.lua:208](../lua/ai/keshengbao-ai.lua#L208) | Lua 明設；是否採用取決於產物類型 [extensions/keshengbao.lua:300](../extensions/keshengbao.lua#L300) |
| `#keshengzhuihunCard` | 0 | 0 | — | — | [lua/ai/keshengbao-ai.lua:297](../lua/ai/keshengbao-ai.lua#L297) | Lua 明設；是否採用取決於產物類型 [extensions/keshengbao.lua:335](../extensions/keshengbao.lua#L335) |
| `#kesuniCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:889](../lua/ai/kearnews-ai.lua#L889) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:5220](../extensions/kearnews.lua#L5220) |
| `#ketiaoxinCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1241](../lua/ai/kearnews-ai.lua#L1241) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:1874](../extensions/kearnews.lua#L1874) |
| `#kexianchanxinCard` | 0 | 0 | — | — | [lua/ai/isolated/kexianbao-ai.lua:270](../lua/ai/isolated/kexianbao-ai.lua#L270)、[lua/ai/isolated/kexianbao-ai.lua:293](../lua/ai/isolated/kexianbao-ai.lua#L293)、[lua/ai/isolated/kexianbao-ai.lua:300](../lua/ai/isolated/kexianbao-ai.lua#L300)、[lua/ai/kexianbao-ai.lua:333](../lua/ai/kexianbao-ai.lua#L333)、[lua/ai/kexianbao-ai.lua:356](../lua/ai/kexianbao-ai.lua#L356)、[lua/ai/kexianbao-ai.lua:363](../lua/ai/kexianbao-ai.lua#L363) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kexianfenshenCard` | 0 | 0 | — | — | [lua/ai/isolated/kexianbao-ai.lua:542](../lua/ai/isolated/kexianbao-ai.lua#L542)、[lua/ai/isolated/kexianbao-ai.lua:560](../lua/ai/isolated/kexianbao-ai.lua#L560)、[lua/ai/kexianbao-ai.lua:613](../lua/ai/kexianbao-ai.lua#L613)、[lua/ai/kexianbao-ai.lua:631](../lua/ai/kexianbao-ai.lua#L631) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#keyanzhuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:797](../lua/ai/kearnews-ai.lua#L797) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:4761](../extensions/kearnews.lua#L4761) |
| `#keyaoquwuCard` | 0 | 0 | — | — | [lua/ai/keyaobao-ai.lua:592](../lua/ai/keyaobao-ai.lua#L592)、[lua/ai/keyaobao-ai.lua:597](../lua/ai/keyaobao-ai.lua#L597) | Lua 明設；是否採用取決於產物類型 [extensions/keyaobao.lua:373](../extensions/keyaobao.lua#L373) |
| `#keyugongCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1148](../lua/ai/kearnews-ai.lua#L1148)、[lua/ai/kearnews-ai.lua:1184](../lua/ai/kearnews-ai.lua#L1184)、[lua/ai/kearnews-ai.lua:1191](../lua/ai/kearnews-ai.lua#L1191) | Lua 明設；是否採用取決於產物類型 [extensions/kearnews.lua:1549](../extensions/kearnews.lua#L1549) |
| `#kezhaofuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:844](../lua/ai/kearnews-ai.lua#L844) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kezhuanfenjianCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2646](../lua/ai/kearjsrgqi-ai.lua#L2646) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kezhuanguijiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2690](../lua/ai/kearjsrgqi-ai.lua#L2690) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kezhuanjiaohaoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2799](../lua/ai/kearjsrgqi-ai.lua#L2799)（註）、[lua/ai/kearjsrgqi-ai.lua:2819](../lua/ai/kearjsrgqi-ai.lua#L2819)（註）、[lua/ai/kearjsrgqi-ai.lua:2832](../lua/ai/kearjsrgqi-ai.lua#L2832)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kezhuanyangmingCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3211](../lua/ai/kearjsrgqi-ai.lua#L3211) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#kurashinfurashu` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:4771](../lua/ai/isolated/yuri-ai.lua#L4771)、[lua/ai/yuri-ai.lua:5105](../lua/ai/yuri-ai.lua#L5105) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:5501](../extensions/yuri.lua#L5501) |
| `#lalongCard` | 0 | 0 | — | — | [lua/ai/wolf1411-ai.lua:396](../lua/ai/wolf1411-ai.lua#L396) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#leishe` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2185](../lua/ai/gaoda-ai.lua#L2185) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:3542](../extensions/gaoda.lua#L3542) |
| `#lol_ayjm_rCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1270](../lua/ai/lol2015-ai.lua#L1270) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_bzll_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1692](../lua/ai/lol2015-ai.lua#L1692) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:3029](../extensions/lol2015.lua#L3029) |
| `#lol_hbss_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:337](../lua/ai/lol2015-ai.lua#L337) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:574](../extensions/lol2015.lua#L574) |
| `#lol_hbss_qCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:228](../lua/ai/lol2015-ai.lua#L228) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:458](../extensions/lol2015.lua#L458) |
| `#lol_jwyh_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:158](../lua/ai/lol2015-ai.lua#L158) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:253](../extensions/lol2015.lua#L253) |
| `#lol_jwyh_qCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:6](../lua/ai/lol2015-ai.lua#L6) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:152](../extensions/lol2015.lua#L152) |
| `#lol_jwyh_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:74](../lua/ai/lol2015-ai.lua#L74) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:222](../extensions/lol2015.lua#L222) |
| `#lol_lirenCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:458](../lua/ai/legends-ai.lua#L458) | Lua 明設；是否採用取決於產物類型 [extensions/legends.lua:986](../extensions/legends.lua#L986) |
| `#lol_mzzw_qCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:403](../lua/ai/lol2015-ai.lua#L403) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:786](../extensions/lol2015.lua#L786) |
| `#lol_mzzw_rCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:550](../lua/ai/lol2015-ai.lua#L550) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_mzzw_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:431](../lua/ai/lol2015-ai.lua#L431) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:823](../extensions/lol2015.lua#L823) |
| `#lol_smss_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1116](../lua/ai/lol2015-ai.lua#L1116) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1847](../extensions/lol2015.lua#L1847) |
| `#lol_smss_qCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:991](../lua/ai/lol2015-ai.lua#L991)、[lua/ai/lol2015-ai.lua:1012](../lua/ai/lol2015-ai.lua#L1012) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1726](../extensions/lol2015.lua#L1726) |
| `#lol_smss_rCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1167](../lua/ai/lol2015-ai.lua#L1167) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_smss_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1051](../lua/ai/lol2015-ai.lua#L1051) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1803](../extensions/lol2015.lua#L1803) |
| `#lol_sxls_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1573](../lua/ai/lol2015-ai.lua#L1573) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_sxls_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:1518](../lua/ai/lol2015-ai.lua#L1518) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:2734](../extensions/lol2015.lua#L2734) |
| `#lol_tqz_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:677](../lua/ai/lol2015-ai.lua#L677) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1215](../extensions/lol2015.lua#L1215) |
| `#lol_tqz_rCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:745](../lua/ai/lol2015-ai.lua#L745) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_tqz_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:618](../lua/ai/lol2015-ai.lua#L618) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1144](../extensions/lol2015.lua#L1144) |
| `#lol_xlnw_eCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:893](../lua/ai/lol2015-ai.lua#L893) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1542](../extensions/lol2015.lua#L1542) |
| `#lol_xlnw_rCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:935](../lua/ai/lol2015-ai.lua#L935) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lol_xlnw_wCard` | 0 | 0 | — | — | [lua/ai/lol2015-ai.lua:815](../lua/ai/lol2015-ai.lua#L815) | Lua 明設；是否採用取決於產物類型 [extensions/lol2015.lua:1450](../extensions/lol2015.lua#L1450) |
| `#luaRzhangshicard` | 0 | 0 | — | — | [lua/ai/shengrongsiai-ai.lua:526](../lua/ai/shengrongsiai-ai.lua#L526) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luablackflamecard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:503](../lua/ai/erciyuan-ai.lua#L503) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luaboxuecard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:717](../lua/ai/erciyuan-ai.lua#L717) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luafentian` | 0 | 0 | — | — | [lua/ai/new-ai.lua:1022](../lua/ai/new-ai.lua#L1022) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luagongluecard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:373](../lua/ai/erciyuan-ai.lua#L373) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luahuntian` | 0 | 0 | — | — | [lua/ai/new-ai.lua:980](../lua/ai/new-ai.lua#L980) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luajice` | 0 | 0 | — | — | [lua/ai/new-ai.lua:1066](../lua/ai/new-ai.lua#L1066) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luajieao` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:6142](../lua/ai/htms-ai.lua#L6142)、[lua/ai/isolated/htms-ai.lua:6237](../lua/ai/isolated/htms-ai.lua#L6237) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:21616](../extensions/htms.lua#L21616) |
| `#luajieyicard` | 0 | 0 | — | — | [lua/ai/leo-ai.lua:924](../lua/ai/leo-ai.lua#L924) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luajuaocard` | 0 | 0 | — | — | [lua/ai/isolated/olddiy-ai.lua:97](../lua/ai/isolated/olddiy-ai.lua#L97)、[lua/ai/olddiy-ai.lua:5](../lua/ai/olddiy-ai.lua#L5) | Lua 明設；是否採用取決於產物類型 [extensions/olddiy.lua:41](../extensions/olddiy.lua#L41) |
| `#luakuaiqing` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:6004](../lua/ai/htms-ai.lua#L6004)、[lua/ai/isolated/htms-ai.lua:6099](../lua/ai/isolated/htms-ai.lua#L6099) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:21423](../extensions/htms.lua#L21423) |
| `#lualveji` | 0 | 0 | — | — | [lua/ai/new-ai.lua:108](../lua/ai/new-ai.lua#L108) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luamouce` | 0 | 0 | — | — | [lua/ai/new-ai.lua:817](../lua/ai/new-ai.lua#L817) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luaposhicard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:1493](../lua/ai/erciyuan-ai.lua#L1493) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luarenzhacard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:83](../lua/ai/erciyuan-ai.lua#L83) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luashanquan` | 0 | 0 | — | — | [lua/ai/leo-ai.lua:976](../lua/ai/leo-ai.lua#L976) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luashitucard` | 0 | 0 | — | — | [lua/ai/mountainrumour-ai.lua:711](../lua/ai/mountainrumour-ai.lua#L711) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luasynchrogazercard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:1764](../lua/ai/erciyuan-ai.lua#L1764) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luatiaojiaocard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:585](../lua/ai/erciyuan-ai.lua#L585) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luatouyingcard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:954](../lua/ai/erciyuan-ai.lua#L954) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luayingxiancard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:2051](../lua/ai/erciyuan-ai.lua#L2051) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luayuanlue` | 0 | 0 | — | — | [lua/ai/leo-ai.lua:548](../lua/ai/leo-ai.lua#L548) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luayuehuangcard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:1946](../lua/ai/erciyuan-ai.lua#L1946) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luayukongcard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:1294](../lua/ai/erciyuan-ai.lua#L1294) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#luazhaoxucard` | 0 | 0 | — | — | [lua/ai/mountainrumour-ai.lua:941](../lua/ai/mountainrumour-ai.lua#L941) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#lxtx_yanpo` | 0 | 0 | — | — | [lua/ai/Loong-ai.lua:1151](../lua/ai/Loong-ai.lua#L1151) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#m_aoyi` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2772](../lua/ai/gaoda-ai.lua#L2772) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:8373](../extensions/gaoda.lua#L8373) |
| `#married` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3027](../lua/ai/isolated/yuri-ai.lua#L3027)、[lua/ai/yuri-ai.lua:3205](../lua/ai/yuri-ai.lua#L3205) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:13191](../extensions/yuri.lua#L13191) |
| `#meichunjiefulicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:3388](../lua/ai/meizl-ai.lua#L3388) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:6858](../extensions/meizl.lua#L6858) |
| `#meispliwucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:3245](../lua/ai/meizl-ai.lua#L3245) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:6637](../extensions/meizl.lua#L6637) |
| `#meispshliwucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:5341](../lua/ai/meizl-ai.lua#L5341) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:11146](../extensions/meizl.lua#L11146) |
| `#meizlbiyincard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:3000](../lua/ai/meizl-ai.lua#L3000) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:5809](../extensions/meizl.lua#L5809) |
| `#meizlchanhuocard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1683](../lua/ai/meizl-ai.lua#L1683) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:3259](../extensions/meizl.lua#L3259) |
| `#meizlhujiacard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:891](../lua/ai/meizl-ai.lua#L891) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:1294](../extensions/meizl.lua#L1294) |
| `#meizljianwucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1777](../lua/ai/meizl-ai.lua#L1777) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:3441](../extensions/meizl.lua#L3441) |
| `#meizljiaoraocard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2147](../lua/ai/meizl-ai.lua#L2147) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlkuangjicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:3035](../lua/ai/meizl-ai.lua#L3035) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlkujingguhuncard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:5285](../lua/ai/meizl-ai.lua#L5285) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:10035](../extensions/meizl.lua#L10035) |
| `#meizllipocard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:380](../lua/ai/meizl-ai.lua#L380) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:786](../extensions/meizl.lua#L786) |
| `#meizlluohongcard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2585](../lua/ai/meizl-ai.lua#L2585) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:4802](../extensions/meizl.lua#L4802) |
| `#meizlmihuncard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1364](../lua/ai/meizl-ai.lua#L1364) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:2533](../extensions/meizl.lua#L2533) |
| `#meizlmijiancard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1450](../lua/ai/meizl-ai.lua#L1450) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:2700](../extensions/meizl.lua#L2700) |
| `#meizlrangdoucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1885](../lua/ai/meizl-ai.lua#L1885) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:3666](../extensions/meizl.lua#L3666) |
| `#meizlsebaonucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4188](../lua/ai/meizl-ai.lua#L4188) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlsebaoshicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4423](../lua/ai/meizl-ai.lua#L4423) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlsedangyangcard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4304](../lua/ai/meizl-ai.lua#L4304) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:8305](../extensions/meizl.lua#L8305) |
| `#meizlsejiducard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4243](../lua/ai/meizl-ai.lua#L4243) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlselianyucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4151](../lua/ai/meizl-ai.lua#L4151) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:7949](../extensions/meizl.lua#L7949) |
| `#meizlsepoxiaocard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4353](../lua/ai/meizl-ai.lua#L4353) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:8532](../extensions/meizl.lua#L8532) |
| `#meizlsetanlancard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:3769](../lua/ai/meizl-ai.lua#L3769) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlseyoushacard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4042](../lua/ai/meizl-ai.lua#L4042) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:7871](../extensions/meizl.lua#L7871) |
| `#meizlshhujiacard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4650](../lua/ai/meizl-ai.lua#L4650) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:9103](../extensions/meizl.lua#L9103) |
| `#meizlshzefucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4924](../lua/ai/meizl-ai.lua#L4924) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:9429](../extensions/meizl.lua#L9429) |
| `#meizlwuyincard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1321](../lua/ai/meizl-ai.lua#L1321) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:2420](../extensions/meizl.lua#L2420) |
| `#meizlyanranyixiaocard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:4963](../lua/ai/meizl-ai.lua#L4963) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:10322](../extensions/meizl.lua#L10322) |
| `#meizlyuezhanyueqiangcard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:5006](../lua/ai/meizl-ai.lua#L5006) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:10377](../extensions/meizl.lua#L10377) |
| `#meizlyujuecard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2057](../lua/ai/meizl-ai.lua#L2057) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:3981](../extensions/meizl.lua#L3981) |
| `#meizlzefucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2374](../lua/ai/meizl-ai.lua#L2374) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:4456](../extensions/meizl.lua#L4456) |
| `#meizlzenhuicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1717](../lua/ai/meizl-ai.lua#L1717) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:3304](../extensions/meizl.lua#L3304) |
| `#meizlzhaojiecard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:1155](../lua/ai/meizl-ai.lua#L1155) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:2142](../extensions/meizl.lua#L2142) |
| `#meizlzhaoxucard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:496](../lua/ai/meizl-ai.lua#L496) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:1009](../extensions/meizl.lua#L1009) |
| `#meizlzhenshicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2839](../lua/ai/meizl-ai.lua#L2839) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#meizlzhinangcard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:993](../lua/ai/meizl-ai.lua#L993) | Lua 明設；是否採用取決於產物類型 [extensions/meizl.lua:1531](../extensions/meizl.lua#L1531) |
| `#meizlzhixicard` | 0 | 0 | — | — | [lua/ai/meizl-ai.lua:2801](../lua/ai/meizl-ai.lua#L2801) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#mie` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:706](../lua/ai/htms-ai.lua#L706)、[lua/ai/htms-ai.lua:709](../lua/ai/htms-ai.lua#L709)、[lua/ai/isolated/htms-ai.lua:887](../lua/ai/isolated/htms-ai.lua#L887)、[lua/ai/isolated/htms-ai.lua:890](../lua/ai/isolated/htms-ai.lua#L890) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:4339](../extensions/htms.lua#L4339)、[extensions/htms.lua:4420](../extensions/htms.lua#L4420) |
| `#moguCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:2164](../lua/ai/legends-ai.lua#L2164) | Lua 明設；是否採用取決於產物類型 [extensions/legends.lua:3683](../extensions/legends.lua#L3683) |
| `#molwf` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:7036](../lua/ai/htms-ai.lua#L7036)、[lua/ai/isolated/htms-ai.lua:7133](../lua/ai/isolated/htms-ai.lua#L7133) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:24276](../extensions/htms.lua#L24276) |
| `#mouduanlianggCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:5204](../lua/ai/fcDIY-ai.lua#L5204)、[lua/ai/isolated/fcDIY-ai.lua:5589](../lua/ai/isolated/fcDIY-ai.lua#L5589) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:21247](../extensions/fcDIY.lua#L21247) |
| `#ms_mimou` | 0 | 0 | — | — | [lua/ai/moshen-ai.lua:20](../lua/ai/moshen-ai.lua#L20) | Lua 明設；是否採用取決於產物類型 [extensions/moshen.lua:2413](../extensions/moshen.lua#L2413) |
| `#ms_yonghengCard` | 0 | 0 | — | — | [lua/ai/moshen-ai.lua:119](../lua/ai/moshen-ai.lua#L119) | Lua 明設；是否採用取決於產物類型 [extensions/moshen.lua:2139](../extensions/moshen.lua#L2139) |
| `#mythjiqiaoCard` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:3368](../lua/ai/isolated/qhstandard-ai.lua#L3368)、[lua/ai/qhstandard-ai.lua:3191](../lua/ai/qhstandard-ai.lua#L3191) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:7850](../extensions/qhstandard.lua#L7850) |
| `#mythshanshenCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:3603](../lua/ai/isolated/qhstandard-ai.lua#L3603)、[lua/ai/qhstandard-ai.lua:3417](../lua/ai/qhstandard-ai.lua#L3417) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:8915](../extensions/qhstandard.lua#L8915) |
| `#new_againstdis` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:4440](../lua/ai/isolated/yuri-ai.lua#L4440)、[lua/ai/yuri-ai.lua:4733](../lua/ai/yuri-ai.lua#L4733) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:10915](../extensions/yuri.lua#L10915) |
| `#newfengwang` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:237](../lua/ai/htms-ai.lua#L237)、[lua/ai/isolated/htms-ai.lua:433](../lua/ai/isolated/htms-ai.lua#L433) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:3426](../extensions/htms.lua#L3426) |
| `#nos_sgkgoddanjingCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:6105](../lua/ai/hunlie-ai.lua#L6105) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#nos_sgkgodgongxinCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:4620](../lua/ai/hunlie-ai.lua#L4620) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#nuequ` | 0 | 0 | — | — | [lua/ai/dmpkancolle-ai.lua:734](../lua/ai/dmpkancolle-ai.lua#L734) | Lua 明設；是否採用取決於產物類型 [extensions/dmpkancolle.lua:1248](../extensions/dmpkancolle.lua#L1248) |
| `#ny_10th_aoshi_give` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:3818](../lua/ai/sgs10th-ai.lua#L3818) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:13823](../extensions/sgs10th.lua#L13823) |
| `#ny_10th_beini` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2240](../lua/ai/sgs10th-ai.lua#L2240) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:8013](../extensions/sgs10th.lua#L8013) |
| `#ny_10th_changqu` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:282](../lua/ai/sgs10th-ai.lua#L282) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:821](../extensions/sgs10th.lua#L821) |
| `#ny_10th_chiying` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:209](../lua/ai/sgs10th-ai.lua#L209) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:653](../extensions/sgs10th.lua#L653) |
| `#ny_10th_fuli` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:4224](../lua/ai/sgs10th-ai.lua#L4224) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:15276](../extensions/sgs10th.lua#L15276) |
| `#ny_10th_huace` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:1730](../lua/ai/sgs10th-ai.lua#L1730) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:6093](../extensions/sgs10th.lua#L6093) |
| `#ny_10th_jianguo` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:767](../lua/ai/sgs10th-ai.lua#L767) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:1767](../extensions/sgs10th.lua#L1767) |
| `#ny_10th_jieling` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:158](../lua/ai/sgs10th-ai.lua#L158) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:471](../extensions/sgs10th.lua#L471) |
| `#ny_10th_jingdianzhiheng` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:1181](../lua/ai/sgs10th-ai.lua#L1181) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:4011](../extensions/sgs10th.lua#L4011) |
| `#ny_10th_jiuxian` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:874](../lua/ai/sgs10th-ai.lua#L874) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:2213](../extensions/sgs10th.lua#L2213) |
| `#ny_10th_jujian` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:4448](../lua/ai/sgs10th-ai.lua#L4448) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:16523](../extensions/sgs10th.lua#L16523) |
| `#ny_10th_lvecheng` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:1482](../lua/ai/sgs10th-ai.lua#L1482) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:4794](../extensions/sgs10th.lua#L4794) |
| `#ny_10th_qiongying` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2787](../lua/ai/sgs10th-ai.lua#L2787) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:10028](../extensions/sgs10th.lua#L10028) |
| `#ny_10th_shicao` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:4750](../lua/ai/sgs10th-ai.lua#L4750) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ny_10th_shoutan` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:1540](../lua/ai/sgs10th-ai.lua#L1540) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:5015](../extensions/sgs10th.lua#L5015) |
| `#ny_10th_tongwei` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2831](../lua/ai/sgs10th-ai.lua#L2831) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:10331](../extensions/sgs10th.lua#L10331) |
| `#ny_10th_weiwan` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:3580](../lua/ai/sgs10th-ai.lua#L3580) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:12738](../extensions/sgs10th.lua#L12738) |
| `#ny_10th_xinyou` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2506](../lua/ai/sgs10th-ai.lua#L2506) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:9238](../extensions/sgs10th.lua#L9238) |
| `#ny_10th_zigu` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2552](../lua/ai/sgs10th-ai.lua#L2552) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:9599](../extensions/sgs10th.lua#L9599) |
| `#ny_luochong` | 0 | 0 | — | — | [lua/ai/nybeauty-ai.lua:1146](../lua/ai/nybeauty-ai.lua#L1146) | Lua 明設；是否採用取決於產物類型 [extensions/nybeauty.lua:3145](../extensions/nybeauty.lua#L3145) |
| `#ny_tenth_huahuo` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2369](../lua/ai/sgs10th-ai.lua#L2369) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:9035](../extensions/sgs10th.lua#L9035) |
| `#ny_tenth_jianzheng` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:925](../lua/ai/sgs10th-ai.lua#L925) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:2513](../extensions/sgs10th.lua#L2513) |
| `#ny_tenth_shizong` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2183](../lua/ai/sgs10th-ai.lua#L2183)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ny_tenth_shuangbi` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2601](../lua/ai/sgs10th-ai.lua#L2601) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:9691](../extensions/sgs10th.lua#L9691) |
| `#ny_tenth_shujian` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:1993](../lua/ai/sgs10th-ai.lua#L1993) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:7445](../extensions/sgs10th.lua#L7445) |
| `#ny_tenth_wencan` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:2986](../lua/ai/sgs10th-ai.lua#L2986) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:11347](../extensions/sgs10th.lua#L11347) |
| `#ny_tenth_wuyou` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:4593](../lua/ai/sgs10th-ai.lua#L4593) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:16604](../extensions/sgs10th.lua#L16604) |
| `#ny_tenth_yanjiao` | 0 | 0 | — | — | [lua/ai/sgs10th-ai.lua:4266](../lua/ai/sgs10th-ai.lua#L4266) | Lua 明設；是否採用取決於產物類型 [extensions/sgs10th.lua:15519](../extensions/sgs10th.lua#L15519) |
| `#nyarz_mieji` | 0 | 0 | — | — | [lua/ai/NyarzSecond-ai.lua:1437](../lua/ai/NyarzSecond-ai.lua#L1437) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzSecond.lua:4333](../extensions/NyarzSecond.lua#L4333) |
| `#nyarz_shenfen_god` | 0 | 0 | — | — | [lua/ai/NyarzSecond-ai.lua:2475](../lua/ai/NyarzSecond-ai.lua#L2475) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzSecond.lua:8268](../extensions/NyarzSecond.lua#L8268) |
| `#nyarz_tongwei` | 0 | 0 | — | — | [lua/ai/NyarzSecond-ai.lua:3487](../lua/ai/NyarzSecond-ai.lua#L3487) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzSecond.lua:10754](../extensions/NyarzSecond.lua#L10754) |
| `#nyarz_xinsheng` | 0 | 0 | — | — | [lua/ai/NyarzSecond-ai.lua:2243](../lua/ai/NyarzSecond-ai.lua#L2243) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzSecond.lua:5265](../extensions/NyarzSecond.lua#L5265) |
| `#nyarz_yongjin` | 0 | 0 | — | — | [lua/ai/NyarzSecond-ai.lua:1564](../lua/ai/NyarzSecond-ai.lua#L1564) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzSecond.lua:4983](../extensions/NyarzSecond.lua#L4983) |
| `#nylijian` | 0 | 0 | — | — | [lua/ai/isolated/nybeauty-ai.lua:392](../lua/ai/isolated/nybeauty-ai.lua#L392)、[lua/ai/isolated/nybeauty-ai.lua:485](../lua/ai/isolated/nybeauty-ai.lua#L485)、[lua/ai/isolated/nybeauty-ai.lua:497](../lua/ai/isolated/nybeauty-ai.lua#L497)、[lua/ai/nybeauty-ai.lua:318](../lua/ai/nybeauty-ai.lua#L318)、[lua/ai/nybeauty-ai.lua:408](../lua/ai/nybeauty-ai.lua#L408)、[lua/ai/nybeauty-ai.lua:420](../lua/ai/nybeauty-ai.lua#L420) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#nymiaojian` | 0 | 0 | — | — | [lua/ai/nybeauty-ai.lua:66](../lua/ai/nybeauty-ai.lua#L66) | 需 Lua 顯式鍵（V2 技能牌） [extensions/nybeauty.lua:385](../extensions/nybeauty.lua#L385) |
| `#nyyuanyu` | 0 | 0 | — | — | [lua/ai/nybeauty-ai.lua:545](../lua/ai/nybeauty-ai.lua#L545) | Lua 明設；是否採用取決於產物類型 [extensions/nybeauty.lua:1476](../extensions/nybeauty.lua#L1476) |
| `#ofwz_zhongjianCard` | 0 | 0 | — | — | [lua/ai/offline-ai.lua:491](../lua/ai/offline-ai.lua#L491) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ov_huajingCard` | 0 | 0 | — | — | [lua/ai/OverseasVersion-ai.lua:5162](../lua/ai/OverseasVersion-ai.lua#L5162)、[lua/ai/isolated/OverseasVersion-ai.lua:6358](../lua/ai/isolated/OverseasVersion-ai.lua#L6358) | Lua 明設；是否採用取決於產物類型 [extensions/OverseasVersion.lua:10599](../extensions/OverseasVersion.lua#L10599) |
| `#paiyiex` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:728](../lua/ai/NyarzFirst-ai.lua#L728) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:1979](../extensions/NyarzFirst.lua#L1979) |
| `#paojixj` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:8479](../lua/ai/htms-ai.lua#L8479)、[lua/ai/isolated/htms-ai.lua:8426](../lua/ai/isolated/htms-ai.lua#L8426) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#peeking` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3961](../lua/ai/isolated/yuri-ai.lua#L3961)、[lua/ai/yuri-ai.lua:4255](../lua/ai/yuri-ai.lua#L4255) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:5079](../extensions/yuri.lua#L5079) |
| `#phantom` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:672](../lua/ai/isolated/yuri-ai.lua#L672)、[lua/ai/yuri-ai.lua:452](../lua/ai/yuri-ai.lua#L452) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:7088](../extensions/yuri.lua#L7088) |
| `#pingjianex` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:374](../lua/ai/NyarzFirst-ai.lua#L374) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:2757](../extensions/NyarzFirst.lua#L2757) |
| `#playmovesoldierCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:612](../lua/ai/kearcane-ai.lua#L612) | Lua 明設；是否採用取決於產物類型 [extensions/kearcane.lua:3478](../extensions/kearcane.lua#L3478) |
| `#pocdsf` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:1748](../lua/ai/htms-ai.lua#L1748)、[lua/ai/isolated/htms-ai.lua:1891](../lua/ai/isolated/htms-ai.lua#L1891) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#qhfirequhuCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:804](../lua/ai/isolated/qhstandard-ai.lua#L804)、[lua/ai/qhstandard-ai.lua:646](../lua/ai/qhstandard-ai.lua#L646) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:2073](../extensions/qhstandard.lua#L2073) |
| `#qhfiretianyiCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2357](../lua/ai/isolated/qhstandard-ai.lua#L2357)、[lua/ai/qhstandard-ai.lua:2187](../lua/ai/qhstandard-ai.lua#L2187) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:5305](../extensions/qhstandard.lua#L5305) |
| `#qhstandardLijianCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2625](../lua/ai/isolated/qhstandard-ai.lua#L2625)、[lua/ai/qhstandard-ai.lua:2452](../lua/ai/qhstandard-ai.lua#L2452) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:6003](../extensions/qhstandard.lua#L6003) |
| `#qhstandardfanjianCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:1840](../lua/ai/isolated/qhstandard-ai.lua#L1840)、[lua/ai/qhstandard-ai.lua:1673](../lua/ai/qhstandard-ai.lua#L1673) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:4400](../extensions/qhstandard.lua#L4400) |
| `#qhstandardguanxingCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:1144](../lua/ai/isolated/qhstandard-ai.lua#L1144)、[lua/ai/qhstandard-ai.lua:987](../lua/ai/qhstandard-ai.lua#L987) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:2845](../extensions/qhstandard.lua#L2845) |
| `#qhstandardjieyinCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2112](../lua/ai/isolated/qhstandard-ai.lua#L2112)、[lua/ai/qhstandard-ai.lua:1944](../lua/ai/qhstandard-ai.lua#L1944) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:4769](../extensions/qhstandard.lua#L4769) |
| `#qhstandardkurouCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:1794](../lua/ai/isolated/qhstandard-ai.lua#L1794)、[lua/ai/qhstandard-ai.lua:1627](../lua/ai/qhstandard-ai.lua#L1627) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:4294](../extensions/qhstandard.lua#L4294) |
| `#qhstandardqingnangCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2478](../lua/ai/isolated/qhstandard-ai.lua#L2478)、[lua/ai/qhstandard-ai.lua:2303](../lua/ai/qhstandard-ai.lua#L2303) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:5626](../extensions/qhstandard.lua#L5626) |
| `#qhstandardrenxinCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2556](../lua/ai/isolated/qhstandard-ai.lua#L2556)、[lua/ai/qhstandard-ai.lua:2382](../lua/ai/qhstandard-ai.lua#L2382) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:5788](../extensions/qhstandard.lua#L5788) |
| `#qhstandardtianmingCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:344](../lua/ai/isolated/qhstandard-ai.lua#L344)、[lua/ai/qhstandard-ai.lua:200](../lua/ai/qhstandard-ai.lua#L200) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:1342](../extensions/qhstandard.lua#L1342) |
| `#qhstandardzhihengCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:1710](../lua/ai/isolated/qhstandard-ai.lua#L1710)、[lua/ai/qhstandard-ai.lua:1540](../lua/ai/qhstandard-ai.lua#L1540) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#qhwindGuibingCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2992](../lua/ai/isolated/qhstandard-ai.lua#L2992)、[lua/ai/qhstandard-ai.lua:2816](../lua/ai/qhstandard-ai.lua#L2816) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:6368](../extensions/qhstandard.lua#L6368) |
| `#qhwindgongxinCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:2288](../lua/ai/isolated/qhstandard-ai.lua#L2288)、[lua/ai/qhstandard-ai.lua:2117](../lua/ai/qhstandard-ai.lua#L2117) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:5260](../extensions/qhstandard.lua#L5260) |
| `#qhwindhuangtianVSCARD` | 0 | 0 | — | — | [lua/ai/isolated/qhstandard-ai.lua:3025](../lua/ai/isolated/qhstandard-ai.lua#L3025)、[lua/ai/qhstandard-ai.lua:2849](../lua/ai/qhstandard-ai.lua#L2849) | Lua 明設；是否採用取決於產物類型 [extensions/qhstandard.lua:6492](../extensions/qhstandard.lua#L6492) |
| `#qiyuan` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:5801](../lua/ai/htms-ai.lua#L5801)、[lua/ai/isolated/htms-ai.lua:5904](../lua/ai/isolated/htms-ai.lua#L5904) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:20783](../extensions/htms.lua#L20783) |
| `#qsas` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:2490](../lua/ai/htms-ai.lua#L2490)、[lua/ai/isolated/htms-ai.lua:2634](../lua/ai/isolated/htms-ai.lua#L2634) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#reborns_transam` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5201](../lua/ai/gaoda-ai.lua#L5201)、[lua/ai/gaoda-ai.lua:5204](../lua/ai/gaoda-ai.lua#L5204)、[lua/ai/gaoda-ai.lua:5210](../lua/ai/gaoda-ai.lua#L5210)、[lua/ai/gaoda-ai.lua:5231](../lua/ai/gaoda-ai.lua#L5231) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ronghe` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5577](../lua/ai/gaoda-ai.lua#L5577) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:16951](../extensions/gaoda.lua#L16951) |
| `#s2_2_zhanjiang` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:4539](../lua/ai/isolated/scarletayuhuo-ai.lua#L4539)、[lua/ai/scarletayuhuo-ai.lua:4283](../lua/ai/scarletayuhuo-ai.lua#L4283) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:14400](../extensions/scarletayuhuo.lua#L14400) |
| `#s2_chizha` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:3747](../lua/ai/isolated/scarletayuhuo-ai.lua#L3747)、[lua/ai/scarletayuhuo-ai.lua:3492](../lua/ai/scarletayuhuo-ai.lua#L3492) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:12004](../extensions/scarletayuhuo.lua#L12004) |
| `#s2_danjing` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:3447](../lua/ai/isolated/scarletayuhuo-ai.lua#L3447)、[lua/ai/scarletayuhuo-ai.lua:3193](../lua/ai/scarletayuhuo-ai.lua#L3193) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:10726](../extensions/scarletayuhuo.lua#L10726) |
| `#s2_jiange` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:1713](../lua/ai/isolated/scarletayuhuo-ai.lua#L1713)、[lua/ai/scarletayuhuo-ai.lua:1490](../lua/ai/scarletayuhuo-ai.lua#L1490) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:4891](../extensions/scarletayuhuo.lua#L4891) |
| `#s2_leiyin` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:3488](../lua/ai/isolated/scarletayuhuo-ai.lua#L3488)、[lua/ai/scarletayuhuo-ai.lua:3235](../lua/ai/scarletayuhuo-ai.lua#L3235) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s2_lierijiushao` | 0 | 0 | — | — | [lua/ai/scarletayuhuo-ai.lua:7449](../lua/ai/scarletayuhuo-ai.lua#L7449)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s2_shanqi` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:2401](../lua/ai/isolated/scarletayuhuo-ai.lua#L2401)、[lua/ai/scarletayuhuo-ai.lua:2167](../lua/ai/scarletayuhuo-ai.lua#L2167) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:7519](../extensions/scarletayuhuo.lua#L7519) |
| `#s2_shenpan` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:1641](../lua/ai/isolated/scarletayuhuo-ai.lua#L1641)、[lua/ai/scarletayuhuo-ai.lua:1419](../lua/ai/scarletayuhuo-ai.lua#L1419) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:4413](../extensions/scarletayuhuo.lua#L4413) |
| `#s2_tiantan` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:4318](../lua/ai/isolated/scarletayuhuo-ai.lua#L4318)、[lua/ai/scarletayuhuo-ai.lua:4061](../lua/ai/scarletayuhuo-ai.lua#L4061) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s2_xiande` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:2991](../lua/ai/isolated/scarletayuhuo-ai.lua#L2991)、[lua/ai/scarletayuhuo-ai.lua:2742](../lua/ai/scarletayuhuo-ai.lua#L2742) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:9419](../extensions/scarletayuhuo.lua#L9419) |
| `#s2_xiaoguo` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:2957](../lua/ai/isolated/scarletayuhuo-ai.lua#L2957)、[lua/ai/scarletayuhuo-ai.lua:2706](../lua/ai/scarletayuhuo-ai.lua#L2706) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:9284](../extensions/scarletayuhuo.lua#L9284) |
| `#s2_xubian` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:3908](../lua/ai/isolated/scarletayuhuo-ai.lua#L3908)、[lua/ai/scarletayuhuo-ai.lua:3651](../lua/ai/scarletayuhuo-ai.lua#L3651) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:12320](../extensions/scarletayuhuo.lua#L12320) |
| `#s2_yizei` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:2192](../lua/ai/isolated/scarletayuhuo-ai.lua#L2192)、[lua/ai/scarletayuhuo-ai.lua:1961](../lua/ai/scarletayuhuo-ai.lua#L1961) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:6695](../extensions/scarletayuhuo.lua#L6695) |
| `#s2_zhanjiang` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:2235](../lua/ai/isolated/scarletayuhuo-ai.lua#L2235)、[lua/ai/scarletayuhuo-ai.lua:2005](../lua/ai/scarletayuhuo-ai.lua#L2005) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:6866](../extensions/scarletayuhuo.lua#L6866) |
| `#s2_zhanpo` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:3313](../lua/ai/isolated/scarletayuhuo-ai.lua#L3313)、[lua/ai/scarletayuhuo-ai.lua:3060](../lua/ai/scarletayuhuo-ai.lua#L3060) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:10190](../extensions/scarletayuhuo.lua#L10190) |
| `#s3_fans_feiyan` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:6666](../lua/ai/isolated/scarletayuhuo-ai.lua#L6666)、[lua/ai/scarletayuhuo-ai.lua:6370](../lua/ai/scarletayuhuo-ai.lua#L6370) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s3_fenzhi` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:5055](../lua/ai/isolated/scarletayuhuo-ai.lua#L5055)、[lua/ai/scarletayuhuo-ai.lua:4785](../lua/ai/scarletayuhuo-ai.lua#L4785) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:16368](../extensions/scarletayuhuo.lua#L16368) |
| `#s3_fudao` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:5138](../lua/ai/isolated/scarletayuhuo-ai.lua#L5138)、[lua/ai/scarletayuhuo-ai.lua:4867](../lua/ai/scarletayuhuo-ai.lua#L4867) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:16563](../extensions/scarletayuhuo.lua#L16563) |
| `#s3_jianyan` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:4736](../lua/ai/isolated/scarletayuhuo-ai.lua#L4736)、[lua/ai/scarletayuhuo-ai.lua:4475](../lua/ai/scarletayuhuo-ai.lua#L4475) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:14953](../extensions/scarletayuhuo.lua#L14953) |
| `#s3_jxwj_shangdao` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:7230](../lua/ai/isolated/scarletayuhuo-ai.lua#L7230)、[lua/ai/scarletayuhuo-ai.lua:6922](../lua/ai/scarletayuhuo-ai.lua#L6922) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:23331](../extensions/scarletayuhuo.lua#L23331) |
| `#s3_yt_tongnan` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:5756](../lua/ai/isolated/scarletayuhuo-ai.lua#L5756)、[lua/ai/scarletayuhuo-ai.lua:5466](../lua/ai/scarletayuhuo-ai.lua#L5466) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:18500](../extensions/scarletayuhuo.lua#L18500) |
| `#s4_s_gongpo` | 0 | 0 | — | — | [lua/ai/scarlet-ai.lua:3629](../lua/ai/scarlet-ai.lua#L3629) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s4_wuhu_heduan` | 0 | 0 | — | — | [lua/ai/scarlet-ai.lua:2442](../lua/ai/scarlet-ai.lua#L2442) | Lua 明設；是否採用取決於產物類型 [extensions/scarlet.lua:11468](../extensions/scarlet.lua#L11468) |
| `#s_anren` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:330](../lua/ai/isolated/scarletayuhuo-ai.lua#L330)、[lua/ai/scarletayuhuo-ai.lua:7](../lua/ai/scarletayuhuo-ai.lua#L7) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:57](../extensions/scarletayuhuo.lua#L57) |
| `#s_fudao` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:9243](../lua/ai/htms-ai.lua#L9243)、[lua/ai/isolated/htms-ai.lua:9191](../lua/ai/isolated/htms-ai.lua#L9191) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s_kongyi` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:9636](../lua/ai/htms-ai.lua#L9636)、[lua/ai/isolated/htms-ai.lua:9584](../lua/ai/isolated/htms-ai.lua#L9584) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:29699](../extensions/htms.lua#L29699) |
| `#s_lianjie` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:9013](../lua/ai/htms-ai.lua#L9013)、[lua/ai/isolated/htms-ai.lua:8960](../lua/ai/isolated/htms-ai.lua#L8960) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:28929](../extensions/htms.lua#L28929) |
| `#s_polie` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:9068](../lua/ai/htms-ai.lua#L9068)、[lua/ai/isolated/htms-ai.lua:9013](../lua/ai/isolated/htms-ai.lua#L9013) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s_w_shenghun` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:824](../lua/ai/isolated/scarletayuhuo-ai.lua#L824)、[lua/ai/scarletayuhuo-ai.lua:616](../lua/ai/scarletayuhuo-ai.lua#L616) | Lua 明設；是否採用取決於產物類型 [extensions/scarletayuhuo.lua:2450](../extensions/scarletayuhuo.lua#L2450) |
| `#s_w_wuqian` | 0 | 0 | — | — | [lua/ai/isolated/scarletayuhuo-ai.lua:1170](../lua/ai/isolated/scarletayuhuo-ai.lua#L1170)、[lua/ai/scarletayuhuo-ai.lua:961](../lua/ai/scarletayuhuo-ai.lua#L961) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#s_yanmojianglin` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:8941](../lua/ai/htms-ai.lua#L8941)、[lua/ai/isolated/htms-ai.lua:8888](../lua/ai/isolated/htms-ai.lua#L8888) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:28819](../extensions/htms.lua#L28819) |
| `#se_banyuncard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:7432](../lua/ai/dongmanbao-ai.lua#L7432) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_bianhuaCard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:2955](../lua/ai/dongmanbao-ai.lua#L2955)、[lua/ai/isolated/dongmanbao-ai.lua:2734](../lua/ai/isolated/dongmanbao-ai.lua#L2734) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_chichengcard` | 0 | 0 | — | — | [lua/ai/dmpkancolle-ai.lua:93](../lua/ai/dmpkancolle-ai.lua#L93)、[lua/ai/dmpkancolle-ai.lua:125](../lua/ai/dmpkancolle-ai.lua#L125) | Lua 明設；是否採用取決於產物類型 [extensions/dmpkancolle.lua:42](../extensions/dmpkancolle.lua#L42) |
| `#se_hongzha` | 0 | 0 | — | — | [lua/ai/dmpkancolle-ai.lua:379](../lua/ai/dmpkancolle-ai.lua#L379) | Lua 明設；是否採用取決於產物類型 [extensions/dmpkancolle.lua:741](../extensions/dmpkancolle.lua#L741) |
| `#se_huanyuancard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:5089](../lua/ai/dongmanbao-ai.lua#L5089) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_jianguicard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:5311](../lua/ai/dongmanbao-ai.lua#L5311) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_jianxicard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:7500](../lua/ai/dongmanbao-ai.lua#L7500)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_jianyucard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:3003](../lua/ai/dongmanbao-ai.lua#L3003) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_kanhucard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:2225](../lua/ai/dongmanbao-ai.lua#L2225) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_liaolicard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:3396](../lua/ai/dongmanbao-ai.lua#L3396) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_mopaocard` | 0 | 0 | — | — | [lua/ai/dmptouhou-ai.lua:116](../lua/ai/dmptouhou-ai.lua#L116) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_nikecard` | 0 | 0 | — | — | [lua/ai/dmpdiva-ai.lua:264](../lua/ai/dmpdiva-ai.lua#L264) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_paojicard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:637](../lua/ai/dongmanbao-ai.lua#L637) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_poyicard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:5883](../lua/ai/dongmanbao-ai.lua#L5883) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_shengjiancard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:2550](../lua/ai/dongmanbao-ai.lua#L2550) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_shourencard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:2459](../lua/ai/dongmanbao-ai.lua#L2459) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_xunyucard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:4360](../lua/ai/dongmanbao-ai.lua#L4360)、[lua/ai/dongmanbao-ai.lua:4371](../lua/ai/dongmanbao-ai.lua#L4371)、[lua/ai/dongmanbao-ai.lua:4373](../lua/ai/dongmanbao-ai.lua#L4373)、[lua/ai/isolated/dongmanbao-ai.lua:4108](../lua/ai/isolated/dongmanbao-ai.lua#L4108) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_youhuocard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:6000](../lua/ai/dongmanbao-ai.lua#L6000) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_zhanjingcard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:5721](../lua/ai/dongmanbao-ai.lua#L5721) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#se_zhurencard` | 0 | 0 | — | — | [lua/ai/dongmanbao-ai.lua:2714](../lua/ai/dongmanbao-ai.lua#L2714) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_2_zhanyan` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:3557](../lua/ai/sfoflCard-ai.lua#L3557) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_batteringram` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:6970](../lua/ai/sfoflCard-ai.lua#L6970)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_fuli` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:1949](../lua/ai/sfoflCard-ai.lua#L1949) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_hanwei` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:3760](../lua/ai/sfoflCard-ai.lua#L3760) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_kuishe` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:9662](../lua/ai/sfoflCard-ai.lua#L9662) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_lianji` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:5703](../lua/ai/sfoflCard-ai.lua#L5703) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_miaojing` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:8773](../lua/ai/sfoflCard-ai.lua#L8773) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_shenglv` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:8114](../lua/ai/sfoflCard-ai.lua#L8114)、[lua/ai/sfoflCard-ai.lua:8240](../lua/ai/sfoflCard-ai.lua#L8240) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_xiaoguo` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:6833](../lua/ai/sfoflCard-ai.lua#L6833)（註） | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_zainei` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:3698](../lua/ai/sfoflCard-ai.lua#L3698) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sfofl_zhiji` | 0 | 0 | — | — | [lua/ai/sfoflCard-ai.lua:808](../lua/ai/sfoflCard-ai.lua#L808) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodcuifengCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:490](../lua/ai/hunlie-ai.lua#L490) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodgongxinCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:2533](../lua/ai/hunlie-ai.lua#L2533) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodhufuCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:72](../lua/ai/hunlie-ai.lua#L72) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodjiquanCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:4165](../lua/ai/hunlie-ai.lua#L4165) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodliangyuanCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:3586](../lua/ai/hunlie-ai.lua#L3586) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodrenzhengCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:4218](../lua/ai/hunlie-ai.lua#L4218) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodshajueCard` | 0 | 0 | — | — | [lua/ai/hunliesp-ai.lua:10](../lua/ai/hunliesp-ai.lua#L10) | Lua 明設；是否採用取決於產物類型 [extensions/hunliesp.lua:1098](../extensions/hunliesp.lua#L1098) |
| `#sgkgodshenfenCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:2934](../lua/ai/hunlie-ai.lua#L2934) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodzhenhunCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:702](../lua/ai/hunlie-ai.lua#L702) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sgkgodzhijiCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:2474](../lua/ai/hunlie-ai.lua#L2474) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#shabingCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:2420](../lua/ai/legends-ai.lua#L2420) | Lua 明設；是否採用取決於產物類型 [extensions/legends.lua:4004](../extensions/legends.lua#L4004) |
| `#shanguang` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2410](../lua/ai/gaoda-ai.lua#L2410) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:7487](../extensions/gaoda.lua#L7487) |
| `#shejiao` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:8796](../lua/ai/htms-ai.lua#L8796)、[lua/ai/isolated/htms-ai.lua:8741](../lua/ai/isolated/htms-ai.lua#L8741) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:28443](../extensions/htms.lua#L28443) |
| `#shengdanny` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:4607](../lua/ai/htms-ai.lua#L4607)、[lua/ai/isolated/htms-ai.lua:4724](../lua/ai/isolated/htms-ai.lua#L4724) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:17332](../extensions/htms.lua#L17332) |
| `#shengfeng` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5955](../lua/ai/gaoda-ai.lua#L5955) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#shenjiZHCMTCard` | 0 | 0 | — | — | [lua/ai/zhenghuoCMT-ai.lua:6](../lua/ai/zhenghuoCMT-ai.lua#L6) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#shenniao` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:1866](../lua/ai/gaoda-ai.lua#L1866) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:6527](../extensions/gaoda.lua#L6527) |
| `#shenzhang` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:2489](../lua/ai/gaoda-ai.lua#L2489) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:7702](../extensions/gaoda.lua#L7702) |
| `#shoujicard` | 0 | 0 | — | — | [lua/ai/lolihime-ai.lua:5](../lua/ai/lolihime-ai.lua#L5) | Lua 明設；是否採用取決於產物類型 [extensions/lolihime.lua:96](../extensions/lolihime.lua#L96) |
| `#shuanglong` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:3307](../lua/ai/gaoda-ai.lua#L3307) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:9870](../extensions/gaoda.lua#L9870) |
| `#shuangpao` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:3066](../lua/ai/gaoda-ai.lua#L3066) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:9019](../extensions/gaoda.lua#L9019)、[extensions/yuri.lua:12883](../extensions/yuri.lua#L12883) |
| `#shuiyanCard` | 0 | 0 | — | — | [lua/ai/wolf1411-ai.lua:283](../lua/ai/wolf1411-ai.lua#L283) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sijyu_sizhao` | 0 | 0 | — | — | [lua/ai/sijyu-ai.lua:580](../lua/ai/sijyu-ai.lua#L580) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_baoliCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:224](../lua/ai/sk-ai.lua#L224) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_chaochenCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:463](../lua/ai/sk-ai.lua#L463) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_chaohuangCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:361](../lua/ai/sk-ai.lua#L361) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_duanlanCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:1930](../lua/ai/sk-ai.lua#L1930) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_huaqiangCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:311](../lua/ai/sk-ai.lua#L311) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_huilian` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:1329](../lua/ai/sk-ai.lua#L1329) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_midaoCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:99](../lua/ai/sk-ai.lua#L99) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_pengriCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:774](../lua/ai/sk-ai.lua#L774) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_pozhuCard` | 0 | 0 | — | — | [lua/ai/isolated/sk-ai.lua:3983](../lua/ai/isolated/sk-ai.lua#L3983) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_puduCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:127](../lua/ai/sk-ai.lua#L127) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_yisheCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:72](../lua/ai/sk-ai.lua#L72) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_zhengnanCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:1804](../lua/ai/sk-ai.lua#L1804) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_zhiheCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:206](../lua/ai/sk-ai.lua#L206) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sk_ziguoCard` | 0 | 0 | — | — | [lua/ai/sk-ai.lua:46](../lua/ai/sk-ai.lua#L46) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#skin` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:131](../lua/ai/gaoda-ai.lua#L131) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sp_guamuCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:1784](../lua/ai/fcDIY-ai.lua#L1784)、[lua/ai/fcDIY-ai.lua:1789](../lua/ai/fcDIY-ai.lua#L1789) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:7695](../extensions/fcDIY.lua#L7695) |
| `#sp_lingyunCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:2356](../lua/ai/fcDIY-ai.lua#L2356) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sp_tianxiaCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:2149](../lua/ai/fcDIY-ai.lua#L2149) | Lua 明設；是否採用取決於產物類型 [extensions/fcDIY.lua:9146](../extensions/fcDIY.lua#L9146) |
| `#sp_yuanzhiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:2791](../lua/ai/fcDIY-ai.lua#L2791)、[lua/ai/fcDIY-ai.lua:2796](../lua/ai/fcDIY-ai.lua#L2796) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#spjiang` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:1173](../lua/ai/NyarzFirst-ai.lua#L1173) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:3841](../extensions/NyarzFirst.lua#L3841) |
| `#spjilve` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:1392](../lua/ai/NyarzFirst-ai.lua#L1392) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:4171](../extensions/NyarzFirst.lua#L4171) |
| `#sppingxiangSlash` | 0 | 0 | — | — | [lua/ai/NyarzFirst-ai.lua:1546](../lua/ai/NyarzFirst-ai.lua#L1546) | Lua 明設；是否採用取決於產物類型 [extensions/NyarzFirst.lua:4464](../extensions/NyarzFirst.lua#L4464) |
| `#sr_aozhanCard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:2382](../lua/ai/isolated/srkill-ai.lua#L2382)、[lua/ai/srkill-ai.lua:2354](../lua/ai/srkill-ai.lua#L2354) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_choulvecard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1374](../lua/ai/isolated/srkill-ai.lua#L1374)、[lua/ai/srkill-ai.lua:1318](../lua/ai/srkill-ai.lua#L1318) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_chouxicard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:139](../lua/ai/isolated/srkill-ai.lua#L139)、[lua/ai/srkill-ai.lua:53](../lua/ai/srkill-ai.lua#L53) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_dailaocard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1192](../lua/ai/isolated/srkill-ai.lua#L1192)、[lua/ai/isolated/srkill-ai.lua:1286](../lua/ai/isolated/srkill-ai.lua#L1286)、[lua/ai/srkill-ai.lua:1125](../lua/ai/srkill-ai.lua#L1125)、[lua/ai/srkill-ai.lua:1226](../lua/ai/srkill-ai.lua#L1226) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_jiexicard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1453](../lua/ai/isolated/srkill-ai.lua#L1453)、[lua/ai/srkill-ai.lua:1413](../lua/ai/srkill-ai.lua#L1413) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_jiwucard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:3327](../lua/ai/isolated/srkill-ai.lua#L3327)、[lua/ai/srkill-ai.lua:3315](../lua/ai/srkill-ai.lua#L3315) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_jueliecard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1840](../lua/ai/isolated/srkill-ai.lua#L1840)、[lua/ai/srkill-ai.lua:1814](../lua/ai/srkill-ai.lua#L1814) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_lijiancard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:3189](../lua/ai/isolated/srkill-ai.lua#L3189)、[lua/ai/srkill-ai.lua:3172](../lua/ai/srkill-ai.lua#L3172) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_liuyuncard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:2504](../lua/ai/isolated/srkill-ai.lua#L2504)、[lua/ai/srkill-ai.lua:2471](../lua/ai/srkill-ai.lua#L2471) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_manwucard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:3236](../lua/ai/isolated/srkill-ai.lua#L3236)、[lua/ai/srkill-ai.lua:3221](../lua/ai/srkill-ai.lua#L3221) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_sanfencard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:518](../lua/ai/isolated/srkill-ai.lua#L518)、[lua/ai/srkill-ai.lua:452](../lua/ai/srkill-ai.lua#L452) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_shoujicard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:212](../lua/ai/isolated/srkill-ai.lua#L212)、[lua/ai/srkill-ai.lua:129](../lua/ai/srkill-ai.lua#L129) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_weibaocard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1348](../lua/ai/isolated/srkill-ai.lua#L1348)、[lua/ai/srkill-ai.lua:1290](../lua/ai/srkill-ai.lua#L1290) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_wenjiucard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:440](../lua/ai/isolated/srkill-ai.lua#L440)、[lua/ai/srkill-ai.lua:371](../lua/ai/srkill-ai.lua#L371) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_xingyicard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:3266](../lua/ai/isolated/srkill-ai.lua#L3266)、[lua/ai/srkill-ai.lua:3253](../lua/ai/srkill-ai.lua#L3253) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_yaozhancard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:396](../lua/ai/isolated/srkill-ai.lua#L396)、[lua/ai/srkill-ai.lua:325](../lua/ai/srkill-ai.lua#L325) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_yinmengcard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1782](../lua/ai/isolated/srkill-ai.lua#L1782)、[lua/ai/srkill-ai.lua:1747](../lua/ai/srkill-ai.lua#L1747) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sr_zhishicard` | 0 | 0 | — | — | [lua/ai/isolated/srkill-ai.lua:1954](../lua/ai/isolated/srkill-ai.lua#L1954)、[lua/ai/srkill-ai.lua:1922](../lua/ai/srkill-ai.lua#L1922) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_chanxianCard` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:565](../lua/ai/sy-ai.lua#L565) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:1804](../extensions/sy.lua#L1804) |
| `#sy_dihuiCard` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:464](../lua/ai/sy-ai.lua#L464)、[lua/ai/sy-ai.lua:471](../lua/ai/sy-ai.lua#L471) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:2672](../extensions/sy.lua#L2672) |
| `#sy_juwuCard` | 0 | 0 | — | — | [lua/ai/isolated/sy-ai.lua:1323](../lua/ai/isolated/sy-ai.lua#L1323)、[lua/ai/sy-ai.lua:1358](../lua/ai/sy-ai.lua#L1358) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_longnuCard` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:1222](../lua/ai/sy-ai.lua#L1222) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_luansiCard` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:411](../lua/ai/sy-ai.lua#L411)、[lua/ai/sy-ai.lua:422](../lua/ai/sy-ai.lua#L422) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:2763](../extensions/sy.lua#L2763) |
| `#sy_old_bolueCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:6](../lua/ai/mojiangprevious-ai.lua#L6) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_chanxianCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:634](../lua/ai/mojiangprevious-ai.lua#L634) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_dihuiCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:573](../lua/ai/mojiangprevious-ai.lua#L573)、[lua/ai/mojiangprevious-ai.lua:580](../lua/ai/mojiangprevious-ai.lua#L580) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_luansiCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:527](../lua/ai/mojiangprevious-ai.lua#L527)、[lua/ai/mojiangprevious-ai.lua:538](../lua/ai/mojiangprevious-ai.lua#L538) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_sanzhiCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:275](../lua/ai/mojiangprevious-ai.lua#L275)、[lua/ai/mojiangprevious-ai.lua:282](../lua/ai/mojiangprevious-ai.lua#L282) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_yaohuoCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:213](../lua/ai/mojiangprevious-ai.lua#L213)、[lua/ai/mojiangprevious-ai.lua:222](../lua/ai/mojiangprevious-ai.lua#L222) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_old_zuijiuCard` | 0 | 0 | — | — | [lua/ai/mojiangprevious-ai.lua:456](../lua/ai/mojiangprevious-ai.lua#L456) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#sy_yaohuoCard` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:272](../lua/ai/sy-ai.lua#L272)、[lua/ai/sy-ai.lua:279](../lua/ai/sy-ai.lua#L279) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:1522](../extensions/sy.lua#L1522) |
| `#sy_zhiheng` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:760](../lua/ai/sy-ai.lua#L760) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:642](../extensions/sy.lua#L642) |
| `#sy_zhongzhang` | 0 | 0 | — | — | [lua/ai/sy-ai.lua:916](../lua/ai/sy-ai.lua#L916) | Lua 明設；是否採用取決於產物類型 [extensions/sy.lua:3928](../extensions/sy.lua#L3928) |
| `#tc_huashen` | 0 | 0 | — | — | [lua/ai/GeniusPackageGod-ai.lua:1636](../lua/ai/GeniusPackageGod-ai.lua#L1636)、[lua/ai/GeniusPackageGod-ai.lua:1641](../lua/ai/GeniusPackageGod-ai.lua#L1641)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1778](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1778)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1783](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1783) | Lua 明設；是否採用取決於產物類型 [extensions/genius.lua:5891](../extensions/genius.lua#L5891) |
| `#tc_huishi` | 0 | 0 | — | — | [lua/ai/GeniusPackageGod-ai.lua:1666](../lua/ai/GeniusPackageGod-ai.lua#L1666)、[lua/ai/GeniusPackageGod-ai.lua:1671](../lua/ai/GeniusPackageGod-ai.lua#L1671)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1813](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1813)、[lua/ai/isolated/GeniusPackageGod-ai.lua:1818](../lua/ai/isolated/GeniusPackageGod-ai.lua#L1818) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#tc_shenfen` | 0 | 0 | — | — | [lua/ai/GeniusPackageGod-ai.lua:1586](../lua/ai/GeniusPackageGod-ai.lua#L1586) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#tianlai` | 0 | 0 | — | — | [lua/ai/mcompetition-ai.lua:493](../lua/ai/mcompetition-ai.lua#L493)（前綴）、[lua/ai/mcompetition-ai.lua:501](../lua/ai/mcompetition-ai.lua#L501)（前綴） | 動態前綴，沒有固定全名 |
| `#tietiCard` | 0 | 0 | — | — | [lua/ai/wolf1411-ai.lua:201](../lua/ai/wolf1411-ai.lua#L201) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#tobenature` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:1453](../lua/ai/isolated/yuri-ai.lua#L1453)、[lua/ai/yuri-ai.lua:1274](../lua/ai/yuri-ai.lua#L1274) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:8431](../extensions/yuri.lua#L8431) |
| `#tongtian_zhihengCard` | 0 | 0 | — | — | [lua/ai/hunlie-ai.lua:845](../lua/ai/hunlie-ai.lua#L845)、[lua/ai/hunlie-ai.lua:4804](../lua/ai/hunlie-ai.lua#L4804) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#twyj_huzhu` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:2447](../lua/ai/extra-ai.lua#L2447) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#twyj_rangyi` | 0 | 0 | — | — | [lua/ai/extra-ai.lua:2168](../lua/ai/extra-ai.lua#L2168) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#ujyaozhanCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:7122](../lua/ai/htms-ai.lua#L7122)、[lua/ai/isolated/htms-ai.lua:7215](../lua/ai/isolated/htms-ai.lua#L7215) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:24542](../extensions/htms.lua#L24542) |
| `#unlock` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3936](../lua/ai/isolated/yuri-ai.lua#L3936)、[lua/ai/yuri-ai.lua:4228](../lua/ai/yuri-ai.lua#L4228) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:14953](../extensions/yuri.lua#L14953) |
| `#wangwei` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:5696](../lua/ai/htms-ai.lua#L5696)、[lua/ai/isolated/htms-ai.lua:5799](../lua/ai/isolated/htms-ai.lua#L5799) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:20515](../extensions/htms.lua#L20515) |
| `#weareidle` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:3155](../lua/ai/isolated/yuri-ai.lua#L3155)、[lua/ai/yuri-ai.lua:3339](../lua/ai/yuri-ai.lua#L3339) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:13636](../extensions/yuri.lua#L13636) |
| `#weixing` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:3408](../lua/ai/gaoda-ai.lua#L3408) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#wzgzcard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:7461](../lua/ai/htms-ai.lua#L7461)、[lua/ai/isolated/htms-ai.lua:7551](../lua/ai/isolated/htms-ai.lua#L7551) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:25396](../extensions/htms.lua#L25396) |
| `#xinshengll` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:8698](../lua/ai/htms-ai.lua#L8698)、[lua/ai/isolated/htms-ai.lua:8647](../lua/ai/isolated/htms-ai.lua#L8647) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:28223](../extensions/htms.lua#L28223) |
| `#y_anxucard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:68](../lua/ai/shadow-ai.lua#L68) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:700](../extensions/shadow.lua#L700) |
| `#y_huanshicard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:486](../lua/ai/shadow-ai.lua#L486) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:852](../extensions/shadow.lua#L852) |
| `#y_jiefancard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:432](../lua/ai/shadow-ai.lua#L432) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:634](../extensions/shadow.lua#L634) |
| `#y_lianzhucard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:1439](../lua/ai/shadow-ai.lua#L1439) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:2614](../extensions/shadow.lua#L2614) |
| `#y_rendecard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:15](../lua/ai/shadow-ai.lua#L15) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#y_shenzhucard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:844](../lua/ai/shadow-ai.lua#L844) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:1506](../extensions/shadow.lua#L1506) |
| `#y_tiaoxincard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:238](../lua/ai/shadow-ai.lua#L238) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:174](../extensions/shadow.lua#L174) |
| `#y_xiangxicard` | 0 | 0 | — | — | [lua/ai/shadow-ai.lua:1172](../lua/ai/shadow-ai.lua#L1172) | Lua 明設；是否採用取決於產物類型 [extensions/shadow.lua:2104](../extensions/shadow.lua#L2104) |
| `#yanhuoacquirecard` | 0 | 0 | — | — | [lua/ai/erciyuan-ai.lua:1543](../lua/ai/erciyuan-ai.lua#L1543) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#yingxin` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:6261](../lua/ai/gaoda-ai.lua#L6261) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:19509](../extensions/gaoda.lua#L19509) |
| `#yingyanCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:794](../lua/ai/legends-ai.lua#L794) | Lua 明設；是否採用取決於產物類型 [extensions/legends.lua:3002](../extensions/legends.lua#L3002) |
| `#yohane` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:3460](../lua/ai/htms-ai.lua#L3460)、[lua/ai/isolated/htms-ai.lua:3609](../lua/ai/isolated/htms-ai.lua#L3609) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:13723](../extensions/htms.lua#L13723) |
| `#yugao` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:4887](../lua/ai/htms-ai.lua#L4887)（註） | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:18785](../extensions/htms.lua#L18785) |
| `#yuri_xueji` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:2502](../lua/ai/isolated/yuri-ai.lua#L2502)、[lua/ai/yuri-ai.lua:2533](../lua/ai/yuri-ai.lua#L2533) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:11538](../extensions/yuri.lua#L11538) |
| `#zaisheng` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:5260](../lua/ai/gaoda-ai.lua#L5260) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:16522](../extensions/gaoda.lua#L16522) |
| `#zangsongCard` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:4239](../lua/ai/htms-ai.lua#L4239)、[lua/ai/isolated/htms-ai.lua:4392](../lua/ai/isolated/htms-ai.lua#L4392) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:15873](../extensions/htms.lua#L15873) |
| `#zfduanhe` | 0 | 0 | — | — | [lua/ai/isolated/olddiy-ai.lua:156](../lua/ai/isolated/olddiy-ai.lua#L156)、[lua/ai/olddiy-ai.lua:68](../lua/ai/olddiy-ai.lua#L68) | Lua 明設；是否採用取決於產物類型 [extensions/olddiy.lua:119](../extensions/olddiy.lua#L119) |
| `#zhengsiZHCMTCard` | 0 | 0 | — | — | [lua/ai/zhenghuoCMT-ai.lua:161](../lua/ai/zhenghuoCMT-ai.lua#L161) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#zhiluanCard` | 0 | 0 | — | — | [lua/ai/mcompetition-ai.lua:220](../lua/ai/mcompetition-ai.lua#L220) | Lua 明設；是否採用取決於產物類型 [extensions/mcompetition.lua:798](../extensions/mcompetition.lua#L798) |
| `#zhisiCard` | 0 | 0 | — | — | [lua/ai/touhouproject-ai.lua:6361](../lua/ai/touhouproject-ai.lua#L6361) | 無明示 C++ 寫方；舊式 LuaSkillCard 可按 #物件名記錄 |
| `#zhonggong` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:1079](../lua/ai/gaoda-ai.lua#L1079) | Lua 明設；是否採用取決於產物類型 [extensions/gaoda.lua:4034](../extensions/gaoda.lua#L4034) |
| `#zjaojiaol` | 0 | 0 | — | — | [lua/ai/htms-ai.lua:6674](../lua/ai/htms-ai.lua#L6674)、[lua/ai/isolated/htms-ai.lua:6771](../lua/ai/isolated/htms-ai.lua#L6771) | Lua 明設；是否採用取決於產物類型 [extensions/htms.lua:23069](../extensions/htms.lua#L23069) |
| `#zurunoonkaeshi` | 0 | 0 | — | — | [lua/ai/isolated/yuri-ai.lua:4167](../lua/ai/isolated/yuri-ai.lua#L4167)、[lua/ai/yuri-ai.lua:4460](../lua/ai/yuri-ai.lua#L4460) | Lua 明設；是否採用取決於產物類型 [extensions/yuri.lua:15225](../extensions/yuri.lua#L15225) |
| `BuxuCard` | 0 | 0 | — | — | [lua/ai/mobile-ai.lua:3261](../lua/ai/mobile-ai.lua#L3261) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `DiaoduCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-transformation-ai.lua:1582](../lua/ai/original-hegemony/heg-transformation-ai.lua#L1582)（註） | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `GuAnxuCard` | 0 | 0 | — | — | [lua/ai/mobile-ai.lua:7024](../lua/ai/mobile-ai.lua#L7024) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `GuHeyunCard` | 0 | 0 | — | — | [lua/ai/mobile-ai.lua:7129](../lua/ai/mobile-ai.lua#L7129) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `GuJuaoCard` | 0 | 0 | — | — | [lua/ai/mobile-ai.lua:6160](../lua/ai/mobile-ai.lua#L6160) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `GuNiguCard` | 0 | 0 | — | — | [lua/ai/mobile-ai.lua:6187](../lua/ai/mobile-ai.lua#L6187) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `GuZhongeCard` | 0 | 0 | — | — | [lua/ai/tenyear_hc-ai.lua:9861](../lua/ai/tenyear_hc-ai.lua#L9861) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `HDiaoguiCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-lord_ex-ai.lua:853](../lua/ai/original-hegemony/heg-lord_ex-ai.lua#L853) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `HFanjianCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-standard-wu-ai.lua:590](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L590) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `HFenxunCard` | 0 | 0 | — | — | [lua/ai/isolated/hegemony-ai.lua:4889](../lua/ai/isolated/hegemony-ai.lua#L4889)、[lua/ai/original-hegemony/heg-common-ai.lua:989](../lua/ai/original-hegemony/heg-common-ai.lua#L989)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:2264](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L2264) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `HWoodenOxCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-strategic_advantage-ai.lua:1405](../lua/ai/original-hegemony/heg-strategic_advantage-ai.lua#L1405) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `IkShenaiCard` | 0 | 0 | — | — | [lua/ai/ikai-do-ai.lua:57](../lua/ai/ikai-do-ai.lua#L57) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `IkXinqiCard` | 0 | 0 | — | — | [lua/ai/ikai-do-ai.lua:163](../lua/ai/ikai-do-ai.lua#L163) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `IkZhihengCard` | 0 | 0 | — | — | [lua/ai/ikai-do-ai.lua:1323](../lua/ai/ikai-do-ai.lua#L1323) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `LianliSlashCard` | 0 | 0 | — | — | [lua/ai/isolated/yitian-ai.lua:483](../lua/ai/isolated/yitian-ai.lua#L483)、[lua/ai/yitian-ai.lua:479](../lua/ai/yitian-ai.lua#L479) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `SecondZhanyiCard` | 0 | 0 | — | — | [lua/ai/isolated/tenyear_hc-ai.lua:5454](../lua/ai/isolated/tenyear_hc-ai.lua#L5454)、[lua/ai/tenyear_hc-ai.lua:5037](../lua/ai/tenyear_hc-ai.lua#L5037) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ShefuCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-overseas-ai.lua:1357](../lua/ai/original-hegemony/heg-overseas-ai.lua#L1357) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `Shoot` | 0 | 0 | — | — | [lua/ai/gaodacard-ai.lua:7](../lua/ai/gaodacard-ai.lua#L7)、[lua/ai/isolated/gaodacard-ai.lua:34](../lua/ai/isolated/gaodacard-ai.lua#L34) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `TaichenFightCard` | 0 | 0 | — | — | [lua/ai/fancheng-ai.lua:49](../lua/ai/fancheng-ai.lua#L49)、[lua/ai/isolated/fancheng-ai.lua:77](../lua/ai/isolated/fancheng-ai.lua#L77) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `TenyearJiaozhaoCard` | 0 | 0 | — | — | [lua/ai/isolated/tenyear_st_standard-ai.lua:4107](../lua/ai/isolated/tenyear_st_standard-ai.lua#L4107)、[lua/ai/isolated/tenyear_st_standard-ai.lua:4108](../lua/ai/isolated/tenyear_st_standard-ai.lua#L4108)、[lua/ai/tenyear_st_standard-ai.lua:3807](../lua/ai/tenyear_st_standard-ai.lua#L3807)、[lua/ai/tenyear_st_standard-ai.lua:3808](../lua/ai/tenyear_st_standard-ai.lua#L3808) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `TenyearXianzhenCard` | 0 | 0 | — | — | [lua/ai/ol_st_standard-ai.lua:273](../lua/ai/ol_st_standard-ai.lua#L273)、[lua/ai/wind-ai.lua:362](../lua/ai/wind-ai.lua#L362)、[lua/ai/wind-ai.lua:387](../lua/ai/wind-ai.lua#L387) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ThNihuiEditCard` | 0 | 0 | — | — | [lua/ai/touhou-shin-ai.lua:878](../lua/ai/touhou-shin-ai.lua#L878)、[lua/ai/touhou-shin-ai.lua:892](../lua/ai/touhou-shin-ai.lua#L892) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `TransferCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-strategic_advantage-ai.lua:30](../lua/ai/original-hegemony/heg-strategic_advantage-ai.lua#L30) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ViewAsSkill_duoshiCard` | 0 | 0 | — | — | [lua/ai/original-hegemony/heg-standard-wu-ai.lua:927](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L927)、[lua/ai/original-hegemony/heg-standard-wu-ai.lua:928](../lua/ai/original-hegemony/heg-standard-wu-ai.lua#L928) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ViewAsSkill_mumengCard` | 0 | 0 | — | — | [lua/ai/isolated/hegemony-ai.lua:16010](../lua/ai/isolated/hegemony-ai.lua#L16010)、[lua/ai/original-hegemony/heg-overseas-ai.lua:899](../lua/ai/original-hegemony/heg-overseas-ai.lua#L899) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ZhiyuanCard` | 0 | 0 | — | — | [lua/ai/fancheng-ai.lua:29](../lua/ai/fancheng-ai.lua#L29)、[lua/ai/isolated/fancheng-ai.lua:58](../lua/ai/isolated/fancheng-ai.lua#L58) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `daijin` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:4257](../lua/ai/gaoda-ai.lua#L4257) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `fcj_pingcaiCard` | 0 | 0 | — | — | [lua/ai/fcDIY-ai.lua:3261](../lua/ai/fcDIY-ai.lua#L3261) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `gaoda_jianhun` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:4459](../lua/ai/gaoda-ai.lua#L4459) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `guanzhuCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:2299](../lua/ai/legends-ai.lua#L2299) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `hljx_wanrongCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:2117](../lua/ai/huanle-ai.lua#L2117) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `hlxg_fuhaiCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1815](../lua/ai/huanle-ai.lua#L1815) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `hlxg_jianjieCard` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:1803](../lua/ai/huanle-ai.lua#L1803) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `hlxg_jingong` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:4386](../lua/ai/huanle-ai.lua#L4386) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `hlxg_zongshi_yuanshao3Card` | 0 | 0 | — | — | [lua/ai/huanle-ai.lua:5711](../lua/ai/huanle-ai.lua#L5711) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `huancai` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:6019](../lua/ai/gaoda-ai.lua#L6019) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `jingxi` | 0 | 0 | — | — | [lua/ai/gaoda-ai.lua:6604](../lua/ai/gaoda-ai.lua#L6604) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kebeilianCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:457](../lua/ai/kearcane-ai.lua#L457) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kechengduxingCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1237](../lua/ai/kearjsrgqi-ai.lua#L1237) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kechengjinmieCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1674](../lua/ai/kearjsrgqi-ai.lua#L1674) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kechenglunshiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1293](../lua/ai/kearjsrgqi-ai.lua#L1293) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kechengqingjiaoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1413](../lua/ai/kearjsrgqi-ai.lua#L1413)（註） | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kefanmaoCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:89](../lua/ai/kearcane-ai.lua#L89) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keguangfuCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:533](../lua/ai/kearcane-ai.lua#L533) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keguishouyeCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:459](../lua/ai/isolated/keguibao-ai.lua#L459)、[lua/ai/keguibao-ai.lua:314](../lua/ai/keguibao-ai.lua#L314) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehaojinCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:488](../lua/ai/kearcane-ai.lua#L488) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehechiyingCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:4159](../lua/ai/kearjsrgqi-ai.lua#L4159) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehechushiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3561](../lua/ai/kearjsrgqi-ai.lua#L3561) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehedailaoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:4070](../lua/ai/kearjsrgqi-ai.lua#L4070) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehefuhaiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3644](../lua/ai/kearjsrgqi-ai.lua#L3644) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kehejinfaCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3668](../lua/ai/kearjsrgqi-ai.lua#L3668) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kejieguishouyeCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:1036](../lua/ai/isolated/keguibao-ai.lua#L1036)、[lua/ai/keguibao-ai.lua:876](../lua/ai/keguibao-ai.lua#L876) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kejieguizhashiCard` | 0 | 0 | — | — | [lua/ai/isolated/keguibao-ai.lua:762](../lua/ai/isolated/keguibao-ai.lua#L762)、[lua/ai/keguibao-ai.lua:612](../lua/ai/keguibao-ai.lua#L612) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keliezhenCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:160](../lua/ai/kearnews-ai.lua#L160) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kemumuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1031](../lua/ai/kearnews-ai.lua#L1031) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewchengxiangCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:929](../lua/ai/kearnews-ai.lua#L929) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewqieshuiCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1626](../lua/ai/kearnews-ai.lua#L1626) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewsangzhiCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1327](../lua/ai/kearnews-ai.lua#L1327)（註） | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewwangmiuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1802](../lua/ai/kearnews-ai.lua#L1802) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewwenxiangCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:590](../lua/ai/kearnews-ai.lua#L590) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kenewzahuoCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1394](../lua/ai/kearnews-ai.lua#L1394) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keolqingyiCard` | 0 | 0 | — | — | [lua/ai/newgenerals-ai.lua:1542](../lua/ai/newgenerals-ai.lua#L1542) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keqiangwuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1068](../lua/ai/kearnews-ai.lua#L1068) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keqiguanhuoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:399](../lua/ai/kearjsrgqi-ai.lua#L399) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keqipingtaoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:181](../lua/ai/kearjsrgqi-ai.lua#L181) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keqishelunCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:962](../lua/ai/kearjsrgqi-ai.lua#L962) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keqiyizhengCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:1095](../lua/ai/kearjsrgqi-ai.lua#L1095) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kequshangCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:372](../lua/ai/kearnews-ai.lua#L372) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keshenghuixueCard` | 0 | 0 | — | — | [lua/ai/keshengbao-ai.lua:203](../lua/ai/keshengbao-ai.lua#L203) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kesuniCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:884](../lua/ai/kearnews-ai.lua#L884) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `ketiaoxinCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1236](../lua/ai/kearnews-ai.lua#L1236) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kexiajuetwoCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:427](../lua/ai/kearnews-ai.lua#L427) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kexihuoCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:1583](../lua/ai/kearnews-ai.lua#L1583) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keyanzhuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:792](../lua/ai/kearnews-ai.lua#L792) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `keyujiCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:156](../lua/ai/kearcane-ai.lua#L156) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kezhaofuCard` | 0 | 0 | — | — | [lua/ai/kearnews-ai.lua:839](../lua/ai/kearnews-ai.lua#L839) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kezhuanfenjianCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2638](../lua/ai/kearjsrgqi-ai.lua#L2638)（註） | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kezhuanjiaohaoCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2779](../lua/ai/kearjsrgqi-ai.lua#L2779)（註） | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kezhuanxushiCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:2583](../lua/ai/kearjsrgqi-ai.lua#L2583) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `kezhuanyangmingCard` | 0 | 0 | — | — | [lua/ai/kearjsrgqi-ai.lua:3206](../lua/ai/kearjsrgqi-ai.lua#L3206) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `lol_jiushuCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:2275](../lua/ai/legends-ai.lua#L2275) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `lumangCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:2003](../lua/ai/legends-ai.lua#L2003) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `olxiaofan` | 0 | 0 | — | — | [lua/ai/isolated/newgenerals-ai.lua:6780](../lua/ai/isolated/newgenerals-ai.lua#L6780)、[lua/ai/newgenerals-ai.lua:5978](../lua/ai/newgenerals-ai.lua#L5978) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `playmovesoldierCard` | 0 | 0 | — | — | [lua/ai/kearcane-ai.lua:607](../lua/ai/kearcane-ai.lua#L607) | 無明示 C++ 寫方；須依實際牌或外掛確認 |
| `shixueCard` | 0 | 0 | — | — | [lua/ai/legends-ai.lua:1871](../lua/ai/legends-ai.lua#L1871) | 無明示 C++ 寫方；須依實際牌或外掛確認 |

## 非單一常數的 60 個本體

下列保留每個分支的回傳邏輯，含空值、技能名和無法在編譯時列完的實際牌類。OLCardConversion 例如可依建構參數產生酒，其 Analeptic 結果另見 [OL 酒池](../src/package/ol-strengthen.cpp#L3385)。

| 覆寫 | 本體 |
|---|---|
| [FaqiVs](../src/package/doudizhu.cpp#L1326) | `const int id = request.initiator ? request.initiator->getSkillInstanceStateValue(objectName(), request.activationRef.key.instanceID, "pendingCardId", -1).toInt() : -1; const Card *card = id >= 0 ? Sanguosha->getEngineCard(id) : nullptr; return card ? card->getClassName() : QString();` |
| [IfBaqiViewAs](../src/package/dream.cpp#L2935) | `return request.pattern == "@@ifbaqi" ? QString("Slash") : QString("IfBaqiCard");` |
| [Yeyan](../src/package/fire.cpp#L1083) | `return request.selectedCardIds.isEmpty() ? "SmallYeyanCard" : "GreatYeyanCard";` |
| [HMidaoViewAsSkill](../src/package/h-lord-ex.cpp#L879) | `if (!cardSelectionFeasible(request)) return QString(); return Sanguosha->getCard(request.selectedCardIds.first())->getClassName();` |
| [HAocaiViewAsSkill](../src/package/h-lord-ex.cpp#L3237) | `QScopedPointer<Card> card(Sanguosha->cloneCard(request.pattern.split('+').first())); return card ? card->getClassName() : QString();` |
| [HZhenxiTrick](../src/package/h-mol.cpp#L1497) | `if (!cardSelectionFeasible(request)) return QString(); return Sanguosha->getCard(request.selectedCardIds.first())->getSuit() == Card::Diamond ? "Indulgence" : "SupplyShortage";` |
| [HLongdanXH](../src/package/h-power.cpp#L1838) | `if (!cardSelectionFeasible(request)) return QString(); return Sanguosha->getCard(request.selectedCardIds.first())->isKindOf("Slash") ? "Jink" : "Slash";` |
| [HRuleReward](../src/package/h-rule-cards.cpp#L91) | `return history;` |
| [FiveLinesVS](../src/package/joy.cpp#L578) | `const int hp = request.initiator ? request.initiator->getHp() : 0; return hp <= 1 ? "NosRendeCard" : hp == 3 ? "JieyinCard" : hp == 4 ? "Indulgence" : "NosKurouCard";` |
| [MTXianzhengVS](../src/package/maotu.cpp#L262) | `return cardHistoryKey("slash", "Slash");` |
| [MTRenyiVS](../src/package/maotu.cpp#L1319) | `if (isDistribution(request)) return "MTRenyiCard"; const int id = request.initiator ? request.initiator->getSkillInstanceStateValue("mtrenyi", request.activationRef.key.instanceID, "basic_id", -1).toInt() : -1; return id < 0 ? objectName() : cardHistoryKey(Sanguosha->getEngineCard(id)->objectName(), objectName());` |
| [MTFeirenVS](../src/package/maotu.cpp#L1477) | `return cardHistoryKey("slash", "Slash");` |
| [MTWangheVS](../src/package/maotu.cpp#L4313) | `return cardHistoryKey(chosenName(request), objectName());` |
| [MeleePeach](../src/package/meleemode.cpp#L171) | `return request.reason == CardUseStruct::CARD_USE_REASON_PLAY \|\| request.pattern.contains("slash", Qt::CaseInsensitive) ? "Slash" : "Jink";` |
| [MobileQiaoshuiViewAsSkill](../src/package/mobile-strengthen.cpp#L3777) | `return r.pattern=="@@mobileqiaoshui!"?"ExtraCollateralCard":"MobileQiaoshuiCard";` |
| [CsXiaolu](../src/package/mobile.cpp#L1577) | `return request.pattern.startsWith("@@csxiaolu") ? "CsXiaolu2Card" : "CsXiaoluCard";` |
| [CsKuiji](../src/package/mobile.cpp#L1662) | `return request.pattern == "@@cskuiji" ? "CsKuijiDisCard" : "CsKuijiCard";` |
| [YangmingVs](../src/package/mobile.cpp#L2377) | `return request.selectedCardIds.size() == 1 ? Sanguosha->getCard(request.selectedCardIds.first())->getClassName() : QString();` |
| [XingZhilve](../src/package/mobile.cpp#L7071) | `return request.pattern == "@@xingzhilve!" \|\| request.userString == "slash" ? "Slash" : "XingZhilveCard";` |
| [Baoxivs](../src/package/mobile.cpp#L8095) | `return request.pattern == "@@baoxi1" ? "Duel" : "Slash";` |
| [Limu](../src/package/mobile.cpp#L10673) | `return request.userString == "indulgence" ? "Indulgence" : "LimuCard";` |
| [JibingVS](../src/package/mobile.cpp#L14017) | `return cardName(request) == "jink" ? "Jink" : "Slash";` |
| [Wuyuan](../src/package/mobile.cpp#L14336) | `return objectName() == "wuyuan" ? "WuyuanCard" : "TenyearWuyuanCard";` |
| [Zhujin](../src/package/mobile.cpp#L19119) | `const QString name = cardName(request); return name == "slash" ? "Slash" : name == "jink" ? "Jink" : "Nullification";` |
| [Longhun](../src/package/mountain.cpp#L2521) | `if (request.selectedCardIds.isEmpty()) return QString(); switch (Sanguosha->getCard(request.selectedCardIds.first())->getSuit()) { case Card::Spade: return "Nullification"; case Card::Heart: return "Peach"; case Card::Club: return "Jink"; case Card::Diamond: return "FireSlash"; default: return QString(); }` |
| [OLCardConversion](../src/package/ol-strengthen.cpp#L128) | `Card *card = Sanguosha->cloneCard(cardName); const QString key = card ? card->getClassName() : QString(); delete card; return key;` |
| [OLLongdan](../src/package/ol-strengthen.cpp#L687) | `const Card *card = createCard(request); const QString key = card ? card->getClassName() : QString(); delete card; return key;` |
| [OLZhibaAction](../src/package/ol-strengthen.cpp#L2841) | `return attached ? "OLZhibaPindianCard" : "OLZhibaCard";` |
| [Tunan](../src/package/ol.cpp#L117) | `if (request.reason == CardUseStruct::CARD_USE_REASON_PLAY) return "TunanCard"; if (request.pattern == "@@tunan2!") return "Slash"; const int id = responseCardId(request); return id < 0 ? QString() : QString::fromLatin1(Sanguosha->getCard(id)->getRealCard()->metaObject()->className());` |
| [Chixin](../src/package/ol.cpp#L5026) | `return request.pattern == "jink" ? "Jink" : "Slash";` |
| [XiaoxinDingpan](../src/package/ol.cpp#L10689) | `return objectName();` |
| [Lianzhu](../src/package/ol.cpp#L16763) | `return objectName() == "tenyearlianzhu" ? "TenyearLianzhuCard" : "LianzhuCard";` |
| [Weijing](../src/package/ol.cpp#L19242) | `return request.pattern == "jink" ? "Jink" : "Slash";` |
| [Jianji](../src/package/ol.cpp#L21230) | `const int id = responseCardId(request); return request.reason == CardUseStruct::CARD_USE_REASON_PLAY \|\| id < 0 ? QString("JianjiCard") : QString::fromLatin1(Sanguosha->getCard(id)->getRealCard()->metaObject()->className());` |
| [JinXiongzhi](../src/package/olwenwu.cpp#L176) | `return request.reason == CardUseStruct::CARD_USE_REASON_PLAY ? "JinXiongzhiCard" : responseId(request) >= 0 ? Sanguosha->getCard(responseId(request))->getClassName() : QString();` |
| [JinCaiwangVS](../src/package/olwenwu.cpp#L887) | `const QString name = conversionName(request); return name == "slash" ? "Slash" : name == "jink" ? "Jink" : "Nullification";` |
| [JinXianwan](../src/package/olwenwu.cpp#L5163) | `return request.userString == "jink" ? "Jink" : "Slash";` |
| [FanghunViewAsSkill](../src/package/sp.cpp#L1873) | `return materialClass(request) == "Slash" ? "Jink" : "Slash";` |
| [Zhanyi](../src/package/sp.cpp#L2671) | `return basicMode(request.initiator, request.activationRef.key.instanceID) ? ViewAsSkillV2::historyKey(request) : QStringLiteral("ZhanyiCard");` |
| [RendeViewAsSkill](../src/package/standard-generals.cpp#L1455) | `return objectName() == "nosrende" ? "NosRendeCard" : "RendeCard";` |
| [Longdan](../src/package/standard-generals.cpp#L2164) | `return materialClass(request) == "Slash" ? "Jink" : "Slash";` |
| [TenyearRendeVS](../src/package/tenyear-strengthen.cpp#L387) | `if (request.reason == CardUseStruct::CARD_USE_REASON_PLAY) return "TenyearRendeCard"; if (!request.initiator) return QString(); const int id = request.initiator->getMark("tenyearrende_id-PlayClear") - 1; const Card *card = id >= 0 ? Sanguosha->getEngineCard(id) : nullptr; return card ? card->getClassName() : QString();` |
| [Quzhou](../src/package/tenyear.cpp#L6919) | `return request.selectedCardIds.isEmpty() ? QStringLiteral("QuzhouCard") : Sanguosha->getCard(request.selectedCardIds.first())->getClassName();` |
| [JiaozhaoVS](../src/package/yczh2016.cpp#L198) | `if (!conversion(request)) return "JiaozhaoCard"; Card *card = Sanguosha->cloneCard(state(request).value("declaration").toString()); if (!card) return objectName(); const QString key = card->getClassName(); delete card; return key;` |
| [JisheVS](../src/package/yczh2016.cpp#L1221) | `return request.reason == CardUseStruct::CARD_USE_REASON_PLAY ? "JisheDrawCard" : "JisheCard";` |
| [ZhongjianVS](../src/package/yczh2017.cpp#L535) | `return objectName() == "zhongjian" ? "ZhongjianCard" : "OLZhongjianCard";` |
| [WenguaVS](../src/package/yczh2017.cpp#L1118) | `return objectName() == "wengua" ? "WenguaCard" : "WenguagiveCard";` |
| [KuizhuViewAsSkill](../src/package/yin.cpp#L538) | `return objectName() == "kuizhu" ? "KuizhuCard" : "OLKuizhuCard";` |
| [ZhenliangVS](../src/package/yin.cpp#L1334) | `return objectName() == "olzhenliang" ? "OLZhenliangCard" : "ZhenliangCard";` |
| [YHDuweiVS](../src/package/yinhu.cpp#L3219) | `const QString name = request.initiator ? request.initiator->property("yhduwei_damage_card").toString() : QString(); Card *card = name.isEmpty() ? nullptr : Sanguosha->cloneCard(name); if (!card) return objectName(); const QString key = card->getClassName(); card->deleteLater(); return key;` |
| [YHMeiying](../src/package/yinhu.cpp#L3998) | `if (request.pattern == "@@yhmeiying" && !request.selectedCardIds.isEmpty()) { const Card *card = Sanguosha->getCard(request.selectedCardIds.first()); if (card) return card->getClassName(); } return "YHMeiyingCard";` |
| [YHBozhiVS](../src/package/yinhu.cpp#L4028) | `const QString name = request.initiator ? request.initiator->property("YHBozhiRecordTrick").toString() : QString(); Card *card = name.isEmpty() ? nullptr : Sanguosha->cloneCard(name); if (!card) return objectName(); const QString key = card->getClassName(); card->deleteLater(); return key;` |
| [Lexue](../src/package/yitian.cpp#L1798) | `if (request.selectedCardIds.isEmpty()) return "LexueCard"; Card *card = Sanguosha->cloneCard(state(request).value("name").toString()); const QString name = card ? card->getClassName() : objectName(); delete card; return name;` |
| [JieyueVS](../src/package/yjcm.cpp#L2083) | `return request.pattern == "@@jieyue" ? "JieyueCard" : request.pattern == "jink" ? "Jink" : "Nullification";` |
| [Anxu](../src/package/yjcm2012.cpp#L1204) | `return voluntaryGift ? "OlAnxuCard" : "AnxuCard";` |
| [ChunlaoViewAsSkill](../src/package/yjcm2012.cpp#L1508) | `return request.pattern == "@@chunlao" ? "ChunlaoCard" : "ChunlaoWineCard";` |
| [Huaiyi](../src/package/yjcm2015.cpp#L424) | `return request.reason == CardUseStruct::CARD_USE_REASON_PLAY ? "HuaiyiCard" : "HuaiyiSnatchCard";` |
| [YjYanyuVS](../src/package/yjcm2015.cpp#L1602) | `return objectName() == "yjyanyu" ? "YjYanyuCard" : "OLJieYanyuCard";` |
| [Shujian](../src/package/yjcm2022.cpp#L1199) | `return request.reason == CardUseStruct::CARD_USE_REASON_PLAY ? "ShujianCard" : "Dismantlement";` |
| [ThQimei](../src/package/yjcm2023.cpp#L792) | `if (request.reason == CardUseStruct::CARD_USE_REASON_PLAY) return "ThQimeiCard"; const Card *card = request.selectedCardIds.isEmpty() ? nullptr : Sanguosha->getCard(request.selectedCardIds.first()); return card ? card->getClassName() : QString();` |

## 事件查詢的呼叫點

套件內直接呼叫 queryCardHistory 共 24 處。只有兩處傳入非空類名，其他呼叫省略類名或傳入空 QString，依普通牌範圍查詢。具名時只要牌的 classes 或該次 history_key 命中便納入一次，沒有對子類別名做家族展開。[查詢條件](../src/server/room.cpp#L662)

| 直接呼叫 | 篩選 |
|---|---|
| [src/package/dream.cpp:2779](../src/package/dream.cpp#L2779) | 全部普通牌 |
| [src/package/exclusive-cards.cpp:734](../src/package/exclusive-cards.cpp#L734) | 全部普通牌 |
| [src/package/h-momentum.cpp:325](../src/package/h-momentum.cpp#L325) | 全部普通牌 |
| [src/package/h-newsgs.cpp:354](../src/package/h-newsgs.cpp#L354) | 全部普通牌 |
| [src/package/h-newsgs.cpp:3749](../src/package/h-newsgs.cpp#L3749) | 全部普通牌 |
| [src/package/h-standard-wu-generals.cpp:49](../src/package/h-standard-wu-generals.cpp#L49) | 全部普通牌 |
| [src/package/hayate.cpp:538](../src/package/hayate.cpp#L538) | GodSalvation |
| [src/package/maotu.cpp:2281](../src/package/maotu.cpp#L2281) | 全部普通牌 |
| [src/package/maotu.cpp:4465](../src/package/maotu.cpp#L4465) | 全部普通牌 |
| [src/package/maotu.cpp:4527](../src/package/maotu.cpp#L4527) | 全部普通牌 |
| [src/package/mobile-strengthen.cpp:5059](../src/package/mobile-strengthen.cpp#L5059) | 全部普通牌 |
| [src/package/mobileshiji.cpp:3297](../src/package/mobileshiji.cpp#L3297) | 全部普通牌 |
| [src/package/ol-strengthen.cpp:3547](../src/package/ol-strengthen.cpp#L3547) | 全部普通牌 |
| [src/package/ol-strengthen.cpp:7464](../src/package/ol-strengthen.cpp#L7464) | 全部普通牌 |
| [src/package/ol.cpp:12581](../src/package/ol.cpp#L12581) | 全部普通牌 |
| [src/package/olwenwu.cpp:2345](../src/package/olwenwu.cpp#L2345) | 全部普通牌 |
| [src/package/olwenwu.cpp:4689](../src/package/olwenwu.cpp#L4689) | 全部普通牌 |
| [src/package/sp.cpp:3940](../src/package/sp.cpp#L3940) | 全部普通牌 |
| [src/package/special1v1.cpp:925](../src/package/special1v1.cpp#L925) | 全部普通牌 |
| [src/package/tenyear-strengthen.cpp:2641](../src/package/tenyear-strengthen.cpp#L2641) | 全部普通牌 |
| [src/package/yjcm2013.cpp:1899](../src/package/yjcm2013.cpp#L1899) | 全部普通牌 |
| [src/package/yjcm2014.cpp:54](../src/package/yjcm2014.cpp#L54) | 全部普通牌 |
| [src/package/yjcm2015.cpp:1955](../src/package/yjcm2015.cpp#L1955) | BasicCard |
| [src/package/yjcm2023.cpp:435](../src/package/yjcm2023.cpp#L435) | 全部普通牌 |

透過 [countHistoryCards](../src/server/room.cpp#L692) 轉呼叫時也必須檢查第三參數。下列逐一列出帶非空類名的套件呼叫（含變數 kind）。

| 計數呼叫 | 參數 |
|---|---|
| [src/package/doudizhu.cpp:3158](../src/package/doudizhu.cpp#L3158) | `kind` |
| [src/package/godlailailai.cpp:785](../src/package/godlailailai.cpp#L785) | `"Slash"` |
| [src/package/h-power.cpp:1710](../src/package/h-power.cpp#L1710) | `"Slash"` |
| [src/package/h-standard-shu-generals.cpp:102](../src/package/h-standard-shu-generals.cpp#L102) | `"Slash"` |
| [src/package/inovation.cpp:1465](../src/package/inovation.cpp#L1465) | `"Slash"` |
| [src/package/jiange-defense.cpp:2091](../src/package/jiange-defense.cpp#L2091) | `"Slash"` |
| [src/package/maotu.cpp:1154](../src/package/maotu.cpp#L1154) | `"Analeptic"` |
| [src/package/mobile.cpp:26140](../src/package/mobile.cpp#L26140) | `"Slash"` |
| [src/package/mobile.cpp:26141](../src/package/mobile.cpp#L26141) | `"Slash"` |
| [src/package/ol-strengthen.cpp:2069](../src/package/ol-strengthen.cpp#L2069) | `"TrickCard"` |
| [src/package/olwenwu.cpp:3478](../src/package/olwenwu.cpp#L3478) | `"JinSanchenCard"` |
| [src/package/standard-generals.cpp:3147](../src/package/standard-generals.cpp#L3147) | `"Slash"` |
| [src/package/standard-generals.cpp:3148](../src/package/standard-generals.cpp#L3148) | `"Slash"` |
| [src/package/tenyear-strengthen.cpp:685](../src/package/tenyear-strengthen.cpp#L685) | `"Slash"` |

## 重查方法

在專案根目錄執行。第一條只數套件 cpp 的行內覆寫；第二條可核對標頭和類別外定義。逐鍵表先隔離函式本體，再取第一個裸字串 return 重建「基準」，不將輸入 pattern、狀態欄位名或 isKindOf 的測試字串當成額外回傳鍵。

```sh
rg --no-filename -g '*.cpp' 'historyKey\(.*\) const override' src/package | wc -l
rg -n 'QString (\w+::)?historyKey\(' src/package -g '*.h' -g '*.cpp'
rg -n --no-ignore -g '*.lua' -g '!temp/**' '(hasUsed|usedTimes|getStrategyHasUsed|getStrategyUsedTimes)\(' extensions lua
rg --no-ignore --hidden -o -g '*.lua' "(hasUsed|usedTimes)\(\s*['\"][^'\"]+['\"]" lua/ai
rg -n '(queryCardHistory|countHistoryCards)\(' src/package
```

證據是本機 debug 工作樹（HEAD `248e41e6`）的靜態讀取點。外掛可動態組字、在執行時新增卡牌，且部分 Lua 檔不受 Git 追蹤。「未見專用讀者」可用來挑選後續對局案例，不能單憑這一欄刪覆寫。
