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
ID_RFA_MAP_VOTE			= 22	-- RFA-Mod: Anarchy's MAP VOTING (on / off)
ID_RFA_VOTE_MAP			= 23	-- RFA-Mod: the map vote's two maps (23, 24) and RANDOM (25)
ID_RFA_VETO				= 26	-- RFA-Mod: (kept: the last of the vote's ids)
ID_RFA_VOTE_OPEN		= 27	-- RFA-Mod: MAP VOTE (the vote's own list)
ID_RFA_REGEN			= 28	-- RFA-Mod: Anarchy's HEALTH REGEN (on / off)
ID_RFA_EMBLEM			= 29	-- RFA-Mod: Anarchy's CUSTOMIZATION > EMBLEM (the game's own CUSTOMIZATION screen)
ID_RFA_RETICLES			= 30	-- RFA-Mod: Anarchy's CUSTOMIZATION > RETICLES
ID_RFA_WEAPON_2			= 32	-- RFA-Mod: Anarchy's WEAPON 2, 3, 4 (32, 33, 34: the wheel's other slots)
ID_RFA_MODE				= 35	-- RFA-Mod: Anarchy's MODE (ANARCHY / TEAM ANARCHY)
ID_RFA_TEAM				= 36	-- RFA-Mod: Team Anarchy's TEAM (the player's pick: RED / BLUE)
ID_RFA_BOT_AI			= 37	-- RFA-Mod: Anarchy's BOT AI (how the bots fight: the loader's BotAi)
ID_RFA_PICKUPS			= 38	-- RFA-Mod: Anarchy's WEAPON PICKUPS (how many weapons stand about the map)
ID_RFA_MATCH_TIMER		= 31	-- RFA-Mod: Anarchy's MATCH TIMER (on: TIME LIMIT ends the match; off by default)
ID_RFA_CAMO_ITEM		= 200	-- RFA-Mod: Anarchy's CAMOS, 200 + the camo (the loader's rfa_anarchy_camo; 200 none)

-- Tiers
MP_LOBBY_ROOT_TIER	= 1	-- Must match the initial value in rfg_ui_globals
FIND_GAME_TIER			= 2
HOST_GAME_TIER			= 3	-- Tiers starting here will show the lobby module and level image
CLIENT_GAME_TIER		= 4
MP_OPTIONS_TIER		= 5
RFA_MATCH_OPTIONS_TIER	= 6	-- RFA-Mod: Anarchy's MATCH OPTIONS
RFA_CAMOS_TIER			= 7	-- RFA-Mod: Anarchy's CAMOS
RFA_VOTE_TIER			= 8	-- RFA-Mod: Anarchy's MAP VOTE (the two maps and RANDOM)
RFA_CUSTOMIZE_TIER		= 9	-- RFA-Mod: Anarchy's CUSTOMIZATION (EMBLEM, CAMOS, RETICLES)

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

-- RFA-Mod: Anarchy's weapons (the loader's kWeapons, in its order)
RFA_WEAPON_NAMES = {"STANDARD", "MAGNET GUN", "RAIL DRIVER", "NANO RIFLE", "PLASMA THROWER", "ROCKET LAUNCHER", "SHOTGUN", "SLEDGEHAMMER", "CHARGE CANNON", "SINGULARITY",
	"ASSAULT RIFLE", "PISTOL", "ENFORCER", "PLASMA BEAM", "REMOTE CHARGES", "GRENADE LAUNCHER", "MR. TOOTS", "ARC WELDER", "NANO LAUNCHER", "LASER PISTOL"}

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
	-- RFA-Mod: who the waves are made of (the loader's rfa_infestation_enemy_set: 1 aliens, 2 cultists, 3 mixed)
	enemy_set = {
		type = TYPE_TOGGLE,
		label = "ENEMY SET",
		options = {"ALIENS", "CULTISTS", "MIXED"},
		current_value = 1,
		id = ID_ENEMY_SET,
	},
	-- RFA-Mod: Anarchy's limits (the loader's rfa_anarchy_settings, as the match starts)
	-- RFA-Mod: Anarchy's match timer: on by default (TIME LEFT on the HUD); off, the kill limit alone ends the match; on,
	-- TIME LIMIT's minutes end it
	-- RFA-Mod: Anarchy's MODE: every player for himself, or RFG's Team Anarchy (Red against Blue; the loader's g_mode)
	rfa_mode = {
		type = TYPE_TOGGLE,
		label = "GAME MODE",
		options = {"ANARCHY", "TEAM ANARCHY", "DAMAGE CONTROL", "CAPTURE THE FLAG"},
		current_value = 1,
		id = ID_RFA_MODE,
	},
	-- RFA-Mod: Team Anarchy: the player's team, his pick (every player's list has it; the host decides, the loader's
	-- rfa_anarchy_team_pick); it shows the team he's on
	rfa_team = {
		type = TYPE_TOGGLE,
		label = "TEAM",
		options = {"[color:#FF5040]RED FACTION[color:#FFFFFF]", "[color:#4090FF]CULTISTS[color:#FFFFFF]"},
		current_value = 1,
		id = ID_RFA_TEAM,
	},
	-- RFA-Mod: BOT AI: how the bots fight (ai_properties.xtbl's profiles, the loader's g_botAi): the characters' own,
	-- SOLDIER (runs and guns, leaps, taunts), TACTICAL (takes cover, dodges), CULTIST (repositions, chases while
	-- shooting), MIXED (each bot one of the three)
	rfa_bot_ai = {
		type = TYPE_TOGGLE,
		label = "BOT AI",
		options = {"STANDARD", "SOLDIER", "TACTICAL", "CULTIST", "MIXED"},
		current_value = 1,
		id = ID_RFA_BOT_AI,
	},
	-- RFA-Mod: WEAPON PICKUPS: how many weapons stand about the map to be picked up (the loader's PlacePickups: none,
	-- a quarter of the respawn points, half, three quarters, every one)
	rfa_pickups = {
		type = TYPE_TOGGLE,
		label = "WEAPON PICKUPS",
		options = {"OFF", "FEW", "NORMAL", "MANY", "LOTS"},
		current_value = 3,
		id = ID_RFA_PICKUPS,
	},
	rfa_match_timer = {
		type = TYPE_TOGGLE,
		label = "MATCH TIMER",
		options = {"ON", "OFF"},
		current_value = 1,
		id = ID_RFA_MATCH_TIMER,
	},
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
	-- RFA-Mod: Anarchy's health regeneration (on: health comes back over time; off: only with a respawn)
	rfa_regen = {
		type = TYPE_TOGGLE,
		label = "HEALTH REGEN",
		options = {"ON", "OFF"},
		current_value = 1,
		id = ID_RFA_REGEN,
	},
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
	-- RFA-Mod: Anarchy's map vote: on, the lobby votes on three maps (or vetoes them) and counts down to the match
	rfa_map_vote = {
		type = TYPE_TOGGLE,
		label = "MAP VOTING",
		options = {"ON", "OFF"},
		current_value = 2,
		id = ID_RFA_MAP_VOTE,
	},
	rfa_vote_1 = { type = TYPE_TOGGLE, label = "", options = {""}, current_value = 1, id = ID_RFA_VOTE_MAP },
	rfa_vote_2 = { type = TYPE_TOGGLE, label = "", options = {""}, current_value = 1, id = ID_RFA_VOTE_MAP + 1 },
	rfa_vote_3 = { type = TYPE_TOGGLE, label = "RANDOM", options = {""}, current_value = 1, id = ID_RFA_VOTE_MAP + 2 },
	rfa_vote_open = { type = TYPE_TOGGLE, label = "MAP VOTE", options = {""}, current_value = 1, id = ID_RFA_VOTE_OPEN },
	-- RFA-Mod: Anarchy's weapon camos (cosmetic, bought with Anarchy's salvage; each player's own)
	rfa_camos = {
		type = TYPE_BUTTON,
		label = "CAMOS",
		id = ID_RFA_CAMOS,
	},
	-- RFA-Mod: Anarchy's CUSTOMIZATION is a list of its own: the emblem (the game's screen), the camos and the reticles
	rfa_emblem = {
		type = TYPE_BUTTON,
		label = "EMBLEM",
		id = ID_RFA_EMBLEM,
	},
	rfa_reticles = {
		type = TYPE_BUTTON,
		label = "RETICLES",
		id = ID_RFA_RETICLES,
	},
	-- (WEAPON 1-4: the weapon wheel's slots, up, right, down, left; STANDARD keeps the level's in that slot)
	rfa_weapon = {
		type = TYPE_TOGGLE,
		label = "WEAPON 1",
		options = RFA_WEAPON_NAMES,
		current_value = 1,
		id = ID_RFA_WEAPON,
	},
	rfa_weapon_2 = {
		type = TYPE_TOGGLE,
		label = "WEAPON 2",
		options = RFA_WEAPON_NAMES,
		current_value = 1,
		id = ID_RFA_WEAPON_2 + 0,
	},
	rfa_weapon_3 = {
		type = TYPE_TOGGLE,
		label = "WEAPON 3",
		options = RFA_WEAPON_NAMES,
		current_value = 1,
		id = ID_RFA_WEAPON_2 + 1,
	},
	rfa_weapon_4 = {
		type = TYPE_TOGGLE,
		label = "WEAPON 4",
		options = RFA_WEAPON_NAMES,
		current_value = 1,
		id = ID_RFA_WEAPON_2 + 2,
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
	ui_mp_lobby_rfa_place_map()	-- RFA-Mod: the map's name and picture bigger, just under the lobby's title
	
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

-- RFA-Mod: an opened dropdown (a toggle's list: WEAPON's, BOT AI's...) opens further left in Anarchy's lists, clear of the
-- player cards it covered (the game's slides it to 3/4 of the row less 77; its long names, NANO LAUNCHER, ran over
-- the cards): its slide's end moved RFA_TOGGLE_LIST_LEFT left.
RFA_TOGGLE_LIST_LEFT = 90
function ui_mp_lobby_rfa_toggle_list_left()
	if not ui_mp_lobby_rfa_anarchy() or Mp_lobby_list == nil or Mp_lobby_list == 0 or not Mp_lobby_list:return_state() then
		return
	end
	local data = Mp_lobby_list:return_selected_data()
	if data == nil or data.type ~= TYPE_TOGGLE or Mp_lobby_list.group == nil or Mp_lobby_list.width == nil then
		return
	end
	local list_x, list_y = Mp_lobby_list.group:get_anchor()
	local tween = Vdo_tween_object:new("toggle_list_anchor_tween", Mp_lobby_list.handle)
	if tween.handle ~= 0 then
		tween:set_property("end_value", list_x + (Mp_lobby_list.width * LIST_TOGGLE_OFFSET) - 77 - RFA_TOGGLE_LIST_LEFT, Mp_lobby_list.toggle_anchor_y or 0)
	end
end

function ui_mp_lobby_button_a(event, acceleration)
	if Rfa_vote_focus > 0 then	-- RFA-Mod: a vote for the choice highlighted in the vote's panel
		ui_mp_lobby_rfa_vote_choose(Rfa_vote_focus)
		return
	end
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
		ui_mp_lobby_rfa_toggle_list_left()	-- RFA-Mod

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
	if Rfa_vote_focus > 0 then	-- RFA-Mod: out of the vote's panel, back to the list
		play_ui_sound( "INT_BACK" )
		ui_mp_lobby_rfa_vote_focus(0)
		return
	end
	-- Force the highlight away from the player area
	ui_mp_lobby_change_focus(FOCUS_MENU)
	
	--get the state of the list
	local is_list_open = Mp_lobby_list:return_state()

	if Mp_lobby_current_tier == RFA_VOTE_TIER and not is_list_open and Mp_lobby_list:is_tween_done() then	-- RFA-Mod: back from MAP VOTE
		play_ui_sound( "INT_BACK" )
		ui_mp_lobby_rfa_base_menu(1)
		return
	end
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
	if ui_mp_lobby_rfa_vote_nav(-1) then	-- RFA-Mod: the map vote's panel (up from the list's top)
		return
	end
	-- Move up the cursor depending on which list is highlighted
	if Focus == FOCUS_MENU and Mp_list_highlight_enabled then
		Mp_lobby_list:move_cursor(-1)
	elseif Focus == FOCUS_PLAYERS then
		Mp_player_list:move_cursor( -1 )
	end
end

function ui_mp_lobby_nav_down(event, acceleration)
	if ui_mp_lobby_rfa_vote_nav(1) then	-- RFA-Mod
		return
	end
	-- Move down the cursor depending on which list is highlighted
	if Focus == FOCUS_MENU and Mp_list_highlight_enabled then
		Mp_lobby_list:move_cursor(1)
	elseif Focus == FOCUS_PLAYERS then
		Mp_player_list:move_cursor( 1 )
	end
end

function ui_mp_lobby_nav_left(event, acceleration)
	if ui_mp_lobby_rfa_vote_side(-1) then	-- RFA-Mod: along the vote's cards
		return
	end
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
	if ui_mp_lobby_rfa_vote_side(1) then	-- RFA-Mod: along the vote's cards
		return
	end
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
	if ui_mp_lobby_rfa_vote_click(target_handle) then	-- RFA-Mod: a click on a choice in the vote's panel
		return
	end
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
		
		ui_mp_lobby_rfa_vote_mouse()	-- RFA-Mod: the vote panel's choices clickable
		Mp_mouse_input_tracker:subscribe(true)
	end
	
	-- Store the screen state
	Mp_lobby_current_tier = tier
	ui_mp_lobby_rfa_picture_for_tier()	-- RFA-Mod: MATCH OPTIONS' long list: the map's picture out of its way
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
	if selected_id == ID_RFA_VOTE_OPEN and ui_mp_lobby_rfa_voting() then	-- RFA-Mod: MAP VOTE: the vote on to the next choice
		ui_mp_lobby_rfa_vote_step(1, true)
		return true
	end
	if selected_id >= ID_RFA_VOTE_MAP and selected_id <= ID_RFA_VETO and ui_mp_lobby_rfa_voting() then	-- RFA-Mod: a vote
		ui_mp_lobby_rfa_vote_pick(selected_id)
		return true
	end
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
	if ui_mp_lobby_rfa_voting() then	-- (MAP VOTE, the vote's own list, instead of MAP SELECT; START GAME starts at once on the leading map)
		return ui_mp_lobby_rfa_with_team({
			Mp_lobby_options_data.rfa_mode,	-- (the host picks or changes the mode right in the lobby, online, LAN or offline)
			Mp_lobby_options_data.rfa_match_options,
			Mp_lobby_options_data.customization,
			Mp_lobby_options_data.options,
			Mp_lobby_options_data.start_game,
		})
	end
	return ui_mp_lobby_rfa_with_team({
		Mp_lobby_options_data.rfa_mode,
		Mp_lobby_options_data.mission,
		Mp_lobby_options_data.rfa_match_options,
		Mp_lobby_options_data.customization,
		Mp_lobby_options_data.options,
		Mp_lobby_options_data.start_game,
	})
end

-- RFA-Mod: Team Anarchy: TEAM after GAME MODE (the host's) or first (a joiner's), while the mode is Team Anarchy.
function ui_mp_lobby_rfa_team_mode()
	return ui_mp_lobby_rfa_anarchy() and Mp_lobby_options_data.rfa_mode.current_value >= 2	-- (Team Anarchy, Damage Control)
end
function ui_mp_lobby_rfa_with_team(list)
	if not ui_mp_lobby_rfa_team_mode() then
		return list
	end
	local out = {}
	local placed = false
	for i, item in ipairs(list) do
		out[#out + 1] = item
		if item == Mp_lobby_options_data.rfa_mode then
			out[#out + 1] = Mp_lobby_options_data.rfa_team
			placed = true
		end
	end
	if not placed then
		out = {Mp_lobby_options_data.rfa_team}
		for i, item in ipairs(list) do
			out[#out + 1] = item
		end
	end
	return out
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
-- salvage nothing happens. A camo paints the guns the player holds, from the next moment in a match; the pause menu's
-- CAMOS changes it in a match. Each player has his own.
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

-- RFA-Mod: CAMOS opens a screen of its own: the map select's, which shows the camos when the loader says so
-- (rfa_anarchy_camo_screen; ui_mp_map_select.lua asks it as it opens); BACK there returns here.

-- RFA-Mod: Anarchy's CUSTOMIZATION: a list of its own (EMBLEM, CAMOS, RETICLES), each opening its screen; back from a
-- screen, the lobby comes back on CUSTOMIZATION's line (Rfa_customize_line, put in the game's global for coming back,
-- Global_last_lobby_option).
Rfa_customize_line = 1
function ui_mp_lobby_rfa_customize_open()
	play_ui_sound( "INT_SELECT" )
	Rfa_customize_line = Mp_lobby_list:get_selection()
	local list = {Mp_lobby_options_data.rfa_emblem, Mp_lobby_options_data.rfa_camos}
	if _GetAnyGlobalSilent("rfa_reticle_screen") ~= nil then
		list[3] = Mp_lobby_options_data.rfa_reticles
	end
	ui_mp_lobby_set_current_menu_data(list, 1, RFA_CUSTOMIZE_TIER)
end
-- (the line to come back to: CUSTOMIZATION's, from its list; else the line selected)
function ui_mp_lobby_rfa_return_line()
	if Mp_lobby_current_tier == RFA_CUSTOMIZE_TIER then
		return Rfa_customize_line
	end
	return Mp_lobby_list:get_selection()
end
-- (another screen opening over the lobby: the lobby's inputs let go, as the game's CUSTOMIZATION does)
function ui_mp_lobby_rfa_let_go()
	if Mp_player_list_mouse_input_tracker ~= 0 then
		Mp_player_list_update_mouse_inputs = false
		Mp_player_list_mouse_input_tracker:subscribe(false)
	end
	Mp_lobby_input_tracker:subscribe(false)
	if Mp_mouse_input_tracker ~= 0 then
		Mp_mouse_input_tracker:subscribe(false)
	end
end
function ui_mp_lobby_rfa_emblem_open()
	play_ui_sound( "INT_SELECT" )
	Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
	Global_last_lobby_option = ui_mp_lobby_rfa_return_line()
	ui_mp_lobby_rfa_let_go()
	rf4_push_ui("ui_mp_badge_select")
end
function ui_mp_lobby_rfa_reticles_open()
	local screen = _GetAnyGlobalSilent("rfa_reticle_screen")
	if screen == nil then
		return
	end
	play_ui_sound( "INT_SELECT" )
	Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
	Global_last_lobby_option = ui_mp_lobby_rfa_return_line()
	screen(true)
	rf4_push_ui("ui_mp_map_select")
end

function ui_mp_lobby_rfa_camos_open()
	if rfa_anarchy_camo == nil then
		return
	end
	play_ui_sound( "INT_SELECT" )
	Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
	Global_last_lobby_option = ui_mp_lobby_rfa_return_line()
	if rfa_anarchy_camo_screen == nil then	-- (a loader without the CAMOS screen)
		return
	end
	rfa_anarchy_camo_screen(true)
	rf4_push_ui("ui_mp_map_select")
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
		Mp_lobby_options_data.rfa_match_timer,
		Mp_lobby_options_data.rfa_time_limit,
		Mp_lobby_options_data.rfa_kill_limit,
		Mp_lobby_options_data.rfa_respawn_time,
		Mp_lobby_options_data.rfa_compass,
		Mp_lobby_options_data.rfa_regen,
		Mp_lobby_options_data.rfa_map_vote,
		Mp_lobby_options_data.rfa_bot_count,
		Mp_lobby_options_data.difficulty,
		Mp_lobby_options_data.rfa_bot_ai,
		Mp_lobby_options_data.rfa_weapon,
		Mp_lobby_options_data.rfa_weapon_2,
		Mp_lobby_options_data.rfa_weapon_3,
		Mp_lobby_options_data.rfa_weapon_4,
		Mp_lobby_options_data.rfa_pickups,
	}
end

-- RFA-Mod: the limits to the loader as the match starts.
function ui_mp_lobby_rfa_anarchy_start()
	if ui_mp_lobby_rfa_anarchy() and rfa_anarchy_settings ~= nil then
		local minutes = Mp_lobby_options_data.rfa_time_limit.current_value	-- (0: no time limit, the timer off)
		if Mp_lobby_options_data.rfa_match_timer.current_value ~= 1 then
			minutes = 0
		end
		rfa_anarchy_settings(minutes, Mp_lobby_options_data.rfa_kill_limit.current_value,
			Mp_lobby_options_data.rfa_bot_count.current_value, Mp_lobby_options_data.rfa_weapon.current_value - 1,
			Mp_lobby_options_data.difficulty.current_value - 1,
			Mp_lobby_options_data.rfa_respawn_time.current_value, Mp_lobby_options_data.rfa_compass.current_value == 1 and 1 or 0,
			Mp_lobby_options_data.rfa_map_vote.current_value == 1 and 1 or 0,
			Mp_lobby_options_data.rfa_regen.current_value == 1 and 1 or 0,
			Mp_lobby_options_data.rfa_weapon_2.current_value - 1, Mp_lobby_options_data.rfa_weapon_3.current_value - 1,
			Mp_lobby_options_data.rfa_weapon_4.current_value - 1, Mp_lobby_options_data.rfa_mode.current_value - 1,
			Mp_lobby_options_data.rfa_bot_ai.current_value - 1, Mp_lobby_options_data.rfa_pickups.current_value - 1)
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
	local client, minutes, kills, bots, weapon, difficulty, respawn, compass, map_vote, regen, weapon_2, weapon_3, weapon_4, mode, bot_ai, pickups = rfa_anarchy_sync(host)
	if client then
		ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass, map_vote, regen, weapon_2, weapon_3, weapon_4, mode, bot_ai, pickups)
		ui_mp_lobby_rfa_client_info()
	end
end

function ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass, map_vote, regen, weapon_2, weapon_3, weapon_4, mode, bot_ai, pickups)
	local data = Mp_lobby_options_data
	if minutes ~= nil and minutes > 0 then	-- (0: the host's timer off; the slider keeps its minutes)
		data.rfa_time_limit.current_value = minutes
		data.rfa_match_timer.current_value = 1
	else
		data.rfa_match_timer.current_value = 2
	end
	data.rfa_kill_limit.current_value = kills
	data.rfa_bot_count.current_value = bots
	data.rfa_weapon.current_value = weapon + 1
	if mode ~= nil then	-- (an older loader gives none)
		data.rfa_mode.current_value = mode + 1
	end
	if bot_ai ~= nil then	-- (an older loader gives none)
		data.rfa_bot_ai.current_value = bot_ai + 1
	end
	if pickups ~= nil then	-- (an older loader gives none)
		data.rfa_pickups.current_value = pickups + 1
	end
	if weapon_2 ~= nil then	-- (an older loader gives none)
		data.rfa_weapon_2.current_value = weapon_2 + 1
		data.rfa_weapon_3.current_value = weapon_3 + 1
		data.rfa_weapon_4.current_value = weapon_4 + 1
	end
	data.difficulty.current_value = difficulty + 1
	data.rfa_respawn_time.current_value = respawn
	if compass then
		data.rfa_compass.current_value = 1
	else
		data.rfa_compass.current_value = 2
	end
	if map_vote then
		data.rfa_map_vote.current_value = 1
	else
		data.rfa_map_vote.current_value = 2
	end
	if regen == false then	-- (nil: an older loader, regen as ever)
		data.rfa_regen.current_value = 2
	else
		data.rfa_regen.current_value = 1
	end
end

-- RFA-Mod: the lobby's script runs again whenever the lobby comes back (from a player's card, the options, ...), and its
-- options start over from their defaults: so Anarchy's MATCH OPTIONS are taken back from the loader, which keeps the
-- last ones chosen (the host's own; a joiner's, the host's).
function ui_mp_lobby_rfa_restore()
	if not ui_mp_lobby_rfa_anarchy() or rfa_anarchy_sync == nil then
		return
	end
	local client, minutes, kills, bots, weapon, difficulty, respawn, compass, map_vote, regen, weapon_2, weapon_3, weapon_4, mode, bot_ai, pickups = rfa_anarchy_sync(mp_is_host())
	ui_mp_lobby_rfa_take_settings(minutes, kills, bots, weapon, difficulty, respawn, compass, map_vote, regen, weapon_2, weapon_3, weapon_4, mode, bot_ai, pickups)
end

Rfa_dots = 0
Rfa_mode_shown = 0	-- (the mode the header last said)
Rfa_team_wait = 0	-- (ticks left waiting for the host to take the player's pick)
Rfa_team_set = 0	-- (TEAM's value as last set from the host's teams: changed since, it's the player's pick)

-- RFA-Mod: Team Anarchy's TEAM line, each tick: changed by the player, his pick goes to the host; else it follows the
-- team the host has him on (the list redrawn when that changes).
function ui_mp_lobby_rfa_team_tick()
	local pick = _GetAnyGlobalSilent("rfa_anarchy_team_pick")
	local team_of = _GetAnyGlobalSilent("rfa_anarchy_lobby_team")
	if not ui_mp_lobby_rfa_team_mode() or pick == nil or team_of == nil then
		Rfa_team_set = 0
		return
	end
	local data = Mp_lobby_options_data.rfa_team
	if Rfa_team_set ~= 0 and data.current_value ~= Rfa_team_set then
		pick(data.current_value - 1)	-- (the player picked)
		Rfa_team_set = data.current_value
		Rfa_team_wait = 40	-- (the host's teams have him on the old team until his pick reaches it: 8 s of 0.2 s ticks, not followed)
		return
	end
	local team = team_of()	-- (the player's own)
	if Rfa_team_wait > 0 then
		Rfa_team_wait = Rfa_team_wait - 1
		if team ~= data.current_value - 1 then
			return
		end
		Rfa_team_wait = 0
	end
	if team == 0 or team == 1 then
		if data.current_value ~= team + 1 or Rfa_team_set == 0 then
			local changed = data.current_value ~= team + 1
			data.current_value = team + 1
			Rfa_team_set = team + 1
			if changed and not Mp_lobby_list:return_state() then
				pcall(ui_mp_lobby_rfa_rebuild)
			end
		end
	elseif Rfa_team_set == 0 then
		Rfa_team_set = data.current_value
	end
end
Rfa_vote_blip = -1	-- (the countdown second last blipped)
function ui_mp_lobby_rfa_bot_slots()
	local shown = -1
	while true do
		ui_mp_lobby_rfa_sync()
		if ui_mp_lobby_rfa_anarchy() and rfa_anarchy_bot ~= nil and Mp_player_list ~= nil and Mp_player_list.rfa_set_bots ~= nil then
			local count = Mp_lobby_options_data.rfa_bot_count.current_value
			if count ~= shown then
				local bots = {}
				for i = 1, count do
					local name, portrait = rfa_anarchy_bot(i, true)	-- (the lobby: the bots alone, not a match's rows)
					bots[i] = {name = name, portrait = portrait}
				end
				Mp_player_list:rfa_set_bots(bots)
				shown = count
			end
		end
		if not ui_mp_lobby_rfa_anarchy() then	-- (Infestation: the host's enemy set reaches a joiner, and his lobby shows it)
			pcall(ui_mp_lobby_rfa_enemy_set_sync)
		end
		pcall(ui_mp_lobby_rfa_place_map)	-- (the map's name and picture for the mode, once it's known)
		if ui_mp_lobby_rfa_anarchy() and Mp_player_list ~= nil and Mp_player_list ~= 0 and Mp_player_list.rfa_team_colors ~= nil then
			-- (Team Anarchy: the cards in their teams' colours; the loader's teams start from the same order)
			local names = Mp_player_list:rfa_team_colors(Mp_lobby_options_data.rfa_mode.current_value >= 2)
			local order = _GetAnyGlobalSilent("rfa_anarchy_lobby_order")
			if order ~= nil and mp_is_host() then
				order(names[1], names[2], names[3], names[4], names[5], names[6], names[7], names[8])
			end
		end
		if ui_mp_lobby_rfa_anarchy() and Mp_lobby_hint_bar ~= 0 then	-- (the header says the mode, as it changes)
			local mode = Mp_lobby_options_data.rfa_mode.current_value
			ui_mp_lobby_rfa_team_tick()
			if mode ~= Rfa_mode_shown then
				ui_mp_lobby_rfa_limit_for_mode(mode)
				if Rfa_mode_shown ~= 0 then
					pcall(ui_mp_lobby_rfa_rebuild)	-- (TEAM comes or goes with the mode)
				end
				Rfa_mode_shown = mode
				local header = "ANARCHY"
				if mode == 2 then
					header = "TEAM ANARCHY"
				elseif mode == 3 then
					header = "DAMAGE CONTROL"
				elseif mode == 4 then
					header = "CAPTURE THE FLAG"
				end
				pcall(Mp_lobby_hint_bar.set_header, Mp_lobby_hint_bar, header)
			end
		end
		pcall(ui_mp_lobby_rfa_place_picture)
		Rfa_dots = Rfa_dots + 1	-- (the waiting dots: one more every 0.2 s tick, . .. ... .... then none)
		if Rfa_dots > 4 then
			Rfa_dots = 0
		end
		if Mp_player_list ~= nil and Mp_player_list.rfa_searching ~= nil then
			pcall(Mp_player_list.rfa_searching, Mp_player_list, Rfa_dots)
		end
		local ok, error_text = pcall(ui_mp_lobby_rfa_vote_tick)	-- (after the bots: a fault in the vote can't stop them showing)
		if not ok and Rfa_vote_error ~= error_text then
			Rfa_vote_error = error_text
			debug_print("vint", "RFA map vote: " .. tostring(error_text) .. "\n")
		end
		delay(0.2)
	end
end

-- RFA-Mod: Infestation's enemy set kept in step: the loader puts the host's in the lobby's data and a joiner's takes it
-- (rfa_infestation_enemy_set, asked every tick); a joiner's lobby shows it under the starting wave (a copy of the
-- difficulty's label and value, in the joiner's info).
Rfa_enemy_label = false
Rfa_enemy_value = false
RFA_ENEMY_NAMES = {"ALIENS", "CULTISTS", "MIXED"}
function ui_mp_lobby_rfa_enemy_set_sync()
	if rfa_infestation_enemy_set == nil then
		return
	end
	local set = rfa_infestation_enemy_set()
	if mp_is_host() then
		return
	end
	Mp_lobby_options_data.enemy_set.current_value = set
	if Rfa_enemy_label == false then
		local label = Vdo_base_object:new("difficulty_label")
		local value = Vdo_base_object:new("difficulty_value")
		if label.handle == 0 or value.handle == 0 then
			return
		end
		Rfa_enemy_label = Vdo_base_object:clone(label.handle)
		Rfa_enemy_value = Vdo_base_object:clone(value.handle)
		Rfa_enemy_label:set_anchor(0, 150)	-- (under the starting wave's, at 98 and 121)
		Rfa_enemy_value:set_anchor(0, 173)
		Rfa_enemy_label:set_text("ENEMY SET")
	end
	Rfa_enemy_value:set_text(RFA_ENEMY_NAMES[set] or "ALIENS")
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

-- RFA-Mod: the map's name (map_label, map_value) and picture moved up, just under the lobby's title, and bigger: each
-- of map_group's pieces moved and scaled once (the group itself is animated by the game).
RFA_MAP_RAISE = 110	-- (how far up)
RFA_MAP_TEXT_SCALE = 1.2
RFA_MAP_IMAGE_W = 340	-- (the picture's size: was 220 x 97)
RFA_MAP_IMAGE_H = 150
RFA_MAP_IMAGE_Y = 119 - RFA_MAP_RAISE + 56	-- (under the bigger name)
RFA_MAP_IMAGE_X = 220 + RFA_MAP_IMAGE_W - 220	-- (the picture is placed by its right edge: its left kept under the name)
Rfa_map_placed = false
RFA_INF_IMAGE_W = 150	-- (Infestation's: right-aligned with Anarchy's, level with MISSION and the name)
RFA_INF_IMAGE_H = 66
RFA_INF_IMAGE_Y = 32	-- (under WAVES COMPLETE's grid: at -2 it covered the grid's last row, 2026-12-24)

function ui_mp_lobby_rfa_place_map()
	if Rfa_map_placed or Map_group == nil or Map_group.handle == 0 then
		return
	end
	if not ui_mp_lobby_rfa_anarchy() then	-- (Infestation: the waves' table is up there; the name stays where the game has it;
		return								-- asked again each tick: a joiner's Anarchy is turned on once he's in)
	end
	Rfa_map_placed = true
	for i, name in ipairs({"map_label", "map_value"}) do
		local text = Vdo_base_object:new(name, Map_group.handle)
		if text.handle ~= 0 then
			local x, y = text:get_anchor()
			text:set_anchor(x, y - RFA_MAP_RAISE + (i - 1) * 12)	-- (the bigger name clear of MAP above it)
			if i == 2 then
				text:set_property("text_scale", RFA_MAP_TEXT_SCALE, RFA_MAP_TEXT_SCALE)
			end
		end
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
	Rfa_level_image_mode = ""
	ui_mp_lobby_rfa_place_picture()
	Rfa_level_image:set_visible(true)
	ui_mp_lobby_rfa_picture_for_tier()	-- RFA-Mod
end

-- RFA-Mod: the picture's place and size: Anarchy's under the raised name, Infestation's smaller, right of the map's name
-- (between the waves' table and the list); asked again each tick, as the mode can change once a joiner is in.
Rfa_level_image_mode = ""
function ui_mp_lobby_rfa_place_picture()
	if Rfa_level_image == nil then
		return
	end
	local mode = "infestation"
	if ui_mp_lobby_rfa_anarchy() then
		mode = "anarchy"
	end
	if mode == Rfa_level_image_mode then
		return
	end
	Rfa_level_image_mode = mode
	if mode == "anarchy" then
		Rfa_level_image:set_anchor(RFA_MAP_IMAGE_X, RFA_MAP_IMAGE_Y)	-- (under the map's name: placed by a screenshot, 2026-12-22; moved up)
		Rfa_level_image:set_screen_size(RFA_MAP_IMAGE_W, RFA_MAP_IMAGE_H)
	else
		Rfa_level_image:set_anchor(RFA_MAP_IMAGE_X, RFA_INF_IMAGE_Y)
		Rfa_level_image:set_screen_size(RFA_INF_IMAGE_W, RFA_INF_IMAGE_H)
	end
end

-- RFA-Mod: Anarchy's MATCH OPTIONS reach up to where the map's picture is: it's hidden while they show.
function ui_mp_lobby_rfa_picture_for_tier()
	-- (the map's name too: it showed faintly through MATCH OPTIONS' rows, dep291)
	if Map_group ~= nil and Map_group.handle ~= 0 then
		local in_options = ui_mp_lobby_rfa_anarchy() and Mp_lobby_current_tier == RFA_MATCH_OPTIONS_TIER
		for i, name in ipairs({"map_value", "map_label"}) do
			local text = Vdo_base_object:new(name, Map_group.handle)
			if text.handle ~= 0 then
				text:set_alpha(in_options and 0 or 1)
			end
		end
	end
	if Rfa_level_image == nil then
		return
	end
	if ui_mp_lobby_rfa_anarchy() and (Mp_lobby_current_tier == RFA_MATCH_OPTIONS_TIER or Rfa_vote_hid_map) then
		Rfa_level_image:set_alpha(0)
	elseif Mp_lobby_current_tier ~= RFA_MATCH_OPTIONS_TIER and not Rfa_vote_hid_map then
		Rfa_level_image:set_alpha(1)
	end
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

-- RFA-Mod: the limit slider for the mode: Anarchy's and Team Anarchy's KILL LIMIT (5 to 50 by 5), Damage Control's
-- SCORE LIMIT (the same slider, x10 points), Capture the Flag's CAPTURE LIMIT (1 to 10; 3 as it's chosen).
Rfa_limit_captures = false	-- (the slider is the capture limit's now)
function ui_mp_lobby_rfa_limit_name()
	local mode = Mp_lobby_options_data.rfa_mode.current_value
	if mode == 3 then
		return "SCORE LIMIT (x10)"
	elseif mode == 4 then
		return "CAPTURE LIMIT"
	end
	return "KILL LIMIT"
end
function ui_mp_lobby_rfa_limit_for_mode(mode)
	local limit = Mp_lobby_options_data.rfa_kill_limit
	limit.label = ui_mp_lobby_rfa_limit_name()
	if mode == 4 then
		limit.min, limit.max, limit.limit, limit.step = 1, 10, 10, 1
		if not Rfa_limit_captures then
			Rfa_limit_captures = true
			if mp_is_host() then
				limit.current_value = 3
			end
		end
	else
		limit.min, limit.max, limit.limit, limit.step = 5, 50, 50, 5
		if Rfa_limit_captures then
			Rfa_limit_captures = false
			if mp_is_host() then
				limit.current_value = 15
			end
		end
	end
	if limit.current_value > limit.max then
		limit.current_value = limit.max
	elseif limit.current_value < limit.min then
		limit.current_value = limit.min
	end
end

-- RFA-Mod: a joiner's lobby shows Anarchy's settings, not Infestation's: BOT DIFFICULTY for the difficulty, and the
-- host's kill limit where the starting wave was.
function ui_mp_lobby_rfa_client_info()
	if not ui_mp_lobby_rfa_anarchy() or mp_is_host() then
		return
	end
	Vdo_base_object:new("difficulty_label"):set_text("BOT DIFFICULTY")
	Vdo_base_object:new("wave_label"):set_text(ui_mp_lobby_rfa_limit_name())
	local kills = Mp_lobby_options_data.rfa_kill_limit.current_value
	if kills == nil or kills <= 0 then
		Client_wave_text:set_text("NONE")
	else
		Client_wave_text:set_text("" .. kills)
	end
	-- (side by side, in one row under the vote's cards, or under the map's picture: the game's places, one under the
	-- other, ran into both, 2026-12-24)
	local top = RFA_CLIENT_ROW_PICTURE
	if ui_mp_lobby_rfa_voting() then
		top = RFA_CLIENT_ROW_VOTE
	end
	local pieces = {{"difficulty_label", 0, 0}, {"difficulty_value", 0, 23}, {"wave_label", RFA_CLIENT_ROW_GAP, 0}, {"wave_value", RFA_CLIENT_ROW_GAP, 23}}
	for i, piece in ipairs(pieces) do
		local object = Vdo_base_object:new(piece[1])
		if object.handle ~= 0 then
			object:set_anchor(piece[2], top + piece[3])
		end
	end
end
RFA_CLIENT_ROW_VOTE = 80	-- (in the joiner's info's group, at 250: under the cards, which end at 317)
RFA_CLIENT_ROW_PICTURE = 216	-- (under the map's picture, which ends at 458)
RFA_CLIENT_ROW_GAP = 190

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

-- ---- RFA-Mod: Anarchy's map vote (MATCH OPTIONS' MAP VOTING; the loader's rfa_anarchy_vote_ballot, _vote and
-- _vote_state) ----
-- On, the lobby's list starts with the vote: two maps drawn at random (the host's lobby draws them) and RANDOM, each with its votes. Each player selects one to vote for it (another: the vote moves; the same again: taken
-- back). The title's line counts down (the loader's: while two or more are in the lobby, offline at once). At 0 the
-- host's lobby starts the match on the choice with the most votes (a tie: one of the tied, at random); RANDOM: a map at
-- random from the list's others. The
-- host's map is the leading one all along (its name and picture). Off, MAP SELECT and START GAME as before.
Rfa_vote_round = -1	-- (the round the list was drawn with)
Rfa_vote_shown = "unset"	-- (whether the list was drawn with the vote: "unset" not yet)
Rfa_vote_values = ""
Rfa_vote_launched = false
Rfa_vote_leader = ""
Rfa_vote_rerolled = false
Rfa_vote_error = ""
RFA_VOTE_SECONDS = 30	-- (the loader's kVoteSeconds and kVoteSecondsAgain: a countdown's full length, "waiting" until it's begun)
RFA_VOTE_SECONDS_AGAIN = 20
RFA_VOTE_SKIP = {anarchy_ruin01 = true, anarchy_ruin03 = true, anarchy_ruin06 = true, anarchy_ruin07 = true, anarchy_ruin08 = true}	-- (the Ruin maps: not Anarchy's)
-- (whether the vote may draw a level: the game's own Infestation levels only, unless the list has none of them, in which
-- case any but the Ruin maps, so the vote never comes up empty)
function ui_mp_lobby_rfa_vote_level(file)
	if RFA_VOTE_LEVELS[file] then
		return true
	end
	for i, level in ipairs(Mp_infestation_levels) do
		if RFA_VOTE_LEVELS[level.filename] then
			return false
		end
	end
	return true
end
-- (the map vote draws only the game's own Infestation levels, mp_levels.xtbl's, day and night: no custom levels)
RFA_VOTE_LEVELS = {mp_inf01 = true, mp_inf02 = true, mp_inf03 = true, mp_inf04 = true, mp_inf05 = true, mp_inf06 = true,
	mp_inf07 = true, mp_inf08 = true, mp_inf01d = true, mp_inf02d = true, mp_inf03d = true, mp_inf04d = true, mp_inf05d = true,
	mp_inf06d = true, mp_inf07d = true, mp_inf08d = true}

function ui_mp_lobby_rfa_voting()
	return ui_mp_lobby_rfa_anarchy() and _GetAnyGlobalSilent("rfa_anarchy_vote_state") ~= nil
		and Mp_lobby_options_data.rfa_map_vote.current_value == 1
end

-- The vote's rows (the two maps, and RANDOM unless it's the last vote), then the rest of a list.
function ui_mp_lobby_rfa_vote_rows(rest)
	local list = {Mp_lobby_options_data.rfa_vote_1, Mp_lobby_options_data.rfa_vote_2}
	if not Rfa_vote_rerolled then
		list[3] = Mp_lobby_options_data.rfa_vote_3
	end
	for i, item in ipairs(rest) do
		list[#list + 1] = item
	end
	return list
end

-- A joiner's list (the vote has a panel of its own).
function ui_mp_lobby_rfa_client_list(rest)
	return ui_mp_lobby_rfa_with_team(rest)
end

-- MAP VOTE's own list (the two maps, RANDOM unless it's the last vote), the line given highlighted.
function ui_mp_lobby_rfa_vote_open(selection)
	ui_mp_lobby_set_current_menu_data(ui_mp_lobby_rfa_vote_rows({}), selection, RFA_VOTE_TIER)
end

-- The lobby's own list again (the host's or a joiner's), the line given highlighted.
function ui_mp_lobby_rfa_base_menu(selection)
	Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
	if Mode == MODE_SYSLINK then
		syslink_build_menu(selection)
	else
		online_build_menu(selection)
	end
end

function ui_mp_lobby_rfa_random(count)
	local n = floor(rand_int(1, count + 0.999))
	if n < 1 then
		n = 1
	elseif n > count then
		n = count
	end
	return n
end

-- A map at random from the lobby's map list (not the vote's own, "skip1" and "skip2", unless there's no other).
function ui_mp_lobby_rfa_random_map(skip1, skip2)
	local left = {}
	local all = {}
	for i, level in ipairs(Mp_infestation_levels) do
		if level.filename ~= nil and level.filename ~= "" and not RFA_VOTE_SKIP[level.filename] and ui_mp_lobby_rfa_vote_level(level.filename) then
			all[#all + 1] = level.filename
			if level.filename ~= skip1 and level.filename ~= skip2 then
				left[#left + 1] = level.filename
			end
		end
	end
	if #left == 0 then
		left = all
	end
	if #left == 0 then
		return skip1
	end
	return left[ui_mp_lobby_rfa_random(#left)]
end

-- The host's new vote: two maps at random from the lobby's map list (none of "avoid"'s, if there are enough).
function ui_mp_lobby_rfa_vote_draw(reroll, avoid)
	local left = {}
	for i, level in ipairs(Mp_infestation_levels) do
		if level.filename ~= nil and level.filename ~= "" and not RFA_VOTE_SKIP[level.filename] and ui_mp_lobby_rfa_vote_level(level.filename) and (avoid == nil or not avoid[level.filename]) then
			left[#left + 1] = {file = level.filename, name = level.name}
		end
	end
	if #left < 2 and avoid ~= nil then
		return ui_mp_lobby_rfa_vote_draw(reroll, nil)
	end
	if #left == 0 then
		return
	end
	local picked = {}
	for i = 1, 2 do
		if #left == 0 then
			picked[i] = picked[1]
		else
			local n = ui_mp_lobby_rfa_random(#left)
			picked[i] = left[n]
			left[n] = left[#left]
			left[#left] = nil
		end
	end
	rfa_anarchy_vote_ballot(picked[1].file, picked[1].name, picked[2].file, picked[2].name, "", "RANDOM", reroll)
end

-- The list drawn again if it's the lobby's own that shows (the host's or a joiner's), or MAP VOTE's (with the vote
-- off: the lobby's own).
function ui_mp_lobby_rfa_rebuild()
	if Mp_lobby_list:return_state() then
		return
	end
	local selection = Mp_lobby_list:get_selection()
	if Mp_lobby_current_tier == RFA_VOTE_TIER then
		if ui_mp_lobby_rfa_voting() then
			if selection > #ui_mp_lobby_rfa_vote_rows({}) then
				selection = 1
			end
			ui_mp_lobby_rfa_vote_open(selection)
		else
			ui_mp_lobby_rfa_base_menu(1)
		end
		return
	end
	if Mp_lobby_current_tier ~= HOST_GAME_TIER and Mp_lobby_current_tier ~= CLIENT_GAME_TIER then
		return
	end
	ui_mp_lobby_rfa_base_menu(selection)
end

-- "2 VOTES", marked when it's the player's own.
function ui_mp_lobby_rfa_vote_text(count, mine)
	local text = count .. " VOTES"
	if count == 1 then
		text = "1 VOTE"
	end
	if mine then
		text = "YOUR VOTE  " .. text
	end
	return text
end

function ui_mp_lobby_rfa_vote_tick()
	local voting = ui_mp_lobby_rfa_voting()
	if voting ~= Rfa_vote_shown then	-- (turned on or off: the list again)
		Rfa_vote_shown = voting
		Rfa_vote_round = -1
		ui_mp_lobby_rfa_rebuild()
	end
	if not voting then
		ui_mp_lobby_rfa_vote_timer("")
		ui_mp_lobby_rfa_vote_panel({})
		if Rfa_vote_focus > 0 then
			ui_mp_lobby_rfa_vote_focus(0)
		end
		return
	end
	local host = mp_is_host()
	local has = rfa_anarchy_vote_state(host)
	if host and not has then
		ui_mp_lobby_rfa_vote_draw(false, nil)
	end
	local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine, vetoed, rerolled, round = rfa_anarchy_vote_state(host)
	if not on then
		return
	end
	local data = Mp_lobby_options_data
	data.rfa_vote_1.label = n1
	data.rfa_vote_1.options = {ui_mp_lobby_rfa_vote_text(c1, mine == 1)}
	data.rfa_vote_2.label = n2
	data.rfa_vote_2.options = {ui_mp_lobby_rfa_vote_text(c2, mine == 2)}
	data.rfa_vote_3.label = "RANDOM"
	data.rfa_vote_3.options = {ui_mp_lobby_rfa_vote_text(c3, mine == 3)}
	local values = data.rfa_vote_1.options[1] .. "/" .. data.rfa_vote_2.options[1] .. "/" .. data.rfa_vote_3.options[1]
	-- MAP VOTE's line: the countdown
	local length = RFA_VOTE_SECONDS
	local what = "VOTE ENDS IN "
	if rerolled then
		length = RFA_VOTE_SECONDS_AGAIN
		what = "FINAL VOTE ENDS IN "
	end
	local clock = "WAITING FOR PLAYERS"
	for i = 1, Rfa_dots do
		clock = clock .. "."
	end
	if seconds < length then
		clock = what .. "0:" .. (seconds < 10 and "0" or "") .. seconds
	end
	-- the last 5 seconds: the game's round-countdown blip each second, and the wave timer's tone at 0 (once each)
	if seconds < length and seconds <= 5 and seconds ~= Rfa_vote_blip then
		Rfa_vote_blip = seconds
		if seconds > 0 then
			play_ui_sound("MP_ROUND_COUNTER_BLIP")
		else
			play_ui_sound("INT_MP_WAVE_TIMER_3")
		end
	elseif seconds > 5 then
		Rfa_vote_blip = -1
	end
	local names = {n1, n2, "RANDOM"}
	if mine >= 1 and mine <= 3 then
		data.rfa_vote_open.options = {"< " .. names[mine] .. " >"}
	else
		data.rfa_vote_open.options = {"< PICK ONE >"}
	end
	values = values .. "/" .. data.rfa_vote_open.options[1]
	if round ~= Rfa_vote_round then	-- (new maps: their names, and RANDOM gone after it won, so the whole list again)
		Rfa_vote_round = round
		Rfa_vote_rerolled = rerolled
		Rfa_vote_values = values
		Rfa_vote_launched = false
		ui_mp_lobby_rfa_rebuild()
	elseif values ~= Rfa_vote_values then
		Rfa_vote_values = values
		if (Mp_lobby_current_tier == HOST_GAME_TIER or Mp_lobby_current_tier == CLIENT_GAME_TIER or Mp_lobby_current_tier == RFA_VOTE_TIER) and not Mp_lobby_list:return_state() then
			ui_mp_lobby_rfa_vote_values()
		end
	end
	ui_mp_lobby_rfa_vote_timer(clock)	-- (beside the map's name)
	local panel = {
		{name = n1, count = c1, mine = mine == 1, file = f1},
		{name = n2, count = c2, mine = mine == 2, file = f2},
	}
	if not rerolled then
		panel[3] = {name = "RANDOM", count = c3, mine = mine == 3, file = ""}
	end
	local had = #Rfa_vote_cards
	ui_mp_lobby_rfa_vote_panel(panel)
	if #Rfa_vote_cards ~= had then	-- (new cards: their clicks)
		ui_mp_lobby_rfa_vote_mouse()
	end
	if Rfa_vote_focus > 0 and Mp_lobby_current_tier ~= HOST_GAME_TIER and Mp_lobby_current_tier ~= CLIENT_GAME_TIER then
		Rfa_vote_focus = 0	-- (another list showing: the panel lets go)
	end
	ui_mp_lobby_rfa_picture_for_tier()	-- (a dropdown shut shows the picture again: hidden again under MATCH OPTIONS)
	if not host then
		return
	end
	-- the host: its map the leading one, and at 0 the result
	local files = {f1, f2}
	local counts = {c1, c2}
	local best = 1
	if c2 > c1 then
		best = 2
	end
	if files[best] ~= Rfa_vote_leader and files[best] ~= "" then
		Rfa_vote_leader = files[best]
		rf4_mp_lobby_set_current_infestation_level(files[best])
	end
	if seconds <= 0 and not Rfa_vote_launched then
		-- the most votes wins (a tie: one of those at random); RANDOM winning starts on a map at random, one of the
		-- list's other maps (not the two on the cards, unless there are no others)
		local tops = {}
		local most = c1
		if c2 > most then
			most = c2
		end
		if not rerolled and c3 > most then
			most = c3
		end
		if c1 == most then
			tops[#tops + 1] = 1
		end
		if c2 == most then
			tops[#tops + 1] = 2
		end
		if not rerolled and c3 == most then
			tops[#tops + 1] = 3
		end
		local winner = tops[ui_mp_lobby_rfa_random(#tops)]
		local file = files[winner]
		if winner == 3 then
			file = ui_mp_lobby_rfa_random_map(f1, f2)
		end
		Rfa_vote_launched = true
		rf4_mp_lobby_set_current_infestation_level(file)
		Rfa_vote_leader = file
		thread_new("ui_mp_lobby_rfa_vote_launch")
	end
end

-- The vote's countdown beside the map's name: on MAP's line above it (a copy of that label, RFA_VOTE_TIMER_X right of
-- it, in the vote's blue; "" hides it). (Placed by MAP's own anchor: a text's screen size is its whole box, not its
-- words, so placing it after the name's width put it far off to the right; and the copy is named "map_label" too, so
-- MAP is found once and its place taken once: found again each moment it was the copy, which moved on every time.)
Rfa_vote_timer_text = false
Rfa_vote_timer_label = false	-- (MAP's own label, found once: the copy has its name too, so a later find can give the copy)
Rfa_vote_timer_at = false	-- (MAP's place, taken once)
RFA_VOTE_TIMER_X = 110	-- (right of MAP VOTE)

-- The vote's cards, always in view while it's on, where the map's name and picture were (they're hidden meanwhile;
-- MAP above them says MAP VOTE, the countdown beside it): a card per choice side by side, each in its frame: its map's
-- picture (the loader's rfa_anarchy_map_card; RANDOM a "?"), its name (the name alone in its text, so the
-- game shows a map's name tag as its name), its votes, and YOUR VOTE on the player's own. Each card is picked on its
-- own: up from the top of the lobby's list goes onto the cards, left / right move along them, A votes for the one
-- highlighted (A on the player's own vote takes it back), down or B go back to the list; a click on a card votes for
-- it. The frame: blue on the player's own vote, white on the card highlighted, grey otherwise. Every piece is a copy
-- (of the salvage box's plain square, ui_hud_square, or of the map's name), made in the map's group and kept (not
-- found by name again).
Rfa_vote_cards = {}
Rfa_vote_focus = 0	-- (the card highlighted; 0: the list has the highlight)
Rfa_vote_choices = 0	-- (how many cards show)
Rfa_vote_hid_map = false	-- (the map's own name and picture hidden for the cards)
RFA_CARD_X = 0	-- (the first card's top left in the map's group: under MAP, where the map's name was; three end clear of
RFA_CARD_Y = -76	-- the players' list)
RFA_CARD_W = 148
RFA_CARD_H = 150
RFA_CARD_GAP = 8
RFA_CARD_PIC_H = 62	-- (140 wide: the pictures are 400 x 176)
RFA_CARD_EDGE = 2
function ui_mp_lobby_rfa_vote_label()
	if Map_group == nil or Map_group.handle == 0 then
		return nil
	end
	if Rfa_vote_timer_label == false then
		local found = Vdo_base_object:new("map_label", Map_group.handle)
		if found.handle == 0 then
			return nil
		end
		Rfa_vote_timer_label = found
	end
	return Rfa_vote_timer_label
end
Rfa_vote_square = false	-- (the salvage box's square, found once)
Rfa_vote_name_text = false	-- (the map's name, found once)
function ui_mp_lobby_rfa_card_square(x, y, w, h, depth)
	if Rfa_vote_square == false then
		Rfa_vote_square = Vdo_base_object:new("salvage_bg")
	end
	local piece = Vdo_base_object:new_base(vint_object_clone(Rfa_vote_square.handle, Map_group.handle))
	vint_set_property(piece.handle, "auto_offset", "nw")
	piece:set_anchor(x, y)
	piece:set_screen_size(w, h)
	piece:set_alpha(1)
	vint_set_property(piece.handle, "depth", depth)
	piece.w = w
	piece.h = h
	return piece
end
-- (whether a name is a localization tag, MP_..., which the game shows as its own, shorter, text)
function ui_mp_lobby_rfa_is_tag(name)
	local lib = _GetAnyGlobalSilent("string")	-- (the string library may not be there: then a tag counts as a name)
	if lib == nil or lib.byte == nil then
		return false
	end
	local m, p, u = lib.byte(name, 1, 3)
	return m == 77 and p == 80 and u == 95
end

function ui_mp_lobby_rfa_card_text(x, y, scale)
	if Rfa_vote_name_text == false then
		Rfa_vote_name_text = Vdo_base_object:new("map_value", Map_group.handle)
	end
	local text = Vdo_base_object:new_base(vint_object_clone(Rfa_vote_name_text.handle, Map_group.handle))
	text:set_anchor(x, y)
	text:set_property("text_scale", scale, scale)
	text:set_alpha(1)
	vint_set_property(text.handle, "depth", -3)
	return text
end
function ui_mp_lobby_rfa_card(i)
	local x = RFA_CARD_X + (i - 1) * (RFA_CARD_W + RFA_CARD_GAP)
	local y = RFA_CARD_Y
	local e = RFA_CARD_EDGE
	local card = {}
	card.bg = ui_mp_lobby_rfa_card_square(x, y, RFA_CARD_W, RFA_CARD_H, 4)
	card.bg:set_color(0, 0, 0)
	card.bg:set_alpha(0.5)
	card.edges = {
		ui_mp_lobby_rfa_card_square(x, y, RFA_CARD_W, e, -1),
		ui_mp_lobby_rfa_card_square(x, y + RFA_CARD_H - e, RFA_CARD_W, e, -1),
		ui_mp_lobby_rfa_card_square(x, y, e, RFA_CARD_H, -1),
		ui_mp_lobby_rfa_card_square(x + RFA_CARD_W - e, y, e, RFA_CARD_H, -1),
	}
	card.pic = ui_mp_lobby_rfa_card_square(x + 4, y + 4, RFA_CARD_W - 8, RFA_CARD_PIC_H, 0)
	card.pic_shown = ""
	card.ask = ui_mp_lobby_rfa_card_text(x + RFA_CARD_W / 2 - 10, y + 16, 1.4)
	card.ask:set_text("?")
	card.name = ui_mp_lobby_rfa_card_text(x + 8, y + RFA_CARD_PIC_H + 10, 0.5)
	card.votes = ui_mp_lobby_rfa_card_text(x + 8, y + RFA_CARD_PIC_H + 32, 0.65)
	card.mine = ui_mp_lobby_rfa_card_text(x + 8, y + RFA_CARD_H - 24, 0.42)
	card.mine:set_text("YOUR VOTE")
	card.mine:set_color(60, 140, 255)
	return card
end
function ui_mp_lobby_rfa_card_visible(card, shown)
	card.bg:set_visible(shown)
	for j, edge in ipairs(card.edges) do
		edge:set_visible(shown)
	end
	card.pic:set_visible(shown and card.pic_shown ~= "")
	card.ask:set_visible(false)
	card.name:set_visible(shown)
	card.votes:set_visible(shown)
	card.mine:set_visible(false)
end

-- The map's own name and picture hidden while the cards show (and MAP says MAP VOTE), and back after.
function ui_mp_lobby_rfa_vote_hide_map(hide)
	if hide == Rfa_vote_hid_map or ui_mp_lobby_rfa_vote_label() == nil then
		return
	end
	Rfa_vote_hid_map = hide
	local name = Vdo_base_object:new("map_value", Map_group.handle)
	name:set_visible(not hide)
	if hide then
		Rfa_vote_timer_label:set_text("MAP VOTE")
	else
		Rfa_vote_timer_label:set_text("MAP")
	end
	ui_mp_lobby_rfa_picture_for_tier()
end

-- choices: {{name, count, mine, file}, ...} ({} hides the cards)
function ui_mp_lobby_rfa_vote_panel(choices)
	if ui_mp_lobby_rfa_vote_label() == nil then
		return
	end
	ui_mp_lobby_rfa_vote_hide_map(#choices > 0)
	Rfa_vote_choices = #choices
	if Rfa_vote_focus > #choices then
		Rfa_vote_focus = #choices
	end
	for i, choice in ipairs(choices) do
		if Rfa_vote_cards[i] == nil then
			Rfa_vote_cards[i] = ui_mp_lobby_rfa_card(i)
		end
		local card = Rfa_vote_cards[i]
		-- the picture
		local picture = ""
		local map_card = _GetAnyGlobalSilent("rfa_anarchy_map_card")
		if choice.file ~= nil and choice.file ~= "" and map_card ~= nil then
			picture = map_card(choice.file)
		end
		if picture ~= card.pic_shown then
			card.pic_shown = picture
			if picture ~= "" then
				card.pic:set_image(picture)
				card.pic:set_screen_size(card.pic.w, card.pic.h)
				card.pic:set_color(255, 255, 255)
			end
		end
		ui_mp_lobby_rfa_card_visible(card, true)
		card.ask:set_visible(choice.file == nil or choice.file == "")
		-- the words
		card.name:set_text(choice.name)
		local scale = 0.5	-- (a long name, a custom level's, made smaller to fit its card; the game's are tags, shown short)
		if choice.name ~= nil and #choice.name > 13 and not ui_mp_lobby_rfa_is_tag(choice.name) then
			scale = 0.5 * 13 / #choice.name
			if scale < 0.3 then
				scale = 0.3
			end
		end
		card.name:set_property("text_scale", scale, 0.5)
		local votes = choice.count .. " VOTES"
		if choice.count == 1 then
			votes = "1 VOTE"
		end
		card.votes:set_text(votes)
		card.mine:set_visible(choice.mine)
		-- the frame
		local r, g, b = 60, 60, 60
		if choice.mine then
			r, g, b = 60, 140, 255
		elseif Rfa_vote_focus == i then
			r, g, b = 255, 255, 255
		end
		for j, edge in ipairs(card.edges) do
			edge:set_color(r, g, b)
		end
		if Rfa_vote_focus == i then
			card.name:set_color(255, 255, 255)
		else
			card.name:set_color(200, 200, 200)
		end
	end
	for i = #choices + 1, #Rfa_vote_cards do
		ui_mp_lobby_rfa_card_visible(Rfa_vote_cards[i], false)
	end
	if Mp_lobby_current_tier == RFA_MATCH_OPTIONS_TIER then	-- (MATCH OPTIONS reach up over the cards: hidden meanwhile)
		for i, card in ipairs(Rfa_vote_cards) do
			ui_mp_lobby_rfa_card_visible(card, false)
		end
	end
end

-- The highlight onto a card or back to the list (0).
function ui_mp_lobby_rfa_vote_focus(index)
	Rfa_vote_focus = index
	Mp_lobby_list:toggle_highlight(index == 0)
	ui_mp_lobby_rfa_vote_tick()
end

-- Up: onto the cards from the top of the lobby's list; on the cards, down goes back to the list.
function ui_mp_lobby_rfa_vote_nav(direction)
	if Rfa_vote_focus > 0 then
		if direction > 0 then
			play_ui_sound( "INT_TOGGLE_UD" )
			ui_mp_lobby_rfa_vote_focus(0)
		end
		return true
	end
	if direction > 0 or not ui_mp_lobby_rfa_voting() or Rfa_vote_choices == 0 or Focus ~= FOCUS_MENU or not Mp_list_highlight_enabled then
		return false
	end
	if (Mp_lobby_current_tier ~= HOST_GAME_TIER and Mp_lobby_current_tier ~= CLIENT_GAME_TIER) or Mp_lobby_list:return_state() then
		return false
	end
	if Mp_lobby_list:get_selection() ~= 1 then
		return false
	end
	play_ui_sound( "INT_TOGGLE_UD" )
	local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine = rfa_anarchy_vote_state(mp_is_host())
	if mine >= 1 and mine <= Rfa_vote_choices then
		ui_mp_lobby_rfa_vote_focus(mine)
	else
		ui_mp_lobby_rfa_vote_focus(1)
	end
	return true
end

-- Left / right on the cards: along them (round from the last to the first). True if the cards have the highlight.
function ui_mp_lobby_rfa_vote_side(direction)
	if Rfa_vote_focus == 0 then
		return false
	end
	local index = Rfa_vote_focus + direction
	if index > Rfa_vote_choices then
		index = 1
	elseif index < 1 then
		index = Rfa_vote_choices
	end
	play_ui_sound( "INT_TOGGLE_UD" )
	ui_mp_lobby_rfa_vote_focus(index)
	return true
end

-- A vote for a card's choice (the player's own again: taken back).
function ui_mp_lobby_rfa_vote_choose(choice)
	local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine, vetoed, rerolled = rfa_anarchy_vote_state(mp_is_host())
	if not on or choice < 1 or choice > Rfa_vote_choices then
		play_ui_sound( "INT_BACK" )
		return
	end
	play_ui_sound( "INT_SELECT" )
	if choice == mine then
		choice = 0
	end
	rfa_anarchy_vote(choice)
	ui_mp_lobby_rfa_vote_tick()
end

-- The cards clickable (their backgrounds and pictures): added whenever the list's mouse inputs are.
function ui_mp_lobby_rfa_vote_mouse()
	if Mp_mouse_input_tracker == 0 then
		return
	end
	for i, card in ipairs(Rfa_vote_cards) do
		Mp_mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_lobby_mouse_click", TEXT_CHAT_INPUT_PRIORITY, card.bg.handle)
		Mp_mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_lobby_mouse_click", TEXT_CHAT_INPUT_PRIORITY, card.pic.handle)
	end
end
function ui_mp_lobby_rfa_vote_click(target_handle)
	if target_handle == nil or target_handle == 0 then
		return false
	end
	for i, card in ipairs(Rfa_vote_cards) do
		if i <= Rfa_vote_choices and (target_handle == card.bg.handle or target_handle == card.pic.handle) then
			ui_mp_lobby_rfa_vote_choose(i)
			return true
		end
	end
	return false
end

function ui_mp_lobby_rfa_vote_timer(text)
	if Map_group == nil or Map_group.handle == 0 then
		return
	end
	if Rfa_vote_timer_label == false then
		local found = Vdo_base_object:new("map_label", Map_group.handle)
		if found.handle == 0 then
			return
		end
		Rfa_vote_timer_label = found
	end
	local label = Rfa_vote_timer_label
	if Rfa_vote_timer_text == false then
		if text == "" then
			return
		end
		Rfa_vote_timer_text = Vdo_base_object:clone(label.handle)
		Rfa_vote_timer_text:set_color(60, 140, 255)
	end
	Rfa_vote_timer_text:set_visible(text ~= "")
	if text == "" then
		return
	end
	Rfa_vote_timer_text:set_text(text)
	if Rfa_vote_timer_at == false then
		local x, y = label:get_anchor()
		Rfa_vote_timer_at = {x = x + RFA_VOTE_TIMER_X, y = y}
	end
	Rfa_vote_timer_text:set_anchor(Rfa_vote_timer_at.x, Rfa_vote_timer_at.y)
end

-- The host's lobby starts the match (as START GAME does), the map having had a moment to be set.
function ui_mp_lobby_rfa_vote_launch()
	delay(0.5)
	Global_last_lobby_tier = ui_mp_lobby_get_base_lobby_tier()
	ui_mp_lobby_rfa_anarchy_start()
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
	else
		delay(3)
		Rfa_vote_launched = false	-- (it couldn't start yet: tried again)
	end
end

-- The vote's rows' values set on the list as it is (no redraw, no sound).
function ui_mp_lobby_rfa_vote_values()
	local shown = Mp_lobby_list:return_data()
	if shown == nil or Mp_lobby_list.buttons == nil then
		return
	end
	for i, item in ipairs(shown) do
		local button = Mp_lobby_list.buttons[i]
		if button ~= nil and item.id ~= nil and item.id >= ID_RFA_VOTE_MAP and item.id <= ID_RFA_VOTE_OPEN then
			button:set_value(item.options[1])
		end
	end
end

-- MAP VOTE in the lobby's list, highlighted: left / right (and A, as right) move the player's vote along the choices
-- (the two maps, RANDOM unless it's the last vote; round from the last to the first). True if it was taken.
function ui_mp_lobby_rfa_vote_step(direction, pressed)
	if not ui_mp_lobby_rfa_voting() or Focus ~= FOCUS_MENU or Mp_lobby_list:return_state() then
		return false
	end
	if pressed ~= true then
		local shown = Mp_lobby_list:return_data()
		local item = shown ~= nil and shown[Mp_lobby_list:get_selection()] or nil
		if item == nil or item.id ~= ID_RFA_VOTE_OPEN then
			return false
		end
	end
	local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine, vetoed, rerolled = rfa_anarchy_vote_state(mp_is_host())
	if not on then
		return false
	end
	local count = 3
	if rerolled then
		count = 2
	end
	local choice = mine
	if choice < 1 or choice > count then
		if direction > 0 then
			choice = 1
		else
			choice = count
		end
	else
		choice = choice + direction
		if choice > count then
			choice = 1
		elseif choice < 1 then
			choice = count
		end
	end
	play_ui_sound( "INT_TOGGLE_UD" )
	rfa_anarchy_vote(choice)
	ui_mp_lobby_rfa_vote_tick()
	return true
end

-- A vote: for that one (the same again: taken back).
function ui_mp_lobby_rfa_vote_pick(selected_id)
	local on, seconds, n1, n2, n3, f1, f2, f3, c1, c2, c3, vetoes, players, mine, vetoed, rerolled = rfa_anarchy_vote_state(mp_is_host())
	local choice = selected_id - ID_RFA_VOTE_MAP + 1
	if not on or choice < 1 or choice > 3 or (choice == 3 and rerolled) then
		play_ui_sound( "INT_BACK" )
		return
	end
	play_ui_sound( "INT_SELECT" )
	if choice == mine then
		choice = 0
	end
	rfa_anarchy_vote(choice)
	ui_mp_lobby_rfa_vote_tick()
end
