-- this script file defines all functions written by Lua

local function validLimitScope(scope)
	return type(scope) == "number"
		and scope >= sgs.Skill_Limit_None and scope <= sgs.Skill_Limit_Custom
end

-- spec.family = "ganglie" or {"ganglie", ...}: the skill declares which skill it is a
-- version of (Skill::addFamily); AI asks player:hasSkillFamily("ganglie").
local function configureFamily(skill, spec)
	if spec.family == nil then return end
	local families = type(spec.family) == "table" and spec.family or {spec.family}
	for _, family in ipairs(families) do
		assert(type(family) == "string" and family ~= "", "family must be a non-empty string")
		skill:addFamily(family)
	end
end

-- Declarative, viewer-only hints. No Lua callback is run while selecting targets.
local function configureTargetTip(skill, spec)
	if spec.target_tip == nil then return end
	assert(type(spec.target_tip) == "table", "target_tip must be a rule array")
	local count = #spec.target_tip
	for key in pairs(spec.target_tip) do
		assert(type(key) == "number" and key >= 1 and key <= count and key == math.floor(key),
			"target_tip must be a dense rule array")
	end
	local encoder = json or require("json")
	local encoded = count == 0 and "[]" or encoder.encode(spec.target_tip)
	assert(skill:setTargetTipRules(encoded), "invalid target_tip rules")
end

local function configureUsage(skill, spec)
	configureTargetTip(skill, spec)
	if spec.limit_scope ~= nil then
		assert(validLimitScope(spec.limit_scope), "limit_scope must be a valid sgs.Skill_Limit_* value")
		skill:setLimitScope(spec.limit_scope)
	end
	assert(spec.usage_identity == nil,
		"usage_identity was removed; use get_usage_ref(skill, context) instead")
	if spec.get_usage_ref ~= nil then
		assert(type(spec.get_usage_ref) == "function", "get_usage_ref must be a function")
		skill.get_usage_ref = spec.get_usage_ref
	end
end

-- trigger skills
function sgs.CreateTriggerSkill(spec)
	assert(type(spec.name)=="string")
	--assert(type(spec.on_trigger)=="function")
	if spec.frequency then assert(type(spec.frequency)=="number") end
	if spec.limit_mark then assert(type(spec.limit_mark)=="string") end
    if spec.change_skill then assert(type(spec.change_skill)=="boolean") end
	if spec.limited_skill then assert(type(spec.limited_skill)=="boolean") end
	if spec.hide_skill then assert(type(spec.hide_skill)=="boolean") end
	if spec.shiming_skill then assert(type(spec.shiming_skill)=="boolean") end
	if spec.waked_skills then assert(type(spec.waked_skills)=="string") end
	local frequency = spec.frequency or sgs.Skill_NotFrequent
	local limit_mark = spec.limit_mark or ""
    local change_skill = spec.change_skill or false
	local limited_skill = spec.limited_skill or false
	local hide_skill = spec.hide_skill or false
	local shiming_skill = spec.shiming_skill or false
    local skill = sgs.LuaTriggerSkill(spec.name,frequency,limit_mark,change_skill,limited_skill,hide_skill,shiming_skill,spec.waked_skills or "")
	if type(spec.guhuo_type)=="string" and spec.guhuo_type~="" then skill:setGuhuoDialog(spec.guhuo_type) end
	if type(spec.juguan_type)=="string" and spec.juguan_type~="" then skill:setJuguanDialog(spec.juguan_type) end
	if type(spec.tiansuan_type)=="string" and spec.tiansuan_type~="" then skill:setTiansuanDialog(spec.tiansuan_type) end
	if type(spec.events)=="number" then
		skill:addEvent(spec.events)
	elseif type(spec.events)=="table" then
		for _,event in ipairs(spec.events)do
			skill:addEvent(event)
		end
	end
	if type(spec.global)=="boolean" then skill:setGlobal(spec.global) end
	--if type(spec.on_trigger)=="function" then
		skill.on_trigger = spec.on_trigger
	--end
	--if type(spec.can_trigger)=="function" then
		skill.can_trigger = spec.can_trigger
	--end
	--if type(spec.can_wake)=="function" then
		skill.can_wake = spec.can_wake
	--end
	if spec.view_as_skill then
		skill:setViewAsSkill(spec.view_as_skill)
	end
	if type(spec.priority)=="number" then
		skill.priority = spec.priority
	elseif type(spec.priority)=="table" then
		if type(spec.events)=="table" then
			for i = 1,#spec.events do
				if i>#spec.priority then break end
				skill:insertPriorityTable(spec.events[i],spec.priority[i])
			end
		elseif type(spec.events)=="number" then
			skill:insertPriorityTable(spec.events,spec.priority[1])
		end
	end
	--if type(spec.dynamic_frequency)=="function" then
		skill.dynamic_frequency = spec.dynamic_frequency
	--end
	configureFamily(skill, spec)
	return skill
end

local function configureFilterEvents(skill, list, property, field)
	if list == nil then return end
	assert(type(list) == "table", field .. " must be a list")
	local events = {}
	for _, event in ipairs(list) do
		assert(type(event) == "number" and event % 1 == 0, field .. " needs event IDs")
		events[#events + 1] = string.format("%d", event)
	end
	skill:setProperty(property, sgs.QVariant(table.concat(events, ",")))
end

local function configureTriggerableFilter(skill, filter)
	if filter == nil then return end
	assert(type(filter) == "table", "triggerable_filter must be a table")
	configureFilterEvents(skill, filter.events, "V2TriggerableEvents", "triggerable_filter.events")
	for key, property in pairs({target_owned = "V2TriggerableTargetOwned", move_source = "V2TriggerableMoveSource",
		move_active_target = "V2TriggerableMoveActiveTarget",
		move_endpoint = "V2TriggerableMoveEndpoint", move_endpoint_or_discard = "V2TriggerableMoveEndpointOrDiscard"}) do
		if filter[key] ~= nil then
			assert(type(filter[key]) == "boolean", "invalid triggerable_filter." .. key)
			skill:setProperty(property, sgs.QVariant(filter[key]))
		end
	end
	for key, property in pairs({mark_names = "V2TriggerableMarkNames", move_target_marks = "V2TriggerableMoveTargetMarks"}) do
		local names = filter[key]
		if names ~= nil then
			assert(type(names) == "table" and #names > 0, "triggerable_filter." .. key .. " needs names")
			for _, name in ipairs(names) do
				assert(type(name) == "string" and name ~= "" and not name:find("\n", 1, true),
					"invalid triggerable_filter." .. key .. " entry")
			end
			skill:setProperty(property, sgs.QVariant(table.concat(names, "\n")))
		end
	end
	for key, property in pairs({package = "V2TriggerablePackage", any_owned = "V2TriggerableAnyOwned",
		room_tag = "V2TriggerableRoomTag", any_flag = "V2TriggerableAnyFlag",
		move_from_pile = "V2TriggerableMoveFromPile",
		before_except_skill = "V2TriggerableBeforeExceptSkill",
		move_card_property = "V2TriggerableMoveCardProperty"}) do
		local value = filter[key]
		if value ~= nil then
			assert(type(value) == "string" and value ~= "", "invalid triggerable_filter." .. key)
			skill:setProperty(property, sgs.QVariant(value))
		end
	end
	if filter.partial_flag_after ~= nil then
		local rule = filter.partial_flag_after
		assert(type(rule) == "table" and type(rule.flag) == "string" and rule.flag ~= ""
			and type(rule.room_tag) == "string" and rule.room_tag ~= "", "invalid triggerable_filter.partial_flag_after")
		skill:setProperty("V2TriggerablePartialFlag", sgs.QVariant(rule.flag))
		skill:setProperty("V2TriggerablePartialFlagReady", sgs.QVariant(rule.room_tag))
	end
	for key, property in pairs({move_from = "V2TriggerableMoveFrom", move_to = "V2TriggerableMoveTo",
		before_move_from = "V2TriggerableBeforeMoveFrom"}) do
		local value = filter[key]
		if value ~= nil then
			assert(type(value) == "number" and value >= 0 and value % 1 == 0, "invalid triggerable_filter." .. key)
			skill:setProperty(property, sgs.QVariant(string.format("%d", value)))
		end
	end
end

local function configureRecordFilter(skill, spec)
	if spec.record_filter then
		local filter = spec.record_filter
		assert(type(filter) == "table", "record_filter must be a table")
		assert(filter.package ~= nil or filter.events ~= nil or filter.move_endpoint ~= nil or filter.move_any_mark ~= nil
			or filter.move_from ~= nil or filter.move_to ~= nil or filter.move_source ~= nil or filter.move_room_tag ~= nil
			or filter.owner_target_after ~= nil or filter.unless_room_tag ~= nil or filter.move_skill ~= nil
			or filter.before_recipient ~= nil or filter.unless_skill_tag_prefix ~= nil,
			"record_filter requires at least one record condition")
		for key, property in pairs({move_from = "V2RecordMoveFrom", move_to = "V2RecordMoveTo"}) do
			local value = filter[key]
			if value ~= nil then
				assert(type(value) == "number" and value >= 0 and value % 1 == 0, "invalid record_filter." .. key)
				skill:setProperty(property, sgs.QVariant(string.format("%d", value)))
			end
		end
		if filter.move_source ~= nil then
			assert(type(filter.move_source) == "boolean", "invalid record_filter.move_source")
			skill:setProperty("V2RecordMoveSource", sgs.QVariant(filter.move_source))
		end
		for key, property in pairs({after_room_tag = "V2RecordAfterRoomTag", move_room_tag = "V2RecordMoveTag",
			unless_skill_tag_prefix = "V2RecordUnlessSkillTagPrefix", move_skill = "V2RecordMoveSkill"}) do
			local value = filter[key]
			if value ~= nil then
				assert(type(value) == "string" and value ~= "" and (key ~= "unless_skill_tag_prefix" or spec.record_once),
					"invalid record_filter." .. key)
				skill:setProperty(property, sgs.QVariant(value))
			end
		end
		if filter.before_recipient ~= nil then
			assert(type(filter.before_recipient) == "boolean", "invalid record_filter.before_recipient")
			skill:setProperty("V2RecordBeforeRecipient", sgs.QVariant(filter.before_recipient))
		end
		if filter.unless_room_tag ~= nil then
			assert(spec.record_once and type(filter.unless_room_tag) == "string" and filter.unless_room_tag ~= "",
				"record_filter.unless_room_tag requires record_once and a room tag")
			skill:setProperty("V2RecordUnlessRoomTag", sgs.QVariant(filter.unless_room_tag))
		end
		if filter.owner_target_after ~= nil then
			assert(type(filter.owner_target_after) == "string" and filter.owner_target_after ~= "",
				"invalid record_filter.owner_target_after")
			skill:setProperty("V2RecordOwnerTargetAfter", sgs.QVariant(filter.owner_target_after))
		end
		configureFilterEvents(skill, filter.events, "V2RecordEvents", "record_filter.events")
		if filter.package ~= nil then
			assert(type(filter.package) == "string" and filter.package ~= "", "invalid record_filter.package")
			skill:setProperty("V2RecordPackage", sgs.QVariant(filter.package))
		end
		if filter.move_endpoint ~= nil then
			assert(type(filter.move_endpoint) == "boolean", "invalid record_filter.move_endpoint")
			skill:setProperty("V2RecordMoveEndpoint", sgs.QVariant(filter.move_endpoint))
		end
	end
end

function sgs.CreateTriggerSkillV2(spec)
	assert(type(spec.name)=="string")
	if spec.frequency then assert(type(spec.frequency)=="number") end
	if spec.limit_mark then assert(type(spec.limit_mark)=="string") end
	if spec.waked_skills then assert(type(spec.waked_skills)=="string") end
	if spec.change_skill then assert(type(spec.change_skill)=="boolean") end
	if spec.hide_skill then assert(type(spec.hide_skill)=="boolean") end
	local frequency = spec.frequency or sgs.Skill_NotFrequent
	local limit_mark = spec.limit_mark or ""
	local skill = sgs.LuaTriggerSkillV2(spec.name, frequency, limit_mark)
	if type(spec.guhuo_type)=="string" and spec.guhuo_type~="" then skill:setGuhuoDialog(spec.guhuo_type) end
	if type(spec.juguan_type)=="string" and spec.juguan_type~="" then skill:setJuguanDialog(spec.juguan_type) end
	if type(spec.tiansuan_type)=="string" and spec.tiansuan_type~="" then skill:setTiansuanDialog(spec.tiansuan_type) end
	if type(spec.events)=="number" then
		skill:addEvent(spec.events)
	elseif type(spec.events)=="table" then
		for _,event in ipairs(spec.events)do
			skill:addEvent(event)
		end
	end
	if type(spec.global)=="boolean" then skill:setGlobal(spec.global) end
	if spec.record_once then skill:setRecordOnce(true) end
	if spec.on_cost then skill.on_cost = spec.on_cost end
	if spec.on_pay then skill.on_pay = spec.on_pay end
	if spec.on_effect then skill.on_effect = spec.on_effect end
	if spec.on_effect_target then skill.on_effect_target = spec.on_effect_target end
	if spec.on_record then skill.on_record = spec.on_record end
	if spec.on_turn_broken then skill.on_turn_broken = spec.on_turn_broken end
	if spec.can_trigger then skill.can_trigger = spec.can_trigger end
	configureTriggerableFilter(skill, spec.triggerable_filter)
	configureRecordFilter(skill, spec)
	if spec.check_custom_usage then skill.check_custom_usage = spec.check_custom_usage end
	if spec.on_add_usage then skill.on_add_usage = spec.on_add_usage end
	if spec.view_as_skill then skill:setViewAsSkill(spec.view_as_skill) end
	if type(spec.priority)=="number" then skill.priority = spec.priority
	elseif type(spec.priority)=="table" then
		if type(spec.events)=="table" then
			for i = 1,#spec.events do
				if i>#spec.priority then break end
				skill:insertPriorityTable(spec.events[i],spec.priority[i])
			end
		elseif type(spec.events)=="number" then
			skill:insertPriorityTable(spec.events,spec.priority[1])
		end
	end
	if type(spec.base_amount)=="number" then skill:setBaseAmount(spec.base_amount) end
	configureUsage(skill, spec)
	if type(spec.max_usage_limit)=="number" then skill:setMaxUsageLimit(spec.max_usage_limit) end
	if type(spec.phase_name)=="string" then skill:setPhaseNameStr(spec.phase_name) end
	if spec.dynamic_frequency then skill.dynamic_frequency = spec.dynamic_frequency end
	if type(spec.shiming_skill)=="boolean" then skill:setShimingSkill(spec.shiming_skill) end
	if spec.on_shiming_success then skill.on_shiming_success = spec.on_shiming_success end
	if spec.on_shiming_fail then skill.on_shiming_fail = spec.on_shiming_fail end
	if type(spec.waked_skills)=="string" then skill:setWakedSkills(spec.waked_skills) end
	if type(spec.change_skill)=="boolean" then skill:setChangeSkill(spec.change_skill) end
	if type(spec.hide_skill)=="boolean" then skill:setHideSkill(spec.hide_skill) end
	configureFamily(skill, spec)
	return skill
end

-- Rules supply a decision maker without acquiring a Player skill instance.
function sgs.CreateRuleSkillV2(spec)
    assert(spec.scenario ~= nil or spec.global ~= false, "CreateRuleSkillV2 is globally registered")
    local skill = sgs.CreateTriggerSkillV2(spec)
    skill:setRule(true)
    local mark = spec.record_filter and spec.record_filter.move_any_mark
    if mark ~= nil then
        assert(type(mark) == "string" and mark ~= "", "invalid record_filter.move_any_mark")
        skill:setProperty("V2RecordMoveAnyMark", sgs.QVariant(mark))
    end
    if spec.scenario then
        -- Scenario rules enter through the existing scenario registration point.
        skill:setGlobal(false)
        if spec.priority == nil then skill.priority = 0 end
        spec.scenario:setRule(skill)
    end
    return skill
end

-- Equipment admission remains in EquipSkillV2, including virtual equipment refs.
function sgs.CreateEquipSkillV2(spec)
    assert(type(spec.name) == "string")
    assert(type(spec.equipment) == "string" and spec.equipment ~= "")
    assert(spec.equipment_type == "weapon" or spec.equipment_type == "armor"
        or spec.equipment_type == "treasure" or spec.equipment_type == "offensive_horse"
        or spec.equipment_type == "defensive_horse", "CreateEquipSkillV2 requires equipment_type")
    assert(spec.on_trigger == nil, "CreateEquipSkillV2 requires V2 lifecycle callbacks")
    local skill = sgs.LuaEquipSkillV2(spec.name, spec.equipment, spec.equipment_type,
        spec.frequency or sgs.Skill_NotFrequent)
    configureTriggerableFilter(skill, spec.triggerable_filter)
    configureRecordFilter(skill, spec)
    configureTargetTip(skill, spec)
    skill:setGlobal(spec.global ~= false)
    local events = type(spec.events) == "table" and spec.events or { spec.events }
    for i, event in ipairs(events) do
        skill:addEvent(event)
        if type(spec.priority) == "table" and spec.priority[i] ~= nil then
            skill:insertPriorityTable(event, spec.priority[i])
        end
    end
    if type(spec.priority) == "number" then skill.priority = spec.priority end
    if spec.base_amount ~= nil then skill:setBaseAmount(spec.base_amount) end
    if spec.view_as_skill then
        assert(spec.view_as_skill:objectName() == spec.name,
            "CreateEquipSkillV2 view_as_skill must use the equipment skill name")
        skill:setViewAsSkill(spec.view_as_skill)
    end
    if spec.movement_source ~= nil then
        assert(type(spec.movement_source) == "boolean")
        skill:setMovementSource(spec.movement_source)
    end
    for _, name in ipairs({ "can_trigger", "on_record", "on_cost", "on_pay",
        "on_effect", "on_effect_target", "on_turn_broken" }) do
        if spec[name] ~= nil then
            assert(type(spec[name]) == "function", name .. " must be a function")
            skill[name] = spec[name]
        end
    end
    return skill
end

function sgs.CreateViewAsSkillV2(spec)
	assert(type(spec.name) == "string")
	assert(spec.response_pattern == nil,
		"CreateViewAsSkillV2: 'response_pattern' was removed; inspect request:getReason()/getPattern() in 'can_activate'")
	assert(spec.effect == nil,
		"CreateViewAsSkillV2: 'effect' was removed; use 'on_effect'")
	assert(spec.effect_on_target == nil,
		"CreateViewAsSkillV2: 'effect_on_target' was removed; use 'on_effect_target'")
	assert(spec.effect_on_target_group == nil,
		"CreateViewAsSkillV2: 'effect_on_target_group' was removed; use 'on_effect_target_group'")
	if spec.n ~= nil then
		assert(type(spec.n) == "number" and spec.n >= 0 and spec.n == math.floor(spec.n))
	end
	if spec.frequency then assert(type(spec.frequency) == "number") end
	if spec.limit_mark then assert(type(spec.limit_mark) == "string") end
	if spec.base_amount ~= nil then assert(type(spec.base_amount) == "number") end
	if spec.max_usage_limit then assert(type(spec.max_usage_limit) == "number") end
	if spec.phase_name then assert(type(spec.phase_name) == "string") end
	if spec.will_throw_selected_cards then assert(type(spec.will_throw_selected_cards) == "boolean") end
	if spec.response_or_use ~= nil then assert(type(spec.response_or_use) == "boolean") end
	if spec.expand_pile ~= nil then assert(type(spec.expand_pile) == "string") end

	local skill = sgs.LuaViewAsSkillV2(spec.name,
		spec.frequency or sgs.Skill_NotFrequent, spec.limit_mark or "")
	if type(spec.guhuo_type)=="string" and spec.guhuo_type~="" then skill:setGuhuoDialog(spec.guhuo_type) end
	if type(spec.juguan_type)=="string" and spec.juguan_type~="" then skill:setJuguanDialog(spec.juguan_type) end
	if type(spec.tiansuan_type)=="string" and spec.tiansuan_type~="" then skill:setTiansuanDialog(spec.tiansuan_type) end
    if spec.history_key ~= nil then
        assert(type(spec.history_key) == "string")
        skill:setHistoryKey(spec.history_key)
    end
	skill:setN(spec.n or 0)
	skill:setResponseOrUse(spec.response_or_use or false)
	skill:setExpandPile(spec.expand_pile or "")
	if type(spec.base_amount) == "number" then skill:setBaseAmount(spec.base_amount) end
	configureUsage(skill, spec)
	if spec.get_amount_ref ~= nil then
		assert(type(spec.get_amount_ref) == "function", "get_amount_ref must be a function")
		skill.get_amount_ref = spec.get_amount_ref
	end
	if type(spec.max_usage_limit) == "number" then skill:setMaxUsageLimit(spec.max_usage_limit) end
	if type(spec.phase_name) == "string" then skill:setPhaseNameStr(spec.phase_name) end
	if type(spec.target_mode) == "number" then skill:setTargetMode(spec.target_mode) end
	if type(spec.target_effect_mode) == "number" then skill:setTargetEffectMode(spec.target_effect_mode) end
	if type(spec.will_throw_selected_cards) == "boolean" then
		skill:setWillThrowSelectedCards(spec.will_throw_selected_cards)
	end

	if spec.can_activate then skill.can_activate = spec.can_activate end
	if spec.can_select_card then skill.can_select_card = spec.can_select_card end
	if spec.card_selection_feasible then skill.card_selection_feasible = spec.card_selection_feasible end
	if spec.create_card then skill.create_card = spec.create_card end
	if spec.cost then skill.on_cost = spec.cost end
	if spec.pay then skill.on_pay = spec.pay end
	if spec.can_select_target then skill.can_select_target = spec.can_select_target end
	if spec.targets_feasible then skill.targets_feasible = spec.targets_feasible end
	if spec.on_effect then skill.on_effect = spec.on_effect end
	if spec.on_effect_target then skill.on_effect_target = spec.on_effect_target end
	if spec.on_effect_target_group then skill.on_effect_target_group = spec.on_effect_target_group end
	-- guhuo_type skills: without create_card/cost the engine validates the declared
	-- name and asks ambiguous responses; these hooks add a rule or a custom card.
	if spec.allow_declaration then skill.allow_declaration = spec.allow_declaration end
	if spec.build_card then skill.build_card = spec.build_card end
	if type(spec.change_skill)=="boolean" then skill:setChangeSkill(spec.change_skill) end
	configureFamily(skill, spec)
	return skill
end

function sgs.CreateScenarioRule(spec)
	--assert(type(spec.on_trigger)=="function")
	assert(spec.scenario)
    local rule = sgs.LuaScenarioRule(spec.scenario)
	if type(spec.events)=="number" then
		rule:addEvent(spec.events)
	elseif type(spec.events)=="table" then
		for _,event in ipairs(spec.events)do
			rule:addEvent(event)
		end
	end
	--if type(spec.can_trigger)=="function" then
		rule.can_trigger = spec.can_trigger
	--end
	rule:setGlobal(spec.global~=false)
	rule.on_trigger = spec.on_trigger
	spec.priority = spec.priority or 1
	if type(spec.priority)=="number" then
		rule.priority = spec.priority
	elseif type(spec.priority)=="table" then
		if type(spec.events)=="table" then
			for i = 1,#spec.events do
				if i>#spec.priority then break end
				rule:insertPriorityTable(spec.events[i],spec.priority[i])
			end
		elseif type(spec.events)=="number" then
			rule:insertPriorityTable(spec.events,spec.priority[1])
		end
	end
	return rule
end

function sgs.CreateScenario(spec)
	assert(type(spec.name)=="string")
	assert(spec.roles)
	local scenario = sgs.LuaScenario(spec.name)
	if type(spec.expose)=="boolean"
	then scenario:setExposeRoles(spec.expose) end
	if spec.rule then
		scenario:setRule(spec.rule)
	end
	for r,g in pairs(spec.roles)do
		if type(g)~="string" then g = "sujiang" end
		if r:match("lord") then
			scenario:setScenarioLord(g)
		elseif r:match("loyalist") then
			scenario:addScenarioLoyalists(g)
		elseif r:match("rebel") then
			scenario:addScenarioRebels(g)
		elseif r:match("renegade") then
			scenario:addScenarioRenegades(g)
		end
	end
	--[[if spec.on_assign then
		function scenario:on_assign(...)
			return spec.on_assign(self,...)
		end
	end]]
	return scenario
end

function sgs.CreateProhibitSkill(spec)
	assert(type(spec.name)=="string")
  	local skill = sgs.LuaProhibitSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.is_prohibited)=="function" then
		skill.is_prohibited = spec.is_prohibited
	--end
	return skill
end

function sgs.CreateProhibitSkillV2(spec)
	assert(type(spec.name) == "string")
	assert(type(spec.is_prohibited) == "function")
	local selector = spec.holder_selector or sgs.CorrectSkill_Secondary
	assert(selector == sgs.CorrectSkill_Primary or selector == sgs.CorrectSkill_Secondary
		or selector == sgs.CorrectSkill_Participants or selector == sgs.CorrectSkill_AllHolders
		or selector == sgs.CorrectSkill_System, "invalid ProhibitSkillV2 holder_selector")
	assert(spec.supports_source_less == nil or type(spec.supports_source_less) == "boolean")
	local skill = sgs.LuaProhibitSkillV2(spec.name, spec.frequency or sgs.Skill_Compulsory)
	configureTargetTip(skill, spec)
	skill:setHolderSelector(selector)
	if spec.gate ~= nil then
		-- Same atoms as CorrectSkillV2 (CorrectSkillGate): primary = from, secondary = to.
		assert(selector == sgs.CorrectSkill_System, "gate requires holder_selector = sgs.CorrectSkill_System")
		assert(type(spec.gate) == "table" and skill:setGate(spec.gate), "invalid gate atom")
	end
	skill:setProperty("supportsSourceLessProhibition", sgs.QVariant(spec.supports_source_less == true))
	skill.is_prohibited = spec.is_prohibited
	return skill
end

function sgs.CreateProhibitPindianSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaProhibitPindianSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.is_pindianprohibited)=="function" then
		skill.is_pindianprohibited = spec.is_pindianprohibited
	--end
	return skill
end

function sgs.CreateFilterSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaFilterSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.view_filter)=="function" then
		skill.view_filter = spec.view_filter
	--end
	--if type(spec.view_as)=="function" then
		skill.view_as = spec.view_as
	--end
	return skill
end

function sgs.CreateDistanceSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaDistanceSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.correct_func)=="function" then
		skill.correct_func = spec.correct_func
	--end
	if type(spec.fixed_func)=="function" then
		function skill.fixed_func(...)
			return spec.fixed_func(...) or -1
		end
		--skill.fixed_func = spec.fixed_func
	end
	return skill
end

local function configureCorrectSkillV2(skill, spec)
	configureTargetTip(skill, spec)
	skill:setBaseAmount(spec.base_amount or 1)
	skill:setHolderSelector(spec.holder_selector or sgs.CorrectSkill_Primary)
	if spec.gate ~= nil then
		-- Optional prerequisite (CorrectSkillGate in src/core/skill.h): the callbacks run only while one atom holds.
		assert(spec.holder_selector == sgs.CorrectSkill_System, "gate requires holder_selector = sgs.CorrectSkill_System")
		assert(type(spec.gate) == "table" and skill:setGate(spec.gate), "invalid gate atom")
	end
	if type(spec.correct_func) == "function" then
		skill.correct_func = spec.correct_func
	end
	return skill
end

function sgs.CreateDistanceSkillV2(spec)
	assert(type(spec.name) == "string")
	local skill = sgs.LuaDistanceSkillV2(spec.name, spec.frequency or sgs.Skill_Compulsory)
	configureCorrectSkillV2(skill, spec)
	if type(spec.fixed_func) == "function" then
		skill.fixed_func = spec.fixed_func
	end
	return skill
end

function sgs.CreateMaxCardsSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaMaxCardsSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.extra_func)=="function" then
		skill.extra_func = spec.extra_func
	--end
	if type(spec.fixed_func)=="function" then
		function skill.fixed_func(...)
			return spec.fixed_func(...) or -1
		end
		--skill.fixed_func = spec.fixed_func
	end
	return skill
end

function sgs.CreateMaxCardsSkillV2(spec)
	assert(type(spec.name) == "string")
	local skill = sgs.LuaMaxCardsSkillV2(spec.name, spec.frequency or sgs.Skill_Compulsory)
	configureCorrectSkillV2(skill, spec)
	if type(spec.fixed_func) == "function" then
		skill.fixed_func = spec.fixed_func
	end
	return skill
end

function sgs.CreateTargetModSkill(spec)
	assert(type(spec.name)=="string")
	if spec.pattern then assert(type(spec.pattern)=="string") end
	local skill = sgs.LuaTargetModSkill(spec.name,spec.pattern or "Slash",spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.residue_func)=="function" then
		skill.residue_func = spec.residue_func
	--end
	--if type(spec.distance_limit_func)=="function" then
		skill.distance_limit_func = spec.distance_limit_func
	--end
	--if type(spec.extra_target_func)=="function" then
		skill.extra_target_func = spec.extra_target_func
	--end
	return skill
end

function sgs.CreateTargetModSkillV2(spec)
	assert(type(spec.name) == "string")
	if spec.pattern then assert(type(spec.pattern) == "string") end
	local skill = sgs.LuaTargetModSkillV2(spec.name, spec.pattern or "Slash",
		spec.frequency or sgs.Skill_Compulsory)
	return configureCorrectSkillV2(skill, spec)
end

function sgs.CreateInvaliditySkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaInvaliditySkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.skill_valid)=="function" then
		skill.skill_valid = spec.skill_valid
	--end
	-- Optional prerequisite (src/core/invalidity-gate.h): if false, C++ treats the skill as valid without calling skill_valid.
	-- validity_mark: skill_valid can invalidate a skill only when the player has this fixed mark (> 0).
	-- validity_mark_prefix: skill_valid can invalidate a skill only when the player has the prefix..skillName mark.
	-- validity_current_sibling_skill: invalidation is possible only when the first living other player with CurrentPlayer has the skill.
	if type(spec.validity_mark)=="string" then
		skill:setProperty("InvalidityMark",sgs.QVariant(spec.validity_mark))
	end
	if type(spec.validity_mark_prefix)=="string" then
		skill:setProperty("InvalidityMarkPrefix",sgs.QVariant(spec.validity_mark_prefix))
	end
	if type(spec.validity_current_sibling_skill)=="string" then
		skill:setProperty("InvalidityCurrentSiblingSkill",sgs.QVariant(spec.validity_current_sibling_skill))
	end
	return skill
end

function sgs.CreateAttackRangeSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaAttackRangeSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.extra_func)=="function" then
		skill.extra_func = spec.extra_func
	--end
	if type(spec.fixed_func)=="function" then
		function skill.fixed_func(...)
			return spec.fixed_func(...) or -1
		end
		--skill.fixed_func = spec.fixed_func
	end
	return skill
end

function sgs.CreateAttackRangeSkillV2(spec)
	assert(type(spec.name) == "string")
	local skill = sgs.LuaAttackRangeSkillV2(spec.name, spec.frequency or sgs.Skill_Compulsory)
	configureCorrectSkillV2(skill, spec)
	if type(spec.fixed_func) == "function" then
		skill.fixed_func = spec.fixed_func
	end
	return skill
end

function sgs.CreateViewAsEquipSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaViewAsEquipSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.view_as_equip)=="function" then
		skill.view_as_equip = spec.view_as_equip
	--end
	return skill
end

function sgs.CreateCardLimitSkill(spec)
	assert(type(spec.name)=="string")
	local skill = sgs.LuaCardLimitSkill(spec.name,spec.frequency or sgs.Skill_Compulsory)
	--if type(spec.limit_list)=="function" then
		skill.limit_list = spec.limit_list
	--end
	--if type(spec.limit_pattern)=="function" then
		skill.limit_pattern = spec.limit_pattern
	--end
	--if type(spec.limit_reason)=="function" then
		skill.limit_reason = spec.limit_reason
	--end
	return skill
end

function sgs.CreateDetachEffectSkill(spec)
	assert(type(spec.name) == "string")
	if spec.pilename then assert(type(spec.pilename) == "string") end
	local pilename = spec.pilename or ""
	local name = spec.name
	spec.name = "#"..spec.name.."-clear"
	spec.events = sgs.EventLoseSkill

	function spec.on_trigger(skill, event, player, data)
		if data:toString() == name then
			if string.len(pilename) > 0 then
				player:removePileByName(pilename)
			else
				if type(spec.on_skill_detached) == "function" then spec.on_skill_detached(skill, player:getRoom(), player) end
			end
		end
		return false
	end

	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreateMasochismSkill(spec)
	assert(type(spec.on_damaged)=="function")
	spec.events = sgs.Damaged
	function spec.on_trigger(skill,event,player,data,room)
		local damage = data:toDamage()
		spec.on_damaged(skill,player,damage,room)
		return false
	end
	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreatePhaseChangeSkill(spec)
	assert(type(spec.on_phasechange)=="function")
	spec.events = sgs.EventPhaseStart
	function spec.on_trigger(skill,event,player,data,room)
		return spec.on_phasechange(skill,player,room)
	end
	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreateDrawCardsSkill(spec)
	assert(type(spec.draw_num_func)=="function")
	spec.events = sgs.DrawNCards
	function spec.on_trigger(skill,event,player,data,room)
		local draw = data:toDraw()
		if spec.is_initial then
			if draw.reason~="InitialHandCards" then return false end
		elseif draw.reason~="draw_phase" then return false end
		draw.num = spec.draw_num_func(skill,player,draw.num,room)
		data:setValue(draw)
		return false
	end
	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreateGameStartSkill(spec)
	assert(type(spec.on_gamestart)=="function")
	spec.events = sgs.GameStart
	function spec.on_trigger(skill,event,player,data,room)
		spec.on_gamestart(skill,player,room)
		return false
	end
	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreateRetrialSkill(spec)
	assert(type(spec.on_retrial)=="function")
	assert(type(spec.exchange)=="boolean")
	spec.events = sgs.AskForRetrial
	function spec.on_trigger(skill,event,player,data,room)
		local judge = data:toJudge()
        local card = spec.on_retrial(skill,player,judge,room)
		if not card then return false end
		room:retrial(card,player,judge,skill:objectName(),spec.exchange)
		return false
	end
	return sgs.CreateTriggerSkill(spec)
end

function sgs.CreatePreSelectionMetaSkill(spec)
	assert(type(spec.name)=="string")
	local active_skills = spec.active_skills or ""
	local skill = sgs.LuaPreSelectionMetaSkill(spec.name, active_skills)
	if spec.on_general_choosing then
		skill.on_general_choosing = spec.on_general_choosing
	end
	if spec.on_general_not_chosen then
		skill.on_general_not_chosen = spec.on_general_not_chosen
	end
	return skill
end

function sgs.CreateAnytimeSkill(spec)
    assert(type(spec.name)=="string")
    local frequency = spec.frequency or sgs.Skill_NotFrequent
    local skill = sgs.LuaAnytimeSkill(spec.name, frequency)
    if spec.can_trigger then
        skill.can_trigger = spec.can_trigger
    end
    if spec.on_trigger then
        skill.on_trigger = spec.on_trigger
    end
    return skill
end

function sgs.CreateBattleArraySkill(spec)
    assert(type(spec.name)=="string")
    assert(type(spec.array_type)=="string")
    local frequency = spec.frequency or sgs.Skill_NotFrequent
    local skill = sgs.LuaBattleArraySkill(spec.name, spec.array_type, frequency)
    if spec.on_summon then
        skill.on_summon = spec.on_summon
    end
    return skill
end

--------------------------------------------

-- skill cards

function sgs.CreateSkillCard(spec)
	assert(spec.name)
	if spec.skill_name then assert(type(spec.skill_name)=="string") end
	local card = sgs.LuaSkillCard(spec.name,spec.skill_name)
	if type(spec.will_throw)=="boolean" then
		card:setWillThrow(spec.will_throw)
		if not spec.will_throw then
			card:setHandlingMethod(sgs.Card_MethodNone)
		end
	end
	if type(spec.can_recast)=="boolean" then
		card:setCanRecast(spec.can_recast)
	end
	if type(spec.handling_method)=="number" then
		card:setHandlingMethod(spec.handling_method)
	end
	if type(spec.mute)=="boolean" then
		card:setMute(spec.mute)
	end
	if type(spec.target_fixed)=="boolean"
	then card:setTargetFixed(spec.target_fixed)end
	if type(spec.filter)=="function" then
		function card.filter(...)
			local result,vote = spec.filter(...)
			if type(result)=="number" then
				vote = result
				result = result>0
			elseif type(vote)~="number" then
				vote = result and 1 or 0
			end
			return (result~=false and result~=nil),vote
		end
	end
	card.feasible = spec.feasible
	card.about_to_use = spec.about_to_use
	card.on_use = spec.on_use
	card.on_effect = spec.on_effect
	card.on_validate = spec.on_validate
	card.on_validate_in_response = spec.on_validate_in_response
	if type(spec.skill_instance_id) == "number" then
		card:setSkillInstanceId(spec.skill_instance_id)
	end
	return card
end

function sgs.CreateBasicCard(spec)
	assert(type(spec.name)=="string" or type(spec.class_name)=="string")
	spec.name = spec.name or spec.class_name
	spec.class_name = spec.class_name or spec.name
	if spec.suit then assert(type(spec.suit)=="number") end
	if spec.number then assert(type(spec.number)=="number") end
	if spec.subtype then assert(type(spec.subtype)=="string") end
	local card = sgs.LuaBasicCard(spec.suit or sgs.Card_SuitToBeDecided,spec.number or 0,spec.name,spec.class_name,spec.subtype or "BasicCard")
	if type(spec.target_fixed)=="boolean"
	then card:setTargetFixed(spec.target_fixed)end
	if type(spec.can_recast)=="boolean" then
		card:setCanRecast(spec.can_recast)
	end
	if type(spec.damage_card)=="boolean" then
		card:setDamageCard(spec.damage_card)
	end
	if type(spec.is_gift)=="boolean" then
		card:setGift(spec.is_gift)
	end
	if type(spec.is_transferable)=="boolean" then
		card:setTransferable(spec.is_transferable)
	end
	if type(spec.single_target)=="boolean" then
		card:setSingleTargetCard(spec.single_target)
	end
	if type(spec.filter)=="function" then
		function card.filter(...)
			local result,vote = spec.filter(...)
			if type(result)=="number" then
				vote = result
				result = result>0
			elseif type(vote)~="number" then
				vote = result and 1 or 0
			end
			return (result~=false and result~=nil),vote
		end
	end
	card.feasible = spec.feasible
	card.available = spec.available
	card.about_to_use = spec.about_to_use
	card.on_use = spec.on_use
	card.on_effect = spec.on_effect
	card.on_validate = spec.on_validate
	card.on_validate_in_response = spec.on_validate_in_response
	return card
end

--============================================
-- default functions for Trick cards

function isAvailable_AOE(self,player)
	for _,p in sgs.qlist(player:getAliveSiblings())do
		if player:isProhibited(p,self) then continue end
		return self:cardIsAvailable(player)
	end
end

function onUse_AOE(self,room,card_use)
	if card_use.to:isEmpty() then
		card_use.to = room:getOtherPlayers(card_use.from)
	end
	local tos = sgs.SPlayerList()
	for _,to in sgs.qlist(card_use.to)do
		tos:append(to)
	end
	local skillBans = {}
	for _,to in sgs.qlist(tos)do
		local skill = room:isProhibited(card_use.from,to,self)
		if skill then
			if skill:isVisible() then
				skillBans[skill:objectName()] = skillBans[skill:objectName()] or sgs.SPlayerList()
				skillBans[skill:objectName()]:append(to)
			else
				skill = sgs.Sanguosha:getMainSkill(skill:objectName())
				skillBans[skill:objectName()] = skillBans[skill:objectName()] or sgs.SPlayerList()
				skillBans[skill:objectName()]:append(to)
			end
			card_use.to:removeOne(to)
		end
	end
	for skill,tos in pairs(skillBans)do
		local log = sgs.LogMessage()
		log.type = "#SkillAvoidFrom"
		log.from = room:findPlayerBySkillName(skill)
		log.to = tos
		log.arg = skill
		log.arg2 = self:objectName()
		room:broadcastSkillInvoke(skill)
		if log.from then
			if tos:contains(log.from) and tos:length()<2
			then log.type = "#SkillAvoid" end
			room:notifySkillInvoked(log.from,skill)
			room:sendLog(log)
		else
			log.type = "#SkillAvoid"
			for _,to in sgs.qlist(tos)do
				log.from = to
				room:sendLog(log)
			end
		end
	end
	self:cardOnUse(room,card_use)
end

function isAvailable_GlobalEffect(self,player)
	local players = player:getAliveSiblings()
	players:append(player)
	for _,p in sgs.qlist(players)do
		if player:isProhibited(p,self) then continue end
		return self:cardIsAvailable(player)
	end
end

function onUse_GlobalEffect(self,room,card_use)
	if card_use.to:isEmpty() then
		card_use.to = room:getAllPlayers()
	end
	local tos = sgs.SPlayerList()
	for _,to in sgs.qlist(card_use.to)do
		tos:append(to)
	end
	local skillBans = {}
	for _,to in sgs.qlist(tos)do
		local skill = room:isProhibited(card_use.from,to,self)
		if skill then
			if skill:isVisible() then
				skillBans[skill:objectName()] = skillBans[skill:objectName()] or sgs.SPlayerList()
				skillBans[skill:objectName()]:append(to)
			else
				skill = sgs.Sanguosha:getMainSkill(skill:objectName())
				skillBans[skill:objectName()] = skillBans[skill:objectName()] or sgs.SPlayerList()
				skillBans[skill:objectName()]:append(to)
			end
			card_use.to:removeOne(to)
		end
	end
	for skill,tos in pairs(skillBans)do
		local log = sgs.LogMessage()
		log.type = "#SkillAvoidFrom"
		log.from = room:findPlayerBySkillName(skill)
		log.to = tos
		log.arg = skill
		log.arg2 = self:objectName()
		room:broadcastSkillInvoke(skill)
		if log.from then
			if tos:contains(log.from) and tos:length()<2
			then log.type = "#SkillAvoid" end
			room:notifySkillInvoked(log.from,skill)
			room:sendLog(log)
		else
			log.type = "#SkillAvoid"
			for _,to in sgs.qlist(tos)do
				log.from = to
				room:sendLog(log)
			end
		end
	end
	self:cardOnUse(room,card_use)
end

function onUse_DelayedTrick(self,room,card_use)--Disabled
	local data = sgs.QVariant()
	data:setValue(card_use)
	local thread = room:getThread()
	thread:trigger(sgs.PreCardUsed,room,card_use.from,data)
	card_use = data:toCardUse()
	local log = sgs.LogMessage()
	log.from = card_use.from
	log.to = card_use.to
	log.type = "#UseCard"
	log.card_str = self:toString()
	room:sendLog(log)
	local reason = sgs.CardMoveReason(sgs.CardMoveReason_S_REASON_USE,card_use.from:objectName(),self:getSkillName(),"")
	if card_use.to:size()==1 then reason.m_targetId = card_use.to:first():objectName() end
	reason.m_extraData:setValue(card_use.card)
	reason.m_useStruct = card_use
	room:moveCardTo(self,nil,sgs.Player_PlaceTable,reason,true)
	thread:trigger(sgs.CardUsed,room,card_use.from,data)
	if room:CardInTable(self) then
		room:moveCardTo(self,nil,sgs.Player_DiscardPile,reason,true)
	end
	card_use = data:toCardUse()
	thread:trigger(sgs.CardFinished,room,card_use.from,data)
end

function use_DelayedTrick(self,room,source,targets)
	if not room:CardInTable(self) then return end
	local use = room:getTag("UseHistory"..self:toString()):toCardUse()
	local reason = sgs.CardMoveReason(sgs.CardMoveReason_S_REASON_USE,source:objectName(),self:getSkillName(),"")
	reason.m_extraData:setValue(self:getRealCard())
	for _,p in ipairs(targets)do
		if p:isDead() or p:containsTrick(self:objectName()) then continue end
		if table.contains(use.nullified_list,"_ALL_TARGETS") or table.contains(use.nullified_list,p:objectName()) then
			local log = sgs.LogMessage()
			log.type = "#CardNullified"
			log.card_str = self:toString()
			log.from = p
			room:sendLog(log)
			room:setEmotion(p, "skill_nullify");
			continue
		end
		if p:hasJudgeArea() then
			local wrapped = sgs.Sanguosha:getWrappedCard(self:getEffectiveId())
			if self:isVirtualCard(true) then
				wrapped:takeOver(sgs.Sanguosha:cloneCard(self))
				room:broadcastUpdateCard(room:getPlayers(), wrapped:getId(), wrapped)
			end
			reason.m_targetId = p:objectName()
			reason.m_useStruct = sgs.CardUseStruct(wrapped,source,use.to)
			room:moveCardTo(wrapped,p,sgs.Player_PlaceDelayedTrick,reason,true)
			return
		end
	end
	reason.m_useStruct = sgs.CardUseStruct(self,source,use.to)
	room:moveCardTo(self,nil,sgs.Player_DiscardPile,reason,true)
end

function onNullified_DelayedTrick_movable(self,source,targets)
	if self:getEffectiveId()<0 then return end
	local room = source:getRoom()
	targets = targets or room:getOtherPlayers(source)
	if not targets:contains(source) then targets:append(source) end
	for _,target in sgs.qlist(targets)do
		if target:containsTrick(self:objectName()) then continue end
		local log = sgs.LogMessage()
		if not target:hasJudgeArea() then
			log.type = "#NoJudgeAreaAvoid"
			log.from = target
			log.arg = self:objectName()
			room:sendLog(log)
			continue
		end
		local skill = room:isProhibited(source,target,self)
		if skill then
			if not skill:isVisible() then
				skill = sgs.Sanguosha:getMainSkill(skill:objectName())
			end
			log.arg = skill:objectName()
			log.arg2 = self:objectName()
			log.type = "#SkillAvoidFrom"
			if target:hasSkill(skill) then
				log.type = "#SkillAvoid"
				log.from = target
				room:sendLog(log)
				room:broadcastSkillInvoke(log.arg)
				room:notifySkillInvoked(target,log.arg)
			else
				for _,owner in sgs.list(room:getAllPlayers())do
					if owner:hasSkill(skill) then
						log.from = owner
						log.to:append(target)
						room:sendLog(log)
						room:broadcastSkillInvoke(log.arg)
						room:notifySkillInvoked(owner,log.arg)
						break
					end
				end
			end
			continue
		end--[[
		local wrapped = sgs.Sanguosha:getWrappedCard(self:getEffectiveId())
		if self:isVirtualCard(true) then
			wrapped:takeOver(sgs.Sanguosha:cloneCard(self))
			room:broadcastUpdateCard(room:getPlayers(), wrapped:getId(), wrapped)
		end--]]
		local reason = sgs.CardMoveReason(sgs.CardMoveReason_S_REASON_TRANSFER,source:objectName(),self:getSkillName(),"")
		reason.m_extraData:setValue(self:getRealCard())
		local tos = sgs.SPlayerList()
		tos:append(target)
		reason.m_useStruct = sgs.CardUseStruct(self,nil,tos)
		if target ~= source then
			local data = sgs.QVariant()
			data:setValue(reason.m_useStruct)
			local thread = room:getThread()
			thread:trigger(sgs.TargetConfirming,room,target,data)
			reason.m_useStruct = data:toCardUse()
			if reason.m_useStruct.to:isEmpty() then continue end--self:on_nullified(target)
			for _,p in sgs.qlist(room:getAllPlayers())do
				thread:trigger(sgs.TargetConfirmed,room,p,data)
			end
		end
		for _,p in sgs.qlist(reason.m_useStruct.to)do
			reason.m_targetId = p:objectName()
			room:moveCardTo(self,source,p,sgs.Player_PlaceDelayedTrick,reason,true)
			return
		end
	end
	onNullified_DelayedTrick_unmovable(self,source)
end

function onNullified_DelayedTrick_unmovable(self,source)
	local reason = sgs.CardMoveReason(sgs.CardMoveReason_S_REASON_NATURAL_ENTER,source:objectName())
	reason.m_extraData:setValue(self:getRealCard())
	source:getRoom():throwCard(self,reason,nil)
end

--============================================

function sgs.CreateTrickCard(spec)
	assert(type(spec.name)=="string" or type(spec.class_name)=="string")
	spec.name = spec.name or spec.class_name
	spec.class_name = spec.class_name or spec.name
	spec.suit = spec.suit or sgs.Card_SuitToBeDecided
	spec.number = spec.number or 0
	assert(type(spec.suit)=="number")
	assert(type(spec.number)=="number")
	if type(spec.subtype)~="string" then
		local subtype_table = {"TrickCard","single_target_trick","delayed_trick","aoe","global_effect"}
		spec.subtype = subtype_table[(spec.subclass or 0)+1]
	end
	local card = sgs.LuaTrickCard(spec.suit,spec.number,spec.name,spec.class_name,spec.subtype)
	if type(spec.target_fixed)=="boolean" then card:setTargetFixed(spec.target_fixed)end
	if type(spec.can_recast)=="boolean" then card:setCanRecast(spec.can_recast) end
	if type(spec.damage_card)=="boolean" then card:setDamageCard(spec.damage_card) end
	if type(spec.is_gift)=="boolean" then card:setGift(spec.is_gift) end
	if type(spec.is_transferable)=="boolean" then card:setTransferable(spec.is_transferable) end
	if type(spec.single_target)=="boolean" then card:setSingleTargetCard(spec.single_target) end
	if type(spec.subclass)=="number" then card:setSubClass(spec.subclass)
	else card:setSubClass(sgs.LuaTrickCard_TypeNormal) end
	if spec.subclass==sgs.LuaTrickCard_TypeDelayedTrick then
--		if not spec.about_to_use then spec.about_to_use = onUse_DelayedTrick end
		if not spec.on_use then spec.on_use = use_DelayedTrick end
		if not spec.on_nullified then
			if spec.movable then spec.on_nullified = onNullified_DelayedTrick_movable
			else spec.on_nullified = onNullified_DelayedTrick_unmovable end
		end
	elseif spec.subclass==sgs.LuaTrickCard_TypeAOE then
		if not spec.available then spec.available = isAvailable_AOE end
		if not spec.about_to_use then spec.about_to_use = onUse_AOE end
		if not spec.target_fixed then card:setTargetFixed(true) end
	elseif spec.subclass==sgs.LuaTrickCard_TypeGlobalEffect then
		if not spec.available then spec.available = isAvailable_GlobalEffect end
		if not spec.about_to_use then spec.about_to_use = onUse_GlobalEffect end
		if not spec.target_fixed then card:setTargetFixed(true) end
	end
	if type(spec.filter)=="function" then
		function card.filter(...)
			local result,vote = spec.filter(...)
			if type(result)=="number" then
				vote = result
				result = result>0
			elseif type(vote)~="number" then
				vote = result and 1 or 0
			end
			return (result~=false and result~=nil),vote
		end
	end
	card.feasible = spec.feasible
	card.available = spec.available
	card.is_cancelable = spec.is_cancelable
	card.on_nullified = spec.on_nullified
	card.about_to_use = spec.about_to_use
	card.on_use = spec.on_use
	card.on_effect = spec.on_effect
	card.on_validate = spec.on_validate
	card.on_validate_in_response = spec.on_validate_in_response
	return card
end

function sgs.CreateViewAsSkill(spec)
	assert(type(spec.name)=="string")
	if spec.response_pattern then assert(type(spec.response_pattern)=="string") end
	if spec.frequency then assert(type(spec.frequency)=="number") end
	if spec.limit_mark then assert(type(spec.limit_mark)=="string") end
	--spec.response_pattern = spec.response_pattern or "@@"..spec.name
	local response_or_use = spec.response_or_use or false
	local frequency = spec.frequency or sgs.Skill_NotFrequent
	if spec.expand_pile then assert(type(spec.expand_pile)=="string") end
	local skill = sgs.LuaViewAsSkill(spec.name,spec.response_pattern,response_or_use,spec.expand_pile or "",frequency,spec.limit_mark or "")
	function skill:view_as(cards)
		return spec.view_as(self,cards)
	end
	spec.n = spec.n or 0
	function skill:view_filter(selected,to_select)
		if #selected>=spec.n then return false end
		return spec.view_filter(self,selected,to_select)
	end
	if type(spec.guhuo_type)=="string" and spec.guhuo_type~="" then skill:setGuhuoDialog(spec.guhuo_type) end
	if type(spec.juguan_type)=="string" and spec.juguan_type~="" then skill:setJuguanDialog(spec.juguan_type) end
	if type(spec.tiansuan_type)=="string" and spec.tiansuan_type~="" then skill:setTiansuanDialog(spec.tiansuan_type) end
	skill.should_be_visible = spec.should_be_visible
	skill.enabled_at_play = spec.enabled_at_play
	skill.enabled_at_response = spec.enabled_at_response
	skill.enabled_at_nullification = spec.enabled_at_nullification
	return skill
end

function sgs.CreateOneCardViewAsSkill(spec)
	local skill = sgs.CreateViewAsSkill(spec)
	function skill:view_as(cards)
		if #cards~=1 then return nil end
		return spec.view_as(self,cards[1])
	end
	function skill:view_filter(selected,to_select)
		if #selected>=1 or to_select:hasFlag("using") then return false end
		if spec.view_filter then return spec.view_filter(self,to_select) end
		if spec.filter_pattern then
			local pat = spec.filter_pattern
			if string.endsWith(pat,"!") then
				if sgs.Self:isJilei(to_select) then return false end
				pat = string.sub(pat,1,-2)
			end
			return sgs.Sanguosha:matchExpPattern(pat,sgs.Self,to_select)
		end
	end
	return skill
end

function sgs.CreateZeroCardViewAsSkill(spec)
	local skill = sgs.CreateViewAsSkill(spec)
	function skill:view_as(cards)
		if #cards>0 then return nil end
		return spec.view_as(self)
	end
	function skill:view_filter(selected,to_select)
		return false
	end
	return skill
end

function sgs.CreateEquipCard(spec)
	assert(type(spec.location)=="number")
	assert(type(spec.name)=="string" or type(spec.class_name)=="string")
	spec.name = spec.name or spec.class_name
	spec.class_name = spec.class_name or spec.name
	spec.suit = spec.suit or sgs.Card_SuitToBeDecided
	spec.number = spec.number or 0
	local card
	if spec.location==sgs.EquipCard_WeaponLocation
	then card = sgs.LuaWeapon(spec.suit,spec.number,spec.range or 1,spec.name,spec.class_name)
	elseif spec.location==sgs.EquipCard_ArmorLocation
	then card = sgs.LuaArmor(spec.suit,spec.number,spec.name,spec.class_name)
	elseif spec.location==sgs.EquipCard_OffensiveHorseLocation
	then card = sgs.LuaOffensiveHorse(spec.suit,spec.number,spec.correct or -1,spec.name,spec.class_name)
	elseif spec.location==sgs.EquipCard_DefensiveHorseLocation
	then card = sgs.LuaDefensiveHorse(spec.suit,spec.number,spec.correct or 1,spec.name,spec.class_name)
	elseif spec.location==sgs.EquipCard_TreasureLocation
	then card = sgs.LuaTreasure(spec.suit,spec.number,spec.name,spec.class_name) end
	assert(card)
	if spec.equip_skill then addToSkills(spec.equip_skill) end
	if type(spec.is_gift)=="boolean" then card:setGift(spec.is_gift) end
	if type(spec.is_transferable)=="boolean" then card:setTransferable(spec.is_transferable) end
	if type(spec.target_fixed)=="boolean" then card:setTargetFixed(spec.target_fixed)end
	--if type(spec.feasible)=="function" then
		card.feasible = spec.feasible
	--end
	if type(spec.filter)=="function" then
		function card.filter(...)
			local result,vote = spec.filter(...)
			if type(result)=="number" then
				vote = result
				result = result>0
			elseif type(vote)~="number" then
				vote = result and 1 or 0
			end
			return (result~=false and result~=nil),vote
		end
	end
	card.available = spec.available
	card.on_install = spec.on_install
	card.on_uninstall = spec.on_uninstall
	return card
end

function sgs.CreateWeapon(spec)
	spec.location = sgs.EquipCard_WeaponLocation
	return sgs.CreateEquipCard(spec)
end

function sgs.CreateArmor(spec)
	spec.location = sgs.EquipCard_ArmorLocation	
	return sgs.CreateEquipCard(spec)
end

function sgs.CreateOffensiveHorse(spec)
	spec.location = sgs.EquipCard_OffensiveHorseLocation
	return sgs.CreateEquipCard(spec)
end

function sgs.CreateDefensiveHorse(spec)
	spec.location = sgs.EquipCard_DefensiveHorseLocation
	return sgs.CreateEquipCard(spec)
end

function sgs.CreateTreasure(spec)
	spec.location = sgs.EquipCard_TreasureLocation
	return sgs.CreateEquipCard(spec)
end

local addTranslationTable = sgs.AddTranslationTable

function sgs.LoadTranslationTable(t)
	if addTranslationTable and addTranslationTable(t, pairs, sgs.AddTranslationEntry) then
		return
	end
	for key,value in pairs(t)do
		sgs.AddTranslationEntry(key,value)
	end
end

function sgs.LoadSkinTransltionTable(t)
	local generalName = sgs.Sanguosha:property("CurrentSkinGeneral"):toString()
	local skinId = sgs.Sanguosha:property("CurrentSkinId"):toInt()
	local prefix = "-" .. tostring(generalName) .. "_" .. tostring(skinId)
	for k, v in pairs(t) do
		local new_key = k .. prefix
		sgs.AddTranslationEntry(new_key, v)
	end
end

function sgs.CreateCardActionButton(spec)
	assert(type(spec.name) == "string", "CardActionButton name must be a string")
	local button = sgs.LuaCardActionButton(spec.name)
	
	if spec.icon then
		assert(type(spec.icon) == "string", "CardActionButton icon must be a string")
		button:setIcon(spec.icon)
	end
	
	if spec.tooltip then
		button:setTooltip(spec.tooltip)
	end
	
	if spec.action_mode then
		button:setActionMode(spec.action_mode)
	end
	
	if spec.filter then
		assert(type(spec.filter) == "function", "CardActionButton filter must be a function")
		button.filter = spec.filter
	end
	
	if spec.on_click then
		assert(type(spec.on_click) == "function", "CardActionButton on_click must be a function")
		button.on_click = spec.on_click
	end
	
	return button
end

sgs._card_action_callbacks = {}

function sgs.SetCardActionButtons(card, buttons)
	if not card or type(buttons) ~= "table" then return end
	
	local cardName = card:objectName()
	local buttonDefs = {}
	
	for _, btn in ipairs(buttons) do
		local name = btn.name or "button"
		local icon = btn.icon or ""
		local tooltip = btn.tooltip or ""
		local actionMode = btn.action_mode or 0
		local callbackKey = ""
		
		if btn.on_click and type(btn.on_click) == "function" then
			callbackKey = cardName .. "_" .. name
			sgs._card_action_callbacks[callbackKey] = btn.on_click
		end
		
		local def = string.format("%s|%s|%s|%d|%s", name, icon, tooltip, actionMode, callbackKey)
		table.insert(buttonDefs, def)
	end
	
	card:setTag("action_buttons", sgs.QVariant(buttonDefs))
end

function sgs.GetCardActionButtonCallback(key)
	return sgs._card_action_callbacks[key]
end

-- Safe append function to prevent nil skill errors
local originalSkillListAppend = sgs.SkillList.append
sgs.SkillList.append = function(self, skill)
	if skill then
		originalSkillListAppend(self, skill)
	else
		print("Warning: Attempted to append nil skill to SkillList")
		print(debug.traceback())
	end
end
