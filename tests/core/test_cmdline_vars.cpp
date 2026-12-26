//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// test_cmdline_vars.cpp
//
// ${NAME} expansion in the ini "cmdLine", and which setting file the
// scripter is launched with.  The environment is a map, so that a reserved
// name set in it can be seen not to be looked up.


#include "core_test.h"
#include "cmdline_vars.h"

#include <map>
#include <string>


namespace {

/// a fixed environment
EnvLookup envOf(const std::map<std::wstring, std::wstring> &i_vars)
{
	return [i_vars](const std::wstring &i_name, std::wstring *o_value) {
		auto it = i_vars.find(i_name);
		if (it == i_vars.end())
			return false;
		*o_value = it->second;
		return true;
	};
}

/// the environment of every test
const EnvLookup s_env = envOf({
	{ L"NYAMY_ROOT", L"C:\\NYamy\\" },
	{ L"CONF", L"C:\\Conf" },
	{ L"DOLLAR", L"${CONF}" },
	{ L"__SETTING_FILE__", L"from-env.rb" },
	{ L"__FOO__", L"from-env" },
	{ L"__setting_file__", L"from-env.rb" },
});

const wchar_t *const kCmd =
	L"\"${NYAMY_ROOT}\\nyamy-scripter.exe\" \"${__SETTING_FILE__}\"";

/// true if one of the warnings contains I_PART
bool warns(const ScripterCmdLine &i_r, const std::wstring &i_part)
{
	for (const std::wstring &w : i_r.m_warnings)
		if (w.find(i_part) != std::wstring::npos)
			return true;
	return false;
}


void testReservedNames()
{
	CORE_CHECK(isReservedVarName(L"__SETTING_FILE__"), "reserved");
	CORE_CHECK(isReservedVarName(L"__setting_file__"), "lower case is reserved");
	CORE_CHECK(isReservedVarName(L"__foo-bar__"), "any character");
	CORE_CHECK(isReservedVarName(L"____"), "empty middle");
	CORE_CHECK(!isReservedVarName(L"___"), "overlapping __ is not reserved");
	CORE_CHECK(!isReservedVarName(L"__X"), "no trailing __");
	CORE_CHECK(!isReservedVarName(L"X__"), "no leading __");
	CORE_CHECK(!isReservedVarName(L"NYAMY_ROOT"), "plain name");

	CORE_CHECK(isWellFormedReservedVarName(L"__SETTING_FILE__"), "well-formed");
	CORE_CHECK(isWellFormedReservedVarName(L"__A1_B2__"), "digits");
	CORE_CHECK(!isWellFormedReservedVarName(L"__setting_file__"), "lower case");
	CORE_CHECK(!isWellFormedReservedVarName(L"____"), "empty");
	CORE_CHECK(!isWellFormedReservedVarName(L"___A__"), "leading _");
	CORE_CHECK(!isWellFormedReservedVarName(L"__A___"), "trailing _");
	CORE_CHECK(!isWellFormedReservedVarName(L"__A__B__"), "double _");
	CORE_CHECK(!isWellFormedReservedVarName(L"__1A__"), "leading digit");
	CORE_CHECK(!isWellFormedReservedVarName(L"__A-B__"), "hyphen");
}


void testExpandVars()
{
	ReservedVars reserved;
	reserved[L"__SETTING_FILE__"] = L"a.rb";

	VarExpansion r = expandVars(L"${CONF}\\${__SETTING_FILE__}", s_env, &reserved);
	CORE_CHECK(r.m_text == L"C:\\Conf\\a.rb", "env and reserved");
	CORE_CHECK(r.m_usedReserved.size() == 1, "used once");

	r = expandVars(L"${__SETTING_FILE__} ${__SETTING_FILE__}", s_env, &reserved);
	CORE_CHECK(r.m_text == L"a.rb a.rb", "every occurrence, the same value");
	CORE_CHECK(r.m_usedReserved.size() == 1, "listed once");

	r = expandVars(L"[${__FOO__}][${__setting_file__}]", s_env, &reserved);
	CORE_CHECK(r.m_text == L"[][]", "undefined reserved: empty, env not read");
	CORE_CHECK(r.m_unknownReserved.size() == 2, "both reported");
	CORE_CHECK(r.m_unknownVars.empty(), "not reported as env");

	r = expandVars(L"${__SETTING_FILE__}", s_env, nullptr);
	CORE_CHECK(r.m_text.empty(), "no reserved defined: env still not read");

	r = expandVars(L"${DOLLAR}", s_env, nullptr);
	CORE_CHECK(r.m_text == L"${CONF}", "single pass");

	r = expandVars(L"[${NOPE}]", s_env, nullptr);
	CORE_CHECK(r.m_text == L"[]" && r.m_unknownVars.size() == 1, "unset env");

	r = expandVars(L"${NYAMY_ROOT}\\x", s_env, nullptr);
	CORE_CHECK(r.m_text == L"C:\\NYamy\\x", "no doubled separator");

	r = expandVars(L"a${b", s_env, nullptr);
	CORE_CHECK(r.m_text == L"a${b", "unclosed kept");
}


void testBuildCmdLine()
{
	// the menu item's file name, with ${VAR} in it
	ScripterCmdLine r = buildScripterCmdLine(kCmd, L"${CONF}\\my.mayu.rb",
											 L"def.rb", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine ==
			   L"\"C:\\NYamy\\nyamy-scripter.exe\" \"C:\\Conf\\my.mayu.rb\"",
			   "menu file name, expanded");
	CORE_CHECK(r.m_warnings.empty() && r.m_error.empty(), "no messages");

	// empty field: defaultSettingFile, then dot.mayu.rb
	r = buildScripterCmdLine(kCmd, L"", L"def.rb", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\NYamy\\nyamy-scripter.exe\" \"def.rb\"",
			   "defaultSettingFile");
	r = buildScripterCmdLine(kCmd, L"", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\NYamy\\nyamy-scripter.exe\" \"dot.mayu.rb\"",
			   "built-in default");

	// no cmdLine in the ini
	r = buildScripterCmdLine(L"", L"", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\Root\\nyamy-scripter.exe\" \"dot.mayu.rb\"",
			   "default command line");
	r = buildScripterCmdLine(L"", L"x.rb", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\Root\\nyamy-scripter.exe\" \"x.rb\"",
			   "default command line takes the menu file name");

	// a $ in the value is passed on as it is
	r = buildScripterCmdLine(kCmd, L"${DOLLAR}", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\NYamy\\nyamy-scripter.exe\" \"${CONF}\"",
			   "value not expanded twice");

	// reserved names in the field
	r = buildScripterCmdLine(kCmd, L"a${__SETTING_FILE__}b", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"\"C:\\NYamy\\nyamy-scripter.exe\" \"ab\"",
			   "reserved in the field: empty");
	CORE_CHECK(warns(r, L"not allowed here"), "reserved in the field: warned");
	r = buildScripterCmdLine(kCmd, L"", L"${__X__}.rb", L"C:\\Root", s_env);
	CORE_CHECK(warns(r, L"defaultSettingFile: reserved names are not allowed"),
			   "reserved in defaultSettingFile: warned");

	// an undefined reserved name in cmdLine
	r = buildScripterCmdLine(L"s.exe ${__setting_file__}", L"", L"", L"C:\\Root",
							 s_env);
	CORE_CHECK(r.m_cmdLine == L"s.exe ", "lower case: empty");
	CORE_CHECK(warns(r, L"unknown reserved name: ${__setting_file__}") &&
			   warns(r, L"UPPER_SNAKE_CASE"), "lower case: warned");

	// a '"' stops the launch, but only where the value is used
	r = buildScripterCmdLine(kCmd, L"\"a b.rb\"", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine.empty() && !r.m_error.empty(), "quote: not launched");
	r = buildScripterCmdLine(L"s.exe x.rb", L"", L"\"a.rb\"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"s.exe x.rb" && r.m_error.empty(),
			   "quote in an unused value: launched");

	// an ini whose cmdLine names the script itself
	r = buildScripterCmdLine(L"s.exe x.rb", L"my.rb", L"", L"C:\\Root", s_env);
	CORE_CHECK(r.m_cmdLine == L"s.exe x.rb", "old cmdLine: unchanged");
	CORE_CHECK(warns(r, L"is ignored: my.rb"), "old cmdLine: field ignored, warned");
	r = buildScripterCmdLine(L"s.exe x.rb", L"", L"${NOPE}", L"C:\\Root", s_env);
	CORE_CHECK(r.m_warnings.empty(), "unused value: no warnings about it");
}

} // namespace


void runCmdLineVarsTests()
{
	testReservedNames();
	testExpandVars();
	testBuildCmdLine();
}
