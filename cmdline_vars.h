//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// cmdline_vars.h
//
// ${NAME} expansion in the ini "cmdLine", and the command line that launches
// the scripter.  Free of Windows: the environment is reached through a
// callback, so that the rules can be checked by nyamy-tests.


#ifndef _CMDLINE_VARS_H
#  define _CMDLINE_VARS_H

#  include <functional>
#  include <map>
#  include <string>
#  include <vector>


/// looks NAME up in the environment; false if it is not set
typedef std::function<bool (const std::wstring &i_name,
							std::wstring *o_value)> EnvLookup;

/// the reserved names defined for one expansion, and their values
typedef std::map<std::wstring, std::wstring> ReservedVars;

/// the reserved name for the setting file of the selected menu item
extern const wchar_t *const kReservedSettingFile;	// L"__SETTING_FILE__"

/// the setting file used when neither the menu item nor the ini names one
extern const wchar_t *const kDefaultSettingFile;	// L"dot.mayu.rb"


/** true if NAME is reserved: it starts and ends with "__".

	<p>A reserved name is never looked up in the environment, whatever it
	contains.  Only those listed in a ReservedVars expand to something; every
	other one expands to nothing.</p> */
bool isReservedVarName(const std::wstring &i_name);

/// true if NAME is reserved and in the one form a defined name may take:
/// "__" + UPPER_SNAKE_CASE + "__"
bool isWellFormedReservedVarName(const std::wstring &i_name);


/// what expandVars() found on the way
struct VarExpansion
{
	std::wstring m_text;							///< the result
	std::vector<std::wstring> m_unknownVars;		///< not set in the environment
	std::vector<std::wstring> m_unknownReserved;	///< reserved, not defined
	std::vector<std::wstring> m_usedReserved;		///< reserved, substituted
};

/** expands each ${NAME} in S, in a single pass: what is substituted is not
	expanded again.

	<p>A reserved name takes its value from I_RESERVED (none if null), any
	other name from the environment.  A name with no value expands to
	nothing, the way a shell treats an unset variable.  A "${" with no "}"
	after it is kept as it is.  When a substituted value ends with '\' and S
	goes on with another '\', one of the two is dropped, so that
	"${NYAMY_ROOT}\x" does not double the separator.</p> */
VarExpansion expandVars(const std::wstring &i_s, const EnvLookup &i_env,
						const ReservedVars *i_reserved);


/// the command line that launches the scripter, and what to log about it
struct ScripterCmdLine
{
	std::wstring m_cmdLine;					///< empty if it must not launch
	std::vector<std::wstring> m_warnings;	///< to log as warnings
	std::wstring m_error;					///< to log as an error; set when
											///< m_cmdLine is empty
};

/** builds the command line that launches the scripter.

	<p>${__SETTING_FILE__} is the file name of the selected menu item, or
	I_DEFAULT_SETTING_FILE when that is empty, or kDefaultSettingFile when
	both are.  ${VAR} in that name is expanded from the environment first;
	reserved names are not allowed there.  The value is not quoted: the ini
	does that, so that a name the user quoted is not quoted twice.  A value
	with a '"' in it would break the command line, and stops the launch.</p>

	<p>An empty I_INI_CMD_LINE means the ini has none: the scripter next to
	nyamy.exe, in I_ROOT, is launched with the setting file.</p> */
ScripterCmdLine buildScripterCmdLine(const std::wstring &i_iniCmdLine,
									 const std::wstring &i_menuFileName,
									 const std::wstring &i_defaultSettingFile,
									 const std::wstring &i_root,
									 const EnvLookup &i_env);


#endif // !_CMDLINE_VARS_H
