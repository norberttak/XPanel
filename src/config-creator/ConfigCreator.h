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

// device id -> button name -> on_push value ("dataref:<name>:<value>")
typedef std::map<std::string, std::map<std::string, std::string>> ConfigActions;

// builds the xpanel ini text from the captured actions
std::string build_config_ini(const std::string& aircraft_acf, const ConfigActions& actions);

// Window that watches datarefs while the user clicks a cockpit control and proposes
// the datarefs that changed as the action of a panel button. Needs X-Plane 12 (XPLM400).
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
	struct DeviceInfo { std::string id; std::vector<std::string> buttons; };
	struct Btn { XPWidgetID id; XPWidgetID caption; };

	Btn make_button(int l, int t, int r, int b, const char* text);
	void build_window();
	void build_entries();
	void read_all(std::vector<double>& out);
	void start_capture();
	void stop_capture();
	void cycle(int& index, int size, int delta);
	void refresh_labels();
	void assign_candidate(size_t row);
	void save();
	void set_status(const std::string& s);
	std::string format(size_t flat_index, double v);

	bool built = false;
	XPWidgetID window = NULL, preview = NULL, status = NULL;
	Btn dev_prev, dev_name, dev_next, btn_prev, btn_name, btn_next, start_stop, save_btn;
	std::vector<Btn> rows;
	std::vector<DeviceInfo> devices;
	int dev_idx = 0, btn_idx = 0;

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
