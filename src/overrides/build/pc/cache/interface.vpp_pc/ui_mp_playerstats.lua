
-- Globals
local Input_tracker
local Mouse_input_tracker

local Muted = false
local Stat_options_list
local Stat_badge = 0
local Ui_mp_playerstats_has_focus = false

local Current_player_multi_handle = -1
local Finish_animation
local Kicking_current_player = false

local PAGE_STATS = 0
local PAGE_KILLS = 1
local Page = PAGE_STATS

-- Indexes for the settings so we can easily retrieve the right entry
local STATS_GAMERCARD_ID		= 1
local STATS_MUTE_ID				= 2
local STATS_UNMUTE_ID			= 2
local STATS_KICK_ID				= 3
--local STATS_KICKING_ID			= 5

local Mp_stats_default_data = {"PLT_GAMERCARD"}
local Mp_stats_kick_mute_data_server = {"PLT_GAMERCARD","MENU_MUTE","MENU_KICK"}
local Mp_stats_kick_unmute_data_server = {"PLT_GAMERCARD","MENU_UNMUTE","MENU_KICK"}
local Mp_stats_kick_mute_syslink_data_server = {"MENU_MUTE","MENU_KICK"}
local Mp_stats_kick_unmute_syslink_data_server = {"MENU_UNMUTE","MENU_KICK"}

local Mp_stats_kick_mute_data_client = {"PLT_GAMERCARD","MENU_MUTE"}
local Mp_stats_kick_unmute_data_client = {"PLT_GAMERCARD","MENU_UNMUTE"}
local Mp_stats_kick_mute_syslink_data_client = {"MENU_MUTE"}
local Mp_stats_kick_unmute_syslink_data_client = {"MENU_UNMUTE"}

local Mp_stats_muted_monitor_thread_handle = INVALID_THREAD_HANDLE

--[[local Mp_stats_options_data = {
	gamer_card = {
		type = TYPE_BUTTON,
		label = "PLT_GAMERCARD",
		id = STATS_GAMERCARD_ID,
	},
	mute_player = {
		type = TYPE_BUTTON,
		label = "MENU_MUTE",
		id = STATS_MUTE_ID,
	},
	unmute_player = {
		type = TYPE_BUTTON,
		label = "MENU_UNMUTE",
		id = STATS_UNMUTE_ID,
	},
	kick_player = {
		type = TYPE_BUTTON,
		label = "MENU_KICK",
		id = STATS_KICK_ID,
	},

}]]

function ui_mp_playerstats_init()

	Kicking_current_player = false
	Finish_animation = Vdo_anim_object:new("popup_anim_finish")
	local finish_tween = Vdo_tween_object:new("popup_alpha_out")
	finish_tween:set_end_event("ui_mp_playerstats_finishclose")
	
	local anim_in = Vdo_anim_object:new("popup_anim")
	anim_in:play()
	
	local tab_label_1 = Vdo_base_object:new("tab_label_1")
	local tab_label_2 = Vdo_base_object:new("tab_label_2")
	tab_label_1:set_color( 80, 80, 80 )
	tab_label_2:set_color( 230, 230, 230 )
	local close_group = Vdo_base_object:new("stat_close_group")
	close_group:set_visible(false)
		
	-- Subscribe to the button presses we need
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_mp_playerstats_button_a", 400)
	Input_tracker:add_input("menu_cancel", "ui_mp_playerstats_button_b", 400)
	Input_tracker:add_input("back_button", "ui_mp_playerstats_button_b", 400, true)
	Input_tracker:add_input("nav_up", "ui_mp_playerstats_nav_up", 400)
	Input_tracker:add_input("nav_down", "ui_mp_playerstats_nav_down", 400)
	Input_tracker:add_input("nav_left", "ui_mp_playerstats_dummy_button", 400) -- Blocks out anything underneath...hacky
	Input_tracker:add_input("nav_right", "ui_mp_playerstats_dummy_button", 400)
	Input_tracker:add_input("rb_button", "ui_mp_playerstats_rb", 400)
	
	if is_pc() then
		Input_tracker:add_input("key_right", "ui_mp_playerstats_rb", 400)
		
		Mouse_input_tracker = Vdo_input_tracker:new()
		
		local rb_icon = Vdo_base_object:new("tab_button")
		
		-- Set the LB/RB icons based on the last input device used
		if Global_show_kb_controls then
			rb_icon:set_image("ui_pc_rb")
		end
		
		rb_icon:set_alpha(0.8)
	end
	
	Input_tracker:subscribe(true)
	
	Stat_options_list = Vdo_list:new( "stat_options_list" )
	Stat_badge = Vdo_mp_badge:new( "stat_badge" )
	
	local tab_label_1 = Vdo_base_object:new( "tab_label_1" )
	local tab_label_2 = Vdo_base_object:new( "tab_label_2" )
	local tab_2_x,tab_2_y = tab_label_2:get_property( "anchor" )
	local tab_2_w,tab_2_h = tab_label_2:get_property( "screen_size" )
	tab_label_1:set_property( "anchor",tab_2_x - tab_2_w - 10, tab_2_y )
	
	local stat_back_button = Vdo_hint_button:new("stat_back_button")
	local stat_back_key = Vdo_base_object:new("stat_back_key")
	
	if is_pc()  and Global_show_kb_controls then
		stat_back_button:set_visible( false )
		
		local hint_text = Vdo_base_object:new( "hint_text" )
		hint_text:set_anchor( -311, 170 )
		hint_text:set_color(COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		
		stat_back_key:set_text( rf4_get_key_name( 1 )  ) 	-- 1 is ESC
	else
		stat_back_key:set_visible( false )
		
		local back_button = get_button_name_for_action("menu_cancel")
		stat_back_button:set_button(back_button)
	end
	
	-- RFA-Mod: an Anarchy bot's card (the lobby's bot slots: Mp_player_list.rfa_stats_bot, a field, as the game's Lua
	-- refuses to read a global never set): placeholder stats, nothing to mute or kick
	if Mp_player_list ~= nil and Mp_player_list.rfa_stats_bot ~= nil then
		local bot = Mp_player_list.rfa_stats_bot
		Mp_player_list.rfa_stats_bot = nil
		ui_mp_playerstats_rfa_bot(bot)
		return
	end

	vint_dataresponder_request( "player_stats_responder", "ui_mp_playerstats_populate" )
	
	Mp_stats_muted_monitor_thread_handle = thread_new("ui_mp_playerstats_monitor_mute_status_thread", Mp_stats_muted_monitor_thread_handle)
end

-- RFA-Mod: an Anarchy bot's card. Mp_player_list.rfa_stats_bot (set before this screen is pushed) is the bot's number; its name and
-- portrait are the loader's (rfa_anarchy_bot), its emblem the lobby's (rfa_anarchy_bot_badge), and its stats made up
-- from its number, the same each time.
function ui_mp_playerstats_rfa_bot(bot_index)
	Kicking_current_player = false
	Current_player_multi_handle = -1
	local name, portrait = "BOT", ""
	if rfa_anarchy_bot ~= nil then
		name, portrait = rfa_anarchy_bot(bot_index)
	end
	Vdo_base_object:new("stat_gamertag"):set_text(name)
	if portrait ~= nil and portrait ~= "" then
		Vdo_base_object:new("portrait"):set_image(portrait)
	end
	if rfa_anarchy_bot_badge ~= nil then
		rfa_anarchy_bot_badge(Stat_badge.handle, bot_index)
	end
	local function made_up(a, b, range)
		return (bot_index * a + b) % range
	end
	Vdo_base_object:new("stat_salvage_num"):set_text(add_commas_to_int(1000 + made_up(37, 11, 90) * 250))
	local weapons = {"ui_icon_wpn_hammer", "ui_icon_wpn_plasma_rifle", "ui_icon_wpn_nano", "ui_icon_wpn_pistol"}
	Vdo_base_object:new("fav_weapon_map"):set_image(weapons[made_up(1, 0, 4) + 1])
	Vdo_mini_stat:new("mini_rescues"):set_data("MENU_REVIVALS", add_commas_to_int(made_up(7, 3, 40)))
	Vdo_mini_stat:new("mini_spree"):set_data("MENU_TOTAL_KILLS", add_commas_to_int(200 + made_up(53, 17, 800)))
	Vdo_mini_stat:new("mini_melee"):set_data("MENU_MELEE_KILLS", add_commas_to_int(10 + made_up(13, 5, 90)))
	Vdo_mini_stat:new("creeper_label"):set_data("MENU_CREEPER", add_commas_to_int(made_up(31, 7, 300)))
	Vdo_mini_stat:new("grunt_label"):set_data("MENU_GRUNT", add_commas_to_int(made_up(29, 13, 400)))
	Vdo_mini_stat:new("wraith_label"):set_data("MENU_WRAITH", add_commas_to_int(made_up(11, 2, 120)))
	Vdo_mini_stat:new("heavy_label"):set_data("MENU_HEAVY", add_commas_to_int(made_up(5, 9, 60)))
	Vdo_mini_stat:new("tentacle_label"):set_data("MENU_TENTACLE", add_commas_to_int(made_up(3, 1, 20)))
	Vdo_mini_stat:new("monolith_label"):set_data("MENU_MONOLITH", add_commas_to_int(made_up(2, 1, 10)))
	Vdo_base_object:new("fav_campaign_val"):set_text("ANARCHY")
	Stat_options_list:set_visible(false)
	ui_mp_playerstats_rfa_anarchy_card(200 + made_up(53, 17, 800))
	if rfa_anarchy_bot_level ~= nil then
		ui_mp_playerstats_rfa_show_level(rfa_anarchy_bot_level(bot_index))	-- (its made-up level and XP)
	end
end

-- RFA-Mod: in Anarchy the card shows only the player's kills (of players and bots): the game's stats are Infestation's
-- (salvage, revives, alien kills), so they're hidden, with the alien kills tab, and the salvage figure shows the kills.
-- (the player's own: his Anarchy career, rfa_mods.ini; another player's: his in the match; a bot's: made up)
function ui_mp_playerstats_rfa_is_anarchy()
	return rfa_anarchy ~= nil and rfa_anarchy() == 1
end

function ui_mp_playerstats_rfa_anarchy_card(kills)
	if not ui_mp_playerstats_rfa_is_anarchy() then
		return
	end
	local hidden = {"salvage_icon_1", "mini_rescues", "mini_spree", "mini_melee", "fav_weapon_map", "stat_fav_weapon",
		"fav_backdrop", "fav_backdrop_1", "fav_backdrop_1_1", "fav_campaign", "fav_campaign_val", "kills_grp",
		"tab_label_1", "tab_label_2", "tab_button", "tab_arrow"}
	for i, name in ipairs(hidden) do
		local object = vint_object_find(name)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "visible", false)
		end
	end
	local info = vint_object_find("stat_info_group")
	if info ~= nil and info ~= 0 then
		vint_set_property(info, "visible", true)
	end
	Page = PAGE_STATS
	if kills == nil or kills < 0 then
		kills = 0
	end
	Vdo_base_object:new("stat_salvage_label"):set_text("PLAYER KILLS")
	Vdo_base_object:new("stat_salvage_num"):set_text(add_commas_to_int(kills))
end

-- RFA-Mod: an XP bar in text, 30 segments: the part done blue, the rest grey (a text's colour markup; no brackets).
local function ui_mp_playerstats_rfa_xp_bar(into, need)
	local done = 0
	if need ~= nil and need > 0 then
		done = into * 30 / need
		done = done - done % 1
	end
	if done > 30 then
		done = 30
	elseif done < 0 then
		done = 0
	end
	local text = "[color:#3C8CFF]"
	for i = 1, 30 do
		if i == done + 1 then
			text = text .. "[color:#505050]"
		end
		text = text .. "|"
	end
	return text .. "[color:#FFFFFF]"
end

-- RFA-Mod: the player's own card in Anarchy: his level (rfa_anarchy_progress) and an XP bar to the next, where the
-- favourite campaign's label and value were (hidden in Anarchy), and the level as the number by the card's emblem.
function ui_mp_playerstats_rfa_level(name)
	if name == nil or rfa_anarchy_progress == nil or rfa_anarchy_is_me == nil or not rfa_anarchy_is_me(name) then
		return
	end
	local level, into, need = rfa_anarchy_progress()
	ui_mp_playerstats_rfa_show_level(level, into, need)
	if Stat_badge ~= 0 and Stat_badge ~= nil and Stat_badge.handle ~= nil then
		local badge_level = vint_object_find("badge_level", Stat_badge.handle)
		if badge_level ~= nil and badge_level ~= 0 then
			vint_set_property(badge_level, "text_tag", "" .. level)
			Stat_badge.player_level = 1000000	-- (its own update only ever raises the number)
		end
	end
end

-- RFA-Mod: a level and an XP bar on the card (Anarchy: the player's, or a bot's made-up one).
function ui_mp_playerstats_rfa_show_level(level, into, need)
	local label = vint_object_find("fav_campaign")
	if label ~= nil and label ~= 0 then
		vint_set_property(label, "text_tag", "LEVEL " .. level)
		vint_set_property(label, "visible", true)
	end
	local value = vint_object_find("fav_campaign_val")
	if value ~= nil and value ~= 0 then
		vint_set_property(value, "text_tag", ui_mp_playerstats_rfa_xp_bar(into, need) .. "  " .. add_commas_to_int(into) .. " / " .. add_commas_to_int(need) .. " XP")
		vint_set_property(value, "visible", true)
	end
end

function ui_mp_playerstats_cleanup()
	rf4_popup_close()
	
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	Stat_badge:object_destroy()
	Current_player_multi_handle = -1
	
	thread_kill(Mp_stats_muted_monitor_thread_handle)
	Mp_stats_muted_monitor_thread_handle = INVALID_THREAD_HANDLE
end

function ui_mp_playerstats_finishclose()
	rf4_pop_ui()
	
	-- Prevent inputs while we pop
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
end

function ui_mp_playerstats_dummy_button()
	-- This function doesn't actually do anything....just called to block inputs
end

function ui_mp_playerstats_set_back_highlight( set_highlight )
	local hint_text = Vdo_base_object:new("hint_text")
	if set_highlight then
		play_ui_sound( "INT_TOGGLE_UD" )
		hint_text:set_alpha(1.0)
		hint_text:set_color(COLOR_HIGHLIGHT_TEXT.R, COLOR_HIGHLIGHT_TEXT.G, COLOR_HIGHLIGHT_TEXT.B)
	else
		hint_text:set_alpha(0.33)
		hint_text:set_color(COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
	end
end

function set_stat_options(select_mute_option, select_kicking_id)

	local selected_option_index = 1
	
	if Stat_options_list.list_data ~= nil then
		selected_option_index = Stat_options_list:get_selection()
	end

	local stat_options = {}
	
	if not mp_is_syslink() or is_pc() then
		-- Only show a gamercard option if we're online and not in syslink
		--stat_options[1] = Mp_stats_options_data.gamer_card
		stat_options = Mp_stats_default_data
	end
	
	if not select_kicking_id then
		if multi_is_same_player(multi_get_local_player_multi_game_handle(), Current_player_multi_handle) ~= true then
			if multi_is_connected(Current_player_multi_handle) then
				if multi_is_player_muted(Current_player_multi_handle) then
					--stat_options[#stat_options + 1] = Mp_stats_options_data.unmute_player
					Muted = true
					--debug_print("vint","CODE MUTE FIRST")
				else
					--stat_options[#stat_options + 1] = Mp_stats_options_data.mute_player
					Muted = false
					--debug_print("vint","CODE UMUTE")
				end
				
				--[[if select_mute_option then
					--selected_option_index = #stat_options
				end]]
				
				if mp_is_host() then
					if not Kicking_current_player then
						--stat_options[#stat_options + 1] = Mp_stats_options_data.kick_player
						if Muted then
							if not mp_is_syslink() or is_pc() then
								stat_options = Mp_stats_kick_unmute_data_server
							else
								stat_options = Mp_stats_kick_unmute_syslink_data_server
							end
						else
							if not mp_is_syslink() or is_pc() then
								stat_options = Mp_stats_kick_mute_data_server
							else
								stat_options = Mp_stats_kick_mute_syslink_data_server
							end
						end
					end
				else
					if Muted then
						if not mp_is_syslink() or is_pc() then
							stat_options = Mp_stats_kick_unmute_data_client
						else
							stat_options = Mp_stats_kick_unmute_syslink_data_client
						end
					else
						if not mp_is_syslink() or is_pc() then
							stat_options = Mp_stats_kick_mute_data_client
						else
							stat_options = Mp_stats_kick_mute_syslink_data_client
						end
					end
				end
			end
		end
	end

	if #stat_options > 0 then
		Stat_options_list:set_visible(true)
		Stat_options_list:draw_items(stat_options, selected_option_index, 250, 5)
		
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:remove_all()
			
			local hint_text = Vdo_base_object:new("hint_text")
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_playerstats_mouse_click", 50, hint_text.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_playerstats_mouse_move", 50, hint_text.handle)

			local stat_back_button = Vdo_hint_button:new("stat_back_button")
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_playerstats_mouse_click", 50, stat_back_button.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_playerstats_mouse_move", 50, stat_back_button.handle)
		
			local stat_back_key = Vdo_base_object:new("stat_back_key")
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_playerstats_mouse_click", 50, stat_back_key.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_playerstats_mouse_move", 50, stat_back_key.handle)

			local rb_icon = Vdo_base_object:new("tab_button")
			Mouse_input_tracker:add_mouse_input("mouse_click", "ui_mp_playerstats_mouse_click", 50, rb_icon.handle)
			Mouse_input_tracker:add_mouse_input("mouse_move", "ui_mp_playerstats_mouse_move", 50, rb_icon.handle)
			
			Stat_options_list:add_mouse_input("ui_mp_playerstats", Mouse_input_tracker)
			Mouse_input_tracker:subscribe(true)
		end
	else
		Stat_options_list:set_visible(false)
	end
end

function ui_mp_playerstats_button_a(event, acceleration)
	if not Stat_options_list:get_visible() then
		return
	end
	
	play_ui_sound( "INT_SELECT" )
	local selected_id = Stat_options_list:get_selection()
	if mp_is_syslink() and not is_pc() then
		selected_id = selected_id + 1
	end
	if selected_id == STATS_GAMERCARD_ID then
		multi_player_show_gamercard(Current_player_multi_handle)
	
	elseif selected_id == STATS_MUTE_ID and Muted == false then
		multi_mute_player(Current_player_multi_handle, true)
		set_stat_options(true)
		--Muted = true
		--debug_print("vint","MUTE NOW")
	elseif selected_id == STATS_UNMUTE_ID and Muted == true then
		multi_mute_player(Current_player_multi_handle, false)
		set_stat_options(true)
		--Muted = false
		--debug_print("vint","UNMUTED")
	elseif selected_id == STATS_KICK_ID then
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(false)
		end
		
		local kick_message = rf4_mp_player_stats_get_kick_message()
		rf4_popup_create(kick_message, "kick_player_confirm", {"MENU_ACCEPT", "MENU_CANCEL"}, 2)
	end
end

function ui_mp_playerstats_button_b(event, acceleration)
	-- Nuke all button subscriptions
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	play_ui_sound( "INT_BACK" )
	Finish_animation:play()
end

function ui_mp_playerstats_nav_up(event, acceleration)
	if not Stat_options_list:get_visible() then
		return
	end

	-- Move highlight up
	Stat_options_list:move_cursor(-1)
end

function ui_mp_playerstats_nav_down(event, acceleration)
	if not Stat_options_list:get_visible() then
		return
	end

	-- Move highlight down
	Stat_options_list:move_cursor(1)
end

function ui_mp_playerstats_mouse_click(event, target_handle)
	-- Exit early if the cursor is above nothing
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- Check if the cursor is on the close tab
	local hint_text = Vdo_base_object:new("hint_text")
	if target_handle == hint_text.handle then
		ui_mp_playerstats_button_b(event, 0)
		return
	end
	
	-- Check if the cursor is above the back button
	local stat_back_button = Vdo_hint_button:new("stat_back_button")
	if target_handle == stat_back_button.handle then
		ui_mp_playerstats_button_b(true)
		return
	end

	-- Check if the cursor is above the back button
	local stat_back_key = Vdo_base_object:new("stat_back_key")
	if target_handle == stat_back_key.handle then
		ui_mp_playerstats_button_b(true)
		return
	end

	-- Check if the cursor is on the RB icon
	local rb_icon = Vdo_base_object:new("tab_button")
	if target_handle == rb_icon.handle then
		ui_mp_playerstats_rb()
		return
	end
	
	-- Don't handle the options list if it isn't visible
	if not Stat_options_list:get_visible() then
		return
	end
	
	local new_index = Stat_options_list:get_button_index(target_handle)
	if new_index ~= 0 then
		Stat_options_list:set_selection(new_index)
		Stat_options_list:move_cursor(0, true)
		ui_mp_playerstats_button_a(event, 0)
	end
end

function ui_mp_playerstats_mouse_move(event, target_handle)
	local rb_icon = Vdo_base_object:new("tab_button")
	rb_icon:set_alpha(0.8)
	ui_mp_playerstats_set_back_highlight(false)
	
	-- Exit early if the cursor is above nothing
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- Check if the cursor is above the close tab
	local hint_text = Vdo_base_object:new("hint_text")
	if target_handle == hint_text.handle then
		ui_mp_playerstats_set_back_highlight(true)
		return
	end
	
	-- Check if the cursor is above the back button
	local stat_back_button = Vdo_hint_button:new("stat_back_button")
	if target_handle == stat_back_button.handle then
		ui_mp_playerstats_set_back_highlight(true)
		return
	end

	-- Check if the cursor is above the back button
	local stat_back_key = Vdo_base_object:new("stat_back_key")
	if target_handle == stat_back_key.handle then
		ui_mp_playerstats_set_back_highlight(true)
		return
	end

	-- Check if the cursor is on the RB icon
	if target_handle == rb_icon.handle then
		play_ui_sound( "INT_TOGGLE_UD" )
		rb_icon:set_alpha(1)
		return
	end
	
	-- Don't handle the options list if it isn't visible
	if not Stat_options_list:get_visible() then
		return
	end

	local new_index = Stat_options_list:get_button_index(target_handle)
	if new_index ~= 0 then
		Stat_options_list:set_selection(new_index)
		Stat_options_list:move_cursor(0, true)
	end
end

function ui_mp_playerstats_populate(player_multi_handle, player_name_val, player_portrait, salvage, rescues, fav_map, most_used_wpn, total_kills, melee_kills, creepers, grunts, wraiths, heavies, tentacles, monoliths)
	Kicking_current_player = false
	
	Current_player_multi_handle = player_multi_handle
	Stat_badge:auto_update_badge(player_multi_handle)
	
	local player_name_label = Vdo_base_object:new("stat_gamertag")
	player_name_label:set_text(player_name_val)
	
	local player_portrait_bitmap = Vdo_base_object:new("portrait")
	player_portrait_bitmap:set_image(player_portrait)

	local salvage_label = Vdo_base_object:new("stat_salvage_num")
	salvage_label:set_text( add_commas_to_int(salvage) )
	
	local fav_weapon_map = Vdo_base_object:new("fav_weapon_map")
	if most_used_wpn == "" then
		most_used_wpn = "ui_icon_wpn_hammer" -- We'll show the hammer by default
	end
	fav_weapon_map:set_image(most_used_wpn)
	
	local mini_rescues = Vdo_mini_stat:new("mini_rescues")
	mini_rescues:set_data("MENU_REVIVALS", add_commas_to_int(rescues))
	
	local mini_spree = Vdo_mini_stat:new("mini_spree")
	mini_spree:set_data("MENU_TOTAL_KILLS", add_commas_to_int(total_kills))

	local mini_melee = Vdo_mini_stat:new("mini_melee")
	mini_melee:set_data("MENU_MELEE_KILLS", add_commas_to_int(melee_kills))
	
	local mini_creeper = Vdo_mini_stat:new("creeper_label")
	mini_creeper:set_data("MENU_CREEPER", add_commas_to_int(creepers))
	
	--local mini_big_creeper = Vdo_mini_stat:new("big_creeper_label")
	--mini_big_creeper:set_data("MENU_CREEPER_BIG", big_creepers)
	
	local mini_grunt = Vdo_mini_stat:new("grunt_label")
	mini_grunt:set_data("MENU_GRUNT", add_commas_to_int(grunts))
	
	local mini_wraith = Vdo_mini_stat:new("wraith_label")
	mini_wraith:set_data("MENU_WRAITH", add_commas_to_int(wraiths))
	
	local mini_heavy = Vdo_mini_stat:new("heavy_label")
	mini_heavy:set_data("MENU_HEAVY", add_commas_to_int(heavies))
	
	local mini_tentacle = Vdo_mini_stat:new("tentacle_label")
	if tentacles == nil then
		tentacles = 0
	end
	mini_tentacle:set_data("MENU_TENTACLE", add_commas_to_int(tentacles))
	
	local mini_monolith = Vdo_mini_stat:new("monolith_label")
	if monoliths == nil then
		monoliths = 0
	end
	mini_monolith:set_data("MENU_MONOLITH", add_commas_to_int(monoliths))

	local fav_map_val = Vdo_base_object:new("fav_campaign_val")
	if fav_map == "" then
		fav_map = "MENU_NONE_PLAYED" -- Show "none" if they don't have one
	end
	fav_map_val:set_text(fav_map)
	
	set_stat_options()

	-- RFA-Mod: Anarchy's card (player kills only)
	if ui_mp_playerstats_rfa_is_anarchy() then
		local kills = -1
		if rfa_anarchy_player_kills ~= nil then
			kills = rfa_anarchy_player_kills(player_name_val)
		end
		ui_mp_playerstats_rfa_anarchy_card(kills)
		ui_mp_playerstats_rfa_level(player_name_val)
	end
end

function kick_player_confirm(return_value)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(true)
	end

	if return_value == 1 then
		multi_kick_player(Current_player_multi_handle)
		Kicking_current_player = true
		set_stat_options(false, true)
	end
end

function ui_mp_playerstats_rb( event, acceleration )
	if ui_mp_playerstats_rfa_is_anarchy() then
		return	-- RFA-Mod: no alien kills page in Anarchy
	end
	local stat_grp = Vdo_base_object:new("stat_info_group")
	local kills_grp = Vdo_base_object:new("kills_grp")
	local tab_label_1 = Vdo_base_object:new("tab_label_1")
	local tab_label_2 = Vdo_base_object:new("tab_label_2")
	
	if Page == PAGE_STATS then
		Page = PAGE_KILLS
		stat_grp:set_visible(false)
		kills_grp:set_visible(true)
		tab_label_1:set_color( 230, 230, 230 )
		tab_label_2:set_color( 80, 80, 80 )
	else
		Page = PAGE_STATS
		stat_grp:set_visible(true)
		kills_grp:set_visible(false)
		tab_label_1:set_color( 80, 80, 80 )
		tab_label_2:set_color( 230, 230, 230 )
	end

	play_ui_sound( "INT_TOGGLE_UD" )
end

function ui_mp_playerstats_monitor_mute_status_thread()

	while true do
		if Muted and multi_is_player_muted(Current_player_multi_handle) == false then
			set_stat_options()
			Muted = false
		elseif Muted == false and multi_is_player_muted(Current_player_multi_handle) then
			set_stat_options()
			Muted = true
		end
		delay(.5)
	end

end