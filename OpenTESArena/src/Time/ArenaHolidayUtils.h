#pragma once

#include <string>

#include "../Assets/ArenaTypes.h"

#include "components/utilities/Span.h"

struct ExeData;

// Holiday dates and TEMPLATE.DAT text from the original game.
// Popup strings are #0047-#0061. Dialogue descriptions are #0169-#0183.
namespace ArenaHolidayUtils
{
	constexpr int PopupTemplateDatBaseKey = 47;
	constexpr int DescriptionTemplateDatBaseKey = 169;

	// Zero-based day of the 360-day year.
	int getDayOfYear(ArenaDateMinutes minutes);

	// True when dayOfYear matches a stored holiday. Holiday dates are chronological.
	bool tryGetHolidayIndex(int dayOfYear, Span<const uint16_t> holidayDates, int *outHolidayIndex);

	// Today's holiday, or the next one this year. Wraps to New Life Festival.
	int getNearestHolidayIndex(int dayOfYear, Span<const uint16_t> holidayDates);

	// "3rd of Hearth Fire" style date with no weekday or year.
	std::string makeHolidayDateString(int dayOfYear, const ExeData &exeData);
}
