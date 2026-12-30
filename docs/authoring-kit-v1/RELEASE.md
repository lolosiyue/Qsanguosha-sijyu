# 作者套件 v1 發布記錄

本次 Git 交付都是新增檔案，共 18 個。套件目錄內 17 個檔案可一併搬移，目錄外的 API 生成器供原始碼工作樹重建快照。沒有新增測試目標或測試檔，也沒有改動 runtime、DIY 工作台或建置設定。工作樹中原有的其他修改在交付範圍外。

## Git 檔案清單

```text
docs/authoring-kit-v1/.gitattributes
docs/authoring-kit-v1/AGENT-PROMPT.md
docs/authoring-kit-v1/README.md
docs/authoring-kit-v1/RELEASE.md
docs/authoring-kit-v1/SPEC.md
docs/authoring-kit-v1/check.py
docs/authoring-kit-v1/examples/field-medic/character.json
docs/authoring-kit-v1/examples/private-rider-synthetic.json
docs/authoring-kit-v1/examples/private-synthetic.json
docs/authoring-kit-v1/examples/steppe-rider/character.json
docs/authoring-kit-v1/examples/steppe-rider/lua/character.lua
docs/authoring-kit-v1/examples/steppe-rider/lua/skills.lua
docs/authoring-kit-v1/examples/steppe-rider/manifest.json
docs/authoring-kit-v1/portable-api.json
docs/authoring-kit-v1/schema/character.schema.json
docs/authoring-kit-v1/schema/private.schema.json
docs/authoring-kit-v1/starter/character.json
tools/authoring/build_portable_authoring_api.py
```

## 離線驗收

在工作樹外以複製的套件執行。starter、軍醫及其合成私人檔、游騎及其合成私人檔均預期並實際得到 `PASS`、退出碼 0。以真實 Lua 5.4.8 `luac -p` 驗證游騎，得到 `PASS`、退出碼 0；以真實 Lua 5.3.6 或指定找不到的 `luac` 驗證，兩者均預期並實際得到 `UNVERIFIED`、退出碼 2。

| 暫存副本中的負例 | 預期 | 實際 |
| --- | --- | --- |
| 把結算時機改成未知事件 | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），`criterion.timing` 不在列舉 |
| 移除私人證據的 `decision.origin` | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），`missing ['origin']` |
| 在私人綁定加入 `screenName` | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），`unexpected fields ['screenName']` |
| 在公開角色加入 `profileID` | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），`unexpected fields ['profileID']` |
| 在公開技能效果加入 `global` | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），效果不符合任何許可形狀 |
| 同一技能設兩個 active | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），每技能最多一個 active/viewas |
| 重複技能 ID | `FAIL E_SCHEMA`（1） | `FAIL E_SCHEMA`（1），`duplicate skill ID` |
| 改壞 manifest 的 SHA-256 | `FAIL E_HASH`（1） | `FAIL E_HASH`（1），manifest 封存資料不符 |
| 封存帶語法錯誤的 `skills.lua` | `FAIL E_LUA_SYNTAX`（1） | `FAIL E_LUA_SYNTAX`（1），`luac -p` 回報 `unexpected symbol near 'local'` |
| 已封存 Lua 回呼使用未知方法 `misspelledHp` | `FAIL E_API`（1） | `FAIL E_API`（1），`unknown Lua method misspelledHp` |

另驗證 API 快照逐位元組可重建，以及工作樹外的檔案存取稽核沒有開啟 repository 檔案的嘗試。證據重算有覆蓋代出、AI、逾時、隨機、強制、未知來源、證據不足、同局重複與精確因果。工作樹內的本機獨立驗證紀錄位於 `builds/authoring-kit-v1/validation.json`。

驗收涵蓋作者資料、封裝、靜態 Lua API、編譯器語法及合成證據重算。遊戲內證據擷取、跨局儲存、帳戶驗證、資料效果、技能授予及 Lua 實戰均尚待 runtime 整合或驗收。
