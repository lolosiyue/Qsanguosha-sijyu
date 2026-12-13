local extension = sgs.Package("steppe_rider")
local skills = sgs.RequirePackage("steppe_rider", "skills")
local general = sgs.General(extension, "steppe_rider_hero", "qun",
    4, true, false, false, 4, 0)
skills[1]:register(extension)
skills[2]:register(extension)
skills[3]:register(extension)
skills[4]:register(extension)

sgs.LoadTranslationTable {
    ["steppe_rider"] = "閻飛",
    ["steppe_rider_hero"] = "閻飛",
    ["steppe_rider_hero_pursuit"] = "追燼",
    [":steppe_rider_hero_pursuit"] = "鎖定技，當你造成傷害後，若你的體力比受傷角色少，你摸兩張牌。",
    ["steppe_rider_hero_stride"] = "踏風",
    [":steppe_rider_hero_stride"] = "鎖定技，完成打出牌的響應後，若你已受傷，你摸一張牌。手牌上限＋1。",
    ["steppe_rider_hero_fall"] = "斜身",
    [":steppe_rider_hero_fall"] = "鎖定技，當你受到傷害後，若你的體力值不高於一，你摸兩張牌。",
    ["steppe_rider_hero_wheel"] = "旋擊",
    [":steppe_rider_hero_wheel"] = "鎖定技，當你造成傷害後，若你未受傷，你摸兩張牌。",
}

return extension
