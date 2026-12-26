//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// win32_input.cpp


#include "win32_input.h"


static_assert(OsInput::WHEEL_NOTCH == WHEEL_DELTA);


///
static bool send(INPUT *i_inputs, UINT i_count)
{
	return SendInput(i_count, i_inputs, sizeof(INPUT)) == i_count;
}


///
static INPUT mouseInput(DWORD i_flags, DWORD i_mouseData)
{
	INPUT input = {};
	input.type = INPUT_MOUSE;
	input.mi.dwFlags = i_flags;
	input.mi.mouseData = i_mouseData;
	return input;
}


///
static INPUT buttonInput(MouseButton i_button, bool i_doPress)
{
	switch (i_button) {
	case MouseButton::Left:
		return mouseInput(i_doPress ? MOUSEEVENTF_LEFTDOWN
						  : MOUSEEVENTF_LEFTUP, 0);
	case MouseButton::Right:
		return mouseInput(i_doPress ? MOUSEEVENTF_RIGHTDOWN
						  : MOUSEEVENTF_RIGHTUP, 0);
	case MouseButton::Middle:
		return mouseInput(i_doPress ? MOUSEEVENTF_MIDDLEDOWN
						  : MOUSEEVENTF_MIDDLEUP, 0);
	case MouseButton::X1:
		return mouseInput(i_doPress ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP,
						  XBUTTON1);
	case MouseButton::X2:
	default:
		return mouseInput(i_doPress ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP,
						  XBUTTON2);
	}
}


/** Make i_input also move the cursor to a screen point.

    The normalized range covers the whole virtual desktop, so the conversion has
    to start from its origin: that is negative whenever a secondary monitor sits
    left of or above the primary one, and leaving it out sent the cursor to the
    wrong place on such an arrangement.  The range is also inclusive at both
    ends, hence the division by one less than the extent.
*/
static void addMoveTo(INPUT *io_input, POINT i_pt)
{
	int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
	int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
	io_input->mi.dx = (1 < width)
			? MulDiv(i_pt.x - GetSystemMetrics(SM_XVIRTUALSCREEN),
					 65535, width - 1)
			: 0;
	io_input->mi.dy = (1 < height)
			? MulDiv(i_pt.y - GetSystemMetrics(SM_YVIRTUALSCREEN),
					 65535, height - 1)
			: 0;
	io_input->mi.dwFlags |=
		MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
}


/// Bring a console window to the foreground before a click reaches it.
static void activateConsoleAt(POINT i_pt)
{
	HWND hwnd = WindowFromPoint(i_pt);
	if (!hwnd)
		return;
	wchar_t className[GANA_MAX_ATOM_LENGTH];
	if (GetClassName(hwnd, className, NUMBER_OF(className)) &&
			_wcsicmp(className, L"ConsoleWindowClass") == 0)
		SetForegroundWindow(hwnd);
}


/// Convert a scan code to a virtual key code for GetAsyncKeyState().
/// Returns 0 if the scan code has no reliable VK mapping.  i_vkey is what the
/// keyboard hook was given for the key, or 0.
static USHORT scanCodeToVKey(const ScanCode &i_sc, BYTE i_vkey)
{
	bool isE0 = !!(i_sc.m_flags & ScanCode::E0);
	// fixed table for modifier keys; MAPVK_VSC_TO_VK_EX support for
	// E0-prefixed scan codes varies between Windows versions
	switch (i_sc.m_scan) {
	case 0x2a:
		return isE0 ? 0 : VK_LSHIFT;	// E0 0x2a is a fake shift prefix
	case 0x36:
		return VK_RSHIFT;
	case 0x1d:
		return isE0 ? VK_RCONTROL : VK_LCONTROL;
	case 0x38:
		return isE0 ? VK_RMENU : VK_LMENU;
	case 0x5b:
		return isE0 ? VK_LWIN : 0;
	case 0x5c:
		return isE0 ? VK_RWIN : 0;
	}
	// The hook knows better than MapVirtualKey(), which goes by the layout of
	// this thread.  Not where one key has several of them: those of the IME
	// keys (0xf0 - 0xf5) take turns, and the keypad is seen to by the caller.
	if (i_vkey && i_vkey != 0xff && !(0xf0 <= i_vkey && i_vkey <= 0xf5) &&
			!OsInput::keypadVKey(i_sc))
		return i_vkey;
	UINT scan = i_sc.m_scan | (isE0 ? 0xe000 : 0);
	return static_cast<USHORT>(MapVirtualKey(scan, MAPVK_VSC_TO_VK_EX));
}


///
static OsInput::KeyState vkeyState(USHORT i_vkey)
{
	if (!i_vkey)
		return OsInput::KeyState::Unknown;
	return (GetAsyncKeyState(i_vkey) & 0x8000) ? OsInput::KeyState::Down
		: OsInput::KeyState::Up;
}


/// integrity level of a token, as the RID of its mandatory label
static bool tokenIntegrityLevel(HANDLE i_token, DWORD *o_level)
{
	BYTE buf[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE];
	DWORD size = 0;
	if (!GetTokenInformation(i_token, TokenIntegrityLevel, buf, sizeof(buf),
							 &size))
		return false;
	TOKEN_MANDATORY_LABEL *label =
		reinterpret_cast<TOKEN_MANDATORY_LABEL *>(buf);
	UCHAR *count = GetSidSubAuthorityCount(label->Label.Sid);
	if (!count || !*count)
		return false;
	*o_level = *GetSidSubAuthority(label->Label.Sid, *count - 1);
	return true;
}


/// integrity level of this process; queried once
static DWORD ownIntegrityLevel()
{
	static const DWORD level = [] {
		DWORD l = SECURITY_MANDATORY_MEDIUM_RID;
		HANDLE token = NULL;
		if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
			tokenIntegrityLevel(token, &l);
			CloseHandle(token);
		}
		return l;
	}();
	return level;
}


/** Can this process inject input into that one ?

    UIPI allows injection only into processes at this one's integrity level or
    below.  A process whose token cannot even be opened is taken to be out of
    reach: answering "no" costs a remap that does not happen, answering "yes"
    wrongly costs the event itself.
*/
static bool canInjectInto(DWORD i_pid)
{
	HANDLE process =
		OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, i_pid);
	if (!process)
		return false;
	HANDLE token = NULL;
	DWORD level = 0;
	bool ok = !!OpenProcessToken(process, TOKEN_QUERY, &token);
	if (ok) {
		ok = tokenIntegrityLevel(token, &level);
		CloseHandle(token);
	}
	CloseHandle(process);
	return ok && level <= ownIntegrityLevel();
}


///
Win32Input::Win32Input()
		: m_foregroundPid(0),
		m_isBlocked(false),
		m_pauseTimer(CreateWaitableTimerEx(NULL, NULL,
										   CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
										   SYNCHRONIZE | TIMER_MODIFY_STATE))
{
	// prime the one-time query so that the mouse hook never runs it
	ownIntegrityLevel();
}


///
Win32Input::~Win32Input()
{
	if (m_pauseTimer)
		CloseHandle(m_pauseTimer);
}


///
void Win32Input::waitForRestOfPause()
{
	// Not Sleep(), nor a plain timer: those go by the system clock tick, and
	// could take 16 ms.  Windows before 10 1803 has no such timer, and goes
	// without the wait.
	LARGE_INTEGER due;
	due.QuadPart = -10000;			// 1 ms, in units of 100 ns from now
	if (m_pauseTimer &&
			SetWaitableTimer(m_pauseTimer, &due, 0, NULL, NULL, FALSE))
		WaitForSingleObject(m_pauseTimer, 20);
}


///
bool Win32Input::sendKey(const ScanCode &i_scanCode, bool i_doPress)
{
	const ScanCode sc = normalize(i_scanCode);
	INPUT input = {};
	input.type = INPUT_KEYBOARD;
	input.ki.wScan = sc.m_scan;
	input.ki.dwFlags = KEYEVENTF_SCANCODE;
	if (!i_doPress)
		input.ki.dwFlags |= KEYEVENTF_KEYUP;
	if (sc.m_flags & ScanCode::E0)
		input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
	return send(&input, 1);
}


///
bool Win32Input::sendVirtualKey(BYTE i_vkey, bool i_isExtended, bool i_doPress)
{
	INPUT input = {};
	switch (i_vkey) {
	case VK_LBUTTON:
		input = buttonInput(MouseButton::Left, i_doPress);
		break;
	case VK_RBUTTON:
		input = buttonInput(MouseButton::Right, i_doPress);
		break;
	case VK_MBUTTON:
		input = buttonInput(MouseButton::Middle, i_doPress);
		break;
	case VK_XBUTTON1:
		input = buttonInput(MouseButton::X1, i_doPress);
		break;
	case VK_XBUTTON2:
		input = buttonInput(MouseButton::X2, i_doPress);
		break;
	default:
		input.type = INPUT_KEYBOARD;
		input.ki.wVk = i_vkey;
		// one byte, as keybd_event() took it
		// what an application is given for the Pause key, which has no scan
		// code of its own to look up
		input.ki.wScan = (i_vkey == VK_PAUSE) ? 0x45 :
			static_cast<BYTE>(MapVirtualKey(i_vkey, MAPVK_VK_TO_VSC));
		if (i_isExtended)
			input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
		if (!i_doPress)
			input.ki.dwFlags |= KEYEVENTF_KEYUP;
		break;
	}
	return send(&input, 1);
}


///
bool Win32Input::sendButton(MouseButton i_button, bool i_doPress,
							const POINT *i_dragFrom)
{
	INPUT inputs[2] = { buttonInput(i_button, i_doPress), mouseInput(0, 0) };
	UINT count = 1;

	POINT pt;
	if (i_doPress && cursorPos(&pt)) {
		activateConsoleAt(pt);
		if (i_dragFrom) {
			addMoveTo(&inputs[0], *i_dragFrom);
			addMoveTo(&inputs[1], pt);
			count = 2;
		}
	}
	return send(inputs, count);
}


///
bool Win32Input::sendWheel(WheelAxis i_axis, int i_delta)
{
	INPUT input = mouseInput((i_axis == WheelAxis::Horizontal)
							 ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL,
							 static_cast<DWORD>(i_delta));
	return send(&input, 1);
}


///
OsInput::KeyState Win32Input::keyState(const ScanCode &i_scanCode, BYTE i_vkey)
{
	const ScanCode sc = normalize(i_scanCode);
	// either one will do for a key of the numeric keypad
	const BYTE keypadVKey = OsInput::keypadVKey(sc);
	if (keypadVKey && vkeyState(keypadVKey) == KeyState::Down)
		return KeyState::Down;
	return vkeyState(scanCodeToVKey(sc, i_vkey));
}


///
OsInput::KeyState Win32Input::buttonState(MouseButton i_button)
{
	switch (i_button) {
	case MouseButton::Left:
	case MouseButton::Right:
		// With the buttons swapped, the hook, SendInput() and
		// GetAsyncKeyState() do not agree on which virtual key stands for
		// which button.  Guessing wrong would release a button that is
		// really held, so leave these two unverified in that case.
		if (GetSystemMetrics(SM_SWAPBUTTON))
			return KeyState::Unknown;
		return vkeyState((i_button == MouseButton::Left) ? VK_LBUTTON
						 : VK_RBUTTON);
	case MouseButton::Middle:
		return vkeyState(VK_MBUTTON);
	case MouseButton::X1:
		return vkeyState(VK_XBUTTON1);
	case MouseButton::X2:
		return vkeyState(VK_XBUTTON2);
	}
	return KeyState::Unknown;
}


/*  SendInput() from this process is discarded while the foreground window
    belongs to a process at a higher integrity level, and it is discarded
    whole: the window a click is aimed at makes no difference.

    The answer is cached against the foreground process, so the token query
    runs once per foreground process rather than once per click.
*/
bool Win32Input::isInjectionBlocked()
{
	DWORD pid = 0;
	if (HWND foreground = GetForegroundWindow())
		GetWindowThreadProcessId(foreground, &pid);
	if (pid != m_foregroundPid) {
		m_foregroundPid = pid;
		m_isBlocked = pid && !canInjectInto(pid);
	}
	return m_isBlocked;
}


///
bool Win32Input::isOutOfReach(HWND i_hwnd)
{
	DWORD pid = 0;
	return i_hwnd && GetWindowThreadProcessId(i_hwnd, &pid) &&
		!canInjectInto(pid);
}


///
bool Win32Input::cursorPos(POINT *o_pt)
{
	return !!GetCursorPos(o_pt);
}


///
bool Win32Input::moveCursor(const POINT &i_pt)
{
	return !!SetCursorPos(i_pt.x, i_pt.y);
}
