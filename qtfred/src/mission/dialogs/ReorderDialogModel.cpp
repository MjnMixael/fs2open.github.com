#include "mission/dialogs/ReorderDialogModel.h"

#include "missioneditor/slot_operations.h"
#include "coordinate_points/coordinate_point.h"
#include "jumpnode/jumpnode.h"
#include "object/waypoint.h"
#include "prop/prop.h"
#include "ship/ship.h"

#include <algorithm>

// Fred_alt_names[] / Fred_callsigns[] are the FRED-side parallel arrays that
// reassign_ship_slot keeps in sync; they are declared extern in Editor.h.

namespace fso::fred::dialogs {

ReorderDialogModel::ReorderDialogModel(QObject* parent, EditorViewport* viewport) :
	AbstractDialogModel(parent, viewport)
{
}

bool ReorderDialogModel::apply()
{
	// Direct-edit dialog: moves are applied as they are made, so there is nothing
	// to commit here.
	return true;
}

void ReorderDialogModel::reject()
{
	// Direct-edit dialog: nothing to roll back.
}

SCP_vector<int> ReorderDialogModel::getSlots(Type type)
{
	SCP_vector<int> slotList;
	switch (type) {
	case Type::Ships:
		for (int i = 0; i < MAX_SHIPS; ++i)
			if (Ships[i].objnum >= 0)
				slotList.push_back(i);
		break;
	case Type::Wings:
		for (int i = 0; i < MAX_WINGS; ++i)
			if (Wings[i].wave_count > 0)
				slotList.push_back(i);
		break;
	case Type::Props:
		for (int i = 0; i < static_cast<int>(Props.size()); ++i)
			if (Props[i].has_value())
				slotList.push_back(i);
		break;
	case Type::WaypointLists:
		for (int i = 0; i < static_cast<int>(Waypoint_lists.size()); ++i)
			slotList.push_back(i);
		break;
	case Type::JumpNodes:
		for (int i = 0; i < static_cast<int>(Jump_nodes.size()); ++i)
			if (Jump_nodes[i].GetSCPObjectNumber() >= 0)
				slotList.push_back(i);
		break;
	case Type::CoordinatePoints:
		for (int i = 0; i < static_cast<int>(Coordinate_points.size()); ++i)
			slotList.push_back(i);
		break;
	}
	return slotList;
}

SCP_vector<SCP_string> ReorderDialogModel::getItemNames(Type type)
{
	SCP_vector<SCP_string> names;

	// Coordinate_points is a list, so walk it once instead of seeking to each index.
	if (type == Type::CoordinatePoints) {
		for (const auto& cp : Coordinate_points)
			names.push_back(cp.name);
		return names;
	}

	for (int slot : getSlots(type)) {
		switch (type) {
		case Type::CoordinatePoints:
			break; // handled above
		case Type::Ships:
			names.emplace_back(Ships[slot].ship_name);
			break;
		case Type::Wings:
			names.emplace_back(Wings[slot].name);
			break;
		case Type::Props:
			names.emplace_back(Props[slot]->prop_name);
			break;
		case Type::WaypointLists:
			names.emplace_back(Waypoint_lists[slot].get_name());
			break;
		case Type::JumpNodes:
			names.emplace_back(Jump_nodes[slot].GetName());
			break;
		}
	}
	return names;
}

void ReorderDialogModel::applyMove(EditorViewport* viewport, Type type, int from_pos, int to_pos)
{
	if (from_pos == to_pos)
		return;

	SCP_vector<int> slotList = getSlots(type);
	int count = static_cast<int>(slotList.size());
	if (from_pos < 0 || from_pos >= count || to_pos < 0 || to_pos >= count)
		return;

	Editor* editor = viewport->editor;

	switch (type) {
	case Type::Ships: {
		FredShipSlotConfig cfg;
		cfg.fred_alt_names = Fred_alt_names;
		cfg.fred_callsigns = Fred_callsigns;
		cfg.cur_ship = &editor->cur_ship;
		rotate_ship_slots(slotList, from_pos, to_pos, cfg);
		break;
	}
	case Type::Wings: {
		FredWingSlotConfig cfg;
		cfg.wing_objects = editor->wing_objects;
		cfg.cur_wing = &editor->cur_wing;
		rotate_wing_slots(slotList, from_pos, to_pos, cfg);
		break;
	}
	case Type::Props: {
		FredPropSlotConfig cfg;
		rotate_prop_slots(slotList, from_pos, to_pos, cfg);
		break;
	}
	case Type::WaypointLists: {
		FredWaypointConfig cfg;
		cfg.cur_waypoint = &editor->cur_waypoint;
		cfg.cur_waypoint_list = &editor->cur_waypoint_list;
		cfg.cur_object_index = &editor->currentObject;
		rotate_waypoint_lists(from_pos, to_pos, cfg);
		break;
	}
	case Type::JumpNodes: {
		FredJumpNodeSlotConfig cfg;
		rotate_jump_node_slots(slotList, from_pos, to_pos, cfg);
		break;
	}
	case Type::CoordinatePoints:
		rotate_coordinate_points(from_pos, to_pos);
		break;
	}
}

SCP_vector<int> ReorderDialogModel::moveItems(Type type, const SCP_vector<int>& rows, MoveKind kind,
	SCP_vector<Step>& steps)
{
	const int count = static_cast<int>(getSlots(type).size());

	SCP_vector<int> sel;
	for (int row : rows) {
		if (row >= 0 && row < count)
			sel.push_back(row);
	}
	std::sort(sel.begin(), sel.end());
	sel.erase(std::unique(sel.begin(), sel.end()), sel.end());
	const int n = static_cast<int>(sel.size());

	// Each single move only shifts the items between its two positions, so working from the end
	// the items move toward keeps the positions of the selected items not yet moved valid.
	auto step_to = [&](int from, int to) {
		if (from != to) {
			applyMove(_viewport, type, from, to);
			steps.emplace_back(from, to);
		}
		return to;
	};

	SCP_vector<int> result(n);
	switch (kind) {
	case MoveKind::Top:
		for (int k = 0; k < n; ++k)
			result[k] = step_to(sel[k], k);
		break;
	case MoveKind::Bottom:
		for (int k = n - 1; k >= 0; --k)
			result[k] = step_to(sel[k], count - n + k);
		break;
	case MoveKind::Up: {
		// limit is the first row a selected item may still move into, so one stuck at the top
		// holds back the selected item right below it
		int limit = 0;
		for (int k = 0; k < n; ++k) {
			result[k] = step_to(sel[k], std::max(sel[k] - 1, limit));
			limit = result[k] + 1;
		}
		break;
	}
	case MoveKind::Down: {
		int limit = count - 1;
		for (int k = n - 1; k >= 0; --k) {
			result[k] = step_to(sel[k], std::min(sel[k] + 1, limit));
			limit = result[k] - 1;
		}
		break;
	}
	}

	if (!steps.empty()) {
		set_modified();
		_editor->missionChanged();
	}
	return result;
}

void ReorderDialogModel::applySteps(EditorViewport* viewport, Type type, const SCP_vector<Step>& steps, bool reverse)
{
	if (reverse) {
		for (auto it = steps.rbegin(); it != steps.rend(); ++it)
			applyMove(viewport, type, it->second, it->first);
	} else {
		for (const auto& step : steps)
			applyMove(viewport, type, step.first, step.second);
	}
}

SCP_vector<int> ReorderDialogModel::getSameWingShipRows(int row)
{
	const SCP_vector<int> slotList = getSlots(Type::Ships);
	if (row < 0 || row >= static_cast<int>(slotList.size()))
		return {};

	const int wingnum = Ships[slotList[row]].wingnum;
	if (wingnum < 0)
		return {};

	SCP_vector<int> rows;
	for (int i = 0; i < static_cast<int>(slotList.size()); ++i) {
		if (Ships[slotList[i]].wingnum == wingnum)
			rows.push_back(i);
	}
	return rows;
}

} // namespace fso::fred::dialogs
