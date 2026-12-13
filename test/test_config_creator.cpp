/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <sstream>
#include "CppUnitTest.h"
#include "config-creator/ConfigCreator.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace test
{
	TEST_CLASS(test_config_creator)
	{
	public:
		TEST_METHOD(TestBuildConfigIni)
		{
			ConfigActions actions;
			add_config_element(actions, "saitek_multi", ElementType::BUTTON, "AP", "", "sim/a/b[2]", "0", "1");
			std::string ini = build_config_ini("C172.acf", actions);
			Assert::AreEqual(std::string("aircraft_acf=\"C172.acf\"\n\n[device:id=\"saitek_multi\"]\n\n[button:id=\"AP\"]\non_push=\"dataref:sim/a/b[2]:1\"\n"), ini);
		}

		TEST_METHOD(TestLightAndDisplays)
		{
			ConfigActions actions;
			add_config_element(actions, "saitek_multi", ElementType::LIGHT, "AP_L", "", "sim/ap", "0", "1");
			add_config_element(actions, "saitek_multi", ElementType::MULTI_DISPLAY, "MULTI_DISPLAY_UP", "SW_ALT", "sim/old", "0", "1");
			add_config_element(actions, "saitek_multi", ElementType::MULTI_DISPLAY, "MULTI_DISPLAY_UP", "SW_ALT", "sim/alt", "0", "1");
			add_config_element(actions, "saitek_multi", ElementType::DISPLAY, "MULTI_DISPLAY_DOWN", "", "sim/vs", "0", "1");
			Assert::AreEqual(std::string("aircraft_acf=\"C172.acf\"\n\n[device:id=\"saitek_multi\"]\n"
				"\n[display:id=\"MULTI_DISPLAY_DOWN\"]\nline=\"dataref:sim/vs\"\n"
				"\n[light:id=\"AP_L\"]\ntrigger_lit=\"dataref:sim/ap:1\"\ntrigger_unlit=\"dataref:sim/ap:0\"\n"
				"\n[multi_display:id=\"MULTI_DISPLAY_UP\"]\nline=\"on_select:SW_ALT,dataref:sim/alt\"\n"), build_config_ini("C172.acf", actions));
		}

		TEST_METHOD(TestCommandButton)
		{
			ConfigActions actions;
			add_config_command(actions, "saitek_multi", "AP", "sim/autopilot/servos_toggle");
			Assert::AreEqual(std::string("aircraft_acf=\"C172.acf\"\n\n[device:id=\"saitek_multi\"]\n\n[button:id=\"AP\"]\n"
				"on_push=\"commandref:sim/autopilot/servos_toggle:begin\"\non_release=\"commandref:sim/autopilot/servos_toggle:end\"\n"),
				build_config_ini("C172.acf", actions));
		}

		TEST_METHOD(TestCollectCommandNames)
		{
			std::set<std::string> names;
			std::istringstream list("sim/operation/quit    Quit and/or exit.\r\nbad:name/x  no\n");
			collect_command_names(list, false, names);
			std::istringstream obj("TEXTURE a/b.png\n\tATTR_manip_command button laminar/c172/on Tooltip\n");
			collect_command_names(obj, true, names);
			Assert::IsTrue(names == std::set<std::string>{ "laminar/c172/on", "sim/operation/quit" });
		}
	};
}
