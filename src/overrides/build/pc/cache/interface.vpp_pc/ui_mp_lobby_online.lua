------------------------
-- Internal Constants --
------------------------
local ID_START_MATCHMAKING				= 9001
local ID_HOST_PUBLIC_GAME				= 9002
local ID_HOST_PRIVATE_GAME				= 9003
local ID_CHECK_MESSAGES					= 9004
local ID_SHOW_SESSIONS_UI				= 9005
local ID_RFA_BROWSE					= 9010	-- RFA-Mod: Anarchy's lobby browser
local ID_RFA_REFRESH					= 9011
local ID_RFA_LOBBY_BASE				= 9100	-- (+ the lobby's place in the list)
local RFA_BROWSER_TIER				= 2	-- (the game's FIND_GAME_TIER: a list of games, no lobby module shown)
local RFA_BROWSER_MAX				= 20

----------------------
-- Internal Globals --
----------------------

local Root_online_menu = {

	start_matchmaking = {
		type = TYPE_BUTTON,
		label = "MENU_START_MATCHMAKING",
		id = ID_START_MATCHMAKING,
	},

	public_game = {
		type = TYPE_BUTTON,
		label = "MENU_HOST_PUBLIC_GAME",
		id = ID_HOST_PUBLIC_GAME,
	},

	private_game = {
		type = TYPE_BUTTON,
		label = "MENU_HOST_PRIVATE_GAME",
		id = ID_HOST_PRIVATE_GAME,
	},
	
	check_messages = {
		type = TYPE_BUTTON,
		label = "MENU_CHECK_MESSAGES",
		id = ID_CHECK_MESSAGES,
	},

	show_sessions = {
		type = TYPE_BUTTON,
		label = "PLT_MENU_SHOW_SESSIONS_UI",
		id = ID_SHOW_SESSIONS_UI,
	},

	-- RFA-Mod: Anarchy's: Quick Match (the game's matchmaking: an open Anarchy lobby, or a lobby of your own) and the
	-- lobby browser (the loader's rfa_lobbies_refresh / rfa_lobby / rfa_lobby_join)
	rfa_quick_match = {
		type = TYPE_BUTTON,
		label = "QUICK MATCH",
		id = ID_START_MATCHMAKING,
	},

	rfa_browse = {
		type = TYPE_BUTTON,
		label = "BROWSE LOBBIES",
		id = ID_RFA_BROWSE,
	},
}

local Rfa_browser_thread_handle = INVALID_THREAD_HANDLE
local Rfa_browser_labels = ""

local Num_players_in_party = 0

local Party_monitoring_thread_handle = INVALID_THREAD_HANDLE
local Start_matchmaking_thread_handle = INVALID_THREAD_HANDLE
local Create_online_lobby_thread_handle = INVALID_THREAD_HANDLE
local Leave_online_lobby_thread_handle = INVALID_THREAD_HANDLE

function lobby_online_init()

	-- Set the hint bar values
	if ui_mp_lobby_rfa_anarchy() then
		Mp_lobby_hint_bar:set_header("ANARCHY")	-- RFA-Mod: Anarchy online (the loader's rfa_anarchy)
		Vdo_base_object:new("map_label"):set_text("MAP")	-- RFA-Mod: a map, not a mission
	else
		Mp_lobby_hint_bar:set_header("MENU_EXTERMINATION")
	end

	online_build_menu(Global_last_lobby_option)

	if is_xbox() then
		Party_monitoring_thread_handle = thread_new("monitor_party_players");
	end
end

-- RFA-Mod: the lobby browser's list: the open Anarchy lobbies Steam has listed (the host's name, players/limit), then
-- REFRESH; and its labels, to see when it changes.
function lobby_online_rfa_browser_data()
	local data = {}
	local labels = ""
	for i = 1, RFA_BROWSER_MAX do
		local there, label = rfa_lobby(i)
		if not there then
			break
		end
		data[#data + 1] = { type = TYPE_BUTTON, label = label, id = ID_RFA_LOBBY_BASE + i }
		labels = labels .. label .. ";"
	end
	if #data == 0 then
		data[1] = { type = TYPE_BUTTON, label = "SEARCHING FOR LOBBIES...", id = ID_RFA_REFRESH }
	end
	data[#data + 1] = { type = TYPE_BUTTON, label = "REFRESH", id = ID_RFA_REFRESH }
	return data, labels
end

function lobby_online_rfa_show_browser(selection)
	local data, labels = lobby_online_rfa_browser_data()
	Rfa_browser_labels = labels
	if selection > #data then
		selection = #data
	end
	ui_mp_lobby_set_current_menu_data(data, selection, RFA_BROWSER_TIER)
	Mp_lobby_hint_bar:set_value("BROWSE LOBBIES")
end

-- (the list as Steam's answer comes in, and as lobbies open and fill)
function lobby_online_rfa_browser_thread()
	while Mp_lobby_current_tier == RFA_BROWSER_TIER do
		delay(1)
		if Mp_lobby_current_tier == RFA_BROWSER_TIER then
			local data, labels = lobby_online_rfa_browser_data()
			if labels ~= Rfa_browser_labels then
				lobby_online_rfa_show_browser(Mp_lobby_list:get_selection())
			end
		end
	end
	Rfa_browser_thread_handle = INVALID_THREAD_HANDLE
end

function lobby_online_cleanup()
	if INVALID_THREAD_HANDLE ~= Rfa_browser_thread_handle then	-- RFA-Mod
		thread_kill(Rfa_browser_thread_handle)
		Rfa_browser_thread_handle = INVALID_THREAD_HANDLE
	end
	if INVALID_THREAD_HANDLE ~= Start_matchmaking_thread_handle then
		thread_kill(Start_matchmaking_thread_handle)
		Start_matchmaking_thread_handle = INVALID_THREAD_HANDLE
	end

	if INVALID_THREAD_HANDLE ~= Create_online_lobby_thread_handle then
		thread_kill(Create_online_lobby_thread_handle)
		Create_online_lobby_thread_handle = INVALID_THREAD_HANDLE
	end

	if INVALID_THREAD_HANDLE ~= Leave_online_lobby_thread_handle then
		thread_kill(Leave_online_lobby_thread_handle)
		Leave_online_lobby_thread_handle = INVALID_THREAD_HANDLE
	end
	
	if Party_monitoring_thread_handle ~= INVALID_THREAD_HANDLE then
		thread_kill(Party_monitoring_thread_handle)
		Party_monitoring_thread_handle = INVALID_THREAD_HANDLE
	end
end

-- RFA-Mod: the host's list has the enemy set under the starting wave (ui_mp_lobby_rfa_add_enemy_set).
function get_host_online_lobby_data()
	if ui_mp_lobby_rfa_anarchy() then
		-- RFA-Mod: Anarchy's own list, and friends to invite
		local list = ui_mp_lobby_rfa_anarchy_list()
		local start = list[#list]
		list[#list] = Mp_lobby_options_data.invite_friends
		list[#list + 1] = start
		return list
	end
	return ui_mp_lobby_rfa_add_enemy_set(get_host_online_lobby_data_stock())
end

function get_host_online_lobby_data_stock()

	if is_xbox() then
	
		local num_players_in_party = multi_player_get_num_players_in_party()

		if num_players_in_party >= 2 then

			return {
						Mp_lobby_options_data.mission,
						Mp_lobby_options_data.difficulty,
						--Mp_lobby_options_data.lighting,
						Mp_lobby_options_data.starting_wave,
						Mp_lobby_options_data.upgrades,
						Mp_lobby_options_data.customization,
						Mp_lobby_options_data.options,
						Mp_lobby_options_data.invite_friends,
						Mp_lobby_options_data.invite_party_to_game,
						--Mp_lobby_options_data.show_sessions_ui,
						Mp_lobby_options_data.start_game,
					}
		else
			return {
						Mp_lobby_options_data.mission,
						Mp_lobby_options_data.difficulty,
						--Mp_lobby_options_data.lighting,
						Mp_lobby_options_data.starting_wave,
						Mp_lobby_options_data.upgrades,
						Mp_lobby_options_data.customization,
						Mp_lobby_options_data.options,
						Mp_lobby_options_data.invite_friends,
						--Mp_lobby_options_data.invite_to_party,
						Mp_lobby_options_data.start_game,
					}
		end
	else
		if rf4_mp_is_lobby_private() then

			return {
						Mp_lobby_options_data.mission,
						Mp_lobby_options_data.difficulty,
						--Mp_lobby_options_data.lighting,
						Mp_lobby_options_data.starting_wave,
						Mp_lobby_options_data.upgrades,
						Mp_lobby_options_data.customization,
						Mp_lobby_options_data.options,
						Mp_lobby_options_data.invite_friends,
						Mp_lobby_options_data.start_game,
					}
		else
			return {
						Mp_lobby_options_data.mission,
						Mp_lobby_options_data.difficulty,
						--Mp_lobby_options_data.lighting,
						Mp_lobby_options_data.starting_wave,
						Mp_lobby_options_data.upgrades,
						Mp_lobby_options_data.customization,
						Mp_lobby_options_data.options,
						Mp_lobby_options_data.invite_friends,
						Mp_lobby_options_data.start_game,
					}
		end
	end
end

function get_client_online_lobby_data()

	if is_xbox() then
		local num_players_in_party = multi_player_get_num_players_in_party()

		if num_players_in_party >= 2 then
			return {
				Mp_lobby_options_data.upgrades,
				Mp_lobby_options_data.customization,
				Mp_lobby_options_data.options,
				Mp_lobby_options_data.invite_friends,
				Mp_lobby_options_data.invite_party_to_game,
				--Mp_lobby_options_data.show_sessions_ui,
			}
		else
			return {
				Mp_lobby_options_data.upgrades,
				Mp_lobby_options_data.customization,
				Mp_lobby_options_data.options,
				Mp_lobby_options_data.invite_friends,
				--Mp_lobby_options_data.invite_to_party,
			}
		end
	elseif ui_mp_lobby_rfa_anarchy() then
		return ui_mp_lobby_rfa_client_list({	-- RFA-Mod: Anarchy has no upgrades (its camos and reticles are in CUSTOMIZATION); the map vote first while it's on
			Mp_lobby_options_data.invite_friends,
			Mp_lobby_options_data.customization,
			Mp_lobby_options_data.options,
		})
	else
		return {
			Mp_lobby_options_data.invite_friends,
			Mp_lobby_options_data.upgrades,
			Mp_lobby_options_data.customization,
			Mp_lobby_options_data.options,
		}
	end
end

function get_root_online_lobby_data()

	if is_xbox() then
		local num_players_in_party = multi_player_get_num_players_in_party()

		if num_players_in_party >= 2 then
			return {
				Root_online_menu.start_matchmaking,
				Root_online_menu.public_game,
				Root_online_menu.private_game,
				Root_online_menu.show_sessions,
			}
		else
			return {
				Root_online_menu.start_matchmaking,
				Root_online_menu.public_game,
				Root_online_menu.private_game,
			}
		end
	elseif ui_mp_lobby_rfa_anarchy() and rfa_lobby ~= nil then
		return {
			Root_online_menu.rfa_quick_match,
			Root_online_menu.rfa_browse,
			Root_online_menu.public_game,
			Root_online_menu.private_game,
		}
	elseif is_ps3() then
		return {
			Root_online_menu.start_matchmaking,
			Root_online_menu.public_game,
			Root_online_menu.private_game,
			Root_online_menu.check_messages,
		}
	else
		return {
			Root_online_menu.start_matchmaking,
			Root_online_menu.public_game,
			Root_online_menu.private_game,
		}
	end

end

function lobby_online_button_a(event, acceleration)
	-- Get the ID for the selection, if any
	local selected_id = Mp_lobby_list:get_id()

	-- RFA-Mod: Anarchy's lobby browser
	if selected_id == ID_RFA_BROWSE then
		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rfa_lobbies_refresh()
		lobby_online_rfa_show_browser(1)
		if Rfa_browser_thread_handle == INVALID_THREAD_HANDLE then
			Rfa_browser_thread_handle = thread_new("lobby_online_rfa_browser_thread")
		end
		return
	elseif selected_id == ID_RFA_REFRESH then
		play_ui_sound( "INT_SELECT" )
		rfa_lobbies_refresh()
		return
	elseif selected_id ~= nil and selected_id > ID_RFA_LOBBY_BASE and selected_id <= ID_RFA_LOBBY_BASE + RFA_BROWSER_MAX then
		play_ui_sound( "INT_SELECT" )
		rfa_lobby_join(selected_id - ID_RFA_LOBBY_BASE)
		return
	end

	-- Root menu
	if selected_id == ID_START_MATCHMAKING then

		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_option = Mp_lobby_list:get_selection()

		-- Start a thread checking if we are done matchmaking.
		if not matchmaking_thread_running() then
			Start_matchmaking_thread_handle = thread_new("start_matchmaking_thread");
		end

	elseif selected_id == ID_CHECK_MESSAGES then

		play_ui_sound( "INT_SELECT" )
		rf4_mp_lobby_check_messages()
		MP_lobby_online_wait_for_platform_ui_to_close_thread_id = thread_new("lobby_wait_for_platform_ui_to_close")

	elseif selected_id == ID_HOST_PUBLIC_GAME then

		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		if not create_online_lobby_thread_running() then
			Create_online_lobby_thread_handle = thread_new("create_online_lobby_thread", false, false);
		end

	elseif selected_id == ID_HOST_PRIVATE_GAME then

		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		if not create_online_lobby_thread_running() then
			Create_online_lobby_thread_handle = thread_new("create_online_lobby_thread", false, true);
		end

	elseif selected_id == ID_PLAYER_UPGRADES then
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end

		play_ui_sound( "INT_SELECT" )
		-- Switching to an upgrade screen, save out the tier and value for when we come back
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = Mp_lobby_list:get_selection()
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
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end

		play_ui_sound( "INT_SELECT" )
		-- Switching to an upgrade screen, save out the tier and value for when we come back
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_mp_badge_select")
		return true;

	elseif selected_id == ID_OPTIONS then
		play_ui_sound( "INT_SELECT" )
		ui_mp_lobby_set_current_menu_data(Mp_lobby_game_options_data, 1, MP_OPTIONS_TIER)

	elseif selected_id == ID_START_GAME then
		play_ui_sound( "INT_SELECT" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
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

	elseif selected_id == ID_RFA_MATCH_OPTIONS then
		-- RFA-Mod: Anarchy's match options, a list of their own
		play_ui_sound( "INT_SELECT" )
		ui_mp_lobby_set_current_menu_data(ui_mp_lobby_rfa_match_options_list(), 1, RFA_MATCH_OPTIONS_TIER)

	elseif selected_id == ID_RFA_CAMOS then
		ui_mp_lobby_rfa_camos_open()	-- RFA-Mod: Anarchy's weapon camos, a list of their own

	elseif selected_id >= ID_RFA_CAMO_ITEM and selected_id <= ID_RFA_CAMO_ITEM + 40 then
		ui_mp_lobby_rfa_camos_select(selected_id)	-- RFA-Mod: buy or equip

	elseif selected_id == ID_INVITE_FRIENDS then
		play_ui_sound( "INT_SELECT" )
		multi_player_show_friends_ui()
		
	elseif selected_id == ID_INVITE_TO_PARTY then
		play_ui_sound( "INT_SELECT" )
		multi_player_show_invite_to_party_ui()
		
	elseif selected_id == ID_INVITE_PARTY_TO_GAME then
		play_ui_sound( "INT_SELECT" )
		multi_player_invite_party_to_game()
		
	elseif selected_id == ID_SHOW_SESSIONS_UI then
		play_ui_sound( "INT_SELECT" )
		multi_player_show_sessions_ui()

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
end

-- Assume we're not at the root menu here
function lobby_online_button_b(event, acceleration)
	local last_selection = 0

	if Mp_lobby_current_tier == HOST_GAME_TIER then
		-- Warning popup
		rf4_popup_create("MENU_LEAVE_PARTY", "lobby_online_lobby_exit", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)

	elseif Mp_lobby_current_tier == CLIENT_GAME_TIER then
		-- Warning popup
		rf4_popup_create("MENU_LEAVE_PARTY", "lobby_online_lobby_exit", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)

	elseif Mp_lobby_current_tier == MP_OPTIONS_TIER then
		-- Set the screen data to the list data
		Mp_lobby_game_options_data = Mp_lobby_list:return_data()

		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_host_online_lobby_data(), ID_OPTIONS)
		else
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_client_online_lobby_data(), ID_OPTIONS)
		end
		online_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_BROWSER_TIER then
		-- RFA-Mod: back from the lobby browser to the root menu
		online_build_menu(ui_mp_lobby_find_selection_for_data_id(get_root_online_lobby_data(), ID_RFA_BROWSE))

	elseif Mp_lobby_current_tier == RFA_MATCH_OPTIONS_TIER then
		-- RFA-Mod: back from Anarchy's match options (their values are kept in their own tables)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		last_selection = ui_mp_lobby_find_selection_for_data_id(get_host_online_lobby_data(), ID_RFA_MATCH_OPTIONS)
		online_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_CUSTOMIZE_TIER then
		-- RFA-Mod: back from Anarchy's CUSTOMIZATION list (the host's or a joiner's)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_host_online_lobby_data(), ID_CUSTOMIZATION)
		else
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_client_online_lobby_data(), ID_CUSTOMIZATION)
		end
		online_build_menu(last_selection)

	elseif Mp_lobby_current_tier == RFA_CAMOS_TIER then
		-- RFA-Mod: back from Anarchy's CAMOS (the host's list or a joiner's)
		play_ui_sound( "INT_BACK" )
		Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
		if mp_is_host() then
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_host_online_lobby_data(), ID_RFA_CAMOS)
		else
			last_selection = ui_mp_lobby_find_selection_for_data_id(get_client_online_lobby_data(), ID_RFA_CAMOS)
		end
		online_build_menu(last_selection)
	end
end

function online_build_menu(menu_selection_idx)

	local salvage_group = Vdo_base_object:new("salvage_group")

	if multi_in_a_lobby() then
	
		salvage_group:set_visible(true)

		if rf4_mp_is_lobby_private() then
			Mp_lobby_hint_bar:set_value("MENU_LOBBY_PRIVATE")
		else
			Mp_lobby_hint_bar:set_value("MENU_LOBBY_PUBLIC")
		end

		ui_mp_lobby_get_basic_settings()

		-- Draw the list options
		if Global_last_lobby_tier == MP_OPTIONS_TIER then
			ui_mp_lobby_set_current_menu_data(Mp_lobby_game_options_data, Global_last_lobby_option, Global_last_lobby_tier)

		elseif mp_is_host() then
		
			local host_online_lobby_data = get_host_online_lobby_data()

			local starting_wave_idx = ui_mp_lobby_find_selection_for_data_id(host_online_lobby_data, ID_STARTING_WAVE)
			if host_online_lobby_data[starting_wave_idx] ~= nil and host_online_lobby_data[starting_wave_idx].id == ID_STARTING_WAVE then	-- RFA-Mod: (Anarchy's list has none)
				host_online_lobby_data[starting_wave_idx].max = min(30, rf4_mp_lobby_get_infestation_highest_contiguous_wave() + 1);
				ui_mp_lobby_rfa_cap_waves()	-- RFA-Mod: an Extermination level's waves, after the game's own maximum
			end
		
			menu_selection_idx = menu_selection_idx or #host_online_lobby_data -- if no selection is specified, start at the bottom
			ui_mp_lobby_set_current_menu_data(host_online_lobby_data, menu_selection_idx, HOST_GAME_TIER)
			ui_mp_lobby_show_client_group(false)
			ui_mp_lobby_show_wave_table(true)

		else
			menu_selection_idx = menu_selection_idx or 1 -- if no selection is specified, start at the top
			ui_mp_lobby_set_current_menu_data(get_client_online_lobby_data(), menu_selection_idx, CLIENT_GAME_TIER)
			ui_mp_lobby_show_client_group(true)
			ui_mp_lobby_show_wave_table(true)
		end
	else
	
		salvage_group:set_visible(false)

		Mp_lobby_hint_bar:set_value("NETWORK_PLATFORM_NAME")
		menu_selection_idx = menu_selection_idx or ui_mp_lobby_find_selection_for_data_id(get_root_online_lobby_data(), ID_START_MATCHMAKING) -- if no selection is specified, start at the top.
		ui_mp_lobby_set_current_menu_data(get_root_online_lobby_data(), menu_selection_idx, MP_LOBBY_ROOT_TIER)
	end
end

function lobby_online_kicked_from_lobby()
	lobby_online_lobby_exit(1)
end

function lobby_online_migrate_failed()
	lobby_online_lobby_exit(1)
end

function lobby_online_migration(became_host)
	if became_host and CLIENT_GAME_TIER == Mp_lobby_current_tier then
		online_build_menu(nil)
	end
end

function ui_mp_lobby_online_joined_from_invite()
	if not create_online_lobby_thread_running() then
		if Mp_lobby_list.open then
			Mp_lobby_list:button_b()
		end

		rf4_popup_close()
		rf4_popup_create("MENU_CONNECTING", "online_lobby_create_quit", {"MENU_CANCEL"}, 1)
		Create_online_lobby_thread_handle = thread_new("join_online_lobby_thread");
	end
end

function lobby_online_lobby_exit(return_value)
	if return_value == 1 then
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_mouse_input_tracker:remove_all()
		end

		if leave_online_lobby_thread_running() ~= true then
			Leave_online_lobby_thread_handle = thread_new("leave_online_lobby_thread");
		end
	end
end

function leave_online_lobby_thread()
	-- Leaving an online lobby is not instant so we have to wait for it to complete.
	rf4_mp_lobby_leave_lobby()

	local show_disconnecting = false
	if multi_in_a_lobby() then
		rf4_mp_show_disconnecting()
		show_disconnecting = true
	end

	while multi_in_a_lobby() do
		delay(.05)
	end

	if show_disconnecting then
		rf4_mp_hide_disconnecting() -- Close the "disconnecting" popup we created
	end

	local last_selection = ui_mp_lobby_find_selection_for_data_id(get_root_online_lobby_data(), ID_START_MATCHMAKING)
	online_build_menu(last_selection)
	Global_last_lobby_tier = MP_LOBBY_ROOT_TIER
end

function leave_online_lobby_thread_running()
	if Leave_online_lobby_thread_handle ~= INVALID_THREAD_HANDLE then
		if thread_check_done(Leave_online_lobby_thread_handle) then
			Leave_online_lobby_thread_handle = INVALID_THREAD_HANDLE
		end
	end

	return Leave_online_lobby_thread_handle ~= INVALID_THREAD_HANDLE
end

function join_online_lobby_thread()
	while not multi_in_a_lobby() and not multi_lobby_is_none() do
		delay(.05)
	end

	rf4_popup_close() -- Close the "connecting" popup we created

	if not multi_in_a_lobby() then
		local join_status = rf4_mp_lobby_get_last_join_status()
		
		local message = "MENU_COULD_NOT_CONNECT"
		
		if join_status == "session_full" then
			message = "MENU_GAME_SESSION_FULL"
		end

		rf4_popup_create(message, "", {"MENU_OK"}, 1)
	end

	online_build_menu(nil)
end

function create_online_lobby_thread(syslink_lobby, private_lobby)
	rf4_mp_create_lobby(syslink_lobby, private_lobby)

	rf4_popup_create("MENU_CONNECTING", "online_lobby_create_quit", {"MENU_CANCEL"}, 1)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(false)
	end
	
	Mp_lobby_input_tracker:subscribe(false)


	while not multi_in_a_lobby() and not multi_lobby_is_none() do
		delay(.05)
	end
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	Mp_lobby_input_tracker:subscribe(true)

	rf4_popup_close() -- Close the "connecting" popup we created
	online_build_menu(nil)
	
	if multi_lobby_is_none() then
		rf4_popup_create("MENU_CONNECTION_LOST_MP", "", {"MENU_OK"})
	end
end

function online_lobby_create_quit(return_value)
	if return_value == 1 then
	
		-- Rebuild the menu here. We could have been in an online lobby an canceled a connect to a different lobby.
		-- That would leave us in the wrong lobby interface state with no actual lobby.
		online_build_menu(nil)
	
		lobby_online_cleanup()

		-- Stop trying to create a lobby
		rf4_mp_lobby_leave_lobby()
		
		if Mp_mouse_input_tracker ~= 0 then
			Mp_mouse_input_tracker:subscribe(true)
		end
		
		Mp_lobby_input_tracker:subscribe(true)
	end
end

function create_online_lobby_thread_running()
	if Create_online_lobby_thread_handle ~= INVALID_THREAD_HANDLE then
		if thread_check_done(Create_online_lobby_thread_handle) then
			Create_online_lobby_thread_handle = INVALID_THREAD_HANDLE
		end
	end

	return Create_online_lobby_thread_handle ~= INVALID_THREAD_HANDLE
end

function start_matchmaking_thread()
	-- Start matchmaking
	rf4_mp_lobby_online_start_matchmaking()
	rf4_popup_create("MENU_MATCHMAKING", "matchmaking_quit", {"MENU_CANCEL"}, 1)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(false)
	end
	
	Mp_lobby_input_tracker:subscribe(false)

	while rf4_mp_lobby_matchmaking_is_matchmaking() do
		delay(.05)
	end
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	Mp_lobby_input_tracker:subscribe(true)

	rf4_popup_close() -- Close the "matchmaking" popup we created

	online_build_menu(nil)
end

function matchmaking_quit(return_value)
	if return_value == 1 then
		lobby_online_cleanup()
		rf4_mp_lobby_online_quit_matchmaking()

		if Mp_mouse_input_tracker ~= 0 then
			Mp_mouse_input_tracker:subscribe(true)
		end
		
		Mp_lobby_input_tracker:subscribe(true)
	end
end

function matchmaking_thread_running()
	if Start_matchmaking_thread_handle ~= INVALID_THREAD_HANDLE then
		if thread_check_done(Start_matchmaking_thread_handle) then
			Start_matchmaking_thread_handle = INVALID_THREAD_HANDLE
		end
	end

	return Start_matchmaking_thread_handle ~= INVALID_THREAD_HANDLE
end

function monitor_party_players()
	while true do
			local current_num_players_in_party = multi_player_get_num_players_in_party()
			if (Num_players_in_party >= 2 and current_num_players_in_party < 2) or (Num_players_in_party < 2 and current_num_players_in_party >= 2) then
				online_build_menu(Mp_lobby_list:get_selection())
			end
			Num_players_in_party = current_num_players_in_party
		delay(.5)
	end
end

-- shut off input until platform ui closes
function lobby_wait_for_platform_ui_to_close()
	Mp_lobby_input_tracker:subscribe(false)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(false)
	end
	
	while rf4_is_platform_ui_open() == false do
		delay( 0.1 )
	end

	while rf4_is_platform_ui_open() == true do
		delay( 0.1 )
	end

	Mp_lobby_input_tracker:subscribe(true)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	MP_lobby_online_wait_for_platform_ui_to_close_thread_id = INVALID_THREAD_HANDLE
end
