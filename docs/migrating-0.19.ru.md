# Переход с 0.19 на 0.20

Версия 0.20 переименовывает большую часть библиотеки и меняет несколько мест синтаксиса. Режима совместимости нет: старые имена дают обычные ошибки. Главное:

- `xs has x` вместо `x in xs` (`in` убран в 0.21.4; массивы, строки, ключи объекта; `not xs has x`).
- `#x` — длина (действует на всю цепочку справа: `#xs.keep(f)`, а `(#xs).str` — метод от числа). `len`, `.len`, `.count()` убраны.
- Вывод — только `put` и `putln`; они возвращают свой единственный аргумент.
- `x ~= f` означает `x := f(x)`.
- Вызов может идти без скобок в начале строки и справа от `x = …`: `putln a, b`, `f g x` — это `f(g(x))`.
- Так же получают аргумент метод и дырка: `2.div 3`, `_1 _2` — это `_1(_2)`. Внутри другого вызова берётся один аргумент (запятые относятся к внешнему вызову); в начале строки `xs.ins 0, 5` берёт все.
- `put (a).b` (пробел перед скобкой) печатает `a.b`; `put(a).b` вызывает `.b` у того, что вернул `put`.
- Функции модулей без аргументов вызываются без скобок: `req.line`, `req.ints`, `time.program`.
- Подряд идущие строки, в каждой из которых только одна строка-литерал, склеиваются через `\n` (удобная замена `"""`).
- `x.f` без скобок — это вызов `f(x)`; связанных ссылок на методы нет (используйте `_.f` или лямбду).
- Одно имя на операцию (таблица ниже), слов `where` / `select` больше нет.
- Новое: `pairs`, `dedupe`, `runs`, `tally`, `index_by`, `top`, `at_max` / `at_min`, `ok` / `errors` / `or`, `nums`, `parse`, пути (`at`, `set`, `upd`, `paths`), помощники для сеток (`cells`, `find_all`, `near`, `near8`, `walk`, `dist`).

**Мигратор.** `python3 tools/prismmigrate.py file.pr ...` переписывает программы 0.19 на месте (копия остаётся как `file.pr.bak`; `--stdout` печатает результат, `-o out.pr` пишет в другой файл). Он переводит имена, `len`, `in`, `print`/`write`, `"""`, `where`/`select`. Получателя `.remove`/`.rem` он определяет по литералам и по объявлению переменной (массив: `pop(i)`, строка: `del(i)`, объект: `remove(ключ)`), `.repeat(n)` превращает в `* n`, `write(a, b)` — в один `put` с подстановкой. Места, где решить всё же нельзя (`.remove` у значения неизвестного типа), остаются как есть и выводятся в stderr как `MANUAL:`. После миграции всегда запускайте тесты.

**Одно имя на операцию.** С 0.20 у каждой операции одно имя средней длины (коротких и длинных форм нет). Для значений — существительные и свойства, для стадий потока — глаголы, а `f(x)` — то же, что `x.f`:

| Имя | Заменяет | | Имя | Заменяет |
|---|---|---|---|---|
| `keep` | `filter`, `select`, `where` | | `fmap` | `flat_map` |
| `part` | `partition` | | `fold` | `reduce` |
| `pos` / `rpos` | `index_of` / `last_index_of` | | `rev` | `reverse` |
| `uniq` | `unique` | | `enum` | `enumerate` |
| `chunks` / `windows` | `chunk` / `window` | | `by` | `group_by` |
| `list` / `obj` | `to_list` / `to_obj` | | `ins` | `insert` |
| `padl` / `padr` | `pad_left` / `pad_right` | | `cap` | `capitalize` |
| `cut` | `split_once` | | `starts` / `ends` | `starts_with` / `ends_with` |
| `unpref` / `unsuf` | `strip_prefix` / `strip_suffix` | | `discard` | `remove_value` |
| `re_full` `re_has` `re_find` `re_all` `re_sub` `re_split` | `matches_re` … `split_re` | | `deepcopy` | `dcopy` |
| `del(i)` | `remove(i)` у строки | | `pop(i)` | `remove(i)` у массива |
| `on_error` | `catch_error` | | `int` `float` `str` `num` | `to_int` `to_float` `to_string` `to_number` |
| `json` / `unjson` | `json_str` / `.json()` у строки | | `ords` `pick` `cross` | `permutations` `combinations` `product` |
| `slot` / `slot_after` | `bisect_left` / `bisect_right` | | `binom` | `comb` |

`min(f)` и `max(f)` заменяют `min_by`/`max_by`. `concat` остался (без `cat`), `count` — только для строк, `repeat` убран (используйте `*`). Старые имена дают обычную ошибку «нет такого метода»; программы 0.19 переводит утилита `prismmigrate`.
