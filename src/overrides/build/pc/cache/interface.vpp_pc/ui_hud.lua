-- Override of ui_hud.lua from <game>\build\pc\cache\interface.vpp_pc (the HUD, in every mode).
-- rfa_loader.dll gives the game this file instead of its own copy.
--
-- Adds custom reticles (CUSTOMIZATION's RETICLES screen; the loader's rfa_reticle): the crosshair
-- the game draws, or one of RFA-Mod's styles, its pictures from camos\reticles (tools\camos\make_reticles.py), in
-- the colour chosen (red on an enemy as ever). Every line we added or changed is marked [RFA]; everything else is
-- the game's original script. Only the [RFA] lines are this project's (GNU GPL version 3 or later, see LICENSE); the
-- rest belongs to the game's owners. To compare with the original, extract it with the editor.
-- Also unlock popups: what a level reached mid-match unlocked, shown as the game shows an achievement's progress.

---------------
-- Constants --
---------------
--GPS Arrow Directions
local GPS_LEFT 					= -1
local GPS_NONE 					= 0
local GPS_RIGHT 					= 1

-- Trigger IDs
local AMMO_TRIGGER_PRIMARY		= 1
local AMMO_TRIGGER_SECONDARY	= 2

-- Ammo area status
local AMMO_AREA_STATUS_HIDDEN			= 0
local AMMO_AREA_STATUS_ONE_ICON		= 1
local AMMO_AREA_STATUS_AMMO_COUNT	= 2
local AMMO_AREA_STATUS_TWO_ICONS		= 3

local AMMO_COUNT_INFINITE		= -1

--health max angle
local HEALTH_ANGLE_ZERO					= 2.36
local HEALTH_ANGLE_MAX					= 7.07
local HEALTH_ANGLE_BASE_PLAYER_MAX 	= 5.5

-- Target handle for ENEMY health
local INVALID_TARGET_HANDLE = UINT_MAX	-- 0xffffffff in decimal

-- Weapon radial states
local WEAPON_RADIAL_STATE_HIDDEN 	= 0	-- Not shown
local WEAPON_RADIAL_STATE_VISIBLE	= 1	-- Visible but not usable (for highlighting)
local WEAPON_RADIAL_STATE_ACTIVE		= 2	-- Fully active

-- Reticule states
local RETICULE_STATE_HIDE				= -1
local RETICULE_STATE_NO_TARGET		= 0
local RETICULE_STATE_FRIENDLY			= 1
local RETICULE_STATE_ENEMY				= 2

-- Magnet gun states
local MAGNET_TARGET_NO_GUN				= 1
local MAGNET_TARGET_INVALID			= 2
local MAGNET_TARGET_FIRST				= 3
local MAGNET_TARGET_SECOND				= 4

-- Reload message states
local RELOAD_MESSAGE_NONE				= 0
local RELOAD_MESSAGE_RELOAD			= 1
local RELOAD_MESSAGE_DETONATE			= 2
local RELOAD_MESSAGE_CANCEL_MAGNET	= 3
local RELOAD_MESSAGE_CANCEL_CHARGE	= 4

local WEAPON_RELOAD_WARNING_PCT		= 0.4

-- Reticule meter flash states
local FLASH_TYPE_NONE					= 0
local FLASH_TYPE_WEAPON_RELOAD		= 1
local FLASH_TYPE_NANO_BERSERK			= 2
local FLASH_TYPE_NANO_RECHARGE		= 3

local HEALTH_DMG_TICK = 0.1

-- Upgrade display types
local DISPLAY_AUDIO_LOG						= 0
local DISPLAY_UPGRADE_REMIND_TIER		= 1
local DISPLAY_UPGRADE_REMIND_SALVAGE	= 2

local WPN_METER_MIN_ANGLE				= 17
local WPN_METER_MAX_ANGLE				= 68

-------------
-- Globals --
-------------

local Wpn_radial_infos = {}

local Current_nano_slot = 0
local Nano_pct = -1
local Nano_fade_out_anim_played = false

local Nano_icon

local Health_pct = 0
local Health_dmg_init = true
local Health_dmg_tick_multiplier = 5

local Last_target_name = "player"
local Vehicle_shields_bg_up = false

local Weapon_bar_target_name = "player"
local Weapon_ammo_target_name = "player"

local Weapon_radial_state = WEAPON_RADIAL_STATE_HIDDEN
local Showing_nano = false

local Wpn_slot_last = INVALID_WEAPON_INVENTORY_SLOT

local Nano_slot_last = INVALID_NANO_INVENTORY_SLOT

local Crosshair_x_default = -1
local Crosshair_y_default = -1

local Update_count = 0
local Update_clones = {}

local Weapon_selector_grp, Weapon_selector
local Subtitles

local Nanoforge_selector
local Health_minimap
local Compass
local Magoo

local Nanoforge_closed = true
local Weapons_closed = true

local Salvage = {}

local Lockon_orig
local Lockon_clones = {}

local Achievement_lines

local Raildriver
local Raildriver_zoomed = false
local Rg_circle_anim_is_playing = false
local Main_HUD

local Update_lines

local GPS_arrow_grp
local GPS_arrow
local GPS_arrow_anim

local Health_outline
local Health_bg

local Radio
local Radio_name = ""

local Upgrade_received_grp
local Upg_rec_width_min = 285

local Boss_icon_copy
local Boss_health_grp
local Boss_pct = -1
local Boss_icons = nil
local Boss_health_data = {
	percent = 0.01,
	visible = false,
	delayed_health_time = 1,
}

local Enemy_health_grp
local Enemy_health_data = {
	percent = 0.01,
	visible = false,
	delayed_health_time = 1,
}

local Magnet_gun_reticule
local	Magnet_gun_anim

local Countdown

local Low_health

local Non_subtitles

local Pc_chat

local Reticule_data = {
	crosshairs = {},
	dot = {},
	friendly = {},
	hit_anim = {},
	normal_grp = {},
	reticule_grp = {},
	reticule_ladder = {},
	reload_message = {},
	reload_button = {},
	reload_fade_anim = {},

	magnet_dot = {},
	mg_crosshair_grp = {},
}

local Raildriver_data = {
	circle1 = {},
	circle2 = {},
	circle3 = {},
	circle_anim_in = {},
	circle_anim_out = {},
	dot = {},
	friendly = {},
	pointer = {},
}

local Ammo_meter_data = {
	meter_bg = {},
	meter_blink_anim = {},
	meter_fill = {},
	meter_fill_bg = {},
	meter_grp = {},
	meter_marks = {},
	meter_mask = {},
}

local Nano_meter_data = {
	meter_bg = {},
	meter_blink_anim = {},
	meter_fill = {},
	meter_fill_bg = {},
	meter_grp = {},
	meter_marks = {},
	meter_mask = {},

	icon_bg = {},
	icon_img = {},
	icon_pulse_anim = {},
	icon_fade_out_anim = {},
	icon_alpha_twn_1 = {},
	icon_bg_alpha_twn_1 = {},
}

local Ammo_values_data = {
	ammo_area_clip_text = {},
	ammo_area_grp = {},
	ammo_area_horz_grp = {},
	ammo_area_mag_infinite = {},
	ammo_area_mag_pool_text = {},
	ammo_area_nomag_infinite = {},
	ammo_area_nomag_pool_text = {},
	ammo_area_on_foot = {},
	wpn_ammo_value = {},
	ammo_player_wpn_icon = {},

	low_ammo_anim = {},
}

local Health_data = {
	health_fill = {},
	health_dmg = {},
	health_bg = {},
	health_value = {},
	health_fill_alpha = {},
	health_dmg_anim = {},
	health_dmg_tween = {},
	walker_prompt = {},

	-- shield grp objects
	veh_grp = {},
	veh_sh_main = {},
}

local MP_health_grp

local MP_vint_objs = {
	[2] = {},
	[3] = {},
	[4] = {},
}

local MP_health_data = {
	[1] = {
		group = 0,
		text = 0,
		lives = -1,
	},
	[2] = {
		obj = 0,
		name = "",
		icon = "",
		health = 1,
		revive_sec = -1,
	},
	[3] = {
			obj = 0,
		name = "",
		icon = "",
		health = 1,
		revive_sec = -1,
	},
	[4] = {
		obj = 0,
		name = "",
		icon = "",
		health = 1,
		revive_sec = -1,
	},
}

local MP_repair_meter_vdos = {
	meter_fill = {},
	meter_grp = {},
}

---------------
-- Functions --
---------------

function ui_hud_init()
	-- Find common objects
	Weapon_selector_grp = Vdo_base_object:new("weapon_selector_grp")
	Weapon_selector = Vdo_hud_wpn_selector:new("weapon_selector")
	Nanoforge_selector = Vdo_hud_nano_selector:new("nanoforge_selector")
	Health_minimap = Vdo_base_object:new("health_minimap")
	Magoo = Vdo_magoo:new("magoo")
	Achievement_lines = Vdo_ach_updates:new("achievements")
	Update_lines = Vdo_status_lines:new("update_lines")
	Enemy_health_grp = Vdo_base_object:new("Enemy_health_grp")
	Radio = Vdo_base_object:new("radio")
	MP_health_grp = Vdo_base_object:new("mp_health_grp")
	Upgrade_received_grp = Vdo_base_object:new("upgrade_received_grp")
	Main_HUD = Vdo_base_object:new("main_hud")
	Magnet_gun_reticule = Vdo_base_object:new("magnet_gun_reticule")
	Magnet_gun_anim = Vdo_anim_object:new("magnet_gun_anim")
	Countdown = Vdo_countdown:new("ruin_countdown")
	Low_health = Vdo_hud_low_health:new("low_health")
	Health_outline = Vdo_base_object:new("health_outline")
	Health_bg = Vdo_base_object:new("health_bg")
	GPS_arrow_grp = Vdo_base_object:new("GPS_arrow_group")
	GPS_arrow = Vdo_base_object:new("GPS_arrow")
	GPS_arrow_anim = Vdo_anim_object:new("GPS_arrow_anim")
	GPS_arrow_grp:set_visible(false)
	Non_subtitles = Vdo_base_object:new("non_subtitles")

	-- Reticule objects
	for i = 1, 4 do
		Reticule_data.crosshairs[i] = Vdo_base_object:new("crosshair_" .. i)
	end
	Reticule_data.dot = Vdo_base_object:new("reticule_dot")
	Reticule_data.friendly = Vdo_base_object:new("reticule_friendly")
	Reticule_data.hit_anim = Vdo_anim_object:new("reticule_hit_anim")
	Reticule_data.normal_grp = Vdo_base_object:new("normal", Reticule_data.reticule_grp.handle)
	Reticule_data.reticule_grp = Vdo_base_object:new("reticule_grp")
	Reticule_data.reticule_ladder = Vdo_base_object:new("reticule_ladder", Reticule_data.reticule_grp.handle)
	Reticule_data.magnet_dot = Vdo_base_object:new("magnet_dot")
	Reticule_data.mg_crosshair_grp = Vdo_base_object:new("mg_crosshair_grp")
	Reticule_data.reload_message = Vdo_base_object:new("reload_message")
	Reticule_data.reload_key = Vdo_base_object:new("reload_key")
	Reticule_data.reload_button = Vdo_hint_button:new("reload_button")
	Reticule_data.reload_blink_anim = Vdo_anim_object:new("reload_blink_anim")
	Reticule_data.reload_fade_anim = Vdo_anim_object:new("reload_fade_anim")
	ui_hud_rfa_reticle_init() -- [RFA]

	-- Raildriver objects
	Raildriver = Vdo_hud_raildriver:new("raildriver")
	Raildriver_data.circle1 = Vdo_base_object:new("rg_circle", Raildriver.handle)
	Raildriver_data.circle2 = Vdo_base_object:new("rg_circle2", Raildriver.handle)
	Raildriver_data.circle3 = Vdo_base_object:new("rg_circle3", Raildriver.handle)
	Raildriver_data.circle_anim_in = Vdo_anim_object:new("rg_circle_anim_in", Raildriver.handle)
	Raildriver_data.circle_anim_out = Vdo_anim_object:new("rg_circle_anim_out", Raildriver.handle)
	Raildriver_data.dot = Vdo_base_object:new("rg_dot", Raildriver.handle)
	Raildriver_data.friendly = Vdo_base_object:new("rg_friendly", Raildriver.handle)
	Raildriver_data.pointer = Vdo_base_object:new("rg_pointer", Raildriver.handle)

	-- MP repair meter objects
	MP_repair_meter_vdos.meter_fill = Vdo_base_object:new("repair_meter_fill")
	MP_repair_meter_vdos.meter_grp = Vdo_base_object:new("repair_meter_group")

	-- Ammo meter objects
	Ammo_meter_data.meter_bg = Vdo_base_object:new("wpn_meter_bg")
	Ammo_meter_data.meter_blink_anim = Vdo_anim_object:new("meter_weapon_blink_anim")
	Ammo_meter_data.meter_fill = Vdo_base_object:new("wpn_meter_fill")
	Ammo_meter_data.meter_fill_bg = Vdo_base_object:new("wpn_meter_fill_bg")
	Ammo_meter_data.meter_grp = Vdo_base_object:new("meter_weapon")
	Ammo_meter_data.meter_marks = Vdo_base_object:new("wpn_meter_marks")
	Ammo_meter_data.meter_mask = Vdo_base_object:new("meter_mask")
	Ammo_meter_data.wpn_ammo_value = Vdo_base_object:new("wpn_ammo_value")

	-- Nano meter objects
	Nano_meter_data.meter_bg = Vdo_base_object:new("nano_meter_bg")
	Nano_meter_data.meter_blink_anim = Vdo_anim_object:new("meter_nanoforge_blink_anim")
	Nano_meter_data.meter_fill = Vdo_base_object:new("nano_meter_fill")
	Nano_meter_data.meter_fill_bg = Vdo_base_object:new("nano_meter_fill_bg")
	Nano_meter_data.meter_grp = Vdo_base_object:new("meter_nanoforge")
	Nano_meter_data.meter_marks = Vdo_base_object:new("nano_meter_marks")
	Nano_meter_data.meter_mask = Vdo_base_object:new("nano_meter_mask")
	Nano_meter_data.icon_img = Vdo_base_object:new("nano_icon")
	Nano_meter_data.icon_bg = Vdo_base_object:new("nano_icon_bg")
	Nano_meter_data.icon_pulse_anim = Vdo_anim_object:new("nano_icon_pulse_anim")
	Nano_meter_data.icon_fade_out_anim = Vdo_anim_object:new("nano_icon_fade_out_anim")
	Nano_meter_data.icon_alpha_twn_1 = Vdo_tween_object:new("nano_icon_alpha_twn_1", Nano_meter_data.icon_fade_out_anim.handle)
	Nano_meter_data.icon_bg_alpha_twn_1 = Vdo_tween_object:new("nano_icon_bg_alpha_twn_1", Nano_meter_data.icon_fade_out_anim.handle)
	Nano_meter_data.wait_message = Vdo_base_object:new("wait_message")
	Nano_meter_data.wait_anim = Vdo_anim_object:new("wait_message_anim")
	Nano_meter_data.full_anim = Vdo_anim_object:new("nano_meter_shine_anim")
	Nano_meter_data.nano_meter_shine = Vdo_base_object:new("nano_meter_shine")
	Nano_meter_data.nano_meter_outline = Vdo_base_object:new("nano_meter_outline")
	Nano_meter_data.nano_meter_outline_anim = Vdo_anim_object:new("nano_meter_outline_anim")
	Nano_meter_data.nano_meter_feed_anim = Vdo_anim_object:new("nano_meter_feed_anim")

	-- Ammo values area objects
	Ammo_values_data.ammo_area_clip_text = Vdo_base_object:new("ammo_area_clip_text")
	Ammo_values_data.ammo_area_grp = Vdo_base_object:new("ammo_area_grp")
	Ammo_values_data.ammo_area_horz_grp = Vdo_base_object:new("ammo_area_horz_grp")
	Ammo_values_data.ammo_area_mag_infinite = Vdo_base_object:new("ammo_area_infinite")
	Ammo_values_data.ammo_area_mag_pool_text = Vdo_base_object:new("ammo_area_pool_text")
	Ammo_values_data.ammo_area_nomag_infinite = Vdo_base_object:new("ammo_area_horz_infinite")
	Ammo_values_data.ammo_area_nomag_pool_text = Vdo_base_object:new("ammo_area_horz_pool_text")
	Ammo_values_data.ammo_area_on_foot = Vdo_base_object:new("ammo_area_on_foot")
	Ammo_values_data.ammo_player_wpn_icon = Vdo_base_object:new("ammo_player_wpn_icon")
	Ammo_values_data.low_ammo_anim = Vdo_anim_object:new("low_ammo_anim")
	Ammo_values_data.ammo_area_vehicle = Vdo_base_object:new("ammo_area_vehicle")
	Ammo_values_data.ammo_vehicle_wpn_icon_1 = Vdo_base_object:new("ammo_vehicle_wpn_icon_1")
	Ammo_values_data.ammo_vehicle_wpn_icon_2 = Vdo_base_object:new("ammo_vehicle_wpn_icon_2")
	Ammo_values_data.ammo_vehicle_infinite_1 = Vdo_base_object:new("ammo_vehicle_infinite_1")
	Ammo_values_data.ammo_vehicle_infinite_2 = Vdo_base_object:new("ammo_vehicle_infinite_2")

	--init the health values
	Health_data.health_fill = Vdo_base_object:new("health_fill")
	Health_data.health_dmg = Vdo_base_object:new("health_dmg")
	Health_data.health_bg = Vdo_base_object:new("health_bg")
	Health_data.health_value = Vdo_base_object:new("health_value")
	Health_data.health_fill_alpha = Vdo_anim_object:new( "health_fill_alpha" )
	Health_data.health_dmg_anim = Vdo_anim_object:new("health_dmg_anim")
	Health_data.health_dmg_tween = Vdo_tween_object:new("health_dmg_end_angle_twn")
	Health_data.veh_grp = Vdo_base_object:new("veh_grp")
	Health_data.veh_sh_main = Vdo_base_object:new("veh_sh_main")
	Health_data.walker_prompt = Vdo_base_object:new("walker_activate")

	local activate_button = get_button_name_for_action("veh_force_field_overcharge")
	local walker_prompt_button = Vdo_hint_button:new("walker_button")
	walker_prompt_button:set_button(activate_button)

	--reset health bar angles
	Health_data.health_fill:set_property("end_angle", HEALTH_ANGLE_MAX)
	Health_data.health_dmg:set_property("end_angle", HEALTH_ANGLE_MAX)

	--hide the reticule hint
	Reticule_data.reload_key:set_alpha(0)
	Reticule_data.reload_message:set_alpha(0)
	Reticule_data.reload_button:set_alpha(0)
	Reticule_data.reload_button:set_button("ui_xbox_x")

	-- hide the nano icon stuff near the reticule meter
	Nano_meter_data.icon_img:set_visible(false)
	Nano_meter_data.icon_bg:set_visible(false)

	-- hide low health on start up
	Low_health:set_visible(false)

	Nano_meter_data.nano_meter_shine:set_visible(false)

	-- init the Magnet Gun Reticule,  hide it, pause the animation
	Magnet_gun_reticule:set_visible(false)
	Magnet_gun_anim:pause()

	-- Alpha out the prompt
	local prompt_group = Vdo_base_object:new("prompt_grp")
	prompt_group:set_alpha(0.0)

	--hide rail driver
	Raildriver:set_visible(false)

	-- hide the MP repair meter
	MP_repair_meter_vdos.meter_grp:set_visible(false)

	--hide the MP_health_grp
	MP_health_grp:set_visible(false)

	-- create MP_players grp data
	for i = 2, 4 do
		MP_health_data[i].obj = Vdo_stat_teammate:new("player_" .. i)
	end

	MP_health_data[1].group = Vdo_base_object:new("mp_lives_group")
	MP_health_data[1].text = Vdo_base_object:new("mp_lives")

	MP_health_data[1].group:set_visible(false)

	ui_hud_mp_health_apply_update(MP_health_data)

	-- Alpha out enemy health
	Enemy_health_grp:set_alpha(0)

	-- hide the Boss Health meter grp
	local boss_health_grp = Vdo_base_object:new("Boss_health_grp")
	boss_health_grp:set_visible(false)

	Boss_icon_copy = Vdo_base_object:new("boss_icon_1")

	-- Alpha out the radio element
	Radio:set_alpha(0)

	--turn off the magoo
	Magoo:set_visible(false)

	-- Set up the salvage display
	Salvage.first_time = true
	Salvage.new_amount = 0
	Salvage.old_amount = 0
	Salvage.left = Vdo_base_object:new("salvage_left")
	Salvage.middle = Vdo_base_object:new("salvage_middle")
	Salvage.new = Vdo_base_object:new("salvage_new")
	Salvage.total = Vdo_base_object:new("salvage_total")
	Salvage.group = Vdo_base_object:new("salvage_group")
	Salvage.anim = Vdo_anim_object:new("salvage_new_anim")
	Salvage.tween = Vdo_tween_object:new("salvage_new_alpha_twn_2")
	Salvage.group_tween = Vdo_tween_object:new("salvage_group_alpha_twn_1")
	Salvage.anchor = Vdo_tween_object:new("salvage_new_anchor_twn_1")
	Salvage.done = true

	-- Initialize the subtitles
	Subtitles = Vdo_subtitle_line:new("subtitles")

	--turn off the reticule hit icon and pause the animation
	vint_set_property(vint_object_find("reticule_hit_anim"), "is_paused", true)
	vint_set_property(vint_object_find("reticule_hit"), "alpha", 0)
	vint_set_property(vint_object_find("reticule_hit_2"), "alpha", 0)

	--init the reticule_normal size that's used for reference
	local crosshair = Vdo_base_object:new("crosshair_3")
	local crosshair_x_default, crosshair_y_default = crosshair:get_anchor()
	Crosshair_x_default = crosshair_x_default
	Crosshair_y_default = crosshair_y_default

	--turn off the nanoforge selector
	Nanoforge_selector:set_visible(false)

	-- Store the original lockon object
	Lockon_orig = Vdo_hud_lock_on:new("lock_on")

	-- toggle the weapon radial OFF
	Weapon_radial_state = WEAPON_RADIAL_STATE_HIDDEN
	ui_hud_wpn_radial_close(false)

	-- toggle the nano radial OFF
	Showing_nano = false
	ui_hud_nanoforge_close(false)

	-- Reset alphas for stuff the disruption affects
	Health_minimap:set_alpha(1)
	Magoo:set_alpha(1)

	-- Alpha out the upgrade received group
	Upgrade_received_grp:set_alpha(0)

	-- Start the compass hidden
	Compass = Vdo_base_object:new("compass_group")
	Compass:set_visible(false)

	-- include the data subscriptions defining changes to hud values
	vint_dataitem_add_subscription("primary_weapon_hud", "update", "ui_hud_weapon_primary_update")
	vint_dataitem_add_subscription("secondary_weapon_hud", "update", "ui_hud_weapon_secondary_update")
	vint_dataitem_add_subscription("reticule_hud", "update", "ui_hud_reticule_update")
	vint_dataitem_add_subscription("railgun_reticule_hud", "update", "ui_hud_railgun_reticule_update")
	vint_datagroup_add_subscription("lockon_hud", "insert", "ui_hud_lockon_update")
	vint_datagroup_add_subscription("lockon_hud", "remove", "ui_hud_lockon_update")
	vint_datagroup_add_subscription("lockon_hud", "update", "ui_hud_lockon_update")
	vint_dataitem_add_subscription("health_hud", "update", "ui_hud_health_update")
	vint_dataitem_add_subscription("messages_hud", "update", "ui_hud_update_msg")
	vint_dataitem_add_subscription("actions_hud", "update", "ui_hud_prompt_update")
	vint_dataitem_add_subscription("weapon_radial_hud", "update", "ui_hud_wpn_radial_update")
	vint_dataitem_add_subscription("nano_radial_hud", "update", "ui_hud_nano_radial_update")
	vint_dataitem_add_subscription("salvage_hud", "update", "ui_hud_salvage_update")

	vint_dataitem_add_subscription("wrecking_crew_score", "update", "ui_hud_wrecking_crew_score_update")

	vint_dataitem_add_subscription("magoo_main_item", "update", "ui_hud_magoo_update")
	vint_datagroup_add_subscription("magoo_line_group", "insert", "ui_hud_magoo_line_update")
	vint_datagroup_add_subscription("magoo_line_group", "remove", "ui_hud_magoo_line_update")
	vint_datagroup_add_subscription("magoo_line_group", "update", "ui_hud_magoo_line_update")

	vint_dataitem_add_subscription("boss_health_hud", "update", "ui_hud_boss_health_update")
	vint_dataitem_add_subscription("target_health_hud", "update", "ui_hud_enemy_health_update")
	vint_dataitem_add_subscription("radio_hud", "update", "ui_hud_radio_update")
	vint_dataitem_add_subscription("achievement_hud", "update", "ui_hud_achievement_update")
	vint_dataitem_add_subscription("warning_hud", "update", "ui_hud_warning_update")
	vint_dataitem_add_subscription("gps_hud", "update", "ui_hud_gps_update")
	vint_dataitem_add_subscription("subtitle_hud", "update", "ui_hud_subtitle_update")
	vint_dataitem_add_subscription("countdown_hud", "update", "ui_hud_countdown_update")
	vint_dataitem_add_subscription("upgrade_hud", "update", "ui_hud_upgrade_update")

	-- MP-related
	vint_dataitem_add_subscription("mp_health_hud", "update", "ui_hud_mp_health_update")
	vint_dataitem_add_subscription("mp_repair_meter_hud", "update", "ui_hud_mp_repair_meter_update")

	vint_dataitem_add_subscription("hud_hide", "update", "ui_hud_hide_update")

	Nanoforge_selector:set_visible(false)
	Weapon_selector:set_visible(false)
	Salvage.group:set_visible( false )
	
	-- Set up the chat area for PC	
	Pc_chat = Vdo_text_chat:new("chat_group")

	if is_pc() then
		for i = 1, 3 do
			vint_dataitem_add_subscription("pc_chat_display_item_" .. i, "update", "ui_hud_chat_display_update_" .. i)
		end
		vint_dataitem_add_subscription("pc_chat_input_item", "update", "ui_hud_chat_input_update")
		vint_dataitem_add_subscription("pc_chat_visible_item", "update", "ui_hud_chat_visible_update")
	else
		Pc_chat:set_visible(false)
	end

end

function ui_hud_cleanup()
	for i, clone in pairs(Lockon_clones) do
		clone:object_destroy()
	end
	Lockon_clones = {}

	Achievement_lines:destroy_clones()
	Update_lines:destroy_clones()
	Magoo:cleanup()
end

-- Helper function to add zeroes to an integer
local function add_zeroes_to_count(count, zeroes_to_add)
	local text = "" .. count

	local power = 1
	for i = 1, zeroes_to_add do
		power = power * 10

		if count < power then
			text = "0" .. text
		end
	end

	return text
end

------------------------------------------------
-- WEAPON ACQUIRED (repurposed upgrade popup) --
------------------------------------------------

function ui_hud_upg_rec_setup(icon_name, title, text)
	local upg_rec_aspect_placer = Vdo_anim_object:new("upg_rec_aspect_placer")
	local upg_rec_anim = Vdo_anim_object:new("upg_rec_anim")
	local upg_rec_title = Vdo_base_object:new("upg_rec_title")
	local upg_rec_title_junk = Vdo_base_object:new("upg_rec_title_junk")
	local upg_rec_title_bg = Vdo_base_object:new("upg_rec_title_bg")
	local upg_rec_bg_mid = Vdo_base_object:new("upg_rec_bg_mid")
	local upg_rec_bg_right = Vdo_base_object:new("upg_rec_bg_right")
	local upg_rec_bg_grp = Vdo_base_object:new("upg_rec_bg_grp")
	local upg_rec_techno_tri = Vdo_base_object:new("upg_rec_techno_tri")
	local upg_rec_techno_text = Vdo_base_object:new("upg_rec_techno_text")
	local upg_rec_icon = Vdo_base_object:new("upg_rec_icon")
	local upg_rec_title = Vdo_base_object:new("upg_rec_title")
	local upg_rec_text = Vdo_base_object:new("upg_rec_text")

	upg_rec_icon:set_image(icon_name)
	upg_rec_title:set_text(title)
	upg_rec_text:set_text(text)

	Upgrade_received_grp:set_alpha(1)

	local upg_rec_title_w, upg_rec_title_h = upg_rec_title:get_screen_size()
	local upg_rec_title_x, upg_rec_title_y = upg_rec_title:get_anchor()
	local upg_rec_temp_w = upg_rec_title_w + upg_rec_title_x
	if upg_rec_temp_w < Upg_rec_width_min then
		upg_rec_temp_w = Upg_rec_width_min
	end

	local gap = 30

	upg_rec_title_junk:set_anchor(upg_rec_title_w + upg_rec_title_x + 2, 10)
	upg_rec_title_bg:set_screen_size(upg_rec_temp_w + 4, 36)
	upg_rec_bg_mid:set_screen_size(upg_rec_temp_w + gap, 80)
	upg_rec_bg_right:set_anchor(upg_rec_temp_w + gap, 0)
	upg_rec_techno_tri:set_anchor(upg_rec_temp_w + 15, 63.5)
	upg_rec_techno_text:set_anchor(upg_rec_temp_w + 12, 70)

	local upg_rec_bg_grp_w, upg_rec_bg_grp_h = upg_rec_bg_grp:get_screen_size()
	local half_width = upg_rec_bg_grp_w / 2

	upg_rec_aspect_placer:set_anchor( -half_width, 0)

	upg_rec_anim:play()
	
	play_ui_sound("INT_UPGRADE_AVAILABLE")
end


------------
-- HEALTH --
------------

function ui_hud_health_update(di_h, event_type)
	local visible, target_name, current_health_pct, current_health_max, current_shield_pct, shield_power_recharging, mp_player_downed, activate_string = vint_dataitem_get(di_h)

	-- if this is the first update after the doc inits, ignore, it's usually messes everything up
	if current_health_pct == 0 and Health_dmg_init == true then
		return
	end

	--use a temporary adjustment on the health so we can use the current max as the cap
	local adjusted_health = current_health_pct * current_health_max

	--check for infinity
	if current_health_pct < 0 then
		current_health_pct = 1
	end

	--check for infinity
	if current_health_max <= 0 then
		current_health_max = 1
	end

	-- low health
	if target_name == "player" and mp_player_downed then
		Low_health:set_visible(false)
	else
		Low_health:set_visible(true)
		Low_health:update(target_name, current_health_pct, current_shield_pct, current_health_max, visible, shield_power_recharging)
	end

	-- check for visibility (do this after updating low health)
	if not visible then
		-- Just hide the whole area
		Health_minimap:set_visible(false)
		return
	end

	Health_minimap:set_visible(true)


	local temp_health

	-- set the health amount
	temp_health = floor(current_health_pct * 100)

	-- Set the colors on the health bar itself
	local goodr, goodg, goodb = 250, 190, 80 -- Bright Yellow
	local midr, midg, midb = 255, 180, 0 -- Yellow
	local badr, badg, badb = 235, 0, 0 -- Red
	local vehr, vehg, vehb = 190, 190, 190 -- Vehicle gray
	local myr, myg, myb = 0, 0, 0

	if target_name == "player" then

		-- Calculate the bar pulsating
		if current_health_pct >= 0.5 then
			-- Kill health flash animation
			if Health_data.health_fill_alpha:is_playing() then
				Health_data.health_fill_alpha:stop()
			end

			Health_data.health_fill:set_alpha(1)
		else
			if not Health_data.health_fill_alpha:is_playing() then
				Health_data.health_fill_alpha:play()
			end
		end

	else
		if Health_data.health_fill_alpha:is_playing() then
			Health_data.health_fill_alpha:stop()
		end

		Health_data.health_fill:set_alpha(1)
	end

	-- vehicles use a grey color for health, representing their hull
	if target_name ~= "player" then
		if Vehicle_shields_bg_up == false then
			Vehicle_shields_bg_up = true
		end
		
		myr, myg, myb = vehr, vehg, vehb
		
	else
		if Vehicle_shields_bg_up == true then
			Vehicle_shields_bg_up = false
		end
		
		-- Calculate the health bar coloring
		if current_health_pct > 0.67 then
			myr = get_lerp_from_range(current_health_pct, 0.67, 1.00, midr, goodr)
			myg = get_lerp_from_range(current_health_pct, 0.67, 1.00, midg, goodg)
			myb = get_lerp_from_range(current_health_pct, 0.67, 1.00, midb, goodb)
		elseif current_health_pct > 0.33 then
			myr = get_lerp_from_range(current_health_pct, 0.33, 0.67, badr, midr)
			myg = get_lerp_from_range(current_health_pct, 0.33, 0.67, badg, midg)
			myb = get_lerp_from_range(current_health_pct, 0.33, 0.67, badb, midb)
		else
			myr, myg, myb = badr, badg, badb
		end
	end
	
	Health_data.health_fill:set_color( myr, myg, myb )	

	--what are the health ratios... use adjusted for the local test, but use the regular global for the old
	local angle_max = HEALTH_ANGLE_MAX

	if target_name == "player" then
		-- This lerp is intentionally over 100%
		angle_max = get_lerp(HEALTH_ANGLE_ZERO, HEALTH_ANGLE_BASE_PLAYER_MAX, current_health_max)
		if current_health_max == 1 then
			Health_outline:set_image("ui_hud_health_outline")
		elseif current_health_max >= 1.1 and current_health_max < 1.25 then
			Health_outline:set_image("ui_hud_health_outline2")
		elseif current_health_max >= 1.25 and current_health_max < 1.5 then
			Health_outline:set_image("ui_hud_health_outline3")
		elseif current_health_max >= 1.5 then
			Health_outline:set_image("ui_hud_health_outline4")
		end
		Health_bg:set_property("end_angle", angle_max)
	else
		Health_outline:set_image("ui_hud_health_outline4")
		Health_bg:set_image("ui_hud_health4")
		Health_bg:set_property("end_angle", HEALTH_ANGLE_MAX)
	end

	local health_ratio_new = get_lerp(HEALTH_ANGLE_ZERO, angle_max, current_health_pct)

	local old_health_pct = Health_data.health_fill:get_property("end_angle")

	--update the fill position
	Health_data.health_fill:set_property("end_angle", health_ratio_new)

	local health_text = add_zeroes_to_count(ceil(current_health_pct * 100), 2)

	Health_data.health_value:set_text(health_text)

	-- shield equation
	local shield_ratio = get_lerp(HEALTH_ANGLE_ZERO, HEALTH_ANGLE_MAX, current_shield_pct)

	-- turn on shields if we have some
	Health_data.veh_grp:set_visible(false)
	Health_data.walker_prompt:set_visible(false)
	if current_shield_pct >= 0 then
		Health_data.veh_grp:set_visible(true)
		Health_data.veh_sh_main:set_property("end_angle", shield_ratio)
		if shield_power_recharging and target_name == "Walker_Marauder_Heavy_2" then
			Health_data.veh_sh_main:set_color( 192, 36, 18 )--RED
		else
			Health_data.veh_sh_main:set_color( 40, 149, 209 )--BLUE
		end
	end
	if target_name == "Walker_Marauder_Heavy_2" and current_shield_pct == 1 then
		shield_ratio = get_lerp( HEALTH_ANGLE_ZERO, HEALTH_ANGLE_MAX, 1.0 )
		Health_data.veh_sh_main:set_property("end_angle", shield_ratio)
		Health_data.veh_sh_main:set_color( 80, 80, 80 )--DARK GREY
		Health_data.walker_prompt:set_visible(true)
		local activate_button = get_button_name_for_action("veh_force_field_overcharge")
		local walker_prompt_button = Vdo_hint_button:new("walker_button")
		walker_prompt_button:set_button(activate_button)
		
		if is_pc() then
			vint_set_property(vint_object_find("walker_text"), "text_tag", activate_string)
			local walker_prompt_button = Vdo_hint_button:new("walker_button")
			walker_prompt_button:set_visible(false)
			
			vint_set_property(vint_object_find("walker_text"), "anchor", -11, 37.7143)
		end
	end

	-- this is the same vehicle or the player, then show the anim
	-- but dont show if player entered/exited a vehicle in the last check
	if Last_target_name == target_name then

		if current_health_pct < Health_pct then
			-- if this is the first update, or coming out of a paused state, use the regular health amount
			if Health_dmg_init == true then
				Health_dmg_init = false
				Health_data.health_dmg:set_property("end_angle", health_ratio_new)
			end

			local health_dmg_delayed = Health_data.health_dmg:get_property("end_angle")
	--		local health_ratio_old = ((HEALTH_ANGLE_MAX - HEALTH_ANGLE_ZERO) * (Health_pct * current_health_max)  ) + HEALTH_ANGLE_ZERO

			-- each successive hit reduces the start time for the damage animation
			local health_dmg_start_time = HEALTH_DMG_TICK * Health_dmg_tick_multiplier

			Health_dmg_tick_multiplier = Health_dmg_tick_multiplier - 1
			if Health_dmg_tick_multiplier < 0 then
				Health_dmg_tick_multiplier = 5
			end

			Health_data.health_dmg_tween:set_property("start_time", health_dmg_start_time)
			Health_data.health_dmg_tween:set_property("start_value", health_dmg_delayed)
			Health_data.health_dmg_tween:set_property("end_value", health_ratio_new)
			Health_data.health_dmg_anim:play()
		else
			-- if the health is rising, set the dmg to be the same
			Health_data.health_dmg_tween:set_property("start_value", health_ratio_new)
			Health_data.health_dmg_tween:set_property("end_value", health_ratio_new)
			Health_data.health_dmg_anim:stop()

			Health_data.health_dmg:set_property("end_angle", health_ratio_new)
		end
	else
		-- if the player jumped into/out of a vehicle on this frame, make the damage bitmap match the original fill
		Health_data.health_dmg_anim:stop()
		Health_data.health_dmg:set_property("end_angle", health_ratio_new)
	end

	Last_target_name = target_name

	--store the new amount to the global table
	Health_pct = current_health_pct

	-- we've gone through this function at least once, so undo the init behavior
	Health_dmg_init = false
end

---------------------
-- Salvage Display --
---------------------

function ui_hud_salvage_update(di_h, event_type)
	local total_amount, new_amount = vint_dataitem_get(di_h)

	if total_amount == 0 or new_amount == 0 then
		return
	end

	--[[if Salvage.first_time == true then
		Salvage.first_time = false
		return
	end]]

	local amount_with_commas = add_commas_to_int( total_amount )
	local amount_with_other_stuff = "[format][scale:0.25][image:ui_hud_nano_stuff][/format] " .. amount_with_commas

	Salvage.group:set_visible( true )
	Salvage.total:set_text( amount_with_other_stuff )
	Salvage.new_amount = Salvage.old_amount + new_amount
	Salvage.new:set_text( "+"..Salvage.new_amount )
	Salvage.old_amount = Salvage.new_amount


	local total_w, total_h = Salvage.total:get_property( "screen_size" )
	local cap_x, cap_y = Salvage.left:get_property( "anchor" )
	local middle_w, middle_h = Salvage.middle:get_property( "screen_size" )

	Salvage.anchor:set_property( "end_value", -1 * total_w - 15, 15)
	local new_start = Salvage.tween:get_property("start_time")
	Salvage.tween:set_property("start_time", 1 + 1 )
	new_start = Salvage.group_tween:get_property("start_time")
	Salvage.group_tween:set_property("start_time", 3 + 1 )
	Salvage.tween:set_start_event( "ui_hud_salvage_done" )

	Salvage.middle:set_property( "scale", -1 * total_w, 25 )
	Salvage.left:set_property( "anchor", -1 * total_w, cap_y )

	if Salvage.done == true then
		Salvage.anim:play()
		Salvage.done = false
	end

end

function ui_hud_wrecking_crew_score_update(di_h, event_type)
	if rf4_wrecking_crew_is_initialized() then
		local score, high_score, message = vint_dataitem_get(di_h)
		Magoo:update_score(score, message, high_score)
	else
		Magoo:update_score(nil, nil, nil)
	end
end

function ui_hud_salvage_done(tween_h, event_name)
	-- remove this callback
	remove_tween_end_callback( vint_object_find(tween_h) )
	Salvage.done = true
	--reset the new amount tally
	Salvage.new_amount = 0
	Salvage.old_amount = 0
end

--------------------------------
-- WEAPON AND NANOFORGE AREAS --
--------------------------------

-- Helper function for determining whether we have a special no-blink weapon
local function weapon_should_blink(total_ammo, weapon_name, percent)
	if weapon_name == "nanoforge" then
		if percent < 1 then
			return true
		end
	end

	if total_ammo == 0 then
		-- Always blink when there's zero ammo
		return true
	end

	-- Don't blink for special weapons
	if weapon_name == "charge_placer" or weapon_name == "magnet_gun" then
		return false
	end

	-- Check percentage
	return percent < WEAPON_RELOAD_WARNING_PCT
end

-- Helper for all trigger and shoulder weapon updates
local function update_weapon_bar(weapon_name, weapon_icon, target_name, bar_visible, bar_pct, bar_is_red, total_ammo, clip_size, clip_ammo, reload_message_type, flash_type, trigger_id)
	if Last_target_name ~= target_name then
		Nano_pct = -1
	end
	local meter_grp
	local meter_fill
	local meter_mask
	local meter_fill_bg
	local meter_marks
	local meter_bg
	local meter_blink_anim
	local icon_img
	local icon_bg
	local fill_color_normal = {255, 255, 255}
	local fill_color_red = {230, 10, 10}

	-- if we moved from vehicle to player or vice versa, stop the blinking anims and reset the reload message
	if target_name ~= Weapon_bar_target_name then
		-- reset weapon meter
		Ammo_meter_data.meter_blink_anim:stop()
		Ammo_meter_data.meter_fill:set_alpha(0.67)
		Ammo_meter_data.meter_marks:set_alpha(0.7)

		Nano_meter_data.meter_blink_anim:stop()
		Nano_meter_data.meter_fill:set_alpha(0.67)
		Nano_meter_data.meter_marks:set_alpha(0.7)

		-- reset reload message
		Reticule_data.reload_key:set_alpha(0)
		Reticule_data.reload_button:set_alpha(0)
		Reticule_data.reload_message:set_alpha(0)
		Reticule_data.reload_blink_anim:stop()
		Reticule_data.reload_fade_anim:stop()

		-- Handle the ammo area, too
		Ammo_values_data.low_ammo_anim:stop()
		Ammo_values_data.ammo_area_on_foot:set_alpha(1)
	end

	-- store the target name just so we can turn off anims
	Weapon_bar_target_name = target_name

	-- Assign meter objects based on the trigger ID
	------------------------------------------------

	if trigger_id == AMMO_TRIGGER_PRIMARY then
		meter_grp = Ammo_meter_data.meter_grp
		meter_fill = Ammo_meter_data.meter_fill
		meter_mask = Ammo_meter_data.meter_mask
		meter_fill_bg = Ammo_meter_data.meter_fill_bg
		meter_marks = Ammo_meter_data.meter_marks
		meter_bg = Ammo_meter_data.meter_bg
		meter_blink_anim = Ammo_meter_data.meter_blink_anim

	elseif trigger_id == AMMO_TRIGGER_SECONDARY then
		-- Special funtimes for the secondary meter
		meter_grp = Nano_meter_data.meter_grp
		meter_fill = Nano_meter_data.meter_fill
		meter_mask = Nano_meter_data.meter_mask
		meter_fill_bg = Nano_meter_data.meter_fill_bg
		meter_marks = Nano_meter_data.meter_marks
		meter_bg = Nano_meter_data.meter_bg
		meter_blink_anim = Nano_meter_data.meter_blink_anim
		if weapon_name == "nanoforge" then
			fill_color_normal = {55, 175, 225}
		else
			fill_color_normal = {255, 255, 255}
		end
	end

	-- Meter calculations
	---------------------

	-- set meter visibility
	meter_grp:set_visible(bar_visible)

	if bar_visible then
		meter_fill:set_color( unpack(fill_color_normal) )

		local new_rotation = get_lerp(WPN_METER_MIN_ANGLE, WPN_METER_MAX_ANGLE, 1 - bar_pct) * DEG_TO_RAD

		meter_mask:set_property("rotation", new_rotation)

		if bar_is_red then
			meter_fill:set_color( unpack(fill_color_red) )
			meter_marks:set_visible(false)
		else
			meter_marks:set_visible(true)
		end

		local bar_should_blink = weapon_should_blink(total_ammo, weapon_name, bar_pct)

		if bar_should_blink then
			if meter_blink_anim:is_playing() == false then
				meter_blink_anim:play()
			end
		else
			if meter_blink_anim:is_playing() == true then
				meter_blink_anim:stop()
			end
			meter_fill:set_alpha(0.67)
			meter_marks:set_alpha(0.7)
		end

		if trigger_id == AMMO_TRIGGER_PRIMARY then
			Ammo_meter_data.wpn_ammo_value:set_visible(false)
			meter_fill:set_visible(true)
			meter_marks:set_visible(true)
			-- The small number is either the clip size, or a percentage if there's no clip
			if clip_size > 0 then
				local clip_text = add_zeroes_to_count(clip_ammo, 1)
				Ammo_meter_data.wpn_ammo_value:set_text( clip_text )
			else
				local pct_text = add_zeroes_to_count(ceil(bar_pct*100), 2)
				if total_ammo > 0 or total_ammo == -1 then
					Ammo_meter_data.wpn_ammo_value:set_text(pct_text)
				else
					meter_fill:set_visible(false)
					meter_marks:set_visible(false)
					Ammo_meter_data.wpn_ammo_value:set_visible(false)
				end
			end

		-- set the left meter
		elseif trigger_id == AMMO_TRIGGER_SECONDARY then

			-- if this is a vehicle, hide the nanoforge icon and bg
			if weapon_name ~= "nanoforge" then
				meter_marks:set_visible(true)

				Nano_meter_data.icon_img:set_visible(false)
				Nano_meter_data.icon_bg:set_visible(false)

			else
				-- safety check for Nano_pct
				if bar_pct == 0 and Nano_pct == -1 then
					return
				end

				meter_marks:set_visible(false)

				Nano_meter_data.icon_img:set_image(weapon_icon)

				if bar_pct == 1 then
					meter_grp:set_alpha(1)
					Nano_meter_data.icon_img:set_alpha(0)
					Nano_meter_data.icon_bg:set_alpha(0)
					--hide the wait message
					Nano_meter_data.wait_message:set_visible(false)
					Nano_meter_data.wait_anim:stop()
					if Nano_pct ~= -1 and Nano_pct < 1 then
						Nano_meter_data.nano_meter_shine:set_visible(true)
						Nano_meter_data.full_anim:play()
						Nano_meter_data.nano_meter_outline_anim:play()
					end
				else
					meter_grp:set_alpha(1)
					Nano_meter_data.icon_img:set_visible(true)
					Nano_meter_data.icon_bg:set_visible(true)

					if Nano_pct == 1 then
						Nano_meter_data.icon_bg:set_alpha(0.33)
						Nano_meter_data.icon_pulse_anim:play()
						--todo: fix pulse anim showing up on quick use powers
					end

					if Nano_pct > 0 and bar_pct == 0 then
						Nano_meter_data.icon_img:set_visible(true)
						Nano_meter_data.icon_bg:set_visible(true)
					end

					if bar_is_red then
						if Nano_pct == 1 then
							-- this is for an instant power
							Nano_fade_out_anim_played = true
							Nano_meter_data.icon_alpha_twn_1:set_property("start_time", 2)
							Nano_meter_data.icon_bg_alpha_twn_1:set_property("start_time", 2)
							Nano_meter_data.icon_pulse_anim:stop()
							Nano_meter_data.icon_fade_out_anim:play()

						elseif Nano_pct == 0 and bar_pct > 0 then
							-- this is after a cool down
							Nano_fade_out_anim_played = true
							Nano_meter_data.icon_alpha_twn_1:set_property("start_time", 0)
							Nano_meter_data.icon_bg_alpha_twn_1:set_property("start_time", 0)
							Nano_meter_data.icon_pulse_anim:stop()
							Nano_meter_data.icon_fade_out_anim:play()
						end

						if not Nano_fade_out_anim_played then
							-- this is for coming out of pause
							Nano_meter_data.icon_img:set_visible(false)
							Nano_meter_data.icon_bg:set_visible(false)
						end

						if flash_type == FLASH_TYPE_NANO_RECHARGE then
							--54; 175; 255
							--Nano_meter_data.nano_meter_outline:set_color(54,175,255)
							Nano_meter_data.nano_meter_feed_anim:play()
						end
					end
				end

				if flash_type == FLASH_TYPE_NANO_BERSERK then
					Nano_meter_data.nano_meter_shine:set_visible(true)
					Nano_meter_data.full_anim:play()
					--Nano_meter_data.nano_meter_outline:set_color(230,230,230)
					Nano_meter_data.nano_meter_outline_anim:play()
				end
			end
				Nano_pct = bar_pct
			end

	end

	-- Handle the reload message
	----------------------------

	if trigger_id == AMMO_TRIGGER_PRIMARY then

		if not bar_visible or reload_message_type == RELOAD_MESSAGE_NONE then
			-- Make sure we're killing the message
			Reticule_data.reload_blink_anim:stop()

			-- We check the button because the message can blink, so its alpha is unreliable
			if Reticule_data.reload_button:get_alpha() > 0 then
				if Reticule_data.reload_fade_anim:is_playing() == false then
					if is_pc() then
						local reticule_message_anchor_tween = Vdo_anim_object:new("reticule_message_anchor_twn_1")
						-- Set the message position for the animations since it may have been repositioned below
						if Reticule_data.reload_button:get_visible() == false then
							local reload_key_w = Reticule_data.reload_key:get_screen_size()
							reticule_message_anchor_tween:set_property("start_value", 64 + reload_key_w, 40)
							reticule_message_anchor_tween:set_property("end_value", 64 + reload_key_w, 50)
						else
							reticule_message_anchor_tween:set_property("start_value", 87, 40)
							reticule_message_anchor_tween:set_property("end_value", 87, 50)
						end
					end

					Reticule_data.reload_fade_anim:play()
				end
			end
		else

			-- Set up the message to display
			Reticule_data.reload_message:set_alpha(0.67)
			Reticule_data.reload_button:set_alpha(1)
			Reticule_data.reload_message:set_anchor(87,40)
			Reticule_data.reload_button:set_anchor(64,28)
			Reticule_data.reload_fade_anim:stop()

			if reload_message_type == RELOAD_MESSAGE_RELOAD then
				Reticule_data.reload_message:set_text("MENU_RELOAD_UC")
				--Reticule_data.reload_blink_anim:play()
			elseif reload_message_type == RELOAD_MESSAGE_DETONATE then
				Reticule_data.reload_message:set_text("MENU_DETONATE")
				Reticule_data.reload_blink_anim:stop()
			elseif reload_message_type == RELOAD_MESSAGE_CANCEL_MAGNET then
				Reticule_data.reload_message:set_text("MENU_CANCEL_UC")
				Reticule_data.reload_blink_anim:stop()
			elseif reload_message_type == RELOAD_MESSAGE_CANCEL_CHARGE then
				Reticule_data.reload_message:set_text("MENU_CANCEL_UC")
				Reticule_data.reload_blink_anim:stop()
			end

			if is_pc() then
				if not pc_is_active_input_gamepad() then
					-- Set the reload message and position it based on the reload key if input was from kb/m
					vint_dataresponder_request("reload_msg_populate", "ui_hud_populate_reload_message")

					Reticule_data.reload_key:set_visible(true)
					Reticule_data.reload_button:set_visible(false)

					local reload_key_w = Reticule_data.reload_key:get_screen_size()
					Reticule_data.reload_key:set_alpha(0.67)
					Reticule_data.reload_key:set_anchor(64, 40)
					Reticule_data.reload_message:set_anchor(64 + reload_key_w, 40)
				else
					Reticule_data.reload_button:set_button("ui_xbox_x", true)
					Reticule_data.reload_key:set_visible(false)
					Reticule_data.reload_button:set_visible(true)
				end
			end
		end
	end
end

function update_weapon_ammo_area(weapon_name, weapon_icon, target_name, bar_is_red, ammo_status, total_ammo, clip_size, clip_ammo, trigger_id)

	-- magnet gun hack so we just show the infinite symbol
	if weapon_name == "magnet_gun" then
		clip_size = -1
	end

	-- if we moved from vehicle to player or vice versa, stop the blinking anims
	if target_name ~= Weapon_ammo_target_name then
		Ammo_values_data.low_ammo_anim:stop()
		Ammo_values_data.ammo_area_on_foot:set_alpha(1)
		Weapon_ammo_target_name = target_name
	end

	local ammo_area_pool_text, ammo_area_infinite

	if trigger_id == AMMO_TRIGGER_PRIMARY then
		-- Only change the ammo status and displayed numbers on the primary weapon
	if ammo_status == AMMO_AREA_STATUS_ONE_ICON then
		-- Show the one-icon area, but don't show the numbers
		Ammo_values_data.ammo_area_on_foot:set_visible(true)
		Ammo_values_data.ammo_area_vehicle:set_visible(false)

		Ammo_values_data.ammo_area_grp:set_visible(false)
		Ammo_values_data.ammo_area_horz_grp:set_visible(true)

		Ammo_values_data.ammo_area_nomag_pool_text:set_visible(false)
		Ammo_values_data.ammo_area_nomag_infinite:set_visible(true)

		Ammo_values_data.low_ammo_anim:stop()

	elseif ammo_status == AMMO_AREA_STATUS_AMMO_COUNT then
		Ammo_values_data.ammo_area_on_foot:set_visible(true)
		Ammo_values_data.ammo_area_vehicle:set_visible(false)

		local ammo_clip_ratio = clip_ammo / clip_size

		if clip_size > 0 then
			-- We have both a magazine and a reserve
			Ammo_values_data.ammo_area_grp:set_visible(true)
			Ammo_values_data.ammo_area_horz_grp:set_visible(false)

			-- Clip size should always have two digits
			local clip_text = add_zeroes_to_count(clip_ammo, 1)

			Ammo_values_data.ammo_area_clip_text:set_text(clip_text)

			-- Target the text and infinite sign to be the magazine version
			ammo_area_pool_text = Ammo_values_data.ammo_area_mag_pool_text
			ammo_area_infinite = Ammo_values_data.ammo_area_mag_infinite

			-- blink the area if the ammo clip is low
			-- NOTE: also takes care of the case where there's no ammo (which means there's no clip ammo)
			-- total_ammo, clip_size, clip_ammo

			local ammo_should_blink = weapon_should_blink(total_ammo, weapon_name, ammo_clip_ratio)

			if ammo_should_blink then
				if Ammo_values_data.low_ammo_anim:is_playing() == false then
					Ammo_values_data.low_ammo_anim:play()
				end
			else
				if Ammo_values_data.low_ammo_anim:is_playing() == true then
					Ammo_values_data.low_ammo_anim:stop()
				end

				Ammo_values_data.ammo_area_on_foot:set_alpha(1)
			end

		else
			-- We just have a reserve
			Ammo_values_data.ammo_area_grp:set_visible(false)
			Ammo_values_data.ammo_area_horz_grp:set_visible(true)

			-- Target the text and infinite sign to be the no-magazine version
			ammo_area_pool_text = Ammo_values_data.ammo_area_nomag_pool_text
			ammo_area_infinite = Ammo_values_data.ammo_area_nomag_infinite

			-- Blink the pool if we have no ammo
			if total_ammo == 0 then
				if Ammo_values_data.low_ammo_anim:is_playing() == false then
					Ammo_values_data.low_ammo_anim:play()
				end
			else
				if Ammo_values_data.low_ammo_anim:is_playing() == true then
					Ammo_values_data.low_ammo_anim:stop()
				end

				Ammo_values_data.ammo_area_on_foot:set_alpha(1)
			end

		end

		-- begin populating the ammo
		if total_ammo == AMMO_COUNT_INFINITE then
			ammo_area_infinite:set_visible(true)
			ammo_area_pool_text:set_visible(false)
		else
			ammo_area_infinite:set_visible(false)
			ammo_area_pool_text:set_visible(true)

			-- Pool size should always have three digits
			local pool_ammo = total_ammo - clip_ammo
			local pool_text = add_zeroes_to_count(pool_ammo, 2)

			ammo_area_pool_text:set_text(pool_text)
		end

		elseif ammo_status == AMMO_AREA_STATUS_TWO_ICONS then
			Ammo_values_data.ammo_area_on_foot:set_visible(false)
			Ammo_values_data.ammo_area_vehicle:set_visible(true)

		else
			Ammo_values_data.ammo_area_on_foot:set_visible(false)
			Ammo_values_data.ammo_area_vehicle:set_visible(false)
		end

		-- Update the raildriver display
		Raildriver:set_ammo(clip_ammo, total_ammo)
	end

		-- Check for when we need to turn the ammo red
		local ammo_is_red = false
	if bar_is_red then
		-- Always red if bar is red
		ammo_is_red = true
	elseif clip_size > 0 then
		-- Ammo is red when we're down to our last clip
		if total_ammo ~= AMMO_COUNT_INFINITE and total_ammo <= clip_size then
			ammo_is_red = true
		end
	else
		-- Ammo is red when we have less than triple digits
		if total_ammo < 100 and total_ammo ~= AMMO_COUNT_INFINITE then
			ammo_is_red = true
		end
	end

	local red = {192, 36, 18}
	local dark_red = {80, 0, 0}
	local white = {230, 230, 230}
	local grey = {80, 80, 80}

	-- Set the icon and coloring
	if trigger_id == AMMO_TRIGGER_PRIMARY then
		Ammo_values_data.ammo_player_wpn_icon:set_image(weapon_icon)
		Ammo_values_data.ammo_vehicle_wpn_icon_1:set_image(weapon_icon)
		if ammo_is_red then
			Ammo_values_data.ammo_area_on_foot:set_color( unpack(red) )
			Ammo_values_data.ammo_player_wpn_icon:set_color( unpack(red) )
			Ammo_values_data.ammo_vehicle_wpn_icon_1:set_color( unpack(red) )
			Ammo_values_data.ammo_vehicle_infinite_1:set_color( unpack(dark_red) )
		else
			Ammo_values_data.ammo_area_on_foot:set_color( unpack(white) )
			Ammo_values_data.ammo_player_wpn_icon:set_color( unpack(white) )
			Ammo_values_data.ammo_vehicle_wpn_icon_1:set_color( unpack(white) )
			Ammo_values_data.ammo_vehicle_infinite_1:set_color( unpack(grey) )
		end
	else
		Ammo_values_data.ammo_vehicle_wpn_icon_2:set_image(weapon_icon)
		if ammo_is_red then
			Ammo_values_data.ammo_vehicle_wpn_icon_2:set_color( unpack(red) )
			Ammo_values_data.ammo_vehicle_infinite_2:set_color( unpack(dark_red) )
		else
			Ammo_values_data.ammo_vehicle_wpn_icon_2:set_color( unpack(white) )
			Ammo_values_data.ammo_vehicle_infinite_2:set_color( unpack(grey) )
		end
	end
end

function update_weapon_common(di_h, trigger_id)
	local weapon_name, weapon_icon, target_name, bar_visible, bar_pct, bar_is_red,
		ammo_status, total_ammo, clip_size, clip_ammo, reload_message_type, flash_type = vint_dataitem_get(di_h)

--[[
	debug_print("vint",
		"\n   Trigger ID: " .. trigger_id ..
		"\n   Weapon name: " .. weapon_name ..
		"\n   Icon: " .. weapon_icon ..
		"\n   Target name: " .. target_name ..
		"\n   Bar visible: " .. var_to_string(bar_visible) ..
		"\n   Bar percent: " .. bar_pct ..
		"\n   Bar is red: " .. var_to_string(bar_is_red) ..
		"\n   Ammo status: " .. ammo_status ..
		"\n   Total ammo: " .. total_ammo ..
		"\n   Clip size: " .. clip_size ..
		"\n   Clip ammo: " .. clip_ammo ..
		"\n   Reload message: " .. reload_message_type
	)
--]]

	update_weapon_bar(weapon_name, weapon_icon, target_name, bar_visible, bar_pct, bar_is_red, total_ammo, clip_size, clip_ammo, reload_message_type, flash_type, trigger_id)
	update_weapon_ammo_area(weapon_name, weapon_icon, target_name, bar_is_red, ammo_status, total_ammo, clip_size, clip_ammo, trigger_id)
end

function ui_hud_weapon_primary_update(di_h, event_type)
	return update_weapon_common(di_h, AMMO_TRIGGER_PRIMARY)
end

function ui_hud_weapon_secondary_update(di_h, event_type)
	return update_weapon_common(di_h, AMMO_TRIGGER_SECONDARY)
end

------------------------------------------------
-- OPEN AND CLOSE WEAPON RADIAL AND NANOFORGE --
------------------------------------------------

function ui_hud_wpn_radial_set_weapons()
	Wpn_radial_infos = {}
	vint_dataresponder_request("wpn_radial_populate", "ui_hud_populate_weapon_radial")
	Weapon_selector:set_weapons(Wpn_radial_infos)
end

function ui_hud_wpn_radial_refresh()
	if Weapons_closed == false then
		ui_hud_wpn_radial_set_weapons()
	end
end

function ui_hud_wpn_radial_open(dpad_enable)
	Nanoforge_selector:set_visible(false)
	Weapon_selector_grp:set_visible(true)
	Weapon_selector:set_visible(true)
	Weapon_selector:set_alpha(1)

	Weapons_closed = false
	Nanoforge_closed = true

	play_ui_sound( "INT_WEAPON_SELECT" )

	-- Turn on/off button display
	if dpad_enable then
		Weapon_selector:dpad_enable()
	else
		Weapon_selector:dpad_disable()
	end

	local swap_nanoforge_anim = Vdo_anim_object:new("swap_nanoforge_anim")
	local swap_nanoforge_twn = Vdo_tween_object:new("swap_nanoforge_twn")
	swap_nanoforge_twn:set_property("end_event", "ui_hud_fake")
	swap_nanoforge_anim:stop()

	local swap_weapons_anim = Vdo_anim_object:new("swap_weapons_anim")
	local swap_weapons_twn = Vdo_tween_object:new("swap_weapons_twn")
	swap_weapons_twn:set_property("end_event", "ui_hud_fake")
	swap_weapons_anim:stop()

	swap_weapons_anim:play()

	-- Populate the radial
	ui_hud_wpn_radial_set_weapons()

	-- Get the input hint
	local use_dpad = rf4_hud_weapon_selection_uses_dpad()
	Weapon_selector:set_hints(use_dpad)

	--hide x button hints
	Reticule_data.reload_key:set_visible(false)
	Reticule_data.reload_message:set_visible(false)
	Reticule_data.reload_button:set_visible(false)

	Reticule_data.reticule_grp:set_alpha( 0.3 )
	Ammo_values_data.ammo_area_on_foot:set_alpha( 0.3 )
end

function ui_hud_wpn_radial_close(use_sound)
	--set up weapon selector swapping into the spot where the radar is
	Nanoforge_selector:set_visible(false)
	Weapon_selector:set_visible(true)

	local swap_weapons_anim = Vdo_anim_object:new("swap_weapons_anim")
	local swap_weapons_twn = Vdo_tween_object:new("swap_weapons_twn")
	swap_weapons_twn:set_property("end_event", "ui_hud_weapons_finish_close")
	swap_weapons_anim:play()
	Weapon_selector.use_sound = use_sound
	--show x button hints
	Reticule_data.reload_button:set_button("ui_xbox_x")
	Reticule_data.reload_message:set_visible(true)
	Reticule_data.reload_button:set_visible(true)
	Reticule_data.reload_key:set_visible(false)

	if is_pc() and not pc_is_active_input_gamepad() then
		Reticule_data.reload_key:set_visible(true)
		Reticule_data.reload_button:set_visible(false)
	end

	Reticule_data.reticule_grp:set_alpha( 1.0 )
	Ammo_values_data.ammo_area_on_foot:set_alpha( 1.0 )
end

function ui_hud_fake()
	-- this is used to reset the callbacks in
	-- ui_hud_wpn_radial_open and ui_hud_nanoforge_open
end

function ui_hud_nanoforge_open()
	Nanoforge_closed = false

	Nanoforge_selector:set_visible(true)
	Nanoforge_selector:set_alpha(1)
	Weapon_selector:set_visible(false)

	local swap_nanoforge_anim = Vdo_anim_object:new("swap_nanoforge_anim")
	local swap_nanoforge_twn = Vdo_tween_object:new("swap_nanoforge_twn")
	swap_nanoforge_twn:set_property("end_event", "ui_hud_fake")
	swap_nanoforge_anim:stop()

	swap_nanoforge_anim:play()

	-- Populate the radial
	Current_nano_slot = 0
	vint_dataresponder_request("nano_radial_populate", "ui_hud_populate_nano_radial")

	-- Get the input hint
	local use_dpad = rf4_hud_nanoforge_selection_uses_dpad()
	Nanoforge_selector:set_hints(use_dpad)

	--hide x button hints
	Reticule_data.reload_key:set_visible(false)
	Reticule_data.reload_message:set_visible(false)
	Reticule_data.reload_button:set_visible(false)

	Ammo_meter_data.meter_grp:set_alpha( 0.3 )
	Ammo_values_data.ammo_area_on_foot:set_alpha( 0.3 )
	Ammo_values_data.ammo_player_wpn_icon:set_alpha( 0.3 )

	Nano_meter_data.wait_message:set_visible(false)

	if Nano_pct < 1 then
		Nano_meter_data.wait_message:set_visible(true)
		Nano_meter_data.wait_anim:play()
	end

end

function ui_hud_nanoforge_close(use_sound)
	Nanoforge_selector:set_visible(true)

	--set up nanoforge swapping into the spot where the radar is
	local swap_nanoforge_anim = Vdo_anim_object:new("swap_nanoforge_anim")
	local swap_nanoforge_twn = Vdo_tween_object:new("swap_nanoforge_twn")
	--removed delay on close, commented because design may want it back
	--swap_nanoforge_twn:set_property("end_event", "ui_hud_nanoforge_finish_close")
	--swap_nanoforge_anim:play()
	ui_hud_nanoforge_finish_close()
	--show x button hints
	Reticule_data.reload_button:set_button("ui_xbox_x")
	Reticule_data.reload_message:set_visible(true)
	Reticule_data.reload_button:set_visible(true)
	Reticule_data.reload_key:set_visible(false)

	if is_pc() and not pc_is_active_input_gamepad() then
		Reticule_data.reload_key:set_visible(true)
		Reticule_data.reload_button:set_visible(false)
	end

	Ammo_meter_data.meter_grp:set_alpha( 1.0 )
	Ammo_values_data.ammo_area_on_foot:set_alpha( 1.0 )
	Ammo_values_data.ammo_player_wpn_icon:set_alpha( 1.0 )
end

function ui_hud_weapons_finish_close()
	Weapon_selector:set_visible(false)
	Weapons_closed = true
	if Weapon_selector.use_sound then
		play_ui_sound( "INT_WEAPON_RADIAL_CLOSE" )
	end
end

function ui_hud_nanoforge_finish_close()
	Nanoforge_selector:set_visible(false)
	Nanoforge_closed = true
end

----------------------
-- WEAPON RADIAL --
----------------------

function ui_hud_populate_weapon_radial(icon_name, ammo_count, ammo_max)
	Wpn_radial_infos[#Wpn_radial_infos + 1] = {}

	local info = Wpn_radial_infos[#Wpn_radial_infos]
	info.icon_name = icon_name
	info.ammo_count = ammo_count
	info.ammo_max = ammo_max
end

function ui_hud_wpn_radial_update(di_h, event_type)
	local state, refresh, weapon_name, slot_selected, play_weapon_select_sound = vint_dataitem_get(di_h)

	if state == WEAPON_RADIAL_STATE_ACTIVE then
		if Weapon_radial_state == WEAPON_RADIAL_STATE_HIDDEN then
			-- Open the radial
			-- only animate in if the radial is not visible already
			if Weapon_selector:get_property("visible") == false then
				Weapon_selector:animate_in()
			end
			ui_hud_wpn_radial_open(true)
		elseif Weapon_radial_state == WEAPON_RADIAL_STATE_VISIBLE then
			-- Enable the dpad
			Weapon_selector:dpad_enable()
		end

		if refresh then
			-- Re-populate the radial
			ui_hud_wpn_radial_set_weapons()
		end

		-- Don't ever kill the selection
		if slot_selected ~= INVALID_WEAPON_INVENTORY_SLOT then
			if Weapon_radial_state == WEAPON_RADIAL_STATE_HIDDEN then
				Weapon_selector:radial_update(weapon_name, slot_selected, Wpn_slot_last, false)
			else
				Weapon_selector:radial_update(weapon_name, slot_selected, Wpn_slot_last, true)
			end
			Wpn_slot_last = slot_selected
		end


	elseif state == WEAPON_RADIAL_STATE_VISIBLE then
		if Weapon_radial_state == WEAPON_RADIAL_STATE_HIDDEN then
			-- Open the radial
			ui_hud_wpn_radial_open(false)
		elseif Weapon_radial_state == WEAPON_RADIAL_STATE_ACTIVE then
			-- Disable the dpad
			Weapon_selector:dpad_disable()
		end

		if refresh then
			-- Re-populate the radial
			ui_hud_wpn_radial_set_weapons()
		end

		-- Don't ever kill the selection
		if slot_selected ~= INVALID_WEAPON_INVENTORY_SLOT then
			Weapon_selector:radial_update(weapon_name, slot_selected, Wpn_slot_last, false)
			Wpn_slot_last = slot_selected
		end

	else
		if Weapon_radial_state ~= WEAPON_RADIAL_STATE_HIDDEN then
			-- Close the radial
			if Nanoforge_closed then
				ui_hud_wpn_radial_close(true)
			else
				-- Instant close
				ui_hud_weapons_finish_close()
			end
		end
	end

	if play_weapon_select_sound then
	--	play_ui_sound( "INT_WEAPON_SELECT" )
	end

	Weapon_radial_state = state
end

----------------------
-- NANOFORGE RADIAL --
----------------------

function ui_hud_populate_nano_radial(icon_name)
	Current_nano_slot = Current_nano_slot + 1
	Nanoforge_selector:set_nanos(Current_nano_slot, icon_name)
end

function ui_hud_nano_radial_update(di_h, event_type)
	local should_show, nano_slot_selected, nano_name, ready = vint_dataitem_get(di_h)

	if should_show then
		if not Showing_nano then
			Showing_nano = true
			ui_hud_nanoforge_open()
			Nanoforge_selector:animate()
		end
	else
		if Showing_nano then
			Showing_nano = false

			if Weapons_closed then
				ui_hud_nanoforge_close(true)
			else
				-- Instant close
				ui_hud_nanoforge_finish_close()
			end
		end
	end

	if Showing_nano then
		Nanoforge_selector:radial_update(nano_name, nano_slot_selected, Nano_slot_last, ready)
		--play_ui_sound( "INT_UPGRADE_SCROLL" )
		Nano_slot_last = nano_slot_selected
	end
end

--------------
-- RETICULE --
--------------

function ui_hud_reticule_update(di_h, event_type)
	local weapon_name, reticule_state, reticule_scale, reticule_hit, magnet_target, fine_aimed = vint_dataitem_get(di_h)

	if weapon_name == "" then
		reticule_state = RETICULE_STATE_HIDE
	end

	local weapon_is_grenade = weapon_name == "grenade_launcher" or weapon_name == "nano_grenade" or weapon_name == "charge_placer"

	if weapon_is_grenade then
		-- Hide the reticule completely if we're in fine aim (should have an arc guide on)
		Reticule_data.reticule_ladder:set_visible(true)
		for i, crosshair in pairs(Reticule_data.crosshairs) do
			crosshair:set_visible(false)
		end
	else
		Reticule_data.reticule_ladder:set_visible(false)
		for i, crosshair in pairs(Reticule_data.crosshairs) do
			crosshair:set_visible(true)
		end
	end

	Reticule_data.normal_grp:set_color(255, 255, 255)

	-- regular reticule
	if reticule_hit then
		Reticule_data.hit_anim:play()
	end

	if reticule_scale ~= nil then
		if reticule_scale < 0.02 then
			reticule_scale = 0.02
		end
	end

	--set visibility
	if reticule_state == RETICULE_STATE_HIDE then
		--turn off reticule
		Reticule_data.reticule_grp:set_visible(false)
	else
		--turn on reticule
		Reticule_data.reticule_grp:set_visible(true)

		--is it friendly?
		if reticule_state == RETICULE_STATE_FRIENDLY then
			Reticule_data.friendly:set_visible(true)
			Reticule_data.normal_grp:set_visible(false)
		else
			Reticule_data.friendly:set_visible(false)
			Reticule_data.normal_grp:set_visible(true)

			if reticule_state == RETICULE_STATE_NO_TARGET then
				--white
				if weapon_is_grenade then
					Reticule_data.reticule_ladder:set_color(230, 230, 230)
				else
					for i, crosshair in pairs(Reticule_data.crosshairs) do
						crosshair:set_color(230, 230, 230)
					end
				end
			elseif reticule_state == RETICULE_STATE_ENEMY then
				--red
				if weapon_is_grenade then
					Reticule_data.reticule_ladder:set_color(255, 56, 28)
				else
					for i, crosshair in pairs(Reticule_data.crosshairs) do
						crosshair:set_color(255, 56, 28)
					end
				end
			end
		end
	end

	if magnet_target ~= MAGNET_TARGET_NO_GUN then
		Magnet_gun_reticule:set_visible(true)
		Reticule_data.magnet_dot:set_visible(true)
		Reticule_data.normal_grp:set_visible(false)

		if magnet_target == MAGNET_TARGET_INVALID then
			Reticule_data.magnet_dot:set_visible(false)
			Magnet_gun_anim:pause()
			Magnet_gun_reticule:set_color(255, 255, 255)
			Magnet_gun_reticule:set_alpha(0.2)
		elseif magnet_target == MAGNET_TARGET_FIRST then
			Magnet_gun_anim:unpause()
			Magnet_gun_reticule:set_color(204, 128, 0)
			Magnet_gun_reticule:set_alpha(1)
		elseif magnet_target == MAGNET_TARGET_SECOND then
			Magnet_gun_anim:unpause()
			Magnet_gun_reticule:set_color(0, 153, 255)
			Magnet_gun_reticule:set_alpha(1)
		end

		if reticule_state == RETICULE_STATE_ENEMY then
			Reticule_data.mg_crosshair_grp:set_visible(true)
		else
			Reticule_data.mg_crosshair_grp:set_visible(false)
		end

	else
		Magnet_gun_anim:pause()
		Magnet_gun_reticule:set_visible(false)
	end

	--set the offset distance from center for the crosshairs
	local anchor_adj = Crosshair_y_default * reticule_scale

	Reticule_data.crosshairs[1]:set_anchor( 0, -anchor_adj )
	Reticule_data.crosshairs[2]:set_anchor( anchor_adj, 0 )
	Reticule_data.crosshairs[3]:set_anchor( 0, anchor_adj )
	Reticule_data.crosshairs[4]:set_anchor( -anchor_adj, 0 )
	ui_hud_rfa_reticle(weapon_name, reticule_state, reticule_scale, weapon_is_grenade) -- [RFA]
end

function ui_hud_railgun_reticule_update(di_h, event_type)
	local zoomed, reticule_state = vint_dataitem_get(di_h)

	if zoomed then
		Raildriver:set_visible(true)
		if not Raildriver_zoomed then
			Raildriver:animate_junk_text()
			Rg_circle_anim_is_playing = false
		end
		Raildriver_zoomed = true

		Main_HUD:set_visible(false)

		--raildriver stuff
		Raildriver_data.pointer:set_visible(true)
		Raildriver_data.dot:set_visible(true)
		Raildriver_data.friendly:set_visible(false)
		Raildriver_data.pointer:set_color(255, 255, 255)

		--set visibility
		if reticule_state == RETICULE_STATE_HIDE then
			--turn off reticule
		else

			--is it friendly?
			if reticule_state == RETICULE_STATE_FRIENDLY then

				local rg_circle_scale_x, rg_circle_scale_y = Raildriver_data.circle1:get_scale()

				--raildriver stuff
				Raildriver_data.pointer:set_visible(false)
				Raildriver_data.dot:set_visible(false)
				Raildriver_data.friendly:set_visible(true)

				if rg_circle_scale_x ~= 1 then
					-- play them out
					Raildriver_data.circle_anim_out:play()
				end
				Rg_circle_anim_is_playing = false

			else
				if reticule_state == RETICULE_STATE_NO_TARGET then
					-- play them out

					if Rg_circle_anim_is_playing then
						Raildriver_data.circle_anim_out:play(0.5)
					end

					Rg_circle_anim_is_playing = false

				elseif reticule_state == RETICULE_STATE_ENEMY then
					Raildriver_data.pointer:set_color(255, 0, 0)

					-- stop the play out animation
					Raildriver_data.circle_anim_out:stop()

					-- if the circles are shrunk, don't animate then
					local rg_circle_scale_x, rg_circle_scale_y = Raildriver_data.circle1:get_scale()

					if not Rg_circle_anim_is_playing then

						if rg_circle_scale_x == 1 then
							play_ui_sound( "WEP_PC_RAILGUN_RETICLE" )
						--	play_ui_sound( "WEP_RAIL_GUN_PC_TARGET_01" )
							Raildriver_data.circle_anim_in:play()
						else
							Raildriver_data.circle1:set_scale(.84, .84)
							Raildriver_data.circle2:set_scale(.94, .94)
							Raildriver_data.circle3:set_scale(1, 1)
						end
					end

					Rg_circle_anim_is_playing = true

				end
			end
		end

	else
		Raildriver:set_visible(false)
		Raildriver_zoomed = false
		Main_HUD:set_visible(true)
	end
end

-----------------
--	BOSS HEALTH --
-----------------

function ui_hud_boss_health_update(di_h, event_type)
	local visible, percent, name, num_icons = vint_dataitem_get(di_h)
	local healthbar_w = 322
	local healthbar_h = 16
	local boss_health_fill = Vdo_base_object:new("boss_meter_fill")
	local boss_health_dmg_anim = Vdo_anim_object:new("boss_health_dmg_anim")
	local boss_health_dmg_twn = Vdo_tween_object:new("boss_health_dmg_twn")
	local boss_health_grp = Vdo_base_object:new("boss_health_grp")
	local boss_name = Vdo_base_object:new("boss_name")
	boss_health_grp:set_visible(visible)

	-- Helper that hides the boss icons if we're not using them
	local function hide_boss_icons()
		if Boss_icons ~= nil then
			for idx, icon in pairs(Boss_icons) do
				if icon ~= Boss_icon_copy then
					icon:object_destroy()
				end
			end
			Boss_icons = nil
		end
		Boss_icon_copy:set_visible(false)
	end

	if visible then
		boss_health_dmg_anim:stop()

		if name ~= nil or name == "" then
			boss_name:set_text(name)
			boss_name:set_visible(true)
			local name_text_w, name_text_h = boss_name:get_screen_size()
			local MAX_NAME_WIDTH = 204
			local text_scale = MAX_NAME_WIDTH/name_text_w
			
			--check so that we don't run out of safe
			if name_text_w > MAX_NAME_WIDTH then
				name_text_w = MAX_NAME_WIDTH
				boss_name:set_scale( text_scale, 1.0 )
			end
		else
			boss_name:set_visible(false)
		end

		local health_new = healthbar_w * percent
		local health_old_w, health_old_h = boss_health_fill:get_property("source_se")

		boss_health_dmg_twn:set_property("start_value", health_old_w, healthbar_h)
		boss_health_dmg_twn:set_property("end_value", health_new, healthbar_h)
		if Boss_pct == percent then
			boss_health_dmg_anim:play()
		else
			boss_health_fill:set_property( "source_se", health_new, healthbar_h )
		end
		if num_icons ~= nil and num_icons >= 0 then
			if Boss_icons == nil then
				Boss_icons = {}
				Boss_icons[1] = Boss_icon_copy
				Boss_icons[1]:set_visible(true)
				for i = 2, 6 do
					Boss_icons[i] = Vdo_base_object:clone(Boss_icon_copy.handle)
					Boss_icons[i]:set_anchor( 157 - (18*(i-1)), 33 )
				end
			end
			for i = 1, 6 do
				Boss_icons[i]:set_color( 0, 128, 192 )
			end
			if num_icons < 6 then
				for i = 1, 6 - num_icons do
					Boss_icons[i]:set_color( 128, 0, 0 )
				end
			end
		else
			hide_boss_icons()
		end
	else
		hide_boss_icons()
	end

	Boss_pct = percent
end

-------------------
-- TARGET HEALTH --
-------------------

function ui_hud_enemy_health_update(di_h, event_type)
	local target_handle, percent, monolithed = vint_dataitem_get(di_h)

	local healthbar_w = 64
	local healthbar_h = 12
	local enemy_health = Vdo_base_object:new("enemy_meter_fill")
	local enemy_health_dmg = Vdo_base_object:new("enemy_meter_dmg")
	local enemy_health_dmg_anim = Vdo_anim_object:new("enemy_health_dmg_anim")
	local enemy_health_dmg_twn = Vdo_tween_object:new("enemy_health_dmg_twn")
	local Enemy_health_grp = Vdo_base_object:new("Enemy_health_grp")
	local enemy_health_close_anim = Vdo_anim_object:new("enemy_health_close_anim")

	-- store the health percent as the delayed stuff.. this will come into affect after the first hit on an enemy
	local delayed_health, garbagez = enemy_health_dmg:get_property("source_se")
	delayed_health = delayed_health

	local health_new = healthbar_w * percent

	if health_new < 6 and health_new > 0 then
		health_new = 6
	end

	enemy_health:set_property("source_se", health_new, healthbar_h)

	local health_old = healthbar_w * Enemy_health_data.percent
	enemy_health_dmg:set_property("source_se", health_old, healthbar_h)

	-- Visible if the target handle is valid
	local visible = (target_handle ~= INVALID_TARGET_HANDLE)

	local enemy_meter_outline = Vdo_base_object:new("enemy_meter_outline")
	local enemy_meter_outline_bg = Vdo_base_object:new("enemy_meter_outline_1")
	local glow_anim = Vdo_anim_object:new("enemy_meter_anim")
	if monolithed then
		enemy_meter_outline:set_visible(true)
		enemy_meter_outline_bg:set_visible(true)
		glow_anim:play()
	else
		enemy_meter_outline:set_visible(false)
		enemy_meter_outline_bg:set_visible(false)
		glow_anim:stop()
	end


	if visible and not Enemy_health_data.visible then
		enemy_health_dmg_anim:stop()
		enemy_health_close_anim:stop()
		Enemy_health_grp:set_alpha(1)

		-- make the dmg health the same size as the regular health
		local health_w, garbage = enemy_health:get_property("source_se")
		enemy_health_dmg:set_property("source_se", health_w, healthbar_h)

	elseif visible and Enemy_health_data.visible then

		if target_handle == Enemy_health_data.target_handle then
			--animate the damage
			enemy_health_dmg_twn:set_property("start_value", delayed_health, healthbar_h)
			enemy_health_dmg_twn:set_property("end_value", health_new, healthbar_h)

			-- if the health damage is too far from the current health, just play the anim without delay
			local health_dif = delayed_health - health_new
			local start_time_delay = 0.5

			if health_dif >= 80 or percent == 0 then
				start_time_delay = 0
			end

			enemy_health_dmg_twn:set_property("start_time", start_time_delay)
			enemy_health_dmg_anim:play()
		else
			enemy_health_dmg_anim:stop()
			enemy_health_dmg:set_property("source_se", health_new, healthbar_h)
		end

	elseif Enemy_health_data.visible and not visible then
		enemy_health_close_anim:play()
	end

	Enemy_health_data.delayed_health_percent = delayed_health
	Enemy_health_data.target_handle = target_handle
	Enemy_health_data.percent = percent
	Enemy_health_data.visible = visible
end

------------
-- Lockon --
------------

function ui_hud_lockon_update(di_h, event_type)
	local handle, visible, x, y, scale = vint_dataitem_get(di_h)

	if event_type == "remove" then
		if Lockon_clones[handle] ~= nil then
			Lockon_clones[handle]:object_destroy()
			Lockon_clones[handle] = nil
		end
		return
	end

	if event_type == "insert" then
		-- Add a clone
		Lockon_clones[handle] = Vdo_hud_lock_on:clone(Lockon_orig.handle)
	end

	-- Now update the lockon
	local lockon = Lockon_clones[handle]
	if not lockon then
		return
	end

	if event_type == "insert" then
		lockon:play_anims()
	end

	lockon:set_visible(visible)

	if visible then
		lockon:set_anchor(x, y)
		lockon:set_scale(scale, scale)
	end
end

---------------------
-- Gameplay Prompt --
---------------------

function ui_hud_prompt_update(di_h, event_type)
	--The button name is the string name of the button used to activate the action on the prompt.
	--The message is the text message that is displayed on the prompt.
	local button_name, message, fade = vint_dataitem_get(di_h)
	local prompt_anim = Vdo_anim_object:new("prompt_grp_anim")
	prompt_anim:stop()

	local prompt_group = Vdo_base_object:new("prompt_grp")
	local start_value = prompt_group:get_alpha()
	local promp_tween = Vdo_tween_object:new("prompt_grp_alpha_twn")
	promp_tween:set_property("start_value", start_value)

	if message ~= "" then
		local prompt_button = Vdo_hint_button:new("prompt_button")
		local prompt_text = Vdo_base_object:new("prompt_text")
		local prompt_placer = Vdo_base_object:new("prompt_placer")
		local prompt_back_center = Vdo_base_object:new("prompt_back_center")
		local prompt_back_right = Vdo_base_object:new("prompt_back_right")

		-- Set the button and message text
		prompt_button:set_button(button_name, true)

		-- Set the position of the prompt text based on the last input device (PC)
		local prompt_text_x, prompt_text_y = prompt_text:get_anchor()
		local prompt_center_x = prompt_back_center:get_anchor()
		if is_pc() then
			if not pc_is_active_input_gamepad() then
				prompt_text:set_anchor(prompt_center_x + 24, prompt_text_y)
				prompt_button:set_visible(false)
			else
				prompt_text:set_anchor(prompt_center_x + 42, prompt_text_y)
				prompt_button:set_visible(true)
			end
		end

		prompt_text:set_text(message)

		-- Resize the window and move it to the center
		local size_x, size_y = prompt_text:get_screen_size()
		local part_x, part_y = prompt_back_center:get_screen_size()

		size_x = floor(size_x)
		part_x = floor(part_x)

		prompt_back_center:set_scale(size_x + 49, part_y)
		part_x, part_y = prompt_back_right:get_anchor()
		prompt_back_right:set_anchor(size_x + 55, part_y)

		size_x, size_y = prompt_placer:get_screen_size()
		prompt_placer:set_anchor(0 - (size_x/2), 0)

		-- Display it
		if fade then
			promp_tween:set_property("end_value", 1.0)
			prompt_anim:play()
		else
			prompt_group:set_alpha(1.0)
		end

	else
		-- Hide it
		if fade then
			promp_tween:set_property("end_value", 0.0)
			prompt_anim:play()
		else
			prompt_group:set_alpha(0.0)
		end
	end
end

-------------
-- Updates --
-------------

function ui_hud_update_msg(di_h, event_type)
	local update_string = vint_dataitem_get(di_h)

	if not update_string then
		return
	elseif update_string == "HUD_MESSAGE_CLEAR_ALL" then
		Update_lines:destroy_clones()
	else
		Update_lines:update(update_string, "left", 0, false)
	end
end

-----------
-- MAGOO --
-----------

function ui_hud_magoo_update(di_h, event_type)
	local state, sticky, banner_text, banner_fade_out, banner_manual_update, visible, banner_time, sub_banner_time, closest_wc_friend, closest_wc_friend_score = vint_dataitem_get(di_h)
	Magoo:update_main(state, sticky, banner_text, banner_fade_out, banner_manual_update, visible, banner_time, sub_banner_time, closest_wc_friend, closest_wc_friend_score)
end

function ui_hud_magoo_line_update(di_h, event_type)
	-- Not sure how many optional args we might need, so there's a bunch here to be safe
	local line_index, widget_type, label_value, value1, value2, value3, value4, value5, value6 = vint_dataitem_get(di_h)
	local visible = (event_type ~= "remove")
	Magoo:update_line(visible, line_index, widget_type, label_value, value1, value2, value3, value4, value5, value6)
end

-------------------
-- Radio display --
-------------------

function ui_hud_radio_update(di_h, event_type)

	local name, image, speaking = vint_dataitem_get(di_h)

	if Radio_name == "" and name == "" then
		return
	end

	local radio_name = Vdo_base_object:new("radio_name")
	local radio_off_anim = Vdo_anim_object:new("radio_off_anim")
	local radio_on_anim = Vdo_anim_object:new("radio_on_anim")
	local radio_image = Vdo_base_object:new("radio_image")
	
	-- TEST RADIO SPEAKING CODE
	local radio_line_anim = Vdo_anim_object:new("radio_line_anim")
	local radio_analog_anim = Vdo_anim_object:new("radio_analog_anim")
	
	local radio_wave_line = Vdo_base_object:new("radio_wave_line")
	local radio_wave_analog = Vdo_base_object:new("radio_wave_analog")
	
	if name ~= "" then
		radio_name:set_text(name)
		radio_name:set_scale( 1.0, 1.0 )
	
		--get the width of the weapon name text
		local name_text_w, name_text_h = radio_name:get_screen_size()
		local MAX_NAME_WIDTH = 132
		--check so that we don't run out of safe
		if name_text_w > MAX_NAME_WIDTH then
			local text_scale = MAX_NAME_WIDTH/name_text_w
			radio_name:set_scale( text_scale, 1.0 )
		end

		if image ~= "" then
			radio_image:set_image(image)
		else
			-- Use the RF soldier by default
			radio_image:set_image("ui_hud_radio_rfsoldier")
		end

		local w, h = radio_name:get_screen_size()
		local x, y = radio_name:get_anchor()

		if Radio_name == "" then
			-- Animate in only if we're not already on, else it's just a different name
			radio_on_anim:play()
		end

		-- TEST RADIO SPEAKING CODE
		
		if speaking then
			--[[if radio_line_anim:is_playing() then
				if radio_line_anim:get_property("is_paused") then
					radio_line_anim:unpause()
				end
			else]]
				radio_line_anim:play()
			--end

			--[[if radio_analog_anim:is_playing() then
				if radio_analog_anim:get_property("is_paused") then
					radio_analog_anim:unpause()
				end
			else]]
				radio_analog_anim:play()
			--end
			
			radio_wave_line:set_visible(true)
			radio_wave_analog:set_visible(true)
		else
			--[[if not radio_line_anim:get_property("is_paused") then
				radio_line_anim:pause()
			end

			if not radio_analog_anim:get_property("is_paused") then
				radio_analog_anim:pause()
			end]]
			radio_line_anim:stop()
			radio_analog_anim:stop()
			
			radio_wave_line:set_visible(false)
			radio_wave_analog:set_visible(false)
		end
		--]]

	else
		radio_off_anim:play()
		
		-- TEST RADIO SPEAKING CODE
		radio_line_anim:stop()
		radio_analog_anim:stop()
		radio_wave_line:set_visible(false)
		radio_wave_analog:set_visible(false)
	end

	Radio_name = name
end

----------------------
-- MP Player Health --
----------------------

function ui_hud_mp_health_update(di_h, event_type)
	if not mp_is_multiplayer() then
		MP_health_grp:set_visible(false)
		MP_health_data[1].group:set_visible(false)
		return
	end

	local	p2_name, p2_icon, p2_hpp, p2_revive_sec, p2_lives,
			p3_name, p3_icon, p3_hpp, p3_revive_sec, p3_lives,
			p4_name, p4_icon, p4_hpp, p4_revive_sec, p4_lives,
			p1_lives = vint_dataitem_get(di_h)

	MP_health_data[1].lives 		= p1_lives

	MP_health_data[2].name 			= p2_name
	MP_health_data[2].icon			= p2_icon
	MP_health_data[2].health 		= p2_hpp
	MP_health_data[2].revive_sec 	= p2_revive_sec
	MP_health_data[2].lives 		= p2_lives

	MP_health_data[3].name 			= p3_name
	MP_health_data[3].icon	 		= p3_icon
	MP_health_data[3].health 		= p3_hpp
	MP_health_data[3].revive_sec 	= p3_revive_sec
	MP_health_data[3].lives 		= p3_lives

	MP_health_data[4].name 			= p4_name
	MP_health_data[4].icon			= p4_icon
	MP_health_data[4].health 		= p4_hpp
	MP_health_data[4].revive_sec 	= p4_revive_sec
	MP_health_data[4].lives 		= p4_lives

	ui_hud_mp_health_apply_update()
end

function ui_hud_mp_health_apply_update()
	for i = 2, 4 do
		if MP_health_data[i].name ~= "" then
			MP_health_data[i].obj:set_visible(true)
			MP_health_data[i].obj:update(MP_health_data[i])
		else
			MP_health_data[i].obj:set_visible(false)
		end
	end

	if MP_health_data[2].name == "" and MP_health_data[3].name == "" and MP_health_data[4].name == "" then
		MP_health_grp:set_visible(false)
	else
		MP_health_grp:set_visible(true)
	end

	if mp_is_multiplayer() then
		if MP_health_data[1].lives >= 0 then
			MP_health_data[1].group:set_visible(true)
			MP_health_data[1].text:set_text(MP_health_data[1].lives)
		end
	else
		MP_health_data[1].group:set_visible(false)
	end

end

------------------
-- Achievements --
------------------

function ui_hud_achievement_update(di_h, event_type)
	local name, percent, progress = vint_dataitem_get(di_h)

	if not name then
		return
	elseif name == "HUD_MESSAGE_CLEAR_ALL" then
		Achievement_lines:destroy_clones()
	else
		Achievement_lines:update(name, percent, progress)
	end
end

---------------------
-- Warning Updates --
---------------------

function ui_hud_warning_update(di_h, event_type)
	local message = vint_dataitem_get(di_h)

	local help_message = Vdo_tutorial_box:new("help_message")
	if ui_hud_rfa_mode() >= 0 and message ~= "" then	-- RFA-Mod: Anarchy's modes: their own hints (below), not Infestation's
		return
	end

	if message ~= "" then
		help_message:set_visible(true)
		help_message:set_value(message)
		play_ui_sound("UI_M01B_TEXT_POPUP")
	else
		help_message:set_visible(false)
	end
end

----------------------------------
-- Compass and Ammo Area Update --
----------------------------------

function ui_hud_gps_update(di_h, event_type)
	local gps_direction, arrows_on_outside = vint_dataitem_get(di_h)

	if gps_direction == GPS_LEFT then
		GPS_arrow_grp:set_visible( true )
		GPS_arrow_grp:set_rotation( 0 )
		GPS_arrow_anim:play()
	elseif gps_direction == GPS_RIGHT then
		GPS_arrow_grp:set_visible( true )
		GPS_arrow_grp:set_rotation( 180 * DEG_TO_RAD )
		GPS_arrow_anim:play()
	else
		GPS_arrow_grp:set_visible( false )
		GPS_arrow_anim:stop()
	end
	if arrows_on_outside then
		GPS_arrow:set_property("anchor",-530,0)
	else
		GPS_arrow:set_property("anchor",-130,0)
	end
end

---------------
-- Subtitles --
---------------

function ui_hud_subtitle_update(di_h, event_type)
	local subtitle, color_code = vint_dataitem_get(di_h)

	if subtitle ~= "" then
		Subtitles:set_visible(true)
		Subtitles:set(subtitle, color_code)
	else
		Subtitles:set_visible(false)
	end
end

---------------
-- Countdown --
---------------

function ui_hud_countdown_update(di_h, event_type)
	local countdown_type, seconds_left, label = vint_dataitem_get(di_h)

	Countdown:update(countdown_type, seconds_left, label)
end

---------------------
-- Upgrade Display --
---------------------

function ui_hud_upgrade_update(di_h, event_type)
	local display_type = vint_dataitem_get(di_h)

	if display_type == DISPLAY_AUDIO_LOG then
		-- Audio log added to PROGRESS menu"
		ui_hud_upg_rec_setup("ui_icon_audio_log", "MENU_NEW_AUDIO_LOG", "MENU_AUDIO_LOG_ADDED_TO_MENU")
	elseif display_type == DISPLAY_UPGRADE_REMIND_TIER then
		-- New upgrade tier activated
		ui_hud_upg_rec_setup("ui_icon_pu_generic", "MENU_NEW_UPGRADES", "MENU_UPGRADE_TIER_ACTIVATED")
	elseif display_type == DISPLAY_UPGRADE_REMIND_SALVAGE then
		-- Upgrade available for purchase
		ui_hud_upg_rec_setup("ui_hud_nano_stuff", "MENU_NEW_UPGRADES", "MENU_UPGRADES_AVAILABLE_FOR_PURCHASE")
	end
end

--------------
-- HUD Hide --
--------------

function ui_hud_hide_update(di_h, event_type)
	local hide_all, hide_compass = vint_dataitem_get(di_h)

	-- Hiding all makes everything disappear *except* subtitles
	Non_subtitles:set_visible(not hide_all)
	Compass:set_visible(not hide_compass)
end

--------
-- MP --
--------

function ui_hud_mp_repair_meter_update(di_h, event_type)
	if not mp_is_multiplayer() then
		MP_repair_meter_vdos.meter_grp:set_visible(false)
		return
	end

	local percent = vint_dataitem_get(di_h)
	local repair_bar_w = 30
	local repair_bar_h = 9

	if percent < 1 then
		MP_repair_meter_vdos.meter_grp:set_visible(true)

		local repair_new = repair_bar_w * percent
		--[[if repair_new < 6 and repair_new > 0 then
			repair_new = 6
		end]]
		MP_repair_meter_vdos.meter_fill:set_property("source_se", repair_new, repair_bar_h)
		MP_repair_meter_vdos.meter_fill:set_color(230, 10, 10)
	else
		MP_repair_meter_vdos.meter_grp:set_visible(false)
	end
end

function ui_hud_populate_reload_message(reload_message)
	Reticule_data.reload_key:set_text(reload_message)
end

function ui_hud_reset()
	local upg_rec_anim = Vdo_anim_object:new("upg_rec_anim")
	upg_rec_anim:stop()
	Upgrade_received_grp:set_alpha(0)
	Nano_meter_data.icon_img:set_visible(false)
	Nano_meter_data.icon_bg:set_visible(false)
	Nano_meter_data.icon_img:set_alpha(0)
	Nano_meter_data.icon_bg:set_alpha(0)
end

function ui_hud_chat_display_update_1(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(1, alpha, chat_string, is_local)
end

function ui_hud_chat_display_update_2(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(2, alpha, chat_string, is_local)
end

function ui_hud_chat_display_update_3(di_h, event_type)
	local alpha, chat_string, is_local = vint_dataitem_get(di_h)
	return Pc_chat:update_lines(3, alpha, chat_string, is_local)
end

function ui_hud_chat_input_update(di_h, event_type)
	local active, input_text = vint_dataitem_get(di_h)
	return Pc_chat:set_input(active, input_text, true)
end

function ui_hud_chat_visible_update(di_h, event_type)
	local visible = vint_dataitem_get(di_h)
	return Pc_chat:update_visible(visible)
end

-- [RFA] Everything from here down is ours: custom reticles. Two copies of the centre dot (in the crosshair's group,
-- so they show and hide with it): a centre picture (64 x 64, shown at half size) and a ring (128 x 128) that spreads
-- with the weapon as the game's ticks do. The loader's rfa_reticle says, for the weapon in hand, which pictures, whether
-- the game's ticks (and the top one) and dot stay, and the colour.
Rfa_ret_center = false
Rfa_ret_ring = false
Rfa_ret_center_image = ""
Rfa_ret_ring_image = ""
function ui_hud_rfa_reticle_init()
	if _GetAnyGlobalSilent("rfa_unlock_popup") ~= nil then
		thread_new("ui_hud_rfa_unlock_popups")
	end
	if _GetAnyGlobalSilent("rfa_anarchy_team") ~= nil then
		thread_new("ui_hud_rfa_mode_hints")	-- (the GAME MODE's hints)
	end
	if _GetAnyGlobalSilent("rfa_reticle") == nil then
		return
	end
	Rfa_ret_center = Vdo_base_object:clone(Reticule_data.dot.handle)
	Rfa_ret_ring = Vdo_base_object:clone(Reticule_data.dot.handle)
	Rfa_ret_center:set_visible(false)
	Rfa_ret_ring:set_visible(false)
	Rfa_ret_center_image = ""
	Rfa_ret_ring_image = ""
end

function ui_hud_rfa_reticle(weapon_name, reticule_state, reticule_scale, weapon_is_grenade)
	if Rfa_ret_center == false then
		return
	end
	local center, ring, ring_scale, ticks, top, dot, r, g, b = rfa_reticle(weapon_name or "")
	if weapon_is_grenade then	-- (the launchers' drop ladder: the game's)
		center = ""
		ring = ""
	end
	if reticule_state == RETICULE_STATE_ENEMY then
		r, g, b = 255, 56, 28
	end
	if not weapon_is_grenade then
		for i, crosshair in pairs(Reticule_data.crosshairs) do
			crosshair:set_visible(ticks and (i ~= 1 or top))
			crosshair:set_color(r, g, b)
		end
	end
	Reticule_data.dot:set_visible(dot or weapon_is_grenade)
	Reticule_data.dot:set_color(r, g, b)
	if center ~= "" then
		if center ~= Rfa_ret_center_image then
			Rfa_ret_center_image = center
			Rfa_ret_center:set_image(center)
			vint_set_property(Rfa_ret_center.handle, "auto_offset", "c")	-- (centred on its new size, not the dot's)
			Rfa_ret_center:set_scale(0.5, 0.5)
		end
		Rfa_ret_center:set_color(r, g, b)
		Rfa_ret_center:set_visible(true)
	else
		Rfa_ret_center:set_visible(false)
	end
	if ring ~= "" then
		if ring ~= Rfa_ret_ring_image then
			Rfa_ret_ring_image = ring
			Rfa_ret_ring:set_image(ring)
			vint_set_property(Rfa_ret_ring.handle, "auto_offset", "c")	-- (centred on its new size, not the dot's)
		end
		local spread = Crosshair_y_default * (reticule_scale or 1)	-- (the game's ticks' distance from the middle)
		local size = (spread * 2 + 10) * ring_scale	-- (the ring's width, in pixels)
		if size < 18 then
			size = 18
		end
		Rfa_ret_ring:set_scale(size / 128, size / 128)
		Rfa_ret_ring:set_color(r, g, b)
		Rfa_ret_ring:set_visible(true)
	else
		Rfa_ret_ring:set_visible(false)
	end
end

-- [RFA] Unlock popups: what a level reached mid-match unlocked (a level camo, a reticle; the loader's
-- rfa_unlock_popup), each shown as the game shows an achievement's progress (Achievement_lines: a line sliding in at
-- the side that fades by itself after a few seconds), so the game goes on and the view stays clear. One every couple
-- of seconds when several come at once; frames counted, not delay().
-- RFA-Mod: the GAME MODE's hints in the HUD's help popup (the one Infestation's hints use): one a little after the
-- match starts, then one every RFA_HINT_EVERY seconds, each shown RFA_HINT_FOR seconds, the mode's own lines in turn
-- (the loader's rfa_anarchy_team: 0 Anarchy, 1 Team Anarchy, 2 Damage Control, 3 Capture the Flag). Timed by the
-- match clock when it runs (rfa_anarchy_hud's seconds left), else by frames.
RFA_MODE_HINTS = {
	[0] = {
		"ANARCHY: EVERY PLAYER FOR HIMSELF. THE MOST KILLS WINS.",
		"KILLING YOURSELF COSTS YOU A POINT.",
		"PICK UP WEAPONS FROM THE FALLEN TO STAY ARMED.",
		"HOLD THE REPAIR BUTTON TO REBUILD COVER AS YOU FIGHT.",
	},
	[1] = {
		"TEAM ANARCHY: EVERY KILL SCORES FOR YOUR TEAM.",
		"YOUR TEAMMATES' NAMES ARE WHITE. FRIENDLY FIRE IS OFF.",
		"STICK TOGETHER: A SQUAD WINS THE FIGHTS A LONE SOLDIER LOSES.",
		"THE TEAM SCORES ARE ON THE TOP OF YOUR SCREEN.",
	},
	[2] = {
		"STAND IN A POINT'S RING TO TAKE IT FOR YOUR TEAM.",
		"MORE TEAMMATES IN A POINT TAKE IT FASTER.",
		"BOTH TEAMS IN A POINT: CONTESTED. CLEAR IT OUT!",
		"EVERY POINT YOUR TEAM HOLDS SCORES. KILLS DON'T.",
		"A, B AND C ON YOUR HUD SHOW WHO HOLDS EACH POINT.",
	},
	[3] = {
		"RUN OVER THE ENEMY FLAG TO TAKE IT.",
		"BRING IT TO YOUR BASE WHILE YOUR OWN FLAG IS HOME.",
		"KILL THEIR CARRIER: HE DROPS YOUR FLAG.",
		"TOUCH YOUR DROPPED FLAG TO SEND IT HOME.",
		"YOUR HUD SHOWS WHERE EACH FLAG IS.",
	},
}
RFA_HINT_FIRST = 8
RFA_HINT_EVERY = 45
RFA_HINT_FOR = 7
function ui_hud_rfa_mode()	-- the GAME MODE while an Anarchy match plays, else -1
	local anarchy = _GetAnyGlobalSilent("rfa_anarchy")
	local team = _GetAnyGlobalSilent("rfa_anarchy_team")
	local hud = _GetAnyGlobalSilent("rfa_anarchy_hud")
	if anarchy == nil or team == nil or hud == nil or anarchy() ~= 1 then
		return -1
	end
	local playing = hud()
	if not playing then
		return -1
	end
	local mode = team() or 0
	if RFA_MODE_HINTS[mode] == nil then
		return -1
	end
	return mode
end
-- A hint for what the player's doing (else nil: the mode's next): carrying the flag, his own flag taken or dropped,
-- standing in a point (a hint about taking the flag while he carries one read wrong, 2026-12-24).
function ui_hud_rfa_hint_now(mode)
	if mode == 3 then
		local flags = _GetAnyGlobalSilent("rfa_anarchy_flags")
		local team_fn = _GetAnyGlobalSilent("rfa_anarchy_team")
		if flags == nil or team_fn == nil then
			return nil
		end
		local s0, mine0, t0, s1, mine1, t1 = flags()
		local m, team = team_fn()
		if mine0 or mine1 then
			return "YOU HAVE THE FLAG: GET IT TO YOUR BASE. YOUR OWN FLAG MUST BE HOME TO SCORE."
		end
		local own = s0
		if team == 1 then
			own = s1
		end
		if own == 1 then
			return "THEY HAVE YOUR FLAG: KILL THE CARRIER TO MAKE HIM DROP IT."
		elseif own == 2 then
			return "YOUR FLAG IS DOWN: TOUCH IT TO SEND IT HOME."
		end
	elseif mode == 2 then
		local points = _GetAnyGlobalSilent("rfa_anarchy_points")
		if points ~= nil then
			local count, mine = points()
			if mine ~= nil and mine >= 1 then
				return "STAY IN THE RING: TEAMMATES WITH YOU TAKE IT FASTER."
			end
		end
	end
	return nil
end
-- RFA-Mod: Anarchy's kill feed (the HUD's update lines, "update_lines": the loader's kill lines) in the top left
-- corner, as Guerrilla's, the newest line on top (vdo_status_lines' rfa_downward); put back as it was outside a match.
RFA_FEED_X = 36
RFA_FEED_Y = 30
Rfa_feed_home = false	-- (its own anchor, while it's moved: { x, y })
function ui_hud_rfa_feed_place(on)
	if Update_lines == nil or Update_lines.handle == nil or Update_lines.handle == 0 then
		return
	end
	if on and Rfa_feed_home == false then
		local x, y = Update_lines:get_anchor()
		Rfa_feed_home = { x = x or 0, y = y or 0 }
		Update_lines:destroy_clones()
		Update_lines.rfa_downward = true
		Update_lines:set_anchor(RFA_FEED_X, RFA_FEED_Y)
		local log_fn = _GetAnyGlobalSilent("rfa_log")
		if log_fn ~= nil then
			local hx, hy = 0, 0
			if Health_minimap ~= nil and Health_minimap.handle ~= nil and Health_minimap.handle ~= 0 then
				hx, hy = Health_minimap:get_anchor()
			end
			log_fn("ui_hud: the kill feed moved to the top left (its own place " .. (x or 0) .. ", " .. (y or 0) ..
				"; the health group's " .. (hx or 0) .. ", " .. (hy or 0) .. ")")
		end
	elseif not on and Rfa_feed_home ~= false then
		Update_lines:destroy_clones()
		Update_lines.rfa_downward = false
		Update_lines:set_anchor(Rfa_feed_home.x, Rfa_feed_home.y)
		Rfa_feed_home = false
	end
end

function ui_hud_rfa_mode_hints()
	local next_at = -1	-- (seconds into the match; -1: the match not yet started)
	local shown_until = -1
	local count = 0
	local frames = 0
	local last_left = -1
	local elapsed = 0
	local pickup_shown = nil
	while true do
		for i = 1, 6 do
			thread_yield()
		end
		frames = frames + 6
		local mode = ui_hud_rfa_mode()
		local rfa_on_fn = _GetAnyGlobalSilent("rfa_anarchy")
		ui_hud_rfa_feed_place(rfa_on_fn ~= nil and rfa_on_fn() == 1)	-- (Anarchy on: not only while a match plays, so the feed isn't cleared between)
		if mode < 0 then
			next_at, shown_until, count, frames, last_left, elapsed = -1, -1, 0, 0, -1, 0
		else
			local playing, kills, limit, left = rfa_anarchy_hud()
			if left ~= nil and left >= 0 then	-- (the match clock: seconds gone by since we started looking)
				if last_left >= 0 and left < last_left then
					elapsed = elapsed + (last_left - left)
				end
				last_left = left
			else
				elapsed = frames / 60
			end
			if next_at < 0 then
				next_at = elapsed + RFA_HINT_FIRST
			end
			local help_message = Vdo_tutorial_box:new("help_message")
			-- (a weapon pickup in reach: its prompt in the same popup, over the mode's hints while it lasts)
			local pickup, held = nil, 0
			local prompt_fn = _GetAnyGlobalSilent("rfa_pickup_prompt")
			if prompt_fn ~= nil then
				pickup, held = prompt_fn()
			end
			if pickup ~= nil then
				local text = "HOLD [color:#FFD040]E[/color] TO PICK UP THE [color:#FFD040]" .. pickup .. "[/color]"
				if held ~= nil and held > 0 then
					text = text .. "  " .. held .. "%"
				end
				if pickup_shown ~= text then
					help_message:set_visible(true)
					help_message:set_value(text)
					pickup_shown = text
				end
				shown_until = -1
			elseif pickup_shown ~= nil then
				help_message:set_visible(false)
				pickup_shown = nil
			end
			if shown_until >= 0 and elapsed >= shown_until then
				help_message:set_visible(false)
				shown_until = -1
			end
			if elapsed >= next_at and pickup == nil then
				local hints = RFA_MODE_HINTS[mode]
				count = count % #hints + 1
				help_message:set_visible(true)
				help_message:set_value(ui_hud_rfa_hint_now(mode) or hints[count])
				play_ui_sound("UI_M01B_TEXT_POPUP")
				shown_until = elapsed + RFA_HINT_FOR
				next_at = elapsed + RFA_HINT_EVERY
			end
		end
	end
end

-- The newest popup's look: the unlock's own picture (a camo's swatch, a reticle's preview) in place of the fist, at
-- the fist's size; no progress bar (an unlock is whole, and the bar covered the words under the line, 2026-12-24).
function ui_hud_rfa_unlock_look(picture)
	if Achievement_lines == nil or Achievement_lines.ach_data == nil then
		return
	end
	for idx, clone in pairs(Achievement_lines.ach_data) do
		if clone.slot == 1 and clone.item ~= nil and clone.item.handle ~= nil and clone.item.handle ~= 0 then
			local meter = Vdo_base_object:new("meter_grp", clone.item.handle)
			if meter.handle ~= 0 then
				meter:set_visible(false)
			end
			if picture ~= nil and picture ~= "" then
				local icon = Vdo_base_object:new("ach_icon", clone.item.handle)
				if icon.handle ~= 0 then
					local w, h = icon:get_screen_size()
					icon:set_image(picture)
					if w ~= nil and h ~= nil and w > 0 and h > 0 then
						icon:set_screen_size(w, h)
					end
					icon:set_color(255, 255, 255)
				end
			end
		end
	end
end

RFA_UNLOCK_WHERE = "[color:#C8C8C8]AVAILABLE IN THE CUSTOMIZATION MENU"

function ui_hud_rfa_unlock_popups()
	while true do
		for i = 1, 20 do
			thread_yield()
		end
		local line, words, picture = rfa_unlock_popup()
		if line ~= nil and line ~= "" then
			if Achievement_lines == nil then
				debug_print("vint", "[RFA] unlock popup: the HUD has no achievement lines: " .. line .. "\n")
			else
				local text = words or ""
				if text ~= "" then
					text = text .. "\n"
				end
				-- (where to find it, under the description, 2026-12-24)
				text = text .. RFA_UNLOCK_WHERE
				Achievement_lines:update(line, 1, text)
				ui_hud_rfa_unlock_look(picture)
			end
			play_ui_sound("INT_UPGRADE_AVAILABLE")
			for i = 1, 90 do
				thread_yield()
			end
		end
	end
end
