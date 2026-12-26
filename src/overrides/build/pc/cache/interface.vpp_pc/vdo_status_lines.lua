
function vdo_status_lines_init()
end

function vdo_status_lines_cleanup()
end

-- Inherited from Vdo_base_object
Vdo_status_lines = Vdo_base_object:new_base()

function Vdo_status_lines:init()
	-- set up the names for the items
	self.original_line_item = Vdo_status_line_item:new("status_item", self.handle)
	self.status_grp = Vdo_status_line_item:new("status_grp", self.handle)

	self.status_grp_anchor_anim = Vdo_anim_object:new("status_grp_anchor_anim", self.handle)
	self.status_grp_anchor_twn = Vdo_tween_object:new("status_grp_anchor_twn", self.handle)

	self.status_count = 0

	self.status_grp_anchor_anim:stop()

	self.status_clones = {}
end


function Vdo_status_lines:update(text_string, alignment, color, delete_copies)
	local gap = 3

	-- if there are any matches to the string, delete the old copy
	if delete_copies == nil then
		delete_copies = false
	end

	if delete_copies == true then
		local temp_idx
		local temp_height = 0
		local move_higher_clones = false

		for idx, clone in pairs(self.status_clones)do
			-- if the new string matches a cloned string, SHORYUKEN!
			if clone.text_string == text_string then
				-- if the first slot was the dupe, then FADC ( hold mp + mp, dash )
				if clone.slot == 1 then
					clone.item:refresh_alpha_anim()
					return
				end

				-- if not the first slot then continue
				temp_idx = idx
				temp_height = clone.item_height

				self.status_clones[idx].item:object_destroy()
				self.status_clones[idx] = nil

				move_higher_clones = true
			end
		end

		if move_higher_clones == true then
			for idx, clone in pairs(self.status_clones) do
				-- we know what's deleted, now move all clones that appear above it, downward
				-- any above it will actually use lower indexes
				if idx < temp_idx then
					clone.space_to_move = temp_height + gap
				end
			end
			move_higher_clones = false
		end
	end

	-- delete the the 5th slot that would be going to slot 6
	for idx, clone in pairs(self.status_clones) do
		if clone ~= nil then

			clone.slot = clone.slot + 1
			-- delete any extras over slot 5
			if clone.slot > 5 then
				self.status_clones[idx].item:object_destroy()
				self.status_clones[idx] = nil
			end
		end
	end

	self.status_count = self.status_count + 1

	-- turn original visible true for the moment, make a clone, then hide the original again
	self.original_line_item:set_visible(true)

	local status_item_clone = Vdo_status_line_item:clone(self.original_line_item.handle)
	self.original_line_item:set_visible(true)

	-- set up current clone as a table
	self.status_clones[self.status_count] = {}
	local current_clone = self.status_clones[self.status_count]

	-- set clone to be inside the table
	current_clone.item = status_item_clone
	current_clone.slot = 1
	current_clone.text_string = text_string
	current_clone.space_to_move = 0

	-- update the clone item and set to visible
	current_clone.item:update_item(text_string, alignment, color)
	current_clone.item:set_visible(true)

	--find the height of the new object, set the anchor of the original, store the height in clone data
	local item_width, item_height = current_clone.item:get_property("screen_size")
	current_clone.item_height = item_height

	current_clone.end_anchor = 0

	-- RFA-Mod: rfa_downward (Anarchy's kill feed, in the top left corner as Guerrilla's: ui_hud's
	-- ui_hud_rfa_feed_place): the newest line on top, the others moved down under it, and no slide of the group
	if self.rfa_downward then
		current_clone.end_anchor = -(item_height + gap)
		for idx, clone in pairs(self.status_clones) do
			clone.end_anchor = clone.end_anchor + item_height + gap - clone.space_to_move
			clone.item:set_anchor(0, clone.end_anchor)
			clone.space_to_move = 0
		end
		return
	end

	for idx, clone in pairs(self.status_clones) do

		--adjust the heights for all the existing stuff
		clone.end_anchor = clone.end_anchor - item_height - gap + clone.space_to_move
		clone.item:set_anchor(0, clone.end_anchor)

		clone.space_to_move = 0
	end

	self.status_grp_anchor_anim:play()
end

function Vdo_status_lines:destroy_clones()
	for idx, clone in pairs(self.status_clones) do
		if clone.item.handle ~= nil then
			self.status_clones[idx].item:object_destroy()
			self.status_clones[idx] = nil
		end
		self.status_clones[idx] = nil
	end
end
