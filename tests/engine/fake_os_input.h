//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// fake_os_input.h
//
// OsInput for the unit tests.  It writes down what the engine sends instead of
// sending it, so nothing a test does can reach the desktop, and it answers
// what the test tells it to when the engine asks what is held down.


#ifndef _FAKE_OS_INPUT_H
#  define _FAKE_OS_INPUT_H

#  include "os_input.h"
#  include <map>
#  include <mutex>
#  include <sstream>
#  include <string>
#  include <utility>
#  include <vector>


/** The calls are kept as text ("key 1e down", "wheel v -120"), which is what
    makes a failing comparison readable.  Locked, because the tests that run
    the real engine thread call in from it. */
class FakeOsInput : public OsInput
{
public:
	/// what the engine sent since the last call, oldest first
	std::vector<std::string> takeSent() {
		std::lock_guard<std::mutex> lock(m_mutex);
		return std::exchange(m_sent, {});
	}

	/// what keyState() answers; a key never mentioned here is Unknown
	void setKeyState(const ScanCode &i_scanCode, KeyState i_state) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_keyStates[keyOf(i_scanCode)] = i_state;
	}

	/// what buttonState() answers; Unknown until this is called
	void setButtonState(MouseButton i_button, KeyState i_state) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_buttonStates[i_button] = i_state;
	}

	/// what cursorPos() answers; moveCursor() changes it too
	void setCursorPos(const POINT &i_pt) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_cursor = i_pt;
	}

	bool sendKey(const ScanCode &i_scanCode, bool i_doPress) override {
		std::ostringstream s;
		s << "key " << (keyOf(i_scanCode).second ? "E0-" : "") << std::hex
		<< i_scanCode.m_scan << edge(i_doPress);
		return record(s.str());
	}

	bool sendVirtualKey(BYTE i_vkey, bool i_isExtended,
						bool i_doPress) override {
		std::ostringstream s;
		s << "vkey " << (i_isExtended ? "E-" : "") << std::hex
		<< static_cast<int>(i_vkey) << edge(i_doPress);
		return record(s.str());
	}

	bool sendButton(MouseButton i_button, bool i_doPress,
					const POINT *i_dragFrom) override {
		static const char *const names[] = { "left", "right", "middle",
											 "x1", "x2" };
		std::ostringstream s;
		s << "button " << names[static_cast<int>(i_button)]
		<< edge(i_doPress);
		if (i_dragFrom)
			s << " from " << i_dragFrom->x << "," << i_dragFrom->y;
		return record(s.str());
	}

	bool sendWheel(WheelAxis i_axis, int i_delta) override {
		std::ostringstream s;
		s << "wheel " << (i_axis == WheelAxis::Vertical ? "v " : "h ")
		<< i_delta;
		return record(s.str());
	}

	KeyState keyState(const ScanCode &i_scanCode) override {
		std::lock_guard<std::mutex> lock(m_mutex);
		auto i = m_keyStates.find(keyOf(i_scanCode));
		return (i == m_keyStates.end()) ? KeyState::Unknown : i->second;
	}

	KeyState buttonState(MouseButton i_button) override {
		std::lock_guard<std::mutex> lock(m_mutex);
		auto i = m_buttonStates.find(i_button);
		return (i == m_buttonStates.end()) ? KeyState::Unknown : i->second;
	}

	bool isInjectionBlocked() override {
		return false;
	}

	bool cursorPos(POINT *o_pt) override {
		std::lock_guard<std::mutex> lock(m_mutex);
		*o_pt = m_cursor;
		return true;
	}

	bool moveCursor(const POINT &i_pt) override {
		setCursorPos(i_pt);
		std::ostringstream s;
		s << "cursor " << i_pt.x << "," << i_pt.y;
		return record(s.str());
	}

private:
	/// scan code and whether it is extended
	using KeyId = std::pair<USHORT, bool>;

	static KeyId keyOf(const ScanCode &i_scanCode) {
		return KeyId(i_scanCode.m_scan, !!(i_scanCode.m_flags & ScanCode::E0));
	}

	static const char *edge(bool i_doPress) {
		return i_doPress ? " down" : " up";
	}

	bool record(std::string i_what) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_sent.push_back(std::move(i_what));
		return true;
	}

private:
	std::mutex m_mutex;				/// guards everything below
	std::vector<std::string> m_sent;		///
	std::map<KeyId, KeyState> m_keyStates;	///
	std::map<MouseButton, KeyState> m_buttonStates;	///
	POINT m_cursor = {};			///
};


#endif // !_FAKE_OS_INPUT_H
