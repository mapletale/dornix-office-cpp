// Texts of the templates in three languages: a letter is written differently in every country, it is
// not translated line by line. {today} is the date.

// clang-format off
constexpr Three kLetter{
    R"text(Your name
Your address

-> {today}

To: name
Company, address

**Subject of the letter**

Dear Sir or Madam,

Write here why you are writing.

Write here what you ask for and by what date.

Yours faithfully,

Your name
)text",
    R"text(-> Кому: должность, фамилия и инициалы
-> Название организации
-> от Фамилия Имя Отчество
-> адрес, телефон

-> **ПИСЬМО** <-

Уважаемый Имя Отчество!

Напишите здесь, по какому поводу вы обращаетесь.

Напишите здесь, о чём вы просите и к какому сроку.

С уважением,
Имя Фамилия

{today}
)text",
    R"text(Prénom Nom
Adresse

-> Nom du destinataire
-> Société, adresse

-> Le {today}

**Objet : objet de la lettre**

Madame, Monsieur,

Écrivez ici le motif de votre lettre.

Écrivez ici ce que vous demandez et pour quelle date.

Je vous prie d'agréer, Madame, Monsieur, mes salutations distinguées.

Prénom Nom
)text",
};
constexpr Three kResume{
    R"text(# Name Surname

City · phone · email

## Goal

The position you want, in one line.

## Experience

**Company, position** (2022 to now)

- what you were responsible for
- a result with a number

**Company, position** (2018 to 2022)

- what you did

## Education

**University**, specialty, year

## Skills

- languages
- programs
)text",
    R"text(# Имя Фамилия

Город · телефон · почта

## Цель

Желаемая должность, одной строкой.

## Опыт работы

**Компания, должность** (с 2022 года по настоящее время)

- за что вы отвечали
- результат с цифрой

**Компания, должность** (2018 - 2022)

- что вы делали

## Образование

**Учебное заведение**, специальность, год

## Навыки

- языки
- программы
)text",
    R"text(# Prénom Nom

Ville · téléphone · courriel

## Objectif

Le poste recherché, en une ligne.

## Expérience

**Société, poste** (depuis 2022)

- vos responsabilités
- un résultat chiffré

**Société, poste** (2018 - 2022)

- ce que vous avez fait

## Formation

**Établissement**, spécialité, année

## Compétences

- langues
- logiciels
)text",
};
constexpr Three kRequest{
    R"text(-> To: position, name
-> From: name, department

-> **REQUEST** <-

I ask for a leave of ___ days from {today}.

Date: {today}

Signature: ______________
)text",
    R"text(-> Директору
-> ООО «Название»
-> Фамилия И. О.
-> от Фамилия Имя Отчество

-> **ЗАЯВЛЕНИЕ** <-

Прошу предоставить мне ежегодный оплачиваемый отпуск с {today} на ___ календарных дней.

{today}

Подпись ______________ / Фамилия И. О. /
)text",
    R"text(-> À l'attention de : fonction, nom
-> De : nom, service

-> **DEMANDE** <-

Je sollicite un congé de ___ jours à compter du {today}.

Fait le {today}

Signature : ______________
)text",
};
constexpr Three kMinutes{
    R"text(# Minutes of the meeting

**Date:** {today}
**Present:** names

## Agenda

1. First question
2. Second question

## Decisions

| What | Who | By when |
|------|-----|---------|
|      |     |         |
|      |     |         |

Next meeting: date
)text",
    R"text(# Протокол совещания

**Дата:** {today}
**Присутствовали:** фамилии

## Повестка

1. Первый вопрос
2. Второй вопрос

## Решения

| Что сделать | Кто | К какому сроку |
|-------------|-----|----------------|
|             |     |                |
|             |     |                |

Следующее совещание: дата
)text",
    R"text(# Compte rendu de réunion

**Date :** {today}
**Présents :** noms

## Ordre du jour

1. Première question
2. Deuxième question

## Décisions

| Action | Responsable | Échéance |
|--------|-------------|----------|
|        |             |          |
|        |             |          |

Prochaine réunion : date
)text",
};
constexpr Three kInvitation{
    R"text(-> {today}

Dear {{First name}} {{Last name}},

We invite you to our celebration on ____________ at ______.

Address: ____________________

Please let us know if you can come.

Yours, ____________
)text",
    R"text(-> {today}

{{Имя}} {{Фамилия}}, здравствуйте!

Приглашаем вас на праздник ____________ в ______.

Адрес: ____________________

Пожалуйста, сообщите, сможете ли вы прийти.

С уважением, ____________
)text",
    R"text(-> Le {today}

Bonjour {{Prénom}} {{Nom}},

Nous vous invitons à notre fête le ____________ à ______.

Adresse : ____________________

Merci de nous dire si vous pourrez venir.

Cordialement, ____________
)text",
};
constexpr Three kTalk{
    R"text(# Name of the presentation

Your name
{today}

---

## The problem

- what is wrong now
- who suffers from it
- how much it costs

---

## The solution

- what we propose
- why it works

Note:
Tell a short story here. Press S during the show to see these notes.

---

## Before and after

- how it was
- slow

|||

- how it will be
- fast

---

## Plan

| Step | When | Who |
|------|------|-----|
| One  |      |     |
| Two  |      |     |

---

# Thank you!

Questions?
)text",
    R"text(# Название презентации

Ваше имя
{today}

---

## Проблема

- что сейчас не так
- кому это мешает
- сколько это стоит

---

## Решение

- что мы предлагаем
- почему это сработает

Note:
Расскажите здесь короткую историю. Во время показа заметки видны по клавише S.

---

## Было и стало

- как было
- медленно

|||

- как будет
- быстро

---

## План

| Шаг    | Когда | Кто |
|--------|-------|-----|
| Первый |       |     |
| Второй |       |     |

---

# Спасибо!

Вопросы?
)text",
    R"text(# Titre de la présentation

Votre nom
{today}

---

## Le problème

- ce qui ne va pas
- qui en souffre
- combien cela coûte

---

## La solution

- ce que nous proposons
- pourquoi cela marche

Note:
Racontez ici une courte histoire. Pendant la projection, la touche S montre ces notes.

---

## Avant et après

- comment c'était
- lent

|||

- comment ce sera
- rapide

---

## Le plan

| Étape    | Quand | Qui |
|----------|-------|-----|
| Première |       |     |
| Deuxième |       |     |

---

# Merci !

Des questions ?
)text",
};
// clang-format on
