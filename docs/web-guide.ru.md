# Prismflow в HTML-страницах: руководство

Prismflow работает в браузере как язык скриптов для страниц, вместо JavaScript. Один файл, без сборки.

```html
<!doctype html>
<meta charset="utf-8">
<button id="b">Нажми</button>
<p id="out"></p>

<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
n := 0
query("#b").on_click::
    n += 1
    query("#out").text := `нажато {n}`
</script>
```

Каждый `<script type="text/prism">` выполняется по порядку при загрузке страницы. `src="app.pr"` тоже работает (на сервере: GitHub Pages, любой хостинг). При открытии двойным кликом (`file://`) браузер не даст загрузить `src="app.pr"`, поэтому пиши код внутри страницы или собери всё в один файл: `python3 web/prism-pack.py page.html`.

Ошибки показываются в консоли браузера и в красной панели внизу страницы, с номером строки внутри блока скрипта.

## 1. Язык на одном экране

Prismflow — **не** JavaScript. Привычки из JS, которые чаще всего приводят к ошибкам:

| Привычка из JS | Prismflow |
| --- | --- |
| `let x = 1` / `const x = 1` | `x = 1` (константа) или `x := 1` (можно менять) |
| `x = x + 1` для `:=`-переменной | `x := x + 1` или `x += 1`; обычное `=` никогда не меняет существующее имя |
| `if (c) {a} else {b}` | `is c -> a else -> b` (в одну строку) или блок: `is c ->` + строки с отступом |
| `for (const x of xs) {…}` / `while` | `xs:: x ->` + тело с отступом; `range(10):: i ->`; `while` нет |
| `function f(a, b) { return a + b }` | `f(a, b) = a + b` или `f a b = a + b`; тело-блок пишется с отступом, результат — последнее выражение |
| `(x) => x * 2` | `x -> x * 2` или `_ * 2` |
| `{ a: 1, b: 2 }` / `[1, 2]` | `[a: 1, b: 2]` / `[1, 2]`; пустые: `[:]` / `[]` |
| `"текст " + x`, `` `текст ${x}` `` | `` `текст {x}` `` (обратные кавычки, `{выражение}`) |
| `null`, `undefined` | `none` |
| `&&`, `||`, `!` | `and`, `or`, `not` |
| `xs.length`, `xs.push(x)` | `xs.len()` или `len(xs)`; для `xs := []`: `xs += x` |
| `Object.keys(o)` | `o.keys()`; также `o.values()`, `o.has("k")` |
| комментарии `//`, `;` | комментарии `//`; точек с запятой нет (`;` — просто перевод строки) |
| блоки `{ }` | отступ (4 пробела) после строки, оканчивающейся на `=`, `->`, `::` или `match` |
| `try / catch` | ошибки — значения: `f.catch_error(e -> …)`, `x match is error -> …` |

Операторы: `+ - * / % **`, `== != < <= > >=` (цепочки вида `0 <= n < 10` работают), `a ?? b`, `a?.b`, `x in xs`.

Что полезно знать:
- `/` всегда даёт дробное число; целое частное — `div(a, b)`.
- Строка `is` без `else` — это оператор. Если нужно значение, `else` обязателен.
- `xs::x -> …` перебирает массив, `.chars()` строки, `range` или `.items()` объекта. `next` пропускает элемент, `stop` завершает перебор.
- Имя, созданное через `:=`, можно менять и из функции, которая его видит. Имя, созданное через `=`, нельзя.
- Методы — это функции: `x.f(a)` то же, что `f(x, a)`, и свои функции тоже работают как методы.

Часто нужное:

```
xs = [3, 1, 2]
print(xs.sort(), xs.map(_ * 2), xs.filter(_ > 1), xs.sum(), xs.len())
o = [name: "Аня", age: 30]
print(o.keys(), o.values(), o.name, o["age"])
o.items():: [k, v] -> print(k, v)
print("a,b,c".split(",").join("-"), "hello".upper(), "  x ".trim(), "abc".contains("b"))
```

(Всё остальное: полный [учебник](tutorial.ru.md).)

## 2. Страница: поиск и изменение элементов

| Prismflow | Что делает |
| --- | --- |
| `query("#id")` | первый элемент по CSS-селектору или `none` |
| `query_all(".item")` | массив всех найденных |
| `create("li", "текст")` | новый элемент (пока не на странице) |
| `el.query(sel)`, `el.query_all(sel)` | поиск внутри элемента |
| `parent.append(el)`, `el.remove()`, `el.clear()` | добавить, удалить, очистить |
| `el.text := "…"` / `el.html := "<b>…</b>"` | текст / HTML внутри |
| `el.value`, `el.checked` | значение поля формы / состояние флажка; запись через `:=` |
| `el.class := "a b"`, `el.add_class("x")`, `el.remove_class("x")`, `el.toggle_class("x")`, `el.has_class("x")` | CSS-классы |
| `el.style.color := "red"`, `el.style.font_size := "20px"` | встроенный стиль (`font_size` — это `fontSize`) |
| `el.attr("href")`, `el.attr("href", "/x")` | прочитать / записать атрибут |
| `el.data.id` | атрибут `data-id` |
| `el.hide()`, `el.show()`, `el.focus()` | |
| `el.parent`, `el.children` | навигация |
| `page.title`, `page.url`, `page.body` | документ |
| `prompt("Имя?")`, `confirm("Точно?")`, `alert("Привет")` | диалоги браузера (`prompt` даёт текст или `none`) |

Любое другое JS-свойство или метод элемента тоже доступны, а имена в `snake_case` превращаются в JS-`camelCase`: `el.get_bounding_client_rect()` это `getBoundingClientRect()`, `el.text_content` это `textContent`.

Поля присваиваются через `:=` (на элементах страницы допустим и `=`): `el.text := "привет"`.

## 3. События — это потоки

```
button.on_click:: e ->
    print("клик", e.x, e.y)
```

`on_click::` **подписывается** и сразу возвращается; тело выполняется на каждый клик. Работает любое событие браузера: `on_input`, `on_change`, `on_submit`, `on_keydown`, `on_keyup`, `on_mousemove`, `on_touchstart`, `on_focus` и т. д. (`on_<имя события>`).

Обработчик получает `e` с полями `e.type`, `e.target`, `e.value` (значение цели, если есть), `e.key`, `e.x`, `e.y` и методом `e.prevent()` (как `preventDefault`). `on_submit` вызывает `preventDefault` сам.

Старый стиль тоже работает: `el.onclick := обработчик` (один обработчик за раз, а `e` — это исходное событие браузера).

**Важно:** `<button onclick="add()">` в HTML вызывает *JavaScript*-функцию `add`, а функции Prismflow там не видны (`add is not defined`). Подписывайся из Prismflow: `query("#b").on_click:: add`. Если атрибут нужен, опубликуй функцию: `js.add := add`.

## 4. Таймеры и ожидание

```
every(1000):: _ -> print("каждую секунду")      // поток тиков
after(3000):: _ -> print("один раз, через 3 с")

countdown() =
    range(5):: i ->
        time.wait(1000)                           // страницу не блокирует
        print(5 - i)
countdown()
```

Функция, которая ждёт через `time.wait`, работает фоновой задачей; страница остаётся отзывчивой.

## 5. Хранилище, сеть, окно

```
storage.set("name", "Аня")           // localStorage (только текст)
print(storage.get("name"))           // none, если нет
storage.remove("name")

js.fetch("https://example.com/data.json")
  .then(r -> r.json())
  .then(d -> query("#out").text := d.title)

js.console.log("в консоль браузера")
js.location.href           // любое свойство window: js.<что угодно>
```

`js` — это `window` браузера. JS-промисы работают через `.then(f)`. (Telegram Mini App: `js.Telegram.WebApp.ready()`, `js.Telegram.WebApp.expand()` и т. д.)

## 6. Canvas

```html
<canvas id="c" width="320" height="200"></canvas>
<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
ctx = query("#c").get_context("2d")
x := 0
every(16):: _ ->
    x += 2
    ctx.fill_style := "#111"
    ctx.fill_rect(0, 0, 320, 200)
    ctx.fill_style := "orange"
    ctx.begin_path()
    ctx.arc(x % 320, 100, 10, 0, 6.2832)
    ctx.fill()
</script>
```

Доступно всё 2D API: `fill_rect`, `stroke_rect`, `clear_rect`, `arc`, `move_to`, `line_to`, `stroke`, `fill_text`, `draw_image`, `save`, `restore`, `translate`, `rotate` и т. д. Свойства задаются через `:=` (`ctx.line_width := 3`).

## 7. Законченный пример: список дел

```html
<!doctype html>
<meta charset="utf-8">
<style>li.done { text-decoration: line-through; opacity: .5 }</style>
<form id="f"><input id="t" placeholder="Что сделать?"> <button>Добавить</button></form>
<ul id="list"></ul>
<p id="info"></p>

<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
list = query("#list")
info = query("#info")
total := 0

refresh() =
    left = query_all("li").filter(x -> not x.has_class("done")).len()
    info.text := `осталось: {left} из {total}`

query("#f").on_submit:: e ->
    box = query("#t")
    is box.value.trim() != "" ->
        li = create("li", box.value.trim())
        li.on_click:: _ ->
            li.toggle_class("done")
            refresh()
        list.append(li)
        total += 1
        box.value := ""
        refresh()
refresh()
</script>
```

## Вызов Prismflow из JavaScript: `prism.*`

Обратное к `js.*`: в обычном JavaScript на той же странице `prism` (он же `prismflow`) даёт доступ к тому, что объявили Prismflow-скрипты:

```html
<script type="text/prism">
f = _ + 1
counter := 0
</script>
<script>
  prism.onready(() => {            // Prismflow стартует после разбора страницы
    console.log(prism.f(2))        // 3
    prism.counter = 40             // переменной, объявленной через :=, можно присваивать
    console.log(prism.counter)     // 40
    prism.run('print(f(10))')      // выполнить ещё код Prismflow в той же области
  })
</script>
```

Правила: числа и строки переводятся в обе стороны (целое JS-число становится `int`); массивы и объекты копируются (изменение копии не меняет значение в Prismflow — присвойте обратно); функции вызываются как `prism.f(args)`; `prism.x = v` для имени, объявленного через `=`, — ошибка, а для неизвестного имени создаётся новая изменяемая переменная. Ошибка выполнения внутри вызванной функции бросается вызывающему JavaScript. `Object.keys(prism)` перечисляет имена страницы. Объявленное вами имя главнее `onready` / `run`. В песочнице-плейграунде это недоступно (программа идёт в отдельном worker); работает на страницах, подключающих `prism.js`.

## 8. Частые ошибки

| Симптом | Причина |
| --- | --- |
| `undefined variable "x"` | имя не определено до использования (порядок строк важен) или определено внутри другого блока |
| `"y" is a constant (declared with =)` | имя, созданное через `=`, не меняется; объяви его через `:=` |
| `add is not defined` в консоли | HTML-атрибут `onclick="add()"`; см. раздел 3 |
| при клике ничего не происходит | селектор нашёл `none` (опечатка в id) или скрипт выполнился раньше элемента: ставь скрипт **после** HTML, который он использует |
| `is condition must be bool, got int` | `is x ->` нужно логическое значение: пиши `is x != 0 ->` |
| `x.length` / `x.push` не работают | используй `x.len()` и `x += элемент` |

Что читать дальше: [учебник](tutorial.ru.md) (все возможности языка), [плейграунд](https://polka-we.github.io/prismflow-lang/) и `examples/web/` в репозитории (`todo.html`, `canvas.html`).

## Несколько блоков, внешний `.pr`, помощники

Все блоки `<script type="text/prism">` страницы работают в общей области имён: поздний блок видит функции раннего. Код можно подключить через `src`:

```html
<script src="prism.js"></script>
<script type="text/prism" src="draw.pr"></script>
<script type="text/prism">
ctx = query("#c").get_context("2d")
ctx.wipe(320, 200, "#123")
ctx.disc(100, 80, 12, "gold")
</script>
```

`src=` работает по http/https (GitHub Pages подходит); с `file://` браузер запрещает загрузку — там вставляйте код прямо в страницу. Свои функции можно вызывать через точку у объектов страницы (`ctx.box(x, y, w, h, "red")` вызывает `box(ctx, x, y, w, h, "red")`). В `examples/web/draw.pr` есть `wipe`, `box`, `disc`, `line`, `label`; `tetris.html` — готовая игра, где подпись обновляется через `score.changes::`.
