local MAX_PLAYERS = 4
RFA_VISIBLE_SLOTS = 5	-- RFA-Mod: player slots shown at once (more scroll)

function vdo_player_list_init()
end

function vdo_player_list_cleanup()
end

-- Inherited from Vdo_base_object
Vdo_player_list = Vdo_base_object:new_base()

function Vdo_player_list:init()
	-- Hide the base line
	self.player_line = Vdo_player_line:new( "list_line", self.handle )
	self.player_line:set_visible( false )

	-- Set up the cursor
	self.cursor = Vdo_button_highlight:new( "cursor" )
	self.cursor:set_width( 343 )
	
	-- Get the correct select button for the platform
	if Global_show_kb_controls then
		self.cursor:hide_button()
	else
		local select_button = get_button_name_for_action("menu_select")
		self.cursor:show_button( select_button )
		self.cursor:set_visible( false )
	end
	
	self.cursor_enabled = false

	-- Start with no players
	self.num_players = 0
	
	-- ... But start with all the clones we need for all the empty slots
	self.empty_clones = {}
	
	if not mp_is_offline() then
		for i = 1, MAX_PLAYERS do
			self.empty_clones[i] = Vdo_player_line:clone( self.player_line.handle, self.handle )
			self.empty_clones[i]:make_empty()
			self.empty_clones[i]:set_visible(true)
		end
	end
	
	-- Hide the whole list until we get a player
	self:set_visible(false)
end

function Vdo_player_list:cleanup()
	self:rfa_clear_bots()
	if self.rfa_rail ~= nil then
		self.rfa_rail:object_destroy()
		self.rfa_thumb:object_destroy()
		self.rfa_rail = nil
		self.rfa_thumb = nil
	end
	if self.player_data then
		-- Clean up all the line cloness
		for i, data in pairs(self.player_data) do
			data.graphic:object_destroy()
		end
	end
	
	if self.empty_clones then
		-- Clean up the empty slots
		for i, clone in pairs(self.empty_clones) do
			clone:object_destroy()
		end
	end
end

function Vdo_player_list:move_cursor( direction, is_index_set )
	is_index_set = is_index_set or false

	-- RFA-Mod: the mouse over a line (set_current_player_index, then this): a sound when it's onto another one, and a
	-- bot's line highlighted as the keys do
	if is_index_set and self.rfa_bots ~= nil and #self.rfa_bots > 0 then
		local bot = self.rfa_bot_cursor or 0
		local hovered = bot > 0 and 1000 + bot or (self.current_player or 1)
		if hovered ~= self.rfa_hovered then
			play_ui_sound( "INT_TOGGLE_UD" )
		end
		self.rfa_hovered = hovered
		self:arrange_players()	-- (the highlight, the bots' too)
		return
	end

	-- RFA-Mod: Team Anarchy: up and down go through the cards in the grouped order (Red Faction's players and bots,
	-- then the Cultists'), the list scrolling to keep the one highlighted in view
	if direction ~= 0 and not is_index_set and self:rfa_group_move(direction) then
		return
	end

	-- RFA-Mod: Anarchy's bots come after the players: down past the last player moves onto them (rfa_bot_cursor, 1 the
	-- first bot), and the list scrolls to keep the one highlighted in view
	if self.rfa_bots ~= nil and #self.rfa_bots > 0 and direction ~= 0 and not is_index_set then
		local current = self.current_player or 1
		local bot = self.rfa_bot_cursor or 0
		if bot > 0 or (direction == 1 and current >= self.num_players) then
			local new_bot = bot + direction
			if new_bot > #self.rfa_bots then
				new_bot = #self.rfa_bots
			end
			if new_bot < 0 then
				new_bot = 0
			end
			if new_bot ~= bot then
				play_ui_sound( "INT_TOGGLE_UD" )
			end
			self.rfa_bot_cursor = new_bot
			local shown_index = self.num_players + new_bot
			if new_bot == 0 then
				shown_index = current
			end
			self.rfa_scroll = self.rfa_scroll or 0
			if shown_index > self.rfa_scroll + RFA_VISIBLE_SLOTS then
				self.rfa_scroll = shown_index - RFA_VISIBLE_SLOTS
			elseif shown_index <= self.rfa_scroll then
				self.rfa_scroll = shown_index - 1
			end
			self:arrange_players()
			return
		end
	end

	-- Make sure we've got the current player ready
	self.current_player = self.current_player or 1

	-- Play sound effect
	if direction ~= 0 or is_index_set then
		if self.num_players > 1 then
			play_ui_sound( "INT_TOGGLE_UD" )
		end
	end
	
	if direction == 1 then
		-- Move Down
		self.current_player = self.current_player + 1
		if self.current_player > self.num_players then
			self.current_player = 1
		end

	elseif direction == -1 then
		-- Move up
		self.current_player = self.current_player - 1
		if self.current_player < 1 then
			self.current_player = self.num_players
		end

	elseif direction == 0 and not is_index_set then
		-- Clamp from the bottom in case we lost somebody
		if self.current_player > self.num_players then
			if self.num_players > 0 then
				self.current_player = self.num_players
			else
				self.current_player = nil
			end
		end
	end
	
	-- Get rid of old highlighted option
	for idx, val in pairs( self.slots ) do
		self.slots[idx].graphic:set_highlight(false)
	end

	self:draw_cursor(self.cursor_enabled)
end

function Vdo_player_list:set_enabled( is_enabled )
	-- Show or hide the cursor
	self.cursor_enabled = is_enabled
	self.cursor:set_visible( self.cursor_enabled )
	self:draw_cursor(is_enabled)
	if self.rfa_bots ~= nil and (self.rfa_bot_cursor or 0) > 0 then
		self:arrange_players()	-- RFA-Mod: the highlighted bot
	end

	if is_enabled then
		if Global_show_kb_controls then
			self.cursor:hide_button()
		else
			local select_button = get_button_name_for_action("menu_select")
			self.cursor:show_button( select_button )
		end
	end
	
end

function Vdo_player_list:set_current_player_index(new_index)
	-- RFA-Mod: past the players, one of Anarchy's bots (get_player_index)
	if self.rfa_bots ~= nil and #self.rfa_bots > 0 then
		if new_index > self.num_players then
			self.rfa_bot_cursor = new_index - self.num_players
			return
		end
		self.rfa_bot_cursor = 0
	end
	self.current_player = new_index
end

function Vdo_player_list:draw_cursor(on_off)

	if self.slots ~= nil and #self.slots > 0 then
		-- Clear out the old highlight
		for idx, val in pairs( self.slots ) do
			self.slots[idx].graphic:set_highlight(false)
		end
		
		-- Make sure we've got the current player ready
		self.current_player = self.current_player or 1
		
		if on_off then
			-- Move the cursor graphic
			self.slots[self.current_player].graphic:set_highlight( self.cursor_enabled )
			local x, y = self.slots[self.current_player].graphic:get_anchor()
			local cursorX, cursorY = self.cursor:get_anchor()
			y = y + 65 -- move cursor to the bottom of the highlighted player box
			self.cursor:set_anchor( cursorX, y )
		end
	end
end

function Vdo_player_list:add_player( player_multi_handle, name, mic_state, is_host, portrait )
	-- Make sure we aren't trying to add a player that's already there
	if self.player_data ~= nil then
		for idx, val in pairs( self.player_data ) do
			if self.player_data[idx].info.player_multi_handle == player_multi_handle then
				return
			end
		end
	end

	-- Add to the number of players
	self.num_players = self.num_players + 1

	-- Delete empty slots to fit the player
	local num_desired_empty = MAX_PLAYERS - self.num_players
	while #self.empty_clones > num_desired_empty do
		self.empty_clones[#self.empty_clones]:object_destroy()
		self.empty_clones[#self.empty_clones] = nil
	end

	-- Make tables for new player
	self.player_data = self.player_data or {}
	self.player_data[player_multi_handle] = {}
	self.player_data[player_multi_handle].info = {}

	-- Fill tables and make a new graphical object for the new player
	self.player_data[player_multi_handle].info = { player_multi_handle = player_multi_handle, name = name, mic_state = mic_state, is_host = is_host, portrait = portrait }
	self.player_data[player_multi_handle].graphic = Vdo_player_line:clone( self.player_line.handle, self.handle )

	-- Send the info into the graphic and make it visible
	self.player_data[player_multi_handle].graphic:update_data( self.player_data[player_multi_handle].info )
	self.player_data[player_multi_handle].graphic:set_visible( true )
	self:rfa_last_match( self.player_data[player_multi_handle].graphic, name, false )	-- RFA-Mod
	self:rfa_level( self.player_data[player_multi_handle].graphic, name )

	-- Fix up the existing list
	self:arrange_players()
	
	-- Make the list visible
	self:set_visible(true)
end

function Vdo_player_list:remove_player( player_multi_handle )

	-- Reduce the number of players
	self.num_players = self.num_players - 1
	self.current_player = self.current_player or 1

	-- Add empty clones to fill the space
	local num_desired_empty = MAX_PLAYERS - self.num_players
	while #self.empty_clones < num_desired_empty do
		self.empty_clones[#self.empty_clones + 1] = Vdo_player_line:clone( self.player_line.handle, self.handle )
		
		-- We just added a new one, so it's now the last entry
		self.empty_clones[#self.empty_clones]:make_empty()
		self.empty_clones[#self.empty_clones]:set_visible(true)
	end
	
	local old_slot = self.player_data[player_multi_handle].current_slot
	if old_slot ~= 1 then
		if old_slot == self.current_player then
			self.current_player = self.current_player - 1
		end
	end
	
	self.player_data[player_multi_handle].graphic:object_destroy()
	self.player_data[player_multi_handle] = nil

	-- Redraw the list
	self:arrange_players()
	
	-- No players means no visible list
	if self.num_players == 0 then
		self:set_visible(false)
	end
end

function Vdo_player_list:update_player( player_multi_handle, name, mic_state, is_host, portrait )
	-- Set in the new data
	self.player_data[player_multi_handle].info.name = name
	self.player_data[player_multi_handle].info.mic_state = mic_state
	self.player_data[player_multi_handle].info.is_host = is_host
	self.player_data[player_multi_handle].info.portrait = portrait	
	self.player_data[player_multi_handle].graphic:update_data( self.player_data[player_multi_handle].info )
	self:rfa_last_match( self.player_data[player_multi_handle].graphic, name, false )	-- RFA-Mod
	self:rfa_level( self.player_data[player_multi_handle].graphic, name )
end

local function slot_less_than_or_equal(slot1, slot2)
	if slot1.info.is_host then
		return true
	elseif slot2.info.is_host then
		return false
	else
		return slot1.info.player_multi_handle <= slot2.info.player_multi_handle
	end
end

-- Insertion sort the slots
function Vdo_player_list:sort_slots()
	for i = 2, self.num_players do
		local value = self.slots[i]
		local j = i - 1
		local done = false
		repeat
			if not slot_less_than_or_equal(self.slots[j], value) then
				self.slots[j+1] = self.slots[j]
				self.slots[j+1].current_slot = j+1
				j = j - 1
				if j < 1 then
					done = true
				end
			else
				done = true
			end
		until done
		self.slots[j+1] = value
		self.slots[j+1].current_slot = j+1
	end
end

function Vdo_player_list:arrange_players()
	local item_spacing = 100

	local current_slot = 1
	self.slots = {}
	local x, y = self.player_line:get_anchor()
	
	-- RFA-Mod: with Anarchy's bots in the slots too, the list shows RFA_VISIBLE_SLOTS at a time and scrolls (move_cursor)
	local rfa_bots = self.rfa_bots or {}
	local total = self.num_players + #self.empty_clones + #rfa_bots
	if #rfa_bots > 0 then
		total = self.num_players + #rfa_bots	-- (no empty slots with bots: they take them)
	end
	self.rfa_scroll = self.rfa_scroll or 0
	if self.rfa_scroll > total - RFA_VISIBLE_SLOTS then
		self.rfa_scroll = total - RFA_VISIBLE_SLOTS
	end
	if self.rfa_scroll < 0 then
		self.rfa_scroll = 0
	end
	local first_shown = self.rfa_scroll + 1
	local last_shown = self.rfa_scroll + RFA_VISIBLE_SLOTS
	self:rfa_scrollbar(total, first_shown, x, y, item_spacing)
	y = y - item_spacing * self.rfa_scroll

	-- Set up the display slots
	for idx, val in pairs(self.player_data or {}) do
		self.slots[current_slot] = self.player_data[idx]
		self.player_data[idx].current_slot = current_slot
		current_slot = current_slot + 1
	end
	
	-- Sort the slots
	self:sort_slots()
	
	-- RFA-Mod: Team Anarchy groups the cards by team (rfa_team_colors): each card's place from its team
	local player_places, bot_places = self:rfa_group_places(#self.slots, #rfa_bots)

	-- Redraw the player list	
	for idx, slot in ipairs(self.slots) do
		local place = idx
		if player_places ~= nil and player_places[idx] ~= nil then
			place = player_places[idx]
		end
		self.slots[idx].graphic:set_anchor( x, y + ( item_spacing * (place - 1) ) )
		self.slots[idx].graphic:set_visible( place >= first_shown and place <= last_shown )
	end	
	
	-- Draw any clones
	for i, clone in ipairs( self.empty_clones ) do
		if #rfa_bots > 0 then
			clone:set_visible( false )	-- RFA-Mod: Anarchy's bots take the empty slots (no gap before them)
		else
			clone:set_anchor( x, y + ( item_spacing * (current_slot - 1) ) )
			clone:set_visible( current_slot >= first_shown and current_slot <= last_shown )
			current_slot = current_slot + 1
		end
	end

	-- RFA-Mod: Anarchy's bots after the players
	for i, line in ipairs( rfa_bots ) do
		local place = current_slot
		if bot_places ~= nil and bot_places[i] ~= nil then
			place = bot_places[i]
		end
		line:set_anchor( x, y + ( item_spacing * (place - 1) ) )
		line:set_visible( place >= first_shown and place <= last_shown )
		current_slot = current_slot + 1
	end

	-- Fix up cursor if necessary
	self:move_cursor( 0 )

	-- RFA-Mod: a bot highlighted instead (the cursor under its line)
	for i, line in ipairs( rfa_bots ) do
		line:set_highlight( false )
	end
	local bot = self.rfa_bot_cursor or 0
	if bot > #rfa_bots then
		bot = #rfa_bots
		self.rfa_bot_cursor = bot
	end
	if bot > 0 then
		for idx, val in pairs( self.slots ) do
			self.slots[idx].graphic:set_highlight(false)
		end
		rfa_bots[bot]:set_highlight( self.cursor_enabled )
		if self.cursor_enabled then
			local bx, by = rfa_bots[bot]:get_anchor()
			local cursor_x, cursor_y = self.cursor:get_anchor()
			self.cursor:set_anchor( cursor_x, by + 65 )
		end
	end
end

function Vdo_player_list:select_player()
	-- RFA-Mod: a bot's card (ui_mp_playerstats, with rfa_stats_bot)
	if self.rfa_bots ~= nil and (self.rfa_bot_cursor or 0) > 0 then
		self.rfa_stats_bot = self.rfa_bot_cursor	-- (Mp_player_list is this list)
		rf4_push_ui("ui_mp_playerstats")
		return
	end
	-- Get currently highlighted player for the stats screen
	-- Now also pushes the screen if the handle is still valid ~SherwinT 12/7/10
	multi_set_desired_stats_player(self.slots[self.current_player].info.player_multi_handle)
end

function Vdo_player_list:get_num_players()
	return self.num_players
end

function Vdo_player_list:get_player_index(target_handle)
	if self.slots then
		for idx, data in pairs(self.slots) do
			if target_handle == data.graphic.handle then
				return idx
			end
		end
	end
	-- RFA-Mod: Anarchy's bots, numbered after the players
	if self.rfa_bots ~= nil then
		for i, line in ipairs(self.rfa_bots) do
			if target_handle == line.handle then
				return self.num_players + i
			end
		end
	end
	
	return 0
end


------------------- [[ MOUSE SPECIFIC FUNCTIONS ]] -----------------------

function Vdo_player_list:add_mouse_input(func_prefix, Input_tracker, priority)
	local mouse_click_function = func_prefix.."_mouse_click"
	local mouse_move_function = func_prefix.."_mouse_move"
	
	-- if not defined, default priority to 50
	priority = priority or 50

	if self.slots then
		for idx, data in pairs(self.slots) do
			Input_tracker:add_mouse_input("mouse_click", mouse_click_function, priority, data.graphic.handle)
			Input_tracker:add_mouse_input("mouse_move", mouse_move_function, priority, data.graphic.handle)
		end
	end
	-- RFA-Mod: Anarchy's bots get no mouse inputs (they're shown only, not selectable): the game has a fixed number of
	-- input subscriptions, and 24 bots' clicks and hovers used them all up ("vint out of input subscriptions", 2026-12-24).
end

------------------- [[ RFA-Mod: Anarchy's bots ]] -----------------------
-- The lobby (ui_mp_lobby_rfa_bot_slots) fills the slots under the players with the match's bots: {name, portrait} each.
-- They're shown only: no badge, no headset, not selectable.
function Vdo_player_list:rfa_clear_bots()
	self.rfa_bot_cursor = 0
	if self.rfa_bots then
		for i, line in pairs(self.rfa_bots) do
			vint_object_destroy(line.handle)
		end
	end
	self.rfa_bots = {}
end

-- RFA-Mod: the empty slots read SEARCHING FOR A PLAYER, with dots that come and go (dots: 0 to 4), lighter than the
-- game's near-black EMPTY so they can be read.
function Vdo_player_list:rfa_searching(dots)
	if self.empty_clones == nil then
		return
	end
	local text = "SEARCHING FOR A PLAYER"
	for i = 1, dots do
		text = text .. "."
	end
	for i, clone in ipairs(self.empty_clones) do
		clone.name_text:set_text(text)
		clone.name_text:set_color(140, 140, 140)
	end
end

function Vdo_player_list:rfa_set_bots(bots)
	self:rfa_clear_bots()
	for i, bot in ipairs(bots) do
		local line = Vdo_player_line:clone( self.player_line.handle, self.handle )
		local badge = Vdo_base_object:new( "badge", line.handle )
		badge:set_visible(true)
		rfa_anarchy_bot_badge(badge.handle, i)
		line.badge_tech:set_visible(true)
		line.headset_icon:set_visible(false)
		line.host_icon:set_visible(false)
		line.rfa_name_base = "[color:#3CDC46](BOT)[color:#FFFFFF] " .. bot.name
		line.name_text:set_text( line.rfa_name_base )	-- (a bot, not a player; not in square brackets: the text's markup)
		if bot.portrait ~= nil and bot.portrait ~= "" then
			line.portrait:set_image( bot.portrait )
			line.portrait:set_visible(true)
		else
			line.portrait:set_visible(false)
		end
		line:set_highlight(false)
		line:set_visible(true)
		self:rfa_last_match( line, bot.name, true )
		self.rfa_bots[i] = line
	end
	self:arrange_players()
	if #self.rfa_bots > 0 then
		self:set_visible(true)
	end
	-- (the mouse on the new lines too: as ui_mp_player_list does when the players change)
	if Mp_player_list == self and Mp_player_list_update_mouse_inputs and Mp_player_list_mouse_input_tracker ~= 0 then
		Mp_player_list_mouse_input_tracker:remove_all()
		self:add_mouse_input("ui_mp_lobby", Mp_player_list_mouse_input_tracker, TEXT_CHAT_INPUT_PRIORITY)
		Mp_player_list_mouse_input_tracker:subscribe(true)
	end
end

-- RFA-Mod: a K/D ratio, "1.50" (deaths 0 counts as 1; Anarchy's kills less suicides can be below 0: 0.00). No math
-- library: whole numbers by "% 1".
local function vdo_player_list_rfa_kd(kills, deaths)
	local d = deaths
	if d == nil or d < 1 then
		d = 1
	end
	local r = (kills or 0) / d
	if r < 0 then
		r = 0
	end
	local n = r * 100 + 0.5
	n = n - n % 1
	local frac = n % 100
	local whole = (n - frac) / 100
	local text = "" .. frac
	if frac < 10 then
		text = "0" .. text
	end
	return whole .. "." .. text
end

-- RFA-Mod: the last Anarchy match's kills and deaths (rfa_anarchy_last_match) right beside a slot's emblem, "Previous Match:
-- K/D: n.nn" over "KILLS: n   DEATHS: n", in two copies of the slot's name text; hidden when that player or bot wasn't in it (or there's been no
-- match yet). line: a Vdo_player_line; name: the player's or bot's; is_bot: a bot's slot.
-- RFA-Mod: Team Anarchy: each card's background in its team's colour, and the cards grouped by team: Red's players,
-- Red's bots, then Blue's players and Blue's bots. The teams are the loader's (the host decides, from each player's
-- TEAM pick: rfa_anarchy_lobby_team, rfa_anarchy_lobby_bot_team); before it has said, the players Red, Blue, Red...
-- and the bots each to the team with fewer. Off (team_mode false), the cards as they were, in the game's order.
-- Returns the players' names in the game's order (the loader's lobby order, rfa_anarchy_lobby_order: not the grouped one).
-- RFA-Mod: a team's logo (the team modes) for a text's markup: Red Faction's star and fist, the blue team's EDF badge
-- (Armageddon's own white badge pictures, as the loader's rfa_anarchy_logos names them), in the team's colour.
function vdo_player_list_rfa_logo(team, scale)
	local logos = _GetAnyGlobalSilent("rfa_anarchy_logos")
	if logos == nil or (team ~= 0 and team ~= 1) then
		return ""
	end
	local red, blue, size = logos()
	if red == nil or blue == nil then
		return ""
	end
	scale = (scale or 0.5) * (size or 1)
	local picture = blue
	local colour = "#4090FF"
	if team == 0 then
		picture = red
		colour = "#FF5040"
	end
	return "[color:" .. colour .. "][format][scale:" .. (scale or 0.5) .. "][image:" .. picture .. "][/format][color:#FFFFFF] "
end

RFA_TEAM_TINTS = {{170, 30, 24}, {28, 70, 190}}
-- (the card's background is its "bar", which the game sets black on every highlight change: Vdo_player_line's
-- set_highlight, wrapped once here to colour it again by the line's team)
function vdo_player_list_rfa_bar_colour(line)
	local team = line.rfa_team
	if team ~= 0 and team ~= 1 then
		return
	end
	local bar = Vdo_base_object:new("bar", line.handle)
	local c = RFA_TEAM_TINTS[team + 1]
	bar:set_color(c[1], c[2], c[3])
	if line.rfa_highlit then
		bar:set_alpha(0.95)
	else
		bar:set_alpha(0.7)
	end
end
function vdo_player_list_rfa_wrap_highlight()
	if Vdo_player_line == nil or Vdo_player_line.rfa_set_highlight_game ~= nil then
		return
	end
	Vdo_player_line.rfa_set_highlight_game = Vdo_player_line.set_highlight
	Vdo_player_line.set_highlight = function(self, on_off)
		Vdo_player_line.rfa_set_highlight_game(self, on_off)
		self.rfa_highlit = on_off
		vdo_player_list_rfa_bar_colour(self)
	end
end
-- RFA-Mod: the team's logo on a card: a picture of its own (a copy of the card's leader icon, its picture the team's
-- logo, RFA_CARD_LOGO across in the card's own units, about half a screen pixel each), under the bar to the right of
-- the portraits and the level (RFA_CARD_LOGO_DX / _DY from the name's place). (In the name's own text it came out
-- tiny, and the name text is too short for the markup.)
RFA_CARD_LOGO = 60
RFA_CARD_LOGO_DX = 210
RFA_CARD_LOGO_DY = 33	-- (the picture's middle: the logo whole between its bar and the next card's, in the portrait row)
function Vdo_player_list:rfa_card_logo(line, team)
	if line.name_text == nil then
		return
	end
	if line.rfa_name_xy == nil then
		local x, y = line.name_text:get_anchor()
		line.rfa_name_xy = {x, y}
	end
	local nx, ny = line.rfa_name_xy[1], line.rfa_name_xy[2]
	local logos = _GetAnyGlobalSilent("rfa_anarchy_logos")
	local red, blue = nil, nil
	if logos ~= nil then
		red, blue = logos()
	end
	if (team ~= 0 and team ~= 1) or red == nil or blue == nil or line.host_icon == nil then
		if line.rfa_logo ~= nil then
			line.rfa_logo:set_visible(false)
		end
		return
	end
	if line.rfa_logo == nil then
		line.rfa_logo = Vdo_base_object:clone(line.host_icon.handle, line.handle)
	end
	local logo = line.rfa_logo
	local picture = blue
	if team == 0 then
		picture = red
	end
	if line.rfa_logo_picture ~= picture then
		logo:set_image(picture)
		line.rfa_logo_picture = picture
	end
	logo:set_actual_size(RFA_CARD_LOGO, RFA_CARD_LOGO)
	logo:set_color(255, 255, 255)
	logo:set_anchor(nx + RFA_CARD_LOGO_DX, ny + RFA_CARD_LOGO_DY)
	logo:set_visible(true)
	line.name_text:set_anchor(nx, ny)	-- (where the game has it: the logo's no longer in front of it)
end
function Vdo_player_list:rfa_tint_card(line, team, name)
	vdo_player_list_rfa_wrap_highlight()
	self:rfa_card_logo(line, team)
	if team ~= 0 and team ~= 1 then
		team = -1
	end
	local was = line.rfa_team or -1
	line.rfa_team = team
	if team ~= -1 then
		vdo_player_list_rfa_bar_colour(line)
	elseif was ~= -1 then
		line:set_highlight(line.rfa_highlit == true)	-- (the game's black bar again)
	end
end
function Vdo_player_list:rfa_team_colors(team_mode)
	local names = {}
	local count = {0, 0}
	local team_of = _GetAnyGlobalSilent("rfa_anarchy_lobby_team")
	local bot_team_of = _GetAnyGlobalSilent("rfa_anarchy_lobby_bot_team")
	local player_teams = {}
	local bot_teams = {}
	for idx, slot in ipairs(self.slots or {}) do
		local team = -1
		local name = nil
		if slot.info ~= nil and slot.info.name ~= nil then
			name = slot.info.name
			names[#names + 1] = name
		end
		if team_mode then
			if team_of ~= nil and name ~= nil then
				team = team_of(name)
			end
			if team ~= 0 and team ~= 1 then
				team = (idx - 1) % 2
			end
			count[team + 1] = count[team + 1] + 1
		end
		player_teams[idx] = team
		self:rfa_tint_card(slot.graphic, team, name)
	end
	for i, line in ipairs(self.rfa_bots or {}) do
		local team = -1
		if team_mode then
			if bot_team_of ~= nil then
				team = bot_team_of(i)
			end
			if team ~= 0 and team ~= 1 then
				team = 0
				if count[2] < count[1] then
					team = 1
				end
			end
			count[team + 1] = count[team + 1] + 1
		end
		bot_teams[i] = team
		self:rfa_tint_card(line, team, line.rfa_name_base)
	end
	-- (grouped: redrawn only when the teams change)
	local key = ""
	if team_mode then
		key = "T"
		for idx, team in ipairs(player_teams) do
			key = key .. team
		end
		key = key .. "/"
		for i, team in ipairs(bot_teams) do
			key = key .. team
		end
		self.rfa_group = {players = player_teams, bots = bot_teams}
	else
		self.rfa_group = nil
	end
	if key ~= (self.rfa_group_key or "") then
		self.rfa_group_key = key
		self:arrange_players()
	end
	return names
end

-- RFA-Mod: Team Anarchy: the highlight one card up (-1) or down (1) in the grouped order; false when not grouped.
function Vdo_player_list:rfa_group_move(direction)
	local bots = self.rfa_bots or {}
	local player_places, bot_places = self:rfa_group_places(#(self.slots or {}), #bots)
	if player_places == nil then
		return false
	end
	local total = #self.slots + #bots
	if total < 1 then
		return false
	end
	local place = 1
	local bot = self.rfa_bot_cursor or 0
	if bot > 0 and bot_places[bot] ~= nil then
		place = bot_places[bot]
	elseif player_places[self.current_player or 1] ~= nil then
		place = player_places[self.current_player or 1]
	end
	local new_place = place + direction
	if new_place < 1 then
		new_place = total
	elseif new_place > total then
		new_place = 1
	end
	for idx, at in pairs(player_places) do
		if at == new_place then
			self.current_player = idx
			self.rfa_bot_cursor = 0
		end
	end
	for i, at in pairs(bot_places) do
		if at == new_place then
			self.rfa_bot_cursor = i
		end
	end
	if new_place ~= place then
		play_ui_sound( "INT_TOGGLE_UD" )
	end
	self.rfa_scroll = self.rfa_scroll or 0
	if new_place > self.rfa_scroll + RFA_VISIBLE_SLOTS then
		self.rfa_scroll = new_place - RFA_VISIBLE_SLOTS
	elseif new_place <= self.rfa_scroll then
		self.rfa_scroll = new_place - 1
	end
	self:arrange_players()
	if (self.rfa_bot_cursor or 0) == 0 then
		for idx, val in pairs( self.slots ) do
			self.slots[idx].graphic:set_highlight(false)
		end
		self:draw_cursor(self.cursor_enabled)
	end
	return true
end

-- RFA-Mod: Team Anarchy's grouped places: each player's (by slot) and bot's place in the list (1 the top), Red's
-- players, Red's bots, Blue's players, Blue's bots; nil when not grouped (or the teams are for other slots).
function Vdo_player_list:rfa_group_places(num_slots, num_bots)
	local group = self.rfa_group
	if group == nil or #group.players ~= num_slots or #group.bots ~= num_bots then
		return nil
	end
	local player_places = {}
	local bot_places = {}
	local place = 1
	for t = 0, 1 do
		for idx = 1, num_slots do
			if group.players[idx] == t then
				player_places[idx] = place
				place = place + 1
			end
		end
		for i = 1, num_bots do
			if group.bots[i] == t then
				bot_places[i] = place
				place = place + 1
			end
		end
	end
	return player_places, bot_places
end

RFA_CARDS_LAST_MATCH = false	-- (the previous match's kills and deaths on the lobby's cards: off, at the user's asking)
function Vdo_player_list:rfa_last_match(line, name, is_bot)
	local kills = -1
	local deaths = -1
	if RFA_CARDS_LAST_MATCH and rfa_anarchy_last_match ~= nil and name ~= nil then
		kills, deaths = rfa_anarchy_last_match(name, is_bot)
	end
	if kills == nil or kills < 0 then
		if line.rfa_kills ~= nil then
			line.rfa_kills:set_visible(false)
			line.rfa_deaths:set_visible(false)
		end
		return
	end
	if line.rfa_kills == nil then
		line.rfa_kills = Vdo_base_object:clone(line.name_text.handle, line.handle)
		line.rfa_deaths = Vdo_base_object:clone(line.name_text.handle, line.handle)
	end
	-- (right beside the emblem, "badge": its frame is 67 x 29 in its own document, at the badge's anchor, scaled as the badge is)
	local x, y = line.name_text:get_anchor()
	local badge = vint_object_find("badge", line.handle)
	if badge ~= nil and badge ~= 0 then
		local badge_x, badge_y = vint_get_property(badge, "anchor")
		local scale_x, scale_y = vint_get_property(badge, "scale")
		if badge_x ~= nil and badge_y ~= nil then
			if scale_x == nil or scale_x <= 0 then
				scale_x = 1
			end
			if scale_y == nil or scale_y <= 0 then
				scale_y = 1
			end
			x = badge_x + 67 * scale_x + 6
			y = badge_y + 14.5 * scale_y
		end
	end
	line.rfa_kills:set_text("Previous Match:   K/D: " .. vdo_player_list_rfa_kd(kills, deaths))	-- (on the label's line: all three on one ran off the slot)
	line.rfa_deaths:set_text("KILLS: " .. kills .. "   DEATHS: " .. deaths)	-- (each number right after its label, as the scoreboard has it)
	line.rfa_kills:set_scale(0.7, 0.7)
	line.rfa_deaths:set_scale(0.7, 0.7)
	line.rfa_kills:set_anchor(x, y - 18)	-- (the label over the numbers, the pair centred on the emblem)
	line.rfa_deaths:set_anchor(x, y)
	line.rfa_kills:set_color(230, 230, 230)
	line.rfa_deaths:set_color(230, 230, 230)
	line.rfa_kills:set_alpha(1)
	line.rfa_deaths:set_alpha(1)
	line.rfa_kills:set_visible(true)
	line.rfa_deaths:set_visible(true)
end

-- RFA-Mod: the player's Anarchy level (rfa_anarchy_progress) as the number by his emblem, in his own slot
-- (rfa_anarchy_is_me). The badge's own update (vdo_mp_badge, every 0.1 s) only ever raises its number, so the level it
-- keeps is set past any rank for the shown one to stay.
function Vdo_player_list:rfa_level(line, name)
	if rfa_anarchy_progress == nil or rfa_anarchy_is_me == nil or name == nil or line.badge == nil then
		return
	end
	if not rfa_anarchy_is_me(name) then
		return
	end
	local level = rfa_anarchy_progress()
	local badge_level = vint_object_find("badge_level", line.badge.handle)
	if badge_level ~= nil and badge_level ~= 0 then
		vint_set_property(badge_level, "text_tag", "" .. level)
		line.badge.player_level = 1000000
	end
end

-- RFA-Mod: a scrollbar beside the slots while they don't all fit (RFA_VISIBLE_SLOTS at once): a rail the slots' height
-- and a tab showing which are in view. Each is a copy of a whole slot line (a piece of a line copied stays inside the
-- line, and every line copied after carried it, dep163) with all but its plain square ("hint_bar_bg3_1") hidden.
-- x, y: the first slot's place unscrolled; first: the first slot shown.
function Vdo_player_list:rfa_scroll_piece()
	local piece = Vdo_player_line:clone(self.player_line.handle, self.handle)
	local hidden = {"name_text", "badge", "headset_icon", "leader_icon", "badge_tech", "mini_portrait", "bar_gradient", "highlight"}
	for i, name in ipairs(hidden) do
		local object = vint_object_find(name, piece.handle)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "visible", false)
		end
	end
	for i, name in ipairs({"background_bar", "bar", "hint_bar_bg3_1"}) do
		local object = vint_object_find(name, piece.handle)
		if object ~= nil and object ~= 0 then
			vint_set_property(object, "anchor", 0, 0)	-- (the square at the piece's own place)
			vint_set_property(object, "visible", true)
		end
	end
	piece:set_alpha(1)
	piece.square = Vdo_base_object:new("hint_bar_bg3_1", piece.handle)
	return piece
end

RFA_SCROLLBAR_COLOR = {30, 150, 255}	-- RFA-Mod: the scrollbar's blue

function Vdo_player_list:rfa_scrollbar(total, first, x, y, spacing)
	if total <= RFA_VISIBLE_SLOTS then
		if self.rfa_rail ~= nil then
			self.rfa_rail:set_visible(false)
			self.rfa_thumb:set_visible(false)
		end
		return
	end
	if self.rfa_rail == nil then
		self.rfa_rail = self:rfa_scroll_piece()
		self.rfa_thumb = self:rfa_scroll_piece()
	end
	local height = spacing * (RFA_VISIBLE_SLOTS - 1) + 65
	local bar_x = x + 420	-- (clear of the slots' bars and the highlight's line under them, a little further out)
	self.rfa_rail.square:set_property("screen_size", 6, height)
	self.rfa_rail.square:set_color(RFA_SCROLLBAR_COLOR[1], RFA_SCROLLBAR_COLOR[2], RFA_SCROLLBAR_COLOR[3])
	self.rfa_rail:set_anchor(bar_x, y)
	self.rfa_rail:set_alpha(0.3)
	self.rfa_rail:set_visible(true)
	local tab = height * RFA_VISIBLE_SLOTS / total
	if tab < 14 then
		tab = 14
	end
	local place = 0
	if total > RFA_VISIBLE_SLOTS then
		place = (height - tab) * (first - 1) / (total - RFA_VISIBLE_SLOTS)
	end
	self.rfa_thumb.square:set_property("screen_size", 6, tab)
	self.rfa_thumb.square:set_color(RFA_SCROLLBAR_COLOR[1], RFA_SCROLLBAR_COLOR[2], RFA_SCROLLBAR_COLOR[3])
	self.rfa_thumb:set_anchor(bar_x, y + place)
	self.rfa_thumb:set_alpha(1)
	self.rfa_thumb:set_visible(true)
end

-- RFA-Mod: an Anarchy bot's emblem (mp_badges.xtbl's icons, two of them over a backdrop, in colours of its own),
-- the same for a bot wherever it shows (the lobby's slots, the scoreboard). badge_handle: a badge object.
RFA_BADGE_ICONS = {"ui_badge_icon_volhead", "ui_badge_icon_amruko1", "ui_badge_icon_amruko2", "ui_badge_icon_bio", "ui_badge_icon_bird",
	"ui_badge_icon_edf", "ui_badge_icon_fist", "ui_badge_icon_fiststar", "ui_badge_icon_foot", "ui_badge_icon_globe", "ui_badge_icon_hexstar",
	"ui_badge_icon_miner", "ui_badge_icon_nano", "ui_badge_icon_plasma", "ui_badge_icon_rad", "ui_badge_icon_rfa", "ui_badge_icon_skull",
	"ui_badge_icon_sopot", "ui_badge_icon_sr", "ui_badge_icon_star", "ui_badge_icon_ultor"}
RFA_BADGE_COLORS = {{220, 40, 40}, {40, 120, 230}, {240, 200, 30}, {40, 180, 80}, {235, 235, 235}, {150, 60, 210}, {255, 130, 20},
	{45, 45, 45}, {30, 200, 200}, {200, 90, 140}, {120, 80, 40}, {160, 200, 60}}

function rfa_anarchy_bot_badge(badge_handle, bot_index)
	-- (small whole numbers only: the game's Lua numbers may be single floats)
	local icon_1 = (bot_index * 8 + 3) % #RFA_BADGE_ICONS + 1
	local icon_2 = (bot_index * 13 + 11) % #RFA_BADGE_ICONS + 1
	if icon_2 == icon_1 then
		icon_2 = icon_1 % #RFA_BADGE_ICONS + 1
	end
	local color_1 = (bot_index * 5 + 1) % #RFA_BADGE_COLORS + 1
	local color_2 = (bot_index * 7 + 4) % #RFA_BADGE_COLORS + 1
	if color_2 == color_1 then
		color_2 = color_1 % #RFA_BADGE_COLORS + 1
	end
	local color_3 = (bot_index * 11 + 7) % #RFA_BADGE_COLORS + 1
	while color_3 == color_1 or color_3 == color_2 do
		color_3 = color_3 % #RFA_BADGE_COLORS + 1
	end
	local image_1 = Vdo_base_object:new("badge_icon_1", badge_handle)
	local image_2 = Vdo_base_object:new("badge_icon_2", badge_handle)
	local image_bg = Vdo_base_object:new("badge_icon_bg", badge_handle)
	local level = Vdo_base_object:new("badge_level", badge_handle)
	image_1:set_image(RFA_BADGE_ICONS[icon_1])
	image_2:set_image(RFA_BADGE_ICONS[icon_2])
	local c = RFA_BADGE_COLORS[color_1]
	image_1:set_property("tint", c[1], c[2], c[3])
	c = RFA_BADGE_COLORS[color_2]
	image_2:set_property("tint", c[1], c[2], c[3])
	c = RFA_BADGE_COLORS[color_3]
	image_bg:set_property("tint", c[1], c[2], c[3])
	local bot_level = ""
	if rfa_anarchy_bot_level ~= nil then
		bot_level = "" .. rfa_anarchy_bot_level(bot_index)	-- (its made-up Anarchy level, the same all session)
	end
	level:set_text(bot_level)
end
