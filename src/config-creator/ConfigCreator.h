/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "XPLMDataAccess.h"
#include "XPWidgets.h"
#include "XPWidgetDefs.h"
#include "XPStandardWidgets.h"

// device id -> section header (without brackets) -> slot -> ini line(s).
// The slot makes a re-assignment replace the old line (multi_display has one slot per selector position).
typedef std::map<std::string, std::map<std::string, std::map<std::string, std::string>>> ConfigActions;

enum class ElementType { BUTTON = 0, LIGHT, DISPLAY, MULTI_DISPLAY };

// stores the ini line(s) for one captured dataref. condition is only used by multi_display
void add_config_element(ConfigActions& actions, const std::string& device, ElementType type, const std::string& element,
	const std::string& condition, const std::string& dataref, const std::string& old_value, const std::string& new_value);

// builds the xpanel ini text from the captured actions
std::string build_config_ini(const std::string& aircraft_acf, const ConfigActions& actions);

// Window that watches datarefs while the user clicks a cockpit control and proposes
// the datarefs that changed for a panel button, light or display. Needs X-Plane 12 (XPLM400).
class ConfigCreator
{
public:
	static ConfigCreator& instance();
	void show();
	void hide();
	int on_widget_event(XPWidgetMessage msg, XPWidgetID widget, intptr_t p1, intptr_t p2);
	float poll();
	~ConfigCreator();

private:
	struct Entry { XPLMDataRef ref; std::string name; XPLMDataTypeID type; int len; size_t offset; bool is_int; };
	struct Candidate { std::string name; std::string old_value; std::string new_value; int changes = 0; };
	struct DeviceInfo { std::string id; std::vector<std::string> buttons, lights, displays, conditions; };
	struct Btn { XPWidgetID id; XPWidgetID caption; };
	struct Selector { Btn prev, name, next; int index = 0; };

	Selector make_selector(int l, int t);
	const std::vector<std::string>& elements() const;
	std::vector<std::string> options(const Selector& s) const;
	void clear_captured();
	Btn make_button(int l, int t, int r, int b, const char* text);
	void build_window();
	void build_entries();
	void read_all(std::vector<double>& out);
	void start_capture();
	void stop_capture();
	void refresh_labels();
	void assign_candidate(size_t row);
	void save();
	void set_status(const std::string& s);
	std::string format(size_t flat_index, double v);

	bool built = false;
	XPWidgetID window = NULL, preview = NULL, status = NULL;
	Selector dev_sel, type_sel, element_sel, condition_sel;
	Btn start_stop, save_btn, clear_btn;
	std::vector<Btn> rows;
	std::vector<DeviceInfo> devices;

	std::vector<Entry> entries;
	std::vector<int> owner; // flat index -> entry index
	std::vector<double> prev, cur;
	std::unordered_set<size_t> noisy;
	std::map<size_t, Candidate> changed;
	std::vector<Candidate> shown;
	bool capturing = false;
	ConfigActions actions;
	std::string aircraft_acf;
	std::string preview_text;
};
