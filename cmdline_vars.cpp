//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// cmdline_vars.cpp


#include "cmdline_vars.h"

#include <algorithm>


const wchar_t *const kReservedSettingFile = L"__SETTING_FILE__";
const wchar_t *const kDefaultSettingFile = L"dot.mayu.rb";


bool isReservedVarName(const std::wstring &i_name)
{
	// "___" is not reserved: its two "__" would overlap.
	return 4 <= i_name.size() &&
		i_name.compare(0, 2, L"__") == 0 &&
		i_name.compare(i_name.size() - 2, 2, L"__") == 0;
}


bool isWellFormedReservedVarName(const std::wstring &i_name)
{
	if (!isReservedVarName(i_name))
		return false;
	// [A-Z][A-Z0-9]*(_[A-Z0-9]+)* between the two "__"
	const std::wstring body = i_name.substr(2, i_name.size() - 4);
	if (body.empty() || !(L'A' <= body[0] && body[0] <= L'Z'))
		return false;
	bool afterUnderscore = false;
	for (wchar_t c : body) {
		if (c == L'_') {
			if (afterUnderscore)
				return false;
			afterUnderscore = true;
		} else if ((L'A' <= c && c <= L'Z') || (L'0' <= c && c <= L'9')) {
			afterUnderscore = false;
		} else {
			return false;
		}
	}
	return !afterUnderscore;
}


VarExpansion expandVars(const std::wstring &i_s, const EnvLookup &i_env,
						const ReservedVars *i_reserved)
{
	VarExpansion r;
	r.m_text.reserve(i_s.size());
	for (size_t i = 0; i < i_s.size(); ) {
		if (!(i_s[i] == L'$' && i + 1 < i_s.size() && i_s[i + 1] == L'{')) {
			r.m_text += i_s[i ++];
			continue;
		}
		size_t end = i_s.find(L'}', i + 2);
		if (end == std::wstring::npos) {
			r.m_text += i_s[i ++];
			continue;
		}
		const std::wstring name = i_s.substr(i + 2, end - i - 2);
		if (isReservedVarName(name)) {
			ReservedVars::const_iterator it;
			if (i_reserved && (it = i_reserved->find(name)) != i_reserved->end()) {
				r.m_text += it->second;
				if (std::find(r.m_usedReserved.begin(), r.m_usedReserved.end(),
							  name) == r.m_usedReserved.end())
					r.m_usedReserved.push_back(name);
			} else {
				r.m_unknownReserved.push_back(name);
			}
		} else {
			std::wstring value;
			if (i_env && i_env(name, &value))
				r.m_text += value;
			else
				r.m_unknownVars.push_back(name);
		}
		i = end + 1;
		if (!r.m_text.empty() && r.m_text.back() == L'\\' &&
			i < i_s.size() && i_s[i] == L'\\')
			++ i;
	}
	return r;
}


namespace {

/// the warning for a reserved name that has no value
std::wstring unknownReservedWarning(const std::wstring &i_where,
									const std::wstring &i_name)
{
	std::wstring w = i_where + L": unknown reserved name: ${" + i_name + L"}";
	if (!isWellFormedReservedVarName(i_name))
		w += L" (reserved names are __UPPER_SNAKE_CASE__)";
	w += L"; reserved names are not looked up in the environment";
	return w;
}

} // namespace


ScripterCmdLine buildScripterCmdLine(const std::wstring &i_iniCmdLine,
									 const std::wstring &i_menuFileName,
									 const std::wstring &i_defaultSettingFile,
									 const std::wstring &i_root,
									 const EnvLookup &i_env)
{
	ScripterCmdLine r;

	// The setting file, and what to say about it should it be used.
	const wchar_t *where;
	std::wstring raw;
	if (!i_menuFileName.empty()) {
		where = L"file name of the menu item";
		raw = i_menuFileName;
	} else if (!i_defaultSettingFile.empty()) {
		where = L"defaultSettingFile";
		raw = i_defaultSettingFile;
	} else {
		where = L"setting file";
		raw = kDefaultSettingFile;
	}
	// No reserved names here: one would make ${__SETTING_FILE__} part of its
	// own value.
	const VarExpansion file = expandVars(raw, i_env, nullptr);
	std::vector<std::wstring> fileWarnings;
	for (const std::wstring &v : file.m_unknownVars)
		fileWarnings.push_back(std::wstring(where) + L": unknown variable: ${" +
							   v + L"}");
	for (const std::wstring &v : file.m_unknownReserved)
		fileWarnings.push_back(std::wstring(where) +
							   L": reserved names are not allowed here: ${" +
							   v + L"}");

	bool usesFile;
	if (i_iniCmdLine.empty()) {
		r.m_cmdLine = L"\"" + i_root + L"\\nyamy-scripter.exe\" \"" +
			file.m_text + L"\"";
		usesFile = true;
	} else {
		ReservedVars reserved;
		reserved[kReservedSettingFile] = file.m_text;
		const VarExpansion cmd = expandVars(i_iniCmdLine, i_env, &reserved);
		r.m_cmdLine = cmd.m_text;
		for (const std::wstring &v : cmd.m_unknownVars)
			r.m_warnings.push_back(L"cmdLine: unknown variable: ${" + v + L"}");
		for (const std::wstring &v : cmd.m_unknownReserved)
			r.m_warnings.push_back(unknownReservedWarning(L"cmdLine", v));
		usesFile = !cmd.m_usedReserved.empty();
	}

	if (usesFile) {
		r.m_warnings.insert(r.m_warnings.end(),
							fileWarnings.begin(), fileWarnings.end());
		if (file.m_text.find(L'"') != std::wstring::npos) {
			r.m_error = std::wstring(where) +
				L": a setting file name cannot contain '\"': " + file.m_text;
			r.m_cmdLine.clear();
		}
	} else if (!i_menuFileName.empty()) {
		r.m_warnings.push_back(
			std::wstring(L"cmdLine has no ${") + kReservedSettingFile +
			L"}, so the file name of the menu item is ignored: " +
			i_menuFileName);
	}
	return r;
}
