local Hint_bar
local Input_tracker
local Fail_started = false
local Spectate_started = false
local Anim_in
local Anim_out
local Update_lines
local Spectating_group
local Gamertag_text
local Gamertag_text_shadow
local Countdown
local Magoo
local Fail_group
local Hud_group
local Pc_chat

local Num_players_alive = 0

-- RFA-Mod: Anarchy's respawn wait (the loader's rfa_anarchy_respawn: seconds left, who killed you), shown on the death
-- screen and its hint bar while you wait
local Rfa_respawn_thread = INVALID_THREAD_HANDLE
local Rfa_killed_message = ""

local function ui_mp_death_spectate_rfa_anarchy()
	return rfa_anarchy ~= nil and rfa_anarchy() == 1 and rfa_anarchy_respawn ~= nil
end

-- The wait's screen, in the HUD's own look (the death screen's heading and text, and copies of its text under it):
--   YOU DIED
--   KILLED BY <killer>			(the killer in his team's colour: the other team's in the team modes)
--   <the match: RED FACTION 3   CULTISTS 1, or your kills of the limit; the flags' or points' state>
--   <a tip for the mode, one a death>
--   RESPAWN IN... 5			(the wave countdown, each second)
RFA_TEAM_COLOURS = {[0] = "[color:#FF5040]", [1] = "[color:#4090FF]"}
RFA_DEATH_LINE_GAP = 30	-- (between the lines under the killer's)
local Rfa_status_text = false
local Rfa_tip_text = false
local Rfa_tip = ""

local function ui_mp_death_spectate_rfa_lines()
	if Rfa_status_text ~= false then
		return
	end
	local text = Vdo_base_object:new("fail_text")
	if text.handle == 0 then
		return
	end
	local x, y = text:get_anchor()
	local w, h = text:get_screen_size()
	h = h or 20
	Rfa_status_text = Vdo_base_object:clone(text.handle)
	Rfa_status_text:set_anchor(x, y + RFA_DEATH_LINE_GAP)
	Rfa_tip_text = Vdo_base_object:clone(text.handle)
	Rfa_tip_text:set_anchor(x, y + RFA_DEATH_LINE_GAP * 2)
	Rfa_tip_text:set_scale(0.8, 0.8)
	Rfa_tip_text:set_alpha(0.75)
end

-- The match line: the teams' scores (and Capture the Flag's flags, Damage Control's points); in Anarchy your kills.
local function ui_mp_death_spectate_rfa_match()
	local team_fn = _GetAnyGlobalSilent("rfa_anarchy_team")
	local hud_fn = _GetAnyGlobalSilent("rfa_anarchy_hud")
	if team_fn == nil then
		return "", 0, -1
	end
	local mode, team, red, blue = team_fn()
	if mode == nil or mode < 1 or mode > 3 then
		if hud_fn ~= nil then
			local playing, kills, limit = hud_fn()
			if kills ~= nil and limit ~= nil then
				return "YOUR KILLS  [color:#FFD040]" .. kills .. "[color:#FFFFFF] / " .. limit, mode or 0, -1
			end
		end
		return "", mode or 0, -1
	end
	local line = RFA_TEAM_COLOURS[0] .. "RED FACTION  " .. red .. "[color:#FFFFFF]      " .. RFA_TEAM_COLOURS[1] .. "CULTISTS  " .. blue .. "[color:#FFFFFF]"
	if mode == 3 then
		local flags = _GetAnyGlobalSilent("rfa_anarchy_flags")
		if flags ~= nil then
			local s0, m0, t0, s1, m1, t1 = flags()
			local function state(s, t)
				if s == 1 then
					return "TAKEN"
				elseif s == 2 then
					return "DROPPED"
				end
				return "HOME"
			end
			if s0 ~= nil and s0 >= 0 then
				line = line .. "      FLAGS  " .. RFA_TEAM_COLOURS[0] .. state(s0, t0) .. "[color:#FFFFFF]  " .. RFA_TEAM_COLOURS[1] .. state(s1, t1) .. "[color:#FFFFFF]"
			end
		end
	elseif mode == 2 then
		local points = _GetAnyGlobalSilent("rfa_anarchy_points")
		if points ~= nil then
			local count, mine, o1, p1, o2, p2, o3, p3 = points()
			local owners = {o1, o2, o3}
			local letters = {"A", "B", "C"}
			if count ~= nil and count > 0 then
				line = line .. "     "
				for i = 1, count do
					line = line .. " " .. (RFA_TEAM_COLOURS[owners[i]] or "[color:#FFFFFF]") .. letters[i]
				end
				line = line .. "[color:#FFFFFF]"
			end
		end
	end
	return line, mode, team
end

function ui_mp_death_spectate_rfa_respawn_thread()
	local shown = -1	-- (the countdown's number last given it: it blips each time it's given one, so only when it changes)
	local waiting = false
	while true do
		local seconds, killer = rfa_anarchy_respawn()
		local match, mode, team = ui_mp_death_spectate_rfa_match()
		local line = Rfa_killed_message
		if killer ~= nil and killer ~= "" then
			local colour = "[color:#FF5040]"
			if team == 0 or team == 1 then
				colour = RFA_TEAM_COLOURS[1 - team]
			end
			line = "KILLED BY " .. colour .. killer .. "[color:#FFFFFF]"
		end
		if seconds ~= nil and seconds > 0 then
			-- the wave start timer's countdown, as the respawn wait (the loader puts this screen up for it)
			seconds = ceil(seconds)
			if seconds ~= shown then
				Countdown:update(0, seconds, "RESPAWN IN... ")
				shown = seconds
			end
			if not waiting then	-- (a new death: a new tip)
				waiting = true
				local hints = _GetAnyGlobalSilent("RFA_MODE_HINTS")
				Rfa_tip = ""
				if hints ~= nil and hints[mode] ~= nil and #hints[mode] > 0 then
					Rfa_tip = "[color:#C8C8C8]TIP: " .. hints[mode][rand_int(1, #hints[mode])] .. "[color:#FFFFFF]"
				end
			end
			Fail_group:set_visible(true)
			Vdo_base_object:new("fail_heading"):set_text("MENU_YOU_DIED")
		else
			waiting = false
			if shown ~= 0 then
				Countdown:update(-1, 0, "")
				Countdown.anim_in_played = false	-- (the next wait's blip on entering)
				shown = 0
			end
		end
		Vdo_base_object:new("fail_text"):set_text(line)
		ui_mp_death_spectate_rfa_lines()
		if Rfa_status_text ~= false then
			Rfa_status_text:set_text(match)
			Rfa_status_text:set_visible(waiting and match ~= "")
			Rfa_tip_text:set_text(Rfa_tip)
			Rfa_tip_text:set_visible(waiting and Rfa_tip ~= "")
		end
		delay(0.2)
	end
end

function ui_mp_death_spectate_init()
	Num_players_alive = 0

	-- Set up bar to be negative so it shows up against light background
	Hint_bar = Vdo_hint_bar:new("hint_bar")
	Hint_bar:set_negative()

	Countdown = Vdo_countdown:new("countdown")
	Update_lines = Vdo_status_lines:new("update_lines")
	Magoo = Vdo_magoo:new("magoo")
	--turn off the magoo
	Magoo:set_visible(false)
	Magoo:set_alpha(1)

	-- Hide all the normal HUD elements until we're spectating
	Hud_group = Vdo_base_object:new("hud_group")
	Hud_group:set_visible(false)

	Fail_group = Vdo_base_object:new("fail_group")
	Fail_group:set_visible(false)

	Spectating_group = Vdo_base_object:new("spectating_group")
	Spectating_group:set_visible(false)

	Gamertag_text = Vdo_base_object:new("spectating_value")
	Gamertag_text_shadow = Vdo_base_object:new("spectating_value_shadow")

	-- Start up the input event tracker
	Input_tracker = Vdo_input_tracker:new()

	Anim_in = Vdo_anim_object:new("animate_in")
	Anim_out = Vdo_anim_object:new("animate_out")

	-- Subscribe
	vint_dataitem_add_subscription("death_spectate_misc", "update", "ui_mp_death_spectate_misc_update")
	vint_dataitem_add_subscription("death_spectate", "update", "ui_mp_death_spectate_update")
	vint_dataitem_add_subscription("death_spectate_countdown", "update", "ui_mp_death_spectate_countdown_update")
	vint_dataitem_add_subscription("death_spectate_update_message", "update", "ui_mp_death_spectate_update_msg")

	-- Magoo!
	vint_dataitem_add_subscription("magoo_main_item", "update", "ui_mp_ds_magoo_update")
	vint_datagroup_add_subscription("magoo_line_group", "insert", "ui_mp_ds_magoo_line_update")
	vint_datagroup_add_subscription("magoo_line_group", "remove", "ui_mp_ds_magoo_line_update")
	vint_datagroup_add_subscription("magoo_line_group", "update", "ui_mp_ds_magoo_line_update")
	
	-- Set up the chat area for PC	
	Pc_chat = Vdo_text_chat:new("chat_group")

	if is_pc() then
		-- We don't want to display the hint bar's keyboard hints since they hardcode different keys that are displayed
		Hint_bar.kb = false
		
		for i = 1, 3 do
			vint_dataitem_add_subscription("pc_chat_display_item_" .. i, "update", "ui_mp_ds_chat_display_update_" .. i)
		end
		vint_dataitem_add_subscription("pc_chat_input_item", "update", "ui_mp_ds_chat_input_update")
		vint_dataitem_add_subscription("pc_chat_visible_item", "update", "ui_mp_ds_chat_visible_update")
	else
		Pc_chat:set_visible(false)
	end

	if ui_mp_death_spectate_rfa_anarchy() then
		Rfa_respawn_thread = thread_new("ui_mp_death_spectate_rfa_respawn_thread")
	end
end

function ui_mp_death_spectate_cleanup()
	thread_kill(Rfa_respawn_thread)
	Rfa_respawn_thread = INVALID_THREAD_HANDLE
	Input_tracker:subscribe(false)
	Update_lines:destroy_clones()
	Magoo:cleanup()
end

function ui_mp_death_spectate_x()
	-- Switch cameras here
	debug_print("vint","X button pressed here!")
end

function ui_mp_death_spectate_update_msg(di_h, event_type)
	local update_string = vint_dataitem_get(di_h)

	if not update_string then
		return
	elseif update_string == "HUD_MESSAGE_CLEAR_ALL" then
		Update_lines:destroy_clones()
	else
		Update_lines:update(update_string, "left", 0, false)
	end
end

function update_hint_bar()

	if ui_mp_death_spectate_rfa_anarchy() then
		return	-- RFA-Mod: the respawn wait has the hint bar (ui_mp_death_spectate_rfa_respawn_thread)
	end

	if Spectate_started == false then
		Hint_bar:set_visible(false)
		return
	end

	Hint_bar:set_header("MENU_SPECTATING")
	Hint_bar:set_value("MENU_PLEASE_WAIT")
	
	if Global_show_kb_controls == false then
		Hint_bar:set_hints({"ui_xbox_x", "MENU_SWITCH_CAMERA"})
	else
		local key = get_key_name_for_action(  "spec_switch" )
		Hint_bar:set_hints({key, "MENU_SWITCH_CAMERA"})
	end
	
	Hint_bar:set_grid_visibility(false)
	Hint_bar:set_visible(Num_players_alive > 1)
	
	return
end

function ui_mp_death_spectate_update(di_h, event)
	local ignore_killed_leadin, death_cam, killed_message, respawn_message, gamertag_message = vint_dataitem_get(di_h)

	--sets the spectator gamertag
	Gamertag_text:set_text( gamertag_message )
	--set the dropshadow text also
	Gamertag_text_shadow:set_text( gamertag_message )

	if ignore_killed_leadin then
		-- Don't do anything for killed, just go directly into spectator
		Fail_group:set_visible(false)
		Anim_in:stop()
		Anim_out:stop()
		Fail_started = true
		Spectate_started = false
		death_cam = false
	elseif not Fail_started and death_cam then
		-- Launch the incoming animation
		Fail_group:set_visible(true)
		Anim_in:play()
		Fail_started = true
	end

	if not Spectate_started and not death_cam then
		if not ignore_killed_leadin then
			-- Launch the outgoing animation
			Anim_out:play()
		end
		Spectate_started = true
		
		--show the spectating text
		Spectating_group:set_visible(true)

		-- Add input event for the trackz0rz
		Input_tracker:add_input("x_button", "ui_mp_death_spectate_x", 40)
		Input_tracker:subscribe(true)

		-- This is where the screen changes over to spectate mode
		update_hint_bar()

		-- Turn on HUD elements
		Hud_group:set_visible(true)
		
		-- Kill any low health threads if we can
		if type(vdo_hud_low_health_kill_threads) == "function" then
			vdo_hud_low_health_kill_threads()
		end
		
		-- Kill any low health lut
		lut_low_health_set_strengths(0, 0)
	end

	local killed_heading = Vdo_base_object:new("fail_heading")
	--the text to set here should come from code
	killed_heading:set_text("MENU_YOU_DIED")

	local killed_text = Vdo_base_object:new("fail_text")
	killed_text:set_text(killed_message)
	Rfa_killed_message = killed_message or ""

	--Hint_bar:set_warning(respawn_message)

end


function ui_mp_death_spectate_countdown_update(di_h, event_type)
	local countdown_type, seconds_left, label = vint_dataitem_get(di_h)

	Countdown:update(countdown_type, seconds_left, label)
end

function ui_mp_death_spectate_misc_update(di_h, event_type)
	Num_players_alive = vint_dataitem_get(di_h)
	update_hint_bar()
end

-------------------------------------------------------------
--    MAGOO
-------------------------------------------------------------

function ui_mp_ds_magoo_update(di_h, event_type)
	local state, sticky, banner_text, banner_fade_out, banner_manual_update, visible, banner_time, sub_banner_time = vint_dataitem_get(di_h)
	Magoo:update_main(state, sticky, banner_text, banner_fade_out, banner_manual_update, visible, banner_time, sub_banner_time)
end

function ui_mp_ds_magoo_line_update(di_h, event_type)
	-- Not sure how many optional args we might need, so there's a bunch here to be safe
	local line_index, widget_type, label_value, value1, value2, value3, value4, value5, value6 = vint_dataitem_get(di_h)
	local visible = (event_type ~= "remove")
	Magoo:update_line(visible, line_index, widget_type, label_value, value1, value2, value3, value4, value5, value6)
end

-------------------------------------------------------------
--    PC CHAT
-------------------------------------------------------------

function ui_mp_ds_chat_display_update_1(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(1, alpha, chat_string, is_local)
end

function ui_mp_ds_chat_display_update_2(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(2, alpha, chat_string, is_local)
end

function ui_mp_ds_chat_display_update_3(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(3, alpha, chat_string, is_local)
end

function ui_mp_ds_chat_input_update(di_h, event_type)
	local active, input_text = vint_dataitem_get(di_h)
	return Pc_chat:set_input(active, input_text, false)
end

function ui_mp_ds_chat_visible_update(di_h, event_type)
	local visible = vint_dataitem_get(di_h)
	return Pc_chat:update_visible(visible)
end
