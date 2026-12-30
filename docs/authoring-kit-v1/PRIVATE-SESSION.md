# 私人日常流程

`session.py` 預設綁定「無名旅人」，起始效果只增加手牌上限。無需預先填打法、候選或偏好。工具讀取已提供的單次決策證據，分別重算進攻、防守、救援三條路線。每條均以不同正式對局的合格成功數計算，可同時進展及達標。

這是離線作者工具。遊戲內的內建「無名旅人」可在本機自開單將身份房使用，終局由遊戲同步進度。遊戲存檔與這裡的可攜私人範例各由自己的入口管理，自訂角色的通用載入尚未接到原生流程。

## 指令

以下以套件旁的私人目錄為例。先建立 `../private`，只在本機保存，不納入公開角色、套件或 Git。需要指定其他公開角色時，在子命令前加 `--character PATH_TO_CHARACTER_DIR`。

```text
python session.py --private ../private/me.json bind
python session.py --private ../private/me.json observe ../private/one-evidence.json
python session.py --private ../private/me.json report
python session.py --private ../private/me.json choose guard table_companion_hero_hold --actor-profile-id YOUR_PROFILE_UUID
```

- `bind` 建立持久 UUID 並印出角色、空白進度及 profileID。保留這份私人檔，下次直接用原檔。
- `observe` 接收符合私人 schema 的一筆 `evidence` 成員。角色 ID 和已知操作者 profileID 必須與綁定一致。格式及內容一致性合格的紀錄可保存，未通過計分資格的紀錄不增加進度。CLI 由作者供應證據檔，合成軍醫與游騎檔可用來查看紀錄形狀。
- `report` 讀取既有私人檔，唯讀輸出每條理由、已計入的對局 ID、分子與門檻。每個 route 可為 `observing`、`ready` 或 `chosen`。同一局同一風格只增一格，多個風格可同時列為 `ready`。輸出含私人識別資料，請與公開角色檔分開。
- `choose` 由本人輸入已達標路線中想要的技能，UUID 需與本機綁定相符。只記錄本人選招意向。未達標、未知技能、其他人的 UUID 或已選後要求改成另一招會拒絕。

零紀錄代表尚未觀察到合格成功。現有歷史證據缺少對全局合法機會的完整覆蓋，因此報告的機會覆蓋為 `unknown`。同一個對局及決策 ID 的完全相同重送不會再寫檔，內容不同的重送會回報 `E_CONFLICT`。變更先驗證再原子更新。若中斷留下 `.lock`，須確認該 PID 已離開且沒有正在寫入才可移除該鎖。

原有 starter、v1 私人格式與早期範例可沿用。新私人檔無需保存 `candidateRoutes`。舊檔若帶此欄仍會核對，匯入新證據成功後工具會重算它。原有 `selections` 仍按同一路線最多一個本人選招的規則查核。
