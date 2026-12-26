-- RFA-Mod: Anarchy (the loader's rfa_anarchy): RFG's Anarchy lines in place of the Infestation tips, and the mode's
-- description in place of the Infestation level's.
-- Each GAME MODE its own lines and description (the loader's rfa_anarchy_team: 0 Anarchy, 1 Team Anarchy, 2 Damage
-- Control, 3 Capture the Flag).
local Rfa_mode_tips = {
	[0] = {
		"ANARCHY: A FREE-FOR-ALL FESTIVAL OF DESTRUCTION.",
		"THE PLAYER WITH THE MOST KILLS WINS.",
		"SELF-INFLICTED DEATHS SUBTRACT FROM YOUR SCORE.",
		"LIMITED RANGE, BUT DEADLY AGAINST ENEMIES TRYING TO GET WITHIN MELEE DISTANCE. (SHOTGUN)",
		"THE SLEDGEHAMMER DECIMATES ANYTHING IN ITS PATH.",
	},
	[1] = {
		"TEAM ANARCHY: RED FACTION AGAINST THE CULTISTS.",
		"EVERY KILL SCORES FOR YOUR TEAM. THE FIRST TEAM TO THE KILL LIMIT WINS.",
		"FRIENDLY FIRE IS OFF. YOUR TEAMMATES' NAMES ARE WHITE.",
		"PICK YOUR TEAM WITH THE TEAM LINE IN THE LOBBY.",
		"STAY WITH YOUR TEAM: A SQUAD WINS THE FIGHTS A LONE SOLDIER LOSES.",
	},
	[2] = {
		"DAMAGE CONTROL: TAKE AND HOLD THE CONTROL POINTS.",
		"STAND INSIDE A POINT'S RING TO TAKE IT. MORE TEAMMATES TAKE IT FASTER.",
		"A POINT WITH BOTH TEAMS IN IT IS CONTESTED: NOBODY GAINS GROUND.",
		"EVERY POINT YOUR TEAM HOLDS SCORES. KILLS DON'T.",
		"AN ENEMY POINT TURNS NEUTRAL FIRST, THEN YOURS.",
	},
	[3] = {
		"CAPTURE THE FLAG: STEAL THE ENEMY FLAG AND BRING IT HOME.",
		"YOU CAN ONLY CAPTURE WHILE YOUR OWN FLAG IS AT YOUR BASE.",
		"KILL THE CARRIER TO MAKE HIM DROP YOUR FLAG.",
		"TOUCH YOUR DROPPED FLAG TO SEND IT HOME. LEFT ALONE, IT RETURNS AFTER 30 SECONDS.",
		"THE CARRIER WEARS THE FLAG ON HIS BACK: EVERYONE CAN SEE HIM COMING.",
	},
}
local Rfa_mode_descriptions = {
	[0] = "ANARCHY - KILL OTHER PLAYERS. A FREE-FOR-ALL FESTIVAL OF DESTRUCTION.",
	[1] = "TEAM ANARCHY - RED FACTION AGAINST THE CULTISTS. THE TEAM WITH THE MOST KILLS WINS.",
	[2] = "DAMAGE CONTROL - TAKE AND HOLD THE CONTROL POINTS. THE TEAM HOLDING THE MOST SCORES THE MOST.",
	[3] = "CAPTURE THE FLAG - STEAL THE ENEMY FLAG AND BRING IT HOME WHILE YOUR OWN IS SAFE.",
}
local Rfa_anarchy_tip = 0
local function ui_mp_loading_rfa_mode()
	local team = _GetAnyGlobalSilent("rfa_anarchy_team")
	local mode = 0
	if team ~= nil then
		mode = team() or 0
	end
	if Rfa_mode_tips[mode] == nil then
		mode = 0
	end
	return mode
end

local function ui_mp_loading_rfa_anarchy()
	return rfa_anarchy ~= nil and rfa_anarchy() == 1
end

function ui_mp_loading_init()

	ui_loading_ingame_set_next_tip()
	
	local anims = {
		"opening_anim",
		"ring_animation",
		"ring_glow_animation",
	}
	
	lua_batch_play_anims(anims)
	ui_mp_loading_rfa_status()
end

-- RFA-Mod: under LOADING, a smaller grey line, SETTING UP THE MATCH, with dots that come and go (a copy of LOADING's
-- text, in its group; counted in frames, not delay(): the clock can stand still while a level loads).
Rfa_status = false
Rfa_status_thread = false
function ui_mp_loading_rfa_status()
	local loading = vint_object_find("loading_text_1")
	if loading == nil or loading == 0 then
		return
	end
	Rfa_status = Vdo_base_object:clone(loading)
	Rfa_status:set_anchor(186, 634)
	Rfa_status:set_property("text_scale", 0.5, 0.55)
	Rfa_status:set_color(170, 170, 170)
	Rfa_status:set_text("SETTING UP THE MATCH")
	Rfa_status:set_visible(true)
	Rfa_status_thread = thread_new("ui_mp_loading_rfa_status_dots")
end
function ui_mp_loading_rfa_status_dots()
	local dots = 0
	while true do
		for i = 1, 12 do
			thread_yield()
		end
		dots = dots + 1
		if dots > 3 then
			dots = 0
		end
		local text = "SETTING UP THE MATCH"
		for i = 1, dots do
			text = text .. "."
		end
		Rfa_status:set_text(text)
	end
end

function ui_mp_loading_cleanup()
	if Rfa_status_thread ~= false then
		thread_kill(Rfa_status_thread)
		Rfa_status_thread = false
	end
end

function ui_mp_loading_populate_info(level_name, level_img_name, level_desc, player1, player1_img, player2, player2_img, player3, player3_img, player4, player4_img)
	local title_string = Vdo_base_object:new("title_header")
	title_string:set_text(level_name)
	
	local title_glow = Vdo_base_object:new("title_glow")
	title_glow:set_text(level_name)

	local desc_text = Vdo_base_object:new("description_text")
	if ui_mp_loading_rfa_anarchy() then
		level_desc = Rfa_mode_descriptions[ui_mp_loading_rfa_mode()]	-- RFA-Mod: the GAME MODE's
	end
	desc_text:set_text(level_desc)
	
	-- Map Image
	local map_img_element = Vdo_base_object:new("map_image")
	level_img_name = level_img_name or ""
	map_img_element:set_image(level_img_name)
	if level_img_name == "" then
		map_img_element:set_visible(false)
	end
	
	-- Player Images
	player1_img = player1_img or ""
	local player1_img_element = Vdo_base_object:new("player1_image")
	player1_img_element:set_image(player1_img)
	if player1_img == "" then
		player1_img_element:set_visible(false)
	end

	player2_img = player2_img or ""
	local player2_img_element = Vdo_base_object:new("player2_image")
	player2_img_element:set_image(player2_img)
	if player2_img == "" then
		player2_img_element:set_visible(false)
	end
	
	player3_img = player3_img or ""
	local player3_img_element = Vdo_base_object:new("player3_image")
	player3_img_element:set_image(player3_img)
	if player3_img == "" then
		player3_img_element:set_visible(false)
	end

	player4_img = player4_img or ""
	local player4_img_element = Vdo_base_object:new("player4_image")
	player4_img_element:set_image(player4_img)
	if player4_img == "" then
		player4_img_element:set_visible(false)
	end

	-- Player Names
	player1 = player1 or ""
	local player1_txt_element = Vdo_base_object:new("player1_name")
	player1_txt_element:set_text(player1)
	if player1 == "" then
		local player1_bar = Vdo_base_object:new("player1_bar")
		player1_bar:set_visible(false)
	end

	player2 = player2 or ""
	local player2_txt_element = Vdo_base_object:new("player2_name")
	player2_txt_element:set_text(player2)
	if player2 == "" then
		local player2_bar = Vdo_base_object:new("player2_bar")
		player2_bar:set_visible(false)
	end
	
	player3 = player3 or ""
	local player3_txt_element = Vdo_base_object:new("player3_name")
	player3_txt_element:set_text(player3)
	if player3 == "" then
		local player3_bar = Vdo_base_object:new("player3_bar")
		player3_bar:set_visible(false)
	end

	player4 = player4 or ""
	local player4_txt_element = Vdo_base_object:new("player4_name")
	player4_txt_element:set_text(player4)
	if player4 == "" then
		local player4_bar = Vdo_base_object:new("player4_bar")
		player4_bar:set_visible(false)
	end
end

function ui_mp_loading_assets_loaded()
	vint_dataresponder_request("mp_loading_info_populate", "ui_mp_loading_populate_info")
end

function ui_loading_ingame_set_next_tip()
	--get the next tip and duration from code
	local new_tip, duration = rf4_loading_ingame_get_next_tip()
	if ui_mp_loading_rfa_anarchy() then
		-- RFA-Mod: the GAME MODE's lines in turn (the game's duration)
		local tips = Rfa_mode_tips[ui_mp_loading_rfa_mode()]
		Rfa_anarchy_tip = Rfa_anarchy_tip % #tips + 1
		new_tip = tips[Rfa_anarchy_tip]
		if duration == nil then
			duration = 5
		end
	end
	
	--get the tip handle and set the new tip
	local loading_tips = Vdo_base_object:new( "loading_tips" )
	
	if new_tip ~= nil then
		loading_tips:set_visible(true)
		loading_tips:set_text( new_tip )
		
		--get the animation and tween handles
		local tip_anim = Vdo_anim_object:new( "tip_anim" )
		local tip_tween = Vdo_tween_object:new( "loading_tips_alpha_twn_4" )
		local square_tween = Vdo_tween_object:new( "tip_square_group_alpha_twn_2" )
		
		--set the end event to this function so we will grab a new hint and start everything over
		tip_tween:set_end_event( "ui_loading_ingame_tips_done" )
		
		--set the last tween's start time to the duration
		tip_tween:set_property( "start_time", duration )
		square_tween:set_property( "start_time", duration )
		tip_anim:play()
	else
		loading_tips:set_visible(false)
	end
end

function ui_loading_ingame_tips_done(tween_h, event_name)
	-- remove this callback
	remove_tween_end_callback( tween_h )
	
	ui_loading_ingame_set_next_tip()
end