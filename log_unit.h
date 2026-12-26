//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// log_unit.h
//
// What the log stream tells its reader about the text it hands over, beyond
// the text itself: where each unit ends and how it is to be treated.  Shared
// by basic_msgbuf, which knows, and LogBuffer, which needs to know and must
// not have to work it out from the text.


#ifndef _LOG_UNIT_H
#  define _LOG_UNIT_H

#  include <cstddef>


/// how a unit is to be treated
enum LogUnitFlag : unsigned {
	/** Kept as it is: never folded into a repeat, and never compared with
	    anything.  The banner, the scripter's output, date lines, and what the
	    user asked to see. */
	LogUnit_passThrough = 1u << 0,
	/** No text: whatever repeat is running ends here.  Written when the
	    threshold changes, since the lines filtered out meanwhile would
	    otherwise let a repeat run on across them. */
	LogUnit_break = 1u << 1,
};


/** One unit of the text handed over: a line outside any block, or a whole
    top level block.

    Units tile the text: each runs from where the one before it ended (or
    from the start) up to m_end.  Text after the last unit's end is a line
    still being written, which the next hand-over finishes. */
struct LogUnit {
	size_t m_end;		/// offset just past the unit in the text
	unsigned m_flags;	/// LogUnitFlag bits
};


/// characters in "hh:mm:ss.SSS|", which starts every line of the log
const size_t kLogTimeLength = 13;
/// characters in "hh:mm:ss.SSS", the time itself
const size_t kLogStampLength = 12;


#endif // !_LOG_UNIT_H
