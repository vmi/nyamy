//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// test_log_fold.cpp
//
// The rules LogFold folds repeats by, checked on what it hands out and what
// it holds: together they are what the log shows.  Each unit is given a time
// of its own, so that which occurrence a time came from can be seen.


#include "core_test.h"
#include "log_buffer.h"
#include "log_fold.h"

#include <cstdio>
#include <string>
#include <vector>


namespace {

/// feeds units one at a time and keeps what is handed out
class Folder
{
	LogFold m_fold;
	std::wstring m_committed;
	int m_clock;

public:
	///
	Folder() : m_clock(0) {
	}

	/// the time the next unit gets: 00:00:01.000, 00:00:02.000, ...
	static std::wstring stamp(int i_tick) {
		wchar_t s[16];
		swprintf_s(s, L"%02d:%02d:%02d.000", i_tick / 3600, i_tick / 60 % 60,
				   i_tick % 60);
		return s;
	}

	/// a line as the stream writes it, at the time of tick i_tick
	static std::wstring line(int i_tick, const wchar_t *i_text,
							 wchar_t i_level = L'D') {
		return stamp(i_tick) + L"|" + i_level + L"| " + i_text + L"\n";
	}

	/// one unit of one line
	void add(const wchar_t *i_text, wchar_t i_level = L'D') {
		std::wstring u = line(++ m_clock, i_text, i_level);
		m_fold.add(u.c_str(), u.size(), false, &m_committed);
	}

	/// each character a unit of its own
	void addAll(const wchar_t *i_units) {
		for (const wchar_t *p = i_units; *p; ++ p) {
			wchar_t t[2] = { *p, 0 };
			add(t);
		}
	}

	/// one unit of any text, the time already in it: give it clock() + 1
	void addRaw(const std::wstring &i_unit, bool i_isPassThrough = false) {
		++ m_clock;
		m_fold.add(i_unit.c_str(), i_unit.size(), i_isPassThrough,
				   &m_committed);
	}

	/// a unit that is kept as it is
	void addPassThrough(const wchar_t *i_text) {
		addRaw(line(m_clock + 1, i_text), true);
	}

	///
	void breakRun() {
		m_fold.breakRun(&m_committed);
	}

	///
	void clear() {
		m_fold.clear();
	}

	/// what the log shows: everything handed out, then what is held
	std::wstring shown() const {
		return m_committed + m_fold.tail();
	}

	///
	const std::wstring &committed() const {
		return m_committed;
	}

	///
	const LogFold &fold() const {
		return m_fold;
	}

	///
	int clock() const {
		return m_clock;
	}
};


/// a unit shown on its own, as it came at i_tick
std::wstring once(int i_tick, const wchar_t *i_text)
{
	return Folder::line(i_tick, i_text);
}

/// a unit folded i_count times, first at i_first and last at i_last
std::wstring folded(int i_first, const wchar_t *i_text, unsigned i_count,
					int i_last, int i_pairPos = 0)
{
	std::wstring s = Folder::line(i_first, i_text);
	s.pop_back();
	wchar_t suffix[64];
	if (i_pairPos)
		swprintf_s(suffix, L" (%d:x%u %ls)\n", i_pairPos, i_count,
				   Folder::stamp(i_last).c_str());
	else
		swprintf_s(suffix, L" (x%u %ls)\n", i_count,
				   Folder::stamp(i_last).c_str());
	return s + suffix;
}


/// report a mismatch in full, since the strings say what went wrong
void checkShown(const Folder &i_f, const std::wstring &i_expected,
				const char *i_what)
{
	bool ok = i_f.shown() == i_expected;
	CORE_CHECK(ok, i_what);
	if (!ok) {
		printf("  got      : [%ls]\n", i_f.shown().c_str());
		printf("  expected : [%ls]\n", i_expected.c_str());
	}
}

} // namespace


void runLogFoldTests()
{
	// The same unit again and again: the time at the front is the first,
	// the one in the brackets the last.
	{
		Folder f;
		f.add(L"M");
		checkShown(f, once(1, L"M"), "once is shown as it came");
		f.add(L"M");
		checkShown(f, folded(1, L"M", 2, 2), "twice is folded");
		f.add(L"M");
		f.add(L"M");
		checkShown(f, folded(1, L"M", 4, 4), "and counts on");
	}

	// a key typed again and again: its press and its release alternate
	{
		Folder f;
		f.addAll(L"DUD");
		checkShown(f, once(1, L"D") + once(2, L"U") + once(3, L"D"),
				   "P, Q, P is not a pair yet");
		f.add(L"U");
		checkShown(f, folded(1, L"D", 2, 3, 1) + folded(2, L"U", 2, 4, 2),
				   "P, Q, P, Q is a pair that came twice");
		f.add(L"D");
		checkShown(f, folded(1, L"D", 3, 5, 1) + folded(2, L"U", 2, 4, 2),
				   "the first half of the next round is counted in at once");
		f.add(L"U");
		checkShown(f, folded(1, L"D", 3, 5, 1) + folded(2, L"U", 3, 6, 2),
				   "and the second half completes the round");
	}

	// a held key: press, repeats, release - twice.  The second press is not
	// folded with the first: what is folded is not folded again.
	{
		Folder f;
		f.addAll(L"DRRRUDRRRU");
		checkShown(f,
				   once(1, L"D") + folded(2, L"R", 3, 4) + once(5, L"U") +
				   once(6, L"D") + folded(7, L"R", 3, 9) + once(10, L"U"),
				   "repeats are folded, and the presses around them are not");
	}

	// after a pair, the second half alone does not join it
	{
		Folder f;
		f.addAll(L"PQPQQ");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   once(5, L"Q"), "the second half alone stands on its own");
		f.add(L"Q");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   folded(5, L"Q", 2, 6), "and can be folded by itself");
	}

	// the first half of the next round, and then it again: the pair ends
	{
		Folder f;
		f.addAll(L"PQPQPP");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   folded(5, L"P", 2, 6), "the held half is folded on its own");
		f.add(L"Q");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   folded(5, L"P", 2, 6) + once(7, L"Q"),
				   "and the pair does not take its second half any more");
	}

	// P, Q, P and then P: the last two fold, and no pair forms
	{
		Folder f;
		f.addAll(L"PQPP");
		checkShown(f, once(1, L"P") + once(2, L"Q") + folded(3, L"P", 2, 4),
				   "a P after P, Q, P folds with it");
	}

	// The first half counted in goes back out when the second does not come:
	// the end only ever gets longer for it.
	{
		Folder f;
		f.addAll(L"PQPQP");
		checkShown(f, folded(1, L"P", 3, 5, 1) + folded(2, L"Q", 2, 4, 2),
				   "counted in while the round may yet complete");
		f.add(L"R");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   once(5, L"P") + once(6, L"R"),
				   "and back to a line of its own when it does not");
	}

	// ended by a break, the first half is kept as the line it is
	{
		Folder f;
		f.addAll(L"PQPQP");
		f.breakRun();
		CORE_CHECK(f.committed() == folded(1, L"P", 2, 3, 1) +
				   folded(2, L"Q", 2, 4, 2) + once(5, L"P"),
				   "a round left half done is not counted");
		CORE_CHECK(f.fold().tail().empty(), "and nothing is held");
	}

	// a half that did not come round again becomes a unit like any other,
	// and can start a pair of its own
	{
		Folder f;
		f.addAll(L"PQPQPRPR");
		checkShown(f, folded(1, L"P", 2, 3, 1) + folded(2, L"Q", 2, 4, 2) +
				   folded(5, L"P", 2, 7, 1) + folded(6, L"R", 2, 8, 2),
				   "the held P pairs with what came after it");
	}

	// the time is not compared, the level is
	{
		Folder f;
		f.add(L"M", L'D');
		f.add(L"M", L'I');
		CORE_CHECK(f.shown() == Folder::line(1, L"M", L'D') +
				   Folder::line(2, L"M", L'I'),
				   "the same text at another level is another unit");
	}

	// a block is one unit, and its count goes after the closing brace
	{
		Folder f;
		for (int i = 0; i < 2; ++ i) {
			int t = f.clock() + 1;
			f.addRaw(Folder::line(t, L"IN D-A (0x1e) {") +
					 Folder::line(t, L"  OUT D-A (0x1e)") +
					 Folder::line(t, L"}"));
		}
		const std::wstring expected =
			Folder::line(1, L"IN D-A (0x1e) {") +
			Folder::line(1, L"  OUT D-A (0x1e)") +
			Folder::line(1, L"} (x2 00:00:02.000)");
		checkShown(f, expected, "the count follows the closing brace");
	}

	// a run stops at the limit and the next one starts over
	{
		Folder f;
		for (unsigned i = 0; i < LogFold::kMaxCount; ++ i)
			f.add(L"M");
		CORE_CHECK(f.shown() == folded(1, L"M", LogFold::kMaxCount,
									  LogFold::kMaxCount),
				   "folded up to the limit");
		f.add(L"M");
		CORE_CHECK(f.shown() == folded(1, L"M", LogFold::kMaxCount,
									  LogFold::kMaxCount) +
				   once(LogFold::kMaxCount + 1, L"M"),
				   "one more starts a new run");
		CORE_CHECK(f.committed() == folded(1, L"M", LogFold::kMaxCount,
										  LogFold::kMaxCount),
				   "and the full one is handed out");
	}

	// a pair stops at the limit too
	{
		Folder f;
		for (unsigned i = 0; i < LogFold::kMaxCount; ++ i)
			f.addAll(L"PQ");
		const int last = 2 * static_cast<int>(LogFold::kMaxCount);
		const std::wstring full = folded(1, L"P", LogFold::kMaxCount, last - 1, 1) +
			folded(2, L"Q", LogFold::kMaxCount, last, 2);
		CORE_CHECK(f.shown() == full, "a pair folded up to the limit");
		f.addAll(L"PQ");
		CORE_CHECK(f.shown() == full + once(last + 1, L"P") +
				   once(last + 2, L"Q"),
				   "another round starts over, rather than counting on");
		f.addAll(L"PQ");
		CORE_CHECK(f.shown() == full +
				   folded(last + 1, L"P", 2, last + 3, 1) +
				   folded(last + 2, L"Q", 2, last + 4, 2),
				   "and becomes a pair of its own");
	}

	// what passes through ends a run, and is never folded itself
	{
		Folder f;
		f.addAll(L"MM");
		f.addPassThrough(L"X");
		f.addPassThrough(L"X");
		f.add(L"M");
		checkShown(f, folded(1, L"M", 2, 2) + once(3, L"X") + once(4, L"X") +
				   once(5, L"M"), "a unit kept as it is ends the run");
		CORE_CHECK(f.fold().tail() == once(5, L"M"),
				   "and nothing before it is held any more");
	}

	// a pair is not formed across what passes through
	{
		Folder f;
		f.addAll(L"PQ");
		f.addPassThrough(L"X");
		f.addAll(L"PQ");
		checkShown(f, once(1, L"P") + once(2, L"Q") + once(3, L"X") +
				   once(4, L"P") + once(5, L"Q"), "nothing pairs across it");
	}

	// a break ends the run without adding anything
	{
		Folder f;
		f.add(L"M");
		f.breakRun();
		f.add(L"M");
		checkShown(f, once(1, L"M") + once(2, L"M"), "a break ends the run");
		CORE_CHECK(f.committed() == once(1, L"M"), "what came before is out");
	}

	// clearing drops what is held without handing it out
	{
		Folder f;
		f.addAll(L"MM");
		unsigned long long v = f.fold().version();
		f.clear();
		CORE_CHECK(f.shown().empty(), "nothing held, nothing handed out");
		CORE_CHECK(f.fold().version() != v, "and the change is told");
		f.add(L"M");
		checkShown(f, once(3, L"M"), "a fresh start after it");
	}

	// what is held stays small, and the rest is handed out in order
	{
		Folder f;
		f.addAll(L"ABCDEFG");
		checkShown(f, once(1, L"A") + once(2, L"B") + once(3, L"C") +
				   once(4, L"D") + once(5, L"E") + once(6, L"F") +
				   once(7, L"G"), "units that never repeat are kept in order");
		CORE_CHECK(f.fold().tail() == once(5, L"E") + once(6, L"F") +
				   once(7, L"G"),
				   "three are held, which is what deciding a pair needs");
	}

	// a folded run with nothing after it is all that is held
	{
		Folder f;
		f.addAll(L"AMMM");
		CORE_CHECK(f.fold().tail() == folded(2, L"M", 3, 4),
				   "the run is held");
		CORE_CHECK(f.committed() == once(1, L"A"),
				   "and what came before it is out");
	}

	// LogBuffer puts the same through, keeping only what is settled
	{
		LogBuffer b(4096);
		std::wstring text;
		std::vector<LogUnit> units;
		for (int i = 1; i <= 3; ++ i) {
			text += Folder::line(i, L"M");
			units.push_back({ text.size(), 0 });
		}
		b.add(text, units);
		CORE_CHECK(b.size() == 0, "a repeat still running is not kept yet");
		CORE_CHECK(b.tail() == folded(1, L"M", 3, 3), "it is held instead");

		text = Folder::line(4, L"X");
		units = { { text.size(), LogUnit_passThrough } };
		b.add(text, units);
		std::wstring kept;
		b.copyRange(b.firstSeq(), b.endSeq(), &kept);
		CORE_CHECK(kept == folded(1, L"M", 3, 3) + once(4, L"X"),
				   "something passing through settles it");
		CORE_CHECK(b.tail().empty(), "and is not held itself");
	}

	// a line handed over before it ended is finished by the next hand-over
	{
		LogBuffer b(4096);
		std::wstring whole = Folder::line(1, L"M");
		std::wstring first = whole.substr(0, 8);
		b.add(first, std::vector<LogUnit>());
		CORE_CHECK(b.tail().empty() && b.size() == 0,
				   "half a line is neither held nor kept");
		std::wstring rest = whole.substr(8) + Folder::line(2, L"M");
		std::vector<LogUnit> units = {
			{ whole.size() - 8, 0 }, { rest.size(), 0 } };
		b.add(rest, units);
		CORE_CHECK(b.tail() == folded(1, L"M", 2, 2),
				   "the finished line folds with the next");
	}

	// a break between hand-overs ends the run
	{
		LogBuffer b(4096);
		std::wstring text = Folder::line(1, L"M");
		b.add(text, { { text.size(), 0 } });
		b.add(std::wstring(), { { 0, LogUnit_break } });
		text = Folder::line(2, L"M");
		b.add(text, { { text.size(), 0 } });
		std::wstring kept;
		b.copyRange(b.firstSeq(), b.endSeq(), &kept);
		CORE_CHECK(kept == once(1, L"M") && b.tail() == once(2, L"M"),
				   "the two are not folded across the break");
	}

	// text taken without its units ends any repeat first, so order holds
	{
		LogBuffer b(4096);
		std::wstring text = Folder::line(1, L"M");
		b.add(text, { { text.size(), 0 } });
		b.add(L"plain\n");
		std::wstring kept;
		b.copyRange(b.firstSeq(), b.endSeq(), &kept);
		CORE_CHECK(kept == once(1, L"M") + L"plain\n",
				   "what was held goes in first");
		CORE_CHECK(b.tail().empty(), "nothing is left held");
	}

	// clearing the buffer drops what is held as well
	{
		LogBuffer b(4096);
		std::wstring text = Folder::line(1, L"M");
		b.add(text, { { text.size(), 0 } });
		b.clear();
		CORE_CHECK(b.tail().empty(), "the tail goes with the clear");
	}
}
