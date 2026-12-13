-- Override of ui_failure.lua from <game>\build\pc\cache\interface.vpp_pc (the game-over screen,
-- GAME OVER / YOU DIED). rfa_loader.dll gives the game this file instead of its own copy.
--
-- In the Guerrilla world it offers Guerrilla's death menu: CONTINUE (Guerrilla's respawn: Mason wakes at
-- a safehouse with the world as he left it; guerrilla_save's rfg_respawn_available and rfg_respawn) in
-- place of LOAD CHECKPOINT, then LOAD GAME and QUIT GAME. When a custom mission (CUSTOM MISSIONS) is
-- complete it is MISSION COMPLETE with the mission's name and CONTINUE, back to the main menu. Everywhere
-- else it is the game's own. Every
-- line we added or changed is marked [RFA]; everything else is the game's original script. Only the
-- [RFA] lines are this project's (GNU GPL version 3 or later, see LICENSE); the rest belongs to the
-- game's owners. To compare with the original, extract it with the editor.

local CHECKPOINT_ID		= 1
local LOAD_GAME_ID		= 2
local QUIT_GAME_ID		= 3
local RESPAWN_ID		= 4 -- [RFA] CONTINUE in the Guerrilla world (guerrilla_save)
local RFA_COMPLETE_ID	= 5 -- [RFA] a custom mission complete: CONTINUE goes back to the main menu

local OPTIONS_INFOS = {
	CHECKPOINT_ADDON = { 
		{label = "MENU_LOAD_CHECKPOINT",	id = CHECKPOINT_ID},
	},
	
	LOAD_GAME_ADDON = {
		{label = "MENU_LOAD_GAME",			id = LOAD_GAME_ID},
	},
	
	RFA_COMPLETE_ADDON = { -- [RFA] a custom mission complete
		{label = "MENU_CONTINUE_UC",		id = RFA_COMPLETE_ID}, -- [RFA]
	}, -- [RFA]

	RESPAWN_ADDON = { -- [RFA] Guerrilla's CONTINUE: wake at a safehouse
		{label = "MENU_CONTINUE_UC",		id = RESPAWN_ID}, -- [RFA]
	}, -- [RFA]

	QUIT_GAME_ADDON = {
		{label = "MENU_QUIT_GAME",			id = QUIT_GAME_ID},
	},
}

local Tween_done = false
local Options = {}
local Option_ids = {}

local List
local End_animation

-- [RFA] Custom missions (the main menu's CUSTOM MISSIONS): one of ours ends with sf_mf_mission_failure("RFA_MISSION_COMPLETE"),
-- [RFA] which brings up this screen; then the loader's rfa_custom_mission_won() gives the mission's name, and the
-- [RFA] screen is MISSION COMPLETE with that name and CONTINUE, back to the main menu (by itself after a few seconds).
-- [RFA] Failing one of ours (RFA_FAILED_...) gives MISSION FAILED and why, the same way.
local Rfa_won = nil -- [RFA] the completed mission's name, or nil (the game's own screen)
local Rfa_failed = false -- [RFA] one of ours failed (a time limit, the mission's area): MISSION FAILED, in red
local Rfa_line = nil -- [RFA] the screen's line: the mission's name, or why it failed
local RFA_COMPLETE_SECONDS = 6 -- [RFA] how long MISSION COMPLETE shows before the main menu
local Rfa_leaving = false -- [RFA]
local Rfa_play_on = false -- [RFA] complete, and the level plays on (the mission's "When complete"): CONTINUE closes the screen
local Rfa_sector = false -- [RFA] SECTOR LIBERATED (a custom level's sector), in green
local Rfa_auto_thread = -1 -- [RFA] the wait that continues by itself
-- [RFA] Our screens come up mid-fight (a target blown up, a mission's last kill): presses and clicks for the game (firing,
-- [RFA] jumping) went straight on to CONTINUE, and the screen was gone at once. Our screens take no press for a moment.
local RFA_INPUT_SECONDS = 2 -- [RFA]
local Rfa_input_ready = true -- [RFA]
function ui_failure_rfa_input_wait() -- [RFA]
	delay(RFA_INPUT_SECONDS) -- [RFA]
	Rfa_input_ready = true -- [RFA]
end -- [RFA]
function ui_failure_rfa_hold_input() -- [RFA]
	Rfa_input_ready = false -- [RFA]
	thread_new("ui_failure_rfa_input_wait") -- [RFA]
end -- [RFA]

local Input_tracker
local Mouse_input_tracker

function ui_failure_init()

	local text1_string = {
		[1] = "23908475290348   324578345234785   2374589239485729 459287034895207934851";
		[2] = "259384572384           2349857398547tam87694            62837465";
		[3] = "457368954746           845gnuechtel4576498";
	}

	local texticle1 = Vdo_scrolling_text:new("texticle1")
	texticle1:run_text(text1_string, 0.001, true, 4)

	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_failure_button_a", 60)
	Input_tracker:add_input("nav_up", "ui_failure_nav_up", 60)
	Input_tracker:add_input("nav_down", "ui_failure_nav_down", 60)
	Input_tracker:subscribe(true)
	
	if is_pc() then
		Mouse_input_tracker = Vdo_input_tracker:new()
	end

	-- Clear the title and hints
	local hint_bar = Vdo_hint_bar:new("hint_bar", 0, vint_document_find("ui_background_ingame"))
	hint_bar:set_header("")
	hint_bar:set_hints()
	hint_bar:set_ring_visibility(false)
	
	-- Set up the animation
	End_animation = Vdo_anim_object:new("animate_out")
	End_animation:stop()

	local end_tween = Vdo_base_object:new("aspect_placer_alpha_twn_1")
	end_tween:set_property("end_event","ui_failure_finish")

	-- [RFA] A custom mission completed?
	if _GetAnyGlobalSilent("rfa_custom_mission_won") ~= nil then -- [RFA]
		Rfa_won, Rfa_failed, Rfa_line, Rfa_play_on, Rfa_sector = rfa_custom_mission_won() -- [RFA]
		if Rfa_sector == nil then Rfa_sector = false end -- [RFA]
		if Rfa_failed == nil then Rfa_failed = false end -- [RFA] (an older loader gives the name alone)
		if Rfa_play_on == nil then Rfa_play_on = false end -- [RFA]
	end -- [RFA]

	-- Retrieve the text we need
	vint_dataresponder_request("fail_header_responder", "ui_failure_populate_header")
	if Rfa_won ~= nil then ui_failure_populate_header("", "") end -- [RFA] ours, whatever the game sends
	
	-- Set up the list
	Options = {}
	Option_ids = {}
	local num_options = 0
	
	-- Helper function that loops through a list of infos and tacks them onto the list
	local function tack_on_infos(infos)
		for i, info in ipairs(infos) do
			num_options = num_options + 1
			Options[num_options] = info.label
			Option_ids[num_options] = info.id
		end
	end
	
	-- [RFA] In the Guerrilla world rfg_respawn_available() says whether CONTINUE can wake Mason at a
	-- [RFA] safehouse (true) or not (false); elsewhere, or without guerrilla_save, it gives nil
	local rfg_respawn_ok = nil -- [RFA]
	if rfg_respawn_available ~= nil then -- [RFA]
		rfg_respawn_ok = rfg_respawn_available() -- [RFA]
	end -- [RFA]
	if Rfa_won ~= nil then -- [RFA] a custom mission complete: CONTINUE only
		tack_on_infos(OPTIONS_INFOS.RFA_COMPLETE_ADDON) -- [RFA]
	elseif rfg_respawn_ok == true then -- [RFA] (elseif)
		tack_on_infos(OPTIONS_INFOS.RESPAWN_ADDON) -- [RFA]
	elseif have_state_data_in_memory() then -- [RFA] (elseif)
		tack_on_infos(OPTIONS_INFOS.CHECKPOINT_ADDON)
	end
	
	if Rfa_won == nil then -- [RFA] (the game's own options, but for a custom mission complete)
	if is_signed_into_profile() then
		tack_on_infos(OPTIONS_INFOS.LOAD_GAME_ADDON)
	end
	
	tack_on_infos(OPTIONS_INFOS.QUIT_GAME_ADDON)
	end -- [RFA]
	
	List = Vdo_list:new("fail_list")
	List:draw_items(Options, 1)
	
	if Mouse_input_tracker ~= nil then
		List:add_mouse_input("ui_failure", Mouse_input_tracker)
		Mouse_input_tracker:subscribe(true)
	end
	
	local list_tween = Vdo_base_object:new("fail_list_alpha_twn_1")
	list_tween:set_property("end_event", "ui_failure_list_anim_done")
	
	local screen_in_animate = Vdo_anim_object:new("animate_in")
	screen_in_animate:play()

	if Rfa_won ~= nil then -- [RFA] in blue (a sector: green; failed: the game's red), and on by itself after a few seconds
		if Rfa_sector then ui_failure_rfa_tint("green") elseif not Rfa_failed then ui_failure_rfa_tint("blue") end -- [RFA]
		Rfa_auto_thread = thread_new("ui_failure_rfa_complete_wait") -- [RFA]
		ui_failure_rfa_hold_input() -- [RFA]
	end -- [RFA]
end

-- [RFA] MISSION COMPLETE in blue: each of the screen's parts tinted red (the background, its gradients, bars, brackets,
-- [RFA] arrows and spinner) turns blue, as bright as it was: red and blue swapped, green halfway to the red, so the
-- [RFA] game's red (182, 36, 18) becomes (18, 109, 182), near its own highlight blue. Parts not red are left alone.
local RFA_RED_PARTS = { -- [RFA] ui_failure.vint_doc's
	"fail_background", "top_gradient", "bottom_gradient", "bar_top", "bar_bottom", "techno_bits", "split_line", -- [RFA]
	"top_bracket", "bottom_bracket", "left_arrow", "up_arrow", "spinner_border", "spinner", "text_junk", "texticle1", -- [RFA]
	"fail_heading", -- [RFA]
} -- [RFA]
-- [RFA] SECTOR LIBERATED in green: red and green swapped, blue halfway to the red: (182, 36, 18) becomes (36, 182, 100).
local Rfa_red_colors = {} -- [RFA] each red part's own colour, kept from the first tint (the screen can be tinted again)
function ui_failure_rfa_tint(kind) -- [RFA]
	for i, name in ipairs(RFA_RED_PARTS) do -- [RFA]
		local part = Vdo_base_object:new(name) -- [RFA]
		if part.handle ~= INVALID_VDO_HANDLE then -- [RFA]
			local was = Rfa_red_colors[name] -- [RFA]
			if was == nil then -- [RFA]
				local r, g, b = part:get_color() -- [RFA]
				if r ~= nil and g ~= nil and b ~= nil and r > g and r > b then was = {r, g, b} else was = false end -- [RFA]
				Rfa_red_colors[name] = was -- [RFA]
			end -- [RFA]
			if was then -- [RFA]
				local r, g, b = was[1], was[2], was[3] -- [RFA]
				if kind == "green" then part:set_color(g, r, b + (r - b) / 2) else part:set_color(b, g + (r - g) / 2, r) end -- [RFA]
			end -- [RFA]
		end -- [RFA]
	end -- [RFA]
end -- [RFA]
function ui_failure_rfa_blue() ui_failure_rfa_tint("blue") end -- [RFA] (the name it had)

-- [RFA] After MISSION COMPLETE, a sector its mission liberated: the same screen again, SECTOR LIBERATED in green, its
-- [RFA] CONTINUE then doing what the mission's would have (closing the screen, or the main menu). True if it shows.
function ui_failure_rfa_next_sector() -- [RFA]
	if _GetAnyGlobalSilent("rfa_custom_sector_next") == nil then return false end -- [RFA]
	local label, line = rfa_custom_sector_next() -- [RFA]
	if label == nil then return false end -- [RFA]
	Rfa_sector = true -- [RFA]
	Rfa_won = label -- [RFA]
	Rfa_line = line -- [RFA]
	ui_failure_populate_header("", "") -- [RFA]
	ui_failure_rfa_tint("green") -- [RFA]
	Tween_done = false -- [RFA]
	Rfa_leaving = false -- [RFA]
	End_animation:stop() -- [RFA]
	local screen_in_animate = Vdo_anim_object:new("animate_in") -- [RFA]
	screen_in_animate:play() -- [RFA]
	Input_tracker:subscribe(true) -- [RFA]
	if Mouse_input_tracker ~= nil then Mouse_input_tracker:subscribe(true) end -- [RFA]
	Rfa_auto_thread = thread_new("ui_failure_rfa_complete_wait") -- [RFA]
	ui_failure_rfa_hold_input() -- [RFA]
	return true -- [RFA]
end -- [RFA]

function ui_failure_rfa_closed() -- [RFA] tells the loader our screen is going
	if Rfa_won ~= nil and _GetAnyGlobalSilent("rfa_custom_screen_closed") ~= nil then rfa_custom_screen_closed() end -- [RFA]
end -- [RFA]

function ui_failure_rfa_complete_wait() -- [RFA]
	local mine = Rfa_auto_thread -- [RFA] (a sector's screen after a mission's starts a wait of its own)
	delay(RFA_COMPLETE_SECONDS) -- [RFA]
	if not Rfa_leaving and (mine == -1 or mine == Rfa_auto_thread) then -- [RFA]
		ui_failure_leave_screen() -- [RFA]
	end -- [RFA]
end -- [RFA]

function ui_failure_cleanup()
	-- Blow away input events
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

function ui_failure_populate_header(title, reason)
	if Rfa_won ~= nil then -- [RFA] a custom mission over (or a sector liberated)
		if Rfa_sector then title = "SECTOR LIBERATED" elseif Rfa_failed then title = "MISSION FAILED" else title = "MISSION COMPLETE" end -- [RFA]
		reason = Rfa_line or Rfa_won -- [RFA]
	end -- [RFA]
	-- Set up the title text
	local heading = Vdo_base_object:new("fail_heading")
	heading:set_text(title)

	-- Set up the body text
	local body = Vdo_base_object:new("fail_text")
	body:set_text(reason)
end

function ui_failure_nav_up(event, acceleration)
	if Tween_done then
		-- Move highlight up
		if #Options > 1 then
			List:move_cursor(-1)
		end
	end
end

function ui_failure_nav_down(event, acceleration)
	if Tween_done then
		-- Move highlight down
		if #Options > 1 then
			List:move_cursor(1)
		end
	end
end

function ui_failure_initiate_quit_game()
	-- Kill inputs
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end

	-- Start the sequence by asking the player if they really want to quit
	rf4_popup_create("MENU_SALVAGE_WARNING_QUIT", "ui_failure_quit_game_return", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
end

function ui_failure_quit_game_return(return_value)
	if return_value == 1 then
		-- Set up to leave screen
		ui_failure_leave_screen()
	else
		-- Turn inputs back on
		Input_tracker:subscribe(true)
		
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(true)
		end
	end
end

function ui_failure_button_a(event, acceleration)
	if not Rfa_input_ready then return end -- [RFA] (a press for the game, not this screen)
	if Tween_done then
		local id = Option_ids[ List:get_selection() ]
		play_ui_sound( "INT_SELECT" )
		if id == QUIT_GAME_ID then
			-- Need a confirmation popup
			ui_failure_initiate_quit_game()
		else
			-- Set up to leave screen
			ui_failure_leave_screen()
		end
	end
end

function ui_failure_mouse_click(event, target_handle, mouse_x, mouse_y)
	if not Rfa_input_ready then return end -- [RFA] (a click for the game, not this screen)
	-- Do nothing if the target_handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- Select the button with the associated target_handle
	local new_index = List:get_button_index(target_handle)
	if new_index ~= 0 then
		List:set_selection(new_index)
		List:move_cursor(0, true)
		ui_failure_button_a(event, 0)
	end
end

function ui_failure_mouse_move(event, target_handle, mouse_x, mouse_y)
	-- Do nothing if the target_handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- Move the highlight to the button with the associated target_handle
	local new_index = List:get_button_index(target_handle)
	if new_index ~= 0 then
		List:set_selection(new_index)
		List:move_cursor(0, true)
	end
end

function ui_failure_leave_screen()
	Rfa_leaving = true -- [RFA]
	-- Kill inputs
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(false)
	end
	
	-- Animate out
	End_animation:play()
end

function ui_failure_finish(tween_h, event_name)
	local id = Option_ids[ List:get_selection() ]
	if id == RFA_COMPLETE_ID and ui_failure_rfa_next_sector() then return end -- [RFA] a sector liberated: its screen first
	ui_failure_rfa_closed() -- [RFA]

	if id == CHECKPOINT_ID then
		rf4_failure_load_checkpoint()

	elseif id == RESPAWN_ID then -- [RFA] the world saved with Mason at the safehouse, then opened
		if not rfg_respawn() then -- [RFA] again from that save; with nowhere to put him, the last save
			rf4_failure_load_checkpoint() -- [RFA]
		end -- [RFA]
	
	elseif id == LOAD_GAME_ID then
		rf4_saveload_start(true)
		
	elseif id == RFA_COMPLETE_ID and Rfa_play_on then -- [RFA] the level plays on: the screen closes, as the pause menu's Back
		rf4_pop_ui() -- [RFA]

	elseif id == QUIT_GAME_ID or id == RFA_COMPLETE_ID then -- [RFA] (or a custom mission complete: no question)
		if id == RFA_COMPLETE_ID and _GetAnyGlobalSilent("rfa_custom_missions_leave") ~= nil then -- [RFA] past the
			rfa_custom_missions_leave(true) -- [RFA] CUSTOM MISSIONS menu it lands in, to the main menu
		end -- [RFA]
		-- Same as pause menu's exit
		rf4_failure_quit_game()
	end
end

function ui_failure_list_anim_done(tween_h, event_name)
	Tween_done = true
end