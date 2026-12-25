"""The calendar and the contacts as a person sees them: a real process in a pseudo-terminal."""

import datetime

from term import Term

DATA = "data/dornix-office/"


def read(tmp_path, name):
    return (tmp_path / DATA / name).read_text(encoding="utf-8").replace("\r\n ", "")


def test_calendar_keeps_itself(tmp_path):
    with Term(tmp_path, "calendar") as t:
        t.keys(*"14:30 Dentist", "Enter").has("14:30 Dentist")
        t.keys("5").settle(0.5)                      # "5" can also begin the time of an event
        t.keys("F6", *"Buy milk", "F2").has("Buy milk")
        t.keys("Space").has("[x] Buy milk")
        t.keys("M-q").has("14:30  Dentist")           # today on the home screen
    text = read(tmp_path, "calendar.ics")
    assert "SUMMARY:Dentist" in text and "BEGIN:VTODO" in text


def test_repeated_event(tmp_path):
    with Term(tmp_path, "calendar", cols=110) as t:
        t.keys("F9", *"Swim", "Tab", "Tab", *"18:00", "Tab", *"19:30", "Tab", "Tab", "Right", "F2").has("18:00 Swim")
        t.keys("4").settle(0.5)
        assert t.text().count("18:00 Swim") > 5
        t.keys("Down", "F8").has("is repeated. Which ones?").keys("Enter").has("Deleted: Swim")
        t.keys("Down", "Down", "F4", "Right", "Enter", *"Sail ", "F2").has("18:00 Sail")
    text = read(tmp_path, "calendar.ics")
    assert text.count("BEGIN:VEVENT") == 2 and "EXDATE" in text and "UNTIL=" in text


def test_views(tmp_path):
    with Term(tmp_path, "calendar", lang="ru") as t:
        t.keys(*"9:00-10:15 Врач", "Enter")
        now = datetime.date.today()
        for key, seen in (("2", "Неделя %d" % now.isocalendar()[1]), ("3", "09:00–10:15"), ("4", "09:00 Врач"), ("1", "09:00 Врач")):
            t.keys(key).settle(0.5)
            t.has(seen)
        t.keys("Right").has((now + datetime.timedelta(1)).strftime("%d.%m.%Y"))
        t.keys("F7", *"врач", "Enter", "Enter").has(now.strftime(" %d.%m.%Y"))


def test_contacts_and_letter(tmp_path):
    with Term(tmp_path, "contacts") as t:
        t.keys("F9", *"Smith", "Tab", *"John", "F2").has("Smith John", "John Smith")
        t.keys("F6").wait_for("Dear John").keys("M-q")
    assert read(tmp_path, "contacts.vcf").count("BEGIN:VCARD") == 1


def test_birthday_reaches_the_calendar(tmp_path):
    now = datetime.date.today()
    with Term(tmp_path, "contacts", cols=100, rows=40) as t:
        t.keys("F9", *"Lee", *["Tab"] * 16, *now.strftime("%m/%d/1980")).has(now.strftime("%m/%d/1980")).keys("F2").has("age: %d" % (now.year - 1980))
        t.keys("M-q").has("Birthday: Lee").keys("F7").has("Birthday: Lee").keys("F9", "Esc", "Tab", "F4").has("Birthdays come from the contacts")


def test_import_search_and_undo(tmp_path):
    (tmp_path / "p.csv").write_text("Name;Phone;Group\nAnn Lee;111;work\nBob Ray;222;home\nBob Ray;222;home\n", encoding="utf-8")
    with Term(tmp_path, "contacts", cols=100) as t:
        t.keys("M-f", "i", *"p.csv", "Enter").has("Added: ", "Lee Ann", "Ray Bob")
        t.keys(*"222").has("Ray Bob").lacks("Lee Ann").keys("Esc").has("Lee Ann")
        t.keys("F5", "Down", "Enter").has("home  Contacts:").lacks("Lee Ann").keys("Esc")
        t.keys("F8").has("Deleted: Lee Ann", "Ctrl+Z").keys("C-z").has("Lee Ann")


def test_a_damaged_calendar_is_not_replaced(tmp_path):
    folder = tmp_path / DATA
    folder.mkdir(parents=True)
    (folder / "calendar.ics").write_text("not a calendar")
    with Term(tmp_path, "calendar") as t:
        t.has("Cannot open file").keys("Enter", *"9:00 a", "Enter").settle()
    assert (folder / "calendar.ics").read_text() == "not a calendar"
