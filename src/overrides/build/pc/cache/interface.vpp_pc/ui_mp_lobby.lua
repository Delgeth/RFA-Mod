------------------------
-- External Constants --
------------------------
ID_PLAYER_UPGRADES	= 1
ID_INVITE_FRIENDS		= 2
ID_PRIVATE_SLOTS		= 3
ID_CUSTOMIZATION		= 4
ID_OPTIONS				= 5
ID_START_GAME			= 6
ID_MISSION				= 7
ID_DIFFICULTY 			= 8
ID_STARTING_WAVE		= 9
ID_LIGHTING				= 10
ID_INVITE_TO_PARTY		= 11
ID_INVITE_PARTY_TO_GAME = 12
ID_ENEMY_SET			= 13	-- RFA-Mod
ID_RFA_TIME_LIMIT		= 14	-- RFA-Mod: Anarchy
ID_RFA_KILL_LIMIT		= 15	-- RFA-Mod: Anarchy
ID_RFA_BOT_COUNT		= 16	-- RFA-Mod: Anarchy
ID_RFA_WEAPON			= 17	-- RFA-Mod: Anarchy
ID_RFA_MATCH_OPTIONS	= 18	-- RFA-Mod: Anarchy
ID_RFA_RESPAWN_TIME		= 19	-- RFA-Mod: Anarchy
ID_RFA_COMPASS			= 20	-- RFA-Mod: Anarchy
ID_RFA_CAMOS			= 21	-- RFA-Mod: Anarchy
ID_RFA_CAMO_ITEM		= 200	-- RFA-Mod: Anarchy's CAMOS, 200 + the camo (the loader's rfa_anarchy_camo; 200 none)

-- Tiers
MP_LOBBY_ROOT_TIER	= 1	-- Must match the initial value in rfg_ui_globals
FIND_GAME_TIER			= 2
HOST_GAME_TIER			= 3	-- Tiers starting here will show the lobby module and level image
CLIENT_GAME_TIER		= 4
MP_OPTIONS_TIER		= 5
RFA_MATCH_OPTIONS_TIER	= 6	-- RFA-Mod: Anarchy's MATCH OPTIONS
RFA_CAMOS_TIER			= 7	-- RFA-Mod: Anarchy's CAMOS

------------------------
-- Internal Constants --
------------------------
local INVALID_FOCUS		= -1
local FOCUS_MENU		= 1
local FOCUS_PLAYERS		= 2

local MODE_ONLINE		= 1
local MODE_SYSLINK		= 2

-- Really big so they don't conflict with anything else
local ID_OPTIONS_CONTROLLERS		= 1001
local ID_OPTIONS_GAMEPLAY			= 1002
local ID_OPTIONS_AUDIO				= 1003
local ID_OPTIONS_VIDEO				= 1004

-------------------
-- External Data --
-------------------

Mp_lobby_options_data = {
	mission = {
		type = TYPE_BUTTON,
		label = "MENU_MP_MISSION_SELECT",
		id = ID_MISSION,
	},
	difficulty = {
		type = TYPE_TOGGLE,
		label = "MENU_DIFFICULTY",
		options = {"MENU_CASUAL", "MENU_NORMAL", "MENU_HARD", "MENU_INSANE"},
		current_value = 1,
		id = ID_DIFFICULTY,
	},
	lighting = {
		type = TYPE_TOGGLE,
		label = "MENU_LIGHTING",
		options = {"MENU_RANDOM", "MENU_LIGHT", "MENU_DARK"},
		current_value = 2,
		id = ID_LIGHTING,
	},
	upgrades = {
		type = TYPE_BUTTON,
		label = "MENU_UPGRADES",
		id = ID_PLAYER_UPGRADES,
	},
	invite_friends = {
		type = TYPE_BUTTON,
		label = "MENU_INVITE_FRIENDS",
		id = ID_INVITE_FRIENDS,
	},
	private_slots = {
		type = TYPE_TOGGLE,
		label = "MENU_PRIVATE_SLOTS",
		options = {"0","1","2","3"},
		current_value = 1,
		id = ID_PRIVATE_SLOTS,
	},
	customization = {
		type = TYPE_BUTTON,
		label = "MENU_CUSTOMIZATION",
		id = ID_CUSTOMIZATION,
	},
	options = {
		type = TYPE_BUTTON,
		label = "MENU_OPTIONS",
		id = ID_OPTIONS,
	},
	start_game = {
		type = TYPE_BUTTON,
		label = "MENU_LAUNCH_GAME",
		id = ID_START_GAME,
	},
	starting_wave = {
		type = TYPE_SLIDER,
		label = "MENU_STARTING_WAVE",
		min = 1,
		max = 1,
		limit = 30,
		step = 1,
		current_value = 1,
		display = "MENU_WAVE",
		id = ID_STARTING_WAVE,
	},
	-- RFA-Mod: who the waves are made of (the loader's rfa_infestation_enemy_set: 1 aliens, 2 cultists)
	enemy_set = {
		type = TYPE_TOGGLE,
		label = "ENEMY SET",
		options = {"ALIENS", "CULTISTS"},
		current_value = 1,
		id = ID_ENEMY_SET,
	},
	-- RFA-Mod: Anarchy's limits (the loader's rfa_anarchy_settings, as the match starts)
	rfa_time_limit = {
		type = TYPE_SLIDER,
		label = "TIME LIMIT",
		min = 1,
		max = 30,
		limit = 30,
		step = 1,
		current_value = 10,
		display = "minutes",
		id = ID_RFA_TIME_LIMIT,
	},
	rfa_kill_limit = {
		type = TYPE_SLIDER,
		label = "KILL LIMIT",
		min = 5,
		max = 50,
		limit = 50,
		step = 5,
		current_value = 15,
		id = ID_RFA_KILL_LIMIT,
	},
	-- RFA-Mod: Anarchy's respawn time (the players' and the bots')
	rfa_respawn_time = {
		type = TYPE_SLIDER,
		label = "RESPAWN TIME",
		min = 1,
		max = 15,
		limit = 15,
		step = 1,
		current_value = 5,
		display = "seconds",
		id = ID_RFA_RESPAWN_TIME,
	},
	-- RFA-Mod: Anarchy's compass (the HUD's strip at the top of the screen)
	rfa_compass = {
		type = TYPE_TOGGLE,
		label = "COMPASS",
		options = {"ON", "OFF"},
		current_value = 1,
		id = ID_RFA_COMPASS,
	},
	-- RFA-Mod: Anarchy's bots (they fill the player slots) and the weapon everyone's given (the loader's kWeapons)
	rfa_bot_count = {
		type = TYPE_SLIDER,
		label = "BOTS",
		min = 0,
		max = 24,
		limit = 24,
		step = 1,
		current_value = 0,	-- (off unless chosen)
		id = ID_RFA_BOT_COUNT,
	},
	rfa_match_options = {
		type = TYPE_BUTTON,
		label = "MATCH OPTIONS",
		id = ID_RFA_MATCH_OPTIONS,
	},
	-- RFA-Mod: Anarchy's weapon camos (cosmetic, bought with Anarchy's salvage; each player's own)
	rfa_camos = {
		type = TYPE_BUTTON,
		label = "CAMOS",
		id = ID_RFA_CAMOS,
	},
	rfa_weapon = {
		type = TYPE_TOGGLE,
		label = "WEAPON",
		options = {"STANDARD", "MAGNET GUN", "RAIL DRIVER", "NANO RIFLE", "PLASMA THROWER", "ROCKET LAUNCHER", "SHOTGUN", "SLEDGEHAMMER", "CHARGE CANNON", "SINGULARITY"},
		current_value = 1,
		id = ID_RFA_WEAPON,
	},
	invite_to_party = {
		type = TYPE_BUTTON,
		label = "PLT_MENU_INVITE_TO_PARTY",
		id = ID_INVITE_TO_PARTY,
	},
	invite_party_to_game = {
		type = TYPE_BUTTON,
		label = "PLT_MENU_INVITE_PARTY_TO_GAME",
		id = ID_INVITE_PARTY_TO_GAME,
	},
}

Mp_lobby_game_options_data = {
	{
		type = TYPE_BUTTON,
		label = "MENU_CONTROLS",
		id = ID_OPTIONS_CONTROLLERS,
	},
	{
		type = TYPE_BUTTON,
		label = "MENU_GAMEPLAY",
		id = ID_OPTIONS_GAMEPLAY,
	},
	{
		type = TYPE_BUTTON,
		label = "MENU_AUDIO",
		id = ID_OPTIONS_AUDIO,
	},
	{
		type = TYPE_BUTTON,
		label = "MENU_VIDEO",
		id = ID_OPTIONS_VIDEO,
	},
}

-------------------
-- Internal Data --
-------------------
local Mode_callbacks = {
	[MODE_ONLINE] = {
		init			= lobby_online_init,
		cleanup		= lobby_online_cleanup,
		migration	= lobby_online_migration,
		kicked_from_lobby = lobby_online_kicked_from_lobby,
		migrate_failed = lobby_online_migrate_failed,
		button_a		= lobby_online_button_a,
		button_b		= lobby_online_button_b,
	},
	[MODE_SYSLINK] = {
		init			= lobby_syslink_init,
		cleanup		= lobby_syslink_cleanup,
		migration	= lobby_syslink_migration,
		kicked_from_lobby = lobby_syslink_kicked_from_lobby,
		migrate_failed = lobby_syslink_migrate_failed,
		button_a		= lobby_syslink_button_a,
		button_b		= lobby_syslink_button_b,
	},
}

----------------------
-- External Globals --
----------------------
Mp_lobby_input_tracker = 0
Mp_mouse_input_tracker = 0

Mp_lobby_hint_bar = 0
Mp_lobby_list = 0

Mp_list_highlight_enabled = true

Mp_lobby_current_tier = MP_LOBBY_ROOT_TIER

Mp_infestation_levels = {}
Mp_infestation_tiers = {}

MP_lobby_online_wait_for_platform_ui_to_close_thread_id = INVALID_THREAD_HANDLE

----------------------
-- Internal Globals --
----------------------
local Focus = INVALID_FOCUS
local Mode = MODE_ONLINE
local Video_animation
local Grid_is_open = false
local Animated_in = false
local Reversed_out = true
local Player_list_watch_thread = INVALID_THREAD_HANDLE
local UI_mp_lobby_handle = INVALID_VDO_HANDLE

local Client_group
local Client_map_text
local Client_difficulty_text
local Client_wave_text

local Map_group

local Wave_table
local Waves_completed = {}

local Scrolling_texts = {}

local Hint_data_no_defaults = {"ui_xbox_b", "MENU_BACK"}

--local Pc_chat_lines = {}
--local Pc_chat_input_area
--local Pc_chat_input_text
local Pc_chat

-- Helper function for mode callbacks
local function invoke_mode_callback(callback_name, ...)
	local mode_callbacks = Mode_callbacks[Mode]

	if mode_callbacks and mode_callbacks[callback_name] then
		-- Callback exists, go ahead and invoke it
		mode_callbacks[callback_name](...)
	end
end

function ui_mp_lobby_init()
	-- Subscribe to the button presses we need
	Mp_lobby_input_tracker = Vdo_input_tracker:new()
	Mp_lobby_input_tracker:add_input("menu_select",	"ui_mp_lobby_button_a",	50)
	Mp_lobby_input_tracker:add_input("menu_cancel",	"ui_mp_lobby_button_b",	50)
	Mp_lobby_input_tracker:add_input("nav_up",		"ui_mp_lobby_nav_up",		50)
	Mp_lobby_input_tracker:add_input("nav_down",		"ui_mp_lobby_nav_down",	50)
	Mp_lobby_input_tracker:add_input("nav_left",		"ui_mp_lobby_nav_left",	50)
	Mp_lobby_input_tracker:add_input("nav_right",	"ui_mp_lobby_nav_right",	50)
	Mp_lobby_input_tracker:subscribe(true)
	
	if is_pc() then
		Mp_mouse_input_tracker = Vdo_input_tracker:new()
		Mp_player_list_update_mouse_inputs = true
		
		Mp_lobby_game_options_data[1].label = "MENU_CONTROLS"
		
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_mouse_input_tracker:remove_all()
			Mp_player_list:add_mouse_input("ui_mp_lobby", Mp_player_list_mouse_input_tracker, TEXT_CHAT_INPUT_PRIORITY)
			Mp_player_list_mouse_input_tracker:subscribe(true)
		else
			Mp_player_list_mouse_input_tracker = Vdo_input_tracker:new()
		end
	end

	-- Set the initial screen title and hints
	local hint_doc_handle
	local ingame = vint_document_find("ui_background_ingame")
	local frontend = vint_document_find("ui_background_video")
	UI_mp_lobby_handle = vint_document_find("ui_mp_lobby")
	
	if ingame == 0 then
		hint_doc_handle = frontend
	else
		hint_doc_handle = ingame
	end
	Mp_lobby_hint_bar = Vdo_hint_bar:new("hint_bar", 0, hint_doc_handle)
	
	ui_mp_lobby_rfa_show_salvage()	-- RFA-Mod: (the stock lines, in a function)
	
	Map_group = Vdo_base_object:new("map_group")
	Map_group:set_visible(false)
	
	Client_group = Vdo_base_object:new("client_group")
	Client_map_text = Vdo_base_object:new("map_value")
	Client_difficulty_text = Vdo_base_object:new("difficulty_value")
	Client_wave_text = Vdo_base_object:new("wave_value")
	Client_group:set_visible(false)
	
	Wave_table = Vdo_mp_wave_table:new("wave_table")
	Wave_table:set_visible(false)
	
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")
	local hint_data = {back_button, "MENU_BACK"}
	Mp_lobby_hint_bar:set_hints(hint_data)

	-- Save lists
	Mp_lobby_list = Vdo_mega_list:new( "options_list" )

	vint_dataresponder_request("lobby_infestation_level_responder", "ui_mp_lobby_populate_infestation_levels")
--	Mp_lobby_options_data.mission.options = {}
--	for i, level in pairs(Mp_infestation_levels) do
--		Mp_lobby_options_data.mission.options[i] = level.name
--	end
	--local num_levels = #Mp_infestation_levels
	--Mp_lobby_options_data.mission.options[num_levels+1] = "MENU_MULTI_RANDOM_LEVEL"

	vint_dataresponder_request("lobby_infestation_tier_responder", "ui_mp_lobby_populate_infestation_tiers")
	
	-- Generate global scrolling texts to use
	for i = 1, 3 do
		Scrolling_texts[i] = Vdo_scrolling_text:new("scrolling_text"..i)
	end

	-- Set initial screen focus
	ui_mp_lobby_change_focus(FOCUS_MENU)
	
	-- Set up animation
	Video_animation = Vdo_anim_object:new("video_anim")
	Video_animation:stop()

	-- Call the mode
	Mode = mp_is_syslink() and MODE_SYSLINK or MODE_ONLINE
	ui_mp_lobby_rfa_restore()	-- RFA-Mod: Anarchy's MATCH OPTIONS as they were
	invoke_mode_callback("init")
	
	-- Start the player list watch thread
	Player_list_watch_thread = thread_new("ui_mp_lobby_watch_player_list")
	-- (always: a player who joins an Anarchy lobby online gets Anarchy turned on only once he's in, after this)
	Rfa_bot_slots_thread = thread_new("ui_mp_lobby_rfa_bot_slots")
	
	vint_dataitem_add_subscription("lobby_level_image_item", "update", "ui_mp_lobby_level_image_update")
	vint_dataitem_add_subscription("lobby_module_item", "update", "ui_mp_lobby_module_update")
	
	-- Set up the chat area for PC
	Pc_chat = Vdo_text_chat:new("chat_group")

	if is_pc() then
		for i = 1, 3 do
			vint_dataitem_add_subscription("pc_chat_display_item_" .. i, "update", "ui_mp_lobby_chat_display_update_" .. i)
		end
		vint_dataitem_add_subscription("pc_chat_input_item", "update", "ui_mp_lobby_chat_input_update")
		vint_dataitem_add_subscription("pc_chat_visible_item", "update", "ui_mp_lobby_chat_visible_update")
		
		local text_area_handle = vint_object_find("chat_input_area", Pc_chat.handle)
		Mp_mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_lobby_mouse_click", TEXT_CHAT_INPUT_PRIORITY, text_area_handle)
		Mp_mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_lobby_mouse_move", TEXT_CHAT_INPUT_PRIORITY, text_area_handle)
		Mp_mouse_input_tracker:subscribe(true)
	else
		Pc_chat:set_visible(false)
	end
end

function ui_mp_lobby_cleanup()
	invoke_mode_callback("cleanup")

	-- Nuke all button subscriptions
	Mp_lobby_input_tracker:subscribe(false)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(false)
		Mp_player_list_mouse_input_tracker:subscribe(false)
	end

	thread_kill(Player_list_watch_thread)
	thread_kill(MP_lobby_online_wait_for_platform_ui_to_close_thread_id)
	thread_kill(Rfa_bot_slots_thread)
	Rfa_bot_slots_thread = INVALID_THREAD_HANDLE
	if Mp_player_list ~= nil and Mp_player_list.rfa_set_bots ~= nil then
		Mp_player_list:rfa_set_bots({})
	end
end

function ui_mp_lobby_button_a(event, acceleration)
	if Focus == FOCUS_MENU and Mp_lobby_list:is_tween_done() then
		if not Mp_lobby_list:return_state() then
			-- Set the current highlighted index as the selected index
			local highlight_idx = Mp_lobby_list:get_highlight_index()
			Mp_lobby_list:set_selection(highlight_idx)
		end
		
		if is_pc() then
			if not Mp_lobby_list:return_state() then
				local data = Mp_lobby_list:return_selected_data()
				-- Sliders on PC should have nothing on the hint bar
				if data.type == TYPE_SLIDER then
					Mp_lobby_hint_bar:set_hints()
				end
			else
				-- Otherwise only show "BACK" on hint bar
				Mp_lobby_hint_bar:set_hints(Hint_data_no_defaults)
			end
			
			Mp_lobby_hint_bar:update_mouse_inputs("ui_mp_lobby", Mp_mouse_input_tracker)
		end
		
		-- Pass through to the mode
		invoke_mode_callback("button_a", event, acceleration)

	elseif Focus == FOCUS_PLAYERS then
		Mp_lobby_hint_bar:set_hints()
		Mp_player_list:select_player()
		play_ui_sound( "INT_SELECT" )
		
		if Mp_player_list_mouse_input_tracker ~= 0 then
			Mp_player_list_update_mouse_inputs = false
			Mp_player_list_mouse_input_tracker:subscribe(false)
		end
	end
end

function ui_mp_lobby_button_b(event, acceleration)
	-- Force the highlight away from the player area
	ui_mp_lobby_change_focus(FOCUS_MENU)
	
	--get the state of the list
	local is_list_open = Mp_lobby_list:return_state()

	if Mp_lobby_current_tier ~= MP_LOBBY_ROOT_TIER then
		if Grid_is_open == true then
			Mp_lobby_list:set_property("visible",true)
			Grid_is_open = false
			return
		end
		if is_list_open then
			--pass off the input to the list
			Mp_lobby_list:button_b()
			local map_image = Vdo_base_object:new("map_image", 0, UI_mp_lobby_handle)
			map_image:set_alpha( 1.0 )
			Mp_player_list:set_alpha( 1.0 )
			play_ui_sound( "INT_BACK" )
			
			if is_pc() then
				-- Always restore the "BACK" button on the hint bar
				Mp_lobby_hint_bar:set_hints(Hint_data_no_defaults)
				
				Mp_lobby_hint_bar:update_mouse_inputs("ui_mp_lobby", Mp_mouse_input_tracker)
			end
		elseif Mp_lobby_list:is_tween_done() then
			-- Pass through to the mode
			invoke_mode_callback("button_b", event, acceleration)
			play_ui_sound( "INT_BACK" )
		end
	else
		--if we are at the root menu then back out of the screen
		if is_list_open then
			--pass off the input to the list
			Mp_lobby_list:button_b()
			play_ui_sound( "INT_BACK" )
			Mp_player_list:set_alpha( 1.0 )
		else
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
		end
	end
end

function ui_mp_lobby_nav_up(event, acceleration)
	-- Move up the cursor depending on which list is highlighted
	if Focus == FOCUS_MENU and Mp_list_highlight_enabled then
		Mp_lobby_list:move_cursor(-1)
	elseif Focus == FOCUS_PLAYERS then
		Mp_player_list:move_cursor( -1 )
	end
end

function ui_mp_lobby_nav_down(event, acceleration)
	-- Move down the cursor depending on which list is highlighted
	if Focus == FOCUS_MENU and Mp_list_highlight_enabled then
		Mp_lobby_list:move_cursor(1)
	elseif Focus == FOCUS_PLAYERS then
		Mp_player_list:move_cursor( 1 )
	end
end

function ui_mp_lobby_nav_left(event, acceleration)
	-- Change focus
	local is_list_open = Mp_lobby_list:return_state()
	if is_list_open == false then
		if Focus == FOCUS_PLAYERS then
			ui_mp_lobby_change_focus(FOCUS_MENU)
			play_ui_sound( "INT_TOGGLE_UD" )
		end
	else
		Mp_lobby_list:move_slider(-1)
	end
end

function ui_mp_lobby_nav_right(event, acceleration)
	if Mp_lobby_current_tier >= HOST_GAME_TIER then
		-- Change focus
		local is_list_open = Mp_lobby_list:return_state()
		if is_list_open == false then
			if Focus == FOCUS_MENU then
				ui_mp_lobby_change_focus(FOCUS_PLAYERS)
				play_ui_sound( "INT_TOGGLE_UD" )
			end
		else
			Mp_lobby_list:move_slider(1)
		end
	end
end

function ui_mp_lobby_mouse_click(event, target_handle, mouse_x, mouse_y)
	-- Quit early if there is no valid target handle
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	local text_area_handle = vint_object_find("chat_input_area", Pc_chat.handle)
	if text_area_handle == target_handle then
		-- Enable text chat input if user clicked on the text area
		rf4_mp_lobby_enable_text_input()
		return
	end
	
	-- User clicked on something else, have text input lose focus
	rf4_mp_lobby_text_input_lost_focus()
	
	-- Handle the hint bar buttons first
	if Mp_lobby_hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		ui_mp_lobby_button_b(event, 0)
		return
	end
	
	local new_index
	local is_list_open = Mp_lobby_list:return_state()
	
	if is_list_open then
		-- Check if the target_handle belongs to a toggle or a slider
		local data = Mp_lobby_list:return_selected_data()
		if data.type == TYPE_TOGGLE then 
			new_index = Mp_lobby_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				Mp_lobby_list.list:set_selection(new_index)
				ui_mp_lobby_button_a(event, 0)
				return
			end
		elseif data.type == TYPE_SLIDER then
			if target_handle == Mp_lobby_list.slider:get_meter_handle() then
				Mp_lobby_list:move_slider(0, mouse_x)
			elseif target_handle == Mp_lobby_list.slider:get_confirm_handle() then
				ui_mp_lobby_button_a(event, 0)
			elseif target_handle == Mp_lobby_list.slider:get_cancel_handle() then
				ui_mp_lobby_button_b(event, 0)
			end
		end
		
	else
		-- Enter an option if the target_handle is in the Mega_list
		new_index = Mp_lobby_list:get_button_index(target_handle)
		if new_index ~= 0 and Mp_list_highlight_enabled then
			if Focus ~= FOCUS_MENU then
				ui_mp_lobby_change_focus(FOCUS_MENU)
				Focus = FOCUS_MENU
			end
			
			Mp_lobby_list:set_selection(new_index)
			Mp_lobby_list:move_cursor(0, true, false)
			ui_mp_lobby_button_a(event, 0)
			return
		end
		
		-- Check if the target_handle belongs to the player list
		new_index = Mp_player_list:get_player_index(target_handle)
		if new_index ~= 0 then
			if Focus ~= FOCUS_PLAYERS then
				ui_mp_lobby_change_focus(FOCUS_PLAYERS)
				Focus = FOCUS_PLAYERS
			end

			Mp_player_list:set_current_player_index(new_index)
			Mp_player_list:move_cursor(0, true)
			ui_mp_lobby_button_a(event, 0)
		end
	end
end

function ui_mp_lobby_mouse_move(event, target_handle, mouse_x, mouse_y)
	-- Reset all highlights
	Mp_lobby_hint_bar:set_highlight(0)
	Mp_lobby_list.slider:set_button_highlights(0)
	
	-- Quit early if there is no valid target handle
	if target_handle == INVALID_VDO_HANDLE then
		if not rf4_mp_lobby_is_text_input_enabled() then
			-- Reset input area's highlight only if input is not active
			Pc_chat.input_area:set_alpha(0.5)
		end
		
		return
	end
	
	local text_area_handle = vint_object_find("chat_input_area", Pc_chat.handle)
	if not rf4_mp_lobby_is_text_input_enabled() then
		if text_area_handle == target_handle then
			Pc_chat.input_area:set_alpha(0.8)
		end
		
	elseif text_area_handle ~= target_handle then
		-- Disable text input when mouse moves over a different element
		rf4_mp_lobby_text_input_lost_focus()
	end
	
	-- Handle the hint bar
	if Mp_lobby_hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		Mp_lobby_hint_bar:set_highlight(1)
		return
	end
	
	local new_index
	local is_list_open = Mp_lobby_list:return_state()
	
	if not is_list_open then
		-- Check if the target_handle belongs to an item in the menu list
		new_index = Mp_lobby_list:get_button_index(target_handle)
		if new_index ~= 0 and Mp_list_highlight_enabled then
			if Focus ~= FOCUS_MENU then
				ui_mp_lobby_change_focus(FOCUS_MENU)
				Focus = FOCUS_MENU
			end
		
			Mp_lobby_list:set_highlight_index(new_index)
			Mp_lobby_list:move_cursor(0, true)
			return
		end
		
		-- Check if the target_handle belongs to the player list
		new_index = Mp_player_list:get_player_index(target_handle)
		if new_index ~= 0 then
			if Focus ~= FOCUS_PLAYERS then
				ui_mp_lobby_change_focus(FOCUS_PLAYERS)
				Focus = FOCUS_PLAYERS
				play_ui_sound( "INT_TOGGLE_UD" )
			end

			Mp_player_list:set_current_player_index(new_index)
			Mp_player_list:move_cursor(0, true)
		end
	else
		-- Check if the target_handle belongs to a toggle
		local data = Mp_lobby_list:return_selected_data()
		if data.type == TYPE_TOGGLE then
			new_index = Mp_lobby_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				Mp_lobby_list.list:set_selection(new_index)
				Mp_lobby_list.list:move_cursor(0, true)
				return
			end
		elseif data.type == TYPE_SLIDER then
			if target_handle == Mp_lobby_list.slider:get_confirm_handle() then
				Mp_lobby_list.slider:set_button_highlights(1)
			elseif target_handle == Mp_lobby_list.slider:get_cancel_handle() then
				Mp_lobby_list.slider:set_button_highlights(2)
			end
		end
	end
end

function ui_mp_lobby_mouse_drag(event, target_handle, mouse_x, mouse_y)
	local is_list_open = Mp_lobby_list:return_state()
	local data = Mp_lobby_list:return_selected_data()
	if is_list_open and data.type == TYPE_SLIDER then
		Mp_lobby_list:move_slider(0, mouse_x)
		return
	end
end

function ui_mp_lobby_change_focus(new_focus)
	-- Don't allow movement if the player list has no entries
	if new_focus == FOCUS_PLAYERS and Mp_player_list:get_num_players() == 0 then
		return
	end

	-- Move the cursor left or right, also used for initial screen setup
	if Focus ~= new_focus then
		if new_focus == FOCUS_PLAYERS then
			-- Set the current highlighted index as the selected index
			local highlight_idx = Mp_lobby_list:get_highlight_index()
			Mp_lobby_list:set_selection(highlight_idx)
			
			Mp_player_list:set_enabled( true )
			Mp_lobby_list:toggle_highlight( false )
			
		elseif new_focus == FOCUS_MENU then
			Mp_player_list:set_enabled( false )
			Mp_lobby_list:toggle_highlight( true )
		end
		Focus = new_focus
	end
end

-- Watches for whether the player list has any entries and forces the focus back to the menu if the list is empty
function ui_mp_lobby_watch_player_list()
	while true do
		if Focus == FOCUS_PLAYERS and Mp_player_list:get_num_players() == 0 then
			ui_mp_lobby_change_focus(FOCUS_MENU)
		end

		thread_yield()
	end
end

-- Helper function to set up a new menu data set
--
-- data:						new data to use for the list
-- current_option:		the option to select in the new data
-- tier:						tier level of the new data
-- width:					width of menu
-- max_items:				max items to display in the menu
--
function ui_mp_lobby_set_current_menu_data(data, current_option, tier, width, max_items)
	width = width or 400
	max_items = max_items or 12
	
	-- Redraw the list
	Mp_lobby_list:draw_items(data, current_option, width)
	
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:remove_all()
		Mp_lobby_list:add_mouse_input("ui_mp_lobby", Mp_mouse_input_tracker, TEXT_CHAT_INPUT_PRIORITY)
		Mp_lobby_hint_bar:add_mouse_input("ui_mp_lobby", Mp_mouse_input_tracker, TEXT_CHAT_INPUT_PRIORITY)
		
		if Pc_chat ~= nil then
			local text_area_handle = vint_object_find("chat_input_area", Pc_chat.handle)
			Mp_mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_lobby_mouse_click", TEXT_CHAT_INPUT_PRIORITY, text_area_handle)
			Mp_mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_lobby_mouse_move", TEXT_CHAT_INPUT_PRIORITY, text_area_handle)
		end
		
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	-- Store the screen state
	Mp_lobby_current_tier = tier
	if Focus == FOCUS_PLAYERS then
		Mp_lobby_list:toggle_highlight( false )
	end
	
	local text1_string = {
		[1] = "23908475290348   324578345234785   2374589239485729";
		[2] = "2593845kim84           2349857398547tam87694";
		[3] = "457368954746           845gnuechtel4576498";
		[4] = "43297873                                                95874698567584938";
		[5] = "54898062                                                084533498023tam2311111";
		[6] = "3423425645345987345345                          5468974593";
		[7] = "\n ";
		[8] = "879549738495765                                      0721334432";
		[9] = "4508montgomery570234                                                         534schnieder3049345";
		[10] = "453986tam48567498567                             56987496834756987547233245";
		[11] = "5schnieder8405   54                                081234874";
		[12] = "4325435345                                            50897596470394tam603485";
	}
	local text2_string = {
		[1] = "214523215234563        78   7899925349582734535                                                    984759schnieder423453745";
		[2] = "987653498679345        54  3290875montgomery544235324                      234098501montgomery8945689";
		[3] = "234589893284         096802356234789273485938533479485";
		[4] = "20394850236753460983495gnuechtel72394568723945890685";
		[5] = "\n ";
		[6] = "04895234horn495271340985111152309487520635         42039845620893457690348gnuechtel39246534890756983456";
		[7] = "45827394587234985678023094867923856               0895234609834579683745638495654689734";
		[8] = "gnuechtel montgomery schnieder tam";
	}
	
	-- Animate the map picture (other animations will happen here too)
	if tier >= HOST_GAME_TIER then
		if Reversed_out == true then
			Video_animation:set_reverse(false)
			Video_animation:play()
			
			for i, text in ipairs(Scrolling_texts) do
				text:set_visible(false)
			end

			Animated_in = true
			Reversed_out = false
			Client_group:set_visible(mp_is_host() == false)
			Map_group:set_visible(true)
			Wave_table:set_visible(not ui_mp_lobby_rfa_anarchy())	-- RFA-Mod: Anarchy has no waves
		end
	else
		Scrolling_texts[1]:run_text(text1_string, 0.001, true, 5)
		Scrolling_texts[2]:run_text(text2_string, 0.001, true, 3)
		Scrolling_texts[3]:run_text(text1_string, 0.01, true, 2)
	
		if Animated_in == true then
			Video_animation:set_reverse(true)
			Video_animation:play()
			
			for i, text in ipairs(Scrolling_texts) do
				text:set_visible(true)
			end
			
			Reversed_out = true
			Client_group:set_visible(false)
			Map_group:set_visible(false)
			Wave_table:set_visible(false)
		end
	end
end

-- Spin through the given data looking for an ID
--
-- data:						data to search for the ID
-- id:						ID to look for
--
-- returns:					the selection index for the ID in the data, or 1 if none found
--
function ui_mp_lobby_find_selection_for_data_id(data, id)
	for i, info in pairs(data) do
		if info.id == id then
			return i
		end
	end

	-- Just default to the top
	return 1
end

-- Helper function to handle pushing options screens by their ID
--
-- selected_id:			ID passed from the menu
--
-- returns:					true if the ID was handled as an options ID, false otherwise
--
function ui_mp_lobby_handle_options_button_a(selected_id)
	if selected_id == ID_OPTIONS_CONTROLLERS then
		play_ui_sound( "INT_SELECT" )

		-- Switching to an options screen
		Global_last_lobby_tier = MP_OPTIONS_TIER
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_options_controller")
		return true
	elseif selected_id == ID_OPTIONS_GAMEPLAY then
		play_ui_sound( "INT_SELECT" )

		-- Switching to an options screen
		Global_last_lobby_tier = MP_OPTIONS_TIER
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_options_gameplay")
		return true
	elseif selected_id == ID_OPTIONS_AUDIO then
		play_ui_sound( "INT_SELECT" )

		-- Switching to an options screen
		Global_last_lobby_tier = MP_OPTIONS_TIER
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_options_audio")
		return true
	elseif selected_id == ID_OPTIONS_VIDEO then
		play_ui_sound( "INT_SELECT" )

		-- Switching to an options screen
		Global_last_lobby_tier = MP_OPTIONS_TIER
		Global_last_lobby_option = Mp_lobby_list:get_selection()
		rf4_push_ui("ui_options_video")
		return true
	end
	return false
end

-- RFA-Mod: an Extermination level has as many waves as it has waves with hives (rfa_extermination_wave_count); 0 for
-- any other level.
function ui_mp_lobby_rfa_wave_cap()
	if rfa_extermination_wave_count == nil then
		return 0
	end
	local current_level_filename = rf4_mp_lobby_get_current_basic_settings()
	if current_level_filename == nil or current_level_filename == "" then
		return 0
	end
	return rfa_extermination_wave_count(current_level_filename) or 0
end

-- RFA-Mod: the starting wave and the waves table no further than the level's waves.
function ui_mp_lobby_rfa_cap_waves()
	local wave_cap = ui_mp_lobby_rfa_wave_cap()
	local starting_wave = Mp_lobby_options_data.starting_wave
	if wave_cap > 0 then
		starting_wave.limit = wave_cap
		if starting_wave.max > wave_cap then
			starting_wave.max = wave_cap
		end
		if starting_wave.current_value > wave_cap then
			starting_wave.current_value = wave_cap
		end
	else
		starting_wave.limit = 30
	end
	if wave_cap > 0 and Wave_table ~= nil and Wave_table.wave_data ~= nil then
		for i = wave_cap + 1, Wave_table.wave_data.num_chips do
			Wave_table.wave_data.chips[i]:set_property("visible", false)
		end
	end
end

-- RFA-Mod: the host's menu list with the enemy set under the starting wave (once), when the loader offers it.
function ui_mp_lobby_rfa_add_enemy_set(list)
	if rfa_infestation_enemy_set == nil or list == nil then
		return list
	end
	local count = #list
	for i = 1, count do
		if list[i] == Mp_lobby_options_data.enemy_set then
			return list
		end
	end
	for i = 1, count do
		if list[i] == Mp_lobby_options_data.starting_wave then
			for j = count, i + 1, -1 do
				list[j + 1] = list[j]
			end
			list[i + 1] = Mp_lobby_options_data.enemy_set
			return list
		end
	end
	return list
end

-- RFA-Mod: Anarchy (main menu > Multiplayer > Anarchy; the loader's rfa_anarchy) plays in this lobby with its own list:
-- the map, the time and kill limits, upgrades (the nano abilities), customization, options and start.
function ui_mp_lobby_rfa_anarchy()
	return rfa_anarchy ~= nil and rfa_anarchy() == 1
end

function ui_mp_lobby_rfa_anarchy_list()
	-- (the game's difficulty: how hard the bots hit and how well they aim)
	Mp_lobby_options_data.difficulty.label = "BOT DIFFICULTY"
	Mp_lobby_options_data.mission.label = "MAP SELECT"
	return {
		Mp_lobby_options_data.mission,
		Mp_lobby_options_data.rfa_match_options,
		Mp_lobby_options_data.rfa_camos,
		Mp_lobby_options_data.customization,
		Mp_lobby_options_data.options,
		Mp_lobby_options_data.start_game,
	}
end

-- RFA-Mod: the salvage at the top right (the stock lobby's own lines): in Anarchy, Anarchy's own balance
-- (rfa_anarchy_progress), not Infestation's.
function ui_mp_lobby_rfa_show_salvage()
	local salvage_amount = get_local_player_salvage()
	if ui_mp_lobby_rfa_anarchy() and rfa_anarchy_progress ~= nil then
		local level, into, need, balance = rfa_anarchy_progress()
		salvage_amount = balance
	end
	local salvage_obj = Vdo_base_object:new("salvage_amount")
	salvage_obj:set_text(add_commas_to_int(salvage_amount))
	local salvage_bg = Vdo_base_object:new("salvage_bg")
	local salvage_tech_1 = Vdo_base_object:new("techno_text1")
	local salvage_tech_2 = Vdo_base_object:new("techno_text2")
	local salvage_w,salvage_h = salvage_obj:get_property("screen_size")
	salvage_bg:set_property("screen_size",salvage_w + 48, 40)
	salvage_tech_1:set_anchor(-1*(salvage_w + 50),-10)
	salvage_tech_2:set_anchor(-1*(salvage_w + 50),13)
end

-- RFA-Mod: Anarchy's CAMOS (its own tier, RFA_CAMOS_TIER): NONE and each camo (the loader's rfa_anarchy_camo) with its
-- price, OWNED or EQUIPPED. Selecting one buys it if it isn't owned (and equips it), else equips it; with too little
-- salvage nothing happens. A camo paints every weapon the player holds; the guns as seen in third person take it only as
-- the game starts (the loader's rfa_anarchy_camo says when a restart is due), the held weapon's close textures from the
-- next map loaded. Each player has his own.
function ui_mp_lobby_rfa_camos_list()
	local list = {}
	local name, price, owned, equipped, count = rfa_anarchy_camo(0)
	for camo = 0, count do
		local restart
		name, price, owned, equipped, count, restart = rfa_anarchy_camo(camo)
		local state = add_commas_to_int(price) .. " SALVAGE"
		if equipped and restart then
			state = "EQUIPPED (RESTART THE GAME)"	-- (the guns as seen in third person take it as the game starts)
		elseif equipped then
			state = "EQUIPPED"
		elseif owned then
			state = "OWNED"
		end
		if camo == 0 and not equipped then
			state = ""
		end
		list[#list + 1] = { type = TYPE_BUTTON, label = name .. "   " .. state, id = ID_RFA_CAMO_ITEM + camo }
	end
	return list
end

function ui_mp_lobby_rfa_camos_open()
	if rfa_anarchy_camo == nil then
		return
	end
	play_ui_sound( "INT_SELECT" )
	ui_mp_lobby_set_current_menu_data(ui_mp_lobby_rfa_camos_list(), 1, RFA_CAMOS_TIER)
end

-- RFA-Mod: a CAMOS line selected (selected_id: ID_RFA_CAMO_ITEM + the camo).
function ui_mp_lobby_rfa_camos_select(selected_id)
	local camo = selected_id - ID_RFA_CAMO_ITEM
	if rfa_anarchy_camo == nil then
		return
	end
	local name, price, owned = rfa_anarchy_camo(camo)
	if owned then
		rfa_anarchy_camo_equip(camo)
		play_ui_sound( "INT_SELECT" )
	elseif rfa_anarchy_camo_buy(camo) == "bought" then
		play_ui_sound( "INT_SELECT" )
		ui_mp_lobby_rfa_show_salvage()
	else
		play_ui_sound( "INT_BACK" )	-- (too little salvage)
	end
	ui_mp_lobby_set_current_menu_data(ui_mp_lobby_rfa_camos_list(), camo + 1, RFA_CAMOS_TIER)
end

-- RFA-Mod: Anarchy's MATCH OPTIONS (its own tier, RFA_MATCH_OPTIONS_TIER): the limits, the bots and the weapon.
function ui_mp_lobby_rfa_match_options_list()
	return {
		Mp_lobby_options_data.rfa_time_limit,
		Mp_lobby_options_data.rfa_kill_limit,
		Mp_lobby_options_data.rfa_respawn_time,
		Mp_lobby_options_data.rfa_compass,
		Mp_lobby_options_data.rfa_bot_count,
		Mp_lobby_options_data.difficulty,
		Mp_lobby_options_data.rfa_weapon,
	}
end

-- RFA-Mod: the limits to the loader as the match starts.
function ui_mp_lobby_rfa_anarchy_start()
	if ui_mp_lobby_rfa_anarchy() and rfa_anarchy_settings ~= nil then
		rfa_anarchy_settings(Mp_lobby_options_data.rfa_time_limit.current_value, Mp_lobby_options_data.rfa_kill_limit.current_value,
			Mp_lobby_options_data.rfa_bot_count.current_value, Mp_lobby_options_data.rfa_weapon.current_value - 1,
			Mp_lobby_options_data.difficulty.current_value - 1,
			Mp_lobby_options_data.rfa_respawn_time.current_value, Mp_lobby_options_data.rfa_compass.current_value == 1 and 1 or 0)
	end
end

-- RFA-Mod: Anarchy's bots fill the player slots under the player (vdo_player_list's rfa_set_bots), as many as BOTS says.
Rfa_bot_slots_thread = INVALID_THREAD_HANDLE

-- RFA-Mod: the host's settings always reach the other players: the host's lobby gives its choices to the loader every
-- moment (it puts them in the lobby's data, or on the LAN, as they change and again every few seconds), and a joiner's
-- lobby takes them from it (rfa_anarchy_sync), so its MATCH OPTIONS and bot slots (ui_mp_lobby_rfa_bot_slots, just
-- after) show the host's.
function ui_mp_lobby_rfa_sync()
	if not ui_mp_lobby_rfa_anarchy() or rfa_anarchy_sync == nil then
		return
	end
	local host = mp_is_host()
	if host then
		ui_mp_lobby_rfa_anarchy_start()
	end
	local client, minutes, kills, bots, weapon, difficulty, respawn, compass = rfa_anarchy_sync(host)
	if client then
		ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass)
		ui_mp_lobby_rfa_client_info()
	end
end

function ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass)
	local data = Mp_lobby_options_data
	data.rfa_time_limit.current_value = minutes
	data.rfa_kill_limit.current_value = kills
	data.rfa_bot_count.current_value = bots
	data.rfa_weapon.current_value = weapon + 1
	data.difficulty.current_value = difficulty + 1
	data.rfa_respawn_time.current_value = respawn
	if compass then
		data.rfa_compass.current_value = 1
	else
		data.rfa_compass.current_value = 2
	end
end

-- RFA-Mod: the lobby's script runs again whenever the lobby comes back (from a player's card, the options, ...), and its
-- options start over from their defaults: so Anarchy's MATCH OPTIONS are taken back from the loader, which keeps the
-- last ones chosen (the host's own; a joiner's, the host's).
function ui_mp_lobby_rfa_restore()
	if not ui_mp_lobby_rfa_anarchy() or rfa_anarchy_sync == nil then
		return
	end
	local client, minutes, kills, bots, weapon, difficulty, respawn, compass = rfa_anarchy_sync(mp_is_host())
	ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass)
end

function ui_mp_lobby_rfa_bot_slots()
	local shown = -1
	while true do
		ui_mp_lobby_rfa_sync()
		if ui_mp_lobby_rfa_anarchy() and rfa_anarchy_bot ~= nil and Mp_player_list ~= nil and Mp_player_list.rfa_set_bots ~= nil then
			local count = Mp_lobby_options_data.rfa_bot_count.current_value
			if count ~= shown then
				local bots = {}
				for i = 1, count do
					local name, portrait = rfa_anarchy_bot(i)
					bots[i] = {name = name, portrait = portrait}
				end
				Mp_player_list:rfa_set_bots(bots)
				shown = count
			end
		end
		delay(0.2)
	end
end

-- RFA-Mod: the host picked an enemy set: the loader swaps the waves' troops for it.
function ui_mp_lobby_rfa_enemy_set_chosen()
	if rfa_infestation_enemy_set ~= nil then
		rfa_infestation_enemy_set(Mp_lobby_options_data.enemy_set.current_value)
	end
end

function ui_mp_lobby_get_basic_settings()
	-- Get the current selections for all settings
	local current_level_filename, level_is_random, difficulty, starting_wave, lighting = rf4_mp_lobby_get_current_basic_settings()

	-- Get the current selections for all settings, we're really interested in level_name and difficulty
	--if (level_is_random) then
	--	Mp_lobby_options_data.mission.current_value = #Mp_lobby_options_data.mission.options
	--else
	--	local current_level_display_name
	--	for i, level in pairs(Mp_infestation_levels) do
	--		if level.filename == current_level_filename then
	--			current_level_display_name = level.name
	--		end
	--	end
	--	for i, name in pairs(Mp_lobby_options_data.mission.options) do
	--		if name == current_level_display_name then
	--			Mp_lobby_options_data.mission.current_value = i
	--			break
	--		end
	--	end
	--end
	
	Mp_lobby_options_data.difficulty.current_value = difficulty + 1
	Mp_lobby_options_data.starting_wave.current_value = starting_wave + 1
	Mp_lobby_options_data.lighting.current_value = lighting + 1
	ui_mp_lobby_rfa_cap_waves()
	if rfa_infestation_enemy_set ~= nil then
		Mp_lobby_options_data.enemy_set.current_value = rfa_infestation_enemy_set()
	end
end

-- RFA-Mod: the chosen map's preview picture, under the map's name (the game sends it, streamed in, through
-- lobby_level_image_item, but the stock lobby showed none): a bitmap of the document's (salvage_bg's) cloned into
-- map_group and given the picture.
local Rfa_level_image = nil

function ui_mp_lobby_level_image_update(di_h, event_type)
	local image = vint_dataitem_get(di_h)
	if image == nil or image == "" then
		if Rfa_level_image ~= nil then
			Rfa_level_image:set_visible(false)
		end
		return
	end
	if Rfa_level_image == nil then
		local map_group = Vdo_base_object:new("map_group")
		local template = Vdo_base_object:new("salvage_bg")
		if map_group.handle == 0 or template.handle == 0 then
			return
		end
		Rfa_level_image = Vdo_base_object:clone(template.handle, map_group.handle)
	end
	Rfa_level_image:set_image(image)
	Rfa_level_image:set_color(255, 255, 255)
	Rfa_level_image:set_alpha(1)
	Rfa_level_image:set_anchor(220, 119)	-- (under the map's name: placed by a screenshot, 2026-12-22)
	Rfa_level_image:set_screen_size(220, 97)
	Rfa_level_image:set_visible(true)
end

function ui_mp_lobby_module_update(di_h, event_type)
	local level, difficulty, starting_wave = vint_dataitem_get(di_h)
	
	Waves_completed = {}
	vint_dataresponder_request("lobby_waves_completed_responder", "ui_mp_lobby_populate_waves_completed")
	Wave_table:draw_items(false, false, false)
	local wave_cap = ui_mp_lobby_rfa_wave_cap()
	if wave_cap > 0 and wave_cap < #Waves_completed then
		local capped = {}
		for i = 1, wave_cap do
			capped[i] = Waves_completed[i]
		end
		Waves_completed = capped
	end
	Wave_table:set_items( Waves_completed )
	ui_mp_lobby_rfa_cap_waves()

	local in_a_lobby = multi_in_a_lobby()

	Wave_table:set_visible(level ~= "" and in_a_lobby and not ui_mp_lobby_rfa_anarchy())	-- RFA-Mod: Anarchy has no waves
	Map_group:set_visible(level ~= "" and in_a_lobby)
	
	-- For the client, update the non-interactive widget
	Client_map_text:set_text(level)
	Client_difficulty_text:set_text(difficulty)
	Client_wave_text:set_text(starting_wave + 1)	-- Code values start at 0
	Client_group:set_visible(in_a_lobby and (mp_is_host() == false))
	ui_mp_lobby_rfa_client_info()
end

-- RFA-Mod: a joiner's lobby shows Anarchy's settings, not Infestation's: BOT DIFFICULTY for the difficulty, and the
-- host's kill limit where the starting wave was.
function ui_mp_lobby_rfa_client_info()
	if not ui_mp_lobby_rfa_anarchy() or mp_is_host() then
		return
	end
	Vdo_base_object:new("difficulty_label"):set_text("BOT DIFFICULTY")
	Vdo_base_object:new("wave_label"):set_text("KILL LIMIT")
	local kills = Mp_lobby_options_data.rfa_kill_limit.current_value
	if kills == nil or kills <= 0 then
		Client_wave_text:set_text("NONE")
	else
		Client_wave_text:set_text("" .. kills)
	end
end

function ui_mp_lobby_host_migrated(became_host)
	if became_host then
		rf4_popup_close()
		rf4_popup_create("MENU_YOU_ARE_NOW_HOST", "", {"MENU_OK"})
		
		Client_group:set_visible(false)
	end

	invoke_mode_callback("migration", became_host)
end

function ui_mp_lobby_kicked_from_lobby()
	rf4_popup_close()
	rf4_popup_create("MENU_KICKED_BY_HOST", "", {"MENU_OK"})
	invoke_mode_callback("kicked_from_lobby")
end

function ui_mp_lobby_host_migration_failed()
	rf4_popup_close()
	rf4_popup_create("MENU_CONNECTION_LOST_MP", "", {"MENU_OK"})
	invoke_mode_callback("migrate_failed")
end

function ui_mp_lobby_get_base_lobby_tier()
	if mp_is_host() then
		return HOST_GAME_TIER
	else
		return CLIENT_GAME_TIER
	end
end

function ui_mp_lobby_populate_infestation_levels(level_name, level_filename)
	local num_levels = #Mp_infestation_levels + 1

	Mp_infestation_levels[num_levels] = {}
	Mp_infestation_levels[num_levels].name = level_name
	Mp_infestation_levels[num_levels].filename = level_filename
end

function ui_mp_lobby_populate_infestation_tiers(tier)
	local num_tiers = #Mp_infestation_tiers + 1

	Mp_infestation_tiers[num_tiers] = tier
end

function ui_mp_lobby_populate_waves_completed(wave_completed)
	Waves_completed[#Waves_completed + 1] = wave_completed
end

function ui_mp_lobby_show_client_group(visible)
	Client_group:set_visible(visible)
end

function ui_mp_lobby_show_wave_table(visible)
	Wave_table:set_visible(visible and not ui_mp_lobby_rfa_anarchy())	-- RFA-Mod: Anarchy has no waves
	Map_group:set_visible(visible)
end

function ui_mp_lobby_chat_display_update_1(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(1, alpha, chat_string, is_local)
end

function ui_mp_lobby_chat_display_update_2(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(2, alpha, chat_string, is_local)
end

function ui_mp_lobby_chat_display_update_3(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(3, alpha, chat_string, is_local)
end

function ui_mp_lobby_chat_input_update(di_h, event_type)
	local active, input_text = vint_dataitem_get(di_h)
	return Pc_chat:set_input(active, input_text, false)
end

function ui_mp_lobby_chat_visible_update(di_h, event_type)
	local visible = vint_dataitem_get(di_h)
	return Pc_chat:update_visible(visible)
end
