-- Candidate for isolated/standard-ai.lua. Tuxi is an optional players_chosen request.
sgs.registerSkillCardType("tuxi", "debuff")
sgs.registerSkillCardType("tuxi", "decrease")

do
    local function enemy_score(self, target, count)
        -- This is extraction, not discard. Never sample another seat's hidden hand.
        if count == 1 and self:needKongcheng(target) then return end
        if self:hasTuntianEffect(target, true) or not self:doDisCard(target, "h", true) then return end

        local value = 2
        if target:isLord() and turncount(self) <= 1 then value = value + 2 end
        for _, card in ipairs(disclosed_hand(self, target)) do
            if card:isKindOf("Peach") or card:isKindOf("Nullification") or card:isKindOf("Analeptic") then
                value = value + 3 / count
            end
        end
        return value
    end

    local function friend_score(self, target, count)
        -- Only help a friend when the card loss has a specific payoff.
        if target:hasSkill("tuntian") and target:hasSkill("zaoxian")
            and target:getStrategyMark("zaoxian") == 0 and target:getPile("field"):length() == 2
            and (not self:isWeak(target) or self:getEnemyNumBySeat(self.player, target) == 0) then
            return 1
        end
        if count ~= 1 then return end
        local danger = self:getEnemyNumBySeat(self.player, target)
        if target:hasSkill("zhiji") and target:getStrategyMark("zhiji") == 0
            and danger <= (target:getHp() >= 3 and 1 or 0) then
            return 3
        end
        if danger == 0 then return end
        local kongcheng = target:hasSkill("kongcheng")
        if kongcheng and target:getHp() <= 2 then return 3 end
        if kongcheng or target:hasSkills("lianying|noslianying") then
            local card = disclosed_hand(self, target)[1]
            if card and (card:isKindOf("TrickCard") or card:isKindOf("Slash") or card:isKindOf("EquipCard")) then
                return 1
            end
        end
    end

    ai_skill_playerschosen.tuxi = function(self, options)
        if type(options) ~= "table" or not AIValue.isList(options.players)
            or options.min_count ~= 0 or type(options.max_count) ~= "number"
            or options.max_count < 0 or options.max_count % 1 ~= 0 then
            return ai_unsupported("invalid optional selection bounds or candidates", "tuxi")
        end
        if options.max_count == 0 then return {kind="pass"} end
        local pool, seen = AIList.new({}), {}
        for _, name in ipairs(options.players) do
            if type(name) ~= "string" then return ai_unsupported("invalid player name", "tuxi") end
            if not seen[name] and name ~= self.player:objectName() then
                seen[name] = true
                local p = known(self.room:findPlayerByObjectName(name, true), "tuxi candidate")
                if p:isAlive() and not p:isKongcheng() and p:getHandcardNum() >= self.player:getHandcardNum() then
                    pool[#pool + 1] = p
                end
            end
        end

        local adjust = self:targetRecommendScorer("tuxi", self.player, "h")
        local ranked = self:orderTargetsByRecommend(pool, function(p)
            local value
            if self:isEnemy(p) then
                value = enemy_score(self, p, p:getHandcardNum())
            elseif self:isFriend(p) then
                value = friend_score(self, p, p:getHandcardNum())
            end
            if not value then return end
            local score = adjust(p, value)
            if score and score > 0 then return score end
        end)

        local names = {}
        for i = 1, math.min(#ranked, options.max_count) do
            local p = ranked[i]
            names[i] = p:objectName()
            self:setStrategyPlayerFlag(self.player, "tuxi_isfriend_" .. names[i], self:isFriend(p))
        end
        return #names > 0 and names or {kind="pass"}
    end
end

-- ChoiceMade splits single and multiple selections. Qiaobian shares the existing intention.
sgs.ai_playerchosen_intention.tuxi = function(self, from, to)
    if to then sgs.ai_card_intention.TuxiCard(self, nil, from, {to}) end
end

sgs.ai_playerschosen_intention.tuxi = function(self, from, prompt)
    local tos = {}
    for name in prompt:gmatch("[^+]+") do
        local to = self.room:findPlayerByObjectName(name, true)
        if to then tos[#tos + 1] = to end
    end
    if #tos > 0 then sgs.ai_card_intention.TuxiCard(self, nil, from, tos) end
end
