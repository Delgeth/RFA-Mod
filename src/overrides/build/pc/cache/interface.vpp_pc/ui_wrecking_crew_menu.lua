local ID_MAPS	= 1
local ID_MODES	= 2
local ID_SCORES	= 3
local ID_LAUNCH	= 4

local MAPS_IDX	= 1
local MODES_IDX	= 2
local SCORES_IDX = 3
local LAUNCH_IDX = 4

local WC_options_data = {
	[MAPS_IDX] = {
		type = TYPE_BUTTON,
		label = "MENU_MP_MAP_SELECT",
		id = ID_MAPS,
	},
	[MODES_IDX] = {
		type = TYPE_TOGGLE,
		label = "MENU_MODE",
		options = {},
		current_value = 1,
		id = ID_MODES,
	},
	[SCORES_IDX] = {
		type = TYPE_BUTTON,
		label = "PLT_MENU_SCOREBOARD",
		id = ID_SCORES,
	},
	[LAUNCH_IDX] = {
		type = TYPE_BUTTON,
		label = "MENU_LAUNCH_GAME",
		id = ID_LAUNCH,
	},
}

local Wc_modes = {}
local Wc_maps = {}

local WC_options_list
local WC_options_hint_bar
local Input_tracker
local Mouse_input_tracker

function ui_wrecking_crew_menu_init()
	
	vint_dataitem_add_subscription("wc_menu_update", "update", "ui_wrecking_crew_menu_update")
	
	vint_dataresponder_request("wc_modes_data_responder", "ui_wc_menu_populate_modes")
	ui_wc_menu_add_rfa_variants()
	WC_options_data[MODES_IDX].options = {}
	for i, mode in pairs(Wc_modes) do
		WC_options_data[MODES_IDX].options[i] = mode.display_name
	end
	
	vint_dataresponder_request("wc_maps_data_responder", "ui_wc_menu_populate_maps")	
--	WC_options_data[MAPS_IDX].options = {}
--	for i, map in pairs(Wc_maps) do
--		WC_options_data[MAPS_IDX].options[i] = map.display_name
--	end
	
	vint_dataresponder_request("wc_current_settings_data_responder", "ui_wc_menu_populate_current_settings")

	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_wrecking_crew_menu_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_wrecking_crew_menu_button_b", 50)
	Input_tracker:add_input("nav_up", "ui_wrecking_crew_menu_nav_up", 50)
	Input_tracker:add_input("nav_down", "ui_wrecking_crew_menu_nav_down", 50)
	Input_tracker:subscribe(true)
	
	-- Set the initial screen title and hints
	local hint_doc_handle
	local ingame = vint_document_find("ui_background_ingame")
	local frontend = vint_document_find("ui_background_video")
	if ingame == 0 then
		hint_doc_handle = frontend
	else
		hint_doc_handle = ingame
	end
	WC_options_hint_bar = Vdo_hint_bar:new("hint_bar", 0, hint_doc_handle)
	
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")
	local hint_data = {back_button, "MENU_BACK"}
	WC_options_hint_bar:set_hints(hint_data)
	if rf4_on_disk_wc_unlocked() then
		WC_options_hint_bar:set_header("MENU_RUIN_MODE")
	else
		WC_options_hint_bar:set_header("MENU_RUIN_MODE_DEMO_HEADER_UC")
	end
	WC_options_hint_bar:set_value("MENU_SETUP_RUIN_MODE_GAME")

	-- Save list
	WC_options_list = Vdo_mega_list:new( "options_list" )
	
	local starting_option = LAUNCH_IDX
	if Global_last_wrecking_crew_option ~= -1 then
		starting_option = Global_last_wrecking_crew_option
	end

	WC_options_list:draw_items(WC_options_data, starting_option, 350)
	
	if is_pc() then
		-- Add mouse supports on the PC version
		Mouse_input_tracker = Vdo_input_tracker:new()
		
		WC_options_hint_bar:add_mouse_input("ui_wrecking_crew_menu", Mouse_input_tracker)
		WC_options_list:add_mouse_input("ui_wrecking_crew_menu", Mouse_input_tracker)
		
		Mouse_input_tracker:subscribe(true)
	end
end

function ui_wrecking_crew_menu_update_map( new_image )
	-- Update the map image
	vint_set_property(vint_object_find("map_image"), "image", new_image)
	local map_image_anim = Vdo_anim_object:new("map_image_anim")
	map_image_anim:play()
end

function ui_wrecking_crew_menu_update_score( high_score, par_score )
	-- Update the map image
	vint_set_property(vint_object_find("score_group"), "visible", high_score ~= -1 and par_score ~= -1)
	vint_set_property(vint_object_find("high_value"), "text_tag", add_commas_to_int(high_score))
	vint_set_property(vint_object_find("par_value"), "text_tag", add_commas_to_int(par_score))
end

function ui_wrecking_crew_menu_cleanup()
	-- Nuke all button subscriptions	
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

function ui_wrecking_crew_menu_nav_up(event, acceleration)
	-- Move highlight up
	WC_options_list:move_cursor(-1)
end

function ui_wrecking_crew_menu_nav_down(event, acceleration)
	-- Move highlight down
	WC_options_list:move_cursor(1)
end

function ui_wrecking_crew_menu_button_a(event, acceleration)

	local selected_id = WC_options_list:get_id()
	
	if selected_id == ID_LAUNCH then
		play_ui_sound( "INT_SELECT" )
		
		Global_last_wrecking_crew_option = WC_options_list:get_selection()
		rf4_wrecking_crew_begin_match()
		
		
	elseif selected_id == ID_MODES then

		local current_mode_selection = WC_options_data[MODES_IDX].current_value
		local current_map_selection = WC_options_data[MAPS_IDX].current_value
	
		if	Wc_modes[current_mode_selection].is_challenge == true and 
				Wc_maps[current_map_selection].is_dlc == false and
				rf4_on_disk_wc_unlocked() == false then
				
			play_ui_sound( "INT_SELECT" )

			ui_wc_menu_open_popup("MENU_RUIN_MODE_LIMITED_DEMO", {"MENU_OK"})
			return
		end

		-- We need to handle the button press directly here
		Global_last_wrecking_crew_option = WC_options_list:get_selection()
		WC_options_list:button_a("ui_wrecking_crew_menu")
		
		current_mode_selection = WC_options_data[MODES_IDX].current_value

		-- This is a setting that requires an immediate refresh when it's set, so check whether we have some other interface open
		if false == WC_options_list:return_state() then
			rf4_wrecking_crew_set_mode(Wc_modes[current_mode_selection].mode_idx) 
			if rfa_ruin_variant ~= nil then
				rfa_ruin_variant(Wc_modes[current_mode_selection].variant or 0)
			end
		end

	elseif selected_id == ID_MAPS then
		play_ui_sound( "INT_SELECT" )
	
		Global_last_wrecking_crew_option = WC_options_list:get_selection()
		rf4_push_ui("ui_mp_map_select")

	elseif selected_id == ID_SCORES then
	
		play_ui_sound( "INT_SELECT" )
	
		if rf4_is_connected_to_internet() then
			if(is_ps3() and not rf4_has_internet_permissions()) then
				ui_wc_menu_open_popup("NETWORK_INCORRECT_PROFILE_PERMISSION", {"MENU_OK"})
			else
				Global_last_wrecking_crew_option = WC_options_list:get_selection()
				rf4_push_ui("ui_mp_leaderboards")
			end
		else
			if(is_ps3()) then
				rf4_show_signin_ui()
			else
				ui_wc_menu_open_popup("NETWORK_LIVE_SIGN_IN_NO_PROMPT", {"MENU_OK"})
			end
		end
	
	end

	--send the settings to code
end

function ui_wrecking_crew_menu_button_b(event, acceleration)
	play_ui_sound( "INT_BACK" )
	--set the screen data to the list data
	--send the settings to code		
	--check if the list is open or closed
	if WC_options_list:return_state() == true then
		--pass off the input to the list
		WC_options_list:button_b()
	else
		if rfa_ruin_variant ~= nil then
			rfa_ruin_variant(0)
		end
		rf4_wrecking_crew_end_wrecking_crew()
		Input_tracker:subscribe(false)
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(false)
		end
	end
	
	Global_last_wrecking_crew_option = -1	
end

function ui_wrecking_crew_menu_mouse_click(event, target_handle)
	-- Quit early if the target handle is invalid
	if target_handle == INVALID_VDO_HANDLE then	
		return
	end
	
	-- First check if the target handle refers to the hint bar
	if target_handle == WC_options_hint_bar.hint_button_hit_boxes[1].handle then
		ui_wrecking_crew_menu_button_b()
	end
	
	local new_index
	local is_list_open = WC_options_list:return_state()
	
	if not is_list_open then
		-- Enter an option if the target_handle is in the Mega_list
		new_index = WC_options_list:get_button_index(target_handle)
		if new_index ~= 0 then
			WC_options_list:set_selection(new_index)
			WC_options_list:move_cursor(0, true, false)
			ui_wrecking_crew_menu_button_a()
		end
		
	else
		-- Confirm the selection in the toggle
		local data = WC_options_list:return_selected_data()
		if data.type == TYPE_TOGGLE then 
			new_index = WC_options_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				WC_options_list.list:set_selection(new_index)
				ui_wrecking_crew_menu_button_a()
				return
			end
		end
	end
end

function ui_wrecking_crew_menu_mouse_move(event, target_handle)
	-- Reset highlights
	WC_options_hint_bar:set_highlight(0)

	-- Do nothing if the target handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- First check if the target handle refers to the hint bar
	if target_handle == WC_options_hint_bar.hint_button_hit_boxes[1].handle then
		WC_options_hint_bar:set_highlight(1)
		return
	end
	
	local new_index
	local is_list_open = WC_options_list:return_state()
	
	if not is_list_open then
		-- Get the button's index in the Mega_list given its handle
		new_index = WC_options_list:get_button_index(target_handle)
		if new_index ~= 0 then
			WC_options_list:set_highlight_index(new_index)
			WC_options_list:set_selection(new_index)
			WC_options_list:move_cursor(0, true)
			return
		end
		
	else
		-- If a button wasn't found in the Mega_list, check the toggle list
		local data = WC_options_list:return_selected_data()
		if data.type == TYPE_TOGGLE then
			new_index = WC_options_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				WC_options_list.list:set_selection(new_index)
				WC_options_list.list:move_cursor(0, true)
			end
		end
	end
end

function ui_wrecking_crew_menu_update(di_h, event_type)
	local map_image = vint_dataitem_get(di_h)
	ui_wrecking_crew_menu_update_map(map_image)
end

function ui_wc_menu_populate_modes(mode_idx, mode_display_name, is_challenge)
	local num_modes = #Wc_modes + 1

	Wc_modes[num_modes] = {}
	Wc_modes[num_modes].mode_idx = mode_idx
	Wc_modes[num_modes].display_name = mode_display_name
	Wc_modes[num_modes].is_challenge = is_challenge
end

-- RFA-Mod: RFG's Wrecking Crew modes, played on Total Chaos (mode 0) with the loader's rules (rfa_ruin_variant):
-- Walker (the map's exos come, a longer round) and Rampage (ten score targets, each one reached adds time).
function ui_wc_menu_add_rfa_variants()
	if rfa_ruin_variant == nil then
		return
	end
	local chaos = nil
	for i, mode in pairs(Wc_modes) do
		if mode.mode_idx == 0 then
			chaos = mode
			break
		end
	end
	if chaos == nil then
		return
	end
	local variants = { { 1, "WALKER" }, { 2, "RAMPAGE" } }
	for i, v in pairs(variants) do
		local num_modes = #Wc_modes + 1
		Wc_modes[num_modes] = {}
		Wc_modes[num_modes].mode_idx = 0
		Wc_modes[num_modes].variant = v[1]
		Wc_modes[num_modes].display_name = v[2]
		Wc_modes[num_modes].is_challenge = chaos.is_challenge
	end
end

function ui_wc_menu_populate_maps(map_idx, map_display_name, is_dlc)
	local num_maps = #Wc_maps + 1

	Wc_maps[num_maps] = {}
	Wc_maps[num_maps].map_idx = map_idx
	Wc_maps[num_maps].display_name = map_display_name
	Wc_maps[num_maps].is_dlc = is_dlc
end

function ui_wc_menu_populate_current_settings(current_mode_idx, current_map_idx)

	local current_variant = 0
	if rfa_ruin_variant ~= nil then
		current_variant = rfa_ruin_variant()
	end
	for i, mode in pairs(Wc_modes) do
		if current_mode_idx == mode.mode_idx and (mode.variant or 0) == current_variant then
			WC_options_data[MODES_IDX].current_value = i
			break
		end
	end
	
	local map_name = ""
	for i, map in pairs(Wc_maps) do
		if current_map_idx == map.map_idx then
			WC_options_data[MAPS_IDX].current_value = i
			map_name = map.display_name
			break
		end
	end
	
	local par_score, high_score
	par_score, high_score = rf4_wrecking_crew_get_current_map_scores(current_map_idx)
	ui_wrecking_crew_menu_update_score(high_score, par_score)

	local map_name_obj = Vdo_base_object:new("map_value")
	map_name_obj:set_text( map_name )
end

function ui_wc_menu_open_popup(msg, options)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end

	Input_tracker:subscribe(false)
	rf4_popup_create(msg, "ui_wc_menu_close_popup", options)
end

function ui_wc_menu_close_popup()
	Input_tracker:subscribe(true)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(true)
	end
end
