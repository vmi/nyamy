//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// win32_input.h


#ifndef _WIN32_INPUT_H
#  define _WIN32_INPUT_H

#  include "os_input.h"


/// OsInput on top of SendInput() and GetAsyncKeyState()
class Win32Input : public OsInput
{
public:
	///
	Win32Input();
	///
	~Win32Input() override;

	Win32Input(const Win32Input &) = delete;
	Win32Input &operator=(const Win32Input &) = delete;

	bool sendKey(const ScanCode &i_scanCode, bool i_doPress) override;
	bool sendVirtualKey(BYTE i_vkey, bool i_isExtended,
						bool i_doPress) override;
	bool sendButton(MouseButton i_button, bool i_doPress,
					const POINT *i_dragFrom) override;
	bool sendWheel(WheelAxis i_axis, int i_delta) override;
	void waitForRestOfPause() override;
	KeyState keyState(const ScanCode &i_scanCode, BYTE i_vkey = 0) override;
	KeyState buttonState(MouseButton i_button) override;
	bool isInjectionBlocked() override;
	bool isOutOfReach(HWND i_hwnd) override;
	bool cursorPos(POINT *o_pt) override;
	bool moveCursor(const POINT &i_pt) override;

private:
	/** Foreground process isInjectionBlocked() last answered for, and that
	    answer.  Only the mouse hook thread touches these. */
	DWORD m_foregroundPid;
	bool m_isBlocked;

	HANDLE m_pauseTimer;	/// for waitForRestOfPause(); NULL without one
};


#endif // !_WIN32_INPUT_H
