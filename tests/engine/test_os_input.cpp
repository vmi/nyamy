//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// test_os_input.cpp
//
// What the engine asks of OsInput: which call each input event turns into, and
// what becomes of a pressed mark for each answer about the key state.


#include "engine_test.h"
#include "function.h"
#include "windowstool.h"


namespace
{


using KeyState = OsInput::KeyState;
using Sent = std::vector<std::string>;

const USHORT BREAK = KEYBOARD_INPUT_DATA::BREAK;
const USHORT E0 = KEYBOARD_INPUT_DATA::E0;
const USHORT E1 = KEYBOARD_INPUT_DATA::E1;


/// an engine whose OS is a fake one
class Rig
{
public:
	womsgstream m_log;
	FakeOsInput m_input;
	Engine m_engine;

	///
	Rig() : m_log(WM_APP), m_engine(m_log, m_input) { }

	/// what comes out when this event is injected
	Sent inject(USHORT i_makeCode, USHORT i_flags) {
		EngineTestAccess::injectInput(&m_engine, i_makeCode, i_flags);
		return m_input.takeSent();
	}
};


///
void keysGoOutAsScanCodes()
{
	Rig r;
	ENGINE_CHECK(r.inject(0x1e, 0) == Sent{ "key 1e down" }, "a key press");
	ENGINE_CHECK(r.inject(0x1e, BREAK) == Sent{ "key 1e up" },
				 "a key release");
	ENGINE_CHECK(r.inject(0x5b, E0) == Sent{ "key E0-5b down" },
				 "an extended key press");
	ENGINE_CHECK(r.inject(0x5b, E0 | BREAK) == Sent{ "key E0-5b up" },
				 "an extended key release");
}


///
void mouseCodesGoOutAsButtonsAndWheel()
{
	static const struct {
		USHORT m_makeCode;
		const char *m_name;
	} buttons[] = {
		{ 1, "left" }, { 2, "right" }, { 3, "middle" }, { 6, "x1" },
		{ 7, "x2" },
	};
	static const struct {
		USHORT m_makeCode;
		const char *m_sent;
	} wheels[] = {
		{ 4, "wheel v 120" }, { 5, "wheel v -120" },
		{ 8, "wheel h 120" }, { 9, "wheel h -120" },
	};

	Rig r;
	for (const auto &b : buttons) {
		const std::string name = std::string("button ") + b.m_name;
		ENGINE_CHECK(r.inject(b.m_makeCode, E1) == Sent{ name + " down" },
					 "a button press");
		ENGINE_CHECK(r.inject(b.m_makeCode, E1 | BREAK) ==
					 Sent{ name + " up" }, "a button release");
	}
	for (const auto &w : wheels) {
		ENGINE_CHECK(r.inject(w.m_makeCode, E1) == Sent{ w.m_sent },
					 "a wheel notch");
		ENGINE_CHECK(r.inject(w.m_makeCode, E1 | BREAK).empty(),
					 "the release of a wheel notch is not sent");
	}
	ENGINE_CHECK(r.inject(0, E1).empty() && r.inject(0, E1 | BREAK).empty(),
				 "the drag pseudo key is not sent");
}


/// a button pressed during a drag goes down where the drag began
void dragStartsWhereTheButtonWentDown()
{
	Rig r;
	EngineTestAccess::setDragging(&r.m_engine, POINT{ -30, 40 });
	ENGINE_CHECK(r.inject(1, E1) == Sent{ "button left down from -30,40" },
				 "the press names the start of the drag");
	ENGINE_CHECK(r.inject(1, E1 | BREAK) == Sent{ "button left up" },
				 "the release does not");
}


///
void functionsReachTheOs()
{
	Rig r;
	const VKey both = static_cast<VKey>(VKey_pressed | VKey_released);
	auto vk = [&r](int i_vkey, bool i_isPressed) {
		EngineTestAccess::funcVK(&r.m_engine, static_cast<VKey>(i_vkey),
								 i_isPressed);
		return r.m_input.takeSent();
	};
	ENGINE_CHECK(vk('A' | both, true) == Sent{ "vkey 41 down" },
				 "&VK presses");
	ENGINE_CHECK(vk('A' | both, false) == Sent{ "vkey 41 up" },
				 "&VK releases");
	ENGINE_CHECK(vk('A' | VKey_pressed, false).empty(),
				 "&VK(D-) does nothing on release");
	ENGINE_CHECK(vk('A' | VKey_released, true).empty(),
				 "&VK(U-) does nothing on press");
	ENGINE_CHECK(vk(VK_RCONTROL | VKey_extended | both, true) ==
				 Sent{ "vkey E-a3 down" }, "&VK(E-) is extended");
	// not as a button: that would bring a console to the foreground
	ENGINE_CHECK(vk(VK_LBUTTON | both, true) == Sent{ "vkey 1 down" },
				 "&VK presses a mouse button as a virtual key");

	EngineTestAccess::funcMouseWheel(&r.m_engine, -7, true);
	ENGINE_CHECK(r.m_input.takeSent() == Sent{ "wheel v -7" },
				 "&MouseWheel hands its amount on as it is");
	EngineTestAccess::funcMouseWheel(&r.m_engine, -7, false);
	ENGINE_CHECK(r.m_input.takeSent().empty(), "&MouseWheel acts on press");

	const POINT from = { 100, 50 };
	const UINT dpi = dpiForPoint(from);
	r.m_input.setCursorPos(from);
	EngineTestAccess::funcMouseMove(&r.m_engine, 16, -8, true);
	ENGINE_CHECK(r.m_input.takeSent() ==
				 Sent{ "cursor " + std::to_string(100 + scaleFromLogical(16, dpi))
					   + "," + std::to_string(50 + scaleFromLogical(-8, dpi)) },
				 "&MouseMove moves from where the cursor is");
}


/// one key held down, as far as the engine knows, and the resync that follows
class HeldKey
{
public:
	Rig m_rig;
	std::shared_ptr<Setting> m_setting;
	Key *m_key;

	///
	explicit HeldKey(const ScanCode &i_scanCode)
			: m_setting(makeGlobalSetting()) {
		// not Key(name): that one is for events and brings a scan code along
		Key key;
		key.addName(L"Held");
		key.addScanCode(i_scanCode);
		m_setting->m_keyboard.addKey(key);
		EngineTestAccess::applySetting(&m_rig.m_engine, m_setting);
		m_key = m_setting->m_keyboard.searchKey(wstringi(L"Held"));
		EngineTestAccess::holdKey(&m_rig.m_engine, m_key);
		m_rig.m_input.takeSent();
	}

	/// whether the engine still takes the key to be held
	bool survives(bool i_force) {
		EngineTestAccess::resyncKeyStates(&m_rig.m_engine, i_force);
		return m_key->m_isPressed;
	}
};


///
void resyncFollowsTheKeyState()
{
	const ScanCode a(0x1e, 0);
	{
		HeldKey h(a);
		h.m_rig.m_input.setKeyState(a, KeyState::Down);
		ENGINE_CHECK(h.survives(false) && h.survives(true),
					 "a key the OS holds down stays, even when forced");
		ENGINE_CHECK(h.m_rig.m_input.takeSent().empty(), "nothing is sent");
	}
	{
		HeldKey h(a);
		h.m_rig.m_input.setKeyState(a, KeyState::Up);
		ENGINE_CHECK(!h.survives(false), "a key the OS has up is dropped");
		ENGINE_CHECK(h.m_rig.m_input.takeSent() == Sent{ "key 1e up" },
					 "and released, being the last one");
	}
	{
		HeldKey h(a);
		ENGINE_CHECK(h.survives(false),
					 "a key the OS cannot be asked about stays");
		ENGINE_CHECK(!h.survives(true), "unless forced");
	}
	{
		HeldKey h(a);
		h.m_rig.m_input.setKeyState(a, KeyState::Up);
		h.m_key->m_isPressedOnWin32 = false;
		ENGINE_CHECK(h.survives(false),
					 "a key that was not echoed cannot be verified");
	}
}


///
void resyncFollowsTheButtonState()
{
	const ScanCode left(1, E1);
	{
		HeldKey h(left);
		h.m_rig.m_input.setButtonState(MouseButton::Left, KeyState::Down);
		ENGINE_CHECK(h.survives(false), "a button held down stays");
	}
	{
		HeldKey h(left);
		h.m_rig.m_input.setButtonState(MouseButton::Left, KeyState::Up);
		ENGINE_CHECK(!h.survives(false), "a button that is up is dropped");
	}
	{
		// the drag pseudo key: neither a key nor a button to the OS
		HeldKey h(ScanCode(0, E1));
		h.m_rig.m_input.setKeyState(ScanCode(0, 0), KeyState::Up);
		ENGINE_CHECK(h.survives(false), "the drag pseudo key is not asked about");
	}
}


} // namespace


void runOsInputTests()
{
	keysGoOutAsScanCodes();
	mouseCodesGoOutAsButtonsAndWheel();
	dragStartsWhereTheButtonWentDown();
	functionsReachTheOs();
	resyncFollowsTheKeyState();
	resyncFollowsTheButtonState();
}
