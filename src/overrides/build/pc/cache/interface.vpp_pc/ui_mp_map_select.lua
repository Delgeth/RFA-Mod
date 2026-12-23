local Data = {}

local Anims = {}

local Input_tracker
local Mouse_input_tracker
local List
local Hint_bar
local Wave_table
local Waves_completed = {}
local Map_text
local Map_type

local Tween_done = true

local Current_idx = 0

function ui_mp_map_select_init()

	Current_idx = 1

	-- Subscribe to the button presses we need
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_mp_map_select_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_mp_map_select_button_b", 50)
	Input_tracker:add_input("nav_up", "ui_mp_map_select_nav_up", 50)
	Input_tracker:add_input("nav_down", "ui_mp_map_select_nav_down", 50)
	Input_tracker:subscribe(true)

	-- Initialize the list object
	List = Vdo_mega_list:new("list")

	-- Set the title and hints
	local hint_doc_handle
	local ingame = vint_document_find("ui_background_ingame")
	local frontend = vint_document_find("ui_background_video")
	if ingame == 0 then
		hint_doc_handle = frontend
	else
		hint_doc_handle = ingame
	end
	Hint_bar = Vdo_hint_bar:new("hint_bar",0,hint_doc_handle)
	
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")
	local hint_data = {back_button, "MENU_BACK"}
	Hint_bar:set_hints(hint_data)
	
	if rf4_wrecking_crew_is_initialized() then
		if rf4_on_disk_wc_unlocked() then
			Hint_bar:set_header("MENU_MP_MAP_SELECT_UC")
		else
			Hint_bar:set_header("MENU_MP_MAP_SELECT_DEMO_UC")
		end
		Hint_bar:set_value("MENU_MP_MAP_SELECT_SELECT")     

	elseif ui_mp_map_select_rfa_anarchy() then
		Hint_bar:set_header("MENU_MP_MAP_SELECT_UC")	-- RFA-Mod: Anarchy picks a map, not a mission
		Hint_bar:set_value("MENU_MP_MAP_SELECT_SELECT")
	else
		Hint_bar:set_header("MENU_MP_MISSION_SELECT_UC")
		Hint_bar:set_value("MENU_MP_MISSION_SELECT_SELECT")		
	end

	vint_dataitem_add_subscription("map_select_current_map_di", "update", "ui_mp_map_select_update_current_map")
	
	vint_dataresponder_request("map_select_map_infos_dr", "ui_mp_map_select_populate")
	
	Waves_completed = {}

	Map_text = Vdo_base_object:new("map_text") 
	if multi_in_a_lobby() then
		Map_text:set_visible(true)
	else
		Map_text:set_visible(false)
	end
	
	Map_type = Vdo_base_object:new("map_type_group") 
	if multi_in_a_lobby() then
		Map_type:set_visible(true)
	else
		Map_type:set_visible(false)
	end
	
	Wave_table = Vdo_mp_wave_table:new("wave_table")
	Wave_table:set_visible( multi_in_a_lobby() and not ui_mp_map_select_rfa_anarchy() )	-- RFA-Mod: Anarchy has no waves

	local current_map_data_idx = 1
	if rf4_wrecking_crew_is_initialized() then
		local current_map_idx = rf4_wrecking_crew_get_current_map_idx()
		for idx, map_info in pairs(Data) do
			if map_info.map_idx == current_map_idx then
				current_map_data_idx = idx
				Current_idx = current_map_data_idx
				break
			end
		end
		
		rf4_map_select_set_wc_map_index( Data[current_map_data_idx].map_idx )
		ui_mp_map_select_update_score(Data[current_map_data_idx].high_score, Data[current_map_data_idx].par_score)

	elseif mp_is_multiplayer() then
		local current_map_filename = rf4_mp_lobby_get_current_basic_settings()
		for idx, map_info in pairs(Data) do
			if map_info.map_filename == current_map_filename then
				current_map_data_idx = idx
				Current_idx = current_map_data_idx
				break
			end
		end
		
		rf4_map_select_set_mp_map_filename( Data[current_map_data_idx].map_filename )
		Map_text:set_text( Data[current_map_data_idx].map_description )
		ui_mp_map_select_update_waves( Data[current_map_data_idx].map_filename )
		ui_mp_map_select_update_mode_type( Data[current_map_data_idx].is_defend_objective, Data[current_map_data_idx].map_filename )
	end
	
	local max_rows = 9
	if rf4_wrecking_crew_is_initialized() then
		max_rows = 6
	end
	
	-- Draw the list for the first time
	List:draw_items(Data, current_map_data_idx, 450, max_rows)
	
	if is_pc() then
		Mouse_input_tracker = Vdo_input_tracker:new()
		Hint_bar:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		List:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		Mouse_input_tracker:subscribe(true)
	end

	Anims.list_in = Vdo_anim_object:new("gameplay_anim")
	Anims.list_in:play()

	Anims.list_out = Vdo_anim_object:new("gameplay_out_anim")
	Anims.list_out:stop()
	
	--====================================================================================
	-- Techno background stuff
	--====================================================================================
	local tech_module = Vdo_tech_module:new("tech_module")
	tech_module:module_animate_in()
	
	local tech_meter = Vdo_tech_meter:new("tech_meter")
	tech_meter:meter_animate_in()
	
	local score_group = Vdo_base_object:new("score_group")
	if rf4_wrecking_crew_is_initialized() then
		score_group:set_visible(true)
	else
		-- RFA-Mod: in a lobby it shows the Infestation level's games and waves played
		ui_mp_map_select_update_level_stats( Data[current_map_data_idx] and Data[current_map_data_idx].map_filename )
	end

end

function ui_mp_map_select_cleanup()
	-- Nuke all button subscriptions	
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

RFA_ANARCHY_RUIN_MAPS = {anarchy_ruin01 = true, anarchy_ruin03 = true, anarchy_ruin06 = true, anarchy_ruin07 = true, anarchy_ruin08 = true}

function ui_mp_map_select_populate(map_idx, map_display_name, image_name, is_dlc, is_locked, is_on_disc_dlc, map_filename, map_description, high_score, par_score, is_defend_objective)
	-- RFA-Mod: Anarchy's Ruin maps (anarchy_<map>, made by the editor) are Anarchy's only (by name: the game's Lua has
	-- no string library)
	if RFA_ANARCHY_RUIN_MAPS[map_filename] and not ui_mp_map_select_rfa_anarchy() then
		return
	end
	local num_maps = #Data + 1

	Data[num_maps] = {}
	Data[num_maps].type = TYPE_BUTTON
	
	Data[num_maps].label = map_display_name

	Data[num_maps].map_idx = map_idx
	Data[num_maps].is_dlc = is_dlc
	Data[num_maps].is_locked = is_locked
	Data[num_maps].is_on_disc_dlc = is_on_disc_dlc
	Data[num_maps].image_name = image_name
	Data[num_maps].map_filename = map_filename
	Data[num_maps].map_description = map_description
	Data[num_maps].high_score = high_score
	Data[num_maps].par_score = par_score
	Data[num_maps].is_defend_objective = is_defend_objective
	if ui_mp_map_select_rfa_anarchy() then
		-- RFA-Mod: in Anarchy every map is open, and each says what the mode is (Guerrilla's words for it)
		Data[num_maps].is_locked = false
		Data[num_maps].map_description = "ANARCHY: A free-for-all festival of destruction. The player with the most kills wins. Self-inflicted deaths subtract from your score."
	end
end

function ui_mp_map_select_update_current_map(di_h, event_type)
	local map_image = vint_dataitem_get(di_h)
	ui_mp_map_select_set_image(map_image)
end

function ui_mp_map_select_return_values()

end

-- RFA-Mod: Anarchy (the loader's rfa_anarchy) has no waves: no waves table, no games and waves played, and the mode
-- shown as Anarchy.
function ui_mp_map_select_rfa_anarchy()
	return rfa_anarchy ~= nil and rfa_anarchy() == 1
end

function ui_mp_map_select_update_waves( map_filename )
	if ui_mp_map_select_rfa_anarchy() then
		Wave_table:set_visible(false)
		return
	end
	
	Waves_completed = {}
	vint_dataresponder_request("map_select_waves_completed_responder", "ui_mp_map_select_populate_waves_completed")
	-- RFA-Mod: an Extermination level has as many waves as it has waves with hives
	local wave_cap = 0
	if rfa_extermination_wave_count ~= nil and map_filename ~= nil then
		wave_cap = rfa_extermination_wave_count(map_filename) or 0
		if wave_cap > 0 and wave_cap < #Waves_completed then
			local capped = {}
			for i = 1, wave_cap do
				capped[i] = Waves_completed[i]
			end
			Waves_completed = capped
		end
	end
	Wave_table:draw_items(false, false, false)
	Wave_table:set_items( Waves_completed )
	if wave_cap > 0 and Wave_table.wave_data ~= nil then
		-- (the chips past its waves hidden: the table always draws 30)
		for i = wave_cap + 1, Wave_table.wave_data.num_chips do
			Wave_table.wave_data.chips[i]:set_property("visible", false)
		end
	end
	ui_mp_map_select_update_level_stats( map_filename )
	
end

function ui_mp_map_select_populate_waves_completed(wave_completed)
	Waves_completed[#Waves_completed + 1] = wave_completed
end

-- RFA-Mod: the Infestation level's games played and waves played (the game keeps them for its own maps and RFA-Mod
-- for custom levels; rfa_infestation_level_stats gives either), in the score group Ruin uses for its scores, moved under
-- the map's description.
function ui_mp_map_select_update_level_stats( map_filename )
	local score_group = vint_object_find("score_group")
	if rf4_wrecking_crew_is_initialized() then
		return
	end
	if map_filename == nil or rfa_infestation_level_stats == nil or not mp_is_multiplayer() or ui_mp_map_select_rfa_anarchy() then
		vint_set_property(score_group, "visible", false)
		return
	end
	local games, waves = rfa_infestation_level_stats(map_filename)
	-- Ruin has the group where Infestation's map list is: under the map's description, on the right, instead (its
	-- first label lined up with the description, 20 below its text)
	local text_h = vint_object_find("map_text")
	local text_x, text_y = vint_get_property(text_h, "anchor")
	local text_w, text_h_size = vint_get_property(text_h, "screen_size")
	local label_x, label_y = vint_get_property(vint_object_find("high_label"), "anchor")
	vint_set_property(score_group, "anchor", text_x - label_x, text_y + text_h_size + 20 - label_y)
	vint_set_property(score_group, "visible", true)
	vint_set_property(vint_object_find("high_label"), "text_tag", "GAMES PLAYED")
	vint_set_property(vint_object_find("high_value"), "text_tag", add_commas_to_int(games))
	vint_set_property(vint_object_find("par_label"), "text_tag", "WAVES PLAYED")
	vint_set_property(vint_object_find("par_value"), "text_tag", add_commas_to_int(waves))
end

function ui_mp_map_select_update_score( high_score, par_score )
	-- Update the map image
	vint_set_property(vint_object_find("score_group"), "visible", high_score ~= -1 and par_score ~= -1)
	vint_set_property(vint_object_find("high_value"), "text_tag", add_commas_to_int(high_score))
	vint_set_property(vint_object_find("par_value"), "text_tag", add_commas_to_int(par_score))
end

function ui_mp_map_select_update_mode_type( is_defend_objective, map_filename )
	if ui_mp_map_select_rfa_anarchy() then
		-- RFA-Mod: Anarchy, whatever the level's Infestation objective
		vint_set_property(vint_object_find("type_icon"), "image", "map_icon_skull" )
		vint_set_property(vint_object_find("type_icon"), "tint", 230,0,0 )
		vint_set_property(vint_object_find("type_label"), "text_tag", "ANARCHY" )
		return
	end
	if rfa_is_extermination_level and rfa_is_extermination_level(map_filename) then
		-- RFA-Mod: Extermination, destroy all hives to pass each wave.
		vint_set_property(vint_object_find("type_icon"), "image", "map_icon_destroy" )
		vint_set_property(vint_object_find("type_icon"), "tint", 200,100,0 )
		vint_set_property(vint_object_find("type_label"), "text_tag", "MP_ICON_EXTERMINATE_SHORT" )
	elseif is_defend_objective then
		vint_set_property(vint_object_find("type_icon"), "image", "map_icon_defend" )
		vint_set_property(vint_object_find("type_icon"), "tint", 100,200,100 )
		vint_set_property(vint_object_find("type_label"), "text_tag", "MP_ICON_DEFEND_SHORT" )
	else
		vint_set_property(vint_object_find("type_icon"), "image", "map_icon_skull" )
		vint_set_property(vint_object_find("type_icon"), "tint", 230,0,0 )
		vint_set_property(vint_object_find("type_label"), "text_tag", "MP_ICON_SURVIVE_SHORT" )
	end
	-- RFA-Mod: a level's own mode icon (the Infestation builder's Mode icon: its row's RFA_Icon).
	if rfa_level_icon then
		local own_icon = rfa_level_icon(map_filename)
		if own_icon ~= nil and own_icon ~= "" then
			vint_set_property(vint_object_find("type_icon"), "image", own_icon )
		end
	end
end

function ui_mp_map_select_nav_up(event, acceleration)
	-- Move highlight up
	List:move_cursor(-1)
	local current_idx = List:get_selection()
	if current_idx ~= Current_idx then
		Current_idx = current_idx
		if rf4_wrecking_crew_is_initialized() then
			rf4_map_select_set_wc_map_index( Data[current_idx].map_idx )
			ui_mp_map_select_update_score(Data[current_idx].high_score, Data[current_idx].par_score)
		elseif mp_is_multiplayer() then
			rf4_map_select_set_mp_map_filename( Data[current_idx].map_filename )
			Map_text:set_text( Data[current_idx].map_description )
			ui_mp_map_select_update_waves( Data[current_idx].map_filename )
			ui_mp_map_select_update_mode_type( Data[current_idx].is_defend_objective, Data[current_idx].map_filename )
		end
		ui_mp_map_select_set_image("")
	end
	
	if Mouse_input_tracker ~= nil then
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

function ui_mp_map_select_nav_down(event, acceleration)
	-- Move highlight down
	List:move_cursor(1)
	local current_idx = List:get_selection()
	if current_idx ~= Current_idx then
		Current_idx = current_idx
		if rf4_wrecking_crew_is_initialized() then
			rf4_map_select_set_wc_map_index( Data[current_idx].map_idx )
			ui_mp_map_select_update_score(Data[current_idx].high_score, Data[current_idx].par_score)
		elseif mp_is_multiplayer() then
			rf4_map_select_set_mp_map_filename( Data[current_idx].map_filename )
			Map_text:set_text( Data[current_idx].map_description )
			ui_mp_map_select_update_waves( Data[current_idx].map_filename )
			ui_mp_map_select_update_mode_type( Data[current_idx].is_defend_objective, Data[current_idx].map_filename )
		end
		ui_mp_map_select_set_image("")
	end
	
	if Mouse_input_tracker ~= nil then
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

function ui_mp_map_select_button_a(event, acceleration)
	if Tween_done == true then
		play_ui_sound( "INT_SELECT" )
	
		local current_idx = List:get_selection()
		if not Data[current_idx].is_locked then

			if rf4_wrecking_crew_is_initialized() then			
				if rf4_on_disk_wc_unlocked() == false and Data[current_idx].is_on_disc_dlc then
					rf4_popup_create("MENU_RUIN_MODE_LIMITED_DEMO", "", {"MENU_OK"})
				else
					rf4_wrecking_crew_set_map( Data[current_idx].map_idx )
					rf4_pop_ui()
				end

			elseif mp_is_multiplayer() then
				rf4_mp_lobby_set_current_infestation_level(Data[current_idx].map_filename)
				rf4_pop_ui()
			end
			
		else
			if rf4_wrecking_crew_is_initialized() then
			
				if rf4_on_disk_wc_unlocked() == false and Data[current_idx].is_on_disc_dlc then
					rf4_popup_create("MENU_RUIN_MODE_LIMITED_DEMO", "", {"MENU_OK"})
				else
					rf4_popup_create("MENU_RUIN_GET_PAR_ON_MAP", "", {"MENU_OK"})
				end				
		
			elseif mp_is_multiplayer() then
				rf4_popup_create("MENU_MP_LEVEL_LOCKED", "", {"MENU_OK"})
			end
		end
	end
end

function ui_mp_map_select_button_b(event, acceleration)
	if Tween_done == true then
		play_ui_sound( "INT_BACK" )

		--back up a screen
		Anims.list_in:stop()
		Anims.list_out:play()
		Anims.list_out_tween = Vdo_tween_object:new("list_alpha_twn_2")
		Anims.list_out_tween:set_property("end_event", "ui_mp_map_select_anim_done")
		Tween_done = false
	end
end

function ui_mp_map_select_set_image( new_image )
	local image = Vdo_base_object:new("map_image")
	image:set_visible(new_image ~= "")
	image:set_image(new_image)
end

function ui_mp_map_select_mouse_click(event, target_handle)
	-- First check if the target_handle refers to the Hint_bar
	if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		ui_mp_map_select_button_b(event, 0)
		return
	end
	
	local new_index
	local is_list_open = List:return_state()
	
	if not is_list_open then
		-- Enter an option if the target_handle is in the Mega_list
		new_index = List:get_button_index(target_handle)
		if new_index ~= 0 then
			List:set_selection(new_index)
			List:move_cursor(0, true, false)
			ui_mp_map_select_button_a(event, 0)
		end
		
	else
		--Confirm the selection in the toggle or change in the slider
		local data = List:return_selected_data()
		if data.type == TYPE_TOGGLE then 
			new_index = List.list:get_button_index(target_handle)
			if new_index ~= 0 then
				List.list:set_selection(new_index)
				ui_mp_map_select_button_a(event, 0)
				return
			end
		end
	end
end

function ui_mp_map_select_mouse_move(event, target_handle)
	-- Reset all highlights
	Hint_bar:set_highlight(0)
	
	-- Do nothing if the target_handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end

	-- First check if the target_handle refers to the Hint_bar
	if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		Hint_bar:set_highlight(1)
		return
	end
	
	local new_index
	local is_list_open = List:return_state()
	
	if not is_list_open then
		-- Get the button's index in the Mega_list given its handle
		new_index = List:get_button_index(target_handle)
		if new_index ~= 0 then
			List:set_highlight_index(new_index)
			List:set_selection(new_index)
			List:move_cursor(0, true)
			if new_index ~= Current_idx then
				Current_idx = new_index
				if rf4_wrecking_crew_is_initialized() then
					rf4_map_select_set_wc_map_index( Data[new_index].map_idx )
					ui_mp_map_select_update_score(Data[new_index].high_score, Data[new_index].par_score)
				elseif mp_is_multiplayer() then
					rf4_map_select_set_mp_map_filename( Data[new_index].map_filename )
					Map_text:set_text( Data[new_index].map_description )
					ui_mp_map_select_update_waves( Data[new_index].map_filename )
					ui_mp_map_select_update_mode_type( Data[new_index].is_defend_objective, Data[new_index].map_filename )
				end
				ui_mp_map_select_set_image("")
			end
			return
		end
		
	else
		-- If a button wasn't found in the Mega_list, check the toggle list
		local data = List:return_selected_data()
		if data.type == TYPE_TOGGLE then
			new_index = List.list:get_button_index(target_handle)
			if new_index ~= 0 then
				List.list:set_selection(new_index)
				List.list:move_cursor(0, true)
			end
		end
	end
end

function ui_mp_map_select_mouse_drag(event, target_handle, mouse_x, mouse_y)
	if target_handle == List.scrollbar:get_scroll_tab_handle() then
		local new_start_index = List.scrollbar:drag_scroll_tab(mouse_y, List.num_buttons - List.max_buttons + 1)
		List:scroll_list(0, new_start_index)
	end
end

function ui_mp_map_select_mouse_drag_release(event, target_handle, mouse_x, mouse_y)
	if target_handle == List.scrollbar:get_scroll_tab_handle() then
		local start_index = List:return_window_index()
		List.scrollbar:release_scroll_tab(start_index, List.num_buttons - List.max_buttons + 1)
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

function ui_mp_map_select_mouse_scroll(event, target_handle, mouse_x, mouse_y, scroll_lines)
	if scroll_lines ~= 0 then
		List:scroll_list(scroll_lines * -1)
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

function ui_mp_map_select_anim_done(tween_h, event_name)
	--Tween_done = true
	rf4_pop_ui()
end
