------------------------
-- Internal Constants --
------------------------
local INVALID_SERVER_INDEX		= UINT_MAX

-- IDs for menu items -- only define IDs for items that aren't funneled to the list
local ID_HOST_GAME				= 9001
local ID_FIND_GAME				= 9002

-- Find game
local ID_FIND_SERVER_ENTRY		= 201

----------------------
-- Internal Globals --
----------------------

-- Data
local Root_syslink_data = {
	{
		type = TYPE_BUTTON,
		label = "MENU_HOST_GAME",
		id = ID_HOST_GAME,
	},
	{
		type = TYPE_BUTTON,
		label = "MENU_FIND_GAME",
		id = ID_FIND_GAME,
	},
}

local Syslink_host_lobby_data = {}
local Syslink_client_lobby_data = {}

-- Fill out from code
local Find_game_data = {
	--[[
	Example entry:
	{
		type = TYPE_BUTTON,
		label = "Bob's game",
		id = ID_FIND_SERVER_ENTRY,
		server_index = 1,
	}
	--]]
}

local Prev_selected_server_name = 0
local Find_game_data_dirty = false

function lobby_syslink_init()

	Syslink_host_lobby_data = {
		Mp_lobby_options_data.mission,
		Mp_lobby_options_data.difficulty,
		--Mp_lobby_options_data.lighting,
		Mp_lobby_options_data.starting_wave,
		Mp_lobby_options_data.upgrades, 
		Mp_lobby_options_data.customization,
		Mp_lobby_options_data.options,
		Mp_lobby_options_data.start_game,
	}
	Syslink_host_lobby_data = ui_mp_lobby_rfa_add_enemy_set(Syslink_host_lobby_data)	-- RFA-Mod: under the starting wave
	local rfa_anarchy_on = ui_mp_lobby_rfa_anarchy()	-- RFA-Mod: Anarchy's own list (offline, and on a LAN: the loader's rfa_anarchy(1, 1))
	if rfa_anarchy_on then
		Syslink_host_lobby_data = ui_mp_lobby_rfa_anarchy_list()
	end
	
	Syslink_client_lobby_data = {
		Mp_lobby_options_data.upgrades, 
		Mp_lobby_options_data.customization,
		Mp_lobby_options_data.options,
	}
	if rfa_anarchy_on then
		Syslink_client_lobby_data = {	-- RFA-Mod: Anarchy has no upgrades (its camos and reticles are in CUSTOMIZATION)
			Mp_lobby_options_data.customization,
			Mp_lobby_options_data.options,
		}
	end

	-- Set the hint bar values
	if rfa_anarchy_on then
		Mp_lobby_hint_bar:set_header("ANARCHY")	-- RFA-Mod
		Vdo_base_object:new("map_label"):set_text("MAP")	-- RFA-Mod: a map, not a mission
	else
		Mp_lobby_hint_bar:set_header("MENU_EXTERMINATION")
	end

	syslink_build_menu(Global_last_lobby_option)

	-- Subscribe to the server list group
	vint_datagroup_add_subscription("syslink_server_group", "insert", "lobby_syslink_server_update")
	vint_datagroup_add_subscription("syslink_server_group", "remove", "lobby_syslink_server_update")
	vint_datagroup_add_subscription("syslink_server_group", "update", "lobby_syslink_server_update")
end

function lobby_syslink_cleanup()

end

function lobby_syslink_button_a(event, acceleration)
	-- Get the ID for the selection, if any
	local selected_id = Mp_lobby_list:get_id()

	-- Root menu
	if selected_id == ID_HOST_GAME then
		play_ui_sound( "INT_SELECT" )
		rf4_mp_create_lobby(true, false)
		syslink_build_menu(nil)
		
	elseif selected_id == ID_FIND_GAME then
		play_ui_sound( "INT_SELECT" )
		Mp_list_highlight_enabled = false
		lobby_syslink_set_no_server_data()
		ui_mp_lobby_set_current_menu_data(Find_game_data, 1, FIND_GAME_TIER)
		Mp_lobby_list:toggle_highlight(false)
		Mp_lobby_hint_bar:set_value("MENU_SERVER_LIST")
		
	elseif selected_id == ID_START_GAME then
		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = 1		-- We're leaving menus completely, so reset the saved option
		ui_mp_lobby_rfa_anarchy_start()	-- RFA-Mod: Anarchy's limits
		local started = rf4_mp_lobby_start_match()

		if started then
			Mp_lobby_input_tracker:subscribe(false)
		
			if Mp_mouse_input_tracker ~= 0 then
				Mp_mouse_input_tracker:subscribe(false)
			end
			if Mp_player_list_mouse_input_tracker ~= 0 then
				Mp_player_list_update_mouse_inputs = false
				Mp_player_list_mouse_input_tracker:subscribe(false)
			end
		end
		
	-- Find game menu
	elseif selected_id == ID_FIND_SERVER_ENTRY then
		if Mp_list_highlight_enabled then
			-- Handle a server selection
			play_ui_sound( "INT_SELECT" )
			local data = Mp_lobby_list:return_selected_data()
			rf4_mp_lobby_syslink_join_game(data.server_index, data.label)
			
			rf4_popup_create("MENU_CONNECTING", "syslink_lobby_join_quit", {"MENU_CANCEL"}, 1)
		end
		
	-- Host game menu
	elseif selected_id == ID_PLAYER_UPGRADES then
		play_ui_sound( "INT_SELECT" )
		-- Switching to an upgrade screen, save out the tier and value for when we come back
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end
		
		Mp_lobby_input_tracker:subscribe(false)
	
		if Mp_mouse_input_tracker ~= 0 then
			Mp_mouse_input_tracker:subscribe(false)
		end
	
		rf4_push_ui("ui_player_upgrades")
		return true

	elseif selected_id == ID_CUSTOMIZATION and ui_mp_lobby_rfa_anarchy() then
		ui_mp_lobby_rfa_customize_open()	-- RFA-Mod: Anarchy's CUSTOMIZATION: EMBLEM, CAMOS, RETICLES

	elseif selected_id == ID_RFA_EMBLEM then
		ui_mp_lobby_rfa_emblem_open()	-- RFA-Mod
		return true

	elseif selected_id == ID_RFA_RETICLES then
		ui_mp_lobby_rfa_reticles_open()	-- RFA-Mod

	elseif selected_id == ID_CUSTOMIZATION then
		play_ui_sound( "INT_SELECT" )
		-- Switching to an upgrade screen, save out the tier and value for when we come back
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end

		Mp_lobby_input_tracker:subscribe(false)
		
		if Mp_mouse_input_tracker ~= 0 then
			Mp_mouse_input_tracker:subscribe(false)
		end

		rf4_push_ui("ui_mp_badge_select")
		return true;

	elseif selected_id == ID_OPTIONS then
		play_ui_sound( "INT_SELECT" )
		ui_mp_lobby_set_current_menu_data(Mp_lobby_game_options_data, 1, MP_OPTIONS_TIER)

	elseif selected_id == ID_RFA_MATCH_OPTIONS then
		-- RFA-Mod: Anarchy's match options, a list of their own
		play_ui_sound( "INT_SELECT" )
		ui_mp_lobby_set_current_menu_data(ui_mp_lobby_rfa_match_options_list(), 1, RFA_MATCH_OPTIONS_TIER)

	elseif selected_id == ID_RFA_CAMOS then
		ui_mp_lobby_rfa_camos_open()	-- RFA-Mod: Anarchy's weapon camos, a list of their own

	elseif selected_id >= ID_RFA_CAMO_ITEM and selected_id <= ID_RFA_CAMO_ITEM + 40 then
		ui_mp_lobby_rfa_camos_select(selected_id)	-- RFA-Mod: buy or equip

	elseif selected_id == ID_MISSION then
		play_ui_sound( "INT_SELECT" )
	
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_mp_map_select")
		
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end

	elseif selected_id == ID_DIFFICULTY then

		-- We need to handle the button press directly here
		Mp_lobby_list:button_a("ui_mp_lobby")
		Mp_player_list:set_alpha( 0.33 )
		-- This is a setting that requires an immediate refresh when it's set, so check whether we have some other interface open
		if false == Mp_lobby_list:return_state() then
			local current_selection = Mp_lobby_options_data.difficulty.current_value
			rf4_mp_lobby_set_infestation_difficulty(current_selection - 1)  -- Adjust for lua index differences
			Mp_player_list:set_alpha( 1.0 )
		end
	
	elseif selected_id == ID_LIGHTING then

		-- We need to handle the button press directly here
		Mp_lobby_list:button_a("ui_mp_lobby")
		Mp_player_list:set_alpha( 0.33 )
		-- This is a setting that requires an immediate refresh when it's set, so check whether we have some other interface open
		if false == Mp_lobby_list:return_state() then
			local current_selection = Mp_lobby_options_data.lighting.current_value
			rf4_mp_lobby_set_infestation_lighting(current_selection - 1)  -- Adjust for lua index differences
			Mp_player_list:set_alpha( 1.0 )
		end

	elseif selected_id == ID_ENEMY_SET then

		-- RFA-Mod: the enemy set (aliens or cultists), as the difficulty is set
		Mp_lobby_list:button_a("ui_mp_lobby")
		Mp_player_list:set_alpha( 0.33 )
		if false == Mp_lobby_list:return_state() then
			ui_mp_lobby_rfa_enemy_set_chosen()
			Mp_player_list:set_alpha( 1.0 )
		end

	elseif selected_id == ID_STARTING_WAVE then
	
		-- We need to handle the button press directly here
		Mp_lobby_list:button_a("ui_mp_lobby")
		Mp_player_list:set_alpha( 0.33 )
		-- This is a setting that requires an immediate refresh when it's set, so check whether we have some other interface open
		if false == Mp_lobby_list:return_state() then
			local current_selection = Mp_lobby_options_data.starting_wave.current_value
			rf4_mp_lobby_set_infestation_starting_wave(current_selection)
			Mp_player_list:set_alpha( 1.0 )
		end

	-- Options menu
	elseif ui_mp_lobby_handle_options_button_a(selected_id) then
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end
		-- Nothing else to do
	
	-- Clients can't go any farther
	elseif not mp_is_host() then
		-- We need to eat the input so clients can't change anything	
	
	-- Catch-all for simpler menu items
	else
		-- Pass off the input to the list
		Mp_lobby_list:button_a("ui_mp_lobby")
	end
	
	if selected_id == ID_FIND_GAME then
		-- Fire up the server search
		rf4_mp_lobby_syslink_set_server_search(true)

	elseif Mp_lobby_current_tier ~= FIND_GAME_TIER then
		rf4_mp_lobby_syslink_set_server_search(false)
	end
end

-- Assume we're not at the root menu here
function lobby_syslink_button_b(event, acceleration)
	local last_selection

	Mp_lobby_list:toggle_highlight(true)
	Mp_list_highlight_enabled = true

	if Mp_lobby_current_tier == HOST_GAME_TIER then
		if mp_is_offline() then -- Offline mode skips the root screen so we skip right to the lobby screen.
			--back up a screen
			Global_last_lobby_tier = MP_LOBBY_ROOT_TIER
			rf4_mp_lobby_end_multiplayer()
			play_ui_sound( "INT_BACK" )
			
			-- Kill inputs so we don't get another shutdown request
			Mp_lobby_input_tracker:subscribe(false)
			
			if Mp_mouse_input_tracker ~= 0 then
				Mp_mouse_input_tracker:subscribe(false)
				Mp_player_list_mouse_input_tracker:subscribe(false)
			end
		else
			-- Warning popup
			rf4_popup_create("MENU_LEAVE_PARTY", "lobby_syslink_lobby_exit", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
		end

	elseif Mp_lobby_current_tier == CLIENT_GAME_TIER then
		-- Warning popup
		rf4_popup_create("MENU_LEAVE_PARTY", "lobby_syslink_lobby_exit", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)

	elseif Mp_lobby_current_tier == FIND_GAME_TIER then
		-- Set the screen type to lobby
		last_selection = ui_mp_lobby_find_selection_for_data_id(Root_syslink_data, ID_FIND_GAME)
		syslink_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_MATCH_OPTIONS_TIER then
		-- RFA-Mod: back from Anarchy's match options (their values are kept in their own tables)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_host_lobby_data, ID_RFA_MATCH_OPTIONS)
		syslink_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_CUSTOMIZE_TIER then
		-- RFA-Mod: back from Anarchy's CUSTOMIZATION list (the host's or a joiner's)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_host_lobby_data, ID_CUSTOMIZATION)
		else
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_client_lobby_data, ID_CUSTOMIZATION)
		end
		syslink_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_CAMOS_TIER then
		-- RFA-Mod: back from Anarchy's CAMOS (the host's list or a joiner's)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_host_lobby_data, ID_RFA_CAMOS)
		else
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_client_lobby_data, ID_RFA_CAMOS)
		end
		syslink_build_menu(last_selection)

	elseif Mp_lobby_current_tier == MP_OPTIONS_TIER then

	-- Set the screen data to the list data
		Mp_lobby_game_options_data = Mp_lobby_list:return_data()
		
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_host_lobby_data, ID_OPTIONS)
		else 
			last_selection = ui_mp_lobby_find_selection_for_data_id(Syslink_client_lobby_data, ID_OPTIONS)
		end
		syslink_build_menu(last_selection)
	end

	if Mp_lobby_current_tier ~= FIND_GAME_TIER then
		rf4_mp_lobby_syslink_set_server_search(false)
	end
end

function lobby_syslink_server_update(di_h, event_type)
	if Mp_lobby_current_tier ~= FIND_GAME_TIER then
		-- We don't care
		return
	end

	local index, server_index, server_name, valid_entry = vint_dataitem_get(di_h)

	-- Save the current selection
	if Prev_selected_server_name == 0 then
		local current_selection = Mp_lobby_list:get_selection()
		Prev_selected_server_name = Find_game_data[current_selection] and Find_game_data[current_selection].label or 0
	end
	
	if event_type == "remove" then
		Find_game_data[index] = nil
	else
		-- Fill out the desired data entry
		if not Find_game_data[index] then
			Find_game_data[index] = {
				type = TYPE_BUTTON,
				id = ID_FIND_SERVER_ENTRY,
			}
		end

		Find_game_data[index].label = server_name
		Find_game_data[index].server_index = server_index
	end
	
	Find_game_data_dirty = true
end

function vint_data_processing_complete()
	if Find_game_data_dirty == false or Mp_lobby_current_tier ~= FIND_GAME_TIER then
		-- We don't care
		return
	end

	local current_selection = Mp_lobby_list:get_selection()

	local num_selections = #Find_game_data
	
	if num_selections == 0 then
		lobby_syslink_set_no_server_data()
	end
	
	-- Now see if the current server is still on the list
	local new_selection
	if Prev_selected_server_name ~= 0 then
		for i, data in pairs(Find_game_data) do
			if data.label == Prev_selected_server_name then
				new_selection = i
				break
			end
		end
	end
	
	if not new_selection then
		new_selection = current_selection or 1
	end

	-- Redraw the list
	Mp_lobby_list:draw_items(Find_game_data, new_selection, 560, 12)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:remove_all()
		Mp_lobby_list:add_mouse_input("ui_mp_lobby", Mp_mouse_input_tracker)
		Mp_lobby_hint_bar:add_mouse_input("ui_mp_lobby", Mp_mouse_input_tracker)
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	if num_selections == 0 then
		Mp_lobby_list:toggle_highlight(false)
		Mp_list_highlight_enabled = false
	else
		Mp_lobby_list:toggle_highlight(true)
		Mp_list_highlight_enabled = true
	end
	
	Find_game_data_dirty = false
end

-- Cleans out the Find_game_data table and fills it with the default no-server message
function lobby_syslink_set_no_server_data()
	Find_game_data = {}
	Find_game_data[1] = {
		type = TYPE_BUTTON,
		id = ID_FIND_SERVER_ENTRY,
		label = "MENU_NO_SERVERS_FOUND",
		server_index = INVALID_SERVER_INDEX,
	}
end

-- RFA-Mod: Anarchy's lists made again each time they're drawn (the map vote's rows come and go with MAP VOTING).
function lobby_syslink_rfa_lists()
	if ui_mp_lobby_rfa_anarchy() then
		Syslink_host_lobby_data = ui_mp_lobby_rfa_anarchy_list()
		Syslink_client_lobby_data = ui_mp_lobby_rfa_client_list({
			Mp_lobby_options_data.customization,
			Mp_lobby_options_data.options,
		})
	end
end

function syslink_build_menu(menu_selection_idx)
	lobby_syslink_rfa_lists()	-- RFA-Mod

		local salvage_group = Vdo_base_object:new("salvage_group")

		if multi_in_a_lobby() then
		
		salvage_group:set_visible(true)

		if mp_is_offline() then
			Mp_lobby_hint_bar:set_value("PLT_OFFLINE_LOBBY")
		else
			Mp_lobby_hint_bar:set_value("PLT_SYSLINK_LOBBY")
		end

		ui_mp_lobby_get_basic_settings()

		-- Draw the list options
		if Global_last_lobby_tier == MP_OPTIONS_TIER then	
			ui_mp_lobby_set_current_menu_data(Mp_lobby_game_options_data, Global_last_lobby_option, Global_last_lobby_tier)
			
		elseif mp_is_host() then

			local starting_wave_idx = ui_mp_lobby_find_selection_for_data_id(Syslink_host_lobby_data, ID_STARTING_WAVE)
			if Syslink_host_lobby_data[starting_wave_idx] ~= nil and Syslink_host_lobby_data[starting_wave_idx].id == ID_STARTING_WAVE then	-- RFA-Mod: (Anarchy's list has none)
				Syslink_host_lobby_data[starting_wave_idx].max = min(30, rf4_mp_lobby_get_infestation_highest_contiguous_wave() + 1);
				ui_mp_lobby_rfa_cap_waves()	-- RFA-Mod: an Extermination level's waves, after the game's own maximum
			end

			menu_selection_idx = menu_selection_idx or #Syslink_host_lobby_data -- if no selection is specified, start at the bottom
			ui_mp_lobby_set_current_menu_data(Syslink_host_lobby_data, menu_selection_idx, HOST_GAME_TIER)

		else
			menu_selection_idx = menu_selection_idx or 1 -- if no selection is specified, start at the top
			ui_mp_lobby_set_current_menu_data(Syslink_client_lobby_data, menu_selection_idx, CLIENT_GAME_TIER)
		end
	else
		
		salvage_group:set_visible(false)
	
		if mp_is_offline() then
			Mp_lobby_hint_bar:set_value("NETWORK_OFFLINE_NAME")
		else
			Mp_lobby_hint_bar:set_value("NETWORK_LOCAL_NAME")
		end

		-- Start on the top of the host/find game menu
		menu_selection_idx = menu_selection_idx or 1 -- if no selection is specified, start at the top
		ui_mp_lobby_set_current_menu_data(Root_syslink_data, menu_selection_idx, MP_LOBBY_ROOT_TIER)		
	end

	rf4_mp_lobby_syslink_set_server_search(false)
end

function lobby_syslink_migration(became_host)
	if became_host and CLIENT_GAME_TIER == Mp_lobby_current_tier then
		syslink_build_menu(nil)
	end
end

function lobby_syslink_lobby_exit(return_value)
	if return_value == 1 then
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_mouse_input_tracker:remove_all()
		end
		
		rf4_mp_lobby_leave_lobby()
		local last_selection = ui_mp_lobby_find_selection_for_data_id(Root_syslink_data, ID_HOST_GAME)
		syslink_build_menu(last_selection)
		Global_last_lobby_tier = MP_LOBBY_ROOT_TIER
	end
end

-- Code callback
function lobby_syslink_join_lobby_succeed()
	rf4_popup_close() -- Close the "connecting" popup we created
	syslink_build_menu(nil)
end

-- Code callback
function lobby_syslink_join_lobby_fail()
	rf4_mp_lobby_syslink_set_server_search(true)
	syslink_lobby_join_quit(1)
	rf4_popup_close() -- Close the "connecting" popup we created

	-- Print a popup saying that we could not join the lobby.
	rf4_popup_create("MENU_COULD_NOT_JOIN", "", {"MENU_OK"})
end

function syslink_lobby_join_quit(return_value)
	if return_value == 1 then
		-- Stop trying to create a lobby
		rf4_mp_lobby_leave_lobby()
	end
end

function lobby_syslink_kicked_from_lobby()
	lobby_syslink_lobby_exit(1)
end

function lobby_syslink_migrate_failed()
	lobby_syslink_lobby_exit(1)
end
