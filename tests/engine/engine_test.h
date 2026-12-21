//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// engine_test.h
//
// Minimal checking for the engine-side unit tests (nyamy-engine-tests.vcxproj).
//
// These drive Engine's own entry points rather than going in through
// checkFocusWindow(): that one starts from GetForegroundWindow(), which a test
// cannot choose, and reaches seven more window queries from there.  What is
// left is free of Win32 state and is where the behaviour being checked lives.
// EngineTestAccess is the friend that opens the door; see engine.h.


#ifndef _ENGINE_TEST_H
#  define _ENGINE_TEST_H

#  include "engine.h"
#  include "fake_os_input.h"
#  include "setting.h"
#  include <cstdio>
#  include <memory>
#  include <string>


/// failures so far, across every test file
extern int g_engineTestFailures;

/// report a failure with its source location
void engineTestFail(const char *i_file, int i_line, const char *i_what);

/// record that a check was made, whether or not it passed
void engineTestCounted();

/// how many checks have run
int engineTestCount();

///
#  define ENGINE_CHECK(cond, what)					\
	do {								\
		engineTestCounted();					\
		if (!(cond))						\
			engineTestFail(__FILE__, __LINE__, (what));	\
	} while (0)


/// A Setting with one keymap that matches every window, the way the loader
/// opens a definition block.
std::shared_ptr<Setting> makeGlobalSetting();

/// A Setting whose only keymap matches no window at all, so that searching for
/// the global focus comes back empty.
std::shared_ptr<Setting> makeUnmatchableSetting();

/// everything written to the log since the last call
std::wstring takeLog(womsgstream *io_log);

///
bool logHas(const std::wstring &i_log, const wchar_t *i_text);


/** Reach into Engine.  Declared a friend by engine.h, which is what makes the
    members below legal; it changes nothing about what is generated for the
    shipped build. */
class EngineTestAccess
{
public:
	using StickyNotice = Engine::StickyNotice;

	/// activate a Setting, as the engine thread does at an event boundary
	static void applySetting(Engine *io_engine, std::shared_ptr<Setting> i_setting) {
		io_engine->applySetting(std::move(i_setting));
	}

	/// fill the keymaps of a registered thread if it has none
	static bool ensureKeymaps(Engine *io_engine, DWORD i_threadId,
							  const std::shared_ptr<Setting> &i_setting) {
		Engine::FocusOfThread *fot = findFocus(io_engine, i_threadId);
		return fot ? io_engine->ensureKeymaps(fot, i_setting) : false;
	}

	///
	static bool canRunAdHocKeySeq(Engine *io_engine, const AdHocKeySeq &i_item,
								  const std::shared_ptr<Setting> &i_setting,
								  const wchar_t **o_reason) {
		return io_engine->canRunAdHocKeySeq(i_item, i_setting, o_reason);
	}

	///
	static void reportSticky(Engine *io_engine, StickyNotice *io_notice,
							 bool i_isActive, LogLevel i_level,
							 const wchar_t *i_message,
							 bool i_doesReportRecovery = true) {
		io_engine->reportSticky(io_notice, i_isActive, i_level, i_message,
								i_doesReportRecovery);
	}

	/// how many keymaps a registered thread has; 0 when it is not registered
	static size_t keymapCount(Engine *io_engine, DWORD i_threadId) {
		Engine::FocusOfThread *fot = findFocus(io_engine, i_threadId);
		return fot ? fot->m_keymaps.size() : 0;
	}

	///
	static size_t focusThreadCount(Engine *io_engine) {
		return io_engine->m_focusOfThreads.size();
	}

	///
	static size_t globalKeymapCount(Engine *io_engine) {
		return io_engine->m_globalFocus.m_keymaps.size();
	}

	///
	static const Keymap *currentKeymap(Engine *io_engine) {
		return const_cast<const Keymap *>(io_engine->m_currentKeymap);
	}

	///
	static bool hasCurrentFocus(Engine *io_engine) {
		return io_engine->m_currentFocusOfThread != NULL;
	}

	/// Make a registered thread the current focus, as checkFocusWindow() would
	/// on the next event.
	static void makeCurrent(Engine *io_engine, DWORD i_threadId) {
		Engine::FocusOfThread *fot = findFocus(io_engine, i_threadId);
		io_engine->m_currentFocusOfThread = fot;
		io_engine->m_currentKeymap =
			(fot && !fot->m_keymaps.empty()) ? fot->m_keymaps.front() : NULL;
	}

	/// Put a registered thread back into the state this issue is about: known
	/// to the engine, but without a keymap to its name.
	static void clearKeymaps(Engine *io_engine, DWORD i_threadId) {
		if (Engine::FocusOfThread *fot = findFocus(io_engine, i_threadId))
			fot->m_keymaps.clear();
	}

	/// the log line of a physical key event, which opens its block
	static void outputInputToLog(Engine *io_engine, const Key *i_key,
								 const ModifiedKey &i_mkey, LogLevel i_level,
								 bool i_isModifier = false) {
		io_engine->outputInputToLog(i_key, i_mkey, i_level, i_isModifier);
	}

	/// what the end of a round of keyboardHandler() does to that block
	static void closeInputBlock(Engine *io_engine) {
		io_engine->m_inputLogBlock.close();
	}

	/// the lock every access to the input queue is made under
	static HANDLE queueMutex(Engine *io_engine) {
		return io_engine->m_queueMutex;
	}

	/// the event that wakes the engine thread for the input queue
	static HANDLE readEvent(Engine *io_engine) {
		return io_engine->m_readEvent;
	}

	///
	static void outputToLog(Engine *io_engine, const Key *i_key,
							const ModifiedKey &i_mkey, LogLevel i_level,
							const wchar_t *i_mark,
							const wchar_t *i_note = NULL) {
		io_engine->outputToLog(i_key, i_mkey, i_level, i_mark, i_note);
	}

	///
	static void logNote(Engine *io_engine, LogLevel i_level,
						const wchar_t *i_text) {
		io_engine->logNote(i_level, i_text);
	}

	///
	static void describeBindings(Engine *io_engine) {
		io_engine->describeBindings();
	}

	/// &Wait, run the way a key sequence runs it: with the engine lock held once
	static void funcWait(Engine *io_engine, int i_milliSecond) {
		Engine::Lock lock(io_engine);
		FunctionParam param{};
		param.m_isPressed = true;
		io_engine->funcWait(&param, i_milliSecond);
	}

	/** Process a key from i_start on, as a key event does once its keymap is
	    known.  i_keymaps stands for the keymaps the focused window matched,
	    which &KeymapWindow and &OtherWindowClass walk. */
	static void generateKeyboardEvents(Engine *io_engine,
									   const ModifiedKey &i_mkey,
									   const Keymap *i_start,
									   const Keymaps::KeymapPtrList &i_keymaps) {
		io_engine->m_globalFocus.m_keymaps = i_keymaps;
		io_engine->m_currentFocusOfThread = &io_engine->m_globalFocus;
		Engine::Current c;
		c.m_keymap = i_start;
		c.m_mkey = i_mkey;
		c.m_i = io_engine->m_globalFocus.m_keymaps.begin();
		io_engine->generateKeyboardEvents(c);
	}

	/// &KeymapPrevPrefix(i_previous), i_history being the prefix keymaps of
	/// the key sequence so far, oldest first
	static void funcKeymapPrevPrefix(Engine *io_engine,
									 const ModifiedKey &i_mkey,
									 const Keymaps::KeymapPtrList &i_history,
									 int i_previous) {
		io_engine->m_keymapPrefixHistory = i_history;
		io_engine->m_currentFocusOfThread = &io_engine->m_globalFocus;
		FunctionParam param{};
		param.m_isPressed = true;
		param.m_c.m_keymap = NULL;
		param.m_c.m_mkey = i_mkey;
		io_engine->funcKeymapPrevPrefix(&param, i_previous);
	}

	/// send one input event on to the OS
	static void injectInput(Engine *io_engine, USHORT i_makeCode,
							USHORT i_flags) {
		KEYBOARD_INPUT_DATA kid = { 0, i_makeCode, i_flags, 0, 0 };
		io_engine->injectInput(&kid);
	}

	/// the state the mouse hook leaves behind once a drag is recognized
	static void setDragging(Engine *io_engine, const POINT &i_from) {
		io_engine->m_dragging = true;
		io_engine->m_msllHookCurrent.pt = i_from;
	}

	/// the bookkeeping of a key that is held down and was echoed to the OS
	static void holdKey(Engine *io_engine, Key *io_key) {
		io_key->m_isPressed = true;
		++ io_engine->m_currentKeyPressCount;
		io_engine->generateKeyEvent(io_key, true, false);
	}

	/// the global keymaps of the active Setting become the current ones
	static void makeGlobalCurrent(Engine *io_engine) {
		io_engine->m_currentFocusOfThread = &io_engine->m_globalFocus;
		io_engine->m_currentKeymap =
			io_engine->m_globalFocus.m_keymaps.front();
	}

	/// one key event, as the engine thread takes it off the queue
	static void handleKeyInput(Engine *io_engine, USHORT i_makeCode,
							   USHORT i_flags, BYTE i_vkey = 0) {
		Engine::Lock lock(io_engine);
		KEYBOARD_INPUT_DATA kid = { 0, i_makeCode, i_flags, i_vkey, 0 };
		io_engine->handleKeyInput(&kid);
		io_engine->m_inputLogBlock.close();
	}

	/// how many events are waiting; call with the queue locked
	static size_t queuedCount(Engine *io_engine) {
		return io_engine->m_inputQueue->size();
	}

	/// the virtual key of the key event queued last; call with the queue
	/// locked and not empty
	static USHORT lastQueuedVKey(Engine *io_engine) {
		return std::get<KEYBOARD_INPUT_DATA>(
				   io_engine->m_inputQueue->back()).Reserved;
	}

	/// one event, as Windows hands it to the low level keyboard hook
	static void hookKey(Engine *io_engine, DWORD i_vkey, DWORD i_scanCode,
						DWORD i_flags, DWORD i_time = 0) {
		KBDLLHOOKSTRUCT kid = { i_vkey, i_scanCode, i_flags, i_time, 0 };
		io_engine->keyboardDetour(&kid);
	}

	///
	static void resyncKeyStates(Engine *io_engine, bool i_force) {
		io_engine->resyncKeyStates(i_force);
	}

	/// what the engine thread does about the requests of other threads
	static void handleRequests(Engine *io_engine) {
		io_engine->handleRequests();
	}

	///
	static void funcVK(Engine *io_engine, VKey i_vkey, bool i_isPressed) {
		FunctionParam param{};
		param.m_isPressed = i_isPressed;
		io_engine->funcVK(&param, i_vkey);
	}

	///
	static void funcMouseWheel(Engine *io_engine, int i_delta,
							   bool i_isPressed) {
		FunctionParam param{};
		param.m_isPressed = i_isPressed;
		io_engine->funcMouseWheel(&param, i_delta);
	}

	///
	static void funcMouseMove(Engine *io_engine, int i_dx, int i_dy,
							  bool i_isPressed) {
		FunctionParam param{};
		param.m_isPressed = i_isPressed;
		io_engine->funcMouseMove(&param, i_dx, i_dy);
	}

private:
	static Engine::FocusOfThread *findFocus(Engine *io_engine, DWORD i_threadId) {
		Engine::FocusOfThreads::iterator i =
			io_engine->m_focusOfThreads.find(i_threadId);
		return (i == io_engine->m_focusOfThreads.end()) ? NULL : &(*i).second;
	}
};


// one per test file
void runSettingActivationTests();
void runAdHocKeySeqTests();
void runStickyNoticeTests();
void runLogFormatTests();
void runInputQueueTests();
void runOsInputTests();
void runStuckKeyTests();


#endif // !_ENGINE_TEST_H
