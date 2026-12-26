local Hint_bar
local CURRENT_MODE = 0
local MODE_ANARCHY = 1
local MODE_TEAM_ANARCHY = 2
local MODE_BAGMAN = 3
local MODE_TEAM_BAGMAN = 4
local MODE_CTF = 5
local MODE_DAMAGE_CONTROL = 6
local MODE_SIEGE = 7
local INFO_SPACING = 10

local Input_tracker
local Exit_screen_thread_handle = INVALID_THREAD_HANDLE

local Screen_data = {
	mode_name = "MENU_INFESTATION",
	mode_icons = {},
	mode_icon_info = {},
	mode_info = {}
}

-- RFA-Mod: Anarchy (the loader's rfa_anarchy; main menu > Multiplayer > Anarchy) has RFG's own lines here: its name,
-- its description (RFG's MENU_MP_MODE_ANARCHY_DESC) and its rules (MENU_ANARCHY_INFO_1 and _2), then the match's
-- limits, in place of the Infestation level's objective lines (rf4_mp_pregame.xtbl).
function ui_mp_pregame_rfa_anarchy()
	if rfa_anarchy == nil or rfa_anarchy() ~= 1 or rfa_anarchy_hud == nil then
		return false
	end
	local playing, kills, limit, seconds, deaths, bot_kills, over, minutes = rfa_anarchy_hud()
	local limits = ""
	if limit ~= nil and limit > 0 then
		limits = "FIRST TO " .. limit .. " KILLS WINS."
	end
	if minutes ~= nil and minutes > 0 then
		limits = limits .. (limits ~= "" and " " or "") .. "TIME LIMIT: " .. minutes .. " MINUTES."
	end
	Screen_data.mode_name = "ANARCHY"
	Screen_data.mode_icons = {{"map_icon_skull", "nano_circle_2"}}
	Screen_data.mode_icon_info = {{"ANARCHY", "A FREE-FOR-ALL FESTIVAL OF DESTRUCTION."}}
	Screen_data.mode_info = {"THE PLAYER WITH THE MOST KILLS WINS.", "SELF-INFLICTED DEATHS SUBTRACT FROM YOUR SCORE."}
	if rfa_anarchy_team ~= nil then	-- (Team Anarchy: RFG's own lines for it)
		local mode, team = rfa_anarchy_team()
		if mode >= 1 and mode <= 3 then
			local side = "RED FACTION"
			if team == 1 then
				side = "THE CULTISTS"
			end
			Screen_data.mode_name = "TEAM ANARCHY"
			Screen_data.mode_icon_info = {{"TEAM ANARCHY", "TWO TEAMS, ONE BATTLEFIELD. YOU ARE ON " .. side .. "."}}
			Screen_data.mode_info = {"THE TEAM WITH THE MOST KILLS WINS.", "TEAMMATES CAN'T HURT EACH OTHER."}
			limits = ""
			if limit ~= nil and limit > 0 then
				limits = "FIRST TEAM TO " .. limit .. " KILLS WINS."
			end
			if mode == 3 then	-- (Capture the Flag)
				Screen_data.mode_name = "CAPTURE THE FLAG"
				Screen_data.mode_icon_info = {{"CAPTURE THE FLAG", "STEAL THEIR FLAG, BRING IT HOME. YOU ARE ON " .. side .. "."}}
				Screen_data.mode_info = {"TAKE THE ENEMY FLAG TO YOUR BASE WHILE YOUR OWN FLAG IS THERE.", "TOUCH YOUR DROPPED FLAG TO SEND IT HOME."}
				limits = ""
				if limit ~= nil and limit > 0 then
					limits = "FIRST TEAM TO " .. limit .. " CAPTURES WINS."
				end
			end
			if mode == 2 then	-- (Damage Control: RFG's king of the hill)
				Screen_data.mode_name = "DAMAGE CONTROL"
				Screen_data.mode_icon_info = {{"DAMAGE CONTROL", "HOLD THE CONTROL POINTS. YOU ARE ON " .. side .. "."}}
				Screen_data.mode_info = {"STAND IN A POINT TO TAKE IT. EACH POINT YOUR TEAM HOLDS SCORES.", "THE TEAM WITH THE MOST POINTS WINS."}
				limits = ""
				if limit ~= nil and limit > 0 then
					limits = "FIRST TEAM TO " .. limit .. " POINTS WINS."
				end
			end
			if minutes ~= nil and minutes > 0 then
				limits = limits .. (limits ~= "" and " " or "") .. "TIME LIMIT: " .. minutes .. " MINUTES."
			end
		end
	end
	if limits ~= "" then
		Screen_data.mode_info[3] = limits
	end
	return true
end

function ui_mp_pregame_init()

	if rf4_wrecking_crew_is_initialized() then
		Screen_data.mode_name = "MENU_RUIN_MODE"
		Screen_data.mode_icons = {}
		Screen_data.mode_icon_info = {}
		Screen_data.mode_info = {"MENU_RUIN_CHALLENGE_TIP_4", "MENU_RUIN_CHALLENGE_TIP_2", "MENU_RUIN_CHALLENGE_TIP_3", "MENU_RUIN_CHALLENGE_TIP_1"}
	elseif ui_mp_pregame_rfa_anarchy() then
		-- RFA-Mod: Anarchy's lines (above)
	else
		vint_dataresponder_request("pregame_strings_responder", "pregame_strings_populate")
		vint_dataresponder_request("pregame_icons_responder", "pregame_icons_populate")
	end
	
	local mode_name = Screen_data.mode_name
	Hint_bar = Vdo_hint_bar:new("hint_bar")
	Hint_bar:set_header(mode_name)
	if rf4_wrecking_crew_is_challenge_mode() then
		Hint_bar:set_value("MENU_RULES_FOR_RUIN")
	else
		Hint_bar:set_value("MENU_KEYS_TO_WINNING")
	end
	Hint_bar:set_negative()
	
	local ring_anim = Vdo_anim_object:new("video_ring_anim")
	ring_anim:play()
	local objective_anim = Vdo_anim_object:new("objective_group_anim")
	objective_anim:play()
	
	if rf4_wrecking_crew_is_initialized() == false then
		--set the icons
		ui_mp_pregame_set_icon()
	end

	--set the info text
	local info_total = #(Screen_data.mode_info)
	local info_group_1 = Vdo_base_object:new("objective_group_1")
	local info_group_2 = Vdo_base_object:new("objective_group_2")
	local info_group_3 = Vdo_base_object:new("objective_group_3")
	local info_group_4 = Vdo_base_object:new("objective_group_4")

	if info_total == 1 then
		info_group_1:set_visible(true)
		info_group_2:set_visible(false)
		info_group_3:set_visible(false)
		info_group_4:set_visible(false)
		ui_mp_pregame_set_info_1()
	elseif info_total == 2 then
		info_group_1:set_visible(true)
		info_group_2:set_visible(true)
		info_group_3:set_visible(false)
		info_group_4:set_visible(false)
		ui_mp_pregame_set_info_1()
		ui_mp_pregame_set_info_2()
	elseif info_total == 3 then
		info_group_1:set_visible(true)
		info_group_2:set_visible(true)
		info_group_3:set_visible(true)
		info_group_4:set_visible(false)
		ui_mp_pregame_set_info_1()
		ui_mp_pregame_set_info_2()
		ui_mp_pregame_set_info_3()
	elseif info_total == 4 then
		info_group_1:set_visible(true)
		info_group_2:set_visible(true)
		info_group_3:set_visible(true)
		info_group_4:set_visible(true)
		ui_mp_pregame_set_info_1()
		ui_mp_pregame_set_info_2()
		ui_mp_pregame_set_info_3()
		ui_mp_pregame_set_info_4()
	else
		info_group_1:set_visible(false)
		info_group_2:set_visible(false)
		info_group_3:set_visible(false)
		info_group_4:set_visible(false)
	end
	
	if rf4_wrecking_crew_is_initialized() then
		Input_tracker = Vdo_input_tracker:new()
		Input_tracker:add_input("menu_cancel", "ui_mp_pregame_button_b", 40)
		Input_tracker:subscribe(true)
		
		if INVALID_THREAD_HANDLE == Exit_screen_thread_handle then
			Exit_screen_thread_handle = thread_new("ui_mp_pregame_exit_screen_thread")
		end
	end
end

function ui_mp_pregame_cleanup()
	if INVALID_THREAD_HANDLE ~= Exit_screen_thread_handle then
		thread_kill(Exit_screen_thread_handle)
		Exit_screen_thread_handle = INVALID_THREAD_HANDLE
	end
end

function ui_mp_pregame_set_icon()
	local icon_group_anim = Vdo_anim_object:new("icon_group_anim")
	icon_group_anim:play()
	local icon_group_1 = Vdo_base_object:new("icon_group_1")
	icon_group_1:set_visible(true)
	local icon = Vdo_base_object:new("icon",icon_group_1.handle)
	local icon_text_top = Vdo_base_object:new("icon_text_top",icon_group_1.handle)
	local icon_text_bottom = Vdo_base_object:new("icon_text_bottom",icon_group_1.handle)
	local icon_text_bg = Vdo_base_object:new("icon_text_bg",icon_group_1.handle)
	
	if Screen_data.mode_icon_info[1][1] == "" then	
		icon_text_top:set_visible(false)
	end
	
	icon:set_property("image",Screen_data.mode_icons[1][1])
	icon_text_top:set_property("text_tag",Screen_data.mode_icon_info[1][1])
	icon_text_bottom:set_property("text_tag",Screen_data.mode_icon_info[1][2])
	--set the bg width
	local new_bg_width
	local icon_w,icon_h = icon:get_property("screen_size")
	local text_top_w,text_top_h = icon_text_top:get_property("screen_size")
	local text_bottom_w,text_bottom_h = icon_text_bottom:get_property("screen_size")
	
	if text_top_w > text_bottom_w and text_top_w > icon_w then
		new_bg_width = text_top_w
	elseif text_top_w < text_bottom_w and text_bottom_w > icon_w then
		new_bg_width = text_bottom_w
	else
		new_bg_width = icon_w
	end
	
	local bg_w,bg_h = icon_text_bg:get_property("screen_size")
	icon_text_bg:set_property("screen_size",new_bg_width,bg_h)
	
	local icon_edge = Vdo_base_object:new("icon_edge_group",icon_group_1.handle)
	local icon_edge2 = Vdo_base_object:new("icon_edge_group_2",icon_group_1.handle)
	local icon_edge_x,icon_edge_y = icon_edge:get_property("anchor")
	local icon_edge2_x,icon_edge2_y = icon_edge2:get_property("anchor")
	icon_edge:set_property("anchor",-1*(new_bg_width*0.5),icon_edge_y)
	icon_edge2:set_property("anchor",(new_bg_width*0.5),icon_edge2_y)
	--set the tech text position
	local tech = Vdo_base_object:new("tech",icon_group_1.handle)
	local tech_x,tech_y = tech:get_property("anchor")
	tech:set_property("anchor",(new_bg_width*0.5)+20,tech_y)
	
	new_bg_width = new_bg_width - 30
	local title_middle = Vdo_base_object:new("title_middle")
	local title_left_cap = Vdo_base_object:new("title_left_cap")
	local title_right_cap = Vdo_base_object:new("title_right_cap")
	title_middle:set_property("screen_size",new_bg_width,21.6)
	title_left_cap:set_property("anchor",(-1*((new_bg_width)*0.5))-29,24)
	title_right_cap:set_property("anchor",((new_bg_width)*0.5)+29,24)
end

function ui_mp_pregame_set_info_1()
	local info_group_1 = Vdo_base_object:new("objective_group_1")
	local info_group_2 = Vdo_base_object:new("objective_group_2")
	local info_group_3 = Vdo_base_object:new("objective_group_3")
	local text = Vdo_base_object:new("mode_info",info_group_1.handle)
	local text_bg = Vdo_base_object:new("top_fill",info_group_1.handle)
	local bottom_bg = Vdo_base_object:new("bottom_group",info_group_1.handle)
	text:set_property("text_tag",Screen_data.mode_info[1])
	--set the size of the box
	local text_w,text_h = text:get_property("screen_size")
	local text_bg_w,text_bg_h = text_bg:get_property("screen_size")
	local bottom_bg_x,bottom_bg_y = bottom_bg:get_property("anchor")
	text_bg:set_property("screen_size",text_bg_w,text_h)
	bottom_bg:set_property("anchor",bottom_bg_x,text_h)
	--position the info box on the screen
	local info_x,info_y = info_group_1:get_property("anchor")
	local info3_x,info3_y = info_group_3:get_property("anchor")
	local info_w,info_h = info_group_1:get_property("screen_size")
	info_group_1:set_property("anchor",info_x,info3_y - info_h - INFO_SPACING)
end

function ui_mp_pregame_set_info_2()
	local info_group_1 = Vdo_base_object:new("objective_group_1")
	local info_group_2 = Vdo_base_object:new("objective_group_2")
	local info_group_3 = Vdo_base_object:new("objective_group_3")
	local text = Vdo_base_object:new("mode_info",info_group_2.handle)
	local text_bg = Vdo_base_object:new("top_fill",info_group_2.handle)
	local bottom_bg = Vdo_base_object:new("bottom_group",info_group_2.handle)
	text:set_property("text_tag",Screen_data.mode_info[2])
	--set the size of the box
	local text_w,text_h = text:get_property("screen_size")
	local text_bg_w,text_bg_h = text_bg:get_property("screen_size")
	local bottom_bg_x,bottom_bg_y = bottom_bg:get_property("anchor")
	text_bg:set_property("screen_size",text_bg_w,text_h)
	bottom_bg:set_property("anchor",bottom_bg_x,text_h)
	--position the info box on the screen
	local info_x,info_y = info_group_2:get_property("anchor")
	local info2_x,info2_y = info_group_3:get_property("anchor")
	local info_w,info_h = info_group_2:get_property("screen_size")
	info_group_2:set_property("anchor",info_x,info2_y - info_h - INFO_SPACING)
	info_x,info_y = info_group_2:get_property("anchor")
	info_group_1:set_property("anchor",info_x,info_y - info_h - INFO_SPACING)
end

function ui_mp_pregame_set_info_3()
	local info_group_1 = Vdo_base_object:new("objective_group_1")
	local info_group_3 = Vdo_base_object:new("objective_group_3")
	local info_group_2 = Vdo_base_object:new("objective_group_2")
	local text = Vdo_base_object:new("mode_info",info_group_3.handle)
	local text_bg = Vdo_base_object:new("top_fill",info_group_3.handle)
	local bottom_bg = Vdo_base_object:new("bottom_group",info_group_3.handle)
	text:set_property("text_tag",Screen_data.mode_info[3])
	--set the size of the box
	local text_w,text_h = text:get_property("screen_size")
	local text_bg_w,text_bg_h = text_bg:get_property("screen_size")
	local bottom_bg_x,bottom_bg_y = bottom_bg:get_property("anchor")
	text_bg:set_property("screen_size",text_bg_w,text_h)
	bottom_bg:set_property("anchor",bottom_bg_x,text_h)
	--position the info box on the screen
	local info3_x,info3_y = info_group_3:get_property("anchor")
	local info3_w,info3_h = info_group_3:get_property("screen_size")
	info_group_3:set_property("anchor",info3_x,info3_y - info3_h - INFO_SPACING)
	info3_x,info3_y = info_group_3:get_property("anchor")
	local info2_w,info2_h = info_group_2:get_property("screen_size")
	info_group_2:set_property("anchor",info3_x,info3_y - info2_h - INFO_SPACING)
	local info2_x,info2_y = info_group_2:get_property("anchor")
	local info_w,info_h = info_group_1:get_property("screen_size")
	info_group_1:set_property("anchor",info3_x,info2_y - info_h - INFO_SPACING)
end

function ui_mp_pregame_set_info_4()
	local info_group_4 = Vdo_base_object:new("objective_group_4")
	info_group_4:set_visible(true)
	local text = Vdo_base_object:new("mode_info",info_group_4.handle)
	local text_bg = Vdo_base_object:new("top_fill",info_group_4.handle)
	local bottom_bg = Vdo_base_object:new("bottom_group",info_group_4.handle)
	text:set_property("text_tag",Screen_data.mode_info[4])
	--set the size of the box
	local text_w,text_h = text:get_property("screen_size")
	local text_bg_w,text_bg_h = text_bg:get_property("screen_size")
	local bottom_bg_x,bottom_bg_y = bottom_bg:get_property("anchor")
	text_bg:set_property("screen_size",text_bg_w,text_h)
	bottom_bg:set_property("anchor",bottom_bg_x,text_h)
	--position the info box on the screen
	local info_group_1 = Vdo_base_object:new("objective_group_1")
	local group_1_x,group_1_y = info_group_1:get_property("anchor")
	local group_1_w,group_1_h = info_group_1:get_property("screen_size")
	local group_4_w,group_4_h = info_group_4:get_property("screen_size")
	info_group_4:set_property("anchor",group_1_x, group_1_y - group_4_h - 10 )
	
end

function pregame_strings_populate(pregame_string)
	local num_pregame_strings = #Screen_data.mode_info
	num_pregame_strings = num_pregame_strings + 1
	
	Screen_data.mode_info[num_pregame_strings] = pregame_string
end

function pregame_icons_populate(icon_id, short_name, long_name)
	local num_pregame_icons = #Screen_data.mode_icons
	num_pregame_icons = num_pregame_icons + 1
	
	Screen_data.mode_icons[num_pregame_icons] = {icon_id, "nano_circle_2"}
	Screen_data.mode_icon_info[num_pregame_icons] = {short_name, long_name}
end

function ui_mp_pregame_button_b()
	play_ui_sound( "INT_BACK" )
	rf4_pop_ui()
end

function ui_mp_pregame_exit_screen_thread()
	delay(7)
	rf4_pop_ui()
end