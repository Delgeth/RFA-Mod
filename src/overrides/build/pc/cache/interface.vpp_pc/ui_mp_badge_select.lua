-- Globals
local ID_OPTIONS_CHAR_SELECT			= 1
local ID_OPTIONS_PRIMARY 				= 2
local ID_OPTIONS_SECONDARY				= 3
local ID_OPTIONS_COLOR_PRIMARY		= 4
local ID_OPTIONS_COLOR_SECONDARY		= 5
local ID_OPTIONS_COLOR_BACKGROUND	= 6

--tier variables
local TIER_OPTIONS						= 0
local TIER_PRIMARY_ICON					= 1
local TIER_SECONDARY_ICON				= 2
local TIER_PRIMARY_ICON_COLOR			= 3
local TIER_SECONDARY_ICON_COLOR		= 4
local TIER_BACKGROUND_COLOR			= 5

-- Input constants
local RAW_INPUT_DEAD_ZONE				= 0.1
local LEFT_STICK_PIXELS_PER_FRAME	= 2
local RIGHT_STICK_PIXELS_PER_FRAME	= 1.5

local LIST_GRID_WIDTH					= 8
local LIST_GRID_HEIGHT					= 3
local LIST_BUTTON_SIZE					= 75
local LIST_ICON_SCALE					= 0.7

local BADGE_LIST_WIDTH					= 400

local SHOW_BADGE_HINT					= true

local Tier_current						= 0

local List_width							= 0
local List_height							= 0
local List_x								= 0
local List_y								= 0

local Left_noise_counter 				= 0
local Right_noise_counter				= 0

local Input_tracker
local Mouse_input_tracker

local Tween_done = true

local Badge_options = {
	[ID_OPTIONS_CHAR_SELECT] = {
		type = TYPE_TOGGLE,
		label = "MENU_CHARACTER_SELECT",
		options = {},
		option_crcs = {};
		current_value = 1,
		id = ID_OPTIONS_CHAR_SELECT,
	},
	[ID_OPTIONS_PRIMARY] = {
		type = TYPE_BUTTON,
		label = "MENU_PRIMARY_ICON",
		id = ID_OPTIONS_PRIMARY,
	},
	[ID_OPTIONS_SECONDARY] = {
		type = TYPE_BUTTON,
		label = "MENU_SECONDARY_ICON",
		id = ID_OPTIONS_SECONDARY,
	},
	[ID_OPTIONS_COLOR_PRIMARY] = {
		type = TYPE_BUTTON,
		label = "MENU_PRIMARY_ICON_COLOR",
		id = ID_OPTIONS_COLOR_PRIMARY,
	},
	[ID_OPTIONS_COLOR_SECONDARY] = {
		type = TYPE_BUTTON,
		label = "MENU_SECONDARY_ICON_COLOR",
		id = ID_OPTIONS_COLOR_SECONDARY,
	},
	[ID_OPTIONS_COLOR_BACKGROUND] = {
		type = TYPE_BUTTON,
		label = "MENU_BACKGROUND_COLOR",
		id = ID_OPTIONS_COLOR_BACKGROUND,
	},
}
------------------------------
-- Vint document objects
local Hint_bar 				= 0
local Badge_options_list 	= 0
local Badge_detail 			= 0
local Badge_grid				= 0
local Badge_color_select	= 0
------------------------------

local Left_stick_current_input_x = 0
local Left_stick_current_input_y = 0
local Left_stick_input_thread 	= 0

local Right_stick_current_input 	= 0
local Right_stick_input_thread 	= 0

local Badge_icon_grid = {} -- Filled out by a data responder

local Badge_icon_crcs = {} -- Stores the current badge crcs. Only stores accepted badges.
local Badge_colors = {  -- Stores the current badge colors. Only stores accepted badge colors. No temporary badge colors.
	{ r = 0, g = 0, b = 0 },
	{ r = 0, g = 0, b = 0 },
	{ r = 0, g = 0, b = 0 },
}

local Current_color_select_handle = INVALID_VDO_HANDLE

-- RFA-Mod: in Anarchy the badge's number is the player's Anarchy level (rfa_anarchy_progress), as on his lobby card,
-- not Infestation's rank.
local function rfa_badge_level(player_level)
	local anarchy = _GetAnyGlobalSilent("rfa_anarchy")
	local progress = _GetAnyGlobalSilent("rfa_anarchy_progress")
	if anarchy ~= nil and progress ~= nil and anarchy() == 1 then
		local level = progress()
		if level ~= nil then
			return level
		end
	end
	return player_level
end

-- This is a helper function that sets the badge detail and grabs the apropriate rank icon from code.
local function set_badge_detail(primary_badge_crc, secondary_badge_crc, primary_color, secondary_color, background_color)
	local rank_crc, player_level = rf4_mp_badge_get_rank_info(multi_get_local_player_multi_game_handle())
	player_level = rfa_badge_level(player_level)	-- RFA-Mod
	Badge_detail:set_badge(primary_badge_crc, secondary_badge_crc, rank_crc, player_level, primary_color, secondary_color, background_color)
end

function ui_mp_badge_select_init()

	vint_dataitem_add_subscription("character_image_item", "update", "ui_mp_badge_character_image_update")

	-- Fill out the badge icon grid
	vint_dataresponder_request("mp_badge_list_responder", "ui_mp_badge_list_populate")

	-- Fill out the character list
	vint_dataresponder_request("character_info_list_responder", "ui_mp_badge_add_char_data")
	
	-- Getting current character
	local char_crc = multi_get_player_char()
	for i, crc in ipairs(Badge_options[ID_OPTIONS_CHAR_SELECT].option_crcs) do
		if char_crc == crc then
			Badge_options[ID_OPTIONS_CHAR_SELECT].current_value = i
			break
		end
	end
	
	-- Error checking current character
	if Badge_options[ID_OPTIONS_CHAR_SELECT].current_value > #Badge_options[ID_OPTIONS_CHAR_SELECT].options then
		Badge_options[ID_OPTIONS_CHAR_SELECT].current_value = 1
		multi_set_player_char(Badge_options[ID_OPTIONS_CHAR_SELECT].option_crcs[1])
	end

	-- Subscribe to the button presses we need
	Input_tracker = Vdo_input_tracker:new()
	Input_tracker:add_input("menu_select", "ui_mp_badge_select_button_a", 55)
	Input_tracker:add_input("menu_cancel", "ui_mp_badge_select_button_b", 55)
	Input_tracker:add_input("nav_up", "ui_mp_badge_select_nav_up", 55)
	Input_tracker:add_input("nav_down", "ui_mp_badge_select_nav_down", 55)
	Input_tracker:add_input("nav_left",	"ui_mp_badge_select_nav_left", 55)
	Input_tracker:add_input("nav_right", "ui_mp_badge_select_nav_right", 55)
	Input_tracker:add_raw_input("left_joy_x", "ui_mp_badge_select_left_stick_x", 55)
	Input_tracker:add_raw_input("left_joy_y", "ui_mp_badge_select_left_stick_y", 55)
	Input_tracker:add_raw_input("right_joy_y", "ui_mp_badge_select_right_stick", 55)
	Input_tracker:add_raw_input("dpad_left", "ui_mp_badge_select_left_stick_x", 55)
	Input_tracker:add_raw_input("dpad_right", "ui_mp_badge_select_left_stick_x", 55)
	Input_tracker:add_raw_input("dpad_up", "ui_mp_badge_select_left_stick_y", 55)
	Input_tracker:add_raw_input("dpad_down", "ui_mp_badge_select_left_stick_y", 55)
	Input_tracker:subscribe(true)
	
	Badge_grid = Vdo_grid_list:new("badge_grid")
	Badge_grid:set_property("alpha", 0)
	Badge_grid:set_label_visible(false)
	Badge_grid:draw_items(Badge_icon_grid, 1, LIST_GRID_WIDTH, LIST_GRID_HEIGHT, LIST_BUTTON_SIZE, LIST_BUTTON_SIZE,LIST_ICON_SCALE)
	
	Badge_options_list = Vdo_mega_list:new("badge_options_list")
	Badge_options_list:set_property("scale", 1.0, 1.0)
	Badge_options_list:set_property("alpha", 0)
	Badge_options_list:draw_items(Badge_options, 1, BADGE_LIST_WIDTH)
	
	List_width,List_height = Badge_options_list:return_size()
	List_x, List_y = Badge_options_list:get_property("anchor")

	Badge_color_select = Vdo_color_select:new("badge_color_select")
	Badge_color_select:set_property("alpha", 0)

	local badge_rank_crc, badge_player_level
	Badge_icon_crcs[1], Badge_icon_crcs[2], badge_rank_crc, badge_player_level,
	Badge_colors[1].r, Badge_colors[1].g, Badge_colors[1].b, 
	Badge_colors[2].r, Badge_colors[2].g, Badge_colors[2].b, 
	Badge_colors[3].r, Badge_colors[3].g, Badge_colors[3].b = rf4_mp_badge_get_info(multi_get_local_player_multi_game_handle())

	Badge_detail = Vdo_mp_badge:new("badge_detail")
	badge_player_level = rfa_badge_level(badge_player_level)	-- RFA-Mod
	Badge_detail:set_badge(Badge_icon_crcs[1], Badge_icon_crcs[2], badge_rank_crc, badge_player_level, Badge_colors[1], Badge_colors[2], Badge_colors[3])

	-- Set the title and hints
	local hint_doc_handle
	local ingame = vint_document_find("ui_background_ingame")
	local frontend = vint_document_find("ui_background_video")
	if ingame == 0 then
		hint_doc_handle = frontend
	else
		hint_doc_handle = ingame
	end
	Hint_bar = Vdo_hint_bar:new("hint_bar", 0, hint_doc_handle)
	
	-- Set up the correct back button for the platform
	local back_button = get_button_name_for_action("menu_cancel")
	local hint_data = {back_button, "MENU_BACK"}
	
	Hint_bar:set_hints(hint_data)
	Hint_bar:set_header("MENU_CUSTOMIZATION_UC")
	Hint_bar:set_value("MENU_CHANGE_BADGE_OPTIONS")
	
	if is_pc() then
		Mouse_input_tracker = Vdo_input_tracker:new()
		
		Hint_bar:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
		Badge_options_list:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
		Mouse_input_tracker:subscribe(true)
	end
	
	-- Start the threads that translate the raw inputs
	Left_stick_input_thread = thread_new("ui_mp_badge_move_left_stick_thread")
	Right_stick_input_thread = thread_new("ui_mp_badge_move_right_stick_thread")
	
	local badge_hint = Vdo_controller_label:new("badge_primary_icon_text")
	badge_hint:set_data("MENU_PRIMARY_ICON")
	badge_hint = Vdo_controller_label:new("badge_secondary_icon_text")
	badge_hint:set_data("MENU_SECONDARY_ICON")
	badge_hint = Vdo_controller_label:new("badge_bg_text")
	badge_hint:set_data("MENU_BACKGROUND_COLOR")
	
	local anim_handle = Vdo_anim_object:new("badge_grid_in_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_grid_out_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_color_in_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_color_out_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_options_out_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_label_anim")
	anim_handle:stop()
	anim_handle = Vdo_anim_object:new("badge_options_in_anim")
	anim_handle:play()
	
	local tween = Vdo_base_object:new("badge_color_select_scale_twn_1")
	tween:set_property("end_event", "ui_mp_badge_select_tween_done")
	
	tween = Vdo_base_object:new("badge_color_select_scale_twn_2")
	tween:set_property("end_event", "ui_mp_badge_select_tween_done")
	
	tween = Vdo_base_object:new("badge_grid_scale_twn_1")
	tween:set_property("end_event", "ui_mp_badge_select_tween_done")
	
	tween = Vdo_base_object:new("badge_grid_scale_twn_2")
	tween:set_property("end_event", "ui_mp_badge_select_tween_done")

end

function ui_mp_badge_select_cleanup()
	-- Nuke all button subscriptions
	Input_tracker:subscribe(false)
	if Mouse_input_tracker ~= nil then
		Mouse_input_tracker:subscribe(false)
	end
	
	if nil ~= Badge_detail then
		Badge_detail:object_destroy()
	end
	thread_kill(Left_stick_input_thread)
	thread_kill(Right_stick_input_thread)
end

local function find_grid_selection_from_crc(icon_crc)
	for i, icon in ipairs(Badge_icon_grid) do
		if icon.icon_crc == icon_crc then
			return i
		end
	end
	
	-- Return first entry to be safe
	return 1
end

function ui_mp_badge_select_button_a(event, acceleration)
	if Tween_done then
		local highlight_idx = Badge_options_list:get_highlight_index()
		Badge_options_list:set_selection(highlight_idx)
		
		local current_button = Badge_options_list:get_selection()
		local anim_handle
		local update_mouse_inputs = false
		local enable_options_list = true
		
		local back_button = get_button_name_for_action("menu_cancel")
		local hint_data = {back_button, "MENU_BACK"}
		
		local badge_character = Vdo_base_object:new("badge_character")
		
		-- Restore back button on hint bar
		Hint_bar:set_hints(hint_data)
		
		-- Remove mouse inputs on the mega list on options that don't open a toggle
		if current_button ~= ID_OPTIONS_CHAR_SELECT and Mouse_input_tracker ~= nil then
			Mouse_input_tracker:remove_all()
			update_mouse_inputs = true
		end
		
		if Tier_current == TIER_OPTIONS then
			enable_options_list = false
			
			if current_button == ID_OPTIONS_CHAR_SELECT then
				Badge_options_list:button_a("ui_mp_badge")
				if Badge_options_list:return_state() == false then
					multi_set_player_char( Badge_options[ID_OPTIONS_CHAR_SELECT].option_crcs[Badge_options[ID_OPTIONS_CHAR_SELECT].current_value] )
				end
			elseif current_button == ID_OPTIONS_PRIMARY then
				Badge_options_list:set_property("scale", 1.0, 1.0)
				Badge_options_list:draw_items(Badge_options, ID_OPTIONS_PRIMARY, BADGE_LIST_WIDTH)
				Badge_options_list:toggle_highlight( false )
				Badge_options_list:enable( false )
				play_ui_sound( "INT_SELECT" )
				
				if SHOW_BADGE_HINT == true then
					SHOW_BADGE_HINT = false
					anim_handle = Vdo_anim_object:new( "badge_label_anim" )
					anim_handle:play()
				end
				
				-- Redraw the grid with the current selection
				local grid_selection = find_grid_selection_from_crc(Badge_icon_crcs[1])
				Badge_grid:set_property("scale",1.0,1.0)
				Badge_grid:draw_items(Badge_icon_grid, grid_selection, LIST_GRID_WIDTH, LIST_GRID_HEIGHT, LIST_BUTTON_SIZE, LIST_BUTTON_SIZE, LIST_ICON_SCALE)
				if Mouse_input_tracker ~= nil then
					Badge_grid:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
				end
				
				anim_handle = Vdo_anim_object:new( "badge_grid_in_anim" )
				anim_handle:play()
				Tween_done = false
				
				badge_character:set_alpha(0.33)
				
				Tier_current = TIER_PRIMARY_ICON

			elseif current_button == ID_OPTIONS_SECONDARY then
				Badge_options_list:set_property( "scale", 1.0, 1.0 )
				Badge_options_list:draw_items(Badge_options, ID_OPTIONS_SECONDARY, BADGE_LIST_WIDTH)
				Badge_options_list:toggle_highlight( false )
				Badge_options_list:enable( false )
				play_ui_sound( "INT_SELECT" )
				
				if SHOW_BADGE_HINT == true then
					SHOW_BADGE_HINT = false
					anim_handle = Vdo_anim_object:new( "badge_label_anim" )
					anim_handle:play()
				end

				-- Redraw the grid with the current selection
				local grid_selection = find_grid_selection_from_crc(Badge_icon_crcs[2])
				Badge_grid:set_property("scale",1.0,1.0)
				Badge_grid:draw_items(Badge_icon_grid, grid_selection, LIST_GRID_WIDTH, LIST_GRID_HEIGHT, LIST_BUTTON_SIZE, LIST_BUTTON_SIZE, LIST_ICON_SCALE)
				if Mouse_input_tracker ~= nil then
					Badge_grid:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
				end
				
				anim_handle = Vdo_anim_object:new( "badge_grid_in_anim" )
				anim_handle:play()
				Tween_done = false
				
				badge_character:set_alpha(0.33)
				
				Tier_current = TIER_SECONDARY_ICON

			elseif current_button == ID_OPTIONS_COLOR_PRIMARY then
				Badge_options_list:toggle_highlight( false )
				Badge_options_list:enable( false )
				Hint_bar:set_hints( nil )
				anim_handle = Vdo_anim_object:new( "badge_color_in_anim" )
				anim_handle:play()
				Tween_done = false
				
				badge_character:set_alpha(0.33)
				
				play_ui_sound( "INT_SELECT" )
				
				if SHOW_BADGE_HINT == true then
					SHOW_BADGE_HINT = false
					anim_handle = Vdo_anim_object:new( "badge_label_anim" )
					anim_handle:play()
				end
				
				-- Set the color selector to the current primary color
				Badge_color_select:set_color(Badge_colors[1])
				
				if Mouse_input_tracker ~= nil then
					Badge_color_select:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
				end
				
				-- Store the screen state
				Tier_current = TIER_PRIMARY_ICON_COLOR

			elseif current_button == ID_OPTIONS_COLOR_SECONDARY then
				Badge_options_list:toggle_highlight( false )
				Badge_options_list:enable( false )
				Hint_bar:set_hints( nil )
				anim_handle = Vdo_anim_object:new( "badge_color_in_anim" )
				anim_handle:play()
				Tween_done = false
				
				badge_character:set_alpha(0.33)
				
				play_ui_sound( "INT_SELECT" )
				
				if SHOW_BADGE_HINT == true then
					SHOW_BADGE_HINT = false
					anim_handle = Vdo_anim_object:new( "badge_label_anim" )
					anim_handle:play()
				end
				
				-- Set the color selector to the current secondary color
				Badge_color_select:set_color(Badge_colors[2])
				
				if Mouse_input_tracker ~= nil then
					Badge_color_select:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
				end

				-- Store the screen state
				Tier_current = TIER_SECONDARY_ICON_COLOR

			elseif current_button == ID_OPTIONS_COLOR_BACKGROUND then
				Badge_options_list:toggle_highlight( false )
				Badge_options_list:enable( false )
				Hint_bar:set_hints( nil )
				anim_handle = Vdo_anim_object:new( "badge_color_in_anim" )
				anim_handle:play()
				Tween_done = false
				
				badge_character:set_alpha(0.33)
				
				play_ui_sound( "INT_SELECT" )
				
				if SHOW_BADGE_HINT == true then
					SHOW_BADGE_HINT = false
					anim_handle = Vdo_anim_object:new( "badge_label_anim" )
					anim_handle:play()
				end
				
				-- Set the color selector to the current background color
				Badge_color_select:set_color(Badge_colors[3])
				
				if Mouse_input_tracker ~= nil then
					Badge_color_select:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
				end
				
				-- Store the screen state
				Tier_current = TIER_BACKGROUND_COLOR
			end

		elseif Tier_current == TIER_PRIMARY_ICON then
			local badge_icon = Badge_grid:return_selected_data()
			Badge_icon_crcs[1] = badge_icon.icon_crc
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])
			Badge_options_list:toggle_highlight(true)
			Badge_options_list:set_property( "scale", 1.0, 1.0 )
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_PRIMARY, BADGE_LIST_WIDTH)
			-- Save to the profile
			rf4_mp_badge_set_primary_badge(badge_icon.badge_handle)
			
			anim_handle = Vdo_anim_object:new( "badge_grid_out_anim" )
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_SELECT" )
			
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_SECONDARY_ICON then
			local badge_icon = Badge_grid:return_selected_data()
			Badge_icon_crcs[2] = badge_icon.icon_crc
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])
			Badge_options_list:toggle_highlight(true)
			Badge_options_list:set_property( "scale", 1.0, 1.0 )
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_SECONDARY, BADGE_LIST_WIDTH)
			-- Save to the profile
			rf4_mp_badge_set_secondary_badge(badge_icon.badge_handle)
			
			anim_handle = Vdo_anim_object:new( "badge_grid_out_anim" )
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_SELECT" )
			
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_PRIMARY_ICON_COLOR then
			--close the picker and set the color
			local r, g, b = Badge_color_select:return_RGB()
			Badge_colors[1].r = r
			Badge_colors[1].g = g
			Badge_colors[1].b = b
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])

			-- Save to the profile
			rf4_mp_badge_set_primary_color(Badge_colors[1].r, Badge_colors[1].g, Badge_colors[1].b)

			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new( "badge_color_out_anim" )
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_SELECT" )
			
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_SECONDARY_ICON_COLOR then
			--close the picker and set the color
			local r, g, b = Badge_color_select:return_RGB()
			Badge_colors[2].r = r
			Badge_colors[2].g = g
			Badge_colors[2].b = b
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])
			
			-- Save to the profile
			rf4_mp_badge_set_secondary_color(Badge_colors[2].r, Badge_colors[2].g, Badge_colors[2].b)

			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new( "badge_color_out_anim" )
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_SELECT" )
			
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_BACKGROUND_COLOR then
			--close the picker and set the color
			local r, g, b = Badge_color_select:return_RGB()
			Badge_colors[3].r = r
			Badge_colors[3].g = g
			Badge_colors[3].b = b
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])

			-- Save to the profile
			rf4_mp_badge_set_background_color(Badge_colors[3].r, Badge_colors[3].g, Badge_colors[3].b)

			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new( "badge_color_out_anim" )
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_SELECT" )
			
			Tier_current = TIER_OPTIONS
		end
		
		if Mouse_input_tracker ~= nil and update_mouse_inputs then
			if enable_options_list then
				Badge_options_list:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
			end
			
			if Tier_current == TIER_OPTIONS then
				Badge_grid:disable_mouse_inputs()
			end
			
			Hint_bar:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
			Mouse_input_tracker:subscribe(true)
		end
	end
end

function ui_mp_badge_select_button_b(event, acceleration)
	if Tween_done then
		local current_button = Badge_options_list:get_selection()
		local is_list_open = Badge_options_list:return_state()
		local anim_handle
		
		local back_button = get_button_name_for_action("menu_cancel")
		local hint_data = {back_button, "MENU_BACK"}
		-- Restore back button on hint bar
		Hint_bar:set_hints(hint_data)
		
		local badge_character = Vdo_base_object:new("badge_character")
		
		
		if Tier_current == TIER_OPTIONS then
			if Badge_options_list:return_state() == true then
				--pass off the input to the list
				Badge_options_list:button_b()
			else
				-- Start the exiting anim
				anim_handle = Vdo_tween_object:new("badge_detail_alpha_twn_2")
				anim_handle:set_property("end_event", "ui_mp_badge_anim_done")
				anim_handle = Vdo_anim_object:new("badge_options_out_anim")
				anim_handle:play()
				play_ui_sound( "INT_BACK" )
				
				-- Kill the inputs, don't need them anymore
				Input_tracker:subscribe(false)
				if Mouse_input_tracker ~= nil then
					Mouse_input_tracker:subscribe(false)
				end
			end
			
			return
		end
			
		if Mouse_input_tracker ~= nil then
			Mouse_input_tracker:remove_all()
		end
		
		if Tier_current == TIER_PRIMARY_ICON then		
			--set the data on the badge
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])
			Badge_options_list:set_property("scale", 1.0, 1.0)
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_PRIMARY, BADGE_LIST_WIDTH)
			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new("badge_grid_out_anim")
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_BACK" )
			
			-- Store the screen state
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_SECONDARY_ICON then
			--set the data on the badge
			set_badge_detail(Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3])
			Badge_options_list:set_property("scale", 1.0, 1.0)
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_SECONDARY, BADGE_LIST_WIDTH)
			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new("badge_grid_out_anim")
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_BACK" )
			
			-- Store the screen state
			Tier_current = TIER_OPTIONS

			
		elseif Tier_current == TIER_PRIMARY_ICON_COLOR then
			--set the data on the badge
			set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )
			Badge_options_list:set_property("scale", 1.0, 1.0)
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_COLOR_PRIMARY, BADGE_LIST_WIDTH)
			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new("badge_color_out_anim")
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_BACK" )
			
			-- Store the screen state
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_SECONDARY_ICON_COLOR then
			--set the data on the badge
			set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )
			Badge_options_list:set_property("scale", 1.0, 1.0)
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_COLOR_SECONDARY, BADGE_LIST_WIDTH)

			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new("badge_color_out_anim")
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_BACK" )
			
			-- Store the screen state
			Tier_current = TIER_OPTIONS

		elseif Tier_current == TIER_BACKGROUND_COLOR then
			--set the data on the badge
			set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )
			Badge_options_list:set_property("scale", 1.0, 1.0)
			Badge_options_list:draw_items(Badge_options, ID_OPTIONS_COLOR_BACKGROUND, BADGE_LIST_WIDTH)
			Badge_options_list:toggle_highlight(true)
			anim_handle = Vdo_anim_object:new("badge_color_out_anim")
			anim_handle:play()
			Tween_done = false
			
			badge_character:set_alpha(1.0)
			
			play_ui_sound( "INT_BACK" )
			
			Tier_current = TIER_OPTIONS

		else 
			Badge_options_list:draw_items(Badge_options, 1, BADGE_LIST_WIDTH)
			play_ui_sound( "INT_BACK" )
			-- Store the screen state
			Tier_current = TIER_OPTIONS
		end
		
		if Mouse_input_tracker ~= nil then
			Badge_grid:disable_mouse_inputs()
			Badge_options_list:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
			Hint_bar:add_mouse_input("ui_mp_badge", Mouse_input_tracker)
			Mouse_input_tracker:subscribe(true)
		end
	end
end

function ui_mp_badge_select_nav_up(event, acceleration)
	local current_grid_button = Badge_grid:return_selected_data()
	local current_button
	-- Move highlight up
	if Tier_current == TIER_PRIMARY_ICON then
		Badge_grid:move_cursor(-2)
		current_grid_button = Badge_grid:return_selected_data()

		set_badge_detail( current_grid_button.icon_crc, Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )

	elseif Tier_current == TIER_SECONDARY_ICON then
		Badge_grid:move_cursor(-2)
		current_grid_button = Badge_grid:return_selected_data()

		set_badge_detail( Badge_icon_crcs[1], current_grid_button.icon_crc, Badge_colors[1], Badge_colors[2], Badge_colors[3] )
	elseif Tier_current == TIER_OPTIONS then
		Badge_options_list:move_cursor(-1)
		current_button = Badge_options_list:get_selection()
		local color_select_y = (List_y - 142) + (( current_button - 3 ) * 32)
		Badge_color_select:set_property( "anchor", List_x + List_width - 36, color_select_y )
	end
end


function ui_mp_badge_select_nav_down(event, acceleration)
	local current_grid_button = Badge_grid:return_selected_data()
	local current_button
	-- Move highlight down
	if Tier_current == TIER_PRIMARY_ICON then
		Badge_grid:move_cursor(2)
		current_grid_button = Badge_grid:return_selected_data()
		set_badge_detail( current_grid_button.icon_crc, Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )

	elseif Tier_current == TIER_SECONDARY_ICON then
		Badge_grid:move_cursor(2)
		current_grid_button = Badge_grid:return_selected_data()

		set_badge_detail( Badge_icon_crcs[1], current_grid_button.icon_crc, Badge_colors[1], Badge_colors[2], Badge_colors[3] )
	elseif Tier_current == TIER_OPTIONS then
		Badge_options_list:move_cursor(1)
		current_button = Badge_options_list:get_selection()
		local color_select_y = (List_y - 142) + (( current_button - 3 ) * 32)
		Badge_color_select:set_property( "anchor", List_x + List_width - 36, color_select_y )
	end
end

function ui_mp_badge_select_nav_left(event, acceleration)
	--trap left from the below screen
	local current_button = Badge_options_list:get_selection()
	local current_grid_button = Badge_grid:return_selected_data()
	
	if Tier_current == TIER_PRIMARY_ICON then
		Badge_grid:move_cursor(-1)
		current_grid_button = Badge_grid:return_selected_data()
		set_badge_detail( current_grid_button.icon_crc, Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )

	elseif Tier_current == TIER_SECONDARY_ICON then
		Badge_grid:move_cursor(-1)
		current_grid_button = Badge_grid:return_selected_data()
		set_badge_detail( Badge_icon_crcs[1], current_grid_button.icon_crc, Badge_colors[1], Badge_colors[2], Badge_colors[3] )
	end
end

function ui_mp_badge_select_nav_right(event, acceleration)
	--trap right from the below screen
	local current_button = Badge_options_list:get_selection()
	local current_grid_button = Badge_grid:return_selected_data()
	
	if Tier_current == TIER_PRIMARY_ICON then
		Badge_grid:move_cursor(1)
		current_grid_button = Badge_grid:return_selected_data()
		set_badge_detail( current_grid_button.icon_crc, Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )

	elseif Tier_current == TIER_SECONDARY_ICON then
		Badge_grid:move_cursor(1)
		current_grid_button = Badge_grid:return_selected_data()
		set_badge_detail( Badge_icon_crcs[1], current_grid_button.icon_crc, Badge_colors[1], Badge_colors[2], Badge_colors[3] )
	end
end

-- Helper function to adjust the raw input based on dead zone and pixel speed
local function input_from_stick_value_and_speed(event, value, speed)
	local result = 0

	if value > RAW_INPUT_DEAD_ZONE then
		result = (value - RAW_INPUT_DEAD_ZONE) / (1 - RAW_INPUT_DEAD_ZONE) * speed
	elseif value < -RAW_INPUT_DEAD_ZONE then
		result = (value + RAW_INPUT_DEAD_ZONE) / (1 - RAW_INPUT_DEAD_ZONE) * speed
	end
	
	if event == "dpad_left" or event == "dpad_down" then
		-- Need to reverse the direction, since these vents only report [0-1], unlike the sticks reporting [-1, 1]
		result = -result
	end
	
	return result
end

function ui_mp_badge_select_left_stick_x(event, value)
	Left_stick_current_input_x = input_from_stick_value_and_speed(event, value, LEFT_STICK_PIXELS_PER_FRAME)
end

function ui_mp_badge_select_left_stick_y(event, value)
	Left_stick_current_input_y = input_from_stick_value_and_speed(event, value, LEFT_STICK_PIXELS_PER_FRAME)
end

function ui_mp_badge_move_left_stick_thread()
	while true do
		if Tier_current == TIER_PRIMARY_ICON_COLOR or Tier_current == TIER_SECONDARY_ICON_COLOR or Tier_current == TIER_BACKGROUND_COLOR then
			if Left_stick_current_input_x ~= 0 or Left_stick_current_input_y ~= 0 then
				ui_mp_badge_move_left_stick(Left_stick_current_input_x, Left_stick_current_input_y)
				
				-- Make sounds for moving the part
				if Left_noise_counter == 0 then
					--play_ui_sound( "INT_TOGGLE_UD" )
					Left_noise_counter = 5
				end
				Left_noise_counter = Left_noise_counter - 1
			end
		end
		
		delay(1/60) -- Peg to 60 frames/sec
	end
end

function ui_mp_badge_move_left_stick(value_x, value_y)
	Badge_color_select:move_left_stick(value_x, value_y)

	ui_mp_badge_update_badge_color()
end

function ui_mp_badge_select_right_stick(event, value)
	if Tier_current == TIER_PRIMARY_ICON_COLOR or Tier_current == TIER_SECONDARY_ICON_COLOR or Tier_current == TIER_BACKGROUND_COLOR then
		Right_stick_current_input = input_from_stick_value_and_speed(event, value, RIGHT_STICK_PIXELS_PER_FRAME)
	end
end

function ui_mp_badge_move_right_stick_thread()
	while true do
		if Tier_current == TIER_PRIMARY_ICON_COLOR or Tier_current == TIER_SECONDARY_ICON_COLOR or Tier_current == TIER_BACKGROUND_COLOR then
			if Right_stick_current_input ~= 0 then
				ui_mp_badge_move_right_stick(Right_stick_current_input)

				-- Make sounds for moving the part
				if Right_noise_counter == 0 then
					--play_ui_sound( "INT_TOGGLE_UD" )
					Right_noise_counter = 5
				end
				Right_noise_counter = Right_noise_counter - 1
			end
		end
		
		delay(1/60) -- Peg to 60 frames/sec
	end
end

function ui_mp_badge_move_right_stick(value)
	Badge_color_select:move_right_stick(value)
	
	ui_mp_badge_update_badge_color()
end

function ui_mp_badge_update_badge_color()
	local r, g, b = Badge_color_select:return_RGB()
	local new_color = { r = r, g = g, b = b}

	if Tier_current == TIER_PRIMARY_ICON_COLOR then
		set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], new_color, Badge_colors[2], Badge_colors[3] )
	elseif Tier_current == TIER_SECONDARY_ICON_COLOR then
		set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], new_color, Badge_colors[3] )
	elseif Tier_current == TIER_BACKGROUND_COLOR then
		set_badge_detail( Badge_icon_crcs[1], Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], new_color )
	end
end

function ui_mp_badge_mouse_click(event, target_handle, mouse_x, mouse_y)
	-- Quit early if the target handle is invalid
	if target_handle == INVALID_VDO_HANDLE then
		return
	end
	
	-- First handle the hint bar
	if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		ui_mp_badge_select_button_b(event, 0)
		return
	end
	
	local new_index
	local is_list_open = Badge_options_list:return_state()
	
	if not is_list_open then
		-- Enter an option if the target_handle is in the Mega_list
		new_index = Badge_options_list:get_button_index(target_handle)
		if new_index ~= 0 then
			Badge_options_list:set_selection(new_index)
			Badge_options_list:move_cursor(0, true, false)
			ui_mp_badge_select_button_a(event, 0)
			return
		end
		
	else
		--Confirm the selection in the toggle
		local data = Badge_options_list:return_selected_data()
		if data.type == TYPE_TOGGLE then 
			new_index = Badge_options_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				Badge_options_list.list:set_selection(new_index)
				ui_mp_badge_select_button_a(event, 0)
				return
			end
		end
	end
	
	-- If nothing was found in the mega list, check the grid list
	new_index = Badge_grid:get_data_index(target_handle)
	if new_index ~= 0 then
		Badge_grid:set_selection(new_index)
		Badge_grid:move_cursor(0, true, false)
		ui_mp_badge_select_button_a(event, 0)
		return
	end
	
	-- Check if the clicked element was the color square or hue
	if target_handle == Badge_color_select:get_color_square_handle() then
		Badge_color_select:update_color(mouse_x, mouse_y)
		ui_mp_badge_update_badge_color()
	elseif target_handle == Badge_color_select:get_color_hue_handle() then
		Badge_color_select:update_hue(mouse_y)
		ui_mp_badge_update_badge_color()
	end
	
	-- Check if the clicked element was confirm/canceling the color selection
	if target_handle == Badge_color_select:get_color_confirm_handle() then
		ui_mp_badge_select_button_a(event, 0)
	elseif target_handle == Badge_color_select:get_color_cancel_handle() then
		ui_mp_badge_select_button_b(event, 0)
	end
end

function ui_mp_badge_mouse_move(event, target_handle, mouse_x, mouse_y)
	-- Reset all of the highlights
	Hint_bar:set_highlight(0)
	Badge_color_select:update_highlight(0)
	
	-- Handle the case if the cursor is above nothing
	if target_handle == INVALID_VDO_HANDLE then
		return
	end

	-- Handle the hint bar
	if Hint_bar.hint_button_hit_boxes[1].handle == target_handle then
		Hint_bar:set_highlight(1)
		return
	end
	
	local new_index
	local is_list_open = Badge_options_list:return_state()
	
	if not is_list_open then
		-- Get the button's index in the Mega_list given its handle
		new_index = Badge_options_list:get_button_index(target_handle)
		if new_index ~= 0 then
			Badge_options_list:set_highlight_index(new_index)
			Badge_options_list:move_cursor(0, true)
			return
		end
		
	else
		-- If a button wasn't found in the Mega_list, check the toggle list
		local data = Badge_options_list:return_selected_data()
		if data.type == TYPE_TOGGLE then
			new_index = Badge_options_list.list:get_button_index(target_handle)
			if new_index ~= 0 then
				Badge_options_list.list:set_selection(new_index)
				Badge_options_list.list:move_cursor(0, true)
				return
			end
		end
	end
	
	-- If nothing was found in the mega list, check the grid list
	new_index = Badge_grid:get_data_index(target_handle)
	if new_index ~= 0 then
		Badge_grid:set_selection(new_index)
		Badge_grid:move_cursor(0, true)
		
		local current_grid_button = Badge_grid:return_selected_data()
		if Tier_current == TIER_PRIMARY_ICON then
			set_badge_detail( current_grid_button.icon_crc, Badge_icon_crcs[2], Badge_colors[1], Badge_colors[2], Badge_colors[3] )
		elseif Tier_current == TIER_SECONDARY_ICON then
			set_badge_detail( Badge_icon_crcs[1], current_grid_button.icon_crc, Badge_colors[1], Badge_colors[2], Badge_colors[3] )
		end
	end
	
	-- Check if the clicked element was confirm/canceling the color selection
	if target_handle == Badge_color_select:get_color_confirm_handle() then
		play_ui_sound( "INT_TOGGLE_UD" )
		Badge_color_select:update_highlight(1)
	elseif target_handle == Badge_color_select:get_color_cancel_handle() then
		play_ui_sound( "INT_TOGGLE_UD" )
		Badge_color_select:update_highlight(2)
	end
end

function ui_mp_badge_mouse_drag(event, target_handle, mouse_x, mouse_y)
	if Current_color_select_handle == INVALID_VDO_HANDLE and target_handle ~= INVALID_VDO_HANDLE then
		Current_color_select_handle = target_handle
	end

	if Current_color_select_handle == Badge_color_select:get_color_square_handle() then
		Badge_color_select:update_color(mouse_x, mouse_y)
		ui_mp_badge_update_badge_color()
	elseif Current_color_select_handle == Badge_color_select:get_color_hue_handle() then
		Badge_color_select:update_hue(mouse_y)
		ui_mp_badge_update_badge_color()
	end
end

function ui_mp_badge_mouse_drag_release(event, target_handle, mouse_x, mouse_y)
	Current_color_select_handle = INVALID_VDO_HANDLE
end

function ui_mp_badge_list_populate(badge_handle, badge_image_crc)

	local num_icons = #Badge_icon_grid

	num_icons = num_icons + 1

	Badge_icon_grid[num_icons] = {}
	Badge_icon_grid[num_icons].badge_handle = badge_handle;
	Badge_icon_grid[num_icons].icon_crc = badge_image_crc;
end

function ui_mp_badge_anim_done(tween_h, event_name)
	--Tween_done = true
	rf4_pop_ui()
end

function ui_mp_badge_add_char_data(char_crc, label)
	local num_characters = #Badge_options[ID_OPTIONS_CHAR_SELECT].options
	num_characters = num_characters + 1
	
	Badge_options[ID_OPTIONS_CHAR_SELECT].options[num_characters] = label
	Badge_options[ID_OPTIONS_CHAR_SELECT].option_crcs[num_characters] = char_crc
end

function ui_mp_badge_character_image_update(di_h, event_type)
	local char_image = vint_dataitem_get(di_h)
	local badge_character = Vdo_base_object:new("badge_character")
	badge_character:set_image(char_image)
	badge_character:set_visible(char_image ~= "")
end

function ui_mp_badge_select_tween_done(tween_h, event_name)
	Tween_done = true
end