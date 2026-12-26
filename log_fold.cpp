//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// log_fold.cpp


#include "log_fold.h"
#include "log_unit.h"

#include <algorithm>
#include <utility>


LogFold::LogFold()
		: m_runCount(0),
		m_version(0)
{
}


bool LogFold::hasPair()
{
	return 2 <= m_runCount &&
		   back(1).m_pairPos == 1 && back(0).m_pairPos == 2;
}


bool LogFold::hasPendingPair()
{
	// A pair that has reached the limit takes no further round, so a unit
	// after it is not the first half of one.
	return 3 <= m_runCount &&
		   back(2).m_pairPos == 1 && back(1).m_pairPos == 2 &&
		   back(2).m_count < kMaxCount && isPlain(0) &&
		   back(0).m_key == back(2).m_key;
}


void LogFold::add(const wchar_t *i_text, size_t i_length, bool i_isPassThrough,
				  std::wstring *o_commit)
{
	if (i_isPassThrough) {
		breakRun(o_commit);
		o_commit->append(i_text, i_length);
		return;
	}

	// Built into the slot the unit would take, so that its string keeps the
	// capacity it grew to.  Whatever happens below, the slot past the held
	// ones stays free to be written over.
	std::wstring &key = m_runs[m_runCount].m_key;
	makeKey(i_text, i_length, &key);

	if (0 < m_runCount && back(0).m_pairPos == 0 &&
			back(0).m_count < kMaxCount && back(0).m_key == key) {
		// the same unit again.  When it is the first half of a pair's next
		// round, this ends the pair: the next unit cannot continue it now.
		++ back(0).m_count;
		takeStamp(i_text, i_length, &back(0).m_stamp);
	} else if (hasPair() && back(1).m_count < kMaxCount &&
			   back(1).m_key == key) {
		// the first half of the pair again: held as it came, since what comes
		// next decides whether it is the next round or not
		push(i_text, i_length);
	} else if (hasPendingPair() && back(1).m_key == key) {
		// the second half as well: the round is complete
		Run &first = back(2);
		Run &second = back(1);
		first.m_stamp.swap(back(0).m_stamp);
		++ first.m_count;
		++ second.m_count;
		takeStamp(i_text, i_length, &second.m_stamp);
		-- m_runCount;
	} else if (3 <= m_runCount && isPlain(2) && isPlain(1) && isPlain(0) &&
			   back(2).m_key == back(0).m_key &&
			   back(2).m_key != back(1).m_key && back(1).m_key == key) {
		// P, Q, P and now Q: the two become a pair that has come twice
		Run &first = back(2);
		Run &second = back(1);
		first.m_stamp.swap(back(0).m_stamp);
		first.m_count = 2;
		first.m_pairPos = 1;
		second.m_count = 2;
		second.m_pairPos = 2;
		takeStamp(i_text, i_length, &second.m_stamp);
		-- m_runCount;
	} else {
		push(i_text, i_length);
	}

	commitSettled(o_commit);
	renderTail();
}


void LogFold::push(const wchar_t *i_text, size_t i_length)
{
	// the slot whose m_key add() has just built
	Run &r = m_runs[m_runCount];
	r.m_text.assign(i_text, i_length);
	takeStamp(i_text, i_length, &r.m_stamp);
	r.m_count = 1;
	r.m_pairPos = 0;
	++ m_runCount;
}


void LogFold::commitSettled(std::wstring *o_commit)
{
	// What may still change: a pair and the first half of its next round,
	// or, failing that, the newest units that each came once - up to three,
	// which is what deciding a pair needs - or at least the newest unit,
	// which may yet come again.
	size_t keep;
	if (hasPair())
		keep = 2;
	else if (hasPendingPair())
		keep = 3;
	else {
		keep = 0;
		while (keep < 3 && keep < m_runCount && isPlain(keep))
			++ keep;
		if (keep == 0 && 0 < m_runCount)
			keep = 1;
	}
	if (keep < m_runCount)
		commitOldest(m_runCount - keep, o_commit);
}


void LogFold::commitOldest(size_t i_count, std::wstring *o_commit)
{
	for (size_t i = 0; i < i_count; ++ i)
		render(m_runs[i], o_commit);
	// Moved down by swapping, so that every slot keeps a string with the
	// capacity it grew to and nothing is freed or allocated.
	for (size_t i = i_count; i < m_runCount; ++ i) {
		Run &from = m_runs[i];
		Run &to = m_runs[i - i_count];
		to.m_text.swap(from.m_text);
		to.m_key.swap(from.m_key);
		to.m_stamp.swap(from.m_stamp);
		to.m_count = from.m_count;
		to.m_pairPos = from.m_pairPos;
	}
	m_runCount -= i_count;
}


void LogFold::breakRun(std::wstring *o_commit)
{
	if (m_runCount == 0)
		return;
	commitOldest(m_runCount, o_commit);
	renderTail();
}


void LogFold::clear()
{
	m_runCount = 0;
	renderTail();
}


void LogFold::renderTail()
{
	m_tail.clear();
	// The first half of a pair's next round is shown counted into the
	// pair rather than as a line of its own.  A line that came with it and
	// went again with the second half would make the end a line longer and
	// then shorter at every keystroke of a key typed over and over, and the
	// control, which keeps its last line at the bottom, would scroll up and
	// down with it.  Should the second half not come, it is handed out as
	// the line of its own it is (commitOldest() renders runs as they are),
	// which only ever makes the end longer.
	const bool isPending = hasPendingPair();
	const size_t shown = isPending ? m_runCount - 1 : m_runCount;
	for (size_t i = 0; i < shown; ++ i) {
		const Run &r = m_runs[i];
		if (isPending && i == m_runCount - 3)
			render(r, r.m_count + 1, back(0).m_stamp, &m_tail);
		else
			render(r, r.m_count, r.m_stamp, &m_tail);
	}
	++ m_version;
}


void LogFold::render(const Run &i_run, std::wstring *o_out)
{
	render(i_run, i_run.m_count, i_run.m_stamp, o_out);
}


void LogFold::render(const Run &i_run, unsigned i_count,
					 const std::wstring &i_stamp, std::wstring *o_out)
{
	if (i_count <= 1) {
		o_out->append(i_run.m_text);
		return;
	}

	// " (x12 12:34:58.002)" or " (1:x12 12:34:58.002)"
	wchar_t suffix[48];
	wchar_t *p = suffix;
	*p ++ = L' ';
	*p ++ = L'(';
	if (i_run.m_pairPos != 0) {
		*p ++ = static_cast<wchar_t>(L'0' + i_run.m_pairPos);
		*p ++ = L':';
	}
	*p ++ = L'x';
	wchar_t digits[12];
	size_t n = 0;
	for (unsigned c = i_count; c != 0; c /= 10)
		digits[n ++] = static_cast<wchar_t>(L'0' + c % 10);
	while (0 < n)
		*p ++ = digits[-- n];
	if (!i_stamp.empty()) {
		*p ++ = L' ';
		p = std::copy(i_stamp.begin(), i_stamp.end(), p);
	}
	*p ++ = L')';

	// after the last line's text, before its newline: at the end of a line
	// on its own, after the closing brace of a block
	const std::wstring &t = i_run.m_text;
	const size_t bodyEnd =
		(!t.empty() && t.back() == L'\n') ? t.size() - 1 : t.size();
	o_out->append(t, 0, bodyEnd);
	o_out->append(suffix, static_cast<size_t>(p - suffix));
	o_out->append(t, bodyEnd, std::wstring::npos);
}


void LogFold::makeKey(const wchar_t *i_text, size_t i_length,
					  std::wstring *o_key)
{
	o_key->clear();
	const wchar_t *p = i_text;
	const wchar_t *const end = i_text + i_length;
	while (p < end) {
		const wchar_t *nl = std::find(p, end, L'\n');
		const wchar_t *next = (nl == end) ? end : nl + 1;
		// every line starts with its time; one too short to have it is kept
		// whole rather than guessed at
		const wchar_t *body = p;
		if (kLogTimeLength <= static_cast<size_t>(nl - p))
			body = p + kLogTimeLength;
		o_key->append(body, static_cast<size_t>(next - body));
		p = next;
	}
}


void LogFold::takeStamp(const wchar_t *i_text, size_t i_length,
						std::wstring *o_stamp)
{
	if (kLogStampLength < i_length)
		o_stamp->assign(i_text, kLogStampLength);
	else
		o_stamp->clear();
}
