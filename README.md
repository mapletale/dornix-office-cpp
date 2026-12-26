# Dornix Office

[![ci](https://github.com/mapletale/dornix-office-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/mapletale/dornix-office-cpp/actions/workflows/ci.yml)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

[По-русски](README.ru.md)

An office suite for the terminal in C++, in the spirit of MS Works: a text editor, a spreadsheet, a database, slides,
a calendar and an address book behind one home screen. It is one program for Linux, Windows and macOS, without other
files. The text editor of the suite is Dornix Editor (DED) with everything it can do; those who need only the editor
can take [DED as a program of its own](https://github.com/mapletale/ded-cpp).

![Home screen](docs/en/home.png)

## Installing

One program without other files. Take the package for your system from
[Releases](https://github.com/mapletale/dornix-office-cpp/releases), unpack it and put `dornix` into a folder from `PATH`.

| Package | Where it runs |
|---|---|
| `linux-x64`, `linux-arm64` | any distribution with glibc 2.28 or later: Debian 10, Ubuntu 20.04, RHEL 8 and newer |
| `macos-arm64`, `macos-x64` | macOS 13.3 or later |
| `windows-x64` | Windows 10 or later, in Windows Terminal or the usual console |

The programs are not signed with a paid certificate, so a system may warn about a file that a browser has downloaded.
On macOS, `xattr -d com.apple.quarantine dornix` removes the warning.

```sh
dornix                         # home screen
dornix sheets                  # one program at once: writer, sheets, base, slides, calendar, contacts
dornix report.docx sales.xlsx  # open files, each in its own program
dornix base prices.csv         # a table as a database
dornix sales.xlsx -c sales.csv # convert without opening a window
```

## Programs

### Dornix Editor (DED)

All of Dornix Editor (DED): blocks, box drawing, spell checking, macros, bookmarks, encodings, encrypted files,
a book reader, comparison of files. The office adds:

- Word and LibreOffice documents (DOCX, DOC, ODT, RTF) and PDF open as Markdown and are saved with headings, bold, lists and tables
- export with formatting to DOCX, ODT, RTF, HTML and PDF
- mail merge: `{{Name}}` is filled in from the contacts, a database or a table

![Dornix Editor (DED)](docs/en/text.png)

### Sheets

- XLSX, XLS, XLSB, ODS, CSV and other formats
- more than 400 functions, named in English, Russian or French, with completion and hints
- several sheets, frozen panes, number formats, notes, named ranges, merged cells
- sorting, filters, pivot tables, goal seek, statistics of a block
- column, bar, line, area and pie charts, drawn in the terminal and saved into XLSX

![Sheets](docs/en/sheets.png)
![Chart](docs/en/chart.png)

### Database

- a list and a card of one record, eight types of fields, calculated ones among them
- filters that can be remembered, sorting, reports with groups and totals
- ready databases: things at home, library, income and spending, orders, recipes
- tables of CSV, XLSX, ODS and DBF go in and out

![Database](docs/en/base.png)

### Slides

- a list of slides, the text in Markdown, a preview and notes for the speaker
- a full-screen show in the terminal with notes, a clock and a black screen
- PPTX for PowerPoint and LibreOffice Impress, HTML that shows itself in a browser, Markdown, PDF

![Slides](docs/en/slides.png)

### Calendar and contacts

- month, week, day, "what is ahead" and tasks; type `14:30 Dentist` and it is there
- repeated events, reminders while the office is open, birthdays from the contacts
- contacts with groups, labels for envelopes, search of duplicates, a letter to a person
- standard files: iCalendar (.ics) and vCard (.vcf), saved by themselves

![Calendar](docs/en/calendar.png)

There are also 19 templates (letter, CV, budget, invoice, loan, working hours and so on), and the calculator and
the book reader of DED are on the home screen.

## Files

| Program  | Opens and saves               | Also opens                                                | Export         |
|----------|-------------------------------|-----------------------------------------------------------|----------------|
| Text     | DOCX, ODT, RTF, TXT, MD, any text | DOC, DOT, DOCM, DOTX, PDF, WRI, OTT, FODT, SXW, MHT, XML of Word 2003, FB2, EPUB | HTML, PDF, RTF |
| Sheets   | XLSX, ODS, CSV, TSV           | XLS, XLT, XLSM, XLTX, XLSB, OTS, FODS, SXC, SLK, DIF, HTML, XML of Excel 2003 | HTML, PDF |
| Slides   | PPTX, MD                      | PPT, PPS, POT, PPTM, PPSX, POTX, ODP, OTP, FODP, SXI      | HTML, PDF      |
| Database | DXDB (JSON inside)            | DBF and everything that Sheets open                       | XLSX, CSV, ODS, HTML, PDF |
| Calendar | ICS                           |                                                           | CSV, HTML      |
| Contacts | VCF                           | CSV                                                       | CSV, HTML      |

- Old files are read by the office itself: Word from version 2 on, Excel from version 3 on, PowerPoint from 97 on.
- What a file is, is decided by its content: a web page or a CSV named `report.xls` opens too.
- Files with a password of Word, Excel, PowerPoint or LibreOffice open after the password is typed.
- A file of the middle column is saved under a new name, as DOCX, XLSX or PPTX. The original stays as it was.
- Formulas in XLS, XLSB and XLSX stay formulas. Where one cannot be calculated here, the answer kept in the file is shown.
- Before anything of a file is lost by saving (macros, pictures in a text, pivot tables), the office says what.

No other program is needed. PDF files are written by the office itself, with the fonts inside: Latin, Cyrillic, Greek,
Hebrew and signs. For Chinese, Japanese and Korean it takes a font of the system. It does not write Arabic, Hindi and
other scripts whose letters change next to each other; the office says which letters are missing.

The readers were tried on 1,314 files, most of them from the test collection of [Apache POI](https://poi.apache.org), many
damaged on purpose. 1,271 open, 30 ask for a password and 13 do not open.

When a complicated file is opened and saved here, what the terminal cannot show may be lost: fonts, macros,
animation, pictures inside sheets. The office warns about it. Keep the original of such a file.

## Main keys

| Key                | Action                                    |
|--------------------|-------------------------------------------|
| F1                 | help for the program                      |
| F2, F3             | save, open                                |
| F10 or Alt+letter  | menu                                      |
| Alt+Q or F11       | home screen, the programs stay open       |
| Ctrl+F6            | next open program                         |
| F6, Alt+1...9      | windows                                   |
| Ctrl+Z, Ctrl+Y     | undo, redo                                |
| Alt+=              | calculator (in the sheets: sum)           |
| Alt+X              | leave the program                         |

The mouse works too. The language (English, Russian, French) and the colors are in the View menu.

## Safety of the work

- unsaved work is copied aside while you type and offered back after a crash or a power cut
- files are replaced only when the new copy is written in full
- any document can be encrypted with a password (the open [age](https://age-encryption.org) format)

The calendar and the contacts are in `~/.local/share/dornix-office/`, the settings are in `~/.config/dornix-office/`.

## What is not here

The modem program of MS Works ("Communications") was left out.

## Building

You need CMake 3.25, Ninja and a compiler with C++20: GCC 13, Clang 18, Xcode 16 or Visual Studio 2022.
[vcpkg](https://github.com/microsoft/vcpkg) gets the exact versions of the libraries that the tests use:

```sh
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset vcpkg            # on Windows: vcpkg-windows
cmake --build --preset vcpkg
ctest --test-dir build/vcpkg
```

With the libraries of the system (libsodium, utf8proc, PCRE2, Hunspell, zlib, nlohmann-json, doctest) use the preset `system`.
The tests in `tests/terminal` run the program in a real pseudo-terminal:
`pip install -r tests/terminal/requirements.txt`, then `DORNIX=path/to/dornix python -m pytest tests/terminal`.
`tests/terminal/random_keys.py` presses random keys and looks for errors.

The MIT license; other parts are listed in [THIRD_PARTY.md](THIRD_PARTY.md).
