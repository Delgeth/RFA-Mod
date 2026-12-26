-- Override of ui_popup_new_weapon.lua from <game>\build\pc\cache\interface.vpp_pc (the NEW WEAPON popup:
-- the weapon's picture, its name and how to fire it). rfa_loader.dll gives the game this file instead of its own copy.
--
-- It is also Anarchy's CAMO UNLOCKED: when a camo is bought on the CAMOS screen, that screen tells the loader which
-- (rfa_anarchy_camo_unlocked) and opens this popup, which then shows the camo's name, the weapon it's for and that
-- weapon's model wearing it, turning (the CAMOS screen's pictures, rfa_anarchy_camo_view), instead of the game's
-- weapon. Every line we added or changed is marked [RFA]; everything else is the game's original script. Only the
-- [RFA] lines are this project's (GNU GPL version 3 or later, see LICENSE); the rest belongs to the game's owners.
-- To compare with the original, extract it with the editor.

local IMPACT_NANO_NAME		= "Push"
local SHOCKWAVE_NANO_NAME 	= "Shockwave"
local SHELL_NANO_NAME		= "Shell"
local BERSERK_NANO_NAME		= "Commando"

local Input_tracker
local Mouse_input_tracker
local Unlock_input = false
local Rfa_camo_weapon = 0 -- [RFA] the camo unlocked's weapon and camo (0: the game's own popup)
local Rfa_camo = 0 -- [RFA]
local Rfa_spin_thread = INVALID_THREAD_HANDLE -- [RFA]

function ui_popup_new_weapon_init()
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_popup_new_weapon_go", 400)		-- priority must match code
	
	if is_pc() then
		local popup_bottom_group = Vdo_base_object:new("popup_bottom_group")
		
		-- Add in mouse input for the continue button
		Mouse_input_tracker = Vdo_input_tracker:new()
		Mouse_input_tracker:add_mouse_input("mouse_click", "ui_popup_new_weapon_mouse_click", 400, popup_bottom_group.handle)
		Mouse_input_tracker:add_mouse_input("mouse_move", "ui_popup_new_weapon_mouse_move", 400, popup_bottom_group.handle)
		Mouse_input_tracker:subscribe(true)
		
		-- Add Esc as a key to close the popup
		Input_tracker:add_input("b_button", "ui_popup_new_weapon_go", 400)
	end
	
	Input_tracker:subscribe(true)

	if rfa_anarchy_camo_unlocked ~= nil then -- [RFA] a camo just bought on the CAMOS screen?
		Rfa_camo_weapon, Rfa_camo = rfa_anarchy_camo_unlocked() -- [RFA]
	end -- [RFA]
	if Rfa_camo_weapon > 0 then -- [RFA]
		ui_popup_new_weapon_rfa_camo() -- [RFA]
	else -- [RFA]
	vint_dataitem_add_subscription("popup_new_weapon_image", "update", "ui_popup_new_weapon_set_image")
	
	vint_dataresponder_request("popup_new_weapon", "ui_popup_new_weapon_set_data")
	end -- [RFA]
	local popup_hint_button = Vdo_hint_button:new( "popup_hint_button" )
	
	-- Get the correct select button for the platform
	local select_button = get_button_name_for_action("menu_select")
	popup_hint_button:set_button( select_button )
	
	if pc_is_active_input_gamepad() then
		popup_hint_button:set_visible(true)
	else
		popup_hint_button:set_visible(false)
	end
end

function ui_popup_new_weapon_cleanup()
	if Rfa_spin_thread ~= INVALID_THREAD_HANDLE then -- [RFA]
		thread_kill(Rfa_spin_thread) -- [RFA]
		Rfa_spin_thread = INVALID_THREAD_HANDLE -- [RFA]
	end -- [RFA]
	-- Nuke all button subscriptions
	Input_tracker:subscribe(false)
	
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

function ui_popup_new_weapon_go(event, acceleration)
	if Unlock_input then
		if is_pc() then
			-- The B button on the gamepad should not be active; only used because it is tied to the Esc key
			if event == "b_button" and pc_is_active_input_gamepad() then
				return
			end
		end
	
		Unlock_input = false
		local popup_out_anim = Vdo_anim_object:new("popup_out_anim")
		local exit_tween = Vdo_tween_object:new("popup_scrim_top_anchor_twn_2")
		exit_tween:set_end_event("ui_popup_new_weapon_exit")
		popup_out_anim:play()
	end
end

function ui_popup_new_weapon_exit()
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	play_ui_sound( "INT_SELECT" )
	rf4_pop_ui()
end

function ui_popup_new_weapon_mouse_click(event, target_handle)
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	local popup_bottom_group = Vdo_base_object:new("popup_bottom_group")
	if target_handle == popup_bottom_group.handle then
		ui_popup_new_weapon_go(event, 0)
	end
end

function ui_popup_new_weapon_mouse_move(event, target_handle)
	local popup_hint_text = Vdo_base_object:new("popup_hint_text")
	popup_hint_text:set_alpha(0.67)
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	local popup_bottom_group = Vdo_base_object:new("popup_bottom_group")
	if target_handle == popup_bottom_group.handle then
		play_ui_sound( "INT_TOGGLE_UD" )
		popup_hint_text:set_alpha(1)
	end
end

function ui_popup_new_weapon_set_data(weapon_type, weapon_name, weapon_icon, weapon_details, fire_key, cancel_key)
	local name = Vdo_base_object:new("popup_weapon_name")
	name:set_text(weapon_name)
	
	local name_glow = Vdo_base_object:new("popup_weapon_name_glow")
	name_glow:set_text(weapon_name)
	
	local name_text_w, name_text_h = name:get_screen_size()
	local MAX_NAME_WIDTH = 462
	local text_scale = MAX_NAME_WIDTH/name_text_w
	
	--check so that we don't run out of safe
	if name_text_w > MAX_NAME_WIDTH then
		name_text_w = MAX_NAME_WIDTH
		name:set_scale( text_scale, 1.0 )
		name_glow:set_scale( text_scale, 1.0 )
	end
	
	local icon = Vdo_base_object:new("popup_weapon_icon")
	icon:set_image(weapon_icon)
	
	local details = Vdo_base_object:new("popup_text")
	details:set_text(weapon_details)
	
	local magnet_hints = Vdo_base_object:new("popup_magnet_hint_grp")
	magnet_hints:set_visible(false)
	
	local fire_hint = Vdo_base_object:new("popup_normal_fire")
	fire_hint:set_visible(false)
	
	local cancel_hint = Vdo_base_object:new("popup_normal_cancel")
	cancel_hint:set_visible(false)
	
	local locker_hint = Vdo_base_object:new("popup_locker_text")
	local locker_plus = Vdo_base_object:new("popup_plus")
	
	local button_1 = Vdo_hint_button:new("popup_button_1")
	local button_2 = Vdo_hint_button:new("popup_button_2")
	local button_3 = Vdo_hint_button:new("popup_button_3")
	button_1:set_visible(false)
	button_2:set_visible(false)
	button_3:set_visible(false)
	
	local title = Vdo_base_object:new("popup_title")
	local title_tech = Vdo_base_object:new("popup_title_techno_2")
	local title_tech2 = Vdo_base_object:new("popup_title_techno")
	
	local fire_button = get_button_name_for_action("primary_attack")
	local nano_button
	
	local locker_hint_visible = true
	
	if weapon_type == "magnet_gun" then
		magnet_hints:set_visible(true)
		button_1:set_visible(true)
		button_2:set_visible(true)
		button_3:set_visible(true)
		button_1:set_button(fire_button)
		button_2:set_button(fire_button)
		button_3:set_button("ui_xbox_x")
		
	elseif weapon_type == "charge_placer" then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(true)
		fire_hint:set_text("MENU_FIRE")
		cancel_hint:set_text("MENU_DETONATE")
		button_1:set_visible(true)
		button_2:set_visible(true)
		button_1:set_button(fire_button)
		button_2:set_button("ui_xbox_x")
		
	elseif weapon_type == "phased_plasma_cannon" then
		magnet_hints:set_visible(true)
		local text1 = Vdo_base_object:new("popup_first_shot")
		text1:set_text("MENU_HOLD_UC")
		text1 = Vdo_base_object:new("popup_anchor")
		text1:set_text("MENU_CHARGE")
		text1 = Vdo_base_object:new("popup_second_shot")
		text1:set_text("MENU_RELEASE")
		text1 = Vdo_base_object:new("popup_attractor")
		text1:set_text("MENU_FIRE")
		button_1:set_visible(true)
		button_2:set_visible(true)
		button_3:set_visible(true)
		button_1:set_button(fire_button)
		button_2:set_button(fire_button)
		button_3:set_button("ui_xbox_x")
		
	elseif weapon_type == "phased_plasma_beam" then
		magnet_hints:set_visible(true)
		local text1 = Vdo_base_object:new("popup_first_shot")
		text1:set_text("MENU_HOLD_UC")
		text1 = Vdo_base_object:new("popup_anchor")
		text1:set_text("MENU_FIRE")
		text1 = Vdo_base_object:new("popup_second_shot")
		text1:set_visible(false)
		text1 = Vdo_base_object:new("popup_attractor")
		text1:set_visible(false)
		text1 = Vdo_base_object:new("popup_magnet_cancel")
		text1:set_visible(false)
		button_1:set_visible(true)
		button_2:set_visible(false)
		button_3:set_visible(false)
		button_1:set_button(fire_button)
		
	elseif weapon_type == "dlc04_shard_storm" then
		magnet_hints:set_visible(true)
		local text1 = Vdo_base_object:new("popup_first_shot")
		text1:set_text("MENU_HOLD_UC")
		text1 = Vdo_base_object:new("popup_anchor")
		text1:set_text("MENU_CHARGE")
		text1 = Vdo_base_object:new("popup_second_shot")
		text1:set_text("MENU_RELEASE")
		text1 = Vdo_base_object:new("popup_attractor")
		text1:set_text("MENU_FIRE")
		text1 = Vdo_base_object:new("popup_magnet_cancel")
		text1:set_visible(true)
		button_1:set_visible(true)
		button_2:set_visible(true)
		button_3:set_visible(true)
		button_1:set_button(fire_button)
		button_2:set_button(fire_button)
		button_3:set_button("ui_xbox_x")

		
	elseif weapon_type == BERSERK_NANO_NAME then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(true)
		fire_hint:set_text("MENU_HOLD_UC")
		cancel_hint:set_text("MENU_ACTIVATE")
		button_1:set_visible(true)
		button_2:set_visible(true)
		nano_button = get_button_name_for_action("nano_menu_open")
		button_1:set_button(nano_button)
		nano_button = get_button_name_for_action("nano_menu_left")
		button_2:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		
	elseif weapon_type == SHOCKWAVE_NANO_NAME then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(true)
		fire_hint:set_text("MENU_HOLD_UC")
		cancel_hint:set_text("MENU_ACTIVATE")
		button_1:set_visible(true)
		button_2:set_visible(true)
		nano_button = get_button_name_for_action("nano_menu_open")
		button_1:set_button(nano_button)
		nano_button = get_button_name_for_action("nano_menu_down")
		button_2:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		
	elseif weapon_type == SHELL_NANO_NAME then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(true)
		fire_hint:set_text("MENU_HOLD_UC")
		cancel_hint:set_text("MENU_ACTIVATE")
		button_1:set_visible(true)
		button_2:set_visible(true)
		nano_button = get_button_name_for_action("nano_menu_open")
		button_1:set_button(nano_button)
		nano_button = get_button_name_for_action("nano_menu_right")
		button_2:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		
	elseif weapon_type == IMPACT_NANO_NAME then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(false)
		fire_hint:set_text("MENU_TAP")
		button_1:set_visible(true)
		button_2:set_visible(false)
		nano_button = get_button_name_for_action("nano_menu_open")
		button_1:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		
	elseif weapon_type == "salvage" then
		fire_hint:set_visible(false)
		cancel_hint:set_visible(false)
		button_1:set_visible(false)
		button_2:set_visible(false)
		locker_hint_visible = false
		title:set_text("MENU_NEW_ITEM")
		
	elseif weapon_type == "repair" then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(false)
		fire_hint:set_text("MENU_HOLD_UC")
		button_1:set_visible(true)
		button_2:set_visible(false)
		nano_button = get_button_name_for_action("repair")
		button_1:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		
	elseif weapon_type == "repair_grenade" then
		fire_hint:set_visible(true)
		cancel_hint:set_visible(false)
		fire_hint:set_text("MENU_TAP")
		button_1:set_visible(true)
		button_2:set_visible(false)
		nano_button = get_button_name_for_action("repair")
		button_1:set_button(nano_button)
		locker_hint_visible = false
		title:set_text("MENU_NANO_ABILITY_UNLOCKED")
		local icon_tween = Vdo_tween_object:new("popup_weapon_icon_scale_twn_1")
		icon_tween:set_property("end_value",0.8,0.8)
	else
		fire_hint:set_visible(true)
		fire_hint:set_text("MENU_FIRE")
		button_1:set_visible(true)
		button_1:set_button(fire_button)
	end
	
	-- For the flashback missions, no locker reminder
	-- ... but only if not in New Game+
	if not is_new_game_plus_active() then
		local mission_name = mission_get_name()
		if mission_name == "Mission_01A" or mission_name == "Mission_01B" then
			locker_hint_visible = false
		end
	end
	
	locker_hint:set_visible(locker_hint_visible)
	locker_plus:set_visible(locker_hint_visible)
	
	local title_tech_x,title_tech_y = title_tech:get_property("anchor")
	local title_x,title_y = title:get_property("anchor")
	local title_w,title_h = title:get_property("screen_size")
	title_tech:set_anchor( title_x + title_w + 3, title_tech_y)
	
	if is_pc() then
		local hint_text_alpha_tween = Vdo_tween_object:new("popup_hint_text_alpha_twn_1")
		hint_text_alpha_tween:set_property("end_value", 0.67)
		
		local popup_key_1 = Vdo_base_object:new("popup_key_1")
		local popup_key_2 = Vdo_base_object:new("popup_key_2")
		local popup_key_3 = Vdo_base_object:new("popup_key_3")

		if not pc_is_active_input_gamepad() then
			-- If keyboard/mouse is active, hide the gamepad button icons
			button_1:set_visible(false)
			button_2:set_visible(false)
			button_3:set_visible(false)
			
			local popup_first_shot = Vdo_base_object:new("popup_first_shot")
			local popup_second_shot = Vdo_base_object:new("popup_second_shot")
			local popup_magnet_cancel = Vdo_base_object:new("popup_magnet_cancel")
			local popup_anchor = Vdo_base_object:new("popup_anchor")
			local popup_attractor = Vdo_base_object:new("popup_attractor")
			
			popup_first_shot:set_property("text_scale",0.4,0.45)
			popup_second_shot:set_property("text_scale",0.4,0.45)
			fire_hint:set_property("text_scale",0.4,0.45)
			cancel_hint:set_property("text_scale",0.4,0.45)
			popup_magnet_cancel:set_property("text_scale",0.4,0.45)
			popup_anchor:set_property("text_scale",0.4,0.45)
			popup_attractor:set_property("text_scale",0.4,0.45)
			
			popup_key_1:set_text(fire_key)
			local popup_key_1_x, popup_key_1_y = popup_key_1:get_anchor()
			
			-- Set the text of the keys and reposition the strings depending on the weapon type
			if weapon_type == "magnet_gun" or weapon_type == "phased_plasma_cannon" or weapon_type == "dlc04_shard_storm" then
				popup_key_2:set_text(fire_key)
				popup_key_3:set_text(cancel_key)
				
				popup_key_1:set_visible(true)
				popup_key_2:set_visible(true)
				popup_key_3:set_visible(true)

				local popup_key_1_w = popup_key_1:get_screen_size()
				local popup_first_shot_x, popup_first_shot_y = popup_first_shot:get_anchor()
				local popup_second_shot_x, popup_second_shot_y = popup_second_shot:get_anchor()
				local popup_magnet_cancel_x, popup_magnet_cancel_y = popup_magnet_cancel:get_anchor()
				local popup_anchor_x, popup_anchor_y = popup_anchor:get_anchor()
				local popup_attractor_x, popup_attractor_y = popup_attractor:get_anchor()
				
				local popup_key_3_w = popup_key_3:get_screen_size()
				local popup_key_2_w = popup_key_2:get_screen_size()
				
				-- Reposition the hint texts based on the key lengths
				popup_first_shot:set_anchor(popup_first_shot_x + popup_key_1_w - 38, popup_first_shot_y)
				popup_second_shot:set_anchor(popup_second_shot_x + popup_key_2_w - 38, popup_second_shot_y)
				popup_magnet_cancel:set_anchor(popup_magnet_cancel_x + popup_key_3_w - 38, popup_magnet_cancel_y)
				popup_anchor:set_anchor(popup_anchor_x + popup_key_1_w - 38, popup_anchor_y)
				popup_attractor:set_anchor(popup_attractor_x + popup_key_2_w - 38, popup_attractor_y)
			elseif weapon_type == "phased_plasma_beam" then

				popup_key_1:set_visible(true)
				popup_key_2:set_visible(false)
				popup_key_3:set_visible(false)
				
				local popup_key_1_w = popup_key_1:get_screen_size()
				local popup_first_shot_x, popup_first_shot_y = popup_first_shot:get_anchor()
				local popup_second_shot_x, popup_second_shot_y = popup_second_shot:get_anchor()
				local popup_magnet_cancel_x, popup_magnet_cancel_y = popup_magnet_cancel:get_anchor()
				local popup_anchor_x, popup_anchor_y = popup_anchor:get_anchor()
				local popup_attractor_x, popup_attractor_y = popup_attractor:get_anchor()
				
				local popup_key_3_w = popup_key_3:get_screen_size()
				local popup_key_2_w = popup_key_2:get_screen_size()
				
				-- Reposition the hint texts based on the key lengths
				popup_first_shot:set_anchor(popup_first_shot_x + popup_key_1_w - 38, popup_first_shot_y)
				popup_second_shot:set_anchor(popup_second_shot_x + popup_key_2_w - 38, popup_second_shot_y)
				popup_magnet_cancel:set_anchor(popup_magnet_cancel_x + popup_key_3_w - 38, popup_magnet_cancel_y)
				popup_anchor:set_anchor(popup_anchor_x + popup_key_1_w - 38, popup_anchor_y)
				popup_attractor:set_anchor(popup_attractor_x + popup_key_2_w - 38, popup_attractor_y)
				
			elseif weapon_type == "charge_placer" then
				popup_key_2:set_text(cancel_key)
				
				popup_key_1:set_visible(true)
				popup_key_2:set_visible(true)
				
				local popup_key_1_w = popup_key_1:get_screen_size()
				local popup_key_2_x, popup_key_2_y = popup_key_2:get_anchor()
				local popup_key_2_w = popup_key_2:get_screen_size()
				
				-- Reposition the hint texts based on the key lengths
				fire_hint:set_anchor(popup_key_1_x + popup_key_1_w, popup_key_1_y)
				cancel_hint:set_anchor(popup_key_2_x + popup_key_2_w, popup_key_2_y)
				
			elseif weapon_type == IMPACT_NANO_NAME or weapon_type == SHOCKWAVE_NANO_NAME or 
						weapon_type == SHELL_NANO_NAME or weapon_type == BERSERK_NANO_NAME then
				popup_key_1:set_visible(true)
				local popup_key_1_w = popup_key_1:get_screen_size()
				
				fire_hint:set_text("MENU_ACTIVATE")
				fire_hint:set_anchor(popup_key_1_x + popup_key_1_w, popup_key_1_y)
				cancel_hint:set_visible(false)
				
			elseif weapon_type ~= "salvage" then
				popup_key_1:set_visible(true)
				local popup_key_1_w = popup_key_1:get_screen_size()
				
				fire_hint:set_anchor(popup_key_1_x + popup_key_1_w, popup_key_1_y)
			end
		end
	end
	
	local button_tween = Vdo_tween_object:new("popup_hint_button_alpha_twn_1")
	button_tween:set_end_event("ui_popup_new_weapon_unlock_input")
	local popup_anim = Vdo_anim_object:new("popup_anim")
	popup_anim:play()
	local rings_anim = Vdo_anim_object:new("ring_anim")
	rings_anim:play()
	
	--make the right audio call
	if weapon_type == IMPACT_NANO_NAME or weapon_type == SHOCKWAVE_NANO_NAME or 
				weapon_type == SHELL_NANO_NAME or weapon_type == BERSERK_NANO_NAME then
		play_ui_sound("INT_OVERLAY_SALVAGE")
	elseif weapon_type == "salvage" then
		play_ui_sound("INT_OVERLAY_SALVAGE")
	elseif weapon_type == "repair_grenade" then
		play_ui_sound("INT_OVERLAY_REPAIR_GRENADE")
	else
		play_ui_sound("INT_OVERLAY_ANIMATE_IN")
	end
end

function ui_popup_new_weapon_set_image(di_h, event_name)
	local weapon_image = vint_dataitem_get(di_h)
	
	local image = Vdo_base_object:new("popup_weapon_render")
	if weapon_image ~= "" then
		image:set_visible(true)
		image:set_image(weapon_image)	
	else
		image:set_visible(false)
	end
	
end

function ui_popup_new_weapon_unlock_input()
	Unlock_input = true
end

-- [RFA] CAMO UNLOCKED: the popup filled in for the camo (Rfa_camo on weapon Rfa_camo_weapon): its title, the camo's
-- [RFA] name, the weapon it's for, and the weapon wearing it, turning slowly; the firing hints and the weapon locker's
-- [RFA] line hidden.
function ui_popup_new_weapon_rfa_camo() -- [RFA]
	local camo_name = rfa_anarchy_camo_info(Rfa_camo_weapon, Rfa_camo) -- [RFA]
	local weapon_name = rfa_anarchy_camo_weapon(Rfa_camo_weapon) -- [RFA]
	local name = Vdo_base_object:new("popup_weapon_name") -- [RFA]
	name:set_text(camo_name) -- [RFA]
	Vdo_base_object:new("popup_weapon_name_glow"):set_text(camo_name) -- [RFA]
	Vdo_base_object:new("popup_text"):set_text(weapon_name .. " CAMO. It's equipped on your " .. weapon_name .. " now: every one you hold shows it.") -- [RFA]
	Vdo_base_object:new("popup_title"):set_text("CAMO UNLOCKED") -- [RFA]
	Vdo_base_object:new("popup_weapon_icon"):set_visible(false) -- [RFA]
	for i, hidden in ipairs({"popup_magnet_hint_grp", "popup_normal_fire", "popup_normal_cancel", "popup_locker_text", "popup_plus",
		"popup_key_1", "popup_key_2", "popup_key_3"}) do -- [RFA]
		Vdo_base_object:new(hidden):set_visible(false) -- [RFA]
	end -- [RFA]
	for i, button in ipairs({"popup_button_1", "popup_button_2", "popup_button_3"}) do -- [RFA]
		Vdo_hint_button:new(button):set_visible(false) -- [RFA]
	end -- [RFA]
	local title = Vdo_base_object:new("popup_title") -- [RFA] (the title's techno bits after it, as the game places them)
	local title_tech = Vdo_base_object:new("popup_title_techno_2") -- [RFA]
	local title_tech_x, title_tech_y = title_tech:get_property("anchor") -- [RFA]
	local title_x, title_y = title:get_property("anchor") -- [RFA]
	local title_w, title_h = title:get_property("screen_size") -- [RFA]
	title_tech:set_anchor(title_x + title_w + 3, title_tech_y) -- [RFA]
	local button_tween = Vdo_tween_object:new("popup_hint_button_alpha_twn_1") -- [RFA]
	button_tween:set_end_event("ui_popup_new_weapon_unlock_input") -- [RFA]
	Vdo_anim_object:new("popup_anim"):play() -- [RFA]
	Vdo_anim_object:new("ring_anim"):play() -- [RFA]
	play_ui_sound("INT_OVERLAY_SALVAGE") -- [RFA]
	if rfa_anarchy_camo_view ~= nil then -- [RFA]
		Rfa_spin_thread = thread_new("ui_popup_new_weapon_rfa_spin") -- [RFA]
	end -- [RFA]
end -- [RFA]

-- [RFA] The weapon wearing the camo, turning slowly and evenly (a turn in 6 s, its 72 pictures in turn, each whole),
-- [RFA] in the weapon picture's place.
function ui_popup_new_weapon_rfa_spin() -- [RFA]
	local image = Vdo_base_object:new("popup_weapon_render") -- [RFA]
	local angle = 0 -- [RFA] (in pictures)
	local shown = "" -- [RFA]
	while true do -- [RFA]
		local dt = get_frame_time() -- [RFA]
		if dt > 0.1 then -- [RFA]
			dt = 0.1 -- [RFA]
		end -- [RFA]
		local name, frames = rfa_anarchy_camo_view(Rfa_camo_weapon, Rfa_camo, floor(angle)) -- [RFA]
		if name ~= shown then -- [RFA]
			image:set_visible(name ~= "") -- [RFA]
			if name ~= "" then -- [RFA]
				image:set_image(name) -- [RFA]
			end -- [RFA]
			shown = name -- [RFA]
		end -- [RFA]
		angle = angle + 12 * dt -- [RFA]
		if angle >= frames then -- [RFA]
			angle = angle - frames -- [RFA]
		end -- [RFA]
		thread_yield() -- [RFA]
	end -- [RFA]
end -- [RFA]
