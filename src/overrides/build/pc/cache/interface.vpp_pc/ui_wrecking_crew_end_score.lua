local Input_tracker
local Mouse_input_tracker
local Screen_thread
local Tally_done			= false
local Count 				= 0
local Next_score 			= 1
local Score_objects		= {}
local Score_values		= {}
local Score_glows			= {}
local Score_anims			= {}

-- [RFA] RFA-Mod: in Anarchy this is the match's XP screen (the results push it first: ui_mp_postgame.lua; then the
-- [RFA] scoreboard comes, with its countdown to the lobby). Ruin's rows become the match's XP, counting up in turn:
-- [RFA] KILLS, the MATCH BONUS (finishing, and winning), TOTAL XP; then the level's bar fills from where the match began
-- [RFA] (the loader's rfa_anarchy_progress / rfa_anarchy_xp_level), LEVEL UP! when it passes one, and the reward box
-- [RFA] (Ruin's unlock) shows what the levels gained gave (salvage, and a level camo: rfa_anarchy_match_xp,
-- [RFA] rfa_anarchy_level_reward, rfa_anarchy_level_camo), or what the next level gives. A (or B, or a click) skips the
-- [RFA] counting, then continues; it continues by itself RFA_XP_WAIT seconds after it's done.
local Rfa = false -- [RFA]
local Rfa_thread = nil -- [RFA]
local Rfa_closing = false -- [RFA]
local Rfa_final = false -- [RFA] (everything shown: the next A continues)
RFA_XP_WAIT = 8 -- [RFA]

function ui_wrecking_crew_end_score_init()
	if ui_wrecking_crew_end_score_rfa_on() then -- [RFA] Anarchy: the match's XP
		ui_wrecking_crew_end_score_rfa_init() -- [RFA]
		return -- [RFA]
	end -- [RFA]

	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_wrecking_crew_end_score_button_a", 50)
	Input_tracker:add_input("menu_cancel", "ui_wrecking_crew_end_score_button_b", 50)
	Input_tracker:subscribe(true)
	ui_wrecking_crew_end_score_set_data( 9999999, 9999999, 9999999, 9999999 )
	
	vint_dataresponder_request("score_data_responder", "ui_wrecking_crew_end_score_populate")
	
	vint_dataitem_add_subscription("wc_end_score_streamed_images_update", "update", "ui_wc_end_score_streamed_images_update")
	
	local hint_button = Vdo_hint_button:new( "popup_hint_button" )
	local hint_button_2 = Vdo_hint_button:new( "popup_hint_button_2" )
	local select_button = get_button_name_for_action("menu_select")
	local cancel_button = get_button_name_for_action("menu_cancel")
	hint_button:set_button( select_button )
	hint_button_2:set_button( cancel_button )
	local popup_hint_group = Vdo_base_object:new( "popup_hint_group" )
	popup_hint_group:set_visible(false)
	
	local title = Vdo_base_object:new("popup_title")
	local title_tech = Vdo_base_object:new("popup_title_techno_2")
	local title_tech_x,title_tech_y = title_tech:get_property("anchor")
	local title_x,title_y = title:get_property("anchor")
	local title_w,title_h = title:get_property("screen_size")
	title_tech:set_anchor( title_x + title_w + 3, title_tech_y)
	
	-- layout the hints
	local popup_hint_text = Vdo_base_object:new( "popup_hint_text" )
	local popup_hint_text_2 = Vdo_base_object:new("popup_hint_text_2")
	local text_x,text_y = popup_hint_text:get_property( "anchor" )
	local text_w,text_h = popup_hint_text:get_property( "screen_size" )
	local hint_group_2 = Vdo_base_object:new( "hint_group_2" )
	hint_group_2:set_property( "anchor", text_x + text_w + 10, 0 )
	
	if is_pc() then
		popup_hint_text:set_alpha(0.67)
		popup_hint_text_2:set_alpha(0.67)
		
		Mouse_input_tracker = Vdo_input_tracker:new()
		Mouse_input_tracker:add_mouse_input("mouse_click", "ui_wrecking_crew_mouse_click", 50, popup_hint_text.handle)
		Mouse_input_tracker:add_mouse_input("mouse_move", "ui_wrecking_crew_mouse_move", 50, popup_hint_text.handle)
		Mouse_input_tracker:add_mouse_input("mouse_click", "ui_wrecking_crew_mouse_click", 50, popup_hint_text_2.handle)
		Mouse_input_tracker:add_mouse_input("mouse_move", "ui_wrecking_crew_mouse_move", 50, popup_hint_text_2.handle)
		Mouse_input_tracker:subscribe(true)
	end
	
	local popup_anim = Vdo_anim_object:new( "popup_anim" )
	popup_anim:play()
	
	play_ui_sound("RUIN_UI_ROUND_CLEAR_SCREEN")
end

function ui_wrecking_crew_end_score_cleanup()
	-- Nuke all button subscriptions	
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	if Screen_thread ~= nil then
		thread_kill(Screen_thread)
	end
	if Rfa_thread ~= nil then -- [RFA]
		thread_kill(Rfa_thread) -- [RFA]
		Rfa_thread = nil -- [RFA]
	end -- [RFA]
	if Rfa_preview_thread ~= false then -- [RFA]
		thread_kill(Rfa_preview_thread) -- [RFA]
		Rfa_preview_thread = false -- [RFA] (a global: never nil, strict Lua)
	end -- [RFA]
end

local function set_and_advance_count()
	if Tally_done then
		return
	end

	play_ui_sound( "RUIN_UI_SCORE_COUNT_STOP" )

	Count = Score_values[Next_score]
	Score_objects[Next_score]:set_text( add_commas_to_int( Count ) )
	
	Score_glows[Next_score]:set_text( add_commas_to_int( Count ) )
	Score_anims[Next_score]:play()
	
	if Next_score < 3 then
		Next_score = Next_score + 1
		Screen_thread = thread_new( "ui_wrecking_crew_end_score_tally" )
	else
		local popup_hint_group = Vdo_base_object:new( "popup_hint_group" )
		popup_hint_group:set_visible(true)
		Tally_done = true
	end
end

-- Thread function to tally up the score
function ui_wrecking_crew_end_score_tally()
	Count = 0
	play_ui_sound( "RUIN_UI_SCORE_COUNT" )
	
	-- start counting at 100+
	local num_digits = 3
	local power = 100
	
	-- Generates a random number with every digit 1-6 so all digits in the count change every frame
	local function get_new_step()
		local step = 1
		for i = 1, num_digits - 1 do
			step = step * 10 + rand_int(1, 6)
		end
		
		return step
	end
	
	repeat
		-- Run through the text
		Count = Count + get_new_step()
		if Count >= Score_values[Next_score] then
			Count = Score_values[Next_score]
		elseif Count > power * 10 then
			-- Step up to the next digit
			power = power * 10
			num_digits = num_digits + 1
		end
		
		Score_objects[Next_score]:set_text( add_commas_to_int( Count ) )
		thread_yield()
	until Count == Score_values[Next_score]
	
	set_and_advance_count()
end

function ui_wrecking_crew_end_score_button_a(event, acceleration)	
	if Tally_done then
		play_ui_sound( "INT_SELECT" )
		rf4_wrecking_crew_restore_map()
	else
		thread_kill(Screen_thread)
		set_and_advance_count()
	end
end

function ui_wrecking_crew_end_score_button_b(event, acceleration)
	thread_kill(Screen_thread)
	
	if Tally_done then
		play_ui_sound( "INT_BACK" )
		rf4_pop_ui()
	else
		thread_kill(Screen_thread)
		set_and_advance_count()
	end
end

function ui_wrecking_crew_mouse_click(event, target_handle)
	if not Tally_done then
		ui_wrecking_crew_end_score_button_a()
	else
		if target_handle == INVALID_VDO_HANDLE then
			return
		end

		local popup_hint_text = Vdo_base_object:new("popup_hint_text")
		local popup_hint_text_2 = Vdo_base_object:new("popup_hint_text_2")
		if target_handle == popup_hint_text.handle then
			ui_wrecking_crew_end_score_button_a()
		elseif target_handle == popup_hint_text_2.handle then
			ui_wrecking_crew_end_score_button_b()
		end
	end
end

function ui_wrecking_crew_mouse_move(event, target_handle)
	if Tally_done then
		local popup_hint_text = Vdo_base_object:new("popup_hint_text")
		local popup_hint_text_2 = Vdo_base_object:new("popup_hint_text_2")
		
		popup_hint_text:set_alpha(0.67)
		popup_hint_text_2:set_alpha(0.67)
		
		if target_handle == popup_hint_text.handle then
			popup_hint_text:set_alpha(1)
			play_ui_sound( "INT_TOGGLE_UD" )
		elseif target_handle == popup_hint_text_2.handle then
			popup_hint_text_2:set_alpha(1)
			play_ui_sound( "INT_TOGGLE_UD" )
		end
	end
end

function ui_wrecking_crew_end_score_set_data( base_score, multiplier_score, time_score, total_score, par_score, high_score, unlock_given, unlock_name )
	--are we already running a thread?
	if Screen_thread ~= nil then
		thread_kill(Screen_thread)
	end
	local total_value = Vdo_base_object:new( "popup_total_value" )
	local multiplier_value = Vdo_base_object:new( "popup_multiplier_value" )
	local base_value = Vdo_base_object:new( "popup_base_value" )
	local par_value = Vdo_base_object:new( "popup_par_value" )
	local par_title = Vdo_base_object:new( "popup_par_label" )
	local total_glow = Vdo_base_object:new( "popup_total_value_glow" )

	if par_score ~= nil then
		if high_score >= par_score then
			par_title:set_text("MENU_HIGH_SCORE")
			par_value:set_text( add_commas_to_int( high_score ) )
		else
			par_value:set_text( add_commas_to_int( par_score ) )
		end
		
		if par_score >= total_score then
			total_value:set_color(182,36,18)
			total_glow:set_visible(false)
		end
	end
	
	local unlock_group = Vdo_base_object:new( "popup_unlock_group" )
	local popup_unlock_label = Vdo_base_object:new( "popup_unlock_label" )
	local popup_unlock_name = Vdo_base_object:new( "popup_unlock_value" )
	local popup_unlock_image = Vdo_base_object:new( "popup_unlock_image" )
	
	if unlock_given == true then
		unlock_group:set_visible(true)
		popup_unlock_name:set_text(unlock_name)
		popup_unlock_image:set_image("")
		popup_unlock_image:set_visible(false)
	else
		unlock_group:set_visible(false)
	end

	local multiplier_glow = Vdo_base_object:new( "popup_multiplier_value_glow" )
	local base_glow = Vdo_base_object:new( "popup_base_value_glow" )
	
	local total_anim = Vdo_anim_object:new( "total_value_anim" )
	
	local multiplier_anim = Vdo_anim_object:new( "multiplier_value_anim" )
	local base_anim = Vdo_anim_object:new( "base_value_anim" )
	
	Score_objects = { base_value, multiplier_value, total_value }
	Score_glows = { base_glow, multiplier_glow, total_glow }
	Score_anims = { base_anim, multiplier_anim, total_anim }
	Score_values = { base_score, multiplier_score, total_score }
	
	total_value:set_text( 0 )
	multiplier_value:set_text( 0 )
	
	Screen_thread = thread_new( "ui_wrecking_crew_end_score_tally" )
	
	local rings_anim = Vdo_anim_object:new( "ring_anim" )
	rings_anim:play()
end

function ui_wrecking_crew_end_score_populate(base_score, multiplier_bonus, time_ext_bonus, total_score, par_score, high_score, unlock_given, unlock_display_name)
	ui_wrecking_crew_end_score_set_data(base_score, multiplier_bonus, time_ext_bonus, total_score, par_score, high_score, unlock_given, unlock_display_name)
end

function ui_wc_end_score_streamed_images_update(di_h, event_type)
	local unlock_image_name = vint_dataitem_get(di_h)

	local popup_unlock_image = Vdo_base_object:new( "popup_unlock_image" )
	popup_unlock_image:set_image(unlock_image_name)
	popup_unlock_image:set_visible(unlock_image_name ~= "")
	popup_unlock_image:set_scale(0.6,0.6)
	play_ui_sound( "RUIN_UI_WEAPON_UNLOCKS_DISPLAY" )
end
-- ---- [RFA] RFA-Mod: Anarchy's match XP ----
function ui_wrecking_crew_end_score_rfa_on() -- [RFA]
	local anarchy = _GetAnyGlobalSilent("rfa_anarchy") -- [RFA]
	return anarchy ~= nil and anarchy() == 1 and _GetAnyGlobalSilent("rfa_anarchy_match_xp") ~= nil -- [RFA]
		and _GetAnyGlobalSilent("rfa_anarchy_progress") ~= nil and _GetAnyGlobalSilent("rfa_anarchy_xp_level") ~= nil -- [RFA]
end -- [RFA]

-- [RFA] A wait that goes on even while the game's clock is stopped (the match over): frames at 60 a second when the
-- [RFA] frame time is 0 (delay waits on the frame time alone).
function ui_wrecking_crew_end_score_rfa_wait_for(seconds) -- [RFA]
	local waited = 0 -- [RFA]
	repeat -- [RFA]
		thread_yield() -- [RFA]
		local dt = get_frame_time() -- [RFA]
		if dt == nil or dt <= 0 then -- [RFA]
			dt = 1 / 60 -- [RFA]
		end -- [RFA]
		waited = waited + dt -- [RFA]
	until waited >= seconds -- [RFA]
end -- [RFA]

-- [RFA] The XP bar: two solid bars under the level's line, copies of the popup's plain square (ui_hud_square, 1 x 1,
-- [RFA] its scale its size), in the popup's group: a dark track RFA_BAR_W wide and the blue part done over it.
RFA_BAR_X = 26 -- [RFA] (where Ruin's PAR SCORE value was, in the popup's group)
RFA_BAR_Y = 178 -- [RFA]
RFA_BAR_W = 134 -- [RFA]
RFA_BAR_H = 9 -- [RFA]
Rfa_bar_track = false -- [RFA]
Rfa_bar_fill = false -- [RFA]
function ui_wrecking_crew_end_score_rfa_bar_piece(r, g, b, depth) -- [RFA]
	local square = vint_object_find("popup_background") -- [RFA]
	local piece = vint_object_clone(square) -- [RFA] (in the same group)
	vint_set_property(piece, "auto_offset", "nw") -- [RFA]
	vint_set_property(piece, "anchor", RFA_BAR_X, RFA_BAR_Y) -- [RFA]
	vint_set_property(piece, "scale", RFA_BAR_W, RFA_BAR_H) -- [RFA]
	vint_set_property(piece, "tint", r, g, b) -- [RFA]
	vint_set_property(piece, "alpha", 1) -- [RFA]
	vint_set_property(piece, "depth", depth) -- [RFA]
	vint_set_property(piece, "visible", true) -- [RFA]
	return piece -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_set_bar(into, need) -- [RFA]
	if Rfa_bar_track == false then -- [RFA]
		Rfa_bar_track = ui_wrecking_crew_end_score_rfa_bar_piece(50, 50, 50, -6) -- [RFA]
		Rfa_bar_fill = ui_wrecking_crew_end_score_rfa_bar_piece(60, 140, 255, -7) -- [RFA] (#3C8CFF)
	end -- [RFA]
	local part = 0 -- [RFA]
	if need ~= nil and need > 0 then -- [RFA]
		part = into / need -- [RFA]
	end -- [RFA]
	if part > 1 then -- [RFA]
		part = 1 -- [RFA]
	elseif part < 0 then -- [RFA]
		part = 0 -- [RFA]
	end -- [RFA]
	vint_set_property(Rfa_bar_fill, "visible", part > 0) -- [RFA]
	vint_set_property(Rfa_bar_fill, "scale", RFA_BAR_W * part, RFA_BAR_H) -- [RFA]
end -- [RFA]

-- [RFA] What a level gives: "+2,500 SALVAGE" and, if it has one, "+ CAUTION CAMO".
function ui_wrecking_crew_end_score_rfa_reward_text(salvage, camos) -- [RFA]
	local text = "+" .. add_commas_to_int(salvage) .. " SALVAGE" -- [RFA]
	if camos ~= "" then -- [RFA]
		text = text .. ", " .. camos -- [RFA]
	end -- [RFA]
	return text -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_camo(level) -- [RFA] (what the level unlocks: a level camo or a reticle)
	local next_unlock = _GetAnyGlobalSilent("rfa_next_unlock") -- [RFA]
	if next_unlock ~= nil then -- [RFA]
		local name, at = next_unlock(level - 1, 0) -- [RFA]
		if name ~= nil and at == level then -- [RFA]
			return name -- [RFA]
		end -- [RFA]
		return "" -- [RFA]
	end -- [RFA]
	local level_camo = _GetAnyGlobalSilent("rfa_anarchy_level_camo") -- [RFA]
	if level_camo == nil then -- [RFA]
		return "" -- [RFA]
	end -- [RFA]
	local name = level_camo(level) -- [RFA]
	if name == nil or name == "" then -- [RFA]
		return "" -- [RFA]
	end -- [RFA]
	return name .. " CAMO" -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_level_reward(level) -- [RFA]
	local reward = _GetAnyGlobalSilent("rfa_anarchy_level_reward") -- [RFA]
	if reward == nil then -- [RFA]
		return 0 -- [RFA]
	end -- [RFA]
	return reward(level) -- [RFA]
end -- [RFA]

-- [RFA] The next level camo still to come, in the reward box's blank space (under its label): "NEXT CAMO: DRAGON
-- [RFA] SCALE (LV 20)", or that they're all unlocked; and its picture at the card's top right (the empty corner right of
-- [RFA] KILLS and MATCH BONUS): its swatch, the pattern itself (an animated one moving; the loader's
-- [RFA] rfa_anarchy_camo_swatch). (Copies of the box's label and picture, kept: not found by name again.)
Rfa_next_camo = false -- [RFA]
Rfa_swatch_caption = false -- [RFA]
RFA_BOX_X = -140 -- [RFA] (the reward box's group, in the card's: popup_unlock_group's anchor)
RFA_BOX_Y = 223 -- [RFA]
Rfa_unlock_label = false -- [RFA] (the box's own label, found once: its copy has its name)
Rfa_preview = false -- [RFA]
Rfa_preview_camo = 0 -- [RFA] (1: the next unlock shows)
Rfa_preview_level = 0 -- [RFA] (the level its next unlock is after)
Rfa_preview_thread = false -- [RFA] (a global: never nil, strict Lua)
RFA_PREVIEW_WEAPON = 2 -- [RFA] (the assault rifle)
RFA_PREVIEW_X = 62 -- [RFA] (the swatch's top left in the card's group, and its scale: 128 x 128 at 0.625)
RFA_PREVIEW_Y = 46 -- [RFA]
RFA_PREVIEW_SCALE = 0.625 -- [RFA]
Rfa_unlock_image = false -- [RFA] (the box's own picture, found once: its copy, the preview, has its name)
function ui_wrecking_crew_end_score_rfa_unlock_image() -- [RFA]
	if Rfa_unlock_image == false then -- [RFA]
		Rfa_unlock_image = Vdo_base_object:new("popup_unlock_image") -- [RFA]
	end -- [RFA]
	return Rfa_unlock_image -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_unlock_label() -- [RFA]
	if Rfa_unlock_label == false then -- [RFA]
		Rfa_unlock_label = Vdo_base_object:new("popup_unlock_label") -- [RFA]
	end -- [RFA]
	return Rfa_unlock_label -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_next_camo(level) -- [RFA]
	if Rfa_next_camo == false then -- [RFA]
		local label = ui_wrecking_crew_end_score_rfa_unlock_label() -- [RFA]
		if label.handle == 0 then -- [RFA]
			return -- [RFA]
		end -- [RFA]
		Rfa_next_camo = Vdo_base_object:clone(label.handle) -- [RFA] (in the reward box's group)
		Rfa_next_camo:set_anchor(0, 19) -- [RFA] (between the label, at -5, and the value's box, at 47)
		Rfa_next_camo:set_property("text_scale", 0.45, 0.5) -- [RFA]
		Rfa_next_camo:set_color(220, 220, 220) -- [RFA]
	end -- [RFA]
	local text = "EVERYTHING UNLOCKED" -- [RFA]
	local number = 0 -- [RFA] (1: there's a next unlock to show)
	local next_unlock = _GetAnyGlobalSilent("rfa_next_unlock") -- [RFA] (the next level camo or reticle)
	if next_unlock ~= nil then -- [RFA]
		local name, at = next_unlock(level, 0) -- [RFA]
		if name ~= nil and name ~= "" then -- [RFA]
			text = "NEXT UNLOCK: " .. name .. " (LV " .. at .. ")" -- [RFA]
			number = 1 -- [RFA]
		end -- [RFA]
	end -- [RFA]
	local match_unlocks = _GetAnyGlobalSilent("rfa_match_unlocks") -- [RFA] what this match's levels unlocked: said first
	if match_unlocks ~= nil then -- [RFA]
		local count, first, second = match_unlocks() -- [RFA]
		if count ~= nil and count > 0 and first ~= nil then -- [RFA]
			local unlocked = "[color:#FFD040]UNLOCKED: " .. first -- [RFA]
			if count > 1 and second ~= nil then -- [RFA]
				unlocked = unlocked .. ", " .. second -- [RFA]
			end -- [RFA]
			if count > 2 then -- [RFA]
				unlocked = unlocked .. " +" .. (count - 2) -- [RFA]
			end -- [RFA]
			text = unlocked .. "[color:#DCDCDC]" -- [RFA]
		end -- [RFA]
	end -- [RFA]
	Rfa_preview_level = level -- [RFA]
	Rfa_next_camo:set_text(text) -- [RFA]
	Rfa_next_camo:set_visible(true) -- [RFA]
	if Rfa_swatch_caption == false and number > 0 then -- [RFA] "NEXT CAMO" under the swatch (in the box's group: placed by it)
		Rfa_swatch_caption = Vdo_base_object:clone(ui_wrecking_crew_end_score_rfa_unlock_label().handle) -- [RFA]
		Rfa_swatch_caption:set_anchor(RFA_PREVIEW_X - RFA_BOX_X, RFA_PREVIEW_Y + 128 * RFA_PREVIEW_SCALE + 3 - RFA_BOX_Y) -- [RFA]
		Rfa_swatch_caption:set_property("text_scale", 0.45, 0.48) -- [RFA]
		Rfa_swatch_caption:set_text("NEXT UNLOCK") -- [RFA]
	end -- [RFA]
	if Rfa_swatch_caption ~= false then -- [RFA]
		Rfa_swatch_caption:set_visible(number > 0) -- [RFA]
	end -- [RFA]
	ui_wrecking_crew_end_score_rfa_preview(number) -- [RFA]
end -- [RFA]

-- [RFA] The next camo's picture (camo 0: none), turning.
function ui_wrecking_crew_end_score_rfa_preview(camo) -- [RFA]
	if camo == Rfa_preview_camo then -- [RFA]
		return -- [RFA]
	end -- [RFA]
	Rfa_preview_camo = camo -- [RFA]
	if Rfa_preview == false then -- [RFA]
		if camo == 0 or _GetAnyGlobalSilent("rfa_next_unlock") == nil then -- [RFA]
			return -- [RFA]
		end -- [RFA]
		local image = ui_wrecking_crew_end_score_rfa_unlock_image().handle -- [RFA] (Ruin's unlock picture: sized by its picture, then scaled)
		local group = vint_object_find("popup_group") -- [RFA]
		if image == 0 or group == 0 then -- [RFA]
			return -- [RFA]
		end -- [RFA]
		Rfa_preview = Vdo_base_object:new_base(vint_object_clone(image, group)) -- [RFA] (out of the box's clip: in the card's group)
		vint_set_property(Rfa_preview.handle, "auto_offset", "nw") -- [RFA]
		Rfa_preview:set_anchor(RFA_PREVIEW_X, RFA_PREVIEW_Y) -- [RFA]
		Rfa_preview:set_scale(RFA_PREVIEW_SCALE, RFA_PREVIEW_SCALE) -- [RFA]
		Rfa_preview:set_alpha(1) -- [RFA]
		vint_set_property(Rfa_preview.handle, "depth", -8) -- [RFA]
	end -- [RFA]
	if camo == 0 then -- [RFA]
		Rfa_preview:set_visible(false) -- [RFA]
		return -- [RFA]
	end -- [RFA]
	if Rfa_preview_thread == false then -- [RFA]
		Rfa_preview_thread = thread_new("ui_wrecking_crew_end_score_rfa_preview_spin") -- [RFA]
	end -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_preview_spin() -- [RFA] (the next unlock's locked picture: an animated camo's frames in turn)
	local frame = 0 -- [RFA]
	local shown = "" -- [RFA]
	while true do -- [RFA]
		local wait = 0.25 -- [RFA]
		if Rfa_preview_camo > 0 then -- [RFA]
			local unlock_name, at, name, frames, frame_ms = rfa_next_unlock(Rfa_preview_level, frame) -- [RFA] (with its padlock: still to come)
			if name ~= nil and name ~= "" then -- [RFA]
				if name ~= shown then -- [RFA]
					Rfa_preview:set_image(name) -- [RFA]
					shown = name -- [RFA]
				end -- [RFA]
				Rfa_preview:set_visible(true) -- [RFA]
			else -- [RFA]
				Rfa_preview:set_visible(false) -- [RFA]
			end -- [RFA]
			if frames ~= nil and frames > 0 then -- [RFA]
				frame = frame + 1 -- [RFA]
				if frame_ms ~= nil and frame_ms > 0 then -- [RFA]
					wait = frame_ms / 1000 -- [RFA]
				end -- [RFA]
			end -- [RFA]
		end -- [RFA]
		ui_wrecking_crew_end_score_rfa_wait_for(wait) -- [RFA]
	end -- [RFA]
end -- [RFA]

-- [RFA] The reward box: the levels gained this match (up to "upto", as the bar has passed them), or the next level's.
function ui_wrecking_crew_end_score_rfa_show_reward(first, upto, level) -- [RFA]
	local label = ui_wrecking_crew_end_score_rfa_unlock_label() -- [RFA]
	local value = Vdo_base_object:new("popup_unlock_value") -- [RFA]
	ui_wrecking_crew_end_score_rfa_unlock_image():set_visible(false) -- [RFA]
	Vdo_base_object:new("popup_unlock_group"):set_visible(true) -- [RFA]
	ui_wrecking_crew_end_score_rfa_next_camo(level) -- [RFA]
	if first > 0 and upto >= first then -- [RFA]
		local salvage = 0 -- [RFA]
		local camos = "" -- [RFA]
		for l = first, upto do -- [RFA]
			salvage = salvage + ui_wrecking_crew_end_score_rfa_level_reward(l) -- [RFA]
			local camo = ui_wrecking_crew_end_score_rfa_camo(l) -- [RFA]
			if camo ~= "" then -- [RFA]
				if camos ~= "" then -- [RFA]
					camos = camos .. ", " -- [RFA]
				end -- [RFA]
				camos = camos .. camo -- [RFA]
			end -- [RFA]
		end -- [RFA]
		if upto > first then -- [RFA]
			label:set_text("LEVELS " .. first .. " - " .. upto .. " REWARDS") -- [RFA]
		else -- [RFA]
			label:set_text("LEVEL " .. upto .. " REWARD") -- [RFA]
		end -- [RFA]
		value:set_text(ui_wrecking_crew_end_score_rfa_reward_text(salvage, camos)) -- [RFA]
	else -- [RFA]
		label:set_text("NEXT: LEVEL " .. (level + 1)) -- [RFA]
		value:set_text(ui_wrecking_crew_end_score_rfa_reward_text(ui_wrecking_crew_end_score_rfa_level_reward(level + 1), ui_wrecking_crew_end_score_rfa_camo(level + 1))) -- [RFA]
	end -- [RFA]
end -- [RFA]

-- [RFA] The level at that much XP: "LEVEL 7", the bar under it and "1,200 / 4,000 XP" under that (all inside the card's
-- [RFA] right column, x 26 to 160).
function ui_wrecking_crew_end_score_rfa_level_line(xp) -- [RFA]
	local level, into, need = rfa_anarchy_xp_level(xp) -- [RFA]
	Vdo_base_object:new("popup_par_label"):set_text("LEVEL " .. level) -- [RFA]
	Vdo_base_object:new("popup_par_value"):set_text(add_commas_to_int(into) .. " / " .. add_commas_to_int(need) .. " XP") -- [RFA] (under the bar)
	ui_wrecking_crew_end_score_rfa_set_bar(into, need) -- [RFA]
	return level -- [RFA]
end -- [RFA]

function ui_wrecking_crew_end_score_rfa_init() -- [RFA]
	Rfa = true -- [RFA]
	Input_tracker = Vdo_input_tracker:new() -- [RFA]
	Input_tracker:add_input("menu_select", "ui_wrecking_crew_end_score_rfa_button", 50) -- [RFA]
	Input_tracker:add_input("menu_cancel", "ui_wrecking_crew_end_score_rfa_button", 50) -- [RFA]
	Input_tracker:subscribe(true) -- [RFA]

	local hint_button = Vdo_hint_button:new("popup_hint_button") -- [RFA] one hint: CONTINUE
	hint_button:set_button(get_button_name_for_action("menu_select")) -- [RFA]
	local hint_text = Vdo_base_object:new("popup_hint_text") -- [RFA]
	hint_text:set_text("CONTINUE") -- [RFA]
	Vdo_base_object:new("hint_group_2"):set_visible(false) -- [RFA]
	Vdo_base_object:new("popup_hint_group"):set_visible(false) -- [RFA] (until the counting's done)

	local kills, finish, win = rfa_anarchy_match_xp() -- [RFA]
	local title = Vdo_base_object:new("popup_title") -- [RFA]
	title:set_text("MATCH XP") -- [RFA]
	local title_tech = Vdo_base_object:new("popup_title_techno_2") -- [RFA] (as Ruin lays it out)
	local title_tech_x, title_tech_y = title_tech:get_property("anchor") -- [RFA]
	local title_x, title_y = title:get_property("anchor") -- [RFA]
	local title_w, title_h = title:get_property("screen_size") -- [RFA]
	title_tech:set_anchor(title_x + title_w + 3, title_tech_y) -- [RFA]
	Vdo_base_object:new("popup_base_label"):set_text("KILLS") -- [RFA]
	if win > 0 then -- [RFA]
		Vdo_base_object:new("popup_multiplier_label"):set_text("MATCH + WIN BONUS") -- [RFA]
	else -- [RFA]
		Vdo_base_object:new("popup_multiplier_label"):set_text("MATCH BONUS") -- [RFA]
	end -- [RFA]
	Vdo_base_object:new("popup_total_label"):set_text("TOTAL XP") -- [RFA]
	for i, name in ipairs({"popup_base_value", "popup_multiplier_value", "popup_total_value", "popup_base_value_glow", "popup_multiplier_value_glow", "popup_total_value_glow"}) do -- [RFA]
		Vdo_base_object:new(name):set_text("+0") -- [RFA]
	end -- [RFA]
	local par_value = Vdo_base_object:new("popup_par_value") -- [RFA] the XP numbers under the bar, small enough for the column
	par_value:set_anchor(RFA_BAR_X, RFA_BAR_Y + RFA_BAR_H + 3) -- [RFA]
	par_value:set_property("text_scale", 0.5, 0.5) -- [RFA]
	par_value:set_color(160, 160, 160) -- [RFA]
	Vdo_base_object:new("popup_unlock_value"):set_property("text_scale", 0.55, 0.6) -- [RFA] (the reward: inside its box)
	local level, into, need, salvage, up_age, up_to, match_xp, total = rfa_anarchy_progress() -- [RFA]
	local start_level = ui_wrecking_crew_end_score_rfa_level_line(total - match_xp) -- [RFA]
	ui_wrecking_crew_end_score_rfa_show_reward(0, 0, start_level) -- [RFA]

	if is_pc() then -- [RFA] a click: as A
		Mouse_input_tracker = Vdo_input_tracker:new() -- [RFA]
		Mouse_input_tracker:add_mouse_input("mouse_click", "ui_wrecking_crew_end_score_rfa_click", 50, hint_text.handle) -- [RFA]
		Mouse_input_tracker:subscribe(true) -- [RFA]
	end -- [RFA]

	Vdo_anim_object:new("popup_anim"):play() -- [RFA]
	Vdo_anim_object:new("ring_anim"):play() -- [RFA]
	play_ui_sound("RUIN_UI_ROUND_CLEAR_SCREEN") -- [RFA]
	Rfa_thread = thread_new("ui_wrecking_crew_end_score_rfa_thread") -- [RFA]
end -- [RFA]

-- [RFA] A row counted up to its value ("+1,200"), then its glow (row: 1 KILLS, 2 the bonus, 3 TOTAL XP).
RFA_XP_ROWS = { {"popup_base_value", "popup_base_value_glow", "base_value_anim"}, -- [RFA]
	{"popup_multiplier_value", "popup_multiplier_value_glow", "multiplier_value_anim"}, -- [RFA]
	{"popup_total_value", "popup_total_value_glow", "total_value_anim"} } -- [RFA]
function ui_wrecking_crew_end_score_rfa_set_row(row, value, glow) -- [RFA]
	local names = RFA_XP_ROWS[row] -- [RFA]
	local text = "+" .. add_commas_to_int(value) -- [RFA]
	Vdo_base_object:new(names[1]):set_text(text) -- [RFA]
	if glow then -- [RFA]
		Vdo_base_object:new(names[2]):set_text(text) -- [RFA]
		Vdo_anim_object:new(names[3]):play() -- [RFA]
	end -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_count(row, value) -- [RFA]
	if value > 0 then -- [RFA]
		play_ui_sound("RUIN_UI_SCORE_COUNT") -- [RFA]
		local steps = 20 -- [RFA]
		for i = 1, steps do -- [RFA]
			ui_wrecking_crew_end_score_rfa_set_row(row, floor(value * i / steps), false) -- [RFA]
			ui_wrecking_crew_end_score_rfa_wait_for(0.03) -- [RFA]
		end -- [RFA]
	end -- [RFA]
	play_ui_sound("RUIN_UI_SCORE_COUNT_STOP") -- [RFA]
	ui_wrecking_crew_end_score_rfa_set_row(row, value, true) -- [RFA]
	ui_wrecking_crew_end_score_rfa_wait_for(0.35) -- [RFA]
end -- [RFA]

function ui_wrecking_crew_end_score_rfa_thread() -- [RFA]
	local kills, finish, win, reward, first, last = rfa_anarchy_match_xp() -- [RFA]
	local level, into, need, salvage, up_age, up_to, match_xp, total = rfa_anarchy_progress() -- [RFA]
	local start = total - match_xp -- [RFA]
	ui_wrecking_crew_end_score_rfa_wait_for(0.8) -- [RFA]
	ui_wrecking_crew_end_score_rfa_count(1, kills) -- [RFA]
	ui_wrecking_crew_end_score_rfa_count(2, finish + win) -- [RFA]
	ui_wrecking_crew_end_score_rfa_count(3, match_xp) -- [RFA]
	-- [RFA] the bar filling, a level at a time
	local shown = rfa_anarchy_xp_level(start) -- [RFA]
	local steps = 45 -- [RFA]
	for i = 0, steps do -- [RFA]
		local now = ui_wrecking_crew_end_score_rfa_level_line(start + floor(match_xp * i / steps)) -- [RFA]
		if now > shown then -- [RFA]
			shown = now -- [RFA]
			Vdo_base_object:new("popup_title"):set_text("LEVEL UP!") -- [RFA]
			play_ui_sound("RUIN_UI_WEAPON_UNLOCKS_DISPLAY") -- [RFA]
			ui_wrecking_crew_end_score_rfa_show_reward(first, now, now) -- [RFA]
			ui_wrecking_crew_end_score_rfa_wait_for(0.6) -- [RFA]
		end -- [RFA]
		ui_wrecking_crew_end_score_rfa_wait_for(0.04) -- [RFA]
	end -- [RFA]
	ui_wrecking_crew_end_score_rfa_done() -- [RFA]
end -- [RFA]

-- [RFA] Everything at its end (after the counting, or skipped to): then continues by itself after RFA_XP_WAIT seconds.
function ui_wrecking_crew_end_score_rfa_done() -- [RFA]
	local kills, finish, win, reward, first, last = rfa_anarchy_match_xp() -- [RFA]
	local level, into, need, salvage, up_age, up_to, match_xp, total = rfa_anarchy_progress() -- [RFA]
	if not Rfa_final then -- [RFA]
		ui_wrecking_crew_end_score_rfa_set_row(1, kills, false) -- [RFA]
		ui_wrecking_crew_end_score_rfa_set_row(2, finish + win, false) -- [RFA]
		ui_wrecking_crew_end_score_rfa_set_row(3, match_xp, false) -- [RFA]
		local now = ui_wrecking_crew_end_score_rfa_level_line(total) -- [RFA]
		if first > 0 then -- [RFA]
			Vdo_base_object:new("popup_title"):set_text("LEVEL UP!") -- [RFA]
			ui_wrecking_crew_end_score_rfa_show_reward(first, last, now) -- [RFA]
		else -- [RFA]
			ui_wrecking_crew_end_score_rfa_show_reward(0, 0, now) -- [RFA]
		end -- [RFA]
	end -- [RFA]
	Rfa_final = true -- [RFA]
	Vdo_base_object:new("popup_hint_group"):set_visible(true) -- [RFA]
	Rfa_thread = thread_new("ui_wrecking_crew_end_score_rfa_wait") -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_wait() -- [RFA]
	ui_wrecking_crew_end_score_rfa_wait_for(RFA_XP_WAIT) -- [RFA]
	Rfa_thread = nil -- [RFA]
	ui_wrecking_crew_end_score_rfa_continue() -- [RFA]
end -- [RFA]

function ui_wrecking_crew_end_score_rfa_continue() -- [RFA] back to the results (they bring the scoreboard in)
	if Rfa_closing then -- [RFA]
		return -- [RFA]
	end -- [RFA]
	Rfa_closing = true -- [RFA]
	rf4_pop_ui() -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_button(event, acceleration) -- [RFA]
	if Rfa_closing then -- [RFA]
		return -- [RFA]
	end -- [RFA]
	play_ui_sound("INT_SELECT") -- [RFA]
	if Rfa_thread ~= nil then -- [RFA]
		thread_kill(Rfa_thread) -- [RFA]
		Rfa_thread = nil -- [RFA]
	end -- [RFA]
	if not Rfa_final then -- [RFA] skip the counting
		play_ui_sound("RUIN_UI_SCORE_COUNT_STOP") -- [RFA]
		ui_wrecking_crew_end_score_rfa_done() -- [RFA]
		return -- [RFA]
	end -- [RFA]
	ui_wrecking_crew_end_score_rfa_continue() -- [RFA]
end -- [RFA]
function ui_wrecking_crew_end_score_rfa_click(event, target_handle) -- [RFA]
	ui_wrecking_crew_end_score_rfa_button(event, 0) -- [RFA]
end -- [RFA]
