//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// log_view.cpp


#include "log_view.h"
#include "log_buffer.h"

#include <algorithm>


LogView::LogView()
		: m_shownFirstSeq(0),
		m_shownEndSeq(0),
		m_shownDroppedNewlines(0),
		m_shownTailVersion(0),
		m_needsRebuild(true)
{
}


void LogView::reset()
{
	m_shownFirstSeq = 0;
	m_shownEndSeq = 0;
	m_shownDroppedNewlines = 0;
	m_shownTailVersion = 0;
	m_shownTail.clear();
	m_needsRebuild = true;
	m_scratch.clear();
}


void LogView::expandNewlines(const std::wstring &i_from, std::wstring *o_out)
{
	o_out->reserve(o_out->size() + i_from.size());
	for (size_t i = 0; i < i_from.size(); ++ i) {
		if (i_from[i] == L'\n')
			*o_out += L'\r';
		*o_out += i_from[i];
	}
}


bool LogView::canFollow(const LogBuffer &i_buffer) const
{
	// Text was written and evicted without ever being shown, so there is
	// nothing to bring forward from.
	if (m_shownEndSeq < i_buffer.firstSeq())
		return false;
	// The log went backwards, which nothing does; a guard rather than a case.
	if (i_buffer.endSeq() < m_shownEndSeq)
		return false;
	return true;
}


void LogView::buildAll(const LogBuffer &i_buffer, LogViewUpdate *o_update)
{
	m_scratch.clear();
	i_buffer.copyRange(i_buffer.firstSeq(), i_buffer.endSeq(), &m_scratch);
	expandNewlines(m_scratch, &o_update->m_append);
	const size_t before = o_update->m_append.size();
	expandNewlines(i_buffer.tail(), &o_update->m_append);
	m_shownTail.assign(o_update->m_append, before, std::wstring::npos);
	m_shownTailVersion = i_buffer.tailVersion();

	m_shownFirstSeq = i_buffer.firstSeq();
	m_shownEndSeq = i_buffer.endSeq();
	m_shownDroppedNewlines = i_buffer.droppedNewlines();

	o_update->m_isRebuild = true;
	m_needsRebuild = false;
}


void LogView::update(const LogBuffer &i_buffer, LogViewUpdate *o_update)
{
	o_update->m_isRebuild = false;
	o_update->m_dropChars = 0;
	o_update->m_replaceChars = 0;
	o_update->m_keepChars = 0;
	o_update->m_append.clear();

	if (m_needsRebuild || !canFollow(i_buffer)) {
		buildAll(i_buffer, o_update);
		return;
	}

	// What has been evicted since last time, counted in the control's
	// characters: the buffer's count, plus one for each newline among them
	// because the control holds CRLF where the buffer holds LF.
	o_update->m_dropChars =
		static_cast<size_t>(i_buffer.firstSeq() - m_shownFirstSeq) +
		static_cast<size_t>(i_buffer.droppedNewlines() -
							m_shownDroppedNewlines);
	m_shownFirstSeq = i_buffer.firstSeq();
	m_shownDroppedNewlines = i_buffer.droppedNewlines();

	// What was kept since goes before the tail, and the tail may have changed
	// as well, so either means changing the tail shown.  Nothing is evicted
	// from the tail, so this never overlaps the drop at the front.
	if (m_shownEndSeq < i_buffer.endSeq() ||
			m_shownTailVersion != i_buffer.tailVersion())
		replaceTail(i_buffer, o_update);
}


void LogView::replaceTail(const LogBuffer &i_buffer, LogViewUpdate *o_update)
{
	m_scratch.clear();
	i_buffer.copyRange(m_shownEndSeq, i_buffer.endSeq(), &m_scratch);
	m_fresh.clear();
	expandNewlines(m_scratch, &m_fresh);
	const size_t kept = m_fresh.size();
	expandNewlines(i_buffer.tail(), &m_fresh);

	// Only what lies between what the two share at the front and what they
	// share at the back.  Neither splits a CRLF: both strings come from
	// expandNewlines(), which writes a CR only in front of an LF.
	const std::wstring &old = m_shownTail;
	const size_t n = std::min(old.size(), m_fresh.size());
	size_t front = 0;
	while (front < n && old[front] == m_fresh[front])
		++ front;
	size_t back = 0;
	while (back < n - front &&
		   old[old.size() - 1 - back] == m_fresh[m_fresh.size() - 1 - back])
		++ back;
	o_update->m_replaceChars = old.size() - front - back;
	o_update->m_keepChars = back;
	o_update->m_append.assign(m_fresh, front, m_fresh.size() - front - back);

	m_shownEndSeq = i_buffer.endSeq();
	m_shownTail.assign(m_fresh, kept, std::wstring::npos);
	m_shownTailVersion = i_buffer.tailVersion();
}



LogFollow::LogFollow()
		: m_isFollowing(true),
		m_hasLeftAt(false),
		m_leftAt(0)
{
}


bool LogFollow::shouldRefresh(int i_position, bool i_isAtEnd,
							  bool i_hasSelection)
{
	if (m_isFollowing) {
		// moved since the last refresh, and away from the end
		if (m_hasLeftAt && i_position != m_leftAt && !i_isAtEnd)
			m_isFollowing = false;
	} else if (i_isAtEnd) {
		m_isFollowing = true;
	}
	return m_isFollowing && !i_hasSelection;
}


void LogFollow::leftAt(int i_position)
{
	m_leftAt = i_position;
	m_hasLeftAt = true;
}


void LogFollow::resume()
{
	m_isFollowing = true;
	m_hasLeftAt = false;
}
