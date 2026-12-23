local NUM_LINES = 3
local NUM_WIDGETS = 3

-- Magoo states
local MAGOO_STATE_INACTIVE		= 0
local MAGOO_STATE_UPDATING		= 1
local MAGOO_STATE_RELOADING	= 2

local DEFAULT_FADE_DELAY_SEC		= 5
local DEFAULT_SUB_DELAY_SEC		= 15

local WIDGET_TYPE_TEXT				= 0
local WIDGET_TYPE_X_OF_Y			= 1
local WIDGET_TYPE_TIMER				= 2
local WIDGET_TYPE_METER				= 3
local WIDGET_TYPE_PERCENT			= 4
local WIDGET_TYPE_DAMAGE_CONTROL = 5

local BANNER_UPDATE_NONE			= 0
local BANNER_UPDATE_SUB_ONLY		= 1
local BANNER_UPDATE_SILENT			= 2
local BANNER_UPDATE_NORMAL			= 3

local BANNER_MAX_ALPHA				= 0.8
local SUB_BANNER_MAX_ALPHA			= 0.67

local Wrecking_crew_score_bonus_message = ""

function vdo_magoo_init()
end

function vdo_magoo_cleanup()
end

Vdo_magoo = Vdo_base_object:new_base()

function Vdo_magoo:init()
	-- save out some commonly used objects
	self.magoo_banner = Vdo_base_object:new("magoo_banner", self.handle)
	self.banner_text = Vdo_base_object:new("banner_text", self.handle)
	self.sub_banner_text = Vdo_base_object:new("sub_banner_text", self.handle)
	self.banner_text_slide_in_anim = Vdo_anim_object:new("banner_text_slide_in_anim", self.handle)
	self.banner_text_fade_out_anim = Vdo_anim_object:new("banner_text_fade_out_anim", self.handle)
	self.banner_text_fade_out_tween = Vdo_tween_object:new("banner_text_fade_out_alpha_twn", self.handle)
	self.sub_banner_tween = Vdo_tween_object:new("sub_banner_text_alpha_twn_2", self.handle)
	
	self.magoo_score_group = Vdo_base_object:new("magoo_score_group", self.handle)
	self.magoo_score_value = Vdo_base_object:new("magoo_score_value", self.handle)
	self.magoo_highscore_value = Vdo_base_object:new("magoo_highscore_value", self.handle)
	self.magoo_score_message = Vdo_base_object:new("magoo_score_message", self.handle)
	self.magoo_score_message_anim = Vdo_anim_object:new("magoo_score_message_anim", self.handle)
	
	self.magoo_friend_score_value = Vdo_base_object:new("highscore_value", self.handle)
	self.magoo_friend_score_name = Vdo_base_object:new("highscore_name", self.handle)
	
	-- We need a thread handle to delay the fade-out animation
	self.fade_out_thread_handle = INVALID_THREAD_HANDLE

	-- Stop the anims
	self.banner_text_slide_in_anim:stop()
	self.banner_text_fade_out_anim:stop()

	-- Assign tween callbackss
	self.banner_text_fade_in_twn = Vdo_tween_object:new("banner_text_blink_tint_twn", self.handle)
	self.banner_text_fade_out_twn = Vdo_tween_object:new("banner_text_fade_out_alpha_twn", self.handle)
	self.banner_text_fade_out_twn:set_start_event("vdo_magoo_fade_out_start_callback", self.handle)

	-- set the banner group to alpha 0 to start
	self.magoo_banner:set_alpha(0)
	self.sub_banner_text:set_alpha(0)

	-- Starts off with no alpha
	self.banner_faded_in = false

	-- for storing the heights of each magoo line, and where the top line should go
	self.line_heights = {}
	self.magoo_top_line_y = 32

	self.banner_sticky = false

	self.visible = false
	
	self.stat_objects = {}
	self.icon_objects = {}
	for i = 1, NUM_WIDGETS do
		self.stat_objects[i] = Vdo_stat_widget:new("magoo_meter_" .. i, self.handle)
		self.icon_objects[i] = Vdo_icon_widget:new("magoo_icons_" .. i, self.handle)
	end
	
	self.magoo_updates_grp = Vdo_base_object:new("magoo_updates_grp", self.handle)

	-- RFA-Mod: the hives counter (on an Extermination level; the thread checks)
	self.rfa_hives_shown = -1
	vdo_magoo_rfa_stop_hive_thread()
	Rfa_hive_magoo = self
	Rfa_hive_thread = thread_new("vdo_magoo_rfa_hive_thread") or false
	-- RFA-Mod: Anarchy's pickup line, under the crosshairs
	vdo_magoo_rfa_stop_pickup_thread()
	Rfa_pickup_thread = thread_new("vdo_magoo_rfa_pickup_thread") or false
end

function Vdo_magoo:cleanup()
	-- Kill any active thread when the magoo's destroyed
	self:kill_fade_out_anim()
	-- RFA-Mod: and the hives counter's
	if Rfa_hive_magoo == self then
		vdo_magoo_rfa_stop_hive_thread()
		vdo_magoo_rfa_stop_pickup_thread()
		Rfa_hive_magoo = false
	end
end

-- RFA-Mod: Anarchy's pickup line. Anarchy's kill feed shows kills only; ammo, weapon pickups and the HUD's other
-- messages (the loader's rfa_anarchy_pickup: the latest, and how long ago in ms) show just under the crosshairs instead,
-- for RFA_PICKUP_MS (fading out over the last RFA_PICKUP_FADE_MS), on a copy of the HUD's reload prompt (ui_hud's
-- "reload_message") in its reticule group ("reticule_grp", which sits on the crosshairs).
Rfa_pickup_thread = false
Rfa_pickup_line = false
local RFA_PICKUP_MS = 2500
local RFA_KILL_XP_MS = 1500	-- RFA-Mod: how long a kill's XP shows
local RFA_PICKUP_FADE_MS = 500
local RFA_PICKUP_BELOW = 120

function vdo_magoo_rfa_stop_pickup_thread()
	if Rfa_pickup_thread ~= false and Rfa_pickup_thread ~= nil and Rfa_pickup_thread ~= INVALID_THREAD_HANDLE then
		thread_kill(Rfa_pickup_thread)
	end
	Rfa_pickup_thread = false
	if Rfa_pickup_line ~= false and Rfa_pickup_line ~= nil and Rfa_pickup_line ~= 0 then
		vint_set_property(Rfa_pickup_line, "visible", false)
	end
end

function vdo_magoo_rfa_pickup_line()
	if Rfa_pickup_line ~= false and Rfa_pickup_line ~= nil and Rfa_pickup_line ~= 0 then
		return Rfa_pickup_line
	end
	local hud = vint_document_find("ui_hud")
	if hud == nil or hud == 0 then
		return false
	end
	local prompt = vint_object_find("reload_message", 0, hud)
	local group = vint_object_find("reticule_grp", 0, hud)
	if prompt == nil or prompt == 0 or group == nil or group == 0 then
		return false
	end
	local line = vint_object_clone(prompt, group)
	if line == nil or line == 0 then
		return false
	end
	Rfa_pickup_line = line
	vint_set_property(line, "visible", false)
	return line
end

-- RFA-Mod: in Anarchy the game's own respawn countdown (ui_hud's "ruin_countdown": "RESPAWN IN..." and the number, with
-- its blips) stays hidden: it came only once the death camera was over, so it showed for a moment after the respawn,
-- and its blips didn't match the countdown that shows (the loader's, on the subtitle line, with blips of its own).
-- ui_hud's countdown update (ui_hud_countdown_update) is wrapped once the HUD's there (again if the HUD's script ran
-- again), and the countdown's hidden as well each tick.
Rfa_hud_countdown_original = false

function vdo_magoo_rfa_hud_countdown(di_h, event_type)
	if vdo_magoo_rfa_is_anarchy() then
		vdo_magoo_rfa_hide_hud_countdown()
		return
	end
	if Rfa_hud_countdown_original ~= false then
		Rfa_hud_countdown_original(di_h, event_type)
	end
end

function vdo_magoo_rfa_hide_hud_countdown()
	local hud = vint_document_find("ui_hud")
	if hud == nil or hud == 0 then
		return
	end
	local countdown = vint_object_find("ruin_countdown", 0, hud)
	if countdown ~= nil and countdown ~= 0 then
		vint_set_property(countdown, "visible", false)
	end
end

function vdo_magoo_rfa_wrap_hud_countdown()
	local hud = vint_document_find("ui_hud")
	if hud == nil or hud == 0 then
		return	-- (no HUD: its function isn't there either, and reading a global never set is an error)
	end
	if ui_hud_countdown_update ~= vdo_magoo_rfa_hud_countdown then
		Rfa_hud_countdown_original = ui_hud_countdown_update
		ui_hud_countdown_update = vdo_magoo_rfa_hud_countdown
	end
end

-- RFA-Mod: no lives and no teammates' cards in Anarchy: ui_hud's MP_health (its "mp_lives_group", the LIVES count, and
-- "mp_health_grp", the other players' portraits and health) stays hidden. ui_hud_mp_health_apply_update shows them as
-- the game updates them, so it's wrapped (as the countdown's is), and they're hidden each tick as well.
Rfa_hud_mp_health_original = false

function vdo_magoo_rfa_hide_mp_health()
	local hud = vint_document_find("ui_hud")
	if hud == nil or hud == 0 then
		return
	end
	for i, name in ipairs({"mp_lives_group", "mp_health_grp"}) do
		local object = vint_object_find(name, 0, hud)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "visible", false)
		end
	end
end

function vdo_magoo_rfa_hud_mp_health(data)
	if Rfa_hud_mp_health_original ~= false then
		Rfa_hud_mp_health_original(data)
	end
	if vdo_magoo_rfa_is_anarchy() then
		vdo_magoo_rfa_hide_mp_health()
	end
end

function vdo_magoo_rfa_wrap_hud_mp_health()
	local hud = vint_document_find("ui_hud")
	if hud == nil or hud == 0 then
		return
	end
	if ui_hud_mp_health_apply_update ~= vdo_magoo_rfa_hud_mp_health then
		Rfa_hud_mp_health_original = ui_hud_mp_health_apply_update
		ui_hud_mp_health_apply_update = vdo_magoo_rfa_hud_mp_health
	end
end

function vdo_magoo_rfa_pickup_thread()
	local shown = ""
	while true do
		delay(0.1)
		vdo_magoo_rfa_wrap_hud_countdown()
		vdo_magoo_rfa_wrap_hud_mp_health()
		if vdo_magoo_rfa_is_anarchy() then
			vdo_magoo_rfa_hide_hud_countdown()
			vdo_magoo_rfa_hide_mp_health()
		end
		local line = false
		if rfa_anarchy_pickup ~= nil and vdo_magoo_rfa_is_anarchy() then
			line = vdo_magoo_rfa_pickup_line()
		end
		if line ~= false then
			local text, age = rfa_anarchy_pickup()
			if rfa_anarchy_kill_xp ~= nil then
				-- (a kill takes the line for a moment: the XP it gave, "+100 XP", in blue)
				local xp, xp_age = rfa_anarchy_kill_xp()
				if xp ~= nil and xp > 0 and xp_age ~= nil and xp_age >= 0 and xp_age < RFA_KILL_XP_MS then
					text = "[color:#3C8CFF]+" .. xp .. " XP"
					age = xp_age + RFA_PICKUP_MS - RFA_KILL_XP_MS	-- (its fade at its own end)
				end
			end
			if rfa_anarchy_progress ~= nil then
				-- (a level gained in the match takes the line for a while: "LEVEL UP!", in blue)
				local level, into, need, salvage, up_age, up_to = rfa_anarchy_progress()
				if up_age ~= nil and up_age >= 0 and up_age < RFA_PICKUP_MS then
					text = "[color:#3C8CFF]LEVEL UP!   LEVEL " .. up_to
					age = up_age
				end
			end
			if text ~= nil and text ~= "" and age ~= nil and age >= 0 and age < RFA_PICKUP_MS then
				if text ~= shown then
					shown = text
					vint_set_property(line, "text_tag", text)
					local w, h = vint_get_property(line, "screen_size")
					vint_set_property(line, "anchor", -(w or 0) / 2, RFA_PICKUP_BELOW)	-- (centred, under the crosshairs)
				end
				local alpha = 1
				if age > RFA_PICKUP_MS - RFA_PICKUP_FADE_MS then
					alpha = (RFA_PICKUP_MS - age) / RFA_PICKUP_FADE_MS
				end
				vint_set_property(line, "alpha", alpha)
				vint_set_property(line, "visible", true)
			else
				shown = ""
				vint_set_property(line, "visible", false)
			end
		end
	end
end

-- RFA-Mod: on an Extermination level (the loader's rfa_is_extermination_level) the magoo's first X of Y line shows the
-- hives destroyed: rfa_extermination_hives_destroyed() of rfa_extermination_hive_target(), with map_icon_destroy. The
-- game draws no enemies counter there (endless spawning hides it), and the loader counts the hives, not the game: so a
-- thread, started with the magoo, draws the line and keeps it shown, and draws it again when the count changes. Lines the
-- game sends for it (its enemies counter, or hiding it) are drawn as the hives instead.
-- (false, not nil: the game's Lua won't make a global with a nil value, and then the whole file fails to load)
Rfa_hive_magoo = false
Rfa_hive_thread = false
local RFA_HIVE_LINE = 1

function vdo_magoo_rfa_stop_hive_thread()
	if Rfa_hive_thread ~= false and Rfa_hive_thread ~= nil and Rfa_hive_thread ~= INVALID_THREAD_HANDLE then
		thread_kill(Rfa_hive_thread)
	end
	Rfa_hive_thread = false
end

function vdo_magoo_rfa_is_extermination()
	return rfa_is_extermination_level ~= nil and rfa_extermination_hives_destroyed ~= nil and rfa_extermination_hive_target ~= nil
		and rfa_is_extermination_level() == true and rfa_extermination_hive_target() > 0
end

function Vdo_magoo:rfa_draw_hives()
	local destroyed = rfa_extermination_hives_destroyed()
	local target = rfa_extermination_hive_target()
	self.rfa_hives_shown = destroyed
	-- The line shown as set_line_visible shows an X of Y line: its icon widget, not its meter.
	self.stat_objects[RFA_HIVE_LINE]:set_visible(false)
	self.icon_objects[RFA_HIVE_LINE]:set_visible(true)
	local grp_x, grp_y = self.magoo_updates_grp:get_property("anchor")
	if mp_is_multiplayer() then
		self.magoo_updates_grp:set_property("anchor", grp_x, 515)
	else
		self.magoo_updates_grp:set_property("anchor", grp_x, 462)
	end
	self.icon_objects[RFA_HIVE_LINE]:draw(destroyed, target, "map_icon_destroy", "HIVES DESTROYED")
end

-- RFA-Mod: Anarchy (the loader's rfa_anarchy_hud): the same line shows the player's kills of the kill limit, and the
-- time left after its label.
function vdo_magoo_rfa_is_anarchy()
	if rfa_anarchy_hud == nil then
		return false
	end
	local playing = rfa_anarchy_hud()
	return playing == true
end

function Vdo_magoo:rfa_draw_anarchy()
	local playing, kills, limit, seconds = rfa_anarchy_hud()
	self:set_visible(true)	-- (no objective keeps the magoo up in Anarchy: it's up for the round timer)
	-- Only Anarchy's: the kills line (widget 1) and the round timer (the text line); Infestation's other lines, meters
	-- and its timer line off (they showed "5/6 DEFAULT" and a stray meter, dep136)
	for i = 1, NUM_WIDGETS do
		self.stat_objects[i]:set_visible(false)
		if i ~= RFA_HIVE_LINE then
			self.icon_objects[i]:set_visible(false)
		end
	end
	self.icon_objects[RFA_HIVE_LINE]:set_visible(true)
	local grp_x, grp_y = self.magoo_updates_grp:get_property("anchor")
	self.magoo_updates_grp:set_property("anchor", grp_x, 515)
	self.icon_objects[RFA_HIVE_LINE]:draw(kills, limit, "map_icon_skull", "KILLS")	-- (a skull: kills)
	local timer_line = Vdo_magoo_line:new("magoo_line_2", self.handle)
	timer_line:set_visible(false)
	local text_line = Vdo_magoo_line:new("magoo_line_1", self.handle)
	local respawn = -1
	if rfa_anarchy_respawn ~= nil then
		respawn = rfa_anarchy_respawn()
	end
	vdo_magoo_rfa_respawn_countdown(respawn)
	if seconds ~= nil and seconds >= 0 then
		local s = seconds % 60
		local m = (seconds - s) / 60
		text_line:update(WIDGET_TYPE_TEXT, "TIME LEFT  " .. m .. (s < 10 and ":0" or ":") .. s)
		text_line:set_visible(true)
	else
		text_line:set_visible(false)
	end
	-- No lives in Anarchy (the HUD's Infestation lives counter)
	local hud = vint_document_find("ui_hud")
	if hud ~= nil and hud ~= 0 then
		local lives = vint_object_find("mp_lives_group", 0, hud)
		if lives ~= nil and lives ~= 0 then
			vint_set_property(lives, "visible", false)
		end
		-- The compass, off if MATCH OPTIONS says so (the loader's rfa_anarchy_compass; on, the HUD's own rules)
		if rfa_anarchy_compass ~= nil and rfa_anarchy_compass() == false then
			local compass = vint_object_find("compass_group", 0, hud)
			if compass ~= nil and compass ~= 0 then
				vint_set_property(compass, "visible", false)
			end
		end
	end
end

-- RFA-Mod: Anarchy's respawn wait on the HUD's countdown (the wave start timer, ui_hud's "ruin_countdown"): shown
-- while the player waits to come back (rfa_anarchy_respawn), hidden otherwise.
local Rfa_respawn_countdown = nil
local Rfa_respawn_shown = false

function vdo_magoo_rfa_respawn_countdown(seconds)
	if Rfa_respawn_countdown == nil then
		local hud = vint_document_find("ui_hud")
		if hud == nil or hud == 0 or vint_object_find("ruin_countdown", 0, hud) == 0 then
			return
		end
		Rfa_respawn_countdown = Vdo_countdown:new("ruin_countdown", 0, hud)
	end
	if seconds ~= nil and seconds > 0 then
		Rfa_respawn_countdown:update(0, seconds, "RESPAWN IN... ")
		Rfa_respawn_shown = true
	elseif Rfa_respawn_shown then
		Rfa_respawn_countdown:update(-1, 0, "")
		Rfa_respawn_shown = false
	end
end

function vdo_magoo_rfa_hive_thread()
	while true do
		delay(0.5)
		local magoo = Rfa_hive_magoo
		if magoo ~= false and magoo ~= nil and vdo_magoo_rfa_is_anarchy() then
			magoo:rfa_draw_anarchy()
		elseif magoo ~= false and magoo ~= nil and vdo_magoo_rfa_is_extermination() then
			if magoo.rfa_hives_shown ~= rfa_extermination_hives_destroyed() then
				magoo:rfa_draw_hives()
			else
				magoo.icon_objects[RFA_HIVE_LINE]:set_visible(true)
				magoo.stat_objects[RFA_HIVE_LINE]:set_visible(false)
			end
		end
	end
end

function Vdo_magoo:update_main(magoo_state, banner_sticky, banner_text, banner_fade_out, banner_manual_update, visible, banner_time, sub_banner_time, closest_wc_friend, closest_wc_friend_score)

	if magoo_state == MAGOO_STATE_INACTIVE then
		-- Check for anim out playing?
		self:set_visible(false)
		
		-- Make sure the banner text is cleared so the banner updates will work later when it's active again
		self:update_banner("", BANNER_UPDATE_SILENT, false, false)
		return

	elseif magoo_state == MAGOO_STATE_RELOADING then
		-- Lines start off invisible until their first update
		for i = 1, NUM_WIDGETS do
			self:set_line_visible(i, false)
		end
		local magoo_text = Vdo_magoo_line:new( "magoo_line_1", self.handle )
		local magoo_timer = Vdo_magoo_line:new( "magoo_line_2", self.handle )
		magoo_text:set_visible(false)
		magoo_timer:set_visible(false)
	end
	
	if sub_banner_time ~= nil then
		self.sub_banner_tween:set_property( "start_time", sub_banner_time )
	else
		self.sub_banner_tween:set_property( "start_time", DEFAULT_SUB_DELAY_SEC )
	end

	-- visibility is now determined by a state set by code.  used in MP to hide the Magoo..
	-- ..when the scoreboard is up
	self:set_visible(visible)

	-- Sticky means it doesn't fade out
	local old_banner_sticky = self.banner_sticky
	self.banner_sticky = banner_sticky

	local current_banner_txt = self.banner_text:get_text()

	-- Update the banner if the text changed or the banner just just turned sticky
	local update_banner = (current_banner_txt ~= banner_text) or (banner_sticky and not old_banner_sticky)

	local banner_update_type = BANNER_UPDATE_NONE

	if not banner_manual_update then
		-- We should only throw up the sub-banner reminder, not the full shebang
		banner_update_type = BANNER_UPDATE_SUB_ONLY

	elseif current_banner_txt ~= banner_text then
		-- We want the whole shebang if the text changes
		banner_update_type = BANNER_UPDATE_NORMAL

	elseif banner_sticky and not old_banner_sticky then
		-- We only want sound when the banner is updated with new text
		banner_update_type = BANNER_UPDATE_SILENT
	end

	if banner_update_type ~= BANNER_UPDATE_NONE then
		self:update_banner(banner_text, banner_update_type, banner_sticky, old_banner_sticky)
	end

	if banner_sticky then
		-- Stop the anim
		self:kill_fade_out_anim()
		
	elseif banner_update_type ~= BANNER_UPDATE_NONE or old_banner_sticky then
		-- We need to fade out the magoo eventually if it's not sticky
		if banner_time ~= nil then
			self:start_fade_out_anim(banner_update_type, banner_time, banner_fade_out)
		else
			self:start_fade_out_anim(banner_update_type, DEFAULT_FADE_DELAY_SEC, banner_fade_out)
		end
	end
	
	self:update_friend_score( closest_wc_friend, closest_wc_friend_score )
end

function Vdo_magoo:set_line_visible( line_index, visible, widget_type )

	local magoo_text = Vdo_magoo_line:new( "magoo_line_1", self.handle )
	local magoo_timer = Vdo_magoo_line:new( "magoo_line_2", self.handle )

	if widget_type == WIDGET_TYPE_TEXT then
		magoo_text:set_visible(visible)
	end

	if widget_type == WIDGET_TYPE_TIMER then
		magoo_timer:set_visible(visible)
	end
	
	local magoo_stat = self.stat_objects[line_index]
	magoo_stat:set_visible(visible)

	local magoo_icon = self.icon_objects[line_index]
	magoo_icon:set_visible(visible)
	
	local grp_x,grp_y = self.magoo_updates_grp:get_property("anchor")
	if mp_is_multiplayer() then
		self.magoo_updates_grp:set_property( "anchor", grp_x, 515)
	else
		self.magoo_updates_grp:set_property( "anchor", grp_x, 462)
	end
	
end

function Vdo_magoo:set_top_line_banner()
	local magoo_top_line = Vdo_base_object:new("magoo_top_line", self.handle)
	local magoo_banner = Vdo_base_object:new("magoo_banner", self.handle)

	-- if line 1 is hidden, then all lines are hidden...
	-- make the banner appear at designated height
	if self.line_heights[1] == 0 then
		magoo_top_line:set_visible(false)
		magoo_top_line:set_anchor(-11, -125)
	else
		magoo_top_line:set_visible(true)
		magoo_top_line:set_anchor(-11, self.magoo_top_line_y - 8)
	end
end

function Vdo_magoo:update_banner(new_text, update_type)
	--self.old_text = self.banner_text:get_text()

	if new_text ~= self.old_text then
		self.banner_text:set_text(new_text)
		self.sub_banner_text:set_text(new_text)

		-- align the junk text to the left and right
		local banner_text_width, banner_text_height = self.banner_text:get_screen_size()
		local banner_bg = Vdo_base_object:new( "banner_bg" )
		banner_bg:set_color( 0, 0, 0 )
		local adjusted_width = banner_text_width + 20
		banner_bg:set_property( "scale", adjusted_width, 36 )
		
		local corner_tween = Vdo_tween_object:new("bracket_nw_anchor_twn_1")
		corner_tween:set_property("start_value",(-1*(adjusted_width*0.5)) + 20,-20)
		corner_tween:set_property("end_value",(-1*(adjusted_width*0.5)) + 26,-4)
		
		corner_tween = Vdo_tween_object:new("bracket_ne_anchor_twn_1")
		corner_tween:set_property("start_value",((adjusted_width*0.5)),-20)
		corner_tween:set_property("end_value",((adjusted_width*0.5)) - 30,-4)
		
		corner_tween = Vdo_tween_object:new("bracket_se_anchor_twn_1")
		corner_tween:set_property("start_value",((adjusted_width*0.5)),48)
		corner_tween:set_property("end_value",((adjusted_width*0.5)) - 28,15)
		
		corner_tween = Vdo_tween_object:new("bracket_sw_anchor_twn_1")
		corner_tween:set_property("start_value",(-1*(adjusted_width*0.5)) + 20,48)
		corner_tween:set_property("end_value",(-1*(adjusted_width*0.5)) + 26,15)
	end
	
	if new_text ~= "" and new_text ~= " " and (update_type == BANNER_UPDATE_NORMAL or update_type == BANNER_UPDATE_SILENT) then
		-- Play the slide in anims for the main banner
		self:start_banner_fade_in_anim()
		self.sub_banner_text:set_alpha(0)
		self.visible = true
		
		if update_type == BANNER_UPDATE_NORMAL then
			-- Play a sound for normal update
			play_ui_sound("INT_OBJECTIVE_HEADER")
		end
	else
		-- Kill all the anims and hide the banner
		self.banner_text_slide_in_anim:stop()
		self:kill_fade_out_anim()
		self.magoo_banner:set_alpha(0)
		if rf4_wrecking_crew_is_initialized() then
			self.sub_banner_text:set_alpha(0)	
		else
			if self.old_text ~= nil or self.old_text ~= "" then
				self.sub_banner_text:set_alpha(0.67)	
			end
		end
		self.visible = false
	end
	
	self.old_text = new_text
end

function Vdo_magoo:update_line(visible, line_index, widget_type, label_value, ...)
	-- RFA-Mod: on an Extermination level the hives line is ours (anything but text and timers sent for it)
	if line_index == RFA_HIVE_LINE and widget_type ~= WIDGET_TYPE_TEXT and widget_type ~= WIDGET_TYPE_TIMER and vdo_magoo_rfa_is_anarchy() then
		self:rfa_draw_anarchy()	-- RFA-Mod: Anarchy's kills line
		return
	end
	if line_index == RFA_HIVE_LINE and widget_type ~= WIDGET_TYPE_TEXT and widget_type ~= WIDGET_TYPE_TIMER and vdo_magoo_rfa_is_extermination() then
		self:rfa_draw_hives()
		return
	end
	self:set_line_visible(line_index, visible, widget_type)

	if not visible then
		-- Nothing else to update
		return
	end
	
	--debug_print("vint","label_value = "..label_value)
	--local current_magoo_line = self.line_objects[line_index]
	local current_magoo_stat = self.stat_objects[line_index]
	local current_magoo_icon = self.icon_objects[line_index]
	local magoo_text = Vdo_magoo_line:new( "magoo_line_1", self.handle )
	local magoo_timer = Vdo_magoo_line:new( "magoo_line_2", self.handle )

	local args = {...}
	if widget_type == WIDGET_TYPE_TEXT then
		magoo_text:update(widget_type, label_value, ...)
		current_magoo_stat:set_visible(false)
		current_magoo_icon:set_visible(false)
	end
	if widget_type == WIDGET_TYPE_TIMER then
		magoo_timer:update(widget_type, label_value, ...)
		current_magoo_stat:set_visible(false)
		current_magoo_icon:set_visible(false)
	end
	if widget_type == WIDGET_TYPE_METER then
		current_magoo_stat:update( args[1], args[5], label_value )
		current_magoo_icon:set_visible(false)
	end
	if widget_type == WIDGET_TYPE_PERCENT then
		current_magoo_stat:update( args[1], "map_icon_destroy", label_value )
		current_magoo_icon:set_visible(false)
	end
	if widget_type == WIDGET_TYPE_X_OF_Y then
		local current_value = args[1]
		local max_value = args[2]
		if args[3] == "map_icon_alien_head" and (vdo_magoo_rfa_is_extermination() or vdo_magoo_rfa_is_anarchy()) then
			current_magoo_icon:set_visible(false)	-- RFA-Mod: no enemies counter on an Extermination level
		else
			current_magoo_icon:draw( current_value, max_value, args[3], label_value )
		end
		current_magoo_stat:set_visible(false)
	end

end

function Vdo_magoo:update_score( new_value, new_message, new_highscore )
	if new_value ~= nil and new_value >= 0 then
		self.magoo_score_group:set_visible( true )
		self.magoo_score_value:set_text( add_commas_to_int( new_value ) )
		if new_highscore ~= nil and new_highscore > new_value then
			self.magoo_highscore_value:set_text( add_commas_to_int( new_highscore ) )
		else
			self.magoo_highscore_value:set_text( add_commas_to_int( new_value ) )
		end
	else
		self.magoo_score_group:set_visible( false )
	end
	
	if new_message == "" or new_message == nil then
		self.magoo_score_message:set_text("")
		Wrecking_crew_score_bonus_message = ""
		self.magoo_score_message:set_visible(false)
		self.magoo_score_message:set_alpha( 0.0 )

	elseif new_message ~= Wrecking_crew_score_bonus_message then
		debug_print("vint","new_message = "..var_to_string(new_message))
		self.magoo_score_message:set_text( new_message )
		self.magoo_score_message:set_visible(true)
		self.magoo_score_message:set_alpha( 1.0 )
		self.magoo_score_message_anim:play()
		Wrecking_crew_score_bonus_message = new_message
	end
end

function Vdo_magoo:update_friend_score( new_name, new_value )
	if new_name ~= nil and new_name ~= "" then
		self.magoo_friend_score_value:set_text(add_commas_to_int(new_value))
		self.magoo_friend_score_name:set_text(new_name)
		self.magoo_friend_score_value:set_visible(true)
		self.magoo_friend_score_name:set_visible(true)
	else
		self.magoo_friend_score_value:set_visible(false)
		self.magoo_friend_score_name:set_visible(false)
	end
end

function Vdo_magoo:start_banner_fade_in_anim()
	-- Make sure the fade out anim is dead
	self:kill_fade_out_anim()

	self.banner_text_slide_in_anim:play()

	self.banner_faded_in = true
end

function Vdo_magoo:kill_fade_out_anim()
	thread_kill(self.fade_out_thread_handle)
	self.fade_out_thread_handle = INVALID_THREAD_HANDLE
	self.banner_text_fade_out_anim:stop()

	-- Clear any event reference
	self.banner_text_fade_out_twn:clear_event_reference()
end

function Vdo_magoo:start_fade_out_anim(update_type, seconds, fade_out)
	-- Kill any previous thread
	self:kill_fade_out_anim()
	
	if update_type == BANNER_UPDATE_SUB_ONLY then
		-- We don't want to show the main banner at all, so kill the main banner fade display
		seconds = 0
		self.magoo_banner:set_alpha(0)
		self.banner_text_fade_out_tween:set_start_value(0)
	else
		self.banner_text_fade_out_tween:set_start_value(BANNER_MAX_ALPHA)
	end
	
	-- Set the sub banner to fade out or not
	self.sub_banner_tween:set_end_value(fade_out and 0 or SUB_BANNER_MAX_ALPHA)
	if self.visible == true then
		self.visible = false
		-- Set the event reference
		self.banner_text_fade_out_twn:set_event_reference(self)
		self.fade_out_thread_handle = thread_new("vdo_magoo_fade_out_thread", self.banner_text_fade_out_anim.handle, seconds)
	end
end

function vdo_magoo_fade_out_thread(anim_handle, seconds)
	delay(seconds)
	-- We're passed in the object's handle directly, so we can bypass the normal name lookup
	local fade_out_anim = Vdo_anim_object:new_base(anim_handle)
	fade_out_anim:play()
end

function vdo_magoo_fade_out_start_callback(tween_h, event, ref)
	ref.banner_faded_in = false
end