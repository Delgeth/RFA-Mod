function vdo_button_toggle_init()
end

function vdo_button_toggle_cleanup()
end

-- Inherited from Vdo_base_object
Vdo_button_toggle = Vdo_base_object:new_base()

function Vdo_button_toggle:init()
	self.parent_scale = 1.0
end

-- Sets the label of the button object
function Vdo_button_toggle:set_label(new_label)
	local text = Vdo_base_object:new("toggle_text", self.handle)
	
	if text.handle ~= 0 then
		text:set_property("text_tag", new_label)
	end
end

-- Sets the value of the button toggle object
function Vdo_button_toggle:set_value(new_value)
	local value = Vdo_base_object:new("toggle_value", self.handle)
	
	if value.handle ~= 0 then
		value:set_property("text_tag", new_value)
		vdo_button_toggle_rfa_fit(self, value)	-- RFA-Mod
	end
end

-- Sets the width of the button toggle object
function Vdo_button_toggle:set_width(width)
	local techno_text = Vdo_base_object:new("toggle_techno_text", self.handle)
	
	local rand_texts = {
		"ui_hud_small_text1",
		"ui_hud_small_text2",
	}
	
	local rand_idx = rand_int(1, #rand_texts)
	techno_text:set_property("image", rand_texts[rand_idx])

	local value = Vdo_base_object:new("toggle_value", self.handle)
	--get the old value anchor
	local bogus_x, value_y = value:get_property("anchor")
	local value_x = width * 0.75
	value:set_property("anchor", value_x, value_y)
	self.rfa_width = width	-- RFA-Mod: for vdo_button_toggle_rfa_fit
end

-- RFA-Mod: a value too long for the space right of 3/4 of the row (GAME MODE's CAPTURE THE FLAG, TEAM's RED FACTION ran
-- past the row's end into the lobby's cards) starts further left, so it ends 10 inside the row (not left of the row's
-- middle); a short one stays at 3/4. (set_width gave the row's width; without it, nothing changes.)
function vdo_button_toggle_rfa_fit(self, value)
	local width = self.rfa_width
	if width == nil then
		return
	end
	local bogus_x, value_y = value:get_property("anchor")
	local value_width, bogus_h = value:get_property("screen_size")
	local value_x = width * 0.75
	if value_width ~= nil and value_x + value_width > width - 10 then
		value_x = width - 10 - value_width
		if value_x < width * 0.5 then
			value_x = width * 0.5
		end
	end
	value:set_property("anchor", value_x, value_y)
end

-- Sets the highlighted state of the button to on or off (will eventually have grayed out here too)
function Vdo_button_toggle:set_highlight(is_highlighted, icon_visible)
	local value = Vdo_base_object:new("toggle_value", self.handle)
	local text = Vdo_base_object:new("toggle_text", self.handle)
	local bg = Vdo_base_object:new("toggle_background", self.handle)
	local techno_text = Vdo_base_object:new("toggle_techno_text", self.handle)
	local text_x,text_y = text:get_property("anchor")
	if is_highlighted then
		bg:set_property("visible", false)
		techno_text:set_property("visible", false)
		text:set_property("text_scale", 0.7, 0.7)
		value:set_property("text_scale", 0.7, 0.7)
		vdo_button_toggle_rfa_fit(self, value)	-- RFA-Mod
		text:set_property("alpha", 1)
		value:set_property("alpha", 1)
		value:set_property("tint", COLOR_HIGHLIGHT_TEXT.R, COLOR_HIGHLIGHT_TEXT.G, COLOR_HIGHLIGHT_TEXT.B)
		text:set_property("tint", COLOR_HIGHLIGHT_TEXT.R, COLOR_HIGHLIGHT_TEXT.G, COLOR_HIGHLIGHT_TEXT.B)
		
		text_x = 38
		if is_pc() and icon_visible ~= true then
			text_x = 10
		end
		if not is_pc() and icon_visible == false then
			text_x = 10
		end
		text:set_property("anchor", text_x, text_y)
	else
		bg:set_property("visible", true)
		techno_text:set_property("visible", true)
		text:set_property("text_scale", 0.6, 0.6)
		value:set_property("text_scale", 0.6, 0.6)
		vdo_button_toggle_rfa_fit(self, value)	-- RFA-Mod
		text:set_property("alpha", 0.5)
		value:set_property("alpha", 0.5)
		bg:set_property("alpha", 1)
		bg:set_property("tint", 40,40,40)
		value:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("anchor", 10, text_y)
		text_x,text_y = techno_text:get_property("anchor")
		local bogus_width,bg_height = bg:get_property("screen_size")
		local value_x,value_y = value:get_property("anchor")
		local value_width,value_height = value:get_property("screen_size")
		local adjusted_width = value_x + value_width + 3
		--set the background image width and height
		bg:set_property("screen_size", adjusted_width * self.parent_scale, bg_height)
		local bg_x,bg_y = bg:get_property("anchor")
		local adjusted_x = bg_x + adjusted_width + 3
		techno_text:set_property("anchor", adjusted_x, text_y)
		techno_text:set_property("visible", true)
		techno_text:set_property("alpha", 0.14)
		self.parent_scale = 1.0
	end
end

-- Sets the enabled state of the button to on or off
function Vdo_button_toggle:set_enabled(enabled)
	local value = Vdo_base_object:new("toggle_value", self.handle)
	local text = Vdo_base_object:new("toggle_text", self.handle)
	local bg = Vdo_base_object:new("toggle_background", self.handle)
	local techno_text = Vdo_base_object:new("toggle_techno_text", self.handle)
	local text_x,text_y = text:get_property("anchor")
	
	if enabled then
		text:set_property("text_scale", 0.6, 0.6)
		text:set_property("alpha", 0.5)
		value:set_property("alpha", 0)
		bg:set_property("alpha", 1)
		value:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("anchor", 10, text_y)
		text_x,text_y = techno_text:get_property("anchor")
		local bogus_width,bg_height = bg:get_property("screen_size")
		local value_x,value_y = value:get_property("anchor")
		local value_width,value_height = value:get_property("screen_size")
		local adjusted_width = value_x + 3
		--set the background image width and height
		bg:set_property("screen_size", adjusted_width, bg_height)
		techno_text:set_property("visible", false)
	else
		bg:set_property("alpha", 0.08)
		text:set_property("alpha", 0.1)
		value:set_property("alpha", 0.1)
		techno_text:set_property("visible", true)
		techno_text:set_property("alpha", 0.08)
		value:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
		text:set_property("anchor", 10, text_y)
	end
end

function Vdo_button_toggle:get_text_width()
	local bg = Vdo_base_object:new("toggle_background", self.handle)
	local bg_w,bg_h = bg:get_property("screen_size")
	return bg_w
end

function Vdo_button_toggle:set_parent_scale( scale_amount )
	self.parent_scale = scale_amount
end

function Vdo_button_toggle:set_header()
	local value = Vdo_base_object:new("toggle_value", self.handle)
	local text = Vdo_base_object:new("toggle_text", self.handle)
	local bg = Vdo_base_object:new("toggle_background", self.handle)
	local techno_text = Vdo_base_object:new("toggle_techno_text", self.handle)
	local text_x,text_y = text:get_property("anchor")
	text:set_property("text_scale", 0.6, 0.6)
	text:set_property("alpha", 1)
	value:set_property("alpha", 0)
	bg:set_property("alpha", 0.8)
	bg:set_property("tint", 100,100,100)
	value:set_property("tint", COLOR_UNHIGHLIGHT_TEXT.R, COLOR_UNHIGHLIGHT_TEXT.G, COLOR_UNHIGHLIGHT_TEXT.B)
	text:set_property("tint", 0,0,0)
	text:set_property("anchor", 10, text_y)
	text_x,text_y = techno_text:get_property("anchor")
	local bogus_width,bg_height = bg:get_property("screen_size")
	local value_x,value_y = value:get_property("anchor")
	local value_width,value_height = value:get_property("screen_size")
	local adjusted_width = value_x + 3
	--set the background image width and height
	bg:set_property("screen_size", adjusted_width, bg_height)
	techno_text:set_property("visible", true)
end
