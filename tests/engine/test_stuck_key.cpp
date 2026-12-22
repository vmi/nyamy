//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// test_stuck_key.cpp
//
// Keys the OS is left holding down although nobody holds them: the ones whose
// press got to the OS without passing through the engine, the ones whose release
// the OS threw away, and the ones Windows pressed on its own.


#include "engine_test.h"
#include "function.h"


namespace
{


using KeyState = OsInput::KeyState;
using Sent = std::vector<std::string>;

const ScanCode A(0x1e, 0);
const ScanCode CAPS(0x3a, 0);
const ScanCode ZENKAKU(0x29, 0);
const ScanCode BACKSLASH(0x73, 0);
const ScanCode LSHIFT(0x2a, 0);
const ScanCode RSHIFT(0x36, 0);
const ScanCode E0RSHIFT(0x36, ScanCode::E0);	// the right Shift, to the hook
const ScanCode LCONTROL(0x1d, 0);
const ScanCode LALT(0x38, 0);
const ScanCode LWIN(0x5b, ScanCode::E0);
const ScanCode HOME(0x47, ScanCode::E0);
const ScanCode NUMLOCK(0x45, 0);


/// any window that is not FakeOsInput::elevatedWindow()
const HWND ORDINARY_WINDOW =
	reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1000));


/// an engine with a small keyboard, and an OS that keeps track of its keys
class Rig
{
public:
	womsgstream m_log;
	FakeOsInput m_input;
	Engine m_engine;
	std::shared_ptr<Setting> m_setting;

	///
	Rig() : m_log(WM_APP), m_engine(m_log, m_input),
			m_setting(std::make_shared<Setting>()) {
		m_input.trackKeys();
		m_log.setThreshold(LogLevel::Debug);

		ActionFunction af(createFunctionData(L"Default"));
		Keymap *global = m_setting->m_keymaps.add(
			Keymap(Keymap::Type_windowOr, L"Global", L"", L"",
				   m_setting->m_keySeqs.add(KeySeq(L"").add(af)), NULL));

		addKey(L"A", A);
		addKey(L"Caps", CAPS);
		addKey(L"Zenkaku", ZENKAKU);
		addKey(L"BackSlash", BACKSLASH);
		addKey(L"Home", HOME);
		addKey(L"NumLock", NUMLOCK);
		addModifier(Modifier::Type_Shift, L"LShift", LSHIFT);
		addModifier(Modifier::Type_Shift, L"RShift", RSHIFT);
		addKey(L"E0RShift", E0RSHIFT);
		addModifier(Modifier::Type_Control, L"LControl", LCONTROL);
		addModifier(Modifier::Type_Alt, L"LAlt", LALT);
		addModifier(Modifier::Type_Windows, L"LWin", LWIN);

		// what 109.mayu.rb does about the right Shift, and a common remap
		substitute(L"E0RShift", L"LShift");
		substitute(L"Caps", L"LControl");
		substitute(L"BackSlash", L"RShift");	// 104on109.mayu.rb
		global->addModifier(Modifier::Type_Shift, Keymap::AO_add,
							Keymap::AM_normal, key(L"E0RShift"));
		global->addModifier(Modifier::Type_Shift, Keymap::AO_add,
							Keymap::AM_normal, key(L"BackSlash"));
		global->addModifier(Modifier::Type_Control, Keymap::AO_add,
							Keymap::AM_normal, key(L"Caps"));
		m_setting->m_keymaps.adjustModifier(m_setting->m_keyboard);

		EngineTestAccess::applySetting(&m_engine, m_setting);
		EngineTestAccess::makeGlobalCurrent(&m_engine);
		takeLog(&m_log);
	}

	/// a key event that went through the hook, and what came of it
	Sent type(const ScanCode &i_scanCode, bool i_isPressed, BYTE i_vkey = 0) {
		EngineTestAccess::handleKeyInput(
			&m_engine, i_scanCode.m_scan,
			i_scanCode.m_flags |
			(i_isPressed ? 0 : KEYBOARD_INPUT_DATA::BREAK), i_vkey);
		return m_input.takeSent();
	}

	/// a key press the hook was not called for
	void pressOutside(const ScanCode &i_scanCode) {
		m_input.setKeyState(i_scanCode, KeyState::Down);
	}

	///
	bool isDown(const ScanCode &i_scanCode) {
		return m_input.keyState(i_scanCode) == KeyState::Down;
	}

	/// a window comes to the foreground, and the engine thread gets to run
	Sent bringUp(HWND i_hwnd) {
		m_engine.foregroundChanged(i_hwnd);
		EngineTestAccess::handleRequests(&m_engine);
		return m_input.takeSent();
	}

	/// out to a more privileged window and back, and what came of it
	Sent visitElevatedWindow() {
		bringUp(FakeOsInput::elevatedWindow());
		return bringUp(ORDINARY_WINDOW);
	}

	/// another desktop takes the screen, or this one is back
	Sent switchDesktop(HWND i_foreground) {
		m_engine.desktopSwitched(i_foreground);
		EngineTestAccess::handleRequests(&m_engine);
		return m_input.takeSent();
	}

	/// the engine is paused, or put back to work
	Sent enable(bool i_isEnabled) {
		m_engine.enable(i_isEnabled);
		EngineTestAccess::handleRequests(&m_engine);
		return m_input.takeSent();
	}

	/// let i_from + A go out as Home without modifiers
	void assignHome(Modifier::Type i_from) {
		ModifiedKey from(key(L"A")), to(key(L"Home"));
		from.m_modifier.press(i_from);
		for (int i = Modifier::Type_NumLock; i != Modifier::Type_end; ++ i)
			if (i != i_from)
				from.m_modifier.dontcare(static_cast<Modifier::Type>(i));
		const_cast<Keymap *>(EngineTestAccess::currentKeymap(&m_engine))
		->addAssignment(from, m_setting->m_keySeqs.add(
							KeySeq(L"").add(ActionKey(to))));
	}

	/// does the log written since the last call have this in it ?
	bool logged(const wchar_t *i_text) {
		return logHas(takeLog(&m_log), i_text);
	}

	///
	Key *key(const wchar_t *i_name) {
		return m_setting->m_keyboard.searchKey(wstringi(i_name));
	}

private:
	///
	void addKey(const wchar_t *i_name, const ScanCode &i_scanCode) {
		Key key;
		key.addName(i_name);
		key.addScanCode(i_scanCode);
		m_setting->m_keyboard.addKey(key);
	}

	///
	void addModifier(Modifier::Type i_type, const wchar_t *i_name,
					 const ScanCode &i_scanCode) {
		addKey(i_name, i_scanCode);
		m_setting->m_keyboard.addModifier(i_type, key(i_name));
	}

	///
	void substitute(const wchar_t *i_from, const wchar_t *i_to) {
		ModifiedKey from(key(i_from)), to(key(i_to));
		for (int i = Modifier::Type_begin; i != Modifier::Type_end; ++ i) {
			from.m_modifier.dontcare(static_cast<Modifier::Type>(i));
			to.m_modifier.dontcare(static_cast<Modifier::Type>(i));
		}
		m_setting->m_keyboard.addSubstitute(from, to);
	}
};


const wchar_t *const OUTSIDE = L"(pressed outside, released)";
const wchar_t *const RESENT = L"(still down, released again)";


/// the engine gets along without any of this when nothing goes wrong
void nothingExtraInOrdinaryUse()
{
	Rig r;
	ENGINE_CHECK(r.type(LSHIFT, true) == Sent{ "key 2a down" }, "press");
	ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" }, "press another");
	ENGINE_CHECK(r.type(A, false) == Sent{ "key 1e up" }, "release it");
	ENGINE_CHECK(r.type(LSHIFT, false) == Sent{ "key 2a up" }, "release");
	ENGINE_CHECK(r.type(CAPS, true) == Sent{ "key 1d down" }, "remapped");
	ENGINE_CHECK(r.type(CAPS, false) == Sent{ "key 1d up" }, "and released");
	const std::wstring log = takeLog(&r.m_log);
	ENGINE_CHECK(!logHas(log, OUTSIDE) && !logHas(log, RESENT),
				 "nothing is corrected");
}


///
void releaseOfAKeyPressedOutside()
{
	{
		Rig r;
		r.pressOutside(LSHIFT);
		ENGINE_CHECK(r.type(LSHIFT, false) == Sent{ "key 2a up" },
					 "the release is sent on");
		ENGINE_CHECK(!r.isDown(LSHIFT) && r.logged(OUTSIDE),
					 "and the log tells");
	}
	{
		Rig r;
		ENGINE_CHECK(r.type(LSHIFT, false).empty(),
					 "a release the OS does not need is still kept back");
		ENGINE_CHECK(!r.logged(OUTSIDE), "and nothing is said of it");
	}
	{
		// the hook knows the right Shift by a scan code the OS does not take
		Rig r;
		r.pressOutside(RSHIFT);
		ENGINE_CHECK(r.type(E0RSHIFT, false) == Sent{ "key 36 up" },
					 "the right Shift is released as itself");
		ENGINE_CHECK(!r.isDown(RSHIFT), "and is up");
	}
	{
		Rig r;
		const ScanCode unknown(0x77, 0);
		r.pressOutside(unknown);
		ENGINE_CHECK(r.type(unknown, false) == Sent{ "key 77 up" },
					 "a key no keyboard definition has is released too");
	}
}


/// a lone Win or Alt would open a menu on its release
void menusStayClosed()
{
	{
		Rig r;
		r.pressOutside(LWIN);
		ENGINE_CHECK(r.type(LWIN, false) ==
					 (Sent{ "key 1d down", "key 1d up", "key E0-5b up" }),
					 "Win is released behind a Control");
		ENGINE_CHECK(!r.isDown(LWIN), "and is up");
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next key is a plain one");
	}
	{
		Rig r;
		r.type(LCONTROL, true);
		r.pressOutside(LALT);
		ENGINE_CHECK(r.type(LALT, false) ==
					 (Sent{ "key 2a down", "key 2a up", "key 38 up" }),
					 "a Control in use is left alone");
		ENGINE_CHECK(r.isDown(LCONTROL), "and stays down");
	}
}


/// the key auto-repeats, so the engine does see a press in the end
void repeatOfAKeyPressedOutside()
{
	{
		Rig r;
		r.pressOutside(RSHIFT);
		ENGINE_CHECK(r.type(E0RSHIFT, true) ==
					 (Sent{ "key 2a down", "key 36 up" }),
					 "a remapped key does not stay down as itself");
		ENGINE_CHECK(r.logged(OUTSIDE), "and the log tells");
		ENGINE_CHECK(r.type(E0RSHIFT, true) == Sent{ "key 2a down" },
					 "once is enough");
		ENGINE_CHECK(r.type(E0RSHIFT, false) == Sent{ "key 2a up" },
					 "the release is an ordinary one");
		ENGINE_CHECK(!r.isDown(LSHIFT) && !r.isDown(RSHIFT), "nothing is left");
	}
	{
		Rig r;
		r.pressOutside(LSHIFT);
		ENGINE_CHECK(r.type(LSHIFT, true) == Sent{ "key 2a down" },
					 "a key that goes out as itself is simply down");
		ENGINE_CHECK(r.type(LSHIFT, false) == Sent{ "key 2a up" },
					 "until it is released");
	}
}


/// Windows makes up a Shift of its own around the numeric keypad
void madeUpKeysAreIgnored()
{
	Rig r;
	const ScanCode madeUp(0x22a, 0);
	r.type(LSHIFT, true);
	r.pressOutside(madeUp);		// the OS takes it for the left Shift
	ENGINE_CHECK(r.type(madeUp, false).empty(), "its release is not sent on");
	ENGINE_CHECK(r.type(madeUp, true).empty(), "nor is its press undone");
	ENGINE_CHECK(r.isDown(LSHIFT), "the real one stays down");
}


/** With NumLock on and a Shift held, Windows releases that Shift around a key
    of the numeric keypad and presses it again afterwards.  It presses the key
    that is physically down, and takes the event for an injected one when an
    injected one set it off, so the hook lets it pass. */
void shiftPressedByWindows()
{
	{
		Rig r;
		r.type(E0RSHIFT, true);
		r.pressOutside(RSHIFT);
		ENGINE_CHECK(r.type(E0RSHIFT, false) ==
					 (Sent{ "key 36 up", "key 2a up" }),
					 "both go up with the key");
		ENGINE_CHECK(r.logged(OUTSIDE), "and the log tells");
		ENGINE_CHECK(!r.isDown(LSHIFT) && !r.isDown(RSHIFT), "nothing is left");
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next key is a plain one");
	}
	{
		Rig r;
		r.type(E0RSHIFT, true);
		r.pressOutside(RSHIFT);
		ENGINE_CHECK(r.type(E0RSHIFT, true) ==
					 (Sent{ "key 2a down", "key 36 up" }),
					 "a repeat of the key is enough");
		ENGINE_CHECK(r.isDown(LSHIFT), "what it stands for stays down");
		ENGINE_CHECK(r.type(E0RSHIFT, false) == Sent{ "key 2a up" },
					 "until it is released");
	}
	{
		// a Shift that goes out as itself is the one Windows presses again
		Rig r;
		r.type(LSHIFT, true);
		r.pressOutside(LSHIFT);
		ENGINE_CHECK(r.type(LSHIFT, true) == Sent{ "key 2a down" },
					 "it repeats as usual");
		ENGINE_CHECK(r.type(LSHIFT, false) == Sent{ "key 2a up" },
					 "and is released once");
		ENGINE_CHECK(!r.logged(OUTSIDE), "nothing is corrected");
	}
}


/** The OS never sees an NLS key go up, so it has it down for good.  That says
    nothing about the key. */
void nlsKeysAreLeftAlone()
{
	Rig r;
	r.m_setting->m_nlsKeys = { 0x29, 0x3a };
	r.pressOutside(ZENKAKU);
	ENGINE_CHECK(r.type(ZENKAKU, true) == Sent{ "key 29 down" }, "press");
	ENGINE_CHECK(r.type(ZENKAKU, false) == Sent{ "key 29 up" }, "release");
	r.pressOutside(CAPS);
	ENGINE_CHECK(r.type(CAPS, true) == Sent{ "key 1d down" },
				 "one that stands for another key");
	ENGINE_CHECK(r.type(CAPS, false) == Sent{ "key 1d up" }, "its release");
	ENGINE_CHECK(!r.logged(OUTSIDE), "nothing is corrected");
}


/// the engine holds the key down on behalf of another one
void keysInUseAreLeftAlone()
{
	Rig r;
	r.type(CAPS, true);
	ENGINE_CHECK(r.isDown(LCONTROL), "Control is down for Caps");
	r.type(LCONTROL, false);
	ENGINE_CHECK(!r.logged(OUTSIDE),
				 "a Control the engine itself pressed is not from outside");

	// the same while the key itself is seen to be held
	r.type(BACKSLASH, true);
	ENGINE_CHECK(r.isDown(RSHIFT), "the right Shift is down for BackSlash");
	r.type(E0RSHIFT, true);
	ENGINE_CHECK(r.type(E0RSHIFT, false) == Sent{ "key 2a up" },
				 "only what the key stands for goes up");
	ENGINE_CHECK(r.isDown(RSHIFT) && !r.logged(OUTSIDE),
				 "the other right Shift stays down");
}


///
void releaseTheOsThrewAway()
{
	{
		Rig r;
		r.type(LWIN, true);
		r.m_input.discardInput(true);
		r.type(LWIN, false);
		ENGINE_CHECK(r.isDown(LWIN), "the release is lost");
		r.m_input.discardInput(false);
		takeLog(&r.m_log);
		ENGINE_CHECK(r.type(A, true) ==
					 (Sent{ "key 1d down", "key 1d up", "key E0-5b up",
							"key 1e down" }),
					 "it is made up for before the next key");
		ENGINE_CHECK(r.logged(RESENT), "and the log tells");
		ENGINE_CHECK(r.type(A, false) == Sent{ "key 1e up" }, "once");
	}
	{
		Rig r;
		r.type(LSHIFT, true);
		r.m_input.discardInput(true);
		r.type(LSHIFT, false);
		r.type(A, true);
		r.type(A, false);
		r.m_input.discardInput(false);
		ENGINE_CHECK(r.type(A, true) == (Sent{ "key 2a up", "key 1e down" }),
					 "it is tried until it gets through");
	}
	{
		Rig r;
		r.type(LSHIFT, true);
		r.m_input.discardInput(true);
		r.type(LSHIFT, false);
		r.m_input.discardInput(false);
		ENGINE_CHECK(r.type(LSHIFT, true) == Sent{ "key 2a down" },
					 "a key pressed again is not released");
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" } &&
					 r.isDown(LSHIFT), "not later either");
	}
}


/// a release that did arrive is done with, whoever presses the key next
void deliveredReleaseIsForgotten()
{
	Rig r;
	r.type(LCONTROL, true);
	r.type(LCONTROL, false);
	r.pressOutside(LCONTROL);	// another program holds it down, say
	ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" } &&
				 r.isDown(LCONTROL), "it stays down");
}


/** Away from the desktop the OS answers that nothing is down.  Such an answer
    must not pass for a release that arrived. */
void releaseThatCouldNotBeChecked()
{
	Rig r;
	r.type(LSHIFT, true);
	r.m_input.discardInput(true);
	r.m_input.hideKeys(true);
	r.type(LSHIFT, false);
	r.m_input.takeSent();
	r.m_input.discardInput(false);
	r.m_input.hideKeys(false);
	ENGINE_CHECK(r.isDown(LSHIFT), "the release is lost");
	ENGINE_CHECK(r.type(A, true) == (Sent{ "key 2a up", "key 1e down" }),
				 "it is made up for once the OS can be asked");
}



/// the key is kept from everyone, so the log has to say that it came
void undefinedKeysAreLogged()
{
	Rig r;
	ENGINE_CHECK(r.type(ScanCode(0x77, 0), true).empty(), "it is not sent on");
	const std::wstring log = takeLog(&r.m_log);
	ENGINE_CHECK(logHas(log, L"IN 0x77"), "its scan code is in the log");
	ENGINE_CHECK(logHas(log, L"* undefined key"), "and what became of it");

	r.type(ScanCode(0x22a, 0), false);
	ENGINE_CHECK(r.logged(L"* made up by Windows"),
				 "one that Windows made up is told apart");
}


/** A Shift is pressed and released to keep the release of a lone Alt from
    opening a menu.  One that is in use has to stay down. */
void dummyShiftLeavesAShiftInUseAlone()
{
	for (const ScanCode &shift : { LSHIFT, BACKSLASH }) {
		Rig r;
		ModifiedKey from(r.key(L"A")), to(r.key(L"Home"));
		from.m_modifier.press(Modifier::Type_Shift);
		from.m_modifier.press(Modifier::Type_Alt);
		to.m_modifier.press(Modifier::Type_Shift);
		to.m_modifier.press(Modifier::Type_Control);
		for (int i = Modifier::Type_NumLock; i != Modifier::Type_end; ++ i)
			from.m_modifier.dontcare(static_cast<Modifier::Type>(i));
		const_cast<Keymap *>(EngineTestAccess::currentKeymap(&r.m_engine))
		->addAssignment(from, r.m_setting->m_keySeqs.add(
							KeySeq(L"").add(ActionKey(to))));

		const ScanCode out = (shift == BACKSLASH) ? RSHIFT : LSHIFT;
		const std::string name = (shift == BACKSLASH) ? "key 36" : "key 2a";
		r.type(shift, true);
		r.type(LALT, true);
		ENGINE_CHECK(r.type(A, true) ==
					 (Sent{ name + " down", "key 38 up", "key 1d down",
							"key E0-47 down" }),
					 "S-A-A goes out as S-C-Home");
		ENGINE_CHECK(r.isDown(out), "with the Shift down all the time");
	}
}


/** The marks of the keys held down go over to a new Setting.  Those of a key
    it does not have are lost, which used to leave the count of them too high
    for good - and with it resetModifiersIfIdle() out of action. */
void reloadWithoutTheKeyThatIsHeld()
{
	Rig r, other;
	r.type(BACKSLASH, true);
	ENGINE_CHECK(r.isDown(RSHIFT), "the right Shift is down for BackSlash");
	EngineTestAccess::applySetting(&r.m_engine, makeGlobalSetting());
	ENGINE_CHECK(r.m_input.takeSent() == Sent{ "key 36 up" },
				 "what the new setting does not have is released");
	EngineTestAccess::makeGlobalCurrent(&r.m_engine);
	r.type(BACKSLASH, false);

	EngineTestAccess::applySetting(&r.m_engine, other.m_setting);
	EngineTestAccess::makeGlobalCurrent(&r.m_engine);
	r.type(A, true);
	takeLog(&r.m_log);
	r.type(A, false);
	ENGINE_CHECK(r.logged(L"No key is pressed"), "the count is back at zero");
}


/// and those of a key it does have stay
void reloadWithTheKeyThatIsHeld()
{
	Rig r, other;
	r.type(BACKSLASH, true);
	EngineTestAccess::applySetting(&r.m_engine, other.m_setting);
	EngineTestAccess::makeGlobalCurrent(&r.m_engine);
	ENGINE_CHECK(r.m_input.takeSent().empty() && r.isDown(RSHIFT),
				 "the key stays down");
	takeLog(&r.m_log);
	ENGINE_CHECK(r.type(BACKSLASH, false) == Sent{ "key 36 up" },
				 "until it is released");
	ENGINE_CHECK(r.logged(L"No key is pressed"), "which ends it all");
}



/** The window in front may have another keyboard layout than the engine thread,
    and the OS then has the key down as another virtual key than its scan code
    suggests.  The hook is told which. */
void theOsIsAskedForTheRightVirtualKey()
{
	Rig r;
	r.m_input.setVKeyState(VK_OEM_7, KeyState::Down);
	r.type(A, true, VK_OEM_7);
	r.m_input.setKeyState(A, KeyState::Up);		// what the scan code suggests
	ENGINE_CHECK(r.type(A, true, VK_OEM_7) == Sent{ "key 1e down" },
				 "a repeat is no more than that");
	ENGINE_CHECK(!r.logged(L"drop stale key"), "the key is not taken for up");

	// a new setting has to know about it as well
	Rig other;
	EngineTestAccess::applySetting(&r.m_engine, other.m_setting);
	EngineTestAccess::makeGlobalCurrent(&r.m_engine);
	r.m_input.setKeyState(A, KeyState::Up);
	ENGINE_CHECK(r.type(A, true, VK_OEM_7) == Sent{ "key 1e down" },
				 "nor is it after a reload");

	r.m_input.setVKeyState(VK_OEM_7, KeyState::Up);
	r.type(LSHIFT, true);
	ENGINE_CHECK(r.logged(L"drop stale key"), "it is dropped once it is up");
}


/// a release is checked against the virtual key it came with
void pressedOutsideAsAnotherVirtualKey()
{
	Rig r;
	r.m_input.setVKeyState(VK_OEM_7, KeyState::Down);
	ENGINE_CHECK(r.type(A, false, VK_OEM_7) == Sent{ "key 1e up" },
				 "the release is sent on");
	ENGINE_CHECK(r.logged(OUTSIDE), "and the log tells");
}


///
void keypadKeysHaveTwoVirtualKeys()
{
	const std::pair<USHORT, BYTE> keys[] = {
		{ 0x46, 0 }, { 0x47, VK_NUMPAD7 }, { 0x48, VK_NUMPAD8 },
		{ 0x49, VK_NUMPAD9 }, { 0x4a, 0 }, { 0x4b, VK_NUMPAD4 },
		{ 0x4c, VK_NUMPAD5 }, { 0x4d, VK_NUMPAD6 }, { 0x4e, 0 },
		{ 0x4f, VK_NUMPAD1 }, { 0x50, VK_NUMPAD2 }, { 0x51, VK_NUMPAD3 },
		{ 0x52, VK_NUMPAD0 }, { 0x53, VK_DECIMAL }, { 0x54, 0 },
	};
	for (const auto &k : keys) {
		ENGINE_CHECK(OsInput::keypadVKey(ScanCode(k.first, 0)) == k.second,
					 "a key of the keypad");
		ENGINE_CHECK(!OsInput::keypadVKey(ScanCode(k.first, ScanCode::E0)),
					 "its extended twin is another key");
	}
}



/** The hook reports Pause by the second of its two codes, the one NumLock has
    as well, and the OS takes that one for NumLock when it is sent. */
void pauseIsNotNumLock()
{
	{
		Rig r;
		Key pause;
		pause.addName(L"Pause");
		pause.addScanCode(ScanCode(0x1d, ScanCode::E1));
		pause.addScanCode(NUMLOCK);
		r.m_setting->m_keyboard.addKey(pause);
		takeLog(&r.m_log);
		ENGINE_CHECK(r.type(NUMLOCK, true, VK_PAUSE) == Sent{ "vkey 13 down" },
					 "Pause goes out as itself");
		ENGINE_CHECK(r.logged(L"Pause (E1-0x1d 0x45)"), "and is logged so");
		ENGINE_CHECK(r.type(NUMLOCK, false, VK_PAUSE) == Sent{ "vkey 13 up" },
					 "its release too");
		ENGINE_CHECK(r.type(NUMLOCK, true, VK_NUMLOCK) == Sent{ "key 45 down" },
					 "NumLock is another key");
		ENGINE_CHECK(r.type(NUMLOCK, false, VK_NUMLOCK) == Sent{ "key 45 up" },
					 "from start to end");
	}
	{
		Rig r;
		ENGINE_CHECK(r.type(NUMLOCK, true, VK_PAUSE).empty(),
					 "without a definition it is not taken for NumLock");
		ENGINE_CHECK(r.logged(L"IN E1-0x1d 0x45"), "and the log tells");
	}
	{
		Rig r;
		r.m_engine.enable(false);
		ENGINE_CHECK(r.type(NUMLOCK, true, VK_PAUSE) == Sent{ "vkey 13 down" },
					 "nor while the engine only passes keys on");
	}
}


/** A key released in front of a more privileged window stays pressed for the
    engine.  Most of them the OS cannot be asked about either, so all of those
    are taken for released on the way back. */
void keysReleasedInAnElevatedWindow()
{
	{
		// one that goes out as another key
		Rig r;
		r.type(BACKSLASH, true);
		ENGINE_CHECK(r.visitElevatedWindow() == Sent{ "key 36 up" },
					 "what BackSlash stands for goes up");
		takeLog(&r.m_log);
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next key is a plain one");
		ENGINE_CHECK(!r.isDown(RSHIFT), "no Shift is left");
		r.type(A, false);
		ENGINE_CHECK(r.logged(L"No key is pressed"), "nor counted");
	}
	{
		// a modifier the engine keeps up on Win32 for the moment
		Rig r;
		r.assignHome(Modifier::Type_Control);
		r.type(LCONTROL, true);
		ENGINE_CHECK(r.type(A, true) ==
					 (Sent{ "key 1d up", "key E0-47 down" }),
					 "C-A goes out as Home");
		r.type(A, false);
		r.visitElevatedWindow();
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next A is a plain one");
	}
	{
		// a modifier without any output
		Rig r;
		Keymap *global = const_cast<Keymap *>(
							 EngineTestAccess::currentKeymap(&r.m_engine));
		global->addModifier(Modifier::Type_Mod0, Keymap::AO_add,
							Keymap::AM_true, r.key(L"Zenkaku"));
		r.m_setting->m_keymaps.adjustModifier(r.m_setting->m_keyboard);
		r.assignHome(Modifier::Type_Mod0);
		r.type(ZENKAKU, true);
		ENGINE_CHECK(r.type(A, true) == Sent{ "key E0-47 down" },
					 "M0-A goes out as Home");
		r.type(A, false);
		r.visitElevatedWindow();
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next A is a plain one");
	}
}


///
void keysThatStayPressed()
{
	{
		Rig r;
		r.type(LSHIFT, true);
		ENGINE_CHECK(r.visitElevatedWindow().empty() && r.isDown(LSHIFT),
					 "a key the OS says is down stays down");
		ENGINE_CHECK(r.type(LSHIFT, false) == Sent{ "key 2a up" },
					 "until it is released");
	}
	{
		Rig r;
		r.type(BACKSLASH, true);
		ENGINE_CHECK(r.bringUp(ORDINARY_WINDOW).empty() &&
					 r.bringUp(ORDINARY_WINDOW).empty() && r.isDown(RSHIFT),
					 "going from one ordinary window to another is nothing");
		ENGINE_CHECK(r.bringUp(FakeOsInput::elevatedWindow()).empty(),
					 "nothing can be done in front of the elevated one");
	}
}


/** The UAC prompt has a desktop of its own, where the OS answers that no key is
    down and nothing gets through. */
void keysReleasedOnAnotherDesktop()
{
	{
		// straight back to an ordinary window
		Rig r;
		r.type(BACKSLASH, true);
		ENGINE_CHECK(r.switchDesktop(NULL).empty(),
					 "nothing can be done over there");
		ENGINE_CHECK(r.switchDesktop(ORDINARY_WINDOW) == Sent{ "key 36 up" },
					 "what BackSlash stands for goes up on the way back");
		ENGINE_CHECK(r.bringUp(ORDINARY_WINDOW).empty(), "once");
		takeLog(&r.m_log);
		r.type(A, true);
		r.type(A, false);
		ENGINE_CHECK(r.logged(L"No key is pressed"), "it is not counted");
	}
	{
		// no window is in the foreground yet when the desktop is back
		Rig r;
		r.type(BACKSLASH, true);
		r.switchDesktop(NULL);
		ENGINE_CHECK(r.switchDesktop(NULL).empty(), "too early");
		ENGINE_CHECK(r.bringUp(ORDINARY_WINDOW) == Sent{ "key 36 up" },
					 "the window that comes up will do");
	}
	{
		// an elevated window is behind the prompt, or comes of it
		Rig r;
		r.type(BACKSLASH, true);
		r.switchDesktop(NULL);
		ENGINE_CHECK(r.switchDesktop(FakeOsInput::elevatedWindow()).empty(),
					 "still out of reach");
		ENGINE_CHECK(r.bringUp(ORDINARY_WINDOW) == Sent{ "key 36 up" },
					 "until an ordinary one comes up");
	}
	{
		// the prompt was gone before anybody was told of it
		Rig r;
		r.type(BACKSLASH, true);
		ENGINE_CHECK(r.switchDesktop(ORDINARY_WINDOW) == Sent{ "key 36 up" },
					 "a switch that is over counts too");
	}
	{
		Rig r;
		r.type(LSHIFT, true);
		r.switchDesktop(NULL);
		ENGINE_CHECK(r.switchDesktop(ORDINARY_WINDOW).empty() &&
					 r.isDown(LSHIFT), "a key the OS says is down stays down");
	}
}


/** While the engine is disabled the keys go past it, their releases too.  What
    it pressed itself has nobody else to release it. */
void disablingLetsGoOfTheKeys()
{
	{
		Rig r;
		r.type(BACKSLASH, true);
		ENGINE_CHECK(r.enable(false) == Sent{ "key 36 up" },
					 "what BackSlash stands for goes up");
		ENGINE_CHECK(r.enable(true).empty(), "enabling sends nothing");
		takeLog(&r.m_log);
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "the next key is a plain one");
		r.type(A, false);
		ENGINE_CHECK(r.logged(L"No key is pressed"), "the count is back at zero");
	}
	{
		// held down and passed on as itself: its own release will do
		Rig r;
		r.type(LSHIFT, true);
		ENGINE_CHECK(r.enable(false).empty() && r.isDown(LSHIFT),
					 "a key that is held stays down");
		r.m_input.setKeyState(LSHIFT, KeyState::Up);
		r.enable(true);
		ENGINE_CHECK(r.type(A, true) == Sent{ "key 1e down" },
					 "and is not pressed again later");
	}
	{
		// one whose release never came, for whatever reason
		Rig r;
		r.type(CAPS, true);
		r.type(A, true);
		r.type(A, false);
		r.enable(false);
		r.enable(true);
		ENGINE_CHECK(!r.isDown(LCONTROL) &&
					 r.type(A, true) == Sent{ "key 1e down" },
					 "disabling is a way out of a stuck key");
	}
}


} // namespace


void runStuckKeyTests()
{
	nothingExtraInOrdinaryUse();
	releaseOfAKeyPressedOutside();
	menusStayClosed();
	repeatOfAKeyPressedOutside();
	madeUpKeysAreIgnored();
	shiftPressedByWindows();
	nlsKeysAreLeftAlone();
	keysInUseAreLeftAlone();
	releaseTheOsThrewAway();
	deliveredReleaseIsForgotten();
	releaseThatCouldNotBeChecked();
	undefinedKeysAreLogged();
	dummyShiftLeavesAShiftInUseAlone();
	reloadWithoutTheKeyThatIsHeld();
	reloadWithTheKeyThatIsHeld();
	theOsIsAskedForTheRightVirtualKey();
	pressedOutsideAsAnotherVirtualKey();
	keypadKeysHaveTwoVirtualKeys();
	pauseIsNotNumLock();
	keysReleasedInAnElevatedWindow();
	keysThatStayPressed();
	keysReleasedOnAnotherDesktop();
	disablingLetsGoOfTheKeys();
}
