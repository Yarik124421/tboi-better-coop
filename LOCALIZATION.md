# Языковые пакеты Better Coop

Язык выбирается параметром запуска, например `-Language=ru`. Без параметра игра использует штатный английский.

## Коды языков

| Код | Описания EID | Меню игры |
| --- | --- | --- |
| `ru`, `de`, `es`, `fr`, `ja`, `ko`, `zh-cn` | полные | этот же язык |
| `uk` | полные | русский |
| `cs`, `it`, `pt-br`, `ro`, `vi` | полные | английский |
| `pl`, `tr` | без предметов Repentance+ | английский |
| `bg` | только Afterbirth+ | русский |
| `el`, `nl`, `pt` | только Afterbirth+ | английский |

Предметы без перевода в EID показываются штатным текстом игры. Подписи характеристик, которые считает игра, переводятся только для `ru`. В остальных языках эти строки остаются на языке меню. Язык меню можно заменить через **pack.xml** (см. ниже).

## Описания предметов

Описания берутся только из External Item Descriptions, установленного в папке `mods`. Своих переводов предметов в Better Coop нет: без EID описания остаются штатными. Включать EID в меню модов не нужно. Better Coop читает таблицы выбранного языка из **ab+**, **rep** и **rep+**. Записи Repentance+ имеют приоритет. Золотые брелоки и предметы без записи EID показываются штатной подсказкой. Оформление значков EID может отличаться от оригинального мода.

Изменения характеристик, которые игра считает для текущего персонажа, остаются в подсказке. Пункты EID со стрелкой и базовым значением тех же характеристик в этом случае скрываются. Клавиша **F8** временно показывает штатные описания вместо текста EID.

## Папка языка

Дополнительные файлы кладутся в **BetterCoop/locales/<код>** рядом с игрой. Код пишется в нижнем регистре.

- **strings.xml** заменяет строки игры по таблице, разделу и ключу. Таблица обозначается **main** или **pc**. Если перевода нет, игра использует английский. [Русский пример](BetterCoop/locales/ru/strings.xml)
- **overrides/font/** принимает файлы **.fnt** и **.png**, а **overrides/gfx/ui/main menu/** принимает **.anm2** и **.png**. Сохраняйте относительные пути и добавляйте зависимую графику, если новый шрифт или анимация на неё ссылается.
- **pack.xml** нужен только для языка, которого нет в игре. Он указывает встроенный язык, шрифты и столбец таблицы строк которого используются в меню, например `<locale version="1" base="en" />`. Для кодов из таблицы выше файл необязателен и только меняет язык меню. Для нового кода без этого файла папка пропускается. Встроенные языки игры: **en**, **de**, **es**, **fr**, **ja**, **ko**, **ru**, **zh-cn**.

Файлы XML сохраняйте в UTF-8. Игра берёт графику из текущей Repentance+. Для локализации графики используйте совместимые с этой версией файлы.

## English

Select a language with a launch option such as `-Language=ru`. The game uses stock English without it.

### Language codes

| Code | EID descriptions | Game menus |
| --- | --- | --- |
| `ru`, `de`, `es`, `fr`, `ja`, `ko`, `zh-cn` | complete | same language |
| `uk` | complete | Russian |
| `cs`, `it`, `pt-br`, `ro`, `vi` | complete | English |
| `pl`, `tr` | no Repentance+ items | English |
| `bg` | Afterbirth+ only | Russian |
| `el`, `nl`, `pt` | Afterbirth+ only | English |

Items that EID does not translate use the game's native text. Labels on stat lines computed by the game are translated for `ru` only and otherwise stay in the menu language. Use **pack.xml** to pick a different menu language (see below).

### Item descriptions

Descriptions come only from External Item Descriptions installed in the game's `mods` directory. Better Coop has no item translations of its own, so descriptions stay native without EID. EID can stay disabled in the Mods menu. Better Coop reads the selected language from the **ab+**, **rep**, and **rep+** tables, and Repentance+ entries take priority. Golden trinkets and items without an EID entry use the native tooltip. Icons can differ from the original EID overlay.

Stat changes that the game computes for the current character stay in the tooltip, and EID arrow bullets with base values for the same stats are hidden. Press **F8** to show the native descriptions instead of the EID text.

### Language folder

Put extra files in **BetterCoop/locales/<code>** in the game directory. Use a lowercase code.

- **strings.xml** replaces game strings by table, category, and key. The table is either **main** or **pc**. Untranslated entries fall back to English. [Russian example](BetterCoop/locales/ru/strings.xml)
- **overrides/font/** accepts **.fnt** and **.png** files, and **overrides/gfx/ui/main menu/** accepts **.anm2** and **.png** files. Keep the relative paths and include any replacement art referenced by your font or animation.
- **pack.xml** is only for a language the game does not have. It names the built-in language whose fonts and string table column the menus use, for example `<locale version="1" base="en" />`. It is optional for the codes in the table above and only changes their menu language. A folder with any other code is skipped without it. The game's built-in languages are **en**, **de**, **es**, **fr**, **ja**, **ko**, **ru**, and **zh-cn**.

Use UTF-8 for XML. The game uses artwork from the current Repentance+ build. Supply artwork compatible with that build when translating menus.
