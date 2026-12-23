import unittest
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

from server.feeds import calendar_ics as cal

DUB = ZoneInfo("Europe/Dublin")


def ics(*events: str) -> str:
    body = "\r\n".join(events)
    return f"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:test\r\n{body}\r\nEND:VCALENDAR\r\n"


def vevent(**props: str) -> str:
    lines = ["BEGIN:VEVENT"] + [f"{k.replace('_', '-')}{v}" for k, v in props.items()] + ["END:VEVENT"]
    return "\r\n".join(lines)


def window(day: str, days: int = 1):
    start = datetime.fromisoformat(day).replace(tzinfo=DUB)
    return start, start + timedelta(days=days)


class ParseTest(unittest.TestCase):
    def test_basic_tzid_event(self):
        text = ics(vevent(UID=":1", SUMMARY=":Standup", DTSTART=";TZID=Europe/Dublin:20270104T093000",
                          DTEND=";TZID=Europe/Dublin:20270104T094500", LOCATION=":Room 4"))
        [ev] = cal.parse_ics(text, DUB)
        self.assertEqual(ev.summary, "Standup")
        self.assertEqual(ev.start, datetime(2027, 1, 4, 9, 30, tzinfo=DUB))
        self.assertEqual(ev.end - ev.start, timedelta(minutes=15))
        out = cal.expand([ev], *window("2027-01-04"), DUB)
        self.assertEqual(out[0]["start"], "2027-01-04T09:30:00Z")  # Dublin = UTC in winter
        self.assertEqual(out[0]["location"], "Room 4")

    def test_utc_and_folding_and_escapes(self):
        text = ics("BEGIN:VEVENT\r\nUID:2\r\nSUMMARY:Lunch\\, then a long\r\n  walk\\nreally\r\n"
                   "DTSTART:20270704T110000Z\r\nDTEND:20270704T120000Z\r\nEND:VEVENT")
        [ev] = cal.parse_ics(text, DUB)
        self.assertEqual(ev.summary, "Lunch, then a long walk\nreally")
        self.assertEqual(ev.start.utcoffset(), timedelta(0))

    def test_all_day(self):
        text = ics(vevent(UID=":3", SUMMARY=":Holiday", DTSTART=";VALUE=DATE:20261225", DTEND=";VALUE=DATE:20261226"))
        [ev] = cal.parse_ics(text, DUB)
        self.assertTrue(ev.all_day)
        out = cal.expand([ev], *window("2026-12-25"), DUB)
        self.assertTrue(out[0]["all_day"])

    def test_duration_instead_of_end(self):
        text = ics(vevent(UID=":4", SUMMARY=":Call", DTSTART=":20270104T150000Z", DURATION=":PT1H30M"))
        [ev] = cal.parse_ics(text, DUB)
        self.assertEqual(ev.end - ev.start, timedelta(hours=1, minutes=30))

    def test_skips_alarms_inside_events(self):
        text = ics("BEGIN:VEVENT\r\nUID:5\r\nSUMMARY:Dentist\r\nDTSTART:20270104T150000Z\r\nDTEND:20270104T153000Z\r\n"
                   "BEGIN:VALARM\r\nTRIGGER:-PT15M\r\nDESCRIPTION:Reminder\r\nSUMMARY:Alarm text\r\nEND:VALARM\r\nEND:VEVENT")
        [ev] = cal.parse_ics(text, DUB)
        self.assertEqual(ev.summary, "Dentist")

    def test_online_location(self):
        text = ics(vevent(UID=":6", SUMMARY=":Sync", DTSTART=":20270104T150000Z", DTEND=":20270104T153000Z",
                          LOCATION=":https://meet.google.com/abc-defg-hij"))
        out = cal.expand(cal.parse_ics(text, DUB), *window("2027-01-04"), DUB)
        self.assertEqual(out[0]["location"], "Online")

    def test_duration_parser(self):
        self.assertEqual(cal.parse_duration("P1W"), timedelta(weeks=1))
        self.assertEqual(cal.parse_duration("P1DT2H"), timedelta(days=1, hours=2))
        self.assertEqual(cal.parse_duration("-PT15M"), -timedelta(minutes=15))


class RecurrenceTest(unittest.TestCase):
    def expand(self, text, day, days=7):
        return cal.expand(cal.parse_ics(text, DUB), *window(day, days), DUB)

    def test_weekly_byday_with_exdate(self):
        text = ics(vevent(UID=":w", SUMMARY=":Team sync", DTSTART=";TZID=Europe/Dublin:20261207T100000",
                          DTEND=";TZID=Europe/Dublin:20261207T103000", RRULE=":FREQ=WEEKLY;BYDAY=MO,WE",
                          EXDATE=";TZID=Europe/Dublin:20261223T100000"))
        out = self.expand(text, "2026-12-21", 8)
        # Mon 21, (Wed 23 is excluded), Mon 28 -- and nothing before the window
        self.assertEqual([o["start"] for o in out], ["2026-12-21T10:00:00Z", "2026-12-28T10:00:00Z"])

    def test_daily_count(self):
        text = ics(vevent(UID=":d", SUMMARY=":Pills", DTSTART=":20270101T080000Z", DTEND=":20270101T080500Z",
                          RRULE=":FREQ=DAILY;COUNT=3"))
        out = self.expand(text, "2027-01-01", 10)
        self.assertEqual(len(out), 3)

    def test_until(self):
        text = ics(vevent(UID=":u", SUMMARY=":Course", DTSTART=":20270101T080000Z", DTEND=":20270101T090000Z",
                          RRULE=":FREQ=DAILY;INTERVAL=2;UNTIL=20270105T235959Z"))
        out = self.expand(text, "2027-01-01", 10)
        self.assertEqual([o["start"][:10] for o in out], ["2027-01-01", "2027-01-03", "2027-01-05"])

    def test_monthly_last_friday(self):
        text = ics(vevent(UID=":m", SUMMARY=":Payday drinks", DTSTART=";TZID=Europe/Dublin:20260925T170000",
                          DTEND=";TZID=Europe/Dublin:20260925T190000", RRULE=":FREQ=MONTHLY;BYDAY=-1FR"))
        out = self.expand(text, "2027-01-01", 31)
        self.assertEqual([o["start"][:10] for o in out], ["2027-01-29"])

    def test_dst_keeps_wall_clock(self):
        # Ireland moves clocks forward on 28 March 2027: 09:00 stays 09:00 local.
        text = ics(vevent(UID=":dst", SUMMARY=":Standup", DTSTART=";TZID=Europe/Dublin:20270322T090000",
                          DTEND=";TZID=Europe/Dublin:20270322T091500", RRULE=":FREQ=WEEKLY"))
        out = self.expand(text, "2027-03-22", 8)
        self.assertEqual([o["start"] for o in out], ["2027-03-22T09:00:00Z", "2027-03-29T08:00:00Z"])

    def test_moved_and_cancelled_instances(self):
        master = vevent(UID=":r", SUMMARY=":1:1", DTSTART=";TZID=Europe/Dublin:20270104T140000",
                        DTEND=";TZID=Europe/Dublin:20270104T143000", RRULE=":FREQ=DAILY;COUNT=5")
        moved = vevent(UID=":r", SUMMARY=":1:1 (moved)", RECURRENCE_ID=";TZID=Europe/Dublin:20270105T140000",
                       DTSTART=";TZID=Europe/Dublin:20270105T160000", DTEND=";TZID=Europe/Dublin:20270105T163000")
        cancelled = vevent(UID=":r", SUMMARY=":1:1", RECURRENCE_ID=";TZID=Europe/Dublin:20270106T140000",
                           DTSTART=";TZID=Europe/Dublin:20270106T140000", DTEND=";TZID=Europe/Dublin:20270106T143000",
                           STATUS=":CANCELLED")
        out = self.expand(ics(master, moved, cancelled), "2027-01-04", 7)
        titles = [(o["start"][:16], o["title"]) for o in out]
        self.assertEqual(titles, [
            ("2027-01-04T14:00", "1:1"),
            ("2027-01-05T16:00", "1:1 (moved)"),
            ("2027-01-07T14:00", "1:1"),
            ("2027-01-08T14:00", "1:1"),
        ])

    def test_windows_timezone_name(self):
        text = ics(vevent(UID=":o", SUMMARY=":Outlook", DTSTART=";TZID=GMT Standard Time:20270704T100000",
                          DTEND=";TZID=GMT Standard Time:20270704T110000"))
        out = self.expand(text, "2027-07-04", 1)
        self.assertEqual(out[0]["start"], "2027-07-04T09:00:00Z")  # BST


class CalendarFeedTest(unittest.TestCase):
    def test_refresh_lists_upcoming_only(self):
        text = ics(
            vevent(UID=":a", SUMMARY=":Past", DTSTART=":20270104T080000Z", DTEND=":20270104T083000Z"),
            vevent(UID=":b", SUMMARY=":Now", DTSTART=":20270104T095000Z", DTEND=":20270104T103000Z"),
            vevent(UID=":c", SUMMARY=":Later", DTSTART=":20270104T150000Z", DTEND=":20270104T160000Z"),
        )
        c = cal.Calendar({"ics_urls": ["https://example.invalid/basic.ics"]}, "Europe/Dublin", get_text=lambda u: text)
        data, wait = c.refresh(now=datetime(2027, 1, 4, 10, 0, tzinfo=timezone.utc))
        self.assertEqual([e["title"] for e in data["events"]], ["Now", "Later"])
        self.assertEqual(wait, 300)

    def test_all_day_date_is_local_across_dst(self):
        # Easter Monday 2027 is the day after Irish clocks go forward: midnight
        # local is 23:00 UTC the day before, but "date" must still say the 29th.
        text = ics(vevent(UID=":e", SUMMARY=":Easter Monday", DTSTART=";VALUE=DATE:20270329", DTEND=";VALUE=DATE:20270330"))
        out = cal.expand(cal.parse_ics(text, DUB), *window("2027-03-29"), DUB)
        self.assertEqual(out[0]["date"], "2027-03-29")
        self.assertEqual(out[0]["start"], "2027-03-28T23:00:00Z")

    def test_holidays_without_a_private_calendar(self):
        hol = ics(vevent(UID=":h1", SUMMARY=":St. Stephen's Day", DTSTART=";VALUE=DATE:20261226", DTEND=";VALUE=DATE:20261227"),
                  vevent(UID=":h2", SUMMARY=":Way later", DTSTART=";VALUE=DATE:20270601", DTEND=";VALUE=DATE:20270602"))
        fetched = []
        c = cal.Calendar({"ics_urls": [], "holidays_ics": "https://example.invalid/hol.ics"}, "Europe/Dublin",
                         get_text=lambda u: fetched.append(u) or hol)
        self.assertTrue(c.active)
        self.assertFalse(c.configured)
        data, _ = c.refresh(now=datetime(2026, 12, 22, 20, 0, tzinfo=timezone.utc))
        self.assertFalse(data["configured"])
        self.assertEqual(data["holidays"], [{"title": "St. Stephen's Day", "date": "2026-12-26"}])
        c.refresh(now=datetime(2026, 12, 22, 21, 0, tzinfo=timezone.utc))
        self.assertEqual(len(fetched), 1)  # cached for a day

    def test_not_configured(self):
        c = cal.Calendar({"ics_urls": []}, "Europe/Dublin")
        data, _ = c.refresh()
        self.assertFalse(data["configured"])


if __name__ == "__main__":
    unittest.main()
