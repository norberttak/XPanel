/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include "ConfigCreator.h"
#include "core/ConfigParser.h"
#include "core/Logger.h"
#include "saitek-multi/SaitekMultiPanel.h"
#include "saitek-radio/SaitekRadioPanel.h"
#include "saitek-switch/SaitekSwitchPanel.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMPlanes.h"
#include "XPLMProcessing.h"

extern std::filesystem::path get_plugin_path();

namespace {
	const int MAX_ARRAY_ELEMENTS = 64; // shortcut: longer arrays only expose their first 64 elements
	const int MAX_CHANGES = 10;        // a dataref changing more often during one capture is treated as noise
	const int CANDIDATE_ROWS = 10;     // shortcut: no paging, only the first 10 candidates are listed
	const float POLL_PERIOD = 0.25f;

	float poll_cb(float, float, int, void*) { return ConfigCreator::instance().poll(); }

	int widget_cb(XPWidgetMessage msg, XPWidgetID widget, intptr_t p1, intptr_t p2)
	{
		return ConfigCreator::instance().on_widget_event(msg, widget, p1, p2);
	}

	XPWidgetID g_preview_widget = NULL;
	std::string* g_preview_text = NULL;

	int preview_cb(XPWidgetMessage msg, XPWidgetID widget, intptr_t, intptr_t)
	{
		if (msg != xpMsg_Draw || !g_preview_text)
			return 0;
		int l, t, r, b, cw, ch;
		XPGetWidgetGeometry(widget, &l, &t, &r, &b);
		XPLMGetFontDimensions(xplmFont_Proportional, &cw, &ch, NULL);
		ch += 3;
		std::vector<std::string> lines;
		std::stringstream ss(*g_preview_text);
		for (std::string line; std::getline(ss, line);)
			lines.push_back(line);
		size_t visible = (std::max)(1, (t - b - 10) / ch);
		size_t first = lines.size() > visible ? lines.size() - visible : 0; // show the newest lines
		float white[] = { 1.0f, 1.0f, 1.0f };
		for (size_t i = first; i < lines.size(); i++)
			XPLMDrawString(white, l + 5, t - 12 - (int)(i - first) * ch, (char*)lines[i].c_str(), NULL, xplmFont_Proportional);
		return 1;
	}
}

void add_config_element(ConfigActions& actions, const std::string& device, ElementType type, const std::string& element,
	const std::string& condition, const std::string& dataref, const std::string& old_value, const std::string& new_value)
{
	const std::string ref = "dataref:" + dataref;
	auto& sections = actions[device];
	const std::string id = ":id=\"" + element + "\"";
	switch (type)
	{
	case ElementType::BUTTON:
		sections["button" + id]["on_push"] = "on_push=\"" + ref + ":" + new_value + "\"";
		break;
	case ElementType::LIGHT: // the captured change turns the light on, the previous value turns it off
		sections["light" + id]["trigger"] = "trigger_lit=\"" + ref + ":" + new_value + "\"\ntrigger_unlit=\"" + ref + ":" + old_value + "\"";
		break;
	case ElementType::DISPLAY:
		sections.erase("multi_display" + id); // both sections would drive the same hardware display
		sections["display" + id]["line"] = "line=\"" + ref + "\"";
		break;
	case ElementType::MULTI_DISPLAY:
		sections.erase("display" + id);
		sections["multi_display" + id][condition] = "line=\"on_select:" + condition + "," + ref + "\"";
		break;
	}
}

std::string build_config_ini(const std::string& aircraft_acf, const ConfigActions& actions)
{
	std::stringstream ss;
	ss << "aircraft_acf=\"" << aircraft_acf << "\"\n";
	for (const auto& dev : actions)
	{
		ss << "\n[device:id=\"" << dev.first << "\"]\n";
		for (const auto& section : dev.second)
		{
			ss << "\n[" << section.first << "]\n";
			for (const auto& slot : section.second)
				ss << slot.second << "\n";
		}
	}
	return ss.str();
}

ConfigCreator& ConfigCreator::instance()
{
	static ConfigCreator inst;
	return inst;
}

ConfigCreator::~ConfigCreator()
{
	hide();
	if (window)
		XPDestroyWidget(window, 1);
}

ConfigCreator::Btn ConfigCreator::make_button(int l, int t, int r, int b, const char* text)
{
	Btn btn;
	btn.id = XPCreateWidget(l, t, r, b, 1, text, 0, window, xpWidgetClass_Button);
	XPSetWidgetProperty(btn.id, xpProperty_ButtonType, xpPushButton);
	XPSetWidgetProperty(btn.id, xpProperty_ButtonBehavior, xpButtonBehaviorPushButton);
	btn.caption = btn.id; // a push button draws its own descriptor
	return btn;
}

ConfigCreator::Selector ConfigCreator::make_selector(int l, int t)
{
	Selector s;
	s.prev = make_button(l, t, l + 25, t - 22, "<");
	s.name = make_button(l + 30, t, l + 220, t - 22, "");
	s.next = make_button(l + 225, t, l + 250, t - 22, ">");
	return s;
}

const std::vector<std::string>& ConfigCreator::elements() const
{
	const DeviceInfo& d = devices[dev_sel.index];
	switch ((ElementType)type_sel.index)
	{
	case ElementType::BUTTON: return d.buttons;
	case ElementType::LIGHT: return d.lights;
	default: return d.displays;
	}
}

std::vector<std::string> ConfigCreator::options(const Selector& s) const
{
	if (&s == &dev_sel)
	{
		std::vector<std::string> ids;
		for (const auto& d : devices) ids.push_back(d.id);
		return ids;
	}
	if (&s == &type_sel)
		return { "button", "light", "display", "multi_display" }; // same order as ElementType
	if (&s == &element_sel)
		return elements();
	if ((ElementType)type_sel.index == ElementType::MULTI_DISPLAY)
		return devices[dev_sel.index].conditions;
	return {};
}

void ConfigCreator::build_window()
{
	// button names come from the device classes themselves; the temporary objects never touch hardware
	ClassConfiguration cfg;
	auto add = [this](const char* id, Device& d) {
		devices.push_back({ id, d.get_button_names(), d.get_light_names(), d.get_display_names(), d.get_selector_names() });
	};
	{
		SaitekMultiPanel d(cfg);
		add("saitek_multi", d);
	}
	{
		SaitekRadioPanel d(cfg);
		add("saitek_radio", d);
	}
	{
		SaitekSwitchPanel d(cfg);
		add("saitek_switch", d);
	}

	const int L = 100, T = 700, R = L + 540, B = T - 630;
	window = XPCreateWidget(L, T, R, B, 1, "XPanel Config Creator", 1, NULL, xpWidgetClass_MainWindow);
	XPSetWidgetProperty(window, xpProperty_MainWindowHasCloseBoxes, 1);
	XPSetWidgetProperty(window, xpProperty_MainWindowType, xpMainWindowStyle_MainWindow); // solid background
	XPAddWidgetCallback(window, widget_cb);

	int y = T - 40;
	dev_sel = make_selector(L + 15, y);
	type_sel = make_selector(L + 275, y);
	y -= 27;
	element_sel = make_selector(L + 15, y);
	condition_sel = make_selector(L + 275, y);
	y -= 35;
	start_stop = make_button(L + 15, y, L + 165, y - 22, "Start Capture");
	clear_btn = make_button(L + 175, y, L + 325, y - 22, "Clear");
	save_btn = make_button(L + 335, y, L + 485, y - 22, "Save");
	y -= 27;
	status = XPCreateWidget(L + 15, y, R - 15, y - 15, 1, "", 0, window, xpWidgetClass_Caption);
	y -= 25;
	for (int i = 0; i < CANDIDATE_ROWS; i++, y -= 22)
		rows.push_back(make_button(L + 15, y, R - 15, y - 20, ""));
	for (auto& r : rows) // hidden until a capture produced candidates
	{
		XPHideWidget(r.id);
		XPHideWidget(r.caption);
	}

	// dark "screen" behind the preview keeps the white text readable on the solid window
	XPWidgetID screen = XPCreateWidget(L + 15, y, R - 15, B + 15, 1, "", 0, window, xpWidgetClass_SubWindow);
	XPSetWidgetProperty(screen, xpProperty_SubWindowType, xpSubWindowStyle_Screen);
	preview = XPCreateCustomWidget(L + 15, y, R - 15, B + 15, 1, "", 0, window, preview_cb);
	g_preview_widget = preview;
	g_preview_text = &preview_text;
	built = true;
}

void ConfigCreator::build_entries()
{
	entries.clear();
	owner.clear();
	int count = XPLMCountDataRefs();
	std::vector<XPLMDataRef> refs(count);
	XPLMGetDataRefsByIndex(0, count, refs.data());
	size_t offset = 0;
	const XPLMDataTypeID numeric = xplmType_Int | xplmType_Float | xplmType_Double | xplmType_FloatArray | xplmType_IntArray;
	for (XPLMDataRef ref : refs)
	{
		XPLMDataRefInfo_t info;
		info.structSize = sizeof(info);
		XPLMGetDataRefInfo(ref, &info);
		if (!(info.type & numeric))
			continue;
		Entry e{ ref, info.name, info.type, 1, offset, false };
		if (info.type & xplmType_FloatArray)
			e.len = (std::min)(MAX_ARRAY_ELEMENTS, XPLMGetDatavf(ref, NULL, 0, 0));
		else if (info.type & xplmType_IntArray)
			e.len = (std::min)(MAX_ARRAY_ELEMENTS, XPLMGetDatavi(ref, NULL, 0, 0));
		if (e.len <= 0)
			continue;
		e.is_int = !(info.type & (xplmType_Float | xplmType_Double | xplmType_FloatArray));
		for (int i = 0; i < e.len; i++)
			owner.push_back((int)entries.size());
		offset += e.len;
		entries.push_back(e);
	}
	read_all(prev);
	Logger(TLogLevel::logINFO) << "ConfigCreator: watching " << entries.size() << " datarefs" << std::endl;
}

void ConfigCreator::read_all(std::vector<double>& out)
{
	out.resize(owner.size());
	float fbuf[MAX_ARRAY_ELEMENTS];
	int ibuf[MAX_ARRAY_ELEMENTS];
	for (const Entry& e : entries)
	{
		if (e.type & xplmType_FloatArray)
		{
			XPLMGetDatavf(e.ref, fbuf, 0, e.len);
			for (int i = 0; i < e.len; i++) out[e.offset + i] = fbuf[i];
		}
		else if (e.type & xplmType_IntArray)
		{
			XPLMGetDatavi(e.ref, ibuf, 0, e.len);
			for (int i = 0; i < e.len; i++) out[e.offset + i] = ibuf[i];
		}
		else if (e.type & xplmType_Double)
			out[e.offset] = XPLMGetDatad(e.ref);
		else if (e.type & xplmType_Float)
			out[e.offset] = XPLMGetDataf(e.ref);
		else
			out[e.offset] = XPLMGetDatai(e.ref);
	}
}

std::string ConfigCreator::format(size_t flat, double v)
{
	char buf[64];
	if (entries[owner[flat]].is_int)
		snprintf(buf, sizeof(buf), "%d", (int)v);
	else
		snprintf(buf, sizeof(buf), "%g", v);
	return buf;
}

float ConfigCreator::poll()
{
	read_all(cur);
	for (size_t i = 0; i < cur.size(); i++)
	{
		if (cur[i] == prev[i])
			continue;
		if (!capturing)
		{
			noisy.insert(i); // changes by itself (time, position, ...): not a result of a user click
		}
		else if (!noisy.count(i))
		{
			const Entry& e = entries[owner[i]];
			Candidate& c = changed[i];
			if (c.changes == 0)
			{
				c.name = e.len > 1 ? e.name + "[" + std::to_string(i - e.offset) + "]" : e.name;
				c.old_value = format(i, prev[i]);
			}
			c.new_value = format(i, cur[i]);
			c.changes++;
		}
	}
	prev.swap(cur);
	return POLL_PERIOD;
}

void ConfigCreator::set_status(const std::string& s)
{
	XPSetWidgetDescriptor(status, s.c_str());
}

void ConfigCreator::refresh_labels()
{
	const std::pair<Selector*, const char*> selectors[] = {
		{ &dev_sel, "Device: " }, { &type_sel, "Type: " }, { &element_sel, "Element: " }, { &condition_sel, "Select: " } };
	for (const auto& [sel, label] : selectors)
	{
		const auto names = options(*sel);
		sel->index = (std::max)(0, (std::min)(sel->index, (int)names.size() - 1));
		XPSetWidgetDescriptor(sel->name.caption, (label + (names.empty() ? std::string("-") : names[sel->index])).c_str());
	}
	XPSetWidgetDescriptor(start_stop.caption, capturing ? "Stop Capture" : "Start Capture");

	preview_text = build_config_ini(aircraft_acf, actions);
}

void ConfigCreator::clear_captured()
{
	changed.clear();
	shown.clear();
	for (auto& r : rows)
		XPHideWidget(r.id);
}

void ConfigCreator::start_capture()
{
	clear_captured();
	read_all(prev);
	capturing = true;
	set_status("Capturing: operate the control in the cockpit, then press Stop Capture");
}

void ConfigCreator::stop_capture()
{
	capturing = false;
	shown.clear();
	// a value shown on a display is usually changed by turning a knob, so it may change many times
	const bool is_display = (ElementType)type_sel.index >= ElementType::DISPLAY;
	for (auto& kv : changed)
		if (is_display || kv.second.changes <= MAX_CHANGES)
			shown.push_back(kv.second);
	std::sort(shown.begin(), shown.end(), [](const Candidate& a, const Candidate& b) {
		return a.changes != b.changes ? a.changes < b.changes : a.name < b.name; });

	for (size_t i = 0; i < rows.size(); i++)
	{
		bool visible = i < shown.size();
		if (visible)
			XPSetWidgetDescriptor(rows[i].caption, (shown[i].name + "   " + shown[i].old_value + " -> " + shown[i].new_value).c_str());
		(visible ? XPShowWidget : XPHideWidget)(rows[i].id);
		(visible ? XPShowWidget : XPHideWidget)(rows[i].caption);
	}
	set_status(shown.empty() ? "Nothing changed. Try again" :
		"Pick the dataref for the selected element" + (shown.size() > rows.size() ? " (showing first " + std::to_string(rows.size()) + " of " + std::to_string(shown.size()) + ")" : ""));
}

void ConfigCreator::assign_candidate(size_t row)
{
	const auto names = elements();
	const ElementType type = (ElementType)type_sel.index;
	const auto conditions = options(condition_sel);
	if (row >= shown.size())
		return;
	if (names.empty() || (type == ElementType::MULTI_DISPLAY && conditions.empty()))
	{
		set_status("This device has no such element");
		return;
	}
	const std::string& element = names[element_sel.index];
	add_config_element(actions, devices[dev_sel.index].id, type, element,
		conditions.empty() ? "" : conditions[condition_sel.index], shown[row].name, shown[row].old_value, shown[row].new_value);
	set_status("Assigned " + shown[row].name + " to " + element);
}

void ConfigCreator::save()
{
	if (actions.empty())
	{
		set_status("Nothing to save yet");
		return;
	}
	try
	{
		std::filesystem::path configs = get_plugin_path() / "configs";
		std::filesystem::create_directories(configs);

		// overwrite the config the plugin would load for this aircraft (matched by aircraft_acf), if there is one
		std::filesystem::path target = configs / (std::filesystem::path(aircraft_acf).stem().string() + ".ini");
		for (const auto& entry : std::filesystem::directory_iterator(configs))
		{
			if (entry.is_regular_file() && entry.path().extension() == ".ini")
			{
				ConfigParser p;
				if (p.pre_parse_for_acf_file_name(entry.path().string()) == aircraft_acf)
				{
					target = entry.path();
					break;
				}
			}
		}

		std::string msg;
		if (std::filesystem::exists(target))
		{
			char stamp[32];
			std::time_t now = std::time(NULL);
			std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
			// the suffix is not ".ini", so the backup is never picked up as a config
			std::filesystem::path backup = target;
			backup += std::string(".bak-") + stamp;
			std::filesystem::copy_file(target, backup);
			msg = " (old file backed up as " + backup.filename().string() + ")";
		}
		std::ofstream out(target, std::ios::trunc);
		out << build_config_ini(aircraft_acf, actions);
		out.close();
		if (!out)
			throw std::runtime_error("write failed");
		set_status("Saved " + target.filename().string() + msg);
	}
	catch (std::exception& e)
	{
		Logger(TLogLevel::logERROR) << "ConfigCreator: save failed: " << e.what() << std::endl;
		set_status(std::string("Save failed: ") + e.what());
	}
}

int ConfigCreator::on_widget_event(XPWidgetMessage msg, XPWidgetID, intptr_t p1, intptr_t)
{
	if (msg == xpMessage_CloseButtonPushed)
	{
		hide();
		return 1;
	}
	if (msg != xpMsg_PushButtonPressed)
		return 0;

	XPWidgetID b = (XPWidgetID)p1;
	for (Selector* sel : { &dev_sel, &type_sel, &element_sel, &condition_sel })
	{
		const int delta = b == sel->prev.id ? -1 : (b == sel->next.id || b == sel->name.id) ? 1 : 0;
		const int size = (int)options(*sel).size();
		if (delta == 0 || size == 0)
			continue;
		sel->index = (sel->index + delta + size) % size;
		if (sel == &dev_sel || sel == &type_sel) // the element list is different now
			element_sel.index = condition_sel.index = 0;
	}
	if (b == start_stop.id)
		capturing ? stop_capture() : start_capture();
	else if (b == clear_btn.id)
	{
		clear_captured();
		set_status("Captured datarefs cleared");
	}
	else if (b == save_btn.id)
		save();
	else
		for (size_t i = 0; i < rows.size(); i++)
			if (b == rows[i].id)
				assign_candidate(i);
	refresh_labels();
	return 1;
}

void ConfigCreator::show()
{
	char name[256], path[512];
	XPLMGetNthAircraftModel(0, name, path);
	if (aircraft_acf != name)
	{
		aircraft_acf = name;
		actions.clear(); // a different aircraft is loaded: start over
	}
	if (!built)
		build_window();
	clear_captured(); // rows left over from the last time the window was open
	build_entries();
	noisy.clear();
	capturing = false;
	refresh_labels();
	set_status("Learning which datarefs change on their own. Wait a few seconds, then press Start Capture");
	XPShowWidget(window);
	XPLMRegisterFlightLoopCallback(poll_cb, POLL_PERIOD, NULL);
}

void ConfigCreator::hide()
{
	XPLMUnregisterFlightLoopCallback(poll_cb, NULL);
	if (window)
		XPHideWidget(window);
}
