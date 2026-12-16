#include "ArenaHolidayUtils.h"
#include "ArenaDateUtils.h"
#include "../Assets/ExeData.h"

#include "components/debug/Debug.h"

int ArenaHolidayUtils::getDayOfYear(ArenaDateMinutes minutes)
{
	const int minutesIntoYear = minutes % ArenaDateUtils::MINUTES_PER_YEAR;
	return minutesIntoYear / ArenaDateUtils::MINUTES_PER_DAY;
}

bool ArenaHolidayUtils::tryGetHolidayIndex(int dayOfYear, Span<const uint16_t> holidayDates, int *outHolidayIndex)
{
	DebugAssert(outHolidayIndex != nullptr);

	// The last stored holiday is on day 344. Later days are not holidays.
	if (dayOfYear >= 345)
	{
		return false;
	}

	for (int i = 0; i < holidayDates.getCount(); i++)
	{
		const int holidayDay = holidayDates[i];
		if (holidayDay == dayOfYear)
		{
			*outHolidayIndex = i;
			return true;
		}

		// Dates are stored in order, so a later date means this day is not a holiday.
		if (dayOfYear < holidayDay)
		{
			break;
		}
	}

	return false;
}

int ArenaHolidayUtils::getNearestHolidayIndex(int dayOfYear, Span<const uint16_t> holidayDates)
{
	DebugAssert(holidayDates.getCount() > 0);

	for (int i = 0; i < holidayDates.getCount(); i++)
	{
		if (holidayDates[i] >= dayOfYear)
		{
			return i;
		}
	}

	return 0;
}

std::string ArenaHolidayUtils::makeHolidayDateString(int dayOfYear, const ExeData &exeData)
{
	const int month = dayOfYear / ArenaDateUtils::DAYS_PER_MONTH;
	const int day = dayOfYear % ArenaDateUtils::DAYS_PER_MONTH;
	DebugAssert(month >= 0);
	DebugAssert(month < ArenaDateUtils::MONTHS_PER_YEAR);

	const int presentedDay = day + 1;
	const std::string dayString = std::to_string(presentedDay) + ArenaDateUtils::getDaySuffix(presentedDay, exeData);
	const std::string &monthName = exeData.calendar.monthNames[month];
	return dayString + " of " + monthName;
}
