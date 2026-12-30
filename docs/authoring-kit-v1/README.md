# 自創武將作者套件 v1

每位玩家以自己的持久角色檔案綁定一名自創武將。符合條件的本人選擇可累積跨局進度，每條打法達標後由玩家親自從至少兩個專屬新技能中選一項。

複製整個目錄即可離線創作，使用 Python 3.9 以上。純資料角色只需 Python。含 Lua 的角色另需 Lua 5.4.x 的 `luac`，它只做語法編譯。範例與私人檔可在目錄外存放。

```text
python check.py starter
python check.py examples/field-medic --private examples/private-synthetic.json
python check.py examples/steppe-rider --luac PATH_TO_LUAC
```

| 結果 | 退出碼 | 含義 |
| --- | --- | --- |
| `PASS` | 0 | 公開定義通過檢查。若有 Lua，清單、內容雜湊、許可面及 5.4.x 語法均通過。若帶私人檔，另核對資料形狀與可重算進度。 |
| `UNVERIFIED` | 2 | Lua 編譯器缺失、錯版或無法完成檢查。 |
| `FAIL` | 1 | 驗證失敗，訊息會標記欄位、manifest、綁定、Lua 語法或 API 等類別。 |

- [繁中規格](SPEC.md)說明公開定義、結算時機、證據與選招契約。
- [發布記錄](RELEASE.md)列出交付檔案、離線驗收案例及實際結果。
- [可直接複製的創作指引](AGENT-PROMPT.md)可交給本機 agent。
- [starter](starter/character.json)是可編輯的純資料起點。
- [私人日常流程](PRIVATE-SESSION.md)以中性角色開局，從提供的對局證據判讀多種打法。達標後由本人選招。
- [軍醫杜蘅](examples/field-medic/character.json)包含自救與傷中救人兩條路線。救援路線可選加強照護後的手牌補給，或提高備藥容量。
- [游騎閻飛](examples/steppe-rider/character.json)混用資料起始技及包內 Lua 成長技。「追燼」比較傷者與自己的體力，「踏風」結合有條件的響應收益與手牌上限輔助效果。
- [公開 schema](schema/character.schema.json)、[私人 schema](schema/private.schema.json)、[軍醫合成私人檔](examples/private-synthetic.json)、[游騎合成私人檔](examples/private-rider-synthetic.json)及[離線 API 快照](portable-api.json)隨包提供。

### 遊戲內玩法與作者工具

在本機自開單將身份房，選「無名旅人」後照常打牌。進度在終局同步，同一局每個方向最多計一次。某個方向在兩個不同的合格對局都達成後，由本人從該方向的兩招選一招，下局生效。進攻、防守、救援可並行，尚無足夠觀察時保留未知。原生預設與作者工具採用同一份 [中性角色定義](neutral/character.json)。

第一次玩，先在首頁開啟「專屬角色成長」並綁定無名旅人。遊戲從本人可選擇放棄的實體手牌取證。例如親自出【殺】令原選目標受傷、成功打出一張【閃】，或以【桃】令另一名瀕死者回復一點體力，即可累積相應方向。結算畫面會列出本局有進展的方向。往後也可從遊戲選單查看累積局數與候選技能。

`session.py` 是可攜的作者工具，用於離線讀取證據、核對規則和演練私人流程。現階段須手動供應證據檔，主要的遊戲內流程不以執行此工具為前提。

### 作者工作流程

1. 複製 starter 或範例到新角色目錄。角色名稱、技能正文和成長打法可改，人名與資料 ID 分別管理。初次發佈後沿用穩定 ID。
2. 純資料角色直接檢查。混合或 Lua 角色在 `lua/skills.lua` 編寫許可範圍內的 Assembly 宣告與回呼，並產生 `lua/character.lua`。進入角色目錄前先建立其 `lua` 子目錄。在 POSIX shell 或 Windows cmd 使用下列命令，PowerShell 亦可透過 `cmd /d /c` 跑第一行以保留 UTF-8。
3. 改完 Lua 用 `--seal` 重封 manifest，再以獨立指令重驗。封裝前需通過 Lua 語法與 API 檢查。私人檔放在角色目錄外。

```text
python check.py my-character --print-entry > my-character/lua/character.lua
python check.py my-character --seal --luac PATH_TO_LUAC
python check.py my-character --luac PATH_TO_LUAC
```

遊戲內原生流程適用於內建的「無名旅人」。套件可離線創作和檢查自訂角色，自訂角色的通用載入、混合資料與 Lua 的執行仍需原生整合。離線結果也不涵蓋遊戲內完整流程的驗收。

### 開發者重建 API 原始碼來源

在 QSanguosha-v2 原始碼工作樹執行 `python tools/authoring/build_portable_authoring_api.py`。生成器從指定 commit 的 Git blob 讀取固定來源與行，寫入完整來源 SHA-256。作者平常直接讀隨包的 `portable-api.json`。

`diyWorkbenchReferenceOnly` 列出原 DIY 工作台的 TriggerSkillV2 專用清單。兩邊共用的名稱如 `isAlive` 與 `drawCards` 仍依本套件的許可表查核；創作本套件 Lua 時，使用 `effects`、`events`、`methods`、`members` 所限定的介面。Assembly 是本套件入口，工作台清單供來源對照。
