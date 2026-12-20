//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// os_input.h
//
// What the engine needs from the OS about keyboard and mouse input: a way to
// send it, and a way to ask what is held down.  Nothing here knows about keys,
// keymaps or settings, and nothing in the engine knows how the OS is asked.


#ifndef _OS_INPUT_H
#  define _OS_INPUT_H

#  include "misc.h"
#  include "keyboard.h"


///
enum class MouseButton {
	Left,					///
	Right,					///
	Middle,					///
	X1,						///
	X2,						///
};


///
enum class WheelAxis {
	Vertical,				///
	Horizontal,				///
};


/** Keyboard and mouse input of the OS.

    The send functions return whether the OS took the input, which is less than
    it sounds: input discarded because the foreground window belongs to a more
    privileged process is reported as taken.  keyState() and buttonState() are
    the way to find out what became of it.

    sendWheel() and isInjectionBlocked() are called from the low level mouse
    hook.  They must not wait for anything: Windows skips a hook that dawdles,
    and the event it was called for then gets past the engine. */
class OsInput
{
public:
	///
	enum class KeyState {
		Up,						///
		Down,					///
		Unknown,				/// the OS cannot be asked about this one
	};

	/// what sendWheel() takes for one notch of the wheel
	static constexpr int WHEEL_NOTCH = 120;

public:
	///
	virtual ~OsInput() = default;

	/** The scan code the OS itself goes by.  They differ for the right Shift
	    alone: the low level keyboard hook reports it as extended (E0-0x36),
	    and the OS knows no such key when it is sent or asked about. */
	static ScanCode normalize(const ScanCode &i_scanCode) {
		if (i_scanCode.m_scan == 0x36)
			return ScanCode(0x36, i_scanCode.m_flags & ~ScanCode::E0);
		return i_scanCode;
	}

	/// Press or release a key.  Of the flags only E0 counts.
	virtual bool sendKey(const ScanCode &i_scanCode, bool i_doPress) = 0;

	/** Press or release a virtual key.  The virtual keys of the mouse buttons
	    work as well, and press the button wherever the cursor is without any
	    of what sendButton() does around it. */
	virtual bool sendVirtualKey(BYTE i_vkey, bool i_isExtended,
								bool i_doPress) = 0;

	/** Press or release a mouse button at the cursor.  With i_dragFrom the
	    button goes down there instead, and the cursor is brought back to where
	    it was: a drag recognized only after the mouse has moved still has to
	    start from where the button was pressed.  Ignored on release. */
	virtual bool sendButton(MouseButton i_button, bool i_doPress,
							const POINT *i_dragFrom) = 0;

	/// Turn the wheel: up or right when positive.
	virtual bool sendWheel(WheelAxis i_axis, int i_delta) = 0;

	/// Does the OS hold this key down ?  Of the flags only E0 counts.
	virtual KeyState keyState(const ScanCode &i_scanCode) = 0;

	/// Does the OS hold this mouse button down ?
	virtual KeyState buttonState(MouseButton i_button) = 0;

	/** Would input sent now be discarded, because the foreground window belongs
	    to a more privileged process ?  Mouse hook thread only. */
	virtual bool isInjectionBlocked() = 0;

	/// Where is the cursor ?  *o_pt is left alone when this fails.
	virtual bool cursorPos(POINT *o_pt) = 0;

	///
	virtual bool moveCursor(const POINT &i_pt) = 0;
};


#endif // !_OS_INPUT_H
