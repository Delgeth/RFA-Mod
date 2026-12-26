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

-- RFA-Mod: this screen is also Anarchy's CAMOS (the lobby's CAMOS opens it after rfa_anarchy_camo_screen(true)), camos
-- being bought and equipped per weapon: first the weapons, each with the camo it shows; a weapon selected, NONE and a
-- line per section (CLASSIC, PATTERNS, ...), each a dropdown (the game's own, as the lobby's options have) of its camos
-- with their prices, OWNED or EQUIPPED, the line showing the camo equipped from it. Beside the picture is what's
-- highlighted. The picture is the weapon's model with the highlighted camo (the dropdown's, while one is open),
-- turning (left / right turn it by hand; it turns by itself again a few seconds after). Picking a camo buys it for that
-- weapon (if the salvage is there) and equips it, or equips one owned; BACK shuts an open dropdown, goes from a
-- weapon's camos to the weapons, and from the weapons to the lobby. (The
-- loader's rfa_anarchy_camo_weapon, _info, _buy_for, _equip_for and _view.)
local Rfa_camos = false
local Rfa_reticles = false	-- (RFA-Mod: CUSTOMIZATION's RETICLES: the HUD's crosshair styles with previews, and its colour)
local Rfa_ret_thread = INVALID_THREAD_HANDLE
local Rfa_camo_weapon = 0	-- (the weapon whose camos are listed; 0: the weapons are)
local Rfa_camo_weapon_line = 1	-- (the weapons' line to go back to)
local Rfa_turned_at = -100	-- (when the gun was last turned by hand, the spin's own clock)
local Rfa_clock = 0
local Rfa_spin_thread = INVALID_THREAD_HANDLE	-- (the highlighted camo's gun turning in the picture's place)
local Rfa_spin_frame = 0

function ui_mp_map_select_init()

	Current_idx = 1
	local reticle_screen = _GetAnyGlobalSilent("rfa_reticle_screen")	-- RFA-Mod
	Rfa_reticles = reticle_screen ~= nil and reticle_screen() and _GetAnyGlobalSilent("rfa_reticle_style") ~= nil
	if Rfa_reticles then
		ui_mp_map_select_rfa_ret_init()
		return
	end
	Rfa_camos = rfa_anarchy_camo_screen ~= nil and rfa_anarchy_camo_screen() and rfa_anarchy_camo_info ~= nil	-- RFA-Mod
	if Rfa_camos then
		ui_mp_map_select_rfa_camos_init()
		return
	end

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
	elseif ui_mp_map_select_rfa_anarchy() then
		max_rows = 8	-- RFA-Mod: Anarchy's list starts under the bigger map picture (its top row was half under it)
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
	ui_mp_map_select_rfa_vote_keeper_stop()	-- RFA-Mod
	if Rfa_spin_thread ~= INVALID_THREAD_HANDLE then	-- RFA-Mod
		thread_kill(Rfa_spin_thread)
		Rfa_spin_thread = INVALID_THREAD_HANDLE
	end
	if Rfa_ret_thread ~= INVALID_THREAD_HANDLE then	-- RFA-Mod
		thread_kill(Rfa_ret_thread)
		Rfa_ret_thread = INVALID_THREAD_HANDLE
	end
	if (Rfa_camos or Rfa_reticles) and Mouse_input_tracker ~= nil then	-- RFA-Mod
		Mouse_input_tracker:remove_all()
	end
	-- Nuke all button subscriptions	
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

RFA_ANARCHY_RUIN_MAPS = {anarchy_ruin01 = true, anarchy_ruin03 = true, anarchy_ruin06 = true, anarchy_ruin07 = true, anarchy_ruin08 = true}

function ui_mp_map_select_populate(map_idx, map_display_name, image_name, is_dlc, is_locked, is_on_disc_dlc, map_filename, map_description, high_score, par_score, is_defend_objective)
	-- RFA-Mod: the Ruin maps made into Anarchy maps (anarchy_<map>, made by the editor) aren't listed (by name: the game's Lua has
	-- no string library)
	if RFA_ANARCHY_RUIN_MAPS[map_filename] then	-- (taken out of Anarchy too, 2026-12-23)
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
		Data[num_maps].map_description = ui_mp_map_select_rfa_description()
	end
end

-- RFA-Mod: the GAME MODE's description for the maps' (the lobby's mode, the loader's rfa_anarchy_team: 0 Anarchy, 1 Team
-- Anarchy, 2 Damage Control, 3 Capture the Flag), in Guerrilla's words where it had them.
RFA_MODE_MAP_DESCRIPTIONS = {
	[0] = "ANARCHY: A free-for-all festival of destruction. The player with the most kills wins. Self-inflicted deaths subtract from your score.",
	[1] = "TEAM ANARCHY: Red Faction against the Cultists. Every kill counts for your team, and the team with the most kills wins. Self-inflicted deaths subtract from your team's score.",
	[2] = "DAMAGE CONTROL: Capture and hold the control points. Every point your team holds adds to its score over time; the team with the highest score wins.",
	[3] = "CAPTURE THE FLAG: Steal the enemy flag from their base and carry it to your own while your flag is safe at home. The team with the most captures wins.",
}
RFA_MODE_MAP_LOOKS = {
	[0] = {"ANARCHY", "map_icon_skull", 230, 0, 0},
	[1] = {"TEAM ANARCHY", "map_icon_kill", 230, 60, 40},
	[2] = {"DAMAGE CONTROL", "map_icon_defend", 100, 200, 100},
	[3] = {"CAPTURE THE FLAG", "map_icon_waypoint", 255, 200, 60},
}
function ui_mp_map_select_rfa_mode()
	local team = _GetAnyGlobalSilent("rfa_anarchy_team")
	local mode = 0
	if team ~= nil then
		mode = team() or 0
	end
	if RFA_MODE_MAP_DESCRIPTIONS[mode] == nil then
		mode = 0
	end
	return mode
end
function ui_mp_map_select_rfa_description()
	return RFA_MODE_MAP_DESCRIPTIONS[ui_mp_map_select_rfa_mode()]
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
		-- RFA-Mod: the GAME MODE, whatever the level's Infestation objective: its name and its icon (the HUD counter's)
		local looks = RFA_MODE_MAP_LOOKS[ui_mp_map_select_rfa_mode()] or RFA_MODE_MAP_LOOKS[0]
		vint_set_property(vint_object_find("type_icon"), "image", looks[2] )
		vint_set_property(vint_object_find("type_icon"), "tint", looks[3], looks[4], looks[5] )
		vint_set_property(vint_object_find("type_label"), "text_tag", looks[1] )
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
	if Rfa_reticles then	-- RFA-Mod
		ui_mp_map_select_rfa_ret_move(-1)
		return
	end
	if Rfa_camos then	-- RFA-Mod
		ui_mp_map_select_rfa_camos_move(-1)
		return
	end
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
	if Rfa_reticles then	-- RFA-Mod
		ui_mp_map_select_rfa_ret_move(1)
		return
	end
	if Rfa_camos then	-- RFA-Mod
		ui_mp_map_select_rfa_camos_move(1)
		return
	end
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
	if Rfa_reticles then	-- RFA-Mod
		if Tween_done == true then
			ui_mp_map_select_rfa_ret_select()
		end
		return
	end
	if Rfa_camos then	-- RFA-Mod
		if Tween_done == true then
			ui_mp_map_select_rfa_camos_select()
		end
		return
	end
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
	if Rfa_reticles and Tween_done == true and List:return_state() then	-- RFA-Mod: the colours' dropdown shut, nothing changed
		List:button_b()
		ui_mp_map_select_rfa_ret_text()
		return
	end
	if Rfa_camos and Tween_done == true and List:return_state() then	-- RFA-Mod: an open dropdown shut, nothing changed
		List:button_b()
		ui_mp_map_select_rfa_camos_values()
		ui_mp_map_select_rfa_camos_text()
		return
	end
	if Rfa_camos and Rfa_camo_weapon > 0 and Tween_done == true then	-- RFA-Mod: a weapon's camos: back to the weapons
		play_ui_sound( "INT_BACK" )
		Rfa_camo_weapon = 0
		ui_mp_map_select_rfa_camos_draw(Rfa_camo_weapon_line)
		return
	end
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
			if Rfa_camos then	-- RFA-Mod
				ui_mp_map_select_rfa_camos_text()
				return
			end
			if Rfa_reticles then	-- RFA-Mod
				ui_mp_map_select_rfa_ret_text()
				return
			end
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

-- ---- RFA-Mod: Anarchy's CAMOS ----
function ui_mp_map_select_rfa_camos_list()
	local list = {}
	if Rfa_camo_weapon == 0 then
		local name, equipped, weapons = rfa_anarchy_camo_weapon(1)
		for weapon = 1, weapons do
			name, equipped = rfa_anarchy_camo_weapon(weapon)
			list[#list + 1] = { type = TYPE_BUTTON, label = name, options = { equipped }, current_value = 1, weapon = weapon }
		end
		return list
	end
	-- a weapon: NONE, then each section a dropdown (the game's toggle list) of its camos, each with its price, OWNED or
	-- EQUIPPED; the section's line shows the camo equipped from it, or how many of it are owned
	local name, section, price, owned, equipped, count = rfa_anarchy_camo_info(Rfa_camo_weapon, 0)
	local state = ""
	if equipped then
		state = "EQUIPPED"
	end
	list[1] = { type = TYPE_BUTTON, label = name, options = { state }, current_value = 1, camo = 0 }
	local line = nil
	for camo = 1, count do
		local animated, level
		name, section, price, owned, equipped, count, animated, level = rfa_anarchy_camo_info(Rfa_camo_weapon, camo)
		if line == nil or line.label ~= section then
			line = { type = TYPE_TOGGLE, label = section, options = {}, current_value = 1, camos = {}, owned = 0, equipped = "" }
			list[#list + 1] = line
		end
		state = add_commas_to_int(price) .. " SALVAGE"
		if level ~= nil and level > 0 then	-- (a level camo: not sold, every weapon's from that Anarchy level)
			state = "LEVEL " .. level
		end
		if equipped then
			state = "EQUIPPED"
			line.equipped = name
			line.current_value = #line.camos + 1
		elseif owned then
			state = "OWNED"
		end
		if owned then
			line.owned = line.owned + 1
		end
		line.camos[#line.camos + 1] = camo
		line.options[#line.options + 1] = name .. "   " .. state
	end
	for i, item in ipairs(list) do
		if item.camos ~= nil then
			if item.equipped ~= "" then
				item.value = item.equipped
			else
				item.value = item.owned .. " / " .. #item.camos .. " OWNED"
			end
		end
	end
	return list
end

-- The sections' lines show the camo equipped from them, or how many are owned (not a dropdown's first choice).
function ui_mp_map_select_rfa_camos_values()
	if List.buttons == nil then
		return
	end
	for i, item in ipairs(Data) do
		if item.value ~= nil and List.buttons[i] ~= nil then
			List.buttons[i]:set_value(item.value)
		end
	end
end

-- The list drawn (again), the line given highlighted (nil: the camo equipped, in a weapon's list).
function ui_mp_map_select_rfa_camos_draw(selection)
	Data = ui_mp_map_select_rfa_camos_list()
	if selection == nil then
		selection = 1
		for i, item in ipairs(Data) do
			if item.equipped ~= nil and item.equipped ~= "" then
				selection = i
			end
		end
	end
	List:draw_items(Data, selection, 450, 8)	-- (8 rows: at 9 its top row met ROTATE under the picture)
	ui_mp_map_select_rfa_camos_values()
	if Mouse_input_tracker ~= nil then	-- (the old lines' inputs taken away: vint has only so many)
		Mouse_input_tracker:remove_all()
		Hint_bar:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		List:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		Mouse_input_tracker:subscribe(true)
	end
	if Rfa_camo_weapon == 0 then
		Hint_bar:set_header("CAMOS")
	else
		local weapon_name = rfa_anarchy_camo_weapon(Rfa_camo_weapon)
		Hint_bar:set_header(weapon_name)
	end
	ui_mp_map_select_rfa_camos_text()
end

-- The highlighted line's weapon and camo (camo as rfa_anarchy_camo_info numbers it: 0 none).
function ui_mp_map_select_rfa_camos_shown()
	local item = Data[List:get_selection()]
	if item == nil then
		return 0, 0
	end
	if Rfa_camo_weapon == 0 then
		local name, equipped, weapons = rfa_anarchy_camo_weapon(item.weapon)
		local name2, section, price, owned, is_equipped, count = rfa_anarchy_camo_info(item.weapon, 0)
		for camo = 1, count do
			name2, section, price, owned, is_equipped = rfa_anarchy_camo_info(item.weapon, camo)
			if is_equipped then
				return item.weapon, camo
			end
		end
		return item.weapon, 0
	end
	if item.camos ~= nil then	-- a section: the camo its dropdown highlights, or (shut) the one equipped from it or its first
		if List:return_state() then
			return Rfa_camo_weapon, item.camos[List.list:get_selection()] or 0
		end
		return Rfa_camo_weapon, item.camos[item.current_value] or 0
	end
	return Rfa_camo_weapon, item.camo or 0
end

-- What the highlighted line is, under the picture.
function ui_mp_map_select_rfa_camos_text()
	local item = Data[List:get_selection()]
	if item == nil then
		return
	end
	local text
	if Rfa_camo_weapon == 0 then
		local name, equipped = rfa_anarchy_camo_weapon(item.weapon)
		text = name .. ": " .. equipped .. ". SELECT IT FOR ITS CAMOS."
	elseif item.camos ~= nil and not List:return_state() then
		text = item.label .. ": " .. #item.camos .. " CAMOS, " .. item.owned .. " OWNED FOR THIS WEAPON."
		if item.equipped ~= "" then
			text = text .. " " .. item.equipped .. " IS EQUIPPED."
		end
		text = text .. " SELECT IT TO PICK ONE."
	else
		local camo = item.camo
		if item.camos ~= nil then
			camo = item.camos[List.list:get_selection()] or 0
		end
		local name, section, price, owned, equipped, count, animated, level = rfa_anarchy_camo_info(Rfa_camo_weapon, camo)
		if camo == 0 then
			text = "NO CAMO: THE GUN AS THE GAME HAS IT."
		elseif level ~= nil and level > 0 and not owned then
			text = name .. ": UNLOCKED AT ANARCHY LEVEL " .. level .. ", ON EVERY WEAPON. LEVEL UP IN ANARCHY MATCHES TO EARN IT."
		elseif equipped then
			text = name .. ": EQUIPPED ON THIS WEAPON."
		elseif owned and level ~= nil and level > 0 then
			text = name .. ": A LEVEL " .. level .. " UNLOCK. SELECT IT TO EQUIP IT ON THIS WEAPON."
		elseif owned then
			text = name .. ": OWNED. SELECT IT TO EQUIP IT ON THIS WEAPON."
		else
			text = name .. ": " .. add_commas_to_int(price) .. " SALVAGE FOR THIS WEAPON. SELECT IT TO BUY IT; IT'S EQUIPPED AT ONCE."
		end
	end
	Map_text:set_text(text)
end

function ui_mp_map_select_rfa_camos_move(direction)
	List:move_cursor(direction)
	ui_mp_map_select_rfa_camos_text()
	if Mouse_input_tracker ~= nil then
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

-- Left / right: the gun turned by hand, steadily, as long as they're held (a press keeps it turning RFA_TURN_FIRST
-- seconds, each repeat while held RFA_TURN_HOLD more; the spin turns it at its own even pace, not at the repeats').
RFA_TURN_FIRST = 0.3	-- (a press: until the key's repeats begin)
RFA_TURN_HOLD = 0.15	-- (each repeat while held)
Rfa_turn_dir = 0
Rfa_turn_until = 0
function ui_mp_map_select_rfa_turn(direction)
	if Rfa_turn_dir ~= direction or Rfa_clock >= Rfa_turn_until then	-- (a new press: a short turn, more if it's held)
		Rfa_turn_until = Rfa_clock + RFA_TURN_FIRST
	else
		Rfa_turn_until = Rfa_clock + RFA_TURN_HOLD
	end
	Rfa_turn_dir = direction
	Rfa_turned_at = Rfa_clock
end
function ui_mp_map_select_nav_left(event, acceleration)
	if Rfa_camos then
		ui_mp_map_select_rfa_turn(-1)
	end
end
function ui_mp_map_select_nav_right(event, acceleration)
	if Rfa_camos then
		ui_mp_map_select_rfa_turn(1)
	end
end

function ui_mp_map_select_rfa_camos_select()
	local selection = List:get_selection()
	local item = Data[selection]
	if item == nil then
		return
	end
	if Rfa_camo_weapon == 0 then	-- a weapon: its camos
		play_ui_sound( "INT_SELECT" )
		Rfa_camo_weapon = item.weapon
		Rfa_camo_weapon_line = selection
		ui_mp_map_select_rfa_camos_draw(nil)
		return
	end
	local camo = item.camo
	if item.camos ~= nil then	-- a section: its dropdown opened, or the camo picked in it (the dropdown shut first)
		if not List:return_state() then
			List:button_a("ui_mp_map_select")
			ui_mp_map_select_rfa_camos_text()
			return
		end
		camo = item.camos[List.list:get_selection()] or 0
		List:button_a("ui_mp_map_select")
		if List:return_state() then
			return
		end
	end
	local name, section, price, owned = rfa_anarchy_camo_info(Rfa_camo_weapon, camo)
	if owned then
		rfa_anarchy_camo_equip_for(Rfa_camo_weapon, camo)
		play_ui_sound( "INT_SELECT" )
	elseif rfa_anarchy_camo_buy_for(Rfa_camo_weapon, camo) == "bought" then
		play_ui_sound( "INT_SELECT" )	-- (the lobby shows the new balance when it's back)
		if rfa_anarchy_camo_unlocked ~= nil then	-- the game's NEW WEAPON popup, as CAMO UNLOCKED (ui_popup_new_weapon.lua)
			rfa_anarchy_camo_unlocked(Rfa_camo_weapon, camo)
			ui_mp_map_select_rfa_camos_draw(selection)
			rf4_push_ui("ui_popup_new_weapon")
			return
		end
	else
		play_ui_sound( "INT_BACK" )	-- (too little salvage)
	end
	ui_mp_map_select_rfa_camos_draw(selection)
end

function ui_mp_map_select_rfa_camos_init()
	Rfa_camo_weapon = 0
	ui_mp_map_select_rfa_vote_keeper_start()	-- RFA-Mod
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("nav_left", "ui_mp_map_select_nav_left", 50)
	Input_tracker:add_input("nav_right", "ui_mp_map_select_nav_right", 50)
	Input_tracker:add_input("menu_select", "ui_mp_map_select_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_mp_map_select_button_b", 50)
	Input_tracker:add_input("nav_up", "ui_mp_map_select_nav_up", 50)
	Input_tracker:add_input("nav_down", "ui_mp_map_select_nav_down", 50)
	Input_tracker:subscribe(true)

	List = Vdo_mega_list:new("list")

	local hint_doc_handle = vint_document_find("ui_background_ingame")
	if hint_doc_handle == 0 then
		hint_doc_handle = vint_document_find("ui_background_video")
	end
	Hint_bar = Vdo_hint_bar:new("hint_bar", 0, hint_doc_handle)
	Hint_bar:set_hints({get_button_name_for_action("menu_cancel"), "MENU_BACK"})
	Hint_bar:set_header("CAMOS")
	Hint_bar:set_value("")

	Map_text = Vdo_base_object:new("map_text")
	Map_text:set_visible(true)
	Map_type = Vdo_base_object:new("map_type_group")
	Map_type:set_visible(false)
	Wave_table = Vdo_mp_wave_table:new("wave_table")
	Wave_table:set_visible(false)
	Vdo_base_object:new("score_group"):set_visible(false)
	ui_mp_map_select_set_image("")

	if is_pc() then
		Mouse_input_tracker = Vdo_input_tracker:new()
	end
	ui_mp_map_select_rfa_camos_draw(1)	-- (adds the mouse inputs)
	ui_mp_map_select_rfa_camos_layout()

	Anims.list_in = Vdo_anim_object:new("gameplay_anim")
	Anims.list_in:play()
	Anims.list_out = Vdo_anim_object:new("gameplay_out_anim")
	Anims.list_out:stop()
	Vdo_tech_module:new("tech_module"):module_animate_in()
	Vdo_tech_meter:new("tech_meter"):meter_animate_in()
	if rfa_anarchy_camo_view ~= nil then
		Rfa_spin_thread = thread_new("ui_mp_map_select_rfa_camos_spin")
	end
end

-- The highlighted line's gun turning (the loader's rfa_anarchy_camo_view: pictures rendered by
-- tools\camos\render_views.py, 72 a turn), where the map's picture was, every frame: its angle goes on evenly
-- (RFA_SPIN_SLOW pictures a second by itself, RFA_SPIN_FAST while left / right are held) and the picture for it is shown
-- (each a whole picture: no fading between two, which would show both). After turning by hand it waits RFA_SPIN_WAIT
-- seconds before turning by itself again.
RFA_SPIN_SLOW = 12	-- (a turn in 6 s)
RFA_SPIN_FAST = 48	-- (a turn in 1.5 s)
RFA_SPIN_WAIT = 3
function ui_mp_map_select_rfa_camos_spin()
	local image = Vdo_base_object:new("map_image")
	local shown = ""
	local shown_look = ""
	local angle = 0	-- (in pictures)
	while true do
		local dt = get_frame_time()
		if dt > 0.1 then
			dt = 0.1
		end
		Rfa_clock = Rfa_clock + dt
		local weapon, camo = ui_mp_map_select_rfa_camos_shown()
		local frames = 72
		local name = ""
		if Rfa_turn_dir ~= 0 and Rfa_clock < Rfa_turn_until then
			angle = angle + Rfa_turn_dir * RFA_SPIN_FAST * dt
		else
			Rfa_turn_dir = 0
			if Rfa_clock - Rfa_turned_at > RFA_SPIN_WAIT then
				angle = angle + RFA_SPIN_SLOW * dt
			end
		end
		if weapon > 0 then
			name, frames = rfa_anarchy_camo_view(weapon, camo, floor(angle))
		end
		if angle >= frames then
			angle = angle - frames
		elseif angle < 0 then
			angle = angle + frames
		end
		local look = weapon .. "/" .. camo
		if look ~= shown_look then	-- (the words too, whichever way the highlight moved: keys, mouse, a dropdown)
			ui_mp_map_select_rfa_camos_text()
			shown_look = look
		end
		local key = name .. "/" .. look	-- (the same picture name shows another look after a change)
		if key ~= shown then
			image:set_visible(name ~= "")
			if name ~= "" then
				image:set_image(name)
				image:set_actual_size(RFA_VIEW_H * 2, RFA_VIEW_H)	-- RFA-Mod: (a new picture came out its own small size: 2026-12-24)
			end
			shown = key
		end
		thread_yield()
	end
end

-- The viewer stays where the map's picture is (169, 132 in the screen's 1280 x 720, 401 x 173 there), made as wide as
-- the gun's pictures are for its height (2 : 1), by its own size's units (setting a size outright came out four times
-- as big); what's highlighted is beside it (the map's words moved from under it, by how far they were from it) and
-- left / right's buttons, ROTATE, under it.
RFA_VIEW_X = 169	-- (the map picture's top left, width and height, as the game draws them)
RFA_VIEW_Y = 132
RFA_VIEW_W = 401
RFA_VIEW_H = 173
RFA_TEXT_X = 627	-- (where the map's words are drawn)
RFA_TEXT_Y = 310
Rfa_turn_prompt = false
function ui_mp_map_select_rfa_camos_layout()
	local image = Vdo_base_object:new("map_image")
	local width = RFA_VIEW_H * 2
	local w, h = image:get_screen_size()
	if w ~= nil and h ~= nil and w > 0 then
		image:set_screen_size(w * width / RFA_VIEW_W, h)
	end
	local tx, ty = Map_text:get_anchor()
	Map_text:set_anchor(tx + (RFA_VIEW_X + width + 20 - RFA_TEXT_X), ty + (RFA_VIEW_Y - RFA_TEXT_Y))
	if Rfa_turn_prompt == false then
		Rfa_turn_prompt = Vdo_base_object:clone(Map_text.handle)
	end
	local left = get_button_name_for_action("nav_left")
	local right = get_button_name_for_action("nav_right")
	Rfa_turn_prompt:set_text("[format][scale:0.8][image:" .. left .. "][/format]  [format][scale:0.8][image:" .. right .. "][/format]  ROTATE")
	Rfa_turn_prompt:set_anchor(tx + (RFA_VIEW_X - RFA_TEXT_X), ty + (RFA_VIEW_Y + RFA_VIEW_H + 4 - RFA_TEXT_Y))
	Rfa_turn_prompt:set_visible(true)
end

-- RFA-Mod: the lobby's map vote keeps counting while this screen is open from the lobby (the lobby's script is
-- unloaded meanwhile): the loader's vote is kept up from here (the host's countdown and the votes put in the lobby's data, a
-- joiner's read), and when the host's countdown reaches 0 this screen closes so the lobby starts the match. (Frames
-- counted, not delay(): the clock can stand still.)
Rfa_vote_keeper = false
function ui_mp_map_select_rfa_vote_keeper_start()
	if _GetAnyGlobalSilent("rfa_anarchy_vote_state") == nil then	-- (the lobby itself is unloaded while this screen shows; in a match there's no round)
		return
	end
	Rfa_vote_keeper = thread_new("ui_mp_map_select_rfa_vote_keeper")
end
function ui_mp_map_select_rfa_vote_keeper()
	local state = _GetAnyGlobalSilent("rfa_anarchy_vote_state")
	local is_host = _GetAnyGlobalSilent("mp_is_host")
	while true do
		for i = 1, 10 do
			thread_yield()
		end
		local host = false
		if is_host ~= nil then
			host = is_host()
		end
		local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine, vetoed, rerolled, round, voting = state(host)
		if on and voting and host and seconds <= 0 then
			Rfa_vote_keeper = false
			rf4_pop_ui()
			return
		end
	end
end
function ui_mp_map_select_rfa_vote_keeper_stop()
	if Rfa_vote_keeper ~= false then
		thread_kill(Rfa_vote_keeper)
		Rfa_vote_keeper = false
	end
end

-- ---- RFA-Mod: CUSTOMIZATION's RETICLES ----
-- The map select's screen as the RETICLES screen (the lobby's or the pause menu's CUSTOMIZATION, after the loader's
-- rfa_reticle_screen(true)): a line per style (EQUIPPED on the one in use; a locked one shows the Anarchy level it
-- unlocks at), then COLOUR, a dropdown of the colours. Where the map's picture was, the highlighted style's preview
-- (the loader's rfa_reticle_style: the HUD's look at twice the size) over a scene, in the colour chosen (the
-- dropdown's highlighted one while it's open); a locked one shows dim. Selecting a style uses it (if it's unlocked);
-- the HUD takes it within a second ([Reticle] Style / Colour in rfa_mods.ini).
RFA_RET_TEXT = {
	["DEFAULT"] = "The game's own crosshair: four ticks round a dot, spreading as your aim does.",
	["PER WEAPON"] = "Each weapon its own: shotguns a wide ring, the rail driver and long guns a T, launchers and cannons a ring, melee a dot, plasma guns brackets; the rest the game's.",
	["DOT"] = "Just a dot.",
	["CIRCLE"] = "A ring that spreads as your aim does, round a dot.",
	["PLUS"] = "A small plus with a dot.",
	["T-SHAPE"] = "The game's ticks without the top one, round a dot.",
	["CHEVRON"] = "A chevron pointing up at a dot.",
	["DIAMOND"] = "A diamond round a dot.",
	["BRACKETS"] = "Brackets that spread as your aim does, round a dot.",
}
Rfa_ret_preview = false

function ui_mp_map_select_rfa_ret_list()
	local list = {}
	local current = rfa_get_setting("Reticle", "Style", 0) + 1
	local name, level, unlocked, preview, count = rfa_reticle_style(1)
	for i = 1, count do
		name, level, unlocked, preview = rfa_reticle_style(i)
		local state = ""
		if not unlocked then
			state = "LEVEL " .. level
		elseif i == current then
			state = "EQUIPPED"
		end
		list[i] = { type = TYPE_BUTTON, label = name, options = { state }, current_value = 1, style = i, unlocked = unlocked,
			level = level, preview = preview }
	end
	local colour = rfa_get_setting("Reticle", "Colour", 0) + 1
	local cname, r, g, b, colours = rfa_reticle_colour(1)
	local line = { type = TYPE_TOGGLE, label = "COLOUR", options = {}, current_value = colour, colours = true }
	for i = 1, colours do
		line.options[i] = rfa_reticle_colour(i)
	end
	list[#list + 1] = line
	return list
end

function ui_mp_map_select_rfa_ret_draw(selection)
	Data = ui_mp_map_select_rfa_ret_list()
	if selection == nil then
		selection = rfa_get_setting("Reticle", "Style", 0) + 1
	end
	List:draw_items(Data, selection, 450, 10)
	if Mouse_input_tracker ~= nil then	-- (the old lines' inputs taken away: vint has only so many)
		Mouse_input_tracker:remove_all()
		Hint_bar:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		List:add_mouse_input("ui_mp_map_select", Mouse_input_tracker)
		Mouse_input_tracker:subscribe(true)
	end
	ui_mp_map_select_rfa_ret_text()
end

-- What the preview shows: the highlighted style (on COLOUR: the one in use) and colour (the dropdown's highlighted
-- one while it's open).
function ui_mp_map_select_rfa_ret_shown()
	local item = Data[List:get_selection()]
	local style = rfa_get_setting("Reticle", "Style", 0) + 1
	local colour = rfa_get_setting("Reticle", "Colour", 0) + 1
	if item ~= nil and item.style ~= nil then
		style = item.style
	elseif item ~= nil and item.colours and List:return_state() then
		colour = List.list:get_selection()
	end
	return style, colour
end

function ui_mp_map_select_rfa_ret_text()
	local item = Data[List:get_selection()]
	if item == nil then
		return
	end
	local text
	if item.colours then
		text = "COLOUR: the crosshair's colour when it's on nothing; it still turns red on an enemy. Select it to pick one."
	else
		text = item.label .. ": " .. (RFA_RET_TEXT[item.label] or "")
		if not item.unlocked then
			text = text .. " Unlocked at Anarchy level " .. item.level .. "."
		elseif item.options[1] == "EQUIPPED" then
			text = text .. " In use."
		else
			text = text .. " Select it to use it."
		end
	end
	Map_text:set_text(text)
end

function ui_mp_map_select_rfa_ret_move(direction)
	List:move_cursor(direction)
	ui_mp_map_select_rfa_ret_text()
	if Mouse_input_tracker ~= nil then
		List:update_mouse_inputs("ui_mp_map_select", Mouse_input_tracker)
	end
end

function ui_mp_map_select_rfa_ret_select()
	local selection = List:get_selection()
	local item = Data[selection]
	if item == nil then
		return
	end
	if item.colours then	-- the dropdown opened, or the colour picked in it (the dropdown shut first)
		if not List:return_state() then
			List:button_a("ui_mp_map_select")
			ui_mp_map_select_rfa_ret_text()
			return
		end
		local colour = List.list:get_selection()
		List:button_a("ui_mp_map_select")
		if List:return_state() then
			return
		end
		rfa_set_setting("Reticle", "Colour", colour - 1)
		play_ui_sound( "INT_SELECT" )
		ui_mp_map_select_rfa_ret_draw(selection)
		return
	end
	if not item.unlocked then
		play_ui_sound( "INT_BACK" )	-- (locked: not yet)
		return
	end
	rfa_set_setting("Reticle", "Style", item.style - 1)
	play_ui_sound( "INT_SELECT" )
	ui_mp_map_select_rfa_ret_draw(selection)
end

-- The preview, every frame: the scene in the map picture's place (made 2 : 1, as the camos' viewer), the style's
-- picture over it (a copy of the map picture, made after it's sized), tinted.
function ui_mp_map_select_rfa_ret_preview()
	local shown = ""
	while true do
		local style, colour = ui_mp_map_select_rfa_ret_shown()
		local key = style .. "/" .. colour
		if key ~= shown and Rfa_ret_preview ~= false then
			shown = key
			local name, level, unlocked, preview = rfa_reticle_style(style)
			local cname, r, g, b = rfa_reticle_colour(colour)
			Rfa_ret_preview:set_visible(preview ~= "")
			if preview ~= "" then
				Rfa_ret_preview:set_image(preview)
				Rfa_ret_preview:set_color(r, g, b)
				if unlocked then
					Rfa_ret_preview:set_alpha(1)
				else
					Rfa_ret_preview:set_alpha(0.3)
				end
			end
			ui_mp_map_select_rfa_ret_text()
		end
		thread_yield()
	end
end

function ui_mp_map_select_rfa_ret_init()
	ui_mp_map_select_rfa_vote_keeper_start()
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_mp_map_select_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_mp_map_select_button_b", 50)
	Input_tracker:add_input("nav_up", "ui_mp_map_select_nav_up", 50)
	Input_tracker:add_input("nav_down", "ui_mp_map_select_nav_down", 50)
	Input_tracker:subscribe(true)

	List = Vdo_mega_list:new("list")

	local hint_doc_handle = vint_document_find("ui_background_ingame")
	if hint_doc_handle == 0 then
		hint_doc_handle = vint_document_find("ui_background_video")
	end
	Hint_bar = Vdo_hint_bar:new("hint_bar", 0, hint_doc_handle)
	Hint_bar:set_hints({get_button_name_for_action("menu_cancel"), "MENU_BACK"})
	Hint_bar:set_header("RETICLES")
	Hint_bar:set_value("")

	Map_text = Vdo_base_object:new("map_text")
	Map_text:set_visible(true)
	Map_type = Vdo_base_object:new("map_type_group")
	Map_type:set_visible(false)
	Wave_table = Vdo_mp_wave_table:new("wave_table")
	Wave_table:set_visible(false)
	Vdo_base_object:new("score_group"):set_visible(false)

	-- the scene where the map's picture was, made 2 : 1, and the preview over it; the words beside it
	local name, level, unlocked, preview = rfa_reticle_style(1)
	local image = Vdo_base_object:new("map_image")
	image:set_visible(preview ~= "")
	if preview ~= "" then
		image:set_image("rfac_retprev_bg.tga")
	end
	local width = RFA_VIEW_H * 2
	local w, h = image:get_screen_size()
	if w ~= nil and h ~= nil and w > 0 then
		image:set_screen_size(w * width / RFA_VIEW_W, h)
	end
	Rfa_ret_preview = Vdo_base_object:clone(image.handle)
	Rfa_ret_preview:set_visible(false)
	local tx, ty = Map_text:get_anchor()
	Map_text:set_anchor(tx + (RFA_VIEW_X + width + 20 - RFA_TEXT_X), ty + (RFA_VIEW_Y - RFA_TEXT_Y))

	if is_pc() then
		Mouse_input_tracker = Vdo_input_tracker:new()
	end
	ui_mp_map_select_rfa_ret_draw(nil)	-- (adds the mouse inputs)

	Anims.list_in = Vdo_anim_object:new("gameplay_anim")
	Anims.list_in:play()
	Anims.list_out = Vdo_anim_object:new("gameplay_out_anim")
	Anims.list_out:stop()
	Vdo_tech_module:new("tech_module"):module_animate_in()
	Vdo_tech_meter:new("tech_meter"):meter_animate_in()
	Rfa_ret_thread = thread_new("ui_mp_map_select_rfa_ret_preview")
end
