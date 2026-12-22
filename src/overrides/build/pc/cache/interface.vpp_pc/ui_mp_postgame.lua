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

local function ui_mp_postgame_match_over()
	return Extermination_won or rf4_mp_lobby_get_infestation_current_wave() >= 30
end

function ui_mp_postgame_init()
	Extermination = rfa_is_extermination_level ~= nil and rfa_is_extermination_level() == true
	Extermination_won = Extermination and rfa_extermination_won ~= nil and rfa_extermination_won() == true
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

	Input_tracker:subscribe(true)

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
	
	-- Add in mouse input tracking for the PC and initialize screen for PC
	if is_pc() then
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
	ui_mp_postgame_move_highlight(1)
	
	-- animations
	local start_anim = Vdo_anim_object:new("start_anim")
	start_anim:play()
	
	local ring_anim = Vdo_anim_object:new( "ring_anim" )
	ring_anim:play()
end

function ui_mp_postgame_cleanup()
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
	map_name_text:set_text(map)
	map_name_text_glow:set_text(map)
	mission_status_text:set_text(status)
	if Extermination and rfa_extermination_hives_destroyed ~= nil and rfa_extermination_hive_target ~= nil then
		-- RFA-Mod: Extermination's count, the match's hives destroyed of all
		mission_status_text:set_text("HIVES DESTROYED  " .. rfa_extermination_hives_destroyed() .. " / " .. rfa_extermination_hive_target())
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
	-- Open a gamercard for the player selected
	if not mp_is_syslink() or is_pc() then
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
end

function ui_mp_postgame_nav_down()
	Selected_player = wrap_index(Selected_player, 1, Players_added)
	ui_mp_postgame_move_highlight(Selected_player)
end

function ui_mp_postgame_move_highlight(Selected_player)
	-- unselect all entries, then finally highlight the real entry
	for i = 1, Players_added do
		Endscore_lines[i]:highlight_off()
	end
	
	if not mp_is_syslink() or is_pc() then
		Endscore_lines[Selected_player]:highlight_on()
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
			play_ui_sound( "INT_TOGGLE_UD" )
			Selected_player = idx
			ui_mp_postgame_move_highlight(idx)
			return
		end
	end
end