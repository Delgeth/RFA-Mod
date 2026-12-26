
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
	ui_mp_playerstats_rfa_vote_keeper_start()	-- RFA-Mod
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
		name, portrait = rfa_anarchy_bot(bot_index, true)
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
		local level, into, need = rfa_anarchy_bot_level(bot_index)
		ui_mp_playerstats_rfa_show_level(level, into, need)	-- (its made-up level and XP)
		ui_mp_playerstats_rfa_bot_extras(bot_index, level)
	end
end

-- RFA-Mod: a bot's made-up Anarchy stats, in keeping with its level (the same each time its card opens, new each time
-- the game starts, as its level): its kills (about 25 a level), deaths (a K/D from 0.5 to 2), camos (the level camos it's
-- reached and some bought) and its next level camo.
function ui_mp_playerstats_rfa_bot_extras(bot_index, level)
	local function made_up(a, b, range)
		return (bot_index * a + level * b) % range
	end
	local kills = level * 25 + made_up(41, 17, 25 + level * 10)
	local kd = 50 + made_up(19, 7, 151)	-- (hundredths)
	local deaths = floor(kills * 100 / kd + 0.5)
	local owned, total = 0, 0
	local career = _GetAnyGlobalSilent("rfa_anarchy_career")
	local level_owned, level_total = 0, 0
	if career ~= nil then
		local k, d, o, t, lo, lt = career()
		total = t or 0
		level_total = lt or 0
	end
	local level_camo = _GetAnyGlobalSilent("rfa_anarchy_level_camo")
	if level_camo ~= nil then
		for l = 1, level do
			local name = level_camo(l)
			if name ~= nil and name ~= "" then
				level_owned = level_owned + 1
			end
		end
	end
	local sold = total - level_total
	if sold > 0 then
		owned = level_owned + made_up(13, 3, sold + 1)
	else
		owned = level_owned
	end
	ui_mp_playerstats_rfa_extras_show(kills, deaths, owned, total, level)
end

-- RFA-Mod: the next level camo after "level": its name, level and number ("", 0, 0: none left).
function ui_mp_playerstats_rfa_next_camo(level)
	local level_camo = _GetAnyGlobalSilent("rfa_anarchy_level_camo")
	if level_camo ~= nil then
		for l = level + 1, 100 do
			local name, number = level_camo(l)
			if name ~= nil and name ~= "" then
				return name, l, number or 0
			end
		end
	end
	return "", 0, 0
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
	if name == nil then
		return
	end
	Rfa_card_name = name
	-- (another player's: his stats as he sent them, the loader's rfa_anarchy_player_stats; the player's own as ever)
	local stats = _GetAnyGlobalSilent("rfa_anarchy_player_stats")
	local is_me = rfa_anarchy_is_me ~= nil and rfa_anarchy_is_me(name)
	if not is_me then
		if stats == nil then
			return
		end
		local known, level, into, need, kills, deaths, owned, total, next_name, next_level, next_camo = stats(name)
		if not known then
			return
		end
		ui_mp_playerstats_rfa_show_level(level, into, need)
		ui_mp_playerstats_rfa_extras_show(kills, deaths, owned, total, level)
		ui_mp_playerstats_rfa_badge_level(level)
		return
	end
	if rfa_anarchy_progress == nil then
		return
	end
	local level, into, need = rfa_anarchy_progress()
	ui_mp_playerstats_rfa_show_level(level, into, need)
	ui_mp_playerstats_rfa_extras(level)
	ui_mp_playerstats_rfa_badge_level(level)
end

-- RFA-Mod: the level as the number by the card's emblem.
function ui_mp_playerstats_rfa_badge_level(level)
	if Stat_badge ~= 0 and Stat_badge ~= nil and Stat_badge.handle ~= nil then
		local badge_level = vint_object_find("badge_level", Stat_badge.handle)
		if badge_level ~= nil and badge_level ~= 0 then
			vint_set_property(badge_level, "text_tag", "" .. level)
			Stat_badge.player_level = 1000000	-- (its own update only ever raises the number)
		end
	end
end

-- RFA-Mod: a level and an XP bar on the card (Anarchy: the player's, or a bot's made-up one).
-- (bottom right: LEVEL 11, the XP figures under it, small, and the bar under them, each on its own line)
RFA_LEVEL_Y = 190
function ui_mp_playerstats_rfa_show_level(level, into, need)
	local label = vint_object_find("fav_campaign")
	if label ~= nil and label ~= 0 then
		vint_set_property(label, "text_tag", "LEVEL " .. level)
		vint_set_property(label, "anchor", RFA_BAR_RIGHT, RFA_LEVEL_Y)
		Vdo_base_object:new_base(label):set_color(220, 220, 220)
		vint_set_property(label, "visible", true)
	end
	local value = vint_object_find("fav_campaign_val")
	if value ~= nil and value ~= 0 then
		vint_set_property(value, "text_tag", add_commas_to_int(into) .. " / " .. add_commas_to_int(need) .. " XP")
		vint_set_property(value, "anchor", RFA_BAR_RIGHT, RFA_LEVEL_Y + 23)
		vint_set_property(value, "text_scale", 0.5, 0.5)
		vint_set_property(value, "visible", true)
	end
	ui_mp_playerstats_rfa_bar(into, need)
end

-- RFA-Mod: the XP bar, solid: two copies of the card's plain square (ui_hud_square: 1 x 1, its scale its size) in the
-- stats group, under the XP figures (right-aligned at RFA_BAR_RIGHT): a dark track and the blue part done over it.
RFA_BAR_RIGHT = 388
RFA_BAR_W = 180
RFA_BAR_Y = 240
RFA_BAR_H = 6
Rfa_bar_track = false
Rfa_bar_fill = false
function ui_mp_playerstats_rfa_bar_piece(group, r, g, b, depth)
	local piece = vint_object_clone(vint_object_find("stat_background"), group)
	vint_set_property(piece, "auto_offset", "nw")
	vint_set_property(piece, "anchor", RFA_BAR_RIGHT - RFA_BAR_W, RFA_BAR_Y)
	vint_set_property(piece, "scale", RFA_BAR_W, RFA_BAR_H)
	vint_set_property(piece, "tint", r, g, b)
	vint_set_property(piece, "alpha", 1)
	vint_set_property(piece, "depth", depth)
	vint_set_property(piece, "visible", true)
	return piece
end
function ui_mp_playerstats_rfa_bar(into, need)
	local group = vint_object_find("stat_info_group")
	if group == nil or group == 0 then
		return
	end
	if Rfa_bar_track == false then
		Rfa_bar_track = ui_mp_playerstats_rfa_bar_piece(group, 50, 50, 50, -2)
		Rfa_bar_fill = ui_mp_playerstats_rfa_bar_piece(group, 60, 140, 255, -3)
	end
	local part = 0
	if need ~= nil and need > 0 then
		part = into / need
	end
	if part > 1 then
		part = 1
	elseif part < 0 then
		part = 0
	end
	vint_set_property(Rfa_bar_fill, "visible", part > 0)
	vint_set_property(Rfa_bar_fill, "scale", RFA_BAR_W * part, RFA_BAR_H)
end

-- RFA-Mod: "1.50" (no string library): a K/D to two places.
function ui_mp_playerstats_rfa_ratio(kills, deaths)
	if deaths < 1 then
		deaths = 1
	end
	if kills < 0 then
		kills = 0
	end
	local hundredths = floor(kills * 100 / deaths + 0.5)
	local whole = floor(hundredths / 100)
	local part = hundredths - whole * 100
	if part < 10 then
		return whole .. ".0" .. part
	end
	return whole .. "." .. part
end

-- RFA-Mod: the player's own Anarchy card, the rest of it (the loader's rfa_anarchy_career, _level_camo, _camo_swatch):
-- the stats rows (Infestation's, hidden in Anarchy) as DEATHS, K/D and CAMOS (those owned, of all), and
-- the favourite weapon's corner as the next level camo: its name (NEXT CAMO: CHROME (LV 30)) and its swatch (the
-- pattern itself; the loader's rfa_anarchy_camo_swatch).
Rfa_preview_camo = 0
Rfa_preview_thread = INVALID_THREAD_HANDLE
RFA_PREVIEW_WEAPON = 2	-- (the assault rifle)
RFA_PREVIEW_SCALE = 0.6	-- (the 128 x 128 swatch, where the 105 x 105 weapon icon was at 0.7)
function ui_mp_playerstats_rfa_extras(level)
	local career = _GetAnyGlobalSilent("rfa_anarchy_career")
	if career == nil then
		return
	end
	local kills, deaths, owned, total = career()
	ui_mp_playerstats_rfa_extras_show(kills, deaths, owned, total, level)
end

-- RFA-Mod: those stats on the card (the player's own, or another's as he sent them).
RFA_CAMO_TEXT_Y = 64	-- (the next camo block, top right: NEXT CAMO UNLOCK, its name and level under it, then its swatch)
RFA_CAMO_SWATCH_X = 344	-- (the swatch's middle: 128 x 128 at RFA_PREVIEW_SCALE)
RFA_CAMO_SWATCH_Y = 140
Rfa_camo_line = false	-- (the second line, a copy of the first: kept, not found by name)
Rfa_camo_title = false
-- (level: his level, for the next unlock after it: the loader's rfa_next_unlock, a level camo or a reticle)
Rfa_preview_level = 0
function ui_mp_playerstats_rfa_extras_show(kills, deaths, owned, total, level)
	Vdo_base_object:new("stat_salvage_num"):set_text(add_commas_to_int(kills))	-- (his career's player kills)
	local rows = {
		{"mini_rescues", "DEATHS", add_commas_to_int(deaths)},
		{"mini_spree", "K/D", ui_mp_playerstats_rfa_ratio(kills, deaths)},
		{"mini_melee", "CAMOS", owned .. " / " .. total},
	}
	for i, row in ipairs(rows) do
		local stat = Vdo_mini_stat:new(row[1])
		if stat.handle ~= nil and stat.handle ~= 0 then
			stat:set_data(row[2], row[3])
			stat:set_visible(true)
		end
	end
	local title = "UNLOCKS"
	local text = "EVERYTHING UNLOCKED"
	local camo = 0	-- (1: a next unlock to show)
	local next_unlock = _GetAnyGlobalSilent("rfa_next_unlock")
	if next_unlock ~= nil then
		local name, at = next_unlock(level or 1, 0)
		if name ~= nil and name ~= "" then
			title = "NEXT UNLOCK"
			text = name .. "  -  LEVEL " .. at
			camo = 1
		end
	end
	Rfa_preview_level = level or 1
	for i, name in ipairs({"stat_fav_weapon"}) do	-- (the gun grids behind the old weapon icon stay hidden: cleaner)
		local object = vint_object_find(name)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "visible", true)
		end
	end
	if Rfa_camo_title == false then
		Rfa_camo_title = Vdo_base_object:new("stat_fav_weapon")
		Rfa_camo_line = Vdo_base_object:clone(Rfa_camo_title.handle)
		Rfa_camo_title:set_anchor(RFA_BAR_RIGHT - 3, RFA_CAMO_TEXT_Y)
		Rfa_camo_line:set_anchor(RFA_BAR_RIGHT - 3, RFA_CAMO_TEXT_Y + 22)
		Rfa_camo_title:set_color(150, 150, 150)
		Rfa_camo_line:set_color(230, 230, 230)
	end
	Rfa_camo_title:set_text(title)
	Rfa_camo_line:set_text(text)
	Rfa_camo_line:set_visible(true)
	Rfa_preview_camo = camo
	local picture = Vdo_base_object:new("fav_weapon_map")
	picture:set_anchor(RFA_CAMO_SWATCH_X, RFA_CAMO_SWATCH_Y)
	picture:set_visible(false)
	if camo > 0 and Rfa_preview_thread == INVALID_THREAD_HANDLE then
		picture:set_scale(RFA_PREVIEW_SCALE, RFA_PREVIEW_SCALE)
		Rfa_preview_thread = thread_new("ui_mp_playerstats_rfa_preview_spin")
	end
end

-- RFA-Mod: the next camo's swatch (an animated one's frames in turn; a wait by frames when the clock's stopped: delay
-- waits on the frame time alone).
function ui_mp_playerstats_rfa_preview_spin()
	local picture = Vdo_base_object:new("fav_weapon_map")
	local frame = 0
	local shown = ""
	while true do
		local wait = 0.25
		local unlock_name, at, name, frames, frame_ms = rfa_next_unlock(Rfa_preview_level, frame)	-- (with its padlock: not his yet)
		if name ~= nil and name ~= "" then
			if name ~= shown then
				picture:set_image(name)
				shown = name
			end
			picture:set_visible(true)
		else
			picture:set_visible(false)
		end
		if frames ~= nil and frames > 0 then
			frame = frame + 1
			if frame_ms ~= nil and frame_ms > 0 then
				wait = frame_ms / 1000
			end
		end
		local waited = 0
		repeat
			thread_yield()
			local dt = get_frame_time()
			if dt == nil or dt <= 0 then
				dt = 1 / 60
			end
			waited = waited + dt
		until waited >= wait
	end
end

function ui_mp_playerstats_cleanup()
	rf4_popup_close()
	ui_mp_playerstats_rfa_vote_keeper_stop()	-- RFA-Mod
	
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	Stat_badge:object_destroy()
	Current_player_multi_handle = -1
	
	thread_kill(Mp_stats_muted_monitor_thread_handle)
	Mp_stats_muted_monitor_thread_handle = INVALID_THREAD_HANDLE
	if Rfa_preview_thread ~= INVALID_THREAD_HANDLE then	-- RFA-Mod
		thread_kill(Rfa_preview_thread)
		Rfa_preview_thread = INVALID_THREAD_HANDLE
	end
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

	-- RFA-Mod: the player's own Anarchy card: RESET PROGRESS after the profile's line (asks first: YES / NO)
	Rfa_reset_option = 0
	if ui_mp_playerstats_rfa_is_anarchy() and _GetAnyGlobalSilent("rfa_anarchy_reset_progress") ~= nil
		and multi_is_same_player(multi_get_local_player_multi_game_handle(), Current_player_multi_handle) == true then
		local with_reset = {}
		for i, option in ipairs(stat_options) do
			with_reset[i] = option
		end
		with_reset[#with_reset + 1] = "RESET PROGRESS"
		Rfa_reset_option = #with_reset
		stat_options = with_reset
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
	if Rfa_reset_option > 0 and selected_id == Rfa_reset_option then	-- RFA-Mod: RESET PROGRESS, once he's sure
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:subscribe(false)
		end
		rf4_popup_create("ARE YOU SURE? This resets your Anarchy level to 1 and takes away every camo and reticle you've unlocked or bought. Your salvage, kills and deaths stay. It can't be undone here.",
			"ui_mp_playerstats_rfa_reset_confirm", {"YES", "NO"}, 2)
		return
	end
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

-- RFA-Mod: RESET PROGRESS answered: YES (1) resets it (the loader's rfa_anarchy_reset_progress) and the card shows it.
Rfa_reset_option = 0
Rfa_card_name = false	-- (the card's player, for showing it again)
function ui_mp_playerstats_rfa_reset_confirm(return_value)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(true)
	end
	if return_value ~= 1 then
		return
	end
	rfa_anarchy_reset_progress()
	play_ui_sound("INT_SELECT")
	if Rfa_card_name ~= false then
		ui_mp_playerstats_rfa_level(Rfa_card_name)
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

-- RFA-Mod: the lobby's map vote keeps counting while this screen is open from the lobby (the lobby's script is
-- unloaded meanwhile): the loader's vote is kept up from here (the host's countdown and the votes put in the lobby's data, a
-- joiner's read), and when the host's countdown reaches 0 this screen closes so the lobby starts the match. (Frames
-- counted, not delay(): the clock can stand still.)
Rfa_vote_keeper = false
function ui_mp_playerstats_rfa_vote_keeper_start()
	if _GetAnyGlobalSilent("rfa_anarchy_vote_state") == nil then	-- (the lobby itself is unloaded while this screen shows; in a match there's no round)
		return
	end
	Rfa_vote_keeper = thread_new("ui_mp_playerstats_rfa_vote_keeper")
end
function ui_mp_playerstats_rfa_vote_keeper()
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
			ui_mp_playerstats_button_b(true)
			return
		end
	end
end
function ui_mp_playerstats_rfa_vote_keeper_stop()
	if Rfa_vote_keeper ~= false then
		thread_kill(Rfa_vote_keeper)
		Rfa_vote_keeper = false
	end
end
