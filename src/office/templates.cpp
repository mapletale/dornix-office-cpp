#include "templates.h"

#include <algorithm>
#include <functional>
#include <tuple>
#include <variant>

#include "database.h"
#include "dates.h"
#include "deck.h"
#include "editor.h"
#include "forms.h"
#include "numfmt.h"
#include "str.h"
#include "three.h"
#include "workbook.h"

namespace dornix {
namespace {

using Texts = std::vector<std::string>;

#include "template_texts.inc"

std::string pick(const char* english, const char* russian, const char* french) {
    return InLanguages<const char*>{english, russian, french}.now();
}

Texts pick(const Texts& english, const Texts& russian, const Texts& french) {
    return InLanguages<Texts>{english, russian, french}.now();
}

// ==================================================================== tables
StylePtr look(bool bold, const char* color = "", const char* fill = "") {
    return restyled(plain(), [&](CellStyle& s) {
        s.bold = bold;
        s.color = color;
        s.fill = fill;
    });
}

// Writes cells of a new workbook. Formulas show the row of their cell as "#".
class Table {
  public:
    Table(Workbook& book, const std::string& name) : book_(book), s_(book.sheet()) { s_.name = name; }

    void cell(int r, int c, const Value& v, StylePtr style = plain(), const std::string& fmt = {}) {
        style = fmt.empty() ? style : restyled(style, [&](CellStyle& s) { s.fmt = fmt; });
        book_.set(s_, r, c, Cell{v, style});
    }
    void text(int r, int c, const std::string& text, StylePtr style = plain()) { cell(r, c, text, style); }
    void date(int r, int c, const dates::Date& d, StylePtr style = plain(), const std::string& before = {}) {
        cell(r, c, numfmt::to_serial(d), style, before + dates::date_code());
    }
    void empty(int r, int c, const std::string& fmt, StylePtr style = plain()) {
        cell(r, c, Value(), style, fmt);
    }
    void formula(int r, int c, const std::string& code, StylePtr style = plain(),
                 const std::string& fmt = {}) {
        cell(r, c, str::replace(code, "#", std::to_string(r + 1)), style, fmt);
    }
    void row(int r, const Texts& texts, StylePtr style = plain()) {
        for (size_t i = 0; i < texts.size(); ++i) {
            text(r, static_cast<int>(i), texts[i], style);
        }
    }
    void widths(const std::vector<int>& widths) {
        for (size_t i = 0; i < widths.size(); ++i) {
            book_.set_width(s_, static_cast<int>(i), widths[i]);
        }
    }
    // Heads that stay on the screen, and the first cell to fill in
    void finish(std::pair<int, int> freeze, int r, int c) {
        book_.assign(s_.freeze, freeze);
        s_.r = r;
        s_.c = c;
    }
    Sheet& sheet() const { return s_; }

    const std::string money = numfmt::currency_code();
    const StylePtr head = look(true, "", "blue"), bold = look(true), title = look(true, "blue"),
                   input = look(false, "", "yellow");

  private:
    Workbook& book_;
    Sheet& s_;
};

std::string letter_of(int column) {
    return {static_cast<char>('A' + column)};
}

Texts months() {
    Texts out;
    const std::string_view code = language();
    for (const std::string& name : str::words(
             _s("January February March April May June July August September October November December"))) {
        const Text cut = wide(name).substr(0, code == "fr" ? 4 : 3);
        out.push_back(code == "en" ? narrow(cut) : str::lower(narrow(cut)));
    }
    return out;
}

void budget(Workbook& book) {
    Table t(book, pick("Budget", "Бюджет", "Budget"));
    t.text(0, 0,
           pick("Family budget", "Семейный бюджет", "Budget familial") + " " +
               std::to_string(dates::today().year),
           t.title);
    const std::string total = pick("Total", "Итого", "Total"), whole = "#,##0";
    Texts heads = months();
    heads.insert(heads.begin(), "");
    heads.push_back(total);
    t.row(2, heads, t.head);
    const std::pair<std::string, Texts> groups[] = {
        {pick("Income", "Доходы", "Revenus"),
         pick({"Salary", "Other income"}, {"Зарплата", "Прочие доходы"}, {"Salaire", "Autres revenus"})},
        {pick("Spending", "Расходы", "Dépenses"),
         pick({"Food", "Home and utilities", "Transport", "Clothes", "Health", "Leisure", "Other"},
              {"Продукты", "Жильё и коммунальные", "Транспорт", "Одежда", "Здоровье", "Отдых", "Прочее"},
              {"Alimentation", "Logement et charges", "Transport", "Vêtements", "Santé", "Loisirs",
               "Autres"})}};
    int r = 3;
    std::vector<std::string> sums;
    for (const auto& [name, lines] : groups) {
        t.text(r, 0, name, t.bold);
        const std::string first = std::to_string(r + 2);
        for (const std::string& line : lines) {
            ++r;
            t.text(r, 0, "  " + line);
            for (int c = 1; c < 13; ++c) {
                t.empty(r, c, whole);
            }
            t.formula(r, 13, "=SUM(B#:M#)", plain(), whole);
        }
        const std::string last = std::to_string(++r);
        t.text(r, 0, total + ": " + str::lower(name), t.bold);
        for (int c = 1; c < 14; ++c) {
            t.formula(r, c, "=SUM(" + letter_of(c) + first + ":" + letter_of(c) + last + ")", t.bold, whole);
        }
        sums.push_back(std::to_string(r + 1));
        r += 2;
    }
    t.text(r, 0, pick("Left", "Остаток", "Reste"), t.head);
    for (int c = 1; c < 14; ++c) {
        t.formula(r, c, "=" + letter_of(c) + sums[0] + "-" + letter_of(c) + sums[1], t.head,
                  "#,##0;[Red]-#,##0");
    }
    t.widths({26, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 11});
    t.finish({3, 1}, 4, 1);
}

void invoice(Workbook& book) {
    Table t(book, pick("Invoice", "Счёт", "Facture"));
    t.text(0, 0, pick("Invoice No. 1", "Счёт № 1", "Facture n° 1"), t.title);
    t.text(1, 0, pick("Date", "Дата", "Date"));
    t.date(1, 1, dates::today());
    int r = 3;
    for (const std::string& name :
         pick({"Seller", "Buyer", "Bank details"}, {"Продавец", "Покупатель", "Реквизиты"},
              {"Vendeur", "Client", "Coordonnées bancaires"})) {
        t.text(r++, 0, name, t.bold);
    }
    t.row(7,
          pick({"No.", "Description", "Quantity", "Unit", "Price", "Sum"},
               {"№", "Наименование", "Кол-во", "Ед.", "Цена", "Сумма"},
               {"N°", "Désignation", "Quantité", "Unité", "Prix", "Montant"}),
          t.head);
    for (r = 8; r < 18; ++r) {
        t.formula(r, 0, "=IF(B#=\"\",\"\",ROW()-8)");
        t.empty(r, 4, t.money);
        t.formula(r, 5, "=IF(B#=\"\",\"\",C#*E#)", plain(), t.money);
    }
    t.text(8, 1, pick("Goods or service", "Товар или услуга", "Article ou service"));
    t.cell(8, 2, 1.0);
    t.text(8, 3, pick("pcs", "шт.", "u."));
    t.cell(8, 4, 1000.0, plain(), t.money);
    t.text(18, 4, pick("Subtotal", "Итого", "Total HT"), t.bold);
    t.formula(18, 5, "=SUM(F9:F18)", t.bold, t.money);
    t.cell(19, 3, 0.2, t.input, "0%");
    t.text(19, 4, pick("Tax", "НДС", "TVA"), t.bold);
    t.formula(19, 5, "=ROUND(F19*D20,2)", plain(), t.money);
    t.text(20, 4, pick("Total", "К оплате", "Total TTC"), t.head);
    t.formula(20, 5, "=F19+F20", t.head, t.money);
    t.text(22, 0,
           pick("Signature: ______________", "Руководитель ______________    Бухгалтер ______________",
                "Signature : ______________"));
    t.widths({24, 34, 10, 8, 14, 16});
    t.finish({0, 0}, 3, 1);
}

void loan(Workbook& book) {
    constexpr int kLongest = 360;  // months
    Table t(book, pick("Loan", "Кредит", "Prêt"));
    t.text(0, 0, pick("Loan calculator", "Расчёт кредита", "Calcul de prêt"), t.title);
    int r = 2;
    for (const std::string& name : pick({"Amount", "Rate per year", "Term, months", "First payment"},
                                        {"Сумма кредита", "Ставка в год", "Срок, месяцев", "Первый платёж"},
                                        {"Montant", "Taux annuel", "Durée, mois", "Première échéance"})) {
        t.text(r++, 0, name);
    }
    dates::Date first = dates::today();
    first.day = 1;
    t.cell(2, 1, 1000000.0, t.input, t.money);
    t.cell(3, 1, 0.12, t.input, "0.00%");
    t.cell(4, 1, 36.0, t.input, "0");
    t.date(5, 1, first, t.input);
    r = 7;
    for (const std::string& name : pick({"Monthly payment", "Total paid", "Overpayment"},
                                        {"Платёж в месяц", "Всего будет выплачено", "Переплата"},
                                        {"Mensualité", "Total payé", "Coût du prêt"})) {
        t.text(r++, 0, name, t.bold);
    }
    t.formula(7, 1, "=IF(B4=0,B3/B5,-PMT(B4/12,B5,B3))", t.bold, t.money);
    t.formula(8, 1, "=B8*B5", t.bold, t.money);
    t.formula(9, 1, "=B9-B3", t.bold, t.money);
    t.row(11,
          pick({"No.", "Date", "Payment", "Interest", "Principal", "Balance"},
               {"№", "Дата", "Платёж", "Проценты", "Долг", "Остаток"},
               {"N°", "Date", "Échéance", "Intérêts", "Capital", "Reste dû"}),
          t.head);
    for (int i = 0; i < kLongest; ++i) {
        r = 12 + i;
        const std::string n = std::to_string(i + 1), before = i == 0 ? "$B$3" : "F" + std::to_string(r);
        t.formula(r, 0, "=IF(" + n + "<=$B$5," + n + ",\"\")");
        t.formula(r, 1, "=IF(A#=\"\",\"\",EDATE($B$6,A#-1))", plain(), dates::date_code());
        t.formula(r, 2, "=IF(A#=\"\",\"\",$B$8)", plain(), t.money);
        t.formula(r, 3, "=IF(A#=\"\",\"\"," + before + "*$B$4/12)", plain(), t.money);
        t.formula(r, 4, "=IF(A#=\"\",\"\",C#-D#)", plain(), t.money);
        t.formula(r, 5, "=IF(A#=\"\",\"\",MAX(0," + before + "-E#))", plain(), t.money);
    }
    t.widths({24, 18, 16, 16, 16, 18});
    t.finish({12, 0}, 2, 1);
}

void stock(Workbook& book) {
    Table t(book, pick("Stock", "Склад", "Stock"));
    t.text(0, 0, pick("Goods in stock", "Учёт товаров", "Suivi du stock"), t.title);
    t.row(2,
          pick({"Item", "At the start", "Received", "Issued", "Left", "Price", "Value", "Minimum", "Order"},
               {"Товар", "Было", "Приход", "Расход", "Остаток", "Цена", "Стоимость", "Минимум", "Заказать"},
               {"Article", "Début", "Entrées", "Sorties", "Reste", "Prix", "Valeur", "Minimum", "Commander"}),
          t.head);
    for (int r = 3; r < 33; ++r) {
        t.formula(r, 4, "=IF(A#=\"\",\"\",B#+C#-D#)");
        t.empty(r, 5, t.money);
        t.formula(r, 6, "=IF(A#=\"\",\"\",E#*F#)", plain(), t.money);
        t.formula(r, 8, "=IF(A#=\"\",\"\",IF(E#<H#,H#-E#,\"\"))", look(true, "red"));
    }
    int r = 3;
    for (const auto& [name, start, price] : {std::tuple(pick("Paper", "Бумага", "Papier"), 20.0, 350.0),
                                             std::tuple(pick("Pens", "Ручки", "Stylos"), 10.0, 30.0)}) {
        t.text(r, 0, name);
        t.cell(r, 1, start);
        t.cell(r, 2, 5.0);
        t.cell(r, 3, 8.0);
        t.cell(r, 5, price, plain(), t.money);
        t.cell(r++, 7, 10.0);
    }
    t.text(33, 0, pick("Total", "Итого", "Total"), t.bold);
    t.formula(33, 6, "=SUM(G4:G33)", t.bold, t.money);
    t.widths({24, 13, 10, 10, 10, 13, 15, 10, 11});
    t.finish({3, 1}, 3, 0);
}

void timesheet(Workbook& book) {
    Table t(book, pick("Hours", "Табель", "Heures"));
    dates::Date day = dates::today();
    day.day = 1;
    const int count = dates::days_in(day.year, day.month);
    t.text(0, 0, pick("Working hours", "Табель рабочего времени", "Relevé d'heures"), t.title);
    t.row(2,
          pick({"Date", "Start", "End", "Break, min", "Hours", "What was done"},
               {"Дата", "Начало", "Конец", "Перерыв, мин", "Часов", "Что сделано"},
               {"Date", "Début", "Fin", "Pause, min", "Heures", "Travail"}),
          t.head);
    for (int i = 0; i < count; ++i) {
        const int r = 3 + i;
        const dates::Date d = day + i;
        t.date(r, 0, d, dates::weekday(d) >= 5 ? look(false, "red") : plain(), "ddd ");
        t.empty(r, 1, "hh:mm");
        t.empty(r, 2, "hh:mm");
        t.formula(r, 4, "=IF(OR(B#=\"\",C#=\"\"),0,ROUND((C#-B#)*24-D#/60,2))", plain(), "0.00;-0.00;");
    }
    t.text(4 + count, 0, pick("Total", "Итого", "Total"), t.bold);
    t.formula(4 + count, 4, "=SUM(E4:E" + std::to_string(3 + count) + ")", t.bold, "0.00");
    t.widths({17, 9, 9, 14, 9, 40});
    t.finish({3, 1}, 3, 1);
}

void grades(Workbook& book) {
    Table t(book, pick("Grades", "Журнал", "Notes"));
    t.text(0, 0, pick("Class register", "Журнал успеваемости", "Carnet de notes"), t.title);
    t.text(2, 0, pick("Name", "Фамилия, имя", "Nom"), t.head);
    for (int i = 1; i < 16; ++i) {
        t.text(2, i, std::to_string(i), t.head);
    }
    t.text(2, 16, pick("Average", "Средний", "Moyenne"), t.head);
    for (int r = 3; r < 28; ++r) {
        t.formula(r, 16, "=IF(COUNT(B#:P#)=0,\"\",AVERAGE(B#:P#))", t.bold, "0.0");
    }
    t.text(28, 0, pick("Average", "Средний балл", "Moyenne"), t.bold);
    for (int c = 1; c < 17; ++c) {
        const std::string column = letter_of(c) + "4:" + letter_of(c) + "28";
        t.formula(28, c, "=IF(COUNT(" + column + ")=0,\"\",AVERAGE(" + column + "))", t.bold, "0.0");
    }
    t.widths({28, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 10});
    t.finish({3, 1}, 3, 0);
}

void chart(Workbook& book) {
    Table t(book, pick("Sales", "Продажи", "Ventes"));
    t.row(
        0,
        {pick("Month", "Месяц", "Mois"), pick("Plan", "План", "Prévu"), pick("Fact", "Факт", "Réalisé"), "%"},
        t.head);
    const double plan[] = {100, 110, 120, 125, 130, 140}, fact[] = {96, 118, 121, 119, 137, 152};
    const Texts names = months();
    for (int r = 1; r < 7; ++r) {
        const auto i = static_cast<size_t>(r - 1);
        t.text(r, 0, names[i]);
        t.cell(r, 1, plan[i]);
        t.cell(r, 2, fact[i]);
        t.formula(r, 3, "=C#/B#", plain(), "0%");
    }
    t.text(7, 0, pick("Total", "Итого", "Total"), t.bold);
    t.formula(7, 1, "=SUM(B2:B7)", t.bold);
    t.formula(7, 2, "=SUM(C2:C7)", t.bold);
    t.formula(7, 3, "=C8/B8", t.bold, "0%");
    book.changed();
    book.assign(t.sheet().charts,
                {book.make_chart(t.sheet(), {0, 0, 6, 2}, "column",
                                 pick("Plan and fact", "План и факт", "Prévu et réalisé"))});
}

// ==================================================================== the list
struct Template {
    const char* program;
    const char* name;
    std::variant<const Three*, void (*)(Workbook&)> make;
};

const Template kTemplates[] = {
    {"writer", N_("Business letter"), &kLetter},
    {"writer", N_("Resume"), &kResume},
    {"writer", N_("Request for a leave"), &kRequest},
    {"writer", N_("Minutes of a meeting"), &kMinutes},
    {"writer", N_("Invitation for a list of people"), &kInvitation},
    {"sheets", N_("Family budget for a year"), budget},
    {"sheets", N_("Invoice"), invoice},
    {"sheets", N_("Loan and its schedule"), loan},
    {"sheets", N_("Goods in stock"), stock},
    {"sheets", N_("Working hours of the month"), timesheet},
    {"sheets", N_("Class register"), grades},
    {"sheets", N_("Table with a chart"), chart},
    {"slides", N_("Presentation of a project"), &kTalk},
};

std::string with_date(const Three& text) {
    return str::replace(std::string(text.now()), "{today}", dates::show(dates::today()));
}

// Lines of an address stay lines in the formatted document too.
std::string with_line_breaks(const std::string& text) {
    Texts lines = str::split(text, '\n');
    const auto is_usual = [](const std::string& line) {
        return !line.empty() && !str::contains("-#|`", line.substr(0, 1));
    };
    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::string& next = lines[i + 1];
        if (is_usual(lines[i]) && is_usual(next) && next[0] != '1' && next[0] != '2') {
            lines[i] += "  ";
        }
    }
    return str::join(lines, "\n");
}

std::string program_title(const char* program) {
    return _s(program_info(program)->title);
}

App& app(Office& office, const char* name) {
    return static_cast<App&>(office.program(name));
}

}  // namespace

std::shared_ptr<Workbook> template_book(size_t index) {
    const auto* make =
        index < std::size(kTemplates) ? std::get_if<void (*)(Workbook&)>(&kTemplates[index].make) : nullptr;
    if (make == nullptr) {
        return nullptr;
    }
    auto book = std::make_shared<Workbook>();
    {
        const Workbook::Edit edit(*book);
        (*make)(*book);
    }
    book->changed();
    book->forget_history();
    book->title = _s(kTemplates[index].name);
    return book;
}

void choose_template(Program& asker, Office& office) {
    std::vector<Texts> rows;
    for (const Template& t : kTemplates) {
        rows.push_back({program_title(t.program), _s(t.name)});
    }
    std::vector<Sample> databases = samples();
    databases.erase(databases.begin());  // the empty one
    for (const Sample& sample : databases) {
        rows.push_back({program_title("base"), sample.name});
    }
    const auto chosen =
        choose_row(office.ui, _s("New from a template"), rows, {_s("Program"), _s("Document")});
    if (!chosen) {
        return;
    }
    const Text words = say("New document: %s", rows[*chosen][1]);
    if (*chosen >= std::size(kTemplates)) {
        const auto cards = std::make_shared<Cards>();
        const Sample& sample = databases[*chosen - std::size(kTemplates)];
        cards->fields = sample.fields;
        cards->title = sample.name;
        App& base = app(office, "base");
        base.add(cards);
        base.message(words);
        asker.leave(&base);
        return;
    }
    const Template& t = kTemplates[*chosen];
    const auto* text = std::get_if<const Three*>(&t.make);
    if (std::string_view(t.program) == "writer") {
        auto& editor = static_cast<Editor&>(office.program("writer"));
        editor.new_text(wide(with_line_breaks(with_date(**text))), Language::markdown);
        editor.message(words);
        asker.leave(&editor);
        return;
    }
    App& program = app(office, t.program);
    if (text != nullptr) {
        const auto deck = std::make_shared<Deck>();
        deck->slides = from_markdown(with_date(**text));
        deck->title = rows[*chosen][1];
        program.add(deck);
    } else {
        program.add(template_book(*chosen));
    }
    program.message(words);
    asker.leave(&program);
}

}  // namespace dornix
