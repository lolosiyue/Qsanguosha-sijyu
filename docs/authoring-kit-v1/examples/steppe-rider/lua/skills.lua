local Assembly = require("lua.skill_assembly")

return {
    Assembly.create {
        name = "steppe_rider_hero_pursuit",
        effects = {
            {
                id = "main",
                kind = "trigger",
                frequency = sgs.Skill_Compulsory,
                events = {sgs.Damage},
                base_amount = 2,
                can_trigger = function(self, event, room, player, data)
                    if player and player:isAlive() and player:hasSkill(self:objectName()) then
                        return self:objectName(), player
                    end
                    return ""
                end,
                on_effect = function(self, event, room, player, ctx)
                    local original = ctx.original_data
                    if not original then
                        return false
                    end
                    local damage = original:toDamage()
                    if not damage then
                        return false
                    end
                    local target = damage.to
                    if target and player:getHp() < target:getHp() then
                        local amount = self:getEffectiveAmount(ctx)
                        if amount > 0 then
                            player:drawCards(amount, "steppe_rider_hero_pursuit")
                        end
                    end
                    return false
                end,
            },
        },
    },
    Assembly.create {
        name = "steppe_rider_hero_stride",
        effects = {
            {
                id = "main",
                kind = "trigger",
                frequency = sgs.Skill_Compulsory,
                events = {sgs.PostCardResponded},
                base_amount = 1,
                can_trigger = function(self, event, room, player, data)
                    if player and player:isAlive() and player:hasSkill(self:objectName()) then
                        return self:objectName(), player
                    end
                    return ""
                end,
                on_effect = function(self, event, room, player, ctx)
                    if player:isWounded() then
                        local amount = self:getEffectiveAmount(ctx)
                        if amount > 0 then
                            player:drawCards(amount, "steppe_rider_hero_stride")
                        end
                    end
                    return false
                end,
            },
            {
                id = "stores",
                kind = "maxcards",
                base_amount = 1,
                correct_func = function(self, ctx)
                    return true
                end,
            },
        },
    },
    Assembly.create {
        name = "steppe_rider_hero_fall",
        effects = {
            {
                id = "main",
                kind = "trigger",
                frequency = sgs.Skill_Compulsory,
                events = {sgs.Damaged},
                base_amount = 2,
                can_trigger = function(self, event, room, player, data)
                    if player and player:isAlive() and player:hasSkill(self:objectName()) then
                        return self:objectName(), player
                    end
                    return ""
                end,
                on_effect = function(self, event, room, player, ctx)
                    if player:getHp() <= 1 then
                        local amount = self:getEffectiveAmount(ctx)
                        if amount > 0 then
                            player:drawCards(amount, "steppe_rider_hero_fall")
                        end
                    end
                    return false
                end,
            },
        },
    },
    Assembly.create {
        name = "steppe_rider_hero_wheel",
        effects = {
            {
                id = "main",
                kind = "trigger",
                frequency = sgs.Skill_Compulsory,
                events = {sgs.Damage},
                base_amount = 2,
                can_trigger = function(self, event, room, player, data)
                    if player and player:isAlive() and player:hasSkill(self:objectName()) then
                        return self:objectName(), player
                    end
                    return ""
                end,
                on_effect = function(self, event, room, player, ctx)
                    if not player:isWounded() then
                        local amount = self:getEffectiveAmount(ctx)
                        if amount > 0 then
                            player:drawCards(amount, "steppe_rider_hero_wheel")
                        end
                    end
                    return false
                end,
            },
        },
    },
}
