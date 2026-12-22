extends PanelContainer
## Research panel (T, or the RP button in the top bar). Step 3b contract: the three branches
## as columns of node cards with lines to their prerequisites, a queue strip with progress,
## researcher count and speed, and a detail strip for the hovered node.
##
## Click a card (or Enter) = queue it with its missing prerequisites (DPWorld.queue_research).
## Right-click or × = dequeue (DPWorld.dequeue_research; a started node refunds its RP).
## Reads get_state() and get_research_tree(); every key is optional so an older core shows
## a "later build" note instead of breaking.

signal closed

const T := preload("res://ui/tokens.gd")
const Catalog := preload("res://scripts/build_catalog.gd")

const CARD := Vector2(204, 88)
const LANE_GAP := 14
const ROW_GAP := 22
const BRANCH_GAP := 34
const QUEUE_MAX := 8

var world: Node

var _tree: Array = []          # last get_research_tree()
var _by_id := {}               # id -> node dict
var _cards := {}               # id -> {button, name, cost, hours, state, bar, lock, x, tier}
var _layout_sig := ""
var _branch_boxes := {}        # branch id -> Branch
var _scroll: ScrollContainer
var _columns: HFlowContainer
var _stats := {}
var _queue_box: HBoxContainer
var _queue_count: Label
var _queue_note: Label
var _queue_row: HBoxContainer  # chips + note side by side while the queue is short
var _queue_col: VBoxContainer  # note drops below the chips when the queue fills the strip
var _detail := {}
var _detail_id := ""
var _hover_id := ""
var _later: Label
var _state := {}
var _chip_width := 250
var _max_rows := 1
## Card size used by the layout: CARD, narrowed when the columns would not fit the panel
## (artillery gave MG drill a fourth child, so Defence needs four lanes: nine lanes in all).
var _card := CARD


## One branch column: cards placed on a lane/row grid, prerequisite lines drawn behind them.
class Branch extends Control:
	var links: Array = []      # [[from_rect, to_rect, color], ...]

	func _draw() -> void:
		for l in links:
			var a: Rect2 = l[0]
			var b: Rect2 = l[1]
			var col: Color = l[2]
			var p0 := Vector2(a.get_center().x, a.end.y)
			var p3 := Vector2(b.get_center().x, b.position.y)
			var mid := roundf(b.position.y - ROW_GAP * 0.5)
			var pts := PackedVector2Array([p0, Vector2(p0.x, mid), Vector2(p3.x, mid), p3])
			draw_polyline(pts, col, 2.0)
			# Arrow head into the child card.
			draw_colored_polygon(PackedVector2Array([p3, p3 + Vector2(-4, -6), p3 + Vector2(4, -6)]), col)


func _init() -> void:
	theme_type_variation = "Plate"
	mouse_filter = Control.MOUSE_FILTER_STOP


## Godot hands wheel events nobody used on to the game, which would zoom the camera behind the
## panel (at the end of the list, or over the header).
func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.button_index in [MOUSE_BUTTON_WHEEL_UP,
			MOUSE_BUTTON_WHEEL_DOWN, MOUSE_BUTTON_WHEEL_LEFT, MOUSE_BUTTON_WHEEL_RIGHT]:
		accept_event()


func _ready() -> void:
	# A full screen of cards: near-opaque so the HUD and the world behind do not bleed through.
	var psb: StyleBoxFlat = get_theme_stylebox(&"panel", "Plate").duplicate()
	psb.bg_color = Color(T.SURFACE, 0.97)
	add_theme_stylebox_override(&"panel", psb)
	var v := UIKit.vbox(14)
	add_child(UIKit.margin(v, 10, 4, 10, 6))

	# Header: title, points, researchers, speed, hotkey, close.
	var head := UIKit.hbox(0)
	var title := UIKit.label("RESEARCH_TITLE", "Display")
	head.add_child(UIKit.margin(title, 0, 0, 28, 0))
	for s in [["rp", "research", "RESEARCH_POINTS", "TIP_RP"], ["cp", "command", "COMMAND_POINTS", "TIP_CP"],
			["researchers", "people", "RESEARCH_RESEARCHERS", ""], ["speed", "rotate", "RESEARCH_SPEED", "RESEARCH_SPEED_TOOLTIP"]]:
		head.add_child(_stat(s[0], s[1], s[2], s[3]))
	head.add_child(UIKit.spacer())
	head.add_child(UIKit.key_chip("T"))
	var close := UIKit.button("", "ButtonIcon", "close")
	close.tooltip_text = "RESEARCH_CLOSE_TOOLTIP"
	close.focus_mode = Control.FOCUS_NONE
	close.pressed.connect(func() -> void: closed.emit())
	head.add_child(UIKit.margin(close, 10, 0, 0, 0))
	v.add_child(head)

	# Queue strip.
	var qplate := PanelContainer.new()
	var qsb := StyleBoxFlat.new()
	qsb.bg_color = Color(T.BG, 0.6)
	qsb.border_color = T.LINE
	qsb.border_width_top = 1
	qsb.border_width_bottom = 1
	qsb.set_content_margin_all(10)
	qplate.add_theme_stylebox_override(&"panel", qsb)
	qplate.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var qrow := UIKit.hbox(12)
	var qhead := UIKit.vbox(0)
	qhead.alignment = BoxContainer.ALIGNMENT_CENTER
	qhead.custom_minimum_size = Vector2(84, 0)
	qhead.add_child(UIKit.label("RESEARCH_QUEUE", "HudTitle"))
	_queue_count = UIKit.value_label("HudCaption")
	qhead.add_child(_queue_count)
	qrow.add_child(qhead)
	qrow.add_child(VSeparator.new())
	_queue_col = UIKit.vbox(6)
	_queue_col.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_queue_col.alignment = BoxContainer.ALIGNMENT_CENTER
	qrow.add_child(_queue_col)
	_queue_box = UIKit.hbox(8)
	_queue_box.custom_minimum_size = Vector2(0, 56)
	_queue_row = UIKit.hbox(12)
	_queue_row.add_child(_queue_box)
	_queue_col.add_child(_queue_row)
	_queue_note = UIKit.value_label("HudLabel", T.TEXT_MUTED)
	_queue_note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_queue_note.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_queue_note.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_queue_note.custom_minimum_size = Vector2(300, 0)
	_queue_row.add_child(_queue_note)
	qplate.add_child(qrow)
	v.add_child(qplate)

	# Branch columns (filled when the tree arrives). Columns that do not fit side by side wrap
	# to the next line and the tree scrolls, so header, queue and detail strip stay on screen
	# however many nodes the core adds. Sideways scrolling is only for a branch that is wider
	# than the panel by itself.
	_scroll = ScrollContainer.new()
	_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_scroll.follow_focus = true
	v.add_child(_scroll)
	_columns = HFlowContainer.new()
	_columns.add_theme_constant_override(&"h_separation", BRANCH_GAP)
	_columns.add_theme_constant_override(&"v_separation", BRANCH_GAP)
	_columns.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_scroll.add_child(_columns)
	_later = UIKit.label("RESEARCH_UNAVAILABLE", "BodyMuted")
	_later.visible = false
	v.add_child(_later)

	v.add_child(HSeparator.new())
	v.add_child(_build_detail())


func _stat(key: String, icon_name: String, caption: String, tip: String) -> Control:
	var cell := UIKit.hbox(8)
	cell.add_child(UIKit.icon(icon_name, 20, T.ACCENT if key == "rp" else T.TEXT_MUTED))
	var col := UIKit.vbox(0)
	col.add_child(UIKit.label(caption, "HudCaption"))
	var val := UIKit.value_label("HudValue")
	col.add_child(val)
	cell.add_child(col)
	var m := UIKit.margin(cell, 14, 0, 14, 0)
	m.mouse_filter = Control.MOUSE_FILTER_PASS
	m.tooltip_text = tip
	_stats[key] = val
	var wrap := UIKit.hbox(0)
	wrap.add_child(VSeparator.new())
	wrap.add_child(m)
	return wrap


func _build_detail() -> Control:
	var row := UIKit.hbox(16)
	row.custom_minimum_size = Vector2(0, 66)
	var badge := PanelContainer.new()
	var bsb := StyleBoxFlat.new()
	bsb.bg_color = T.BG
	bsb.border_color = T.LINE
	bsb.set_border_width_all(1)
	badge.add_theme_stylebox_override(&"panel", bsb)
	badge.custom_minimum_size = Vector2(56, 56)
	badge.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	badge.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var art := UIKit.icon("research", 34, T.TEXT, true)
	art.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	badge.add_child(art)
	var tier := UIKit.value_label("HudValue")
	tier.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	tier.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	badge.add_child(tier)
	row.add_child(badge)
	var tv := UIKit.vbox(2)
	tv.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tv.alignment = BoxContainer.ALIGNMENT_CENTER
	var name := UIKit.value_label("HudTitle")
	tv.add_child(name)
	var desc := UIKit.value_label("BodyMuted")
	desc.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	tv.add_child(desc)
	row.add_child(tv)
	var facts := UIKit.vbox(3)
	facts.alignment = BoxContainer.ALIGNMENT_CENTER
	facts.custom_minimum_size = Vector2(330, 0)
	var f1 := UIKit.value_label("HudLabel")
	var f2 := UIKit.value_label("HudLabel", T.TEXT_MUTED)
	f2.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	facts.add_child(f1)
	facts.add_child(f2)
	row.add_child(facts)
	var act := UIKit.button("", "ButtonPrimary", "research")
	act.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	act.focus_mode = Control.FOCUS_NONE
	act.custom_minimum_size = Vector2(196, 0)
	act.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	act.pressed.connect(_on_detail_action)
	row.add_child(act)
	_detail = {"art": art, "tier": tier, "name": name, "desc": desc, "f1": f1, "f2": f2, "act": act}
	return row


# --- Public -------------------------------------------------------------------

func refresh(s: Dictionary) -> void:
	_state = s
	var tree: Array = world.call("get_research_tree") if world and world.has_method("get_research_tree") else []
	# Step 3f: vehicle nodes filed under a "vehicles" branch go to the column the UI picked.
	for n in tree:
		var id := str(n.get("id", ""))
		var known := Catalog.BRANCHES.any(func(b: Array) -> bool: return b[0] == str(n.get("branch", "")))
		if Catalog.RESEARCH_BRANCH.has(id) and not known:
			n["branch"] = Catalog.RESEARCH_BRANCH[id]
		if Catalog.RESEARCH_GROUP.has(id):
			n["branch"] = Catalog.RESEARCH_GROUP[id]
	_tree = tree
	_by_id.clear()
	for n in tree:
		_by_id[str(n.get("id", ""))] = n
	_later.visible = tree.is_empty()
	_scroll.visible = not tree.is_empty()
	_rebuild_if_needed()
	_refresh_stats(s)
	_refresh_cards(s)
	_refresh_queue(s)
	_refresh_detail()


## Focus a card for keyboard users who opened the panel with T: what is being researched,
## else the first queued node, else the first available one.
func focus_first() -> void:
	var pick := ""
	var q := _queue_ids(_state)
	if not q.is_empty():
		pick = q[0]
	else:
		for n in _tree:
			if str(n.get("state", "")) == "available":
				pick = str(n.id)
				break
	if pick == "" and not _cards.is_empty():
		pick = _cards.keys()[0]
	if _cards.has(pick):
		_focus_card(pick)


## Show this node in the detail strip (e.g. opened from a locked build tile).
func show_node(id: String) -> void:
	_detail_id = id
	if _cards.has(id):
		_focus_card(id)
	_refresh_detail()


## Focus a card and bring it into view. follow_focus alone misses it when the panel has only
## just opened: the cards have no place yet, so scroll again once the layout has settled.
func _focus_card(id: String) -> void:
	var card: Button = _cards[id].button
	card.grab_focus()
	await get_tree().process_frame
	await get_tree().process_frame
	if is_instance_valid(card) and card.is_inside_tree() and card.has_focus():
		_scroll.ensure_control_visible(card)


# --- Layout -------------------------------------------------------------------

func _rebuild_if_needed() -> void:
	var sig := ""
	for n in _tree:
		sig += "%s<%s;" % [n.get("id", ""), ",".join(PackedStringArray(n.get("requires", [])))]
	sig += TranslationServer.get_locale()
	if sig == _layout_sig:
		return
	_layout_sig = sig
	for c in _columns.get_children():
		_columns.remove_child(c)
		c.queue_free()
	_cards.clear()
	_branch_boxes.clear()
	_card = CARD
	_build_columns()
	# Too wide for the panel: narrow the cards so every column fits, and lay out again.
	var lanes := 0
	var width := 0.0
	for wrap in _columns.get_children():
		var l := int(wrap.get_meta("lanes", 1))
		lanes += l
		width += l * CARD.x + (l - 1) * LANE_GAP
	width += maxi(0, _columns.get_child_count() - 1) * BRANCH_GAP
	var avail := (size.x if size.x > 0.0 else get_viewport_rect().size.x - 48.0) - 20.0 \
			- get_theme_stylebox(&"panel").get_minimum_size().x
	var over := width - avail
	if over > 0.5 and lanes > 0:
		_card = Vector2(floorf(CARD.x - over / float(lanes)), CARD.y)
		for c in _columns.get_children():
			_columns.remove_child(c)
			c.queue_free()
		_cards.clear()
		_branch_boxes.clear()
		_build_columns()


func _build_columns() -> void:
	# Every column may use as many rows as the tallest prerequisite chain (construction: T2..T7),
	# so childless root nodes fill holes instead of widening their column (step 3d added a third
	# child to MG drill; four economy lanes plus three defence lanes no longer fit 1920 px).
	_max_rows = 1
	for b in Catalog.BRANCHES:
		var bn: Array = []
		for n in _tree:
			if str(n.get("branch", "")) == b[0]:
				bn.append(n)
		var d := _depths(bn)
		for id in d:
			_max_rows = maxi(_max_rows, int(d[id]) + 1)
	var cols := {}  # branch id -> its column (VBox), for stacked branches
	for b in Catalog.BRANCHES:
		var nodes: Array = []
		for n in _tree:
			if str(n.get("branch", "")) == b[0]:
				nodes.append(n)
		if nodes.is_empty():
			continue
		var col := _build_branch(b, nodes)
		var host := str(Catalog.BRANCH_STACK.get(b[0], ""))
		if cols.has(host):
			# Step 3e: Intel goes under Economy (a fourth column does not fit 1920 px).
			var hc: VBoxContainer = cols[host]
			hc.add_child(UIKit.margin(col, 0, ROW_GAP - 10, 0, 0))
			hc.set_meta("lanes", maxi(int(hc.get_meta("lanes", 1)), int(col.get_meta("lanes", 1))))
		else:
			var wrap := UIKit.vbox(0)
			wrap.add_child(col)
			wrap.set_meta("lanes", int(col.get_meta("lanes", 1)))
			_columns.add_child(wrap)
			cols[b[0]] = wrap
	# Nodes of an unknown branch (newer core): one extra column so nothing is hidden.
	var rest: Array = []
	var known := Catalog.BRANCHES.map(func(b: Array) -> String: return b[0])
	for n in _tree:
		if not (str(n.get("branch", "")) in known):
			rest.append(n)
	if not rest.is_empty():
		_columns.add_child(_build_branch(["other", "BRANCH_OTHER", "research"], rest))


func _build_branch(b: Array, nodes: Array) -> Control:
	var col := UIKit.vbox(10)
	var head := UIKit.hbox(8)
	head.add_child(UIKit.icon(b[2], 18, T.TEXT_MUTED))
	head.add_child(UIKit.label(b[1], "HudStrong", T.TEXT_MUTED))
	col.add_child(head)
	# Grid placement: row = depth (longest prerequisite chain inside the branch), lane =
	# the parent's lane when free, else the next free lane to the right. Leaf roots (no
	# prerequisite and nothing that needs them in this branch) are placed last, into the first
	# free slot that no prerequisite line runs through.
	nodes = _order_for_layout(nodes)
	var in_branch := {}
	var has_child := {}
	for n in nodes:
		in_branch[str(n.get("id", ""))] = true
	for n in nodes:
		for r in n.get("requires", []):
			has_child[str(r)] = true
	var leaves: Array = []
	var depth := {}
	var lane := {}
	var taken := {}
	var lanes := 1
	var rows := 1
	for n in nodes:
		var id := str(n.get("id", ""))
		var root := true
		for r in n.get("requires", []):
			if in_branch.has(str(r)):
				root = false
		if root and not has_child.has(id) and nodes.size() > 1:
			leaves.append(n)
			continue
		var d := 0
		var parent_lane := 0
		for r in n.get("requires", []):
			if depth.has(str(r)):
				if int(depth[r]) + 1 > d:
					d = int(depth[r]) + 1
					parent_lane = int(lane[r])
		var l := parent_lane
		if taken.has(Vector2i(l, d)):
			# Parent's lane taken: the nearest free lane the branch already has, else a new one
			# (step 3e: keeps Intel at two lanes; the line elbows into the card).
			l = -1
			for k in lanes:
				if not taken.has(Vector2i(k, d)) and (l < 0 or absi(k - parent_lane) < absi(l - parent_lane)):
					l = k
			if l < 0:
				l = lanes
		taken[Vector2i(l, d)] = true
		depth[id] = d
		lane[id] = l
		lanes = maxi(lanes, l + 1)
		rows = maxi(rows, d + 1)
	# Slots a prerequisite line runs through: the parent's lane between parent and child row.
	var crossed := {}
	for n in nodes:
		var id := str(n.get("id", ""))
		if not depth.has(id):
			continue
		for r in n.get("requires", []):
			if depth.has(str(r)):
				for row in range(int(depth[r]) + 1, int(depth[id])):
					crossed[Vector2i(int(lane[r]), row)] = true
	for n in leaves:
		var id := str(n.get("id", ""))
		var spot := Vector2i(-1, -1)
		for row in maxi(rows, _max_rows):
			for l in lanes:
				var c := Vector2i(l, row)
				if not taken.has(c) and not crossed.has(c):
					spot = c
					break
			if spot.x >= 0:
				break
		if spot.x < 0:
			spot = Vector2i(lanes, 0)
		taken[spot] = true
		depth[id] = spot.y
		lane[id] = spot.x
		lanes = maxi(lanes, spot.x + 1)
		rows = maxi(rows, spot.y + 1)
	var area := Branch.new()
	area.mouse_filter = Control.MOUSE_FILTER_IGNORE
	area.custom_minimum_size = Vector2(lanes * _card.x + (lanes - 1) * LANE_GAP, rows * _card.y + (rows - 1) * ROW_GAP)
	col.set_meta("lanes", lanes)
	var rects := {}
	for n in nodes:
		var id := str(n.get("id", ""))
		var pos := Vector2(int(lane[id]) * (_card.x + LANE_GAP), int(depth[id]) * (_card.y + ROW_GAP))
		var ext: Array = []
		for r in n.get("requires", []):
			if not in_branch.has(str(r)):
				ext.append(str(r))
		var card := _build_card(n, ext)
		card.position = pos
		card.size = _card
		area.add_child(card)
		rects[id] = Rect2(pos, _card)
	for n in nodes:
		var id := str(n.get("id", ""))
		for r in n.get("requires", []):
			if rects.has(str(r)):
				area.links.append([rects[str(r)], rects[id], T.LINE, str(r), id])
	col.add_child(area)
	_branch_boxes[b[0]] = area
	return col


## Longest in-branch prerequisite chain per node (row index), for the shared row budget.
static func _depths(nodes: Array) -> Dictionary:
	var depth := {}
	for n in nodes:
		var d := 0
		for r in n.get("requires", []):
			if depth.has(str(r)):
				d = maxi(d, int(depth[str(r)]) + 1)
		depth[str(n.get("id", ""))] = d
	return depth


## Tree order, except that the prerequisites of a node with two of them (irrigation: self-
## sufficiency + groundwater pumps, step 3c) are put next to each other, so they land in
## neighbouring lanes and both lines run straight into the child instead of past other cards.
static func _order_for_layout(nodes: Array) -> Array:
	var in_branch := {}
	for n in nodes:
		in_branch[str(n.get("id", ""))] = n
	var out: Array = []
	var placed := {}
	for n in nodes:
		var id := str(n.get("id", ""))
		if placed.has(id):
			continue
		out.append(n)
		placed[id] = true
		for c in nodes:
			var reqs: Array = Array(c.get("requires", []))
			if reqs.size() < 2 or not (id in reqs):
				continue
			for r in reqs:
				var rid := str(r)
				if placed.has(rid) or not in_branch.has(rid):
					continue
				var ready := true
				for rr in in_branch[rid].get("requires", []):
					if in_branch.has(str(rr)) and not placed.has(str(rr)):
						ready = false
				if ready:
					out.append(in_branch[rid])
					placed[rid] = true
	return out


func _build_card(n: Dictionary, ext: Array = []) -> Button:
	var id := str(n.get("id", ""))
	var b := Button.new()
	b.toggle_mode = false
	b.focus_mode = Control.FOCUS_ALL
	b.custom_minimum_size = _card
	b.auto_translate_mode = Node.AUTO_TRANSLATE_MODE_DISABLED
	b.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	b.pressed.connect(_on_card_pressed.bind(id))
	b.gui_input.connect(func(e: InputEvent) -> void:
		if e is InputEventMouseButton and e.pressed and e.button_index == MOUSE_BUTTON_RIGHT:
			_dequeue(id)
			b.accept_event())
	b.mouse_entered.connect(func() -> void:
		_hover_id = id
		_refresh_detail())
	b.mouse_exited.connect(func() -> void:
		if _hover_id == id:
			_hover_id = ""
			_refresh_detail())
	b.focus_entered.connect(func() -> void:
		_detail_id = id
		_refresh_detail())

	var v := UIKit.vbox(4)
	var m := UIKit.margin(v, 12, 9, 10, 8)
	m.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	b.add_child(m)
	var top := UIKit.hbox(8)
	var tier := _tier_of(id)
	var art: Control
	if tier > 0:
		art = _tier_chip(tier)
	else:
		art = UIKit.icon(Catalog.research_icon(id), 22, T.TEXT)
	art.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	top.add_child(art)
	var name := UIKit.value_label("HudStrong")
	name.text = tr(Catalog.research_name_key(id))
	name.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	name.max_lines_visible = 2
	name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	top.add_child(name)
	# A prerequisite from another branch (step 3d: CIWS needs T6 walls): a small chip, since no
	# line can reach across the columns.
	for r in ext:
		var rt := _tier_of(str(r))
		var chip: Control = _tier_chip(rt) if rt > 0 else UIKit.icon(Catalog.research_icon(str(r)), 14, T.TEXT_MUTED)
		chip.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
		chip.mouse_filter = Control.MOUSE_FILTER_PASS
		chip.tooltip_text = tr("RESEARCH_ALSO_NEEDS").format({"name": tr(Catalog.research_name_key(str(r)))})
		top.add_child(chip)
	var lock := UIKit.icon("lock", 14, T.TEXT_MUTED)
	lock.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	top.add_child(lock)
	var x := UIKit.button("", "ButtonIcon", "close")
	x.focus_mode = Control.FOCUS_NONE
	x.add_theme_constant_override(&"icon_max_width", 12)
	x.tooltip_text = "RESEARCH_DEQUEUE_TOOLTIP"
	x.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	x.custom_minimum_size = Vector2(22, 22)
	x.pressed.connect(func() -> void: _dequeue(id))
	top.add_child(x)
	v.add_child(top)
	var filler := Control.new()
	filler.size_flags_vertical = Control.SIZE_EXPAND_FILL
	filler.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.add_child(filler)
	var meta := UIKit.hbox(5)
	meta.add_child(UIKit.icon("research", 13, T.ACCENT))
	var cost := UIKit.value_label("HudStrong")
	cost.text = Settings.fmt_int(int(n.get("cost", 0)))
	meta.add_child(cost)
	meta.add_child(UIKit.margin(UIKit.icon("clock", 13), 6, 0, 0, 0))
	var hours := UIKit.value_label("HudCaption")
	hours.text = tr("RESEARCH_HOURS").format({"n": _fmt_hours(float(n.get("hours", 0.0)))})
	meta.add_child(hours)
	meta.add_child(UIKit.spacer())
	var st := UIKit.value_label("HudCaption")
	st.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	meta.add_child(st)
	var check := UIKit.icon("check", 14, T.OK)
	meta.add_child(check)
	v.add_child(meta)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarAccent"
	bar.show_percentage = false
	bar.max_value = 1.0
	bar.custom_minimum_size = Vector2(0, 4)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.add_child(bar)
	_cards[id] = {"button": b, "name": name, "cost": cost, "hours": hours, "state": st, "bar": bar,
			"lock": lock, "x": x, "check": check, "art": art}
	return b


## Small "T3" chip with the tier's material colour as a left stripe.
func _tier_chip(tier: int) -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = T.BG
	sb.border_color = Catalog.tier_color(tier)
	sb.border_width_left = 3
	sb.content_margin_left = 6
	sb.content_margin_right = 5
	sb.content_margin_top = 0
	sb.content_margin_bottom = 0
	p.add_theme_stylebox_override(&"panel", sb)
	p.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var l := UIKit.value_label("HudStrong")
	l.text = tr("WALL_TIER_SHORT").format({"n": tier})
	p.add_child(l)
	return p


static func _fmt_hours(h: float) -> String:
	return Settings.fmt_float(h, 0 if is_equal_approx(h, roundf(h)) else 1)


static func _tier_of(id: String) -> int:
	if id.begins_with("wall_t") and id.length() == 7:
		return int(id.substr(6))
	return 0


# --- Refresh ------------------------------------------------------------------

func _refresh_stats(s: Dictionary) -> void:
	_stats.rp.text = Settings.fmt_int(floori(float(s.get("rp", 0.0))))
	_stats.cp.text = Settings.fmt_int(floori(float(s.get("cp", 0.0))))
	var n: int = s.get("researchers", 0)
	_stats.researchers.text = Settings.fmt_int(n)
	_stats.researchers.add_theme_color_override(&"font_color", T.TEXT if n > 0 else T.ACCENT)
	_stats.speed.text = "×" + Settings.fmt_float(_total_rate(s), 1)


## Research hours per in-game hour: the active nodes' rates, or (nothing running) what the
## researchers would do from their skills (contract speeds 1.0 / 1.5 / 2.0, ×0.6 below 30 morale).


func _total_rate(s: Dictionary) -> float:
	var r := 0.0
	for a in s.get("research", []):
		r += float(a.get("rate", 0.0))
	if r > 0.0 or world == null or not world.has_method("get_survivors"):
		return r
	for sv in world.call("get_survivors"):
		if str(sv.get("job_kind", "")) in ["research_tent", "command_post"] or str(sv.get("category", "")) == "research":
			r += [1.0, 1.5, 2.0][clampi(int(sv.get("skill", 0)), 0, 2)]
	return r * (0.6 if float(s.get("morale", 100.0)) < 30.0 else 1.0)


## Queued nodes in order: the active ones first (in queue order), then the waiting ones.
## Works whether or not the core keeps active nodes in research_queue.
func _queue_ids(s: Dictionary) -> Array:
	var out: Array = []
	for a in s.get("research", []):
		out.append(str(a.get("id", "")))
	for q in s.get("research_queue", PackedStringArray()):
		if not (str(q) in out):
			out.append(str(q))
	return out


func _active_entry(s: Dictionary, id: String) -> Dictionary:
	for a in s.get("research", []):
		if str(a.get("id", "")) == id:
			return a
	return {}


func _refresh_cards(s: Dictionary) -> void:
	var rp := float(s.get("rp", 0.0))
	var queue := _queue_ids(s)
	var waiting := bool(s.get("research_waiting_rp", false))
	var head := _waiting_head(s)
	for id in _cards:
		var c: Dictionary = _cards[id]
		var n: Dictionary = _by_id.get(id, {})
		var state := str(n.get("state", "locked"))
		var progress := float(n.get("progress", 0.0))
		var a := _active_entry(s, id)
		if not a.is_empty():
			state = "active"
			progress = float(a.get("progress", progress))
		var cost := int(n.get("cost", 0))
		var b: Button = c.button
		var border := T.LINE
		var stripe := Color(0, 0, 0, 0)
		var bg := Color(T.BG, 0.55)
		var st_text := ""
		var st_col := T.TEXT_MUTED
		match state:
			"done":
				stripe = T.OK
				st_text = tr("RESEARCH_STATE_DONE")
				st_col = T.OK
				bg = Color(T.OK, 0.07)
			"active":
				border = T.ACCENT
				stripe = T.ACCENT
				st_text = tr("RESEARCH_STATE_ACTIVE").format({"p": roundi(progress * 100.0)})
				st_col = T.ACCENT
			"queued":
				stripe = Color(T.ACCENT, 0.55)
				var pos := queue.find(id) + 1
				if waiting and id == head:
					st_text = tr("RESEARCH_STATE_WAITING")
					st_col = T.DANGER
				else:
					st_text = tr("RESEARCH_STATE_QUEUED").format({"n": pos}) if pos > 0 else tr("RESEARCH_STATE_QUEUED_PLAIN")
					st_col = T.ACCENT
			"available":
				st_text = tr("RESEARCH_STATE_AVAILABLE")
				st_col = T.TEXT
			_:
				st_text = tr("RESEARCH_STATE_LOCKED")
		c.state.text = st_text
		c.state.add_theme_color_override(&"font_color", st_col)
		c.check.visible = state == "done"
		c.lock.visible = state == "locked"
		c.x.visible = state in ["queued", "active"]
		c.bar.visible = state == "active" or (state == "queued" and progress > 0.0)
		c.bar.value = progress
		var dim := state == "locked"
		c.name.add_theme_color_override(&"font_color", T.TEXT_MUTED if dim else T.TEXT)
		(c.art as Control).modulate = Color(1, 1, 1, 0.55) if dim else Color.WHITE
		# RP cost in Flare only when it matters: not done, and more than we have.
		# Flare only where it matters: a node you could start (or that waits) and cannot pay for.
		var short := state in ["available", "queued"] and cost > rp
		c.cost.add_theme_color_override(&"font_color", T.DANGER if short else (T.TEXT_MUTED if dim else T.TEXT))
		var tip := tr("RESEARCH_CARD_TIP_QUEUE") if state in ["available", "locked"] else (
				tr("RESEARCH_CARD_TIP_DEQUEUE") if state in ["queued", "active"] else "")
		b.tooltip_text = tip
		var style_sig := "%s|%s" % [state, stripe]
		if b.get_meta("style_sig", "") == style_sig:
			continue
		b.set_meta("style_sig", style_sig)
		for sname in ["normal", "hover", "pressed", "focus", "disabled"]:
			var sb := StyleBoxFlat.new()
			sb.bg_color = bg if sname != "hover" else Color(T.SURFACE_HOVER, 0.95)
			sb.border_color = border
			if sname == "hover" or sname == "focus":
				sb.border_color = T.TEXT if state != "active" else T.ACCENT
			sb.set_border_width_all(1)
			if sname == "focus":
				sb.bg_color = Color(0, 0, 0, 0)
				sb.set_border_width_all(2)
			sb.corner_radius_top_left = 0
			sb.set_corner_radius_all(0)
			b.add_theme_stylebox_override(sname, sb)
		c.button.set_meta("stripe", stripe)
		_apply_stripe(b, stripe)
	# Prerequisite lines: Drab once the prerequisite is done, Sodium when the child is on its way.
	for area in _branch_boxes.values():
		for l in area.links:
			var from := str(l[3])
			var to := str(l[4])
			var fs := str(_by_id.get(from, {}).get("state", ""))
			var ts := str(_by_id.get(to, {}).get("state", ""))
			l[2] = T.OK if fs == "done" else (Color(T.ACCENT, 0.8) if ts in ["queued", "active"] or to in queue else Color(T.TEXT_MUTED, 0.45))
		area.queue_redraw()


## Left state stripe drawn as a thin ColorRect child (a StyleBox border would shift content).
func _apply_stripe(b: Button, col: Color) -> void:
	var r: ColorRect = b.get_node_or_null("Stripe")
	if r == null:
		r = ColorRect.new()
		r.name = "Stripe"
		r.mouse_filter = Control.MOUSE_FILTER_IGNORE
		r.set_anchors_preset(Control.PRESET_LEFT_WIDE)
		r.offset_right = 3
		b.add_child(r)
	r.color = col
	r.visible = col.a > 0.0


## The queued node that waits for RP: the first queued node that is not running and whose
## prerequisites are done (the contract's "head of the queue").
func _waiting_head(s: Dictionary) -> String:
	if not bool(s.get("research_waiting_rp", false)):
		return ""
	for id in _queue_ids(s):
		if not _active_entry(s, id).is_empty():
			continue
		var ready := true
		for r in _by_id.get(id, {}).get("requires", []):
			if str(_by_id.get(str(r), {}).get("state", "")) != "done":
				ready = false
		if ready:
			return id
	return ""


func _refresh_queue(s: Dictionary) -> void:
	var queue := _queue_ids(s)
	_queue_count.text = tr("RESEARCH_QUEUE_COUNT").format({"n": queue.size(), "max": QUEUE_MAX})
	var sig := ",".join(PackedStringArray(queue)) + TranslationServer.get_locale()
	if _queue_box.get_meta("sig", "") != sig:
		_queue_box.set_meta("sig", sig)
		for c in _queue_box.get_children():
			_queue_box.remove_child(c)
			c.queue_free()
		# Wide chips while there is room (full names), narrower when the queue fills up.
		_chip_width = 250 if queue.size() <= 5 else 204
		for i in queue.size():
			_queue_box.add_child(_queue_chip(queue[i], i + 1))
	var head := _waiting_head(s)
	var rp := float(s.get("rp", 0.0))
	for chip in _queue_box.get_children():
		var id: String = chip.get_meta("id")
		var a := _active_entry(s, id)
		var n: Dictionary = _by_id.get(id, {})
		var bar: ProgressBar = chip.get_meta("bar")
		var st: Label = chip.get_meta("state")
		if not a.is_empty():
			var p := float(a.get("progress", 0.0))
			var rate := float(a.get("rate", 0.0))
			bar.value = p
			bar.theme_type_variation = "BarAccent"
			if rate > 0.0:
				var mins := roundi((1.0 - p) * float(n.get("hours", 0)) / rate * 60.0)
				var t := tr("DURATION_HM").format({"h": mins / 60, "m": "%02d" % (mins % 60)}) if mins >= 60 else tr("DURATION_M").format({"m": mins})
				st.text = tr("RESEARCH_LEFT").format({"p": roundi(p * 100.0), "t": t})
				st.add_theme_color_override(&"font_color", T.ACCENT)
			else:
				st.text = tr("RESEARCH_STALLED")
				st.add_theme_color_override(&"font_color", T.DANGER)
		elif id == head:
			bar.value = float(n.get("progress", 0.0))
			st.text = tr("RESEARCH_NEED_RP").format({"n": Settings.fmt_int(maxi(1, ceili(float(n.get("cost", 0)) - rp)))})
			st.add_theme_color_override(&"font_color", T.DANGER)
		else:
			bar.value = float(n.get("progress", 0.0))
			var blocked := false
			for r in n.get("requires", []):
				if str(_by_id.get(str(r), {}).get("state", "")) != "done":
					blocked = true
			st.text = tr("RESEARCH_AFTER_PREREQ") if blocked else tr("RESEARCH_NEXT_UP")
			st.add_theme_color_override(&"font_color", T.TEXT_MUTED)
	# One line of advice when the queue cannot move.
	# get_state has no tent count: no researchers covers "no tent" and "nobody assigned".
	var note := ""
	var note_col := T.TEXT_MUTED
	if int(s.get("researchers", 0)) == 0:
		note = tr("RESEARCH_NO_RESEARCHERS")
		note_col = T.ACCENT
	elif queue.is_empty():
		note = tr("RESEARCH_QUEUE_EMPTY")
	elif head != "":
		note = tr("RESEARCH_WAITING_NOTE")
		note_col = T.DANGER
	_queue_note.text = note
	_queue_note.add_theme_color_override(&"font_color", note_col)
	_queue_note.visible = note != ""
	# Five or more chips leave no room beside them (EN or NL): the note moves under the chips.
	var below := queue.size() >= 5
	var want: Control = _queue_col if below else _queue_row
	if _queue_note.get_parent() != want:
		_queue_note.get_parent().remove_child(_queue_note)
		want.add_child(_queue_note)
	_queue_note.custom_minimum_size = Vector2(0 if below else 300, 0)


func _queue_chip(id: String, pos: int) -> Control:
	var p := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	sb.bg_color = T.SURFACE
	sb.border_color = T.LINE
	sb.set_border_width_all(1)
	sb.set_content_margin_all(6)
	sb.content_margin_left = 8
	p.add_theme_stylebox_override(&"panel", sb)
	p.custom_minimum_size = Vector2(_chip_width, 0)
	p.mouse_filter = Control.MOUSE_FILTER_PASS
	p.tooltip_text = tr(Catalog.research_name_key(id))
	var h := UIKit.hbox(8)
	var num := UIKit.value_label("HudValueSmall", T.ACCENT if pos == 1 else T.TEXT_MUTED)
	num.text = Settings.fmt_int(pos)
	num.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	h.add_child(num)
	var tier := _tier_of(id)
	h.add_child(_tier_chip(tier) if tier > 0 else UIKit.icon(Catalog.research_icon(id), 18, T.TEXT))
	var v := UIKit.vbox(3)
	v.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var name := UIKit.value_label("HudStrong")
	name.text = tr(Catalog.research_name_key(id))
	# Long names (NL "Gaashek met scheermesdraad") wrap to a second line instead of being cut.
	name.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	name.max_lines_visible = 2
	name.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	name.custom_minimum_size = Vector2(80, 0)
	v.add_child(name)
	var bar := ProgressBar.new()
	bar.theme_type_variation = "BarAccent"
	bar.show_percentage = false
	bar.max_value = 1.0
	bar.custom_minimum_size = Vector2(0, 4)
	bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.add_child(bar)
	var st := UIKit.value_label("HudCaption")
	st.clip_text = true
	st.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	v.add_child(st)
	h.add_child(v)
	var x := UIKit.button("", "ButtonIcon", "close")
	x.focus_mode = Control.FOCUS_NONE
	x.add_theme_constant_override(&"icon_max_width", 12)
	x.tooltip_text = "RESEARCH_DEQUEUE_TOOLTIP"
	x.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	x.pressed.connect(func() -> void: _dequeue(id))
	h.add_child(x)
	p.add_child(h)
	p.set_meta("id", id)
	p.set_meta("bar", bar)
	p.set_meta("state", st)
	return p


func _refresh_detail() -> void:
	var id := _hover_id if _hover_id != "" else _detail_id
	if id == "" or not _by_id.has(id):
		# Default: what is being researched, else the first queued, else the first available.
		var q := _queue_ids(_state)
		id = q[0] if not q.is_empty() else ""
		if id == "":
			for n in _tree:
				if str(n.get("state", "")) == "available":
					id = str(n.id)
					break
	var n: Dictionary = _by_id.get(id, {})
	var has := not n.is_empty()
	for k in _detail:
		(_detail[k] as CanvasItem).visible = has
	if not has:
		return
	var tier := _tier_of(id)
	_detail.art.visible = tier == 0
	_detail.tier.visible = tier > 0
	_detail.art.texture = UIKit.icon_texture(Catalog.research_icon(id), true)
	_detail.tier.text = tr("WALL_TIER_SHORT").format({"n": tier})
	_detail.tier.add_theme_color_override(&"font_color", Catalog.tier_color(tier) if tier > 0 else T.TEXT)
	_detail.name.text = tr(Catalog.research_name_key(id))
	_detail.desc.text = tr(Catalog.research_name_key(id) + "_DESC")
	_detail.f1.text = tr("RESEARCH_FACTS").format({"rp": Settings.fmt_int(int(n.get("cost", 0))),
			"h": _fmt_hours(float(n.get("hours", 0.0)))})
	var reqs := PackedStringArray()
	for r in n.get("requires", []):
		reqs.append(tr(Catalog.research_name_key(str(r))))
	var unl := PackedStringArray()
	for u in n.get("unlocks", []):
		var us := str(u)
		if us.begins_with("wall_t"):
			unl.append(tr(Catalog.tier_name_key(_tier_of(us))))
		elif Catalog.KINDS.has(us):
			unl.append(tr(Catalog.name_key(us)))
		elif Catalog.REQUISITIONS.has(us):
			unl.append(tr(Catalog.REQUISITIONS[us][0]))  # a requisition (sniper_team), not a build kind
		elif Catalog.VEHICLES.has(us):
			unl.append(tr(Catalog.VEHICLES[us][0]))  # step 3f: a vehicle requisition
	if id == "hq_bunker" and unl.is_empty():
		unl.append(tr("RESEARCH_UNLOCKS_HQ"))  # not a build kind: the command post upgrade
	var f2 := PackedStringArray()
	f2.append(tr("RESEARCH_REQUIRES").format({"list": ", ".join(reqs) if not reqs.is_empty() else tr("RESEARCH_REQUIRES_NONE")}))
	if not unl.is_empty():
		f2.append(tr("RESEARCH_UNLOCKS").format({"list": ", ".join(unl)}))
	_detail.f2.text = "\n".join(f2)
	var state := str(n.get("state", ""))
	if not _active_entry(_state, id).is_empty():
		state = "active"
	var act: Button = _detail.act
	act.disabled = state == "done"
	match state:
		"done": act.text = tr("RESEARCH_ACT_DONE")
		"queued", "active": act.text = tr("RESEARCH_ACT_DEQUEUE")
		"locked": act.text = tr("RESEARCH_ACT_QUEUE_ALL")
		_: act.text = tr("RESEARCH_ACT_QUEUE")
	act.theme_type_variation = "Button" if state in ["queued", "active", "done"] else "ButtonPrimary"
	act.icon = UIKit.icon_texture("close" if state in ["queued", "active"] else ("check" if state == "done" else "research"))
	act.set_meta("id", id)
	act.set_meta("state", state)


# --- Actions ------------------------------------------------------------------

func _on_card_pressed(id: String) -> void:
	_detail_id = id
	var state := str(_by_id.get(id, {}).get("state", ""))
	if state in ["available", "locked"]:
		_queue(id)
	else:
		_refresh_detail()


func _on_detail_action() -> void:
	var act: Button = _detail.act
	var id := str(act.get_meta("id", ""))
	if id == "":
		return
	if str(act.get_meta("state", "")) in ["queued", "active"]:
		_dequeue(id)
	else:
		_queue(id)


func _queue(id: String) -> void:
	if world == null or not world.has_method("queue_research"):
		return
	var before := _queue_ids(_state).size()
	var ok: bool = world.call("queue_research", id)
	var hud := get_parent()
	if not ok and hud and hud.has_method("show_toast"):
		var full := before >= QUEUE_MAX
		hud.show_toast(tr("RESEARCH_QUEUE_FULL" if full else "RESEARCH_CANT_QUEUE"), T.DANGER)
	refresh(world.call("get_state"))


func _dequeue(id: String) -> void:
	if world == null or not world.has_method("dequeue_research"):
		return
	var state := str(_by_id.get(id, {}).get("state", ""))
	if not (state in ["queued", "active"]) and _active_entry(_state, id).is_empty():
		return
	var ok: bool = world.call("dequeue_research", id)
	var hud := get_parent()
	if ok and state == "active" and hud and hud.has_method("show_toast"):
		hud.show_toast(tr("RESEARCH_DEQUEUED_REFUND").format({"n": Settings.fmt_int(int(_by_id[id].get("cost", 0)))}))
	refresh(world.call("get_state"))
