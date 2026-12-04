-- [RFA] RFA-Mod: in the Custom Missions mode (the main menu's CUSTOM MISSIONS, pack 7 through the loader) this menu is
-- titled CUSTOM MISSIONS and has a row for each of the pack's missions (dlc07_sp_levels.xtbl) in place of New Game;
-- choosing one starts it (rfa_custom_missions_choose, then the game's New Game). Path to War's menu is unchanged.
--------------
-- MENU IDS --
--------------

-- Top menu general
local NEW_GAME_ID				= 1
local CONTINUE_ID				= 2
local LOAD_GAME_ID			= 3
local OPTIONS_ID				= 4
local PS3_DELETE_GAME_ID	= 5
local RFA_CUSTOM_MISSION_ID	= 1000 -- [RFA] + the mission's number (from 1) in the custom missions pack

-- Options sub-menu
local OPTIONS_CONTROLLERS_ID	= 201
local OPTIONS_GAMEPLAY_ID		= 202
local OPTIONS_AUDIO_ID			= 203
local OPTIONS_VIDEO_ID			= 204

local DLC_MENU_TIER				= 1
local OPTIONS_TIER				= 2

-- Special next-screen strings
local NEXT_SCREEN_LOAD_GAME	= "next_screen_load_game"
local NEXT_SCREEN_PS3_DELETE	= "next_screen_ps3_delete"

----------
-- DATA --
----------

local MENU_DATA = {
	MAIN_CONTINUE = {
		{label = "MENU_CONTINUE_UC",	id = CONTINUE_ID},
	},

	MAIN_NEW_GAME = {
		{label = "MENU_NEW_GAME",		id = NEW_GAME_ID},
	},

	MAIN_HAS_PROFILE = {
		{label = "MENU_LOAD_GAME",		id = LOAD_GAME_ID},
	},

	MAIN_PS3_DELETE = {
		{label = "MENU_DELETE_GAME",	id = PS3_DELETE_GAME_ID},
	},

	MAIN_GENERAL = {		-- Other stuff at top level
		{label = "MENU_OPTIONS_UC",		id = OPTIONS_ID},
	},

	OPTIONS_SUB_MENU = {
		{label = "MENU_CONTROLS_UC",		id = OPTIONS_CONTROLLERS_ID},
		{label = "MENU_GAMEPLAY_UC",		id = OPTIONS_GAMEPLAY_ID},
		{label = "MENU_AUDIO_UC",			id = OPTIONS_AUDIO_ID},
		{label = "MENU_VIDEO_UC",			id = OPTIONS_VIDEO_ID},
	},
}
-------------
-- GLOBALS --
-------------

local Texticles = {}

local Top_menu_data = {}

local Input_tracker
local Mouse_input_tracker

local Anims = {}
local Hint_bar, List, Sub_list

local Tween_done = true

local Next_screen = nil

local Ui_dlc_menu_update_thread_handle = INVALID_THREAD_HANDLE

-- [RFA] Custom missions: the loader's (rfa_loader.dll) answers, when it has them.
local function rfa_custom_missions_on() -- [RFA]
	return _GetAnyGlobalSilent("rfa_custom_missions_active") ~= nil and rfa_custom_missions_active() -- [RFA]
end -- [RFA]
local Rfa_custom_missions = {} -- [RFA] {mission =, level =} for each row


function ui_dlc_menu_init()

	-- Subscribe to the button presses we need
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_dlc_menu_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_dlc_menu_button_b", 50)
	Input_tracker:add_input("nav_up", "ui_dlc_menu_nav_up", 50)
	Input_tracker:add_input("nav_down", "ui_dlc_menu_nav_down", 50)
	Input_tracker:subscribe(true)

	Mouse_input_tracker = Vdo_input_tracker:new()

	-- Set button text
	Hint_bar = Vdo_hint_bar:new("hint_bar", 0, vint_document_find("ui_background_video"))
	
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")
	local hint_data = {back_button, "MENU_BACK"}
	Hint_bar:set_hints(hint_data)
	
	if rfa_custom_missions_on() then -- [RFA]
		Hint_bar:set_header("CUSTOM MISSIONS", COLOR_HIGHLIGHT_BAR) -- [RFA]
	else -- [RFA]
		Hint_bar:set_header("MENU_DLC04_MISSIONS_TITLE", COLOR_HIGHLIGHT_BAR)
	end -- [RFA]
	Hint_bar:set_value("")	-- Updated later

	-- Initialize the list object
	List = Vdo_menu_list:new("list")
	Sub_list = Vdo_menu_list:new("list2")

	--Animation Stuff
	local alpha_tween = Vdo_tween_object:new("list_alpha_twn")
	alpha_tween:set_end_event("ui_dlc_menu_animate")

	alpha_tween = Vdo_tween_object:new("list_alpha_twn_1")
	alpha_tween:set_end_event("ui_dlc_menu_animate")

	alpha_tween = Vdo_tween_object:new("list2_alpha_twn_1")
	alpha_tween:set_end_event("ui_dlc_menu_animate")

	alpha_tween = Vdo_tween_object:new("list2_alpha_twn_2")

	alpha_tween = Vdo_tween_object:new("list_alpha_twn2")

	Anims.list_out = Vdo_anim_object:new("list_anim_out")
	Anims.list_in = Vdo_anim_object:new("list_anim_in")
	Anims.list_in2 = Vdo_anim_object:new("list_anim_in2")
	Anims.sub_list_out = Vdo_anim_object:new("list2_anim_out")
	Anims.sub_list_in = Vdo_anim_object:new("list2_anim_in")
	Anims.menu_in = Vdo_anim_object:new("menu_animate_in")
	Anims.menu_out = Vdo_anim_object:new("menu_animate_out")
	Anims.menu_tier_1_out = Vdo_anim_object:new("list_anim_out_screen")

	local menu_out_tween = Vdo_base_object:new("list2_alpha_twn_3")
	menu_out_tween:set_property("end_event", "ui_dlc_menu_load_screen")

	local menu_tier_1_out_tween = Vdo_base_object:new("list_alpha_twn2_1")
	menu_tier_1_out_tween:set_property("end_event", "ui_dlc_menu_load_screen")

	local menu_tier_1_in_tween = Vdo_tween_object:new("list2_scale_twn_1")
	menu_tier_1_in_tween:set_property("end_event", "ui_dlc_menu_animate")

	local tech_module = Vdo_tech_module:new("tech_module")
	tech_module:module_animate_in()

	local tech_meter = Vdo_tech_meter:new("tech_meter")
	tech_meter:meter_animate_in()

	local tech_corner = Vdo_tech_corner:new("tech_corner_1")
	tech_corner:play()

	-- Little scrolling texticles
	Texticles.scrolling_text1 = Vdo_scrolling_text:new("scrolling_text1")
	Texticles.scrolling_text2 = Vdo_scrolling_text:new("scrolling_text2")
	Texticles.scrolling_text3 = Vdo_scrolling_text:new("scrolling_text3")
	local text1_string = {
		[1] = "23908475290348   324578345234785   2374589239485729";
		[2] = "259384572384           2349857398547tam87694";
		[3] = "457368954746           845gnuechtel4576498";
		[4] = "43297873                                                958sdrose67584938";
		[5] = "54898062                                                084533498023tam2311111";
		[6] = "3423425645345987345345                          5468974593";
		[7] = "\n ";
		[8] = "879549738495765                                      0721334432";
		[9] = "4508montgomery570234                                                         534kim3049345";
		[10] = "453986tam48567498567                             56987496834756987547233245";
		[11] = "5rose8405   54                                081234874";
		[12] = "4325435345                                            50897596470394tam603485";
	}
	local text2_string = {
		[1] = "214523215234563        78   7899925349582734535                                                    984759kim423453745";
		[2] = "987653498679345        54  3290875montgomery544235324                      234098501montgomery8945689";
		[3] = "234589893284         096802356234789273485938533479485";
		[4] = "20394850236753460983495gnuechtel72394568723945890685";
		[5] = "\n ";
		[6] = "04895234527349527134098511115230sdrose0635         42039845620893457690348gnuechtel39246534890756983456";
		[7] = "45827394587234985678023094867923856               0895234609834579683745638495654689734";
		[8] = "gnuechtel montgomery tam rose kim";
	}

	Texticles.scrolling_text1:run_text(text1_string, 0.001, true, 5)
	Texticles.scrolling_text2:run_text(text2_string, 0.001, true, 3)
	Texticles.scrolling_text3:run_text(text1_string, 0.01, true, 2)

	vint_dataitem_add_subscription("dlc_menu_update", "update", "ui_dlc_menu_update")

	ui_dlc_menu_update_top_menu_and_draw()

	-- [RFA] Back from MISSION COMPLETE: straight on to the main menu, as Back here does
	if _GetAnyGlobalSilent("rfa_custom_missions_leave") ~= nil and rfa_custom_missions_leave() then -- [RFA]
		rf4_dlc_menu_end() -- [RFA]
	end -- [RFA]
end

function ui_dlc_menu_cleanup()
	-- Nuke the scrolling texticles
	for idx, val in pairs(Texticles) do
		val:object_destroy()
	end

	-- Nuke all button subscriptions
	Input_tracker:subscribe(false)
	Mouse_input_tracker:subscribe(false)
	
	Hint_bar:set_header("")
	Hint_bar:set_value("")
end

function dlc_menu_input_allowed()
	return Tween_done and thread_check_done(Ui_dlc_menu_update_thread_handle)
end

-- Constructs the top level menu menu based on init flags
function ui_dlc_menu_construct_top_menu()

	Top_menu_data = {}
	local num_data = 0

	-- Helper function that loops through a list of data and tacks them onto the list
	local function tack_on_data(data)
		for i, info in ipairs(data) do
			num_data = num_data + 1
			Top_menu_data[num_data] = info
		end
	end
	
	-- Check for save games
	if rf4_dlc_menu_has_save_games() then
		tack_on_data(MENU_DATA.MAIN_CONTINUE)
	end

	if rfa_custom_missions_on() then -- [RFA] a row for each custom mission, in place of New Game
		Rfa_custom_missions = {} -- [RFA]
		for n = 1, rfa_custom_missions_count() do -- [RFA]
			-- [RFA] the mission's and level's names, then (newer loaders) their labels: "RFA TEST", "world_08_03"
			-- (the game's Lua has no string library, so the loader makes them)
			local mission, level, mission_label, level_label = rfa_custom_missions_get(n) -- [RFA]
			if mission then -- [RFA]
				Rfa_custom_missions[n] = {mission = mission_label or mission, level = level_label or level} -- [RFA]
				tack_on_data({{label = mission_label or mission, id = RFA_CUSTOM_MISSION_ID + n}}) -- [RFA]
			end -- [RFA]
		end -- [RFA]
	else -- [RFA]
		tack_on_data(MENU_DATA.MAIN_NEW_GAME)
	end -- [RFA]

	if is_signed_into_profile() then
		tack_on_data(MENU_DATA.MAIN_HAS_PROFILE)

		if is_ps3() then
			tack_on_data(MENU_DATA.MAIN_PS3_DELETE)
		end
	end

	-- Everything else
	tack_on_data(MENU_DATA.MAIN_GENERAL)
end

function ui_dlc_menu_update_top_menu_and_draw(saved_id)
	-- Now construct the top level menu from the flags
	ui_dlc_menu_construct_top_menu()

	if Global_last_dlc_menu_tier == DLC_MENU_TIER then
		if saved_id ~= nil then
			Global_last_dlc_menu_option = 1

			-- We have an old ID selection, use this as the option if we can find it
			-- Special case: Continue (first option) always takes priority over New Game
			if saved_id ~= NEW_GAME_ID then
				for i, option in ipairs(Top_menu_data) do
					if option.id == saved_id then
						Global_last_dlc_menu_option = i
						break
					end
				end
			end
		end
	end

	-- Draw the list using the saved tier and option
	ui_dlc_menu_change_tier(Global_last_dlc_menu_tier, Global_last_dlc_menu_option, true)
end

function ui_dlc_menu_nav_up(event, acceleration)
	if not dlc_menu_input_allowed() then
		return
	end
	
	--check to see what list to send the input to
	local menu_list = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List or Sub_list
	
	if menu_list:get_selection() == 0 then
		--nothing selected, set to the first item in the list
		menu_list:set_selection(1)
		menu_list:set_highlight(true)
		Global_last_dlc_menu_option = menu_list:move_cursor(0, true)
	else
		--move highlight up
		Global_last_dlc_menu_option = menu_list:move_cursor(-1)
	end
	
	if (Global_last_dlc_menu_tier == DLC_MENU_TIER) then
		ui_dlc_menu_set_screen_hint()
	end
end


function ui_dlc_menu_nav_down(event, acceleration)
	if not dlc_menu_input_allowed() then
		return
	end

	--check to see what list to send the input to
	local menu_list = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List or Sub_list
	
	if menu_list:get_selection() == 0 then
		--nothing selected, set to the first item in the list
		menu_list:set_selection(1)
		menu_list:set_highlight(true)
		Global_last_dlc_menu_option = menu_list:move_cursor(0, true)
	else
		--move highlight down
		Global_last_dlc_menu_option = menu_list:move_cursor(1)
	end
	
	if (Global_last_dlc_menu_tier == DLC_MENU_TIER) then
		ui_dlc_menu_set_screen_hint()
	end
end

function ui_dlc_menu_set_screen_hint(new_tier)
	local current_id = List:get_id()
	if new_tier == OPTIONS_TIER then
		current_id = OPTIONS_ID
	end
	
	-- Now for the huge-ass if/thens for each ID...
	if current_id == OPTIONS_ID then
		Hint_bar:set_value("MENU_DESC_OPTIONS")

	elseif current_id == NEW_GAME_ID then
		Hint_bar:set_value("MENU_DESC_NEW")

	elseif current_id == CONTINUE_ID then
		Hint_bar:set_value("MENU_DESC_CONTINUE")

	elseif current_id == LOAD_GAME_ID then
		Hint_bar:set_value("MENU_DESC_LOAD")

	elseif current_id == PS3_DELETE_GAME_ID then
		Hint_bar:set_value("MENU_DESC_DELETE")

	elseif current_id ~= nil and current_id > RFA_CUSTOM_MISSION_ID then -- [RFA]
		local info = Rfa_custom_missions[current_id - RFA_CUSTOM_MISSION_ID] -- [RFA]
		if info then -- [RFA]
			Hint_bar:set_value("Start " .. info.mission .. " on " .. info.level) -- [RFA]
		end -- [RFA]
	end
end

function ui_dlc_menu_button_a(event, acceleration)
	if not dlc_menu_input_allowed() then
		return
	end
	
	--make sure there's a valid selection before processing A button or mouse click
	local current_selection = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List:get_selection() or Sub_list:get_selection()
	if current_selection == 0 then
		return
	end

	play_ui_sound( "INT_SELECT" )

	-- Check whether we're in the sub-list or not to get the right ID
	local current_id = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List:get_id() or Sub_list:get_id()

	-- Helper function to set the next screen
	local function set_next_screen( screen, tier )
		Next_screen = screen
		if tier ~= DLC_MENU_TIER then
			-- These are sub-menu tiers
			Anims.menu_out:play()
		else
			Anims.menu_tier_1_out:play()
		end
		Tween_done = false

		-- Stop the input now, so no input can be read during the animation
		--Input_tracker:subscribe(false)
	end

	-- Now for the huge-ass if/thens for each ID...
	if current_id == OPTIONS_ID then
		ui_dlc_menu_change_tier(OPTIONS_TIER, 1)
		
	elseif current_id == NEW_GAME_ID then
		-- Don't animate out, just start a new game
		rf4_dlc_menu_new_game()

	elseif current_id == CONTINUE_ID then
		rf4_dlc_menu_continue()

	elseif current_id > RFA_CUSTOM_MISSION_ID then -- [RFA] a custom mission: start it as New Game
		if rfa_custom_missions_choose(current_id - RFA_CUSTOM_MISSION_ID) then -- [RFA]
			rf4_dlc_menu_new_game() -- [RFA]
		end -- [RFA]

	elseif current_id == LOAD_GAME_ID then
		set_next_screen(NEXT_SCREEN_LOAD_GAME, DLC_MENU_TIER)

	elseif current_id == PS3_DELETE_GAME_ID then
		set_next_screen(NEXT_SCREEN_PS3_DELETE, DLC_MENU_TIER)

	elseif current_id == OPTIONS_CONTROLLERS_ID then
		set_next_screen("ui_options_controller", OPTIONS_TIER)

	elseif current_id == OPTIONS_GAMEPLAY_ID then
		set_next_screen("ui_options_gameplay", OPTIONS_TIER)

	elseif current_id == OPTIONS_AUDIO_ID then
		set_next_screen("ui_options_audio", OPTIONS_TIER)

	elseif current_id == OPTIONS_VIDEO_ID then
		set_next_screen("ui_options_video", OPTIONS_TIER)
	end
end

function ui_dlc_menu_button_b(event, acceleration)
	if not dlc_menu_input_allowed() then
		return
	end

	play_ui_sound( "INT_BACK" )
	
	if Global_last_dlc_menu_tier ~= DLC_MENU_TIER then
		ui_dlc_menu_change_tier(DLC_MENU_TIER, 1)
	else
		-- Kill our game state, which pops the screen	
		rf4_dlc_menu_end()
	end
end

function ui_dlc_menu_mouse_click(event, target_handle)
	if target_handle == INVALID_VDO_HANDLE then
		return
	end

	if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		ui_dlc_menu_button_b()
		return
	end

	local menu_list = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List or Sub_list
	local new_index = menu_list:get_button_idx(target_handle)

	if new_index ~= 0 then
		menu_list:set_selection(new_index)
		ui_dlc_menu_button_a()
	end
end

function ui_dlc_menu_mouse_move(event, target_handle, mouse_x, mouse_y)
	if not Tween_done then
		return
	end
	
	local menu_list = (Global_last_dlc_menu_tier == DLC_MENU_TIER) and List or Sub_list
	local new_index = menu_list:get_button_idx(target_handle)

	if new_index == 0 then
		if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
			Hint_bar:set_highlight(1)
		else
			Hint_bar:set_highlight(0)
		end
		return
	end

	if new_index ~= 0 then
		menu_list:set_selection(new_index)
		menu_list:set_highlight(true)
		Global_last_dlc_menu_option = menu_list:move_cursor(0, true)
		Hint_bar:set_highlight(0)
		
		if Global_last_dlc_menu_tier == DLC_MENU_TIER then
			ui_dlc_menu_set_screen_hint()
		end
	end
end

-- Note: current_option is ignored when returning from another tier to the main menu tier
--
function ui_dlc_menu_change_tier(new_tier, current_option, init_set)
	local sub_data = {}
	local menu_dag_group = Vdo_base_object:new("menu_dag_group")
	
	Mouse_input_tracker:remove_all()
	
	-- Set up the version for the main menu based on game saves, put the highlight in the right place for backing up
	if new_tier == DLC_MENU_TIER then
		-- Get the selection pointing to the previous menu
		if Global_last_dlc_menu_tier == OPTIONS_TIER then
			current_option = ui_dlc_menu_get_option_from_data(Top_menu_data, OPTIONS_ID)
			sub_data = MENU_DATA.OPTIONS_SUB_MENU	
		else
			sub_data = Top_menu_data
		end

		--we need to show the first tier so fade/blur out the second tier
		--reset the scale
		List:set_property("scale", 1.0, 1.0)
		List:draw_items(Top_menu_data, 1)
		List.w,List.h = List:get_property("screen_size")
		List:draw_items(Top_menu_data, current_option)
		List:add_mouse_input("ui_dlc_menu", Mouse_input_tracker);
		Mouse_input_tracker:subscribe(true)
		List:set_highlight(true)
		ui_dlc_menu_set_screen_hint()

		ui_dlc_menu_reset_mask_size(1)

		--start the animations
		if init_set then
			-- Coming in to the top menu straight up
			Anims.menu_in:play()
			Sub_list:set_property("alpha", 0)
		else
			-- Coming back from a sub-menu
			Anims.list_in:play()
			Anims.sub_list_out:play()
		end
		Tween_done = false

		List:set_property("blur",0)
		Sub_list:set_property("blur",0)
		menu_dag_group:set_property("depth",-3)

		--draw the second list with temp data
		Sub_list:draw_items(sub_data, Global_last_dlc_menu_option)

	else
		-- Set up data
		if new_tier == OPTIONS_TIER then
			sub_data = MENU_DATA.OPTIONS_SUB_MENU
		end
	
		Sub_list:set_property("scale", 1.0, 1.0 )
		-- Redraw the second list
		Sub_list:draw_items(sub_data, 1)
		Sub_list.w,Sub_list.h = Sub_list:get_property("screen_size")
		Sub_list:draw_items(sub_data, current_option)
		Sub_list:add_mouse_input("ui_dlc_menu", Mouse_input_tracker)

		ui_dlc_menu_reset_mask_size(2)

		--we are showing the second tier so fade/blur it in and push the first tier back
		List:set_property("alpha", 0 )
		Sub_list:set_property("alpha", 0 )
		Sub_list:set_property("blur", 0 )
		menu_dag_group:set_property("depth",-5)
		Anims.sub_list_in:play()

		if init_set then
			-- Coming in directly to a sub-menu
			Anims.list_in2:play()
			List:set_property("scale", 0.6,0.6 )
		else
			-- Coming in to a sub-menu from the top menu
			Anims.list_out:play()
		end

		--redraw the first list, incase we are coming back from a sub screen
		List:draw_items(Top_menu_data, 1)
		--unhighlight the first list
		List:set_highlight(false)
		List:set_property("blur",8.0)
		--shrink the first list
		ui_dlc_menu_set_screen_hint(new_tier)

		Tween_done = false
	end

	Hint_bar:add_mouse_input("ui_dlc_menu", Mouse_input_tracker)
	Mouse_input_tracker:subscribe(true)

	-- Update the values
	Global_last_dlc_menu_tier = new_tier
	Global_last_dlc_menu_option = current_option
end

-- Matches an ID in an info table and returns the count
function ui_dlc_menu_get_option_from_data(data, id)
	for i, info in ipairs(data) do
		if info.id == id then
			return i
		end
	end

	return 1
end

function ui_dlc_menu_animate(tween_h, event_name)
	Tween_done = true
end

function ui_dlc_menu_load_screen(tween_h, event_name)
	Tween_done = true
	if Next_screen then
		-- Handle special codes
		if Next_screen == NEXT_SCREEN_LOAD_GAME then
			-- Don't push the screen in script, we need to wait for the game state to change
			rf4_dlc_menu_load_game()

		elseif Next_screen == NEXT_SCREEN_PS3_DELETE then
			-- Don't push the screen in script, we need to wait for the game state to change
			rf4_dlc_menu_ps3_delete()

		else
			-- Pass the screen directly through
			rf4_push_ui(Next_screen)
		end
	end
end

-- Getting this means we need to redraw the top level
function ui_dlc_menu_update(di_h, event_type)
	local update = vint_dataitem_get(di_h)

	if update then
		if thread_check_done(Ui_dlc_menu_update_thread_handle) == true then
			Ui_dlc_menu_update_thread_handle = thread_new("ui_dlc_menu_update_thread")
		end
		
		-- Kill each animation that could be running while we update
		for i, anim in ipairs(Anims) do
			anim:stop()
		end
		
		Tween_done = true
	end
end

function ui_dlc_menu_update_thread()
	-- wait a frame so we don't get multiple updates in the same frame
	thread_yield()

	-- If we're at the top tier already, save out the current selection ID so we
	-- can select it if it's still around after the update
	local saved_id = nil
	if Global_last_dlc_menu_tier == DLC_MENU_TIER then
		saved_id = List:get_id()
	end
	Ui_dlc_menu_update_thread_handle = INVALID_THREAD_HANDLE
	ui_dlc_menu_update_top_menu_and_draw(saved_id)
end

function ui_dlc_menu_reset_mask_size( list_num )
	local list_w,list_h
	local mask_pad = 20
	local mask_corner = Vdo_base_object:new( "mask_corner" )
	local mask_bg1 = Vdo_base_object:new( "mask_bg1" )
	local mask_bg2 = Vdo_base_object:new( "mask_bg2" )
	local corner_w,corner_h = mask_corner:get_property( "screen_size" )

	if list_num == 1 then
		mask_corner:set_property( "anchor", List.w - corner_w - mask_pad, -1*( List.h + mask_pad ) )
		mask_bg1:set_property( "scale", List.w - corner_w - mask_pad, -1*( List.h + mask_pad ) )
		mask_bg2:set_property( "scale", List.w - mask_pad, -1*( List.h + mask_pad - corner_w ) )
	elseif list_num == 2 then
		mask_corner:set_property( "anchor", Sub_list.w - corner_w - mask_pad, -1*( Sub_list.h + mask_pad ) )
		mask_bg1:set_property( "scale", Sub_list.w - corner_w - mask_pad, -1*( Sub_list.h + mask_pad ) )
		mask_bg2:set_property( "scale", Sub_list.w - mask_pad, -1*( Sub_list.h + mask_pad - corner_w ) )
	end
end
