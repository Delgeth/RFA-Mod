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
end

function Vdo_magoo:cleanup()
	-- Kill any active thread when the magoo's destroyed
	self:kill_fade_out_anim()
	-- RFA-Mod: and the hives counter's
	if Rfa_hive_magoo == self then
		vdo_magoo_rfa_stop_hive_thread()
		Rfa_hive_magoo = false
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

function vdo_magoo_rfa_hive_thread()
	while true do
		delay(0.5)
		local magoo = Rfa_hive_magoo
		if magoo ~= false and magoo ~= nil and vdo_magoo_rfa_is_extermination() then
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
		if args[3] == "map_icon_alien_head" and vdo_magoo_rfa_is_extermination() then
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