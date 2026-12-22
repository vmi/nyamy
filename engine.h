//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// engine.h


#ifndef _ENGINE_H
#  define _ENGINE_H

#  include "multithread.h"
#  include "setting.h"
#  include "adhoc_keyseq.h"
#  include "msgstream.h"
#  include "hook.h"
#  include "os_input.h"
#  include <atomic>
#  include <deque>
#  include <functional>
#  include <memory>
#  include <set>
#  include <queue>
#  include <mutex>
#  include <variant>


enum {
	///
	WM_APP_engineNotify = WM_APP + 110,
};

/// An item in the Engine input queue: a raw keyboard event, an ad-hoc key
/// sequence, or a Setting to activate
using InputEvent = std::variant<KEYBOARD_INPUT_DATA, AdHocKeySeq,
                                std::shared_ptr<Setting> >;


///
enum EngineNotify {
	EngineNotify_shellExecute,			///
	EngineNotify_loadSetting,			///
	EngineNotify_showDlg,				///
	EngineNotify_helpMessage,			///
	EngineNotify_setForegroundWindow,		///
	EngineNotify_clearLog,			///
};


///
class Engine
{
private:
	enum {
		MAX_GENERATE_KEYBOARD_EVENTS_RECURSION_COUNT = 64, ///
		MAX_KEYMAP_PREFIX_HISTORY = 64, ///
	};

	using KeymapPtrList = Keymaps::KeymapPtrList;	///

	/// focus of a thread
	class FocusOfThread
	{
	public:
		DWORD m_threadId;				/// thread id
		HWND m_hwndFocus;				/** window that has focus on
                                                    the thread */
		wstringi m_className;			/// class name of hwndFocus
		wstringi m_titleName;			/// title name of hwndFocus
		bool m_isConsole;				/// is hwndFocus console ?
		KeymapPtrList m_keymaps;			/// keymaps

	public:
		///
		FocusOfThread() : m_threadId(0), m_hwndFocus(NULL), m_isConsole(false) { }
	};
	using FocusOfThreads = std::map<DWORD /*ThreadId*/, FocusOfThread>;	///

	using ThreadIds = std::list<DWORD /*ThreadId*/>;	///

	/** A condition that holds for a while and would otherwise be reported once
	    per key event.  The log is a fixed size ring, so a per-event message
	    throws away the lines that explain how the condition started - which is
	    exactly what is wanted when it is investigated.  Report the first
	    occurrence, count the rest, and report the total when it clears. */
	class StickyNotice
	{
	public:
		///
		StickyNotice() : m_isActive(false), m_suppressed(0) { }

		/// true when the caller should write the message now
		bool shouldReport() {
			if (m_isActive) {
				++ m_suppressed;
				return false;
			}
			m_isActive = true;
			m_suppressed = 0;
			return true;
		}

		/// End the condition.  Returns false when it was not active; otherwise
		/// *o_suppressed gets how many occurrences went unreported.
		bool clear(size_t *o_suppressed) {
			if (!m_isActive)
				return false;
			*o_suppressed = m_suppressed;
			m_isActive = false;
			m_suppressed = 0;
			return true;
		}

		///
		bool isActive() const {
			return m_isActive;
		}

	private:
		bool m_isActive;				/// has it been reported ?
		size_t m_suppressed;			/// occurrences since then
	};

	/// current status in generateKeyboardEvents
	class Current
	{
	public:
		const Keymap *m_keymap;			/// current keymap
		ModifiedKey m_mkey;		/// current processing key that user inputed
		/// index in currentFocusOfThread-&gt;keymaps
		Keymaps::KeymapPtrList::iterator m_i;
		/// non-null for ExecKeySeq: bypasses keymap lookup in generateKeyboardEvents
		const KeySeq *m_adhocKeySeq = nullptr;

	public:
		///
		bool isPressed() const {
			return m_mkey.m_modifier.isOn(Modifier::Type_Down);
		}
	};

	friend class FunctionParam;
	/** Unit tests drive applySetting() and the helpers around it directly:
	    the paths they cover start from a foreground window, which a test
	    cannot choose.  A friend declaration does not change what is generated
	    for the shipped build. */
	friend class EngineTestAccess;

	/// part of keySeq
	enum Part {
		Part_all,					///
		Part_up,					///
		Part_down,					///
	};

	///
	class EmacsEditKillLine
	{
		std::wstring m_buf;	/// previous kill-line contents

	public:
		bool m_doForceReset;	///

	private:
		///
		HGLOBAL makeNewKillLineBuf(const wchar_t *i_data, int *i_retval);

	public:
		///
		void reset() {
			m_buf.resize(0);
		}
		/** EmacsEditKillLineFunc.
		clear the contents of the clopboard
		at that time, confirm if it is the result of the previous kill-line
		*/
		void func();
		/// EmacsEditKillLinePred
		int pred();
	};

	/// window positon for &amp;WindowHMaximize, &amp;WindowVMaximize
	class WindowPosition
	{
	public:
		///
		enum Mode {
			Mode_normal,				///
			Mode_H,					///
			Mode_V,					///
			Mode_HV,					///
		};

	public:
		HWND m_hwnd;				///
		RECT m_rc;					///
		Mode m_mode;				///

	public:
		///
		WindowPosition(HWND i_hwnd, const RECT &i_rc, Mode i_mode)
				: m_hwnd(i_hwnd), m_rc(i_rc), m_mode(i_mode) { }
	};
	using WindowPositions = std::list<WindowPosition>;

	using WindowsWithAlpha = std::list<HWND>; /// windows for &amp;WindowSetAlpha

	enum InterruptThreadReason {
		InterruptThreadReason_Terminate,
		InterruptThreadReason_Pause,
		InterruptThreadReason_Resume,
	};

	///
	class InputHandler {
	public:
		using INSTALL_HOOK = int (*)(INPUT_DETOUR i_keyboardDetour, Engine *i_engine, bool i_install);

		static unsigned int WINAPI run(void *i_this);

		InputHandler(INSTALL_HOOK i_installHook, INPUT_DETOUR i_inputDetour);

		~InputHandler();

		void run();

		int start(Engine *i_engine);

		int stop();

		/// post WM_QUIT to the thread (non-blocking)
		void postQuit();
		/// return the thread handle
		HANDLE hThread() const { return m_hThread; }
		/// close and null the thread handle
		void closeThread();

	private:
		unsigned m_threadId;
		HANDLE m_hThread;
		HANDLE m_hEvent;
		INSTALL_HOOK m_installHook;
		INPUT_DETOUR m_inputDetour;
		Engine *m_engine;
	};

private:
	std::recursive_mutex m_mutex;			/// mutex
	/** Recursion depth of m_mutex, maintained by Lock.  ScopedUnlock asserts
	    on it, because a recursive hold would survive its unlock() and leave
	    the &Sync notification unable to reach the engine - a silent stall
	    that is otherwise invisible until it happens in the field. */
	int m_mutexDepth;

	/// scoped lock of m_mutex.  Use instead of std::lock_guard, which would
	/// not keep m_mutexDepth up to date
	class Lock
	{
	public:
		///
		explicit Lock(Engine *i_engine) : m_engine(i_engine) {
			m_engine->m_mutex.lock();
			++ m_engine->m_mutexDepth;
		}
		///
		~Lock() {
			-- m_engine->m_mutexDepth;
			m_engine->m_mutex.unlock();
		}
		Lock(const Lock &) = delete;		///
		Lock &operator=(const Lock &) = delete;	///
	private:
		Engine *m_engine;				///
	};

	/** Temporarily release m_mutex, re-acquiring it on scope exit - including
	    when the scope is left by an exception, which the raw unlock()/lock()
	    pair this replaces did not survive.  Only valid where the mutex is
	    held exactly once. */
	class ScopedUnlock
	{
	public:
		///
		explicit ScopedUnlock(Engine *i_engine) : m_engine(i_engine) {
			ASSERT( m_engine->m_mutexDepth == 1 );
			m_engine->m_mutexDepth = 0;
			m_engine->m_mutex.unlock();
		}
		///
		~ScopedUnlock() {
			m_engine->m_mutex.lock();
			m_engine->m_mutexDepth = 1;
		}
		ScopedUnlock(const ScopedUnlock &) = delete;	///
		ScopedUnlock &operator=(const ScopedUnlock &) = delete;	///
	private:
		Engine *m_engine;				///
	};

	// setting
	HWND m_hwndAssocWindow;			/** associated window (we post
                                                    message to it) */
	OsInput &m_osInput;				/// keyboard and mouse of the OS
	std::atomic<std::shared_ptr<Setting>> m_setting;  ///< current setting

	// engine thread state
	HANDLE m_threadHandle;
	unsigned m_threadId;
	std::unique_ptr<std::deque<InputEvent>> m_inputQueue;
	/// engine thread exit flag; guarded by m_queueMutex.  The queue itself
	/// outlives it, because its producers do (see signalStop).
	bool m_isStopping;
	/** Guards m_inputQueue and m_isStopping, and holds this together:
	    - every access to the queue, by the producers and by the engine thread
	      alike, is made under it
	    - whenever nobody holds it, a queue that is not empty has m_readEvent
	      signaled.  Producers push and set the event under it; the engine
	      thread resets the event under it, and only when the queue is empty.
	      unlocked() sets the event without it, which can only wake the engine
	      thread for nothing.
	    - its holders take nothing else while they hold it: the producers do
	      not touch m_mutex or the log, and the engine thread lets go of it
	      before it injects anything or takes m_mutex.  A hook kept waiting on
	      it is a key that may time out and get past this engine. */
	HANDLE m_queueMutex;
	/** The Pause key event whose second half the keyboard hook may get to see
	    as a NumLock: when it came and whether it was a release.  Only the
	    keyboard hook thread touches it. */
	struct PauseEvent {
		bool m_isPending;
		bool m_isRelease;
		DWORD m_time;
	} m_pauseEvent;
	MSLLHOOKSTRUCT m_msllHookCurrent;
	/** Mouse buttons the hook has seen pressed, as a bit per E1 scan code.
	    One flag for every button was not enough: releasing any button cleared
	    it, so letting go of the right button in the middle of a left drag left
	    the drag with nothing to end it. */
	unsigned m_buttonsPressed;
	bool m_dragging;
	/// E1 scan code of the button that owns the drag, 0 when there is none
	USHORT m_dragButton;
	/** Setting::m_dragThreshold scaled to the monitor the drag started on.

	    Resolved when the button goes down rather than per mouse move: the
	    comparison lives in a low level hook, which Windows unhooks if it dawdles,
	    and the monitor cannot change while the button is held anyway. */
	LONG m_dragThresholdPx;
	InputHandler m_keyboardHandler;
	InputHandler m_mouseHandler;
	/// wakes the engine thread for m_inputQueue; manual reset, so that a
	/// SetEvent() that falls between the release and the wait in
	/// SignalObjectAndWait() is kept for it.  See m_queueMutex.
	HANDLE m_readEvent;
	OVERLAPPED m_ol;				/** for async read/write of
						    mayu device */
	HANDLE m_hookPipe;				/// named pipe for &SetImeString
	bool volatile m_isLogMode;			/// is logging mode ?
	bool volatile m_isEnabled;			/// is enabled  ?
	/** Is synchronizing ?  True only while the engine thread is parked in
	    waitWhileUnlocked() in the middle of a key sequence, with m_mutex
	    released.  What that window relies on:

	    - The engine thread touches nothing while parked, so the state
	      m_mutex guards stays consistent even though other threads can now
	      take it.
	    - setFocus(), setLockState() and setShow() check this flag and
	      return false, dropping the notification rather than applying it
	      mid-sequence.  Nothing re-sends it: focus recovers because
	      checkFocusWindow() re-derives it on the next event, but the lock
	      state stays stale until the next lock key.
	    - applySetting() cannot run, being reachable only from this same
	      thread's event loop, so the Setting the sequence holds pointers
	      into stays alive.

	    Entry points that do NOT check it (threadAttachNotify,
	    threadDetachNotify, getHelpMessages) are safe only because of the first
	    point above.  shellExecute() is not among them: it takes no lock and
	    reads no engine state at all. */
	bool volatile m_isSynchronizing;
	bool volatile m_isAborting;			/** shutdown cut a wait short;
                                                    stop generating events */
	HANDLE m_eSync;				/// event for synchronization
	HANDLE m_eShutdown;				/** signaled by signalStop() to
						    break &Sync / &Wait */
	int m_generateKeyboardEventsRecursionGuard;	/** guard against too many
                                                    recursion */

	// current key state
	Modifier m_currentLock;			/// current lock key's state
	int m_currentKeyPressCount;			/** how many keys are pressed
                                                    phisically ? */
	int m_currentKeyPressCountOnWin32;		/** how many keys are pressed
                                                    on win32 ? */
	std::atomic<bool> m_resyncForceRequested;	/** force resyncKeyStates
                                                    on next handler wakeup */
	std::atomic<bool> m_releaseAllRequested;	/** releaseAllKeys() on next
                                                    handler wakeup */
	bool m_wasOutOfReach;			/** the foreground was last a window
                                                    or a desktop this process
                                                    has no hold over */
	/** Modifier keys released by this engine, where the OS has not been seen
	    to follow; see injectRelease().  Scan codes rather than keys, so that
	    they outlive a change of the Setting. */
	std::vector<ScanCode> m_unconfirmedReleases;
	Key m_inputKey;				/** scan codes of the key event so
                                                    far; some keys take several */
	Key *m_lastGeneratedKey;			/// last generated key
	Key *m_lastPressedKey[2];			/// last pressed key
	ModifiedKey m_oneShotKey;			/// one shot key
	unsigned int m_oneShotRepeatableRepeatCount; /// repeat count of one shot key
	bool m_isPrefix;				/// is prefix ?
	bool m_doesIgnoreModifierForPrefix;		/** does ignore modifier key
                                                    when prefixed ? */
	bool m_doesEditNextModifier;			/** does edit next user input
                                                    key's modifier ? */
	Modifier m_modifierForNextKey;		/** modifier for next key if
                                                    above is true */

	/** current keymaps.
	    <dl>
	    <dt>when &amp;OtherWindowClass
	    <dd>currentKeymap becoms currentKeymaps[++ Current::i]
	    <dt>when &amp;KeymapParent
	    <dd>currentKeymap becoms currentKeyamp-&gt;parentKeymap
	    <dt>other
	    <dd>currentKeyamp becoms *Current::i
	    </dl>
	*/
	const Keymap * volatile m_currentKeymap;	/// current keymap
	FocusOfThreads /*volatile*/ m_focusOfThreads;	///
	FocusOfThread * volatile m_currentFocusOfThread; ///
	FocusOfThread m_globalFocus;			///
	HWND m_hwndFocus;				/// current focus window
	ThreadIds m_attachedThreadIds;	///
	ThreadIds m_detachedThreadIds;	///

	// conditions the key handler would otherwise report once per event
	StickyNotice m_noticeSettingNotReady;	/// no Setting yet
	StickyNotice m_noticeNoFocusOfThread;	/// m_currentFocusOfThread == NULL
	StickyNotice m_noticeNoKeymap;		/// m_currentKeymap == NULL

	// for functions
	KeymapPtrList m_keymapPrefixHistory;		/// for &amp;KeymapPrevPrefix
	EmacsEditKillLine m_emacsEditKillLine;	/// for &amp;EmacsEditKillLine
	/** Arguments of a pending &amp;ShellExecute.  Allocated by funcShellExecute()
	    on the engine thread and handed to the UI thread through the lParam of
	    WM_APP_engineNotify, which takes ownership.

	    The StrExprArgs are evaluated when the key is pressed and only the
	    resulting strings cross threads, so nothing here points into the Setting
	    that produced them - a reload is free to retire that Setting while the
	    request is still in flight. */
	struct ShellExecuteRequest {
		std::wstring m_operation;			///
		std::wstring m_file;				///
		std::wstring m_parameters;			///
		std::wstring m_directory;			///
		int m_showCommand;				///
		/// the &amp;ShellExecute(...) text, for the error message
		std::wstring m_description;
	};

	WindowPositions m_windowPositions;		///
	WindowsWithAlpha m_windowsWithAlpha;		///

	std::wstring m_helpMessage;			/// for &amp;HelpMessage
	std::wstring m_helpTitle;				/// for &amp;HelpMessage
	int m_variable;				/// for &amp;Variable,
	///  &amp;Repeat

public:
	womsgstream &m_log;				/** log stream (output to log
                                                    dialog's edit) */

private:
	// Only the keyboard handler thread touches these three.

	/// true while generateModifierEvents() is running
	bool m_isGeneratingModifiers;
	/** True while the "Gen Modifiers" block is open.  The header is deferred
	    until a modifier is actually generated, because the block is empty most
	    of the time.
	*/
	bool m_modifierHeaderWritten;
	/// the block of the key event being processed; see outputInputToLog()
	LogBlock m_inputLogBlock;

public:
	/// keyboard handler thread
	static unsigned int WINAPI keyboardDetour(Engine *i_this, WPARAM i_wParam, LPARAM i_lParam);
	/// mouse handler thread
	static unsigned int WINAPI mouseDetour(Engine *i_this, WPARAM i_wParam, LPARAM i_lParam);
private:
	///
	unsigned int keyboardDetour(KBDLLHOOKSTRUCT *i_kid);
	///
	unsigned int mouseDetour(WPARAM i_message, MSLLHOOKSTRUCT *i_mid);
	/// hand an input event to the OS; E1 scan codes stand for the mouse
	void injectInput(const KEYBOARD_INPUT_DATA *i_kid);
	/// inject an event that bypassed the keymap, updating the pressed state
	void injectInputThrough(const KEYBOARD_INPUT_DATA *i_kid, Key *i_key);

private:
	/// keyboard handler thread
	static unsigned int WINAPI keyboardHandler(void *i_this);
	///
	void keyboardHandler();

	/** Process one key event.  Engine thread only, with m_mutex held once.

	    Split out of keyboardHandler() so that it can be exercised without the
	    engine thread and without a foreground window. */
	void handleKeyInput(const KEYBOARD_INPUT_DATA *i_kid);

	/// activate a Setting.  Engine thread only, called at an event boundary.
	void applySetting(std::shared_ptr<Setting> i_setting);

	/** Fill a FocusOfThread's keymap list from i_setting when it is empty.

	    Every consumer of m_keymaps assumes at least one entry: the generators
	    read front() off it and &OtherWindowClass walks it with ++.  A thread
	    that reported its focus before the first Setting existed is registered
	    with an empty list (setFocus), and setFocus does not come back to it
	    while the window has not changed.  applySetting() refills all of them,
	    so an empty list here means the entry was missed; heal it rather than
	    leave that thread without a keymap.

	    Returns true when the list was empty and has been filled.  Free of
	    Win32 state, unlike its caller, so it can be exercised in a test. */
	bool ensureKeymaps(FocusOfThread *io_fot,
					   const std::shared_ptr<Setting> &i_setting);

	/** Can an ad-hoc key sequence be generated right now ?

	    Unlike a key event there is no pass-through to fall back on: with no
	    current keymap the generators would dereference NULL and read front()
	    off an empty list.  *o_reason gets a note worth logging, or stays NULL
	    for the cases ordinary enough to keep quiet about.

	    Split out of keyboardHandler() so that it can be exercised without the
	    engine thread and without a foreground window. */
	bool canRunAdHocKeySeq(const AdHocKeySeq &i_item,
						   const std::shared_ptr<Setting> &i_setting,
						   const wchar_t **o_reason) const;

	/** Report a StickyNotice as it starts and as it clears; see StickyNotice.

	    i_doesReportRecovery is false for a condition whose end is not news:
	    saying "recovered" of a state that was never wrong reads as though it
	    had been, and the line that ends it says so already. */
	void reportSticky(StickyNotice *io_notice, bool i_isActive,
					  LogLevel i_level, const wchar_t *i_message,
					  bool i_doesReportRecovery = true);

	/// check focus window
	void checkFocusWindow();
	/// is modifier pressed ?
	bool isPressed(Modifier::Type i_mt);
	/// fix modifier key
	bool fixModifierKey(ModifiedKey *io_mkey, Keymap::AssignMode *o_am);

	/// write one key line; m_log must already be acquired
	void writeKeyLine(const Key *i_key, const ModifiedKey &i_mkey,
					  const wchar_t *i_mark, const wchar_t *i_note);
	/// write a "*" note line
	void logNote(LogLevel i_level, const wchar_t *i_text);
	/// output one key to the log
	void outputToLog(const Key *i_key, const ModifiedKey &i_mkey,
					 LogLevel i_level, const wchar_t *i_mark,
					 const wchar_t *i_note = NULL);
	/** Output a physical key event, and open its block in the log.  The block
	    stays open for everything the event sets off, and keyboardHandler()
	    closes it when the event is done with.  i_isModifier, the answer of
	    fixModifierKey(), adds a note that the key is a modifier key. */
	void outputInputToLog(const Key *i_key, const ModifiedKey &i_mkey,
						  LogLevel i_level, bool i_isModifier = false);

	/// genete modifier events
	void generateModifierEvents(const Modifier &i_mod);

	/// genete event
	void generateEvents(Current i_c, const Keymap *i_keymap, Key *i_event);

	/// generate keyboard event
	void generateKeyEvent(Key *i_key, bool i_doPress, bool i_isByAssign);
	///
	void generateActionEvents(const Current &i_c, const Action *i_a,
							  bool i_doPress);
	///
	void generateKeySeqEvents(const Current &i_c, const KeySeq *i_keySeq,
							  Part i_part);
	///
	void generateKeyboardEvents(const Current &i_c);
	///
	void beginGeneratingKeyboardEvents(const Current &i_c, bool i_isModifier);

	/// pop all pressed key on win32
	void keyboardResetOnWin32();

	/// release modifiers and reset counters when no key is pressed
	void resetModifiersIfIdle();

	/// drop pressed-key marks that no longer match the OS key state
	void resyncKeyStates(bool i_force);
	/// let go of every key and forget what was pressed
	void releaseAllKeys();
	/// is there anything for handleRequests() to do ?
	bool hasRequests() const {
		return m_releaseAllRequested || m_resyncForceRequested;
	}
	/// do what other threads have asked for.  Engine thread, without m_mutex
	void handleRequests();

	/// does this engine itself hold the key down on Win32 ?
	bool isHeldOnWin32(const ScanCode &i_scanCode) const;

	/** Release a key, and remember it unless the OS is seen to follow.

	    A release is lost without a trace when the foreground changes to an
	    elevated window or to a secure desktop before it is sent: SendInput()
	    reports success in the first case.  The OS then holds the key down
	    while this engine takes it to be up. */
	void injectRelease(const ScanCode &i_scanCode);

	/** Release a key the OS holds down although this engine does not.  i_note
	    tells in the log how it came to that. */
	void releaseStuckKey(const ScanCode &i_scanCode, const wchar_t *i_note);

	/** Send the releases again that the OS did not follow.  i_scanCode and
	    i_isPressed are the key event about to be processed: a key that has
	    just been pressed again is none of them any more. */
	void resendLostReleases(const ScanCode &i_scanCode, bool i_isPressed);

	/// queue the release of the drag pseudo key; call with m_queueMutex held
	void endDrag();

	/// result of waitWhileUnlocked()
	enum class WaitResult {
		Signaled,				/// i_event became signaled
		Timeout,				/// i_timeout elapsed
		Aborted,				/** shutdown; the caller must stop
						    generating events */
	};

	/** Wait for i_event (NULL to wait for the timeout alone) or for shutdown,
	    with m_mutex released for the duration.

	    This is how &Sync and &Wait park the engine thread in the middle of a
	    key sequence.  Releasing the mutex is required: the sync notification
	    travels through the UI thread, which needs m_mutex to deliver it.  The
	    caller must hold m_mutex exactly once - a recursive hold would not be
	    released here and the notification could never arrive.

	    While the mutex is released, m_isSynchronizing tells the UI thread
	    entry points to drop what they were about to do; see the comment on
	    that member.  Shutdown sets m_isAborting and the caller unwinds. */
	WaitResult waitWhileUnlocked(HANDLE i_event, DWORD i_timeout);

	/** Write a "*" note on a wait that began at i_start: "{i_what}waited N ms,
	    started hh:mm:ss.SSS".  Every line of a block carries the time the block
	    closed, so without this a long wait inside a key event would leave no
	    trace of when it began. */
	void logWait(LogLevel i_level, const wchar_t *i_what,
				 const FILETIME &i_start);

	/** Hand the key on to i_c.m_keymap from inside a function: report where
	    it goes unless the function's own line already names it, close the
	    function's block in the log, and process the key there.

	    A key with no assignment walks from keymap to keymap this way, one
	    function inside the next.  Closing the block before handing on keeps
	    that chain at one depth in the log rather than a step deeper at each
	    link.  Call it before anything in the function opens a block of its
	    own: blocks are counted, not named, so that one would be closed
	    instead. */
	void forwardKey(FunctionParam *i_param, const Current &i_c,
					bool i_doesReport);

	/// get current modifiers
	Modifier getCurrentModifiers(Key *i_key, bool i_isPressed);

	/// describe bindings
	void describeBindings();

	/// update m_lastPressedKey
	void updateLastPressedKey(Key *i_key);

	/// set current keymap
	void setCurrentKeymap(const Keymap *i_keymap,
						  bool i_doesAddToHistory = false);

	/// ExecUserFunc callback type (called from engine thread when a user function is invoked)
	using ExecUserFuncCallback = std::function<void(const wstringi &,
	                                                const std::vector<FuncArg> &,
	                                                const TriggerInfo &)>;

	/// reconstruct a Current from a TriggerInfo
	Current reconstructCurrentFromContext(const TriggerInfo &ctx,
	                                      const std::shared_ptr<Setting> &s);

	ExecUserFuncCallback m_execUserFuncCallback;  ///< callback for ExecUserFunc
private:
	// BEGINING OF FUNCTION DEFINITION
	/// send a default key to Windows
	void funcDefault(FunctionParam *i_param);
	/// use a corresponding key of a parent keymap
	void funcKeymapParent(FunctionParam *i_param);
	/// use a corresponding key of a current window
	void funcKeymapWindow(FunctionParam *i_param);
	/// use a corresponding key of the previous prefixed keymap
	void funcKeymapPrevPrefix(FunctionParam *i_param, int i_previous);
	/// use a corresponding key of an other window class, or use a default key
	void funcOtherWindowClass(FunctionParam *i_param);
	/// prefix key
	void funcPrefix(FunctionParam *i_param, const Keymap *i_keymap,
					BooleanType i_doesIgnoreModifiers = BooleanType_true);
	/// other keymap's key
	void funcKeymap(FunctionParam *i_param, const Keymap *i_keymap);
	/// sync
	void funcSync(FunctionParam *i_param);
	/// toggle lock
	void funcToggle(FunctionParam *i_param, ModifierLockType i_lock,
					ToggleType i_toggle = ToggleType_toggle);
	/// edit next user input key's modifier
	void funcEditNextModifier(FunctionParam *i_param,
							  const Modifier &i_modifier);
	/// variable
	void funcVariable(FunctionParam *i_param, int i_mag, int i_inc);
	/// repeat N times
	void funcRepeat(FunctionParam *i_param, const KeySeq *i_keySeq,
					int i_max = 10);
	/// undefined (bell)
	void funcUndefined(FunctionParam *i_param);
	/// ignore
	void funcIgnore(FunctionParam *i_param);
	/// post message
	void funcPostMessage(FunctionParam *i_param, ToWindowType i_window,
						 UINT i_message, WPARAM i_wParam, LPARAM i_lParam);
	/// ShellExecute
	void funcShellExecute(FunctionParam *i_param, const StrExprArg &i_operation,
						  const StrExprArg &i_file, const StrExprArg &i_parameters,
						  const StrExprArg &i_directory,
						  ShowCommandType i_showCommand);
	/// SetForegroundWindow
	void funcSetForegroundWindow(FunctionParam *i_param,
								 const wregex_stored &i_windowClassName,
								 LogicalOperatorType i_logicalOp
								 = LogicalOperatorType_and,
								 const wregex_stored &i_windowTitleName
								 = wregex_stored(L".*"));
	/// load setting
	void funcLoadSetting(FunctionParam *i_param,
						 const StrExprArg &i_name = StrExprArg());
	/// virtual key
	void funcVK(FunctionParam *i_param, VKey i_vkey);
	/// wait
	void funcWait(FunctionParam *i_param, int i_milliSecond);
	/// investigate WM_COMMAND, WM_SYSCOMMAND
	void funcInvestigateCommand(FunctionParam *i_param);
	/// show mayu dialog box
	void funcMayuDialog(FunctionParam *i_param, MayuDialogType i_dialog,
						ShowCommandType i_showCommand);
	/// describe bindings
	void funcDescribeBindings(FunctionParam *i_param);
	/// show help message
	void funcHelpMessage(FunctionParam *i_param,
						 const StrExprArg &i_title = StrExprArg(),
						 const StrExprArg &i_message = StrExprArg());
	/// show variable
	void funcHelpVariable(FunctionParam *i_param, const StrExprArg &i_title);
	/// raise window
	void funcWindowRaise(FunctionParam *i_param,
						 TargetWindowType i_twt = TargetWindowType_overlapped);
	/// lower window
	void funcWindowLower(FunctionParam *i_param,
						 TargetWindowType i_twt = TargetWindowType_overlapped);
	/// minimize window
	void funcWindowMinimize(FunctionParam *i_param, TargetWindowType i_twt
							= TargetWindowType_overlapped);
	/// maximize window
	void funcWindowMaximize(FunctionParam *i_param, TargetWindowType i_twt
							= TargetWindowType_overlapped);
	/// maximize window horizontally
	void funcWindowHMaximize(FunctionParam *i_param, TargetWindowType i_twt
							 = TargetWindowType_overlapped);
	/// maximize window virtically
	void funcWindowVMaximize(FunctionParam *i_param, TargetWindowType i_twt
							 = TargetWindowType_overlapped);
	/// maximize window virtically or horizontally
	void funcWindowHVMaximize(FunctionParam *i_param, BooleanType i_isHorizontal,
							  TargetWindowType i_twt
							  = TargetWindowType_overlapped);
	/// move window
	void funcWindowMove(FunctionParam *i_param, int i_dx, int i_dy,
						TargetWindowType i_twt
						= TargetWindowType_overlapped);
	/// move window to ...
	void funcWindowMoveTo(FunctionParam *i_param, GravityType i_gravityType,
						  int i_dx, int i_dy, TargetWindowType i_twt
						  = TargetWindowType_overlapped);
	/// move window visibly
	void funcWindowMoveVisibly(FunctionParam *i_param,
							   TargetWindowType i_twt
							   = TargetWindowType_overlapped);
	/// move window to other monitor
	void funcWindowMonitorTo(FunctionParam *i_param,
							 WindowMonitorFromType i_fromType, int i_monitor,
							 BooleanType i_adjustPos = BooleanType_true,
							 BooleanType i_adjustSize = BooleanType_false);
	/// move window to other monitor
	void funcWindowMonitor(FunctionParam *i_param, int i_monitor,
						   BooleanType i_adjustPos = BooleanType_true,
						   BooleanType i_adjustSize = BooleanType_false);
	///
	void funcWindowClingToLeft(FunctionParam *i_param,
							   TargetWindowType i_twt
							   = TargetWindowType_overlapped);
	///
	void funcWindowClingToRight(FunctionParam *i_param,
								TargetWindowType i_twt
								= TargetWindowType_overlapped);
	///
	void funcWindowClingToTop(FunctionParam *i_param,
							  TargetWindowType i_twt
							  = TargetWindowType_overlapped);
	///
	void funcWindowClingToBottom(FunctionParam *i_param,
								 TargetWindowType i_twt
								 = TargetWindowType_overlapped);
	/// close window
	void funcWindowClose(FunctionParam *i_param,
						 TargetWindowType i_twt = TargetWindowType_overlapped);
	/// toggle top-most flag of the window
	void funcWindowToggleTopMost(FunctionParam *i_param);
	/// identify the window
	void funcWindowIdentify(FunctionParam *i_param);
	/// set alpha blending parameter to the window
	void funcWindowSetAlpha(FunctionParam *i_param, int i_alpha);
	/// redraw the window
	void funcWindowRedraw(FunctionParam *i_param);
	/// resize window to
	void funcWindowResizeTo(FunctionParam *i_param, int i_width, int i_height,
							TargetWindowType i_twt
							= TargetWindowType_overlapped);
	/// move the mouse cursor
	void funcMouseMove(FunctionParam *i_param, int i_dx, int i_dy);
	/// send a mouse-wheel-message to Windows
	void funcMouseWheel(FunctionParam *i_param, int i_delta);
	/// convert the contents of the Clipboard to upper case or lower case
	void funcClipboardChangeCase(FunctionParam *i_param,
								 BooleanType i_doesConvertToUpperCase);
	/// convert the contents of the Clipboard to upper case
	void funcClipboardUpcaseWord(FunctionParam *i_param);
	/// convert the contents of the Clipboard to lower case
	void funcClipboardDowncaseWord(FunctionParam *i_param);
	/// set the contents of the Clipboard to the string
	void funcClipboardCopy(FunctionParam *i_param, const StrExprArg &i_text);
	///
	void funcEmacsEditKillLinePred(FunctionParam *i_param,
								   const KeySeq *i_keySeq1,
								   const KeySeq *i_keySeq2);
	///
	void funcEmacsEditKillLineFunc(FunctionParam *i_param);
	/// clear log
	void funcLogClear(FunctionParam *i_param);
	/// recenter
	void funcRecenter(FunctionParam *i_param);
	/// Direct SSTP
	void funcDirectSSTP(FunctionParam *i_param,
						const wregex_stored &i_name,
						const StrExprArg &i_protocol,
						const std::list<wstringq> &i_headers);
	/// PlugIn
	void funcPlugIn(FunctionParam *i_param,
					const StrExprArg &i_dllName,
					const StrExprArg &i_funcName = StrExprArg(),
					const StrExprArg &i_funcParam = StrExprArg(),
					BooleanType i_doesCreateThread = BooleanType_false);
	/// set IME open status
	void funcSetImeStatus(FunctionParam *i_param, ToggleType i_toggle = ToggleType_toggle);
	/// set string to IME
	void funcSetImeString(FunctionParam *i_param, const StrExprArg &i_data);
	/// enter to mouse event hook mode
	void funcMouseHook(FunctionParam *i_param, MouseHookType i_hookType, int i_hookParam);
	/// cancel prefix
	void funcCancelPrefix(FunctionParam *i_param);
	/// exec user function
	void funcExecUserFunc(FunctionParam *i_param, const wstringq &i_name,
		const std::vector<FuncArg> &i_args);

	// END OF FUNCTION DEFINITION
#  define FUNCTION_FRIEND
#  include "functions.h"
#  undef FUNCTION_FRIEND

public:
	/// i_osInput has to outlive the engine
	Engine(womsgstream &i_log, OsInput &i_osInput);
	///
	~Engine();

	/// start/stop keyboard handler thread
	void start();
	///
	void stop();

	/// parallel shutdown: stop InputHandlers in parallel, signal engine to exit,
	/// and return the engine thread handle for external WaitForMultipleObjects.
	/// Must be called before cleanupAfterStop().
	HANDLE signalStop();
	/// release engine resources after the engine thread handle has been waited
	/// on and every input queue producer - including the scripter's data
	/// thread - has been confirmed stopped.
	void cleanupAfterStop(HANDLE hEngineThread);

	/// do some procedure before quit which must be done synchronously
	/// (i.e. not on WM_QUIT)
	bool prepairQuit();

	/// logging mode
	void enableLogMode(bool i_isLogMode = true) {
		m_isLogMode = i_isLogMode;
	}
	///
	void disableLogMode() {
		m_isLogMode = false;
	}

	/** enable/disable engine.  Disabling it also lets go of the keys it holds
	    down and starts it over with no key pressed: from then on it does not
	    see any of them released. */
	void enable(bool i_isEnabled = true);
	///
	void disable() {
		enable(false);
	}
	///
	bool getIsEnabled() const {
		return m_isEnabled;
	}

	/// request a forced key state resync (called on session unlock)
	void unlocked();

	/** Tell which window has come to the foreground.  Keys released in front
	    of a more privileged one are not seen to be, so coming back from there
	    requests a forced key state resync.  UI thread only. */
	void foregroundChanged(HWND i_hwnd);

	/** Tell that another desktop is on the screen, the one of the UAC prompt
	    for example, or that this one is back.  i_foreground is the window in
	    the foreground now, NULL while the other desktop is there.  Keys
	    released over there are not seen to be either.  UI thread only. */
	void desktopSwitched(HWND i_foreground);

	/// associated window
	void setAssociatedWndow(HWND i_hwnd) {
		m_hwndAssocWindow = i_hwnd;
	}

	/// associated window
	HWND getAssociatedWndow() const {
		return m_hwndAssocWindow;
	}

	/// schedule a Setting for activation in the engine thread
	void scheduleSetting(std::shared_ptr<Setting> i_setting);

	/// schedule an ad-hoc key sequence for processing in the engine thread
	void scheduleAdHocKeySeq(AdHocKeySeq item);

	void setExecUserFuncCallback(ExecUserFuncCallback callback);
	void callExecUserFuncCallback(const wstringi &name,
	                              const std::vector<FuncArg> &args,
	                              const TriggerInfo &ctx);

	/// focus
	bool setFocus(HWND i_hwndFocus, DWORD i_threadId,
				  const wstringi &i_className,
				  const wstringi &i_titleName, bool i_isConsole);

	/// lock state
	bool setLockState(bool i_isNumLockToggled, bool i_isCapsLockToggled,
					  bool i_isScrollLockToggled, bool i_isKanaLockToggled,
					  bool i_isImeLockToggled, bool i_isImeCompToggled);

	/// show
	void checkShow(HWND i_hwnd);
	bool setShow(bool i_isMaximized, bool i_isMinimized, bool i_isMDI);

	/// sync
	bool syncNotify();

	/// thread attach notify
	bool threadAttachNotify(DWORD i_threadId);

	/// thread detach notify
	bool threadDetachNotify(DWORD i_threadId);

	/// shell execute.  Takes ownership of the ShellExecuteRequest in i_lParam
	void shellExecute(LPARAM i_lParam);

	/// get help message
	void getHelpMessages(std::wstring *o_helpMessage, std::wstring *o_helpTitle);

	/// command notify
	template <typename WPARAM_T, typename LPARAM_T>
	void commandNotify(HWND i_hwnd, UINT i_message, WPARAM_T i_wParam,
					   LPARAM_T i_lParam)
	{
		// m_hwndFocus belongs to the engine thread.  Take the mutex before the
		// log, never the other way round: everywhere else in the engine the
		// order is mutex then log, and reversing it here would be a deadlock
		// waiting for the two to be taken at once.
		Lock lock(this);
		Acquire b(&m_log, LogLevel::Info);
		HWND hf = m_hwndFocus;
		if (!hf)
			return;

		if (GetWindowThreadProcessId(hf, NULL) ==
				GetWindowThreadProcessId(m_hwndAssocWindow, NULL))
			return;	// inhibit the investigation of MADO TSUKAI NO YUUTSU

		const wchar_t *target = NULL;
		int number_target = 0;

		if (i_hwnd == hf)
			target = L"ToItself";
		else if (i_hwnd == GetParent(hf))
			target = L"ToParentWindow";
		else {
			// Function::toMainWindow
			HWND h = hf;
			while (true) {
				HWND p = GetParent(h);
				if (!p)
					break;
				h = p;
			}
			if (i_hwnd == h)
				target = L"ToMainWindow";
			else {
				// Function::toOverlappedWindow
				HWND h2 = hf;
				while (h2) {
					LONG_PTR style = GetWindowLongPtr(h2, GWL_STYLE);
					if ((style & WS_CHILD) == 0)
						break;
					h2 = GetParent(h2);
				}
				if (i_hwnd == h2)
					target = L"ToOverlappedWindow";
				else {
					// number
					HWND h3 = hf;
					for (number_target = 0; h3; number_target ++, h3 = GetParent(h3))
						if (i_hwnd == h3)
							break;
					return;
				}
			}
		}

		m_log << L"&PostMessage(";
		if (target)
			m_log << target;
		else
			m_log << number_target;
		m_log << L", " << i_message
		<< L", 0x" << std::hex << i_wParam
		<< L", 0x" << i_lParam << L") # hwnd = "
		<< static_cast<DWORD>(reinterpret_cast<uintptr_t>(i_hwnd)) << L", "
		<< L"message = " << std::dec;
		if (i_message == WM_COMMAND)
			m_log << L"WM_COMMAND, ";
		else if (i_message == WM_SYSCOMMAND)
			m_log << L"WM_SYSCOMMAND, ";
		else
			m_log << i_message << L", ";
		m_log << L"wNotifyCode = " << HIWORD(i_wParam) << L", "
		<< L"wID = " << LOWORD(i_wParam) << L", "
		<< L"hwndCtrl = 0x" << std::hex << i_lParam << std::dec << std::endl;
	}

	/// get current window class name
	const wstringi &getCurrentWindowClassName() const {
		return m_currentFocusOfThread->m_className;
	}

	/// get current window title name
	const wstringi &getCurrentWindowTitleName() const {
		return m_currentFocusOfThread->m_titleName;
	}
};


///
class FunctionParam
{
public:
	bool m_isPressed;				/// is key pressed ?
	HWND m_hwnd;					///
	Engine::Current m_c;				/// new context
	const ActionFunction *m_af;			///
	/** The function's own block in the log, which Engine::forwardKey()
	    closes early; NULL when the function was not run from a key. */
	LogBlock *m_logBlock = NULL;
};


#endif // !_ENGINE_H
