local PLAYER_SPACER = 0 -- Distance between the player lines

local Input_tracker
local Mouse_input_tracker

local Player_lines_grp
local Player_line
local Players_added = 0

local Selected_player = 1
local This_player = 1

local Endscore_lines = {}
local Button_tips_line
local Optional_buttons
local Timer

local Show_optional_buttons = false
local Restore_finished = true

local Failed_wave = false

-- RFA-Mod: Extermination (the loader's rfa_ functions). Its scoreboard doesn't count kills; once every hive is down the
-- match is over: no next wave, and the only way on is the main menu.
local Extermination = false
local Extermination_won = false

-- RFA-Mod: Anarchy (the loader's rfa_anarchy_hud): the match is over once; the status line shows its kills. The list is
-- the player and every bot, best score first (ui_mp_postgame_rfa_board). Held Tab / Back in the match brings this screen
-- up as the scoreboard (rfa_anarchy_scoreboard): no buttons, no input, kept up to date.
local Anarchy = false
local Scoreboard = false
local Rfa_player = nil
local Rfa_board_thread = INVALID_THREAD_HANDLE
local Rfa_xp_thread = INVALID_THREAD_HANDLE
local Rfa_xp_lines = {}
local Rfa_level = nil	-- (the player's Anarchy level, for his row: as the results' XP bar shows it)
Rfa_xp_phase = false	-- (the results' first part: the match's XP alone, the rows hidden)
RFA_LOBBY_SECONDS = 10
local INVALID_PLAYER_HANDLE = UINT_MAX

local function ui_mp_postgame_match_over()
	return Anarchy or Extermination_won or rf4_mp_lobby_get_infestation_current_wave() >= 30
end

function ui_mp_postgame_init()
	local rfa_log_fn = _GetAnyGlobalSilent("rfa_log")	-- RFA-Mod (dep289): the screen's start, said (the scoreboard didn't come up)
	if rfa_log_fn ~= nil then
		rfa_log_fn("ui_mp_postgame: init")
	end
	Anarchy = rfa_anarchy ~= nil and rfa_anarchy() == 1
	-- (an Anarchy match on an Extermination level is Anarchy's: its kills counted, the mode's name on top)
	Extermination = not Anarchy and rfa_is_extermination_level ~= nil and rfa_is_extermination_level() == true
	Extermination_won = Extermination and rfa_extermination_won ~= nil and rfa_extermination_won() == true
	Scoreboard = Anarchy and rfa_anarchy_scoreboard ~= nil and rfa_anarchy_scoreboard() == true
	Rfa_player = nil
	Rfa_xp_phase = Anarchy and not Scoreboard and rfa_anarchy_progress ~= nil and rfa_anarchy_xp_level ~= nil	-- RFA-Mod: the XP first
	if is_pc() then
		-- let's update input mode for this screen since
		-- it's probably been a while
		Global_show_kb_controls = ( pc_is_active_input_gamepad() == false )
	end
	
	--	original player line
	Player_line = Vdo_mp_endscore_line:new("player_line")
	Player_line:set_visible(false)
	
	Player_lines_grp = Vdo_base_object:new("player_lines_grp")
	
	Button_tips_line = Vdo_base_object:new("button_tips_grp")
	
	Optional_buttons = Vdo_base_object:new("optional_buttons")
	Optional_buttons:set_visible(false)
		
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")		
	local quit_icon = Vdo_hint_button:new("b_btn_icon")
	quit_icon:set_button(back_button)

	-- Start timer hidden until we get a time update
	Timer = Vdo_base_object:new("timer_text")
	Timer:set_visible(false)
	
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("start_button",	"ui_mp_postgame_button_start", 40)
	Input_tracker:add_input("menu_select",		"ui_mp_postgame_button_a", 50)
	
	Input_tracker:add_input("menu_cancel", 	"ui_mp_postgame_button_b", 50)

	Input_tracker:add_input("nav_up",			"ui_mp_postgame_nav_up", 50)
	Input_tracker:add_input("nav_down",			"ui_mp_postgame_nav_down", 50)
	
	if is_pc() then
		Input_tracker:add_input("next_wave",	"ui_mp_postgame_button_start", 40)
	end

	if not Scoreboard then
		Input_tracker:subscribe(true)
	end

	-- Retrieve the postgame info we need
	vint_dataresponder_request("postgame_info_responder", "ui_mp_postgame_populate_info")

	vint_dataresponder_request("postgame_player_list_responder", "ui_mp_postgame_populate_player_list")
	
	local b_btn_text = Vdo_base_object:new("b_btn_text")
	
	if Extermination_won then
		b_btn_text:set_text("RETURN TO MAIN MENU")
	elseif mp_is_host() then
		b_btn_text:set_text("MENU_RETURN_TO_LOBBY")
		local start_btn_grp = Vdo_base_object:new("start_btn_grp")
		
		-- set start button after the B button stuff
		local b_btn_text_w, b_btn_text_h = b_btn_text:get_screen_size()
		local b_btn_text_x, b_btn_text_y = b_btn_text:get_anchor()
		
		start_btn_grp:set_anchor(b_btn_text_w + b_btn_text_x + 25, 0)
	end
	
	if Anarchy then
		ui_mp_postgame_rfa_board()	-- RFA-Mod: the bots too (and the player even if the game sent none)
	end
	if rfa_log_fn ~= nil then
		rfa_log_fn("ui_mp_postgame: rows made (scoreboard " .. (Scoreboard and "yes" or "no") .. ")")
	end
	if Scoreboard then
		Optional_buttons:set_visible(false)
		Button_tips_line:set_visible(false)
		Rfa_board_thread = thread_new("ui_mp_postgame_rfa_board_thread")
	elseif Anarchy and rfa_anarchy_progress ~= nil and rfa_anarchy_xp_level ~= nil then
		Rfa_xp_thread = thread_new("ui_mp_postgame_rfa_xp_thread")	-- RFA-Mod: the match's XP, then the rows, then back to the lobby
	end

	-- Add in mouse input tracking for the PC and initialize screen for PC
	if is_pc() and not Scoreboard then
		Mouse_input_tracker = Vdo_input_tracker:new()
		
		if Show_optional_buttons then
			if Global_show_kb_controls then
				-- Set the key text and the text description's position
				local b_btn_key = Vdo_base_object:new("b_btn_key")
				b_btn_key:set_text( rf4_get_key_name( 1 ) ) -- Scancode for Esc is 1
				b_btn_key:set_visible(true)
				
				local b_btn_text = Vdo_base_object:new("b_btn_text")
				local key_width = b_btn_key:get_screen_size()
				local current_x, current_y = b_btn_key:get_anchor()
				b_btn_text:set_anchor(current_x + key_width + 4, current_y)
			end
			
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_postgame_mouse_click", 50, b_btn_text.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_postgame_mouse_move", 50, b_btn_text.handle)
			
			if mp_is_host() then
				local start_btn_text = Vdo_base_object:new("start_btn_text")
				if Global_show_kb_controls then
					-- Set the key text and position
					local start_btn_key = Vdo_base_object:new("start_btn_key")
					start_btn_key:set_text( rf4_get_key_name( 57 ) ) -- Scancode for Space is 57
					
					local start_btn_text = Vdo_base_object:new("start_btn_text")
					local current_x, current_y = start_btn_key:get_anchor()
					local key_width = start_btn_key:get_screen_size()
					start_btn_key:set_anchor(current_x + 8, current_y)
					current_x = start_btn_key:get_anchor()
					start_btn_text:set_anchor(current_x + key_width + 4, current_y)
				end
				
				-- Only add in mouse support for the "Next Wave" button if the user is host
				Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_postgame_mouse_click", 50, start_btn_text.handle)
				Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_postgame_mouse_move", 50, start_btn_text.handle)
			end
		end
		
		-- Add mouse input events for each player row in the list
		for idx, player_line in pairs(Endscore_lines) do
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_postgame_mouse_click", 50, player_line.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_postgame_mouse_move", 50, player_line.handle)
		end
		
		Mouse_input_tracker:subscribe(true)
	end

	-- Start getting player microphone info
	vint_datagroup_add_subscription("postgame_voice_group", "insert", "ui_mp_postgame_set_voice")
	vint_datagroup_add_subscription("postgame_voice_group", "update", "ui_mp_postgame_set_voice")
	
	-- Start getting player loading info
	vint_datagroup_add_subscription("postgame_ready_group", "insert", "ui_mp_postgame_set_ready")
	vint_datagroup_add_subscription("postgame_ready_group", "update", "ui_mp_postgame_set_ready")

	vint_dataitem_add_subscription("postgame_timer_item", "update", "ui_mp_postgame_set_timer")
	vint_dataitem_add_subscription("postgame_restore_item", "update", "ui_mp_postgame_restore_status")
	
	vint_dataitem_add_subscription("mp_postgame_streamed_images_update", "update", "ui_mp_postgame_update_streamed_image")
	ui_mp_postgame_move_highlight(Anarchy and Selected_player or 1)
	
	-- animations
	local start_anim = Vdo_anim_object:new("start_anim")
	start_anim:play()
	
	local ring_anim = Vdo_anim_object:new( "ring_anim" )
	ring_anim:play()
end

function ui_mp_postgame_cleanup()
	thread_kill(Rfa_board_thread)
	Rfa_board_thread = INVALID_THREAD_HANDLE
	thread_kill(Rfa_xp_thread)
	Rfa_xp_thread = INVALID_THREAD_HANDLE
	for i, line in pairs(Rfa_xp_lines) do
		line:object_destroy()
	end
	Rfa_xp_lines = {}
	Rfa_level = nil
	Rfa_xp_phase = false
	ui_mp_postgame_rfa_scroll_reset()
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	for i, line in pairs(Endscore_lines) do
		line:object_destroy()
	end
end

function ui_mp_postgame_populate_info(map, status, newly_unlocked_tier, new_level_name, failed_wave, host_left)

	local map_name_text = Vdo_base_object:new("map_name_text")
	local map_name_text_glow = Vdo_base_object:new("map_name_text_glow")
	local mission_status_text = Vdo_base_object:new("mission_status_text")

	-- populate this with the right data
	if Anarchy and rfa_is_extermination_level ~= nil and rfa_is_extermination_level() == true then
		map = "ANARCHY"	-- (the level's own title is EXTERMINATION, the mode it was made for: not this match's)
		local team = _GetAnyGlobalSilent("rfa_anarchy_team")
		if team ~= nil then
			local names = {[0] = "ANARCHY", [1] = "TEAM ANARCHY", [2] = "DAMAGE CONTROL", [3] = "CAPTURE THE FLAG"}
			map = names[team() or 0] or "ANARCHY"
		end
	end
	map_name_text:set_text(map)
	map_name_text_glow:set_text(map)
	mission_status_text:set_text(status)
	if Extermination and rfa_extermination_hives_destroyed ~= nil and rfa_extermination_hive_target ~= nil then
		-- RFA-Mod: Extermination's count, the match's hives destroyed of all
		mission_status_text:set_text("HIVES DESTROYED  " .. rfa_extermination_hives_destroyed() .. " / " .. rfa_extermination_hive_target())
	end
	if Anarchy and rfa_anarchy_hud ~= nil then
		-- RFA-Mod: Anarchy's result: the player's kills of the limit, deaths, and the bots' kills
		mission_status_text:set_text(ui_mp_postgame_rfa_status())
	end
	
	Failed_wave = failed_wave

	-- Update the button status
	Show_optional_buttons = host_left == false

	if Show_optional_buttons then
		-- Show the optional buttons on the footer
		Optional_buttons:set_visible(true)
		
		-- show waiting text and inversely the start button group
		local waiting_text = Vdo_base_object:new("waiting_text")
		local b_btn_text = Vdo_base_object:new("b_btn_text")
		local start_btn_grp = Vdo_base_object:new("start_btn_grp")
		if mp_is_host() then
			waiting_text:set_visible(false)
			
			-- set start button after the B button stuff
			local b_btn_text_w, b_btn_text_h = b_btn_text:get_screen_size()
			local b_btn_text_x, b_btn_text_y = b_btn_text:get_anchor()
			
			start_btn_grp:set_anchor(b_btn_text_w + b_btn_text_x + 25, 0)
			
			-- Only show the start button group if world restore is finished
			local loading_text = Vdo_base_object:new("start_btn_text")
			local rings = Vdo_base_object:new("nano_ring_group")
			local start_btn_icon = Vdo_base_object:new("start_btn_icon")
			local start_btn_key = Vdo_base_object:new("start_btn_key")
			local start_btn_text = Vdo_base_object:new("start_btn_text")
			if Restore_finished then
				--start_btn_grp:set_visible(true)
				loading_text:set_text("MENU_START_NEXT_WAVE")
				rings:set_visible(false)
				
				if is_pc() then
					if pc_is_active_input_gamepad() then
						start_btn_icon:set_visible(true)
						start_btn_key:set_visible(false)
					else
						start_btn_icon:set_visible(false)
						start_btn_key:set_visible(true)
					end
				end
			else
				-- Reposition the loading rings based on the loading text's position
				local current_x, current_y = start_btn_text:get_anchor()
				rings:set_anchor(current_x - 27, current_y)
			
				loading_text:set_text("MENU_LOADING")
				rings:set_visible(true)
				start_btn_icon:set_visible(false)
				start_btn_key:set_visible(false)
			end
		else
			waiting_text:set_visible(true)
			local waiting_text_anim = Vdo_anim_object:new("waiting_text_anim")
			waiting_text_anim:play()
			
			start_btn_grp:set_visible(false)
		end
		
		if Failed_wave or ui_mp_postgame_match_over() then
			start_btn_grp:set_visible(false)
			waiting_text:set_visible(false)
		end
	end
	
	-- Unlocks stuff
	--set the level unlock data
	local level_name = Vdo_base_object:new("unlock_value")
	level_name:set_text(new_level_name)
	level_name:set_scale( 1.0, 1.0 )
	
	--get the width of the weapon name text
	local name_text_w, name_text_h = level_name:get_screen_size()
	local MAX_NAME_WIDTH = 240
	local text_scale = MAX_NAME_WIDTH/name_text_w
	
	--check so that we don't run out of safe
	if name_text_w > MAX_NAME_WIDTH then
		name_text_w = MAX_NAME_WIDTH
		level_name:set_scale( text_scale, 1.0 )
	end
	
	if new_level_name ~= "" then
		level_name:set_visible(true)
	else
		level_name:set_visible(false)
	end

	local level_image = Vdo_base_object:new("unlock_image")
	level_image:set_visible(false)

	local unlock_group = Vdo_base_object:new("unlock_group")
	unlock_group:set_visible(new_level_name ~= "")

	--set the new upgrade data
	local upgrade_text = Vdo_base_object:new("unlock_upgrades")
	if newly_unlocked_tier ~= -1 then
		upgrade_text:set_visible(true)
		upgrade_text:set_text("MENU_UPGRADE_TIER_ACTIVATED")
	else
		upgrade_text:set_visible(false)
	end
	
	if Scoreboard then
		Optional_buttons:set_visible(false)
		Button_tips_line:set_visible(false)
	end
	if Anarchy then
		unlock_group:set_visible(false)
		return
	end

	if rf4_mp_lobby_get_infestation_current_wave() >= 30 and Failed_wave == false then
		local wave_30_anim = Vdo_anim_object:new("wave_30_anim")
		local wave_30_group = Vdo_base_object:new("wave_30_group")
		wave_30_group:set_visible(true)
		wave_30_anim:play()
	end
end

function ui_mp_postgame_set_voice( di_h, event_type )
	local player_multi_handle, status_int = vint_dataitem_get( di_h )
	
	-- Find the matching player line and update its voice status
	for i, line in pairs(Endscore_lines) do
		if line:get_player_multi_handle() == player_multi_handle then
			line:voice( status_int )
			break
		end
	end
end

function ui_mp_postgame_set_ready( di_h, event_type )
	local player_multi_handle, status_bool = vint_dataitem_get( di_h )
	
	-- Find the matching player line and update its voice status
	for i, line in pairs(Endscore_lines) do
		if line:get_player_multi_handle() == player_multi_handle then
			line:set_player_ready( status_bool )
			break
		end
	end
end

function ui_mp_postgame_populate_player_list(player_multi_handle, player_name, portrait, is_connected, salvage, kills, rescues, disables, is_dead, is_host)
	if Anarchy then
		-- RFA-Mod: Anarchy's list is its own (the player's line is this one)
		Rfa_player = { handle = player_multi_handle, name = player_name, dead = is_dead }
		ui_mp_postgame_rfa_board()
		return
	end
	local player_table_entry = {}
	player_table_entry.player_multi_handle = player_multi_handle
	player_table_entry.player_name = player_name
	player_table_entry.portrait_bitmap = portrait
	player_table_entry.is_connected = is_connected
	player_table_entry.salvage_amt = salvage
	player_table_entry.kills_amt = kills
	player_table_entry.revives_amt = rescues
	player_table_entry.disabled_amt = disables
	player_table_entry.death_state = is_dead
	player_table_entry.is_host = is_host
	
	Endscore_lines[Players_added + 1] = Vdo_mp_endscore_line:clone(Player_line.handle)
	
	local line_x, line_y = Endscore_lines[Players_added + 1]:get_anchor()
	Endscore_lines[Players_added + 1]:set_anchor( line_x, line_y + ( Players_added * (69 + PLAYER_SPACER) ) )  -- overridden by tween below
	Endscore_lines[Players_added + 1]:set_data( player_table_entry )
	if Extermination then
		-- Extermination doesn't count troops killed
		Endscore_lines[Players_added + 1].kills_amt_text:set_visible(false)
		Endscore_lines[Players_added + 1].kills_text:set_visible(false)
	end
	Endscore_lines[Players_added + 1]:set_visible(true)
	
	-- move the button tips grp below the last created player line
	local lines_grp_x, lines_grp_y = Player_lines_grp:get_anchor()
	local lines_grp_w, lines_grp_h = Player_lines_grp:get_screen_size()
--	Button_tips_line:set_anchor(0, lines_grp_y + lines_grp_h + PLAYER_SPACER) -- overridden by tween below
	local button_tips_grp_anchor_twn = Vdo_tween_object:new("button_tips_grp_anchor_twn")
	button_tips_grp_anchor_twn:set_property("end_value", 0, lines_grp_y + lines_grp_h)

	-- this staggers the player line animations so they don't all come in at once
	local additional_start_time = Players_added * .1
	Endscore_lines[Players_added + 1]:play_anim(additional_start_time)
	
	Players_added = Players_added + 1	
end

function ui_mp_postgame_update_streamed_image( di_h, event_type )
	local streamed_level_unlock_image = vint_dataitem_get( di_h )

	local level_image = Vdo_base_object:new("unlock_image")
	if streamed_level_unlock_image ~= "" then
		level_image:set_image(streamed_level_unlock_image)
	end
	level_image:set_visible(streamed_level_unlock_image ~= "")
end

function ui_mp_postgame_button_start()
	
	if not mp_is_host() or not Show_optional_buttons or not Restore_finished or Failed_wave or ui_mp_postgame_match_over() then
		return
	end
	
	rf4_mp_postgame_next_wave()
end

function ui_mp_postgame_quit_game_return(return_value)
	if return_value == 1 then
		if rfa_extermination_reset ~= nil then
			rfa_extermination_reset()
		end
		rf4_mp_postgame_quit_game()
	else
		-- Turn inputs back on
		Input_tracker:subscribe(true)
		
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(true)
		end
	end
end

function ui_mp_postgame_return_to_lobby_return(return_value)
	if return_value == 1 then
		if rfa_extermination_reset ~= nil then
			rfa_extermination_reset()
		end
		rf4_mp_return_to_lobby()
	else
		-- Turn inputs back on
		Input_tracker:subscribe(true)
		
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(true)
		end
	end
end

function ui_mp_postgame_button_a(event, acceleration)
	if Anarchy and event ~= nil then
		play_ui_sound( "INT_SELECT" )	-- RFA-Mod: a sound for selecting a player (keys; the mouse's click plays its own)
	end
	-- Open a gamercard for the player selected
	if not mp_is_syslink() or is_pc() then
		if Endscore_lines[Selected_player] == nil or Endscore_lines[Selected_player]:get_player_multi_handle() == INVALID_PLAYER_HANDLE then
			return	-- RFA-Mod: a bot's line
		end
		multi_player_show_gamercard( Endscore_lines[Selected_player]:get_player_multi_handle() )
	end
end

function ui_mp_postgame_button_b(event, acceleration)
	if not Show_optional_buttons then
		return
	end

	-- Kill inputs
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end

	if Extermination_won then
		-- Every hive down: only the main menu
		rf4_popup_create("MENU_ONLINE_QUIT_WARNING", "ui_mp_postgame_quit_game_return", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
	elseif mp_is_host() then
	
		if not Failed_wave then
			-- Start the sequence by asking the player if they really want to quit
			rf4_popup_create("MENU_RETURN_TO_LOBBY_WARNING", "ui_mp_postgame_return_to_lobby_return", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
		else
			if rfa_extermination_reset ~= nil then
				rfa_extermination_reset()
			end
			rf4_mp_return_to_lobby()
		end
	else
		-- Start the sequence by asking the player if they really want to quit
		rf4_popup_create("MENU_ONLINE_QUIT_WARNING", "ui_mp_postgame_quit_game_return", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
	end
end

function ui_mp_postgame_set_timer(di_h, event_type)
	local seconds = vint_dataitem_get(di_h)

	if seconds > 0 then
		Timer:set_visible(true)
		Timer:set_text(seconds)
	else
		Timer:set_visible(false)
	end
end

function ui_mp_postgame_restore_status(di_h, event_type)
	if not mp_is_host() or Failed_wave or ui_mp_postgame_match_over() then
		return
	end
	
	Restore_finished = not vint_dataitem_get(di_h)
	
	-- Only show the start button group if world restore is finished and user is host
	local start_btn_grp = Vdo_base_object:new("start_btn_grp")
	local loading_text = Vdo_base_object:new("start_btn_text")
	local rings = Vdo_base_object:new("nano_ring_group")
	local start_btn_icon = Vdo_base_object:new("start_btn_icon")
	local start_btn_key = Vdo_base_object:new("start_btn_key")
	if Restore_finished and Show_optional_buttons then
		--start_btn_grp:set_visible(true)
		rings:set_visible(false)
		
		if is_pc() then
			if Global_show_kb_controls == false then
				start_btn_icon:set_visible(true)
				start_btn_key:set_visible(false)
			else
				-- Set the position of the "next wave"'s key text and position
				local current_x, current_y = start_btn_key:get_anchor()
				local key_width = start_btn_key:get_screen_size()
				start_btn_key:set_anchor(current_x + 8, current_y)
				current_x = start_btn_key:get_anchor()
				loading_text:set_anchor(current_x + key_width + 4, current_y)
				
				start_btn_icon:set_visible(false)
				start_btn_key:set_visible(true)
			end
		end
		
		loading_text:set_text("MENU_LAUNCH_GAME_UC")
	else
		--start_btn_grp:set_visible(false)
		-- Reposition the loading rings based on the loading text's position
		local current_x, current_y = loading_text:get_anchor()
		rings:set_anchor(current_x - 27, current_y)
		
		rings:set_visible(true)
		start_btn_icon:set_visible(false)
		start_btn_key:set_visible(false)
		loading_text:set_text("MENU_LOADING")
	end
end

function ui_mp_postgame_nav_up()
	Selected_player = wrap_index(Selected_player, -1, Players_added)
	ui_mp_postgame_move_highlight(Selected_player)
	if Players_added > 1 then
		play_ui_sound( "INT_TOGGLE_UD" )	-- RFA-Mod: a sound for moving through the players
	end
end

function ui_mp_postgame_nav_down()
	Selected_player = wrap_index(Selected_player, 1, Players_added)
	ui_mp_postgame_move_highlight(Selected_player)
	if Players_added > 1 then
		play_ui_sound( "INT_TOGGLE_UD" )
	end
end

function ui_mp_postgame_move_highlight(Selected_player)
	-- unselect all entries, then finally highlight the real entry
	for i = 1, Players_added do
		if Endscore_lines[i] ~= nil then
			Endscore_lines[i]:highlight_off()
		end
	end
	
	if (not mp_is_syslink() or is_pc()) and Endscore_lines[Selected_player] ~= nil then
		Endscore_lines[Selected_player]:highlight_on()
	end
	if Anarchy then
		ui_mp_postgame_rfa_layout()	-- RFA-Mod: keep it in view
	end
end

function ui_mp_postgame_mouse_click(event, target_handle)
	-- Quit early if the target handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	if Show_optional_buttons then
		-- Check the hint bar buttons
		local b_btn_text = Vdo_base_object:new("b_btn_text")
		local start_btn_text = Vdo_base_object:new("start_btn_text")
		
		if target_handle == b_btn_text.handle then
			ui_mp_postgame_button_b()
			return
		elseif Restore_finished and target_handle == start_btn_text.handle then
			ui_mp_postgame_button_start()
			return
		end
	end
	
	-- Finally check for the player line clicked on
	for idx, player_line in pairs(Endscore_lines) do
		if target_handle == player_line.handle then
			play_ui_sound( "INT_SELECT" )
			Selected_player = idx
			ui_mp_postgame_move_highlight(idx)
			ui_mp_postgame_button_a()
			return
		end
	end
end

function ui_mp_postgame_mouse_move(event, target_handle)
	-- Reset all of the highlights
	local b_btn_text = Vdo_base_object:new("b_btn_text")
	local start_btn_text = Vdo_base_object:new("start_btn_text")
	if Show_optional_buttons then
		b_btn_text:set_color(189, 189, 189)
		start_btn_text:set_color(189, 189, 189)
	end
	
	-- Quit early if the target handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	if Show_optional_buttons then
		-- Check the hint bar buttons
		if target_handle == b_btn_text.handle then
			play_ui_sound( "INT_TOGGLE_UD" )
			b_btn_text:set_color(COLOR_HIGHLIGHT_TEXT.R, COLOR_HIGHLIGHT_TEXT.G, COLOR_HIGHLIGHT_TEXT.B)
			return
		elseif Restore_finished and target_handle == start_btn_text.handle then
			play_ui_sound( "INT_TOGGLE_UD" )
			start_btn_text:set_color(COLOR_HIGHLIGHT_TEXT.R, COLOR_HIGHLIGHT_TEXT.G, COLOR_HIGHLIGHT_TEXT.B)
			return
		end
	end
	
	-- Finally check for the player line mouse is over
	for idx, player_line in pairs(Endscore_lines) do
		if target_handle == player_line.handle then
			if idx ~= Selected_player then
				play_ui_sound( "INT_TOGGLE_UD" )	-- (RFA-Mod: only onto another line)
			end
			Selected_player = idx
			ui_mp_postgame_move_highlight(idx)
			return
		end
	end
end

-- RFA-Mod: a team's logo (the team modes) for a text's markup: Red Faction's star and fist, the blue team's EDF badge
-- (Armageddon's own white badge pictures, as the loader's rfa_anarchy_logos names them), in the team's colour.
function ui_mp_postgame_rfa_logo(team, scale)
	local logos = _GetAnyGlobalSilent("rfa_anarchy_logos")
	if logos == nil or (team ~= 0 and team ~= 1) then
		return ""
	end
	local red, blue, size = logos()
	if red == nil or blue == nil then
		return ""
	end
	scale = (scale or 0.5) * (size or 1)
	local picture = blue
	local colour = "#4090FF"
	if team == 0 then
		picture = red
		colour = "#FF5040"
	end
	return "[color:" .. colour .. "][format][scale:" .. (scale or 0.5) .. "][image:" .. picture .. "][/format][color:#FFFFFF] "
end

-- RFA-Mod: Anarchy's status line: the time left while it's the scoreboard, else who won.
function ui_mp_postgame_rfa_status()
	local playing, kills, limit, seconds = rfa_anarchy_hud()
	local entries = ui_mp_postgame_rfa_entries()
	local mode, my_team, red, blue = 0, -1, 0, 0
	if rfa_anarchy_team ~= nil then
		mode, my_team, red, blue = rfa_anarchy_team()
	end
	local scores = ui_mp_postgame_rfa_logo(0, 1.0) .. "[color:#FF5040]RED FACTION " .. red .. "[color:#FFFFFF]  " .. ui_mp_postgame_rfa_logo(1, 1.0) .. "[color:#4090FF]CULTISTS " .. blue .. "[color:#FFFFFF]"
	if Scoreboard then
		-- (short enough for the line: the teams by their logos and colours, the time, the limit)
		scores = ui_mp_postgame_rfa_logo(0, 1.0) .. "[color:#FF5040]" .. red .. "[color:#FFFFFF]    " .. ui_mp_postgame_rfa_logo(1, 1.0) .. "[color:#4090FF]" .. blue .. "[color:#FFFFFF]"
		local text = "ANARCHY"
		local unit = " KILLS"
		if mode == 1 then
			text = "TEAM ANARCHY   " .. scores
		elseif mode == 2 then
			text = "DAMAGE CONTROL   " .. scores
			unit = " POINTS"
		elseif mode == 3 then
			text = "CAPTURE THE FLAG   " .. scores
			unit = " CAPTURES"
		end
		if seconds ~= nil and seconds >= 0 then
			local s = seconds % 60
			local m = (seconds - s) / 60
			text = text .. "    " .. m .. (s < 10 and ":0" or ":") .. s
		end
		if limit > 0 then
			text = text .. "    TO " .. limit
		end
		return text
	end
	local first = entries[1]
	if first == nil then
		return "ANARCHY"
	end
	local playing2, kills2, limit2, seconds2, deaths2, bot_kills2, ended = rfa_anarchy_hud()
	if ended == false then
		return "MATCH ENDED"	-- (the host took everyone back to the lobby before anyone won: no winner)
	end
	if mode >= 1 and mode <= 3 then	-- (the team modes: the teams' scores and which won)
		if red == blue then
			return "MATCH TIED   " .. scores
		elseif red > blue then
			return "[color:#FF5040]RED FACTION WINS[color:#FFFFFF]   " .. scores
		end
		return "[color:#4090FF]CULTISTS WIN[color:#FFFFFF]   " .. scores
	end
	if entries[2] ~= nil and entries[2].score == first.score then
		return "MATCH TIED"
	end
	if first.me then
		return "YOU WIN"
	end
	return first.name .. " WINS"
end

-- RFA-Mod: everyone in the match: {name, score, kills, deaths, dead, me}, best score first (then kills, then fewest
-- deaths; the player first of equals).
function ui_mp_postgame_rfa_entries()
	local entries = {}
	local playing, kills, limit, seconds, deaths = rfa_anarchy_hud()
	local suicides = 0
	if rfa_anarchy_scoreboard ~= nil then
		local up
		up, suicides = rfa_anarchy_scoreboard()
	end
	local me_name = "YOU"
	if Rfa_player ~= nil and Rfa_player.name ~= nil and Rfa_player.name ~= "" then
		me_name = Rfa_player.name
	end
	-- (the name as the lobby shows it: the results list's own has a character in front, which pushed it onto two lines)
	if rfa_anarchy_player_name ~= nil then
		local lobby_name = rfa_anarchy_player_name()
		if lobby_name ~= nil and lobby_name ~= "" then
			me_name = lobby_name
		end
	end
	local my_team = -1
	if rfa_anarchy_team ~= nil then
		local mode, team = rfa_anarchy_team()
		if mode >= 1 and mode <= 3 then
			my_team = team
		end
	end
	entries[1] = { name = me_name, score = kills, kills = kills + (suicides or 0), deaths = deaths, dead = Rfa_player ~= nil and Rfa_player.dead == true, me = true, team = my_team }
	if rfa_anarchy_bot ~= nil then
		local n1, p1, s1, k1, d1, a1, count = rfa_anarchy_bot(0)
		for i = 1, count or 0 do
			local name, portrait, score, bot_kills, bot_deaths, alive, total, is_bot, team = rfa_anarchy_bot(i)
			entries[#entries + 1] = { name = name, score = score, kills = bot_kills, deaths = bot_deaths, dead = not alive, me = false, slot = i, bot = is_bot ~= false, team = team or -1 }
		end
	end
	-- (an insertion sort: the game's Lua has no table library)
	local function before(a, b)
		if (a.team == 0 or a.team == 1) and (b.team == 0 or b.team == 1) and a.team ~= b.team then
			return a.team < b.team	-- (Team Anarchy: Red Faction's rows first, then the Cultists')
		end
		if a.score ~= b.score then return a.score > b.score end
		if a.kills ~= b.kills then return a.kills > b.kills end
		if a.deaths ~= b.deaths then return a.deaths < b.deaths end
		return a.me and not b.me
	end
	for i = 2, #entries do
		local entry = entries[i]
		local j = i - 1
		while j >= 1 and before(entry, entries[j]) do
			entries[j + 1] = entries[j]
			j = j - 1
		end
		entries[j + 1] = entry
	end
	return entries
end

-- RFA-Mod: Team Anarchy: a row's card (its dark background) in its team's colour; else as it was.
RFA_ROW_TINTS = {{120, 28, 22}, {24, 58, 130}}
function ui_mp_postgame_rfa_tint_row(line, team)
	local object = vint_object_find("bg_black", line.handle)
	if object == nil or object == 0 then
		return
	end
	if line.rfa_tint == nil then
		local r, g, b = vint_get_property(object, "tint")
		line.rfa_tint = {r or 255, g or 255, b or 255}
	end
	if team == 0 or team == 1 then
		local c = RFA_ROW_TINTS[team + 1]
		vint_set_property(object, "tint", c[1], c[2], c[3])
	else
		vint_set_property(object, "tint", line.rfa_tint[1], line.rfa_tint[2], line.rfa_tint[3])
	end
end

-- RFA-Mod: a K/D ratio, "1.50" (deaths 0 counts as 1; Anarchy's kills less suicides can be below 0: 0.00). No math
-- library: whole numbers by "% 1".
local function ui_mp_postgame_rfa_kd(kills, deaths)
	local d = deaths
	if d == nil or d < 1 then
		d = 1
	end
	local r = (kills or 0) / d
	if r < 0 then
		r = 0
	end
	local n = r * 100 + 0.5
	n = n - n % 1
	local frac = n % 100
	local whole = (n - frac) / 100
	local text = "" .. frac
	if frac < 10 then
		text = "0" .. text
	end
	return whole .. "." .. text
end

function ui_mp_postgame_rfa_board()
	local entries = ui_mp_postgame_rfa_entries()

	-- As many lines as players; new ones fade in
	local created = false
	if #Endscore_lines ~= #entries then
		for i, line in pairs(Endscore_lines) do
			line:object_destroy()
		end
		Endscore_lines = {}
		local line_x, line_y = Player_line:get_anchor()
		for i = 1, #entries do
			Endscore_lines[i] = Vdo_mp_endscore_line:clone(Player_line.handle)
			Endscore_lines[i]:set_anchor(line_x, line_y + (i - 1) * (69 + PLAYER_SPACER))
			Endscore_lines[i]:set_visible(true)
		end
		Players_added = #entries
		created = true
		-- RFA_BOARD_ROWS at most at once; the rest scroll (ui_mp_postgame_rfa_layout)
		local shown = #entries
		if shown > RFA_BOARD_ROWS then
			shown = RFA_BOARD_ROWS
		end
		local lines_grp_x, lines_grp_y = Player_lines_grp:get_anchor()
		local button_tips_grp_anchor_twn = Vdo_tween_object:new("button_tips_grp_anchor_twn")
		button_tips_grp_anchor_twn:set_property("end_value", 0, lines_grp_y + shown * 69 + 10)
	end

	for i, entry in ipairs(entries) do
		local line = Endscore_lines[i]
		local level_label = ""
		if entry.bot and entry.slot ~= nil and rfa_anarchy_bot_level ~= nil then
			level_label = "[color:#3C8CFF]LV " .. rfa_anarchy_bot_level(entry.slot) .. "[color:#FFFFFF]  "	-- (its made-up level)
		end
		if entry.me then
			if Rfa_level == nil and rfa_anarchy_progress ~= nil then
				Rfa_level = rfa_anarchy_progress()
			end
			if Rfa_level ~= nil then
				level_label = "[color:#3C8CFF]LV " .. Rfa_level .. "[color:#FFFFFF]  "	-- (the player's Anarchy level)
			end
		end
		local team_label = ""	-- (Team Anarchy: the name in its team's colour)
		if entry.team == 0 then
			team_label = "[color:#FF5040]"
		elseif entry.team == 1 then
			team_label = "[color:#4090FF]"
		end
		line.player_name_text:set_text(i .. ".  " .. ui_mp_postgame_rfa_logo(entry.team, 0.8) .. (entry.bot and "[color:#3CDC46](BOT)[color:#FFFFFF] " or "") .. level_label .. team_label .. entry.name .. (team_label ~= "" and "[color:#FFFFFF]" or ""))
		ui_mp_postgame_rfa_tint_row(line, entry.team)
		-- (only kills and deaths: the kills less suicides, as the HUD counts them, in the first column)
		line.salvage_text:set_text("KILLS: " .. entry.score)	-- (the number right after the label)
		line.salvage_amt_text:set_visible(false)
		line.kills_text:set_text("DEATHS: " .. entry.deaths)
		line.kills_amt_text:set_visible(false)
		line.revives_text:set_text("K/D: " .. ui_mp_postgame_rfa_kd(entry.score, entry.deaths))	-- (the third column)
		line.revives_text:set_visible(true)
		line.revives_amt_text:set_visible(false)
		line.disabled_text:set_visible(false)
		line.disabled_amt_text:set_visible(false)
		line.connected:set_visible(false)
		line.speaker:set_visible(false)
		line.host:set_alpha(0)
		line.a_button:set_visible(false)
		if entry.dead then
			line.skull:set_alpha(1)
		else
			line.skull:set_alpha(0)
		end
		local name_x, name_y = line.player_name_text:get_anchor()
		local name_w, name_h = line.player_name_text:get_screen_size()
		line.skull:set_anchor(name_x + name_w + 5, 1)
		if entry.me and Rfa_player ~= nil and Rfa_player.handle ~= nil then
			line.player_multi_handle = Rfa_player.handle
			line.badge:set_badge_from_multi_handle(Rfa_player.handle)
			line.badge:set_visible(true)
		else
			line.player_multi_handle = INVALID_PLAYER_HANDLE
			if entry.slot ~= nil then
				line.badge:set_visible(true)
				rfa_anarchy_bot_badge(line.badge.handle, entry.slot)	-- (its emblem, as in the lobby)
			else
				line.badge:set_visible(false)
			end
		end
		if entry.me then
			line:highlight_on()
			Selected_player = i
		else
			line:highlight_off()
		end
		if created then
			if Scoreboard then
				line:play_anim(-0.5)	-- (at once: the scoreboard is held for a moment)
			else
				line:play_anim((i - 1) * 0.05)
			end
		end
	end

	local mission_status_text = Vdo_base_object:new("mission_status_text")
	mission_status_text:set_text(ui_mp_postgame_rfa_status())
	ui_mp_postgame_rfa_layout()
end

-- RFA-Mod: an XP bar in text, 20 segments: the part done blue, the rest grey (a text's colour markup; no brackets).
local function ui_mp_postgame_rfa_xp_bar(into, need)
	local done = 0
	if need ~= nil and need > 0 then
		done = into * 20 / need
		done = done - done % 1
	end
	if done > 20 then
		done = 20
	elseif done < 0 then
		done = 0
	end
	local text = "[color:#3C8CFF]"
	for i = 1, 20 do
		if i == done + 1 then
			text = text .. "[color:#505050]"
		end
		text = text .. "|"
	end
	return text .. "[color:#FFFFFF]"
end

-- RFA-Mod: an extra row on the results (a copy of the player line with only its name text showing) in row place
-- "slot" (1 the top row).
function ui_mp_postgame_rfa_xp_row(slot)
	local row = Vdo_mp_endscore_line:clone(Player_line.handle)
	local line_x, line_y = Player_line:get_anchor()
	row:set_anchor(line_x, line_y + (slot - 1) * (69 + PLAYER_SPACER))
	row.player_name_text:set_text("")
	local hidden = {row.salvage_text, row.salvage_amt_text, row.kills_text, row.kills_amt_text, row.revives_text, row.revives_amt_text,
		row.disabled_text, row.disabled_amt_text, row.connected, row.speaker, row.a_button, row.badge}
	for i, object in ipairs(hidden) do
		if object ~= nil then
			object:set_visible(false)
		end
	end
	row.host:set_alpha(0)
	row.skull:set_alpha(0)
	row:highlight_off()
	row:set_visible(true)
	row:play_anim(0)
	row.set_text = function(self, text)
		self.player_name_text:set_text(text)
	end
	return row
end

-- RFA-Mod: Anarchy's results come in two parts. First the match's XP alone (the players' rows hidden, Rfa_xp_phase):
-- a second's pause, then the XP going onto the player's bar (rfa_anarchy_progress: the XP this match gave and all of
-- it; rfa_anarchy_xp_level for each step) on the top row, "LEVEL UP!" when it passes a level, and under it where the XP
-- came from (kills, finishing, winning). Then the rows come in as the results (the leaderboard), with a countdown
-- back to the lobby on a row under them: at 0 the host takes everyone back (offline the player is the host), as B and
-- accept would. The button tips move down under the countdown.
-- RFA-Mod: the match's XP on a screen of its own first (ui_wrecking_crew_end_score.lua's Anarchy part: the XP counted
-- up, the level's bar, LEVEL UP! and its rewards), once a match (the loader's rfa_anarchy_xp_screen): the results wait,
-- their inputs off, until it's closed, then bring the scoreboard in. False if it couldn't be shown (the XP shows on the
-- rows, as before).
function ui_mp_postgame_rfa_xp_screen(checked)
	local xp_screen = _GetAnyGlobalSilent("rfa_anarchy_xp_screen")
	if xp_screen == nil or _GetAnyGlobalSilent("rfa_anarchy_match_xp") == nil then
		return false
	end
	-- (rfa_anarchy_xp_screen() answers whether it was shown and marks it shown: asked once only; checked: the caller
	-- asked already, and it wasn't. Asking twice kept the card from ever showing, 2026-12-24.)
	if not checked and xp_screen() then
		return true	-- (shown already: these results are made again after it)
	end
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	rf4_push_ui("ui_wrecking_crew_end_score")
	local waited = 0
	while vint_document_find("ui_wrecking_crew_end_score") == 0 and waited < 3 do
		delay(0.1)
		waited = waited + 0.1
	end
	local shown = vint_document_find("ui_wrecking_crew_end_score") ~= 0
	while vint_document_find("ui_wrecking_crew_end_score") ~= 0 do
		delay(0.1)
	end
	Input_tracker:subscribe(true)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(true)
	end
	return shown
end

function ui_mp_postgame_rfa_xp_thread()
	-- (2026-12-24's clip: the results showed for a second, empty, before the XP card, and again, empty, for a second
	-- after it. Now: made again after the card, the rows come at once; the first time, the card comes after a few
	-- frames, the results hidden meanwhile. The card always comes, +0 or not.)
	local xp_screen = _GetAnyGlobalSilent("rfa_anarchy_xp_screen")
	if xp_screen ~= nil and xp_screen() then
		ui_mp_postgame_rfa_results()
		return
	end
	ui_mp_postgame_rfa_hide_results(true)
	for i = 1, 6 do
		thread_yield()
	end
	if ui_mp_postgame_rfa_xp_screen(true) then
		ui_mp_postgame_rfa_results()
		return
	end
	ui_mp_postgame_rfa_hide_results(false)
	Rfa_xp_lines[1] = ui_mp_postgame_rfa_xp_row(1)
	Rfa_xp_lines[2] = ui_mp_postgame_rfa_xp_row(2)
	local level, into, need, salvage, up_age, up_to, match_xp, total = rfa_anarchy_progress()
	local start = total - match_xp
	local start_level = rfa_anarchy_xp_level(start)
	-- (where it came from: 500 for finishing, 1,000 more for winning, as the loader pays; the rest the kills)
	local won = true
	local mine = nil
	local entries = ui_mp_postgame_rfa_entries()
	for i, entry in ipairs(entries) do
		if entry.me then
			mine = entry.score
		end
	end
	for i, entry in ipairs(entries) do
		if not entry.me and mine ~= nil and entry.score > mine then
			won = false
		end
	end
	local match_part = 500
	local win_part = 0
	if won then
		win_part = 1000
	end
	local kill_part = match_xp - match_part - win_part
	if kill_part < 0 then
		kill_part = 0
	end
	local breakdown = "KILLS +" .. add_commas_to_int(kill_part) .. " XP     MATCH +" .. add_commas_to_int(match_part) .. " XP"
	if won then
		breakdown = breakdown .. "     WIN +" .. add_commas_to_int(win_part) .. " XP"
	end
	Rfa_xp_lines[2]:set_text(breakdown)
	local steps = 30
	for i = 0, steps do
		local xp = start + match_xp * i / steps
		xp = xp - xp % 1
		local now_level, now_into, now_need = rfa_anarchy_xp_level(xp)
		local text = "LEVEL " .. now_level .. "   " .. ui_mp_postgame_rfa_xp_bar(now_into, now_need) .. "   +" .. add_commas_to_int(xp - start) .. " XP"
		if now_level > start_level then
			text = text .. "   [color:#3C8CFF]LEVEL UP![color:#FFFFFF]"
		end
		Rfa_xp_lines[1]:set_text(text)
		delay(0.06)
	end
	delay(2)
	ui_mp_postgame_rfa_results()
end

-- RFA-Mod: the results' texts hidden (or shown again) while the XP card is about to come.
function ui_mp_postgame_rfa_hide_results(hide)
	local names = {"map_name_text", "map_name_text_glow", "mission_status_text", "player_lines_grp", "button_tips_grp", "nano_ring_group"}
	for i, name in ipairs(names) do
		local object = Vdo_base_object:new(name)
		if object.handle ~= 0 then
			object:set_visible(not hide)
		end
	end
end

-- RFA-Mod: the results' second part: the rows come in (the leaderboard) with a countdown back to the lobby under them.
function ui_mp_postgame_rfa_results()
	ui_mp_postgame_rfa_hide_results(false)
	for i, line in pairs(Rfa_xp_lines) do
		line:object_destroy()
	end
	Rfa_xp_lines = {}
	Rfa_xp_phase = false
	ui_mp_postgame_rfa_layout()
	for i, line in ipairs(Endscore_lines) do
		line:play_anim((i - 1) * 0.05)
	end
	local shown = #Endscore_lines
	if shown > RFA_BOARD_ROWS then
		shown = RFA_BOARD_ROWS
	end
	Rfa_xp_lines[1] = ui_mp_postgame_rfa_xp_row(shown + 1)
	local tips_x, tips_y = Button_tips_line:get_anchor()
	Button_tips_line:set_anchor(tips_x, tips_y + (69 + PLAYER_SPACER))
	for seconds = RFA_LOBBY_SECONDS, 1, -1 do
		Rfa_xp_lines[1]:set_text("RETURNING TO THE LOBBY IN " .. seconds)
		delay(1)
	end
	Rfa_xp_lines[1]:set_text("RETURNING TO THE LOBBY")
	if mp_is_host() and Show_optional_buttons then
		rf4_mp_return_to_lobby()
	end
end

-- RFA-Mod: the rows shown: RFA_BOARD_ROWS from the scroll. Held as the scoreboard, up and down (keys or D-pad) scroll it
-- (the loader's rfa_anarchy_scoreboard third value); on the results, it follows the highlighted row.
RFA_BOARD_ROWS = 8
local Rfa_board_scroll = 0
local Rfa_board_scroll_heard = -1
local Rfa_scroll_rail = false
local Rfa_scroll_tab = false

function ui_mp_postgame_rfa_scroll_reset()
	if Rfa_scroll_rail ~= false then
		Rfa_scroll_rail:object_destroy()
		Rfa_scroll_tab:object_destroy()
	end
	Rfa_scroll_rail = false
	Rfa_scroll_tab = false
	Rfa_board_scroll_heard = -1
end

-- RFA-Mod: a scrollbar beside the rows while they don't all fit: a rail the rows' height and a tab showing which are in
-- view. Each is a copy of a whole row (a piece of a row copied stays inside the row, and rows copied after carried it,
-- dep163) with all but its plain white square ("bg_white") hidden.
function ui_mp_postgame_rfa_scroll_piece()
	local piece = Vdo_base_object:clone(Player_line.handle)
	local hidden = {"badge", "bg_black", "bg_black_2", "bg_red", "highlight_grp", "wait_rings", "text_grp", "skull", "speaker"}
	for i, name in ipairs(hidden) do
		local object = vint_object_find(name, piece.handle)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "visible", false)
		end
	end
	for i, name in ipairs({"player_line_grp", "bg_white"}) do
		local object = vint_object_find(name, piece.handle)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "anchor", 0, 0)	-- (the square at the piece's own place)
			vint_set_property(object, "alpha", 1)
			vint_set_property(object, "visible", true)
		end
	end
	piece.square = Vdo_base_object:new("bg_white", piece.handle)
	return piece
end

function ui_mp_postgame_rfa_scrollbar(count, scroll)
	if count <= RFA_BOARD_ROWS then
		if Rfa_scroll_rail ~= false then
			Rfa_scroll_rail:set_visible(false)
			Rfa_scroll_tab:set_visible(false)
		end
		return
	end
	if Rfa_scroll_rail == false then
		Rfa_scroll_rail = ui_mp_postgame_rfa_scroll_piece()
		Rfa_scroll_tab = ui_mp_postgame_rfa_scroll_piece()
	end
	local line_x, line_y = Player_line:get_anchor()
	local white_w, white_h = Player_line.bg_white:get_screen_size()
	local row = 69 + PLAYER_SPACER
	local height = row * RFA_BOARD_ROWS - PLAYER_SPACER
	local bar_x = line_x + white_w + 8
	Rfa_scroll_rail.square:set_property("screen_size", 6, height)
	Rfa_scroll_rail.square:set_color(70, 70, 70)
	Rfa_scroll_rail:set_anchor(bar_x, line_y)
	Rfa_scroll_rail:set_alpha(0.6)
	Rfa_scroll_rail:set_visible(true)
	local tab = height * RFA_BOARD_ROWS / count
	if tab < 14 then
		tab = 14
	end
	local place = (height - tab) * scroll / (count - RFA_BOARD_ROWS)
	Rfa_scroll_tab.square:set_property("screen_size", 6, tab)
	Rfa_scroll_tab.square:set_color(COLOR_HIGHLIGHT_BAR.R, COLOR_HIGHLIGHT_BAR.G, COLOR_HIGHLIGHT_BAR.B)
	Rfa_scroll_tab:set_anchor(bar_x, line_y + place)
	Rfa_scroll_tab:set_alpha(1)
	Rfa_scroll_tab:set_visible(true)
end

function ui_mp_postgame_rfa_layout()
	local count = #Endscore_lines
	local most = count - RFA_BOARD_ROWS
	if most < 0 then
		most = 0
	end
	if Scoreboard and rfa_anarchy_scoreboard ~= nil then
		local up, suicides, scroll = rfa_anarchy_scoreboard()
		Rfa_board_scroll = scroll or 0
	elseif Selected_player ~= nil then
		if Selected_player > Rfa_board_scroll + RFA_BOARD_ROWS then
			Rfa_board_scroll = Selected_player - RFA_BOARD_ROWS
		elseif Selected_player <= Rfa_board_scroll then
			Rfa_board_scroll = Selected_player - 1
		end
	end
	if Rfa_board_scroll > most then
		Rfa_board_scroll = most
	end
	if Rfa_board_scroll < 0 then
		Rfa_board_scroll = 0
	end
	-- (held as the scoreboard, the loader scrolls it: a sound when it moves)
	if Scoreboard and Rfa_board_scroll_heard >= 0 and Rfa_board_scroll ~= Rfa_board_scroll_heard then
		play_ui_sound( "INT_TOGGLE_UD" )
	end
	Rfa_board_scroll_heard = Rfa_board_scroll
	if Rfa_xp_phase then
		ui_mp_postgame_rfa_scrollbar(0, Rfa_board_scroll)	-- (no rows yet: no scrollbar)
	else
		ui_mp_postgame_rfa_scrollbar(count, Rfa_board_scroll)
	end
	local line_x, line_y = Player_line:get_anchor()
	for i, line in ipairs(Endscore_lines) do
		local row = i - Rfa_board_scroll
		line:set_anchor(line_x, line_y + (row - 1) * (69 + PLAYER_SPACER))
		line:set_visible(row >= 1 and row <= RFA_BOARD_ROWS and not Rfa_xp_phase)	-- (none while the match's XP shows first)
	end
end

function ui_mp_postgame_rfa_board_thread()
	local tick = 0
	while true do
		delay(0.1)
		ui_mp_postgame_rfa_layout()	-- (scrolling: quick)
		tick = tick + 1
		if tick >= 5 then
			tick = 0
			ui_mp_postgame_rfa_board()
		end
	end
end

-- RFA-Mod: an Anarchy bot's emblem (mp_badges.xtbl's icons, two of them over a backdrop, in colours of its own),
-- the same for a bot wherever it shows (the lobby's slots, the scoreboard). badge_handle: a badge object.
RFA_BADGE_ICONS = {"ui_badge_icon_volhead", "ui_badge_icon_amruko1", "ui_badge_icon_amruko2", "ui_badge_icon_bio", "ui_badge_icon_bird",
	"ui_badge_icon_edf", "ui_badge_icon_fist", "ui_badge_icon_fiststar", "ui_badge_icon_foot", "ui_badge_icon_globe", "ui_badge_icon_hexstar",
	"ui_badge_icon_miner", "ui_badge_icon_nano", "ui_badge_icon_plasma", "ui_badge_icon_rad", "ui_badge_icon_rfa", "ui_badge_icon_skull",
	"ui_badge_icon_sopot", "ui_badge_icon_sr", "ui_badge_icon_star", "ui_badge_icon_ultor"}
RFA_BADGE_COLORS = {{220, 40, 40}, {40, 120, 230}, {240, 200, 30}, {40, 180, 80}, {235, 235, 235}, {150, 60, 210}, {255, 130, 20},
	{45, 45, 45}, {30, 200, 200}, {200, 90, 140}, {120, 80, 40}, {160, 200, 60}}

function rfa_anarchy_bot_badge(badge_handle, bot_index)
	-- (small whole numbers only: the game's Lua numbers may be single floats)
	local icon_1 = (bot_index * 8 + 3) % #RFA_BADGE_ICONS + 1
	local icon_2 = (bot_index * 13 + 11) % #RFA_BADGE_ICONS + 1
	if icon_2 == icon_1 then
		icon_2 = icon_1 % #RFA_BADGE_ICONS + 1
	end
	local color_1 = (bot_index * 5 + 1) % #RFA_BADGE_COLORS + 1
	local color_2 = (bot_index * 7 + 4) % #RFA_BADGE_COLORS + 1
	if color_2 == color_1 then
		color_2 = color_1 % #RFA_BADGE_COLORS + 1
	end
	local color_3 = (bot_index * 11 + 7) % #RFA_BADGE_COLORS + 1
	while color_3 == color_1 or color_3 == color_2 do
		color_3 = color_3 % #RFA_BADGE_COLORS + 1
	end
	local image_1 = Vdo_base_object:new("badge_icon_1", badge_handle)
	local image_2 = Vdo_base_object:new("badge_icon_2", badge_handle)
	local image_bg = Vdo_base_object:new("badge_icon_bg", badge_handle)
	local level = Vdo_base_object:new("badge_level", badge_handle)
	image_1:set_image(RFA_BADGE_ICONS[icon_1])
	image_2:set_image(RFA_BADGE_ICONS[icon_2])
	local c = RFA_BADGE_COLORS[color_1]
	image_1:set_property("tint", c[1], c[2], c[3])
	c = RFA_BADGE_COLORS[color_2]
	image_2:set_property("tint", c[1], c[2], c[3])
	c = RFA_BADGE_COLORS[color_3]
	image_bg:set_property("tint", c[1], c[2], c[3])
	local bot_level = ""
	if rfa_anarchy_bot_level ~= nil then
		bot_level = "" .. rfa_anarchy_bot_level(bot_index)	-- (its made-up Anarchy level, the same all session)
	end
	level:set_text(bot_level)
end
