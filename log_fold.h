//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// log_fold.h


#ifndef _LOG_FOLD_H
#  define _LOG_FOLD_H

#  include <cstddef>
#  include <string>


/** Folds repeats in the log, so that a held key or a key typed over and over
    does not push everything before it out of sight.

    <p>Takes the log one unit at a time - a line outside any block, or a whole
    block, as basic_msgbuf marks them - and folds two kinds of repeat:</p>

    <ul>
    <li>the same unit again: <code>M (x3 12:34:58.002)</code></li>
    <li>the same two units again, in turn, which is what a key typed
        repeatedly looks like, its press and its release alternating:
        <code>D (1:x3 ...)</code> / <code>U (2:x3 ...)</code></li>
    </ul>

    <p>The first half of a pair's next round is counted into the pair as it
    comes - <code>D (1:x4 ...)</code> / <code>U (2:x3 ...)</code> - rather
    than shown as a line of its own until the second half follows, so that
    the end of the log does not grow and shrink by a line at every
    keystroke.  Should something else come instead, the pair goes back to
    its count and the unit is kept as the line it is.</p>

    <p>Units are compared without the time each line starts with.  The time
    at the front stays the first occurrence's; the one in the brackets is the
    last occurrence's, so that how long a repeat ran can still be read.  A
    folded run is not folded again, and a run stops at kMaxCount and starts
    over.</p>

    <p>What can still change is held here, as tail(), and what no longer can
    is handed out to be kept for good.  At most kMaxRuns units are held, which
    is what deciding a pair takes: P, Q, P and then Q.  The slots are reused,
    and so are the strings in them, so that once warmed up a unit costs no
    allocation: nyamy stays resident for weeks, and the log is not to churn
    the heap for it.</p>

    <p>Makes no Win32 call and is not synchronised; see LogBuffer.</p>
*/
class LogFold
{
public:
	/// a run stops here and the next unit starts a new one
	static const unsigned kMaxCount = 9999;

private:
	/// units held at most: a pair being decided (P, Q, P) and the next one
	static const size_t kMaxRuns = 4;

	/// one unit and how many times it has come in a row
	struct Run {
		std::wstring m_text;	/// as it first came, times and all
		std::wstring m_key;		/// m_text without the time of each line
		std::wstring m_stamp;	/// time of the last occurrence
		unsigned m_count;		/// occurrences, the first included
		int m_pairPos;			/// 1 or 2 for a member of a pair, else 0

		///
		Run() : m_count(0), m_pairPos(0) {
		}
	};

	Run m_runs[kMaxRuns];			/// the first m_runCount are held
	size_t m_runCount;				///
	std::wstring m_tail;			/// what is held, as it is to be shown
	unsigned long long m_version;	/// changed whenever m_tail may have

private:
	LogFold(const LogFold &) = delete;				///
	LogFold &operator=(const LogFold &) = delete;	///

public:
	///
	LogFold();

	/** Take one whole unit.

	    @param i_isPassThrough	keep it as it is: it ends any repeat and is
								handed straight out
	    @param o_commit			what can no longer change is appended here,
								oldest first */
	void add(const wchar_t *i_text, size_t i_length, bool i_isPassThrough,
			 std::wstring *o_commit);

	/// end any repeat: everything held is appended to o_commit
	void breakRun(std::wstring *o_commit);

	/// drop everything held without handing it out
	void clear();

	/// what is held and may still change, as it is to be shown
	const std::wstring &tail() const {
		return m_tail;
	}

	/// differs from the last call whenever tail() may have changed
	unsigned long long version() const {
		return m_version;
	}

private:
	/// held unit i_index, counted from the newest (0)
	Run &back(size_t i_index) {
		return m_runs[m_runCount - 1 - i_index];
	}

	/// a unit that came once and belongs to no pair
	bool isPlain(size_t i_index) {
		const Run &r = back(i_index);
		return r.m_count == 1 && r.m_pairPos == 0;
	}

	/// the newest two are a pair, with nothing after them
	bool hasPair();

	/// a pair, then the first half of its next round: the same as its first
	bool hasPendingPair();

	/** hold a copy of the unit as a new run of one, in the free slot whose
	    m_key add() has built */
	void push(const wchar_t *i_text, size_t i_length);

	/// hand out the units that can no longer change
	void commitSettled(std::wstring *o_commit);

	/// hand out the oldest i_count units
	void commitOldest(size_t i_count, std::wstring *o_commit);

	/// rebuild m_tail from what is held
	void renderTail();

	/// append i_run as it is to be shown
	static void render(const Run &i_run, std::wstring *o_out);

	/// append i_run as it is to be shown, with this count and time
	static void render(const Run &i_run, unsigned i_count,
					   const std::wstring &i_stamp, std::wstring *o_out);

	/// i_text without the time each line starts with
	static void makeKey(const wchar_t *i_text, size_t i_length,
						std::wstring *o_key);

	/// the time of a unit, which all its lines share
	static void takeStamp(const wchar_t *i_text, size_t i_length,
						  std::wstring *o_stamp);
};


#endif // !_LOG_FOLD_H
