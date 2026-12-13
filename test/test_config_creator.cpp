/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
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
			actions["saitek_multi"]["AP"] = "dataref:sim/a/b[2]:1";
			std::string ini = build_config_ini("C172.acf", actions);
			Assert::AreEqual(std::string("aircraft_acf=\"C172.acf\"\n\n[device:id=\"saitek_multi\"]\n\n[button:id=\"AP\"]\non_push=\"dataref:sim/a/b[2]:1\"\n"), ini);
		}
	};
}
